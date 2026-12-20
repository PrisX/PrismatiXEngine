#include "Engine/Preview/PreviewRuntime.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Runtime.h"
#include "Engine/Script/ScriptFrameScheduler.h"
#include "Engine/Script/VnModelSnapshots.h"
#include "Engine/UI/Actions/ActionDispatcher.h"
#include "Engine/UI/Behavior/BehaviorGraph.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/Text/GlyphEffects.h"
#include "Engine/Support/Utf8Path.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace px::preview {
namespace {

using Json = nlohmann::json;

std::optional<Variant> JsonVariant(const Json& value, const int depth = 0) {
    if (depth > 32) return std::nullopt;
    if (value.is_null()) return Variant{};
    if (value.is_boolean()) return Variant(value.get<bool>());
    if (value.is_number_integer()) return Variant(value.get<std::int64_t>());
    if (value.is_number()) return Variant(value.get<double>());
    if (value.is_string()) return Variant(value.get<std::string>());
    if (value.is_array()) {
        VariantArray result;
        for (const auto& item : value) {
            auto converted = JsonVariant(item, depth + 1);
            if (!converted) return std::nullopt;
            result.push_back(std::move(*converted));
        }
        return Variant(std::move(result));
    }
    if (value.is_object()) {
        VariantObject result;
        for (auto item = value.begin(); item != value.end(); ++item) {
            auto converted = JsonVariant(item.value(), depth + 1);
            if (!converted) return std::nullopt;
            result.emplace(item.key(), std::move(*converted));
        }
        return Variant(std::move(result));
    }
    return std::nullopt;
}

}  // namespace

struct PreviewRuntime::ScriptCheckpoint {
    script::PendingCommandsState commands;
    script::PendingActionsState actions;
    script::ExtensionStates extensions;
    std::vector<diag::Diagnostic> captureErrors;
};

PreviewRuntime::~PreviewRuntime() { Stop(); }

Status PreviewRuntime::Start(Runtime& runtime, RuntimeSession& session,
                             Options options) {
    Stop();
    m_runtime = &runtime;
    m_session = &session;
    m_options = std::move(options);
    m_services = {};
    m_services.vfs = &runtime.VFS();
    m_services.loadNativeLibraries = false;
    m_services.renderer = &runtime.Renderer();
    m_services.audio = &runtime.Audio();
    m_services.input = &runtime.GetInput();
    m_services.stage = &session.Stage();
    m_services.variables = &session.Variables();
    m_services.routes = &session.Routes();
    if (auto* screens = m_options.screens) {
        m_services.setUiData = [screens](const std::string& path, const Variant& value) {
            if (screens->HasUiData(path)) return screens->UpdateUiData(path, value);
            return screens->DefineUiData(path, value.Clone());
        };
        m_services.readUiData = [screens](const std::string& path) -> std::optional<Variant> {
            if (!screens->HasUiData(path)) return std::nullopt;
            auto value = screens->ReadUiData(path);
            if (!value) return std::nullopt;
            return value.Value().Clone();
        };
    }
    m_services.timeline = &session.Timeline();
    m_services.commands = session.SharedCommands();
    m_services.playScreenTransition = [this](const graphics::ScreenTransitionSpec& spec) {
        return m_session->PlayScreenTransition(spec);
    };
    m_services.loadAnimationAsset = [this](const std::string& path) {
        auto loaded = m_session->LoadAnimationAsset(path);
        if (!loaded) return Result<std::string>::Failure(loaded.Diagnostics());
        return Result<std::string>::Success(loaded.Value().ToString());
    };
    m_services.queryDialogue = [this] {
        return script::BuildDialogueModel(m_session->Dialogue());
    };
    m_services.presentScriptSay = [this](const vn::Command& command) {
        return m_session->VM().PresentScriptSay(command);
    };
    m_services.storyLabelExists = [this](const std::string_view label) {
        return m_session->VM().HasStoryLabel(label);
    };
    m_services.redirectStory = [this](const vn::Command& command, const bool call,
                                      const std::string& label) {
        return m_session->VM().RedirectFromCommand(command, call, label);
    };
    m_services.storeCommandResult = [this](const vn::Command& command, const Variant& value) {
        return m_session->VM().AssignCommandResult(command, value);
    };
    m_services.queryChoices = [this] { return script::BuildChoiceModels(m_session->VM()); };
    m_services.queryBacklog = [this] { return script::BuildBacklogModels(m_session->Backlog()); };
    auto settings = std::make_shared<VariantObject>(VariantObject{
        {"bgmVolume", Variant(96)},
        {"seVolume", Variant(110)},
        {"voiceVolume", Variant(128)},
        {"textSpeedMs", Variant(28)},
        {"autoWaitMs", Variant(1400)},
        {"skipReadOnly", Variant(true)},
        {"fullscreen", Variant(false)},
        {"windowWidth", Variant(m_options.windowWidth)},
        {"windowHeight", Variant(m_options.windowHeight)},
        {"language", Variant("preview")},
        {"textScale", Variant(1.0)},
        {"highContrast", Variant(false)},
        {"reducedMotion", Variant(m_reducedMotion)},
        {"selfVoicing", Variant(false)},
        {"supportedLocales", Variant(VariantArray{})}});
    m_settings = settings;
    session.Stage().SetReducedMotion(m_reducedMotion);
    text::GlyphEffectRegistry::Global().SetReducedMotion(m_reducedMotion);
    m_services.querySettings = [settings] {
        VariantObject copy;
        for (const auto& [name, value] : *settings) copy.emplace(name, value.Clone());
        return Variant(std::move(copy));
    };
    m_services.advanceDialogue = [this] {
        if (m_session->VM().State() == vn::VMState::WaitingChoice) return false;
        m_session->Advance();
        return true;
    };
    m_services.selectChoice = [this](const int index) {
        const auto& choices = m_session->VM().Choices();
        if (m_session->VM().State() != vn::VMState::WaitingChoice || index < 0 ||
            static_cast<std::size_t>(index) >= choices.size() ||
            choices[static_cast<std::size_t>(index)].disabled)
            return false;
        m_session->SelectChoice(index);
        return true;
    };
    m_services.replayBacklogVoice = [this](const std::uint64_t sequence) {
        const auto* entry = m_session->Backlog().Find(sequence);
        if (!entry || entry->voice.empty()) return false;
        m_runtime->Audio().PlayVoice(entry->voice);
        return true;
    };
    m_services.rollbackBacklog = [](std::uint64_t) { return false; };
    m_services.updateSetting = [this, settings](const std::string_view name, const Variant& value) {
        auto found = settings->find(std::string(name));
        if (found == settings->end()) return false;
        found->second = value.Clone();
        if (const auto* reduced = value.TryGet<bool>(); reduced && name == "reducedMotion")
            SetReducedMotion(*reduced);
        return true;
    };
    m_services.console = m_options.console;
    if (m_options.screens)
        m_services.showNotice = [screens = m_options.screens](const std::string& text, const float seconds) {
            screens->ShowNotice(text, seconds);
            return true;
        };
    m_storyOverlays.clear();
    m_services.defineStoryOverlay = [this](const std::string& route) {
        m_storyOverlays.insert(route);
        return true;
    };

    m_scripts = script::CreateScriptHost(m_services);
    session.SetDialogueAdvanceHandler([this](vn::Dialogue& dialogue) {
        return m_scripts && m_scripts->AdvanceDialogueWait(dialogue);
    });
    script::BindTimelineMarkerEvents(session.Timeline(), [this] { return m_scripts.get(); });
    // Extensions' line filters, as in the Player.
    session.VM().SetLineFilter([this](const vn::LineFilterInput& line) {
        return m_scripts ? m_scripts->FilterLine(line) : std::string(line.text);
    });
    // Extensions' drawing inside the Stage, as in the Player.
    session.Stage().SetScriptDraw([this](const bool front) {
        if (m_scripts)
            m_scripts->RenderRetained(front ? script::RenderPhase::StageFront : script::RenderPhase::StageBack);
    });
    if (Status registered = m_options.actions->RegisterProvider(m_scripts->CreateActionProvider());
        !registered) {
        m_scripts.reset();
        return registered;
    }
    // The game's screens dispatch their buttons on their own dispatcher: an
    // extension's screen (TIPS, the map) runs its Actions there, as in the
    // Player.
    if (m_options.screenActions && m_options.screenActions != m_options.actions) {
        (void)m_options.screenActions->UnregisterProvider("script");
        if (Status registered = m_options.screenActions->RegisterProvider(m_scripts->CreateActionProvider());
            !registered) {
            (void)m_options.actions->UnregisterProvider("script");
            m_scripts.reset();
            return registered;
        }
    }
    session.SetExtensionCommandHandler(
        [this](const vn::Command& command) { return HandleExtensionCommand(command); });
    m_preview = std::make_unique<PreviewSession>(
        session,
        PreviewSessionOptions{.inspectSafety = [this](const vn::Command& command) {
             return InspectOperationSafety(command);
         },
         .resize = m_options.resize,
         .captureExternalState = [this] { return CaptureExternalCheckpoint(); },
         .restoreExternalState = [this](const auto& state) {
             return RestoreExternalCheckpoint(state);
         },
         .validateExternalState = [](const std::shared_ptr<const void>& state) {
             if (!state) return Status::Ok();
             const auto checkpoint = std::static_pointer_cast<const ScriptCheckpoint>(state);
             return checkpoint->captureErrors.empty() ? Status::Ok()
                                                      : Status::Fail(checkpoint->captureErrors);
         }});
    return Status::Ok();
}

void PreviewRuntime::Stop() {
    if (m_scripts && m_options.actions)
        (void)m_options.actions->UnregisterProvider("script");
    if (m_scripts && m_options.screenActions && m_options.screenActions != m_options.actions)
        (void)m_options.screenActions->UnregisterProvider("script");
    m_storyOverlays.clear();
    if (m_session) {
        m_session->Stage().SetScriptDraw({});
        m_session->VM().SetLineFilter({});
    }
    m_scripts.reset();
    m_preview.reset();
    m_session = nullptr;
    m_runtime = nullptr;
}

bool PreviewRuntime::HandleExtensionCommand(const vn::Command& command) {
    // Preview has no name prompt: [input] stores its default and moves on.
    if (command.type == "text_input") {
        m_session->Variables().SetValue(command.Get("variable"), Variant(command.Get("default")),
            command.Get("scope") == "profile" ? vn::VariableScope::Profile
                                              : vn::VariableScope::Session);
        return true;
    }
    // Story [notice]: on the game's screens, as in the Player.
    if (command.type == "notice") {
        if (m_options.screens)
            m_options.screens->ShowNotice(command.Get("text"),
                                          ui::GalgameUI::StoryNoticeSeconds(command.Get("duration")));
        return true;
    }
    if (!m_scripts) return false;
    if (command.type == "action") {
        const Json payload = Json::parse(command.Get("value"), nullptr, false);
        if (payload.is_discarded() || !payload.is_object() || !payload.contains("id") ||
            !payload["id"].is_string())
            return false;
        if (m_options.jsonActionArguments &&
            (!payload.contains("arguments") || !payload["arguments"].is_object()))
            return false;
        ui::ActionInvocation invocation;
        invocation.action = payload["id"].get<std::string>();
        invocation.context.sourceScene = m_session->VM().CurrentScript();
        invocation.context.preview = true;
        if (const auto* typed = command.FindTyped("arguments")) {
            const auto* arguments = typed->AsObject();
            if (!arguments) return false;
            for (const auto& [name, value] : *arguments)
                invocation.arguments.emplace(name, value.Clone());
        } else if (m_options.jsonActionArguments) {
            for (auto argument = payload["arguments"].begin();
                 argument != payload["arguments"].end(); ++argument) {
                auto value = JsonVariant(argument.value());
                if (!value) return false;
                invocation.arguments.emplace(argument.key(), std::move(*value));
            }
        }
        const auto started =
            m_options.actions->Start(std::move(invocation), {.previewSafeMode = true});
        if (!started) {
            if (m_options.actionStartFailed)
                m_options.actionStartFailed(Status::Fail(started.Diagnostics()));
            return false;
        }
        if (m_scripts->HasPendingAction()) m_session->VM().WaitExternal();
        return true;
    }
    const bool handled = m_scripts->InvokeCommand(command);
    if (handled && (m_scripts->HasPendingCommand() || m_scripts->HasPendingAction()))
        m_session->VM().WaitExternal();
    return handled;
}

std::optional<sdk::PreviewSafety> PreviewRuntime::InspectOperationSafety(
    const vn::Command& command) const {
    if (command.type != "action") return std::nullopt;
    const Json payload = Json::parse(command.Get("value"), nullptr, false);
    if (payload.is_discarded() || !payload.is_object() || !payload.contains("id") ||
        !payload["id"].is_string())
        return sdk::PreviewSafety{};
    const auto* descriptor =
        m_options.actions->Catalog().Find(payload["id"].get<std::string>());
    if (!descriptor) return sdk::PreviewSafety{};
    return sdk::PreviewSafety{descriptor->previewSafe, descriptor->deterministic,
                              descriptor->seekSafe, descriptor->rollbackSafe};
}

std::shared_ptr<const void> PreviewRuntime::CaptureExternalCheckpoint() const {
    if (!m_scripts) return {};
    auto checkpoint = std::make_shared<ScriptCheckpoint>();
    checkpoint->commands = m_scripts->CapturePending();
    checkpoint->actions = m_scripts->CapturePendingActions();
    auto extensions = m_scripts->CaptureExtensionState();
    if (extensions) {
        checkpoint->extensions = extensions.TakeValue();
    } else {
        checkpoint->captureErrors = extensions.Diagnostics();
        for (const auto& diagnostic : checkpoint->captureErrors) diag::Emit(diagnostic);
    }
    return checkpoint;
}

Status PreviewRuntime::RestoreExternalCheckpoint(const std::shared_ptr<const void>& opaque) {
    if (!opaque) {
        if (m_scripts) m_scripts->CancelPending();
        return Status::Ok();
    }
    if (!m_scripts) return Status::Fail(m_options.missingScriptHost);
    const auto checkpoint = std::static_pointer_cast<const ScriptCheckpoint>(opaque);
    if (!checkpoint->captureErrors.empty()) return Status::Fail(checkpoint->captureErrors);
    if (Status status = m_scripts->RestoreCheckpoint(checkpoint->commands, checkpoint->actions,
                                                     script::CancellationReason::Load,
                                                     &checkpoint->extensions);
        !status)
        return status;
    return m_scripts->RestoreExtensionState(checkpoint->extensions);
}

PreviewRuntime::StoryBreakpoints PreviewRuntime::SetStoryBreakpoints(
    const std::set<int>& lines) {
    std::set<int> available;
    for (const auto& operation : m_session->VM().CurrentProgram().code)
        if (operation.line > 0) available.insert(operation.line);
    m_session->VM().ClearBreakpoints();
    StoryBreakpoints result;
    for (const int line : lines) {
        if (available.contains(line)) {
            m_session->VM().ToggleBreakpoint(line);
            result.verified.push_back(line);
        } else {
            result.unresolved.push_back(line);
        }
    }
    return result;
}

void PreviewRuntime::SetScriptBreakpoints(std::vector<script::DebugBreakpoint> breakpoints) {
    m_scriptBreakpoints = m_scripts->SetDebugBreakpoints(std::move(breakpoints));
}

void PreviewRuntime::ReapplyScriptBreakpoints() {
    if (m_scripts && !m_scriptBreakpoints.empty())
        (void)m_scripts->SetDebugBreakpoints(m_scriptBreakpoints);
}

std::optional<Json> PreviewRuntime::EvaluateScriptWatches(const Json& expressions) const {
    Json results = Json::array();
    for (const auto& expression : expressions) {
        if (!expression.is_string() || expression.get_ref<const std::string&>().size() > 256)
            return std::nullopt;
        const std::string value = expression.get<std::string>();
        if (const auto result = m_scripts->EvaluateDebugWatch(value))
            results.push_back({{"expression", result->name}, {"value", result->value},
                               {"available", true}});
        else
            results.push_back({{"expression", value}, {"value", "<unavailable>"},
                               {"available", false}});
    }
    return results;
}

Json PreviewRuntime::ScriptCallStack() const {
    Json frames = Json::array();
    for (const auto& frame : m_scripts->CaptureDebugState().frames) {
        Json locals = Json::array();
        for (const auto& local : frame.locals)
            locals.push_back({{"name", local.name}, {"value", local.value}});
        frames.push_back({{"source", frame.source}, {"function", frame.function},
                          {"line", frame.line}, {"locals", std::move(locals)}});
    }
    return frames;
}

void PreviewRuntime::AdvanceScripts(const float deltaSeconds) {
    if (!m_scripts) return;
    script::AdvanceScriptFrame(*m_scripts, deltaSeconds, {}, [this] {
        if (m_session->VM().State() == vn::VMState::WaitingExternal)
            m_session->VM().NotifyExternalDone();
    });
}

void PreviewRuntime::SetReducedMotion(const bool reduced) {
    m_reducedMotion = reduced;
    if (m_settings) (*m_settings)["reducedMotion"] = Variant(reduced);
    if (m_session) m_session->Stage().SetReducedMotion(reduced);
    text::GlyphEffectRegistry::Global().SetReducedMotion(reduced);
}

bool PreviewRuntime::StoryOverlayOpen() const {
    if (!m_session) return false;
    const auto route = m_session->Routes().CurrentModalRoute();
    return !route.empty() && m_storyOverlays.contains(std::string(route));
}

bool PreviewRuntime::ClickAdvancesStory(const ui::GalgameUI& hud) const {
    if (!m_session || m_session->VM().State() == vn::VMState::WaitingChoice) return false;
    return hud.CurrentScreen() == ui::GalgameUI::Screen::HUD || StoryOverlayOpen();
}

void PreviewRuntime::Render(ui::GalgameUI& hud, graphics::Renderer2D& renderer, const bool drawUi) {
    if (m_scripts) m_scripts->RenderRetained(script::RenderPhase::BeforeStage);
    // Captions keep clear of the HUD's message window, as in the Player.
    const auto safe = hud.CaptionSafeArea();
    m_session->Stage().SetCaptionSafeArea(safe.top, safe.bottom, safe.keepClear);
    m_session->Stage().Render();
    if (m_scripts) {
        m_scripts->RenderRetained(script::RenderPhase::AfterStage);
        m_scripts->RenderRetained(script::RenderPhase::BeforeUI);
    }
    if (drawUi) hud.Render(renderer);
    if (m_scripts) m_scripts->RenderRetained(script::RenderPhase::AfterUI);
}

std::string_view VMStateName(const vn::VMState state) {
    switch (state) {
        case vn::VMState::Idle: return "idle";
        case vn::VMState::Running: return "running";
        case vn::VMState::WaitingClick: return "waitingClick";
        case vn::VMState::WaitingChoice: return "waitingChoice";
        case vn::VMState::WaitingTimer: return "waitingTimer";
        case vn::VMState::WaitingVideo: return "waitingVideo";
        case vn::VMState::WaitingExternal: return "waitingExternal";
        case vn::VMState::Paused: return "paused";
        case vn::VMState::Finished: return "finished";
    }
    return "unknown";
}

std::string_view PreviewSeverityName(const sdk::PreviewDiagnosticSeverity severity) {
    switch (severity) {
        case sdk::PreviewDiagnosticSeverity::Info: return "info";
        case sdk::PreviewDiagnosticSeverity::Warning: return "warning";
        case sdk::PreviewDiagnosticSeverity::Error: return "error";
        case sdk::PreviewDiagnosticSeverity::Fatal: return "fatal";
    }
    return "error";
}

ui::DialoguePresentation DialogueView(const RuntimeSession& session,
                                      const std::vector<std::string>& choices,
                                      const vn::GameCatalog* catalog) {
    const auto& dialogue = session.Dialogue().State();
    ui::DialoguePresentation view;
    view.speaker = dialogue.speaker;
    view.text = dialogue.displayText;
    view.chapterTitle = session.VM().Chapter();
    // What the music bus plays, named as the Player's HUD names it: the
    // Story's [bgm] and an extension's ctx.audio.playBGM both count.
    const std::string& playing = session.Audio().CurrentMusicPath();
    const std::string& music = playing.empty() ? session.VM().CurrentBgm() : playing;
    if (!music.empty()) view.musicTitle = session.VM().LocaleText("bgm." + PathStemUtf8(music), PathStemUtf8(music));
    view.choices = choices;
    // Greyed-out options, their reasons and a timed choice's countdown, as
    // the Player shows them.
    if (!choices.empty() && session.VM().Choices().size() == choices.size()) {
        for (const auto& choice : session.VM().Choices()) {
            view.choiceDisabled.push_back(choice.disabled);
            view.choiceReasons.push_back(choice.reason);
        }
        if (const auto& timer = session.VM().ChoiceTimer();
            timer && session.VM().ChoiceTimeoutsEnabled() && timer->totalMs > 0) {
            view.choiceTimed = true;
            view.choiceTimeLeft = static_cast<float>(timer->remainingMs) / static_cast<float>(timer->totalMs);
            view.choiceSecondsLeft = static_cast<int>((timer->remainingMs + 999) / 1000);
        }
    }
    view.effect = dialogue.effect;
    view.effectProgress = dialogue.effectProgress;
    // The Player's reduced motion and the Stage's dressing the HUD follows.
    view.reducedMotion = session.Stage().ReducedMotion();
    const auto dressing = session.Stage().Dressing();
    view.letterbox = dressing.letterbox;
    view.letterboxColor = dressing.letterboxColor;
    view.caption = dressing.captionShown > 0.0f ? dressing.caption : std::string{};
    // No click-wait mark once the Story has finished, as in the Player.
    view.waiting = dialogue.finished && !dialogue.fullText.empty() && choices.empty() &&
                   session.VM().State() != vn::VMState::Finished;
    // The speaker's nameColor and nameStyle, as the Player shows them.
    if (catalog && !view.speaker.empty() && !dialogue.faceCharacter.empty())
        if (const auto* character = catalog->FindCharacter(dialogue.faceCharacter))
            ui::ApplyCharacterNameStyle(view, character->nameColor, character->nameStyle);
    return view;
}

std::vector<std::string> CurrentChoices(const RuntimeSession& session) {
    std::vector<std::string> choices;
    if (session.VM().State() == vn::VMState::WaitingChoice)
        for (const auto& choice : session.VM().Choices()) choices.push_back(choice.text);
    return choices;
}

Json ScalarVariablesJson(const RuntimeSession::GameState& state) {
    Json variables = Json::object();
    for (const auto& [name, value] : state.typedVariables) {
        if (const auto* boolean = value.TryGet<bool>()) variables[name] = *boolean;
        else if (const auto* integer = value.TryGet<std::int64_t>()) variables[name] = *integer;
        else if (const auto* number = value.TryGet<double>()) variables[name] = *number;
        else if (const auto* text = value.TryGet<std::string>()) variables[name] = *text;
    }
    return variables;
}

Json RuntimeSnapshotJson(const RuntimeSession::GameState& state, const std::size_t itemLimit,
                         const ui::BehaviorRuntimeState& behavior,
                         const std::string_view behaviorSource) {
    const auto trackPayload = [](const audio::AudioEngine::TrackState& track) {
        return Json{{"path", track.path}, {"loop", track.loop}, {"playing", track.playing},
                    {"playbackFrame", track.playbackFrame}};
    };
    Json routes = {{"stack", Json::array()},
                   {"modals", Json::array()},
                   {"stackCount", state.routes.stack.size()},
                   {"modalCount", state.routes.modals.size()},
                   {"truncated", state.routes.stack.size() > itemLimit ||
                                     state.routes.modals.size() > itemLimit}};
    for (std::size_t index = 0; index < std::min(state.routes.stack.size(), itemLimit); ++index)
        routes["stack"].push_back(state.routes.stack[index]);
    for (std::size_t index = 0; index < std::min(state.routes.modals.size(), itemLimit); ++index)
        routes["modals"].push_back(state.routes.modals[index]);

    Json playbacks = Json::array();
    for (std::size_t index = 0; index < std::min(state.timelines.size(), itemLimit); ++index) {
        const auto& playback = state.timelines[index];
        playbacks.push_back({{"handle", playback.handle},
                             {"clipId", playback.clip.ToString()},
                             {"position", playback.position},
                             {"speed", playback.speed},
                             {"loopIteration", playback.loopIteration},
                             {"playing", playback.Active()},
                             {"awaiting", playback.awaiting}});
    }

    Json fibers = Json::array();
    for (std::size_t index = 0; index < std::min(behavior.fibers.size(), itemLimit); ++index) {
        const auto& fiber = behavior.fibers[index];
        fibers.push_back(
            {{"id", fiber.id},
             {"entryNodeId", fiber.entry.Empty() ? Json(nullptr) : Json(fiber.entry.ToString())},
             {"currentNodeId",
              fiber.current.Empty() ? Json(nullptr) : Json(fiber.current.ToString())},
             {"continuationDepth", fiber.continuation.size()},
             {"delayRemaining", fiber.delayRemaining},
             {"actionExecution", fiber.actionExecution},
             {"animationHandle", fiber.animationHandle}});
    }
    Json actions = Json::array();
    for (std::size_t index = 0; index < std::min(behavior.actions.size(), itemLimit); ++index) {
        const auto& action = behavior.actions[index];
        actions.push_back({{"execution", action.execution},
                           {"action", action.invocation.action},
                           {"providerId", action.providerId},
                           {"providerHandle", action.providerHandle}});
    }
    const std::size_t activeTrackCount = static_cast<std::size_t>(state.audio.music.playing) +
                                         static_cast<std::size_t>(state.audio.voice.playing) +
                                         static_cast<std::size_t>(state.audio.ambience.playing);
    return Json{{"schemaRevision", 1},
                {"stage",
                 {{"background", state.stage.background},
                  {"previousBackground", state.stage.previousBackground},
                  {"backgroundFade", state.stage.backgroundFade},
                  {"camera",
                   {{"x", state.stage.cameraX},
                    {"y", state.stage.cameraY},
                    {"zoom", state.stage.cameraZoom}}},
                  {"shakeActive", state.stage.shakeRemaining > 0.0f},
                  {"screenEffectCount", state.stage.screenEffects.size()},
                  {"actorCount", state.stage.actors.size()},
                  {"layerCount", state.stage.layers.size()},
                  {"tweenCount", state.stage.tweens.size()}}},
                {"audio",
                 {{"activeTrackCount", activeTrackCount},
                  {"musicQueue", [&state] {
                       nlohmann::json queue = nlohmann::json::array();
                       for (const auto& cue : state.audio.musicQueue) queue.push_back(cue.path);
                       return queue;
                   }()},
                  {"mainVolume", state.audio.mainVolume},
                  {"musicVolume", state.audio.musicVolume},
                  {"voiceVolume", state.audio.voiceVolume},
                  {"sfxVolume", state.audio.sfxVolume},
                  {"ambienceVolume", state.audio.ambienceVolume},
                  {"music", trackPayload(state.audio.music)},
                  {"voice", trackPayload(state.audio.voice)},
                  {"ambience", trackPayload(state.audio.ambience)}}},
                {"timelines",
                 {{"playbackCount", state.timelines.size()},
                  {"truncated", state.timelines.size() > itemLimit},
                  {"playbacks", std::move(playbacks)}}},
                {"routes", std::move(routes)},
                {"behavior",
                 {{"source", behaviorSource},
                  {"fiberCount", behavior.fibers.size()},
                  {"actionCount", behavior.actions.size()},
                  {"fibersTruncated", behavior.fibers.size() > itemLimit},
                  {"actionsTruncated", behavior.actions.size() > itemLimit},
                  {"fibers", std::move(fibers)},
                  {"actions", std::move(actions)}}}};
}

}  // namespace px::preview
