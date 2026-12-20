#include "Applications/Player/PlayerAppInternal.h"

#include "Engine/VN/Runtime/StoryLabels.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <optional>
#include <utility>

namespace px::player {

void PlayerApp::BeginRuntimeIrPreload() {
    if (!m_session || !m_script.ends_with(".pxir")) return;
    if (m_runtimePreload.valid()) {
        m_runtimePreload.wait();
        try {
            (void)m_runtimePreload.get();
        } catch (const std::exception& error) {
            PX_LOG_WARN("Discarding failed Runtime IR preload: {}",
                        error.what());
        }
    }
    m_runtimePreloadPath = m_script;
    PX_LOG_INFO("Player Runtime IR preload started script={}", m_script);
    try {
        auto prepare = [session = m_session.get(), path = m_script] {
                const auto started = std::chrono::steady_clock::now();
                auto program = session->PrepareRuntimeIr(path);
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started);
                PX_LOG_INFO(
                    "Player Runtime IR preload finished script={} ms={} operations={}",
                    path, elapsed.count(), program ? program->code.size() : 0);
                return program;
            };
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        std::promise<std::shared_ptr<const vn::Program>> prepared;
        m_runtimePreload = prepared.get_future();
        prepared.set_value(prepare());
#else
        m_runtimePreload = std::async(std::launch::async, std::move(prepare));
#endif
    } catch (const std::exception& error) {
        m_runtimePreloadPath.clear();
        PX_LOG_WARN(
            "Player Runtime IR preload could not start; New Game will load synchronously: {}",
            error.what());
    }
}

bool PlayerApp::TitleVisualsReady() {
    if (!m_titlePreloadBatch) return true;
    const auto progress = m_runtime.Assets().TexturePreloadProgress(m_titlePreloadBatch);
    return !progress.valid || progress.Finished();
}

void PlayerApp::FinishBootPresentation() {
    if(m_appState!=AppState::BootSplash)return;
    std::optional<StoryStart> storyStart=std::exchange(m_devStart,std::nullopt);
    if(!storyStart&&!m_storyStartRequest.empty()){
        storyStart=ReadStoryStart();
        if(!storyStart&&!m_storyStartRequest.empty())return;  // not written yet
    }
    if(!storyStart){
        if(!TitleVisualsReady())return;
        BeginPresentationTransition(m_titleTransition);
    }
    if(!m_session->Routes().Replace(m_boot.startRoute)){m_quitRequested=true;return;}
    const auto routeStatus = m_session->Routes().SetFallbackTransition(
        {m_routeTransition.preset, m_routeTransition.duration});
    if (!routeStatus) {
        for (const auto& diagnostic : routeStatus.Diagnostics()) diag::Emit(diagnostic);
        m_quitRequested = true;
        return;
    }
    for (const auto& [pair, transition] : m_routeTransitionOverrides) {
        const auto separator = pair.find('\n');
        if (separator == std::string::npos) continue;
        const auto status = m_session->Routes().SetDefaultTransition(
            std::string_view(pair).substr(0, separator),
            std::string_view(pair).substr(separator + 1),
            {transition.preset, transition.duration});
        if (!status) {
            for (const auto& diagnostic : status.Diagnostics()) diag::Emit(diagnostic);
            m_quitRequested = true;
            return;
        }
    }
    m_appState=AppState::Title;
    if (storyStart) {
        StartAtStoryPosition(*storyStart);
        return;
    }
    if (!TitleBgmPath().empty()) {
        const auto handle=m_runtime.Audio().PlayBGM(TitleBgmPath(),true,500);
        if(m_runtime.Audio().Status(handle)==audio::PlaybackStatus::Failed)
            PX_LOG_ERROR("Player title BGM failed path={}",TitleBgmPath());
        else
            PX_LOG_INFO("Player title BGM started path={} handle={}",TitleBgmPath(),handle.value);
    }
    PX_LOG_INFO("Player presentation ready route={}", m_boot.startRoute);
    // While the title idles, decode the screens players open first so their
    // first appearance does not wait on image decoding.
    for (const std::string_view route : {"hud", "save", "load", "settings", "backlog"}) {
        if (!m_boot.routeScenes.contains(std::string(route))) continue;
        auto images = m_ui.RouteImageDependencies(route);
        if (!images) continue;
        for (const auto& path : images.Value())
            m_runtime.Assets().PreloadTexture(path, graphics::AssetPreloadPriority::Low);
    }
}

void PlayerApp::BeginPresentationTransition(
    const PresentationTransition& transition) {
    if (m_uiTransitionStartedThisFrame || !m_uiEffects) return;
    const auto handle = m_runtime.Renderer().PlayScreenEffect(
        transition.preset, transition.duration, nullptr, true);
    if (handle) m_uiTransitionStartedThisFrame = true;
}

void PlayerApp::SplashFrame(const float dt) {
    if(!m_splash||m_splash->Completed()){FinishBootPresentation();return;}
    Input& input=m_runtime.GetInput();
    int width=0,height=0;m_runtime.Renderer().GetLogicalSize(width,height);
    const bool skip=input.LeftClick()||input.KeyPressed(SDL_SCANCODE_RETURN)||
        input.KeyPressed(SDL_SCANCODE_ESCAPE)||input.KeyPressed(SDL_SCANCODE_SPACE);
    (void)m_splash->Context().Update(input,width,height,dt);
    const std::uint64_t previousPresentation = m_splash->PresentationGeneration();
    m_splash->Update(dt,skip);
    if(!m_splash->Completed()){
        if (m_splash->PresentationGeneration() != previousPresentation) {
            if (previousPresentation > 0) {
                // The new scene installs only after its texture batch is ready;
                // capture the preceding presented frame for the crossfade.
                const std::size_t index = m_splash->CurrentIndex();
                PresentationTransition transition = m_splashTransition;
                if (index == 1 && !m_splashTransitionConfigured)
                    transition.duration = 0.5f;
                if (index < m_splashTransitionOverrides.size()) {
                    const auto& authored = m_splashTransitionOverrides[index];
                    if (authored.preset) transition.preset = *authored.preset;
                    if (authored.duration) transition.duration = *authored.duration;
                }
                BeginPresentationTransition(transition);
            }
            Input neutral;
            neutral.InjectFrame(-1000.0f,-1000.0f,false);
            (void)m_splash->Context().Update(neutral,width,height,0.0f);
        }
        m_splash->Context().Render(m_runtime.Renderer());
        return;
    }
    // The route callback runs during Update(). Arrange and draw the title in
    // this same frame so the clear colour never flashes between splash/title.
    FinishBootPresentation();
    Input neutral;
    neutral.InjectFrame(-1000.0f,-1000.0f,false);
    (void)m_ui.Update(neutral,width,height,0.0f);
    RenderUIWithScripts();
}

void PlayerApp::StartGame() {
    if(m_appState!=AppState::Title||m_gameStartTransitionActive)return;
    m_gameStartTransitionActive=true;
    m_variablesQuiet=true;
    m_gameStartTransitionCommitted=false;
    m_gameStartTransitionElapsed=0.0f;
    if(!TitleBgmPath().empty())m_runtime.Audio().StopBGM(1000);
}

bool PlayerApp::CommitStartGame() {
    // An authored title button can remain alive until the HUD route commits.
    // Ignore a duplicate click/action delivered during that transition rather
    // than resetting an already-started runtime program.
    if (m_appState != AppState::Title) return false;
    ResetStoryVariables();
    m_session->Backlog().Clear();
    m_autoMode = m_skipMode = m_hudHidden = false;
    m_storyEndHandled = false;
    m_textInput.reset();
    (void)m_ui.UpdateUiData("input.visible", Variant(false));
    SetStoryAuto(std::nullopt);
    m_skipDisabled = false;
    m_hudFadeSnap = true;
    m_storyHudVisible = false;
    m_nvlMode = false;
    m_nvlLines.clear();
    m_rollback.clear();
    m_lastBacklogSequence = m_session->Backlog().LastSequence();
    // The routes before the Story runs: its first commands may open a screen
    // ([ui route=chapter operation=push]), which goes over the HUD below.
    const ui::RouteState routesBefore = m_session->Routes().CaptureState();
    m_playtimeBaseMs = 0;
    m_playtimeStartedAtMs = m_runtime.GetClock().NowMs();
    // A new game: the extensions' saved state starts over too, as their
    // entries left it, not where the last game (or a loaded save) was.
    if (m_scriptHost && m_initialExtensionState) {
        if (const Status reset = m_scriptHost->RestoreExtensionState(*m_initialExtensionState); !reset)
            for (const auto& diagnostic : reset.Diagnostics()) diag::Emit(diagnostic);
    }
    if (m_script.ends_with(".pxir")) {
        bool started = false;
        if (m_runtimePreload.valid() && m_runtimePreloadPath == m_script) {
            const auto waiting = std::chrono::steady_clock::now();
            try {
                auto program = m_runtimePreload.get();
                const auto waited =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - waiting);
                PX_LOG_INFO(
                    "Player Runtime IR preload consumed script={} waitMs={}",
                    m_script, waited.count());
                started = m_session->StartPreparedRuntimeIr(
                    std::move(program), m_script, /*resetVariables=*/false);
            } catch (const std::exception& error) {
                PX_LOG_ERROR("Player Runtime IR preload failed: {}", error.what());
                started = m_session->StartRuntimeIr(
                    m_script, /*resetVariables=*/false);
            }
        } else {
            started = m_session->StartRuntimeIr(
                m_script, /*resetVariables=*/false);
        }
        if (!started) {
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXPLAYER5006",
                .category = "Player.Boot",
                .message = "Compiled Story Runtime IR could not be loaded",
                .details = m_script});
            m_quitRequested = true;
            return false;
        }
    } else {
        m_session->VM().LoadScript(m_script);
    }
    if (!m_pendingStoryEntry.empty()) {
        std::string entry = std::exchange(m_pendingStoryEntry, {});
        // A scene by its id, a label, or scene:label, as the compiler names
        // them (pxscene.entry/label.<hash>) or as written.
        if (const auto resolved = vn::ResolveStoryLabel(m_session->VM().CurrentProgram(), entry))
            entry = *resolved;
        if (m_session->VM().CurrentProgram().LabelIndex(entry) >= 0) {
            m_session->Stage().ClearAll();
            m_session->Dialogue().Clear();
            m_session->Backlog().Clear();
            m_runtime.Audio().StopVoice();
            m_runtime.Audio().StopAmbience(0);
            m_runtime.Audio().StopBGM(0);
            if (!m_session->VM().RestartAtLabel(entry)) {
                PX_LOG_ERROR("Player could not start story entry label={}", entry);
                return false;
            } else {
                PX_LOG_INFO("Player started story entry label={}", entry);
            }
        } else {
            PX_LOG_ERROR("Player story entry label does not exist label={}", entry);
            return false;
        }
    }
    if (m_scriptHost) m_scriptHost->Emit("scenario.started", VariantObject{{"resource", m_script}});
    m_appState = AppState::Game;
    // Screens the Story opened before the HUD was there: a replaced base
    // and pushed routes go over the HUD, then its menus, so a chapter card
    // that is the Story's first command shows (and closes back to the HUD).
    const ui::RouteState routesAfter = m_session->Routes().CaptureState();
    std::vector<std::string> storyRoutes;
    if (!routesBefore.stack.empty() && routesAfter.stack.size() >= routesBefore.stack.size()) {
        const std::size_t base = routesBefore.stack.size() - 1;
        if (routesAfter.stack[base] != routesBefore.stack[base]) storyRoutes.push_back(routesAfter.stack[base]);
        storyRoutes.insert(storyRoutes.end(), routesAfter.stack.begin() + static_cast<std::ptrdiff_t>(base + 1),
                           routesAfter.stack.end());
    }
    std::vector<std::string> storyModals;
    if (routesAfter.modals.size() > routesBefore.modals.size())
        storyModals.assign(routesAfter.modals.begin() + static_cast<std::ptrdiff_t>(routesBefore.modals.size()),
                           routesAfter.modals.end());
    if (!storyRoutes.empty() || !storyModals.empty()) (void)m_session->Routes().RestoreState(routesBefore);
    if (const Status routed = m_session->Routes().Replace(
            "hud", {.preset = "none"}); !routed) {
        for (const auto& diagnostic : routed.Diagnostics()) diag::Emit(diagnostic);
        m_quitRequested = true;
        return false;
    }
    for (const auto& route : storyRoutes)
        if (const Status pushed = m_session->Routes().Push(route, {.preset = "none"}); !pushed)
            for (const auto& diagnostic : pushed.Diagnostics()) diag::Emit(diagnostic);
    for (const auto& route : storyModals)
        if (const Status shown = m_session->Routes().ShowModal(route, {.preset = "none"}); !shown)
            for (const auto& diagnostic : shown.Diagnostics()) diag::Emit(diagnostic);
    EmitStateRestored("start");
    PX_LOG_INFO("Player game started script={}", m_script);
    return true;
}

void PlayerApp::ResetStoryVariables() {
    m_session->Variables().Reset(false);
    for (const auto& v : m_catalog.Variables()) {
        if (v.scope == vn::CatalogVariable::Scope::Profile) {
            const Variant* stored = m_profile.Variable(v.name);
            m_session->Variables().SetValue(
                v.name, stored ? stored->Clone() : v.typedDefault.Clone(),
                vn::VariableScope::Profile);
        } else {
            m_session->Variables().SetValue(
                v.name, v.typedDefault.Clone(), vn::VariableScope::Session);
        }
    }
}

// The awaited request, once written. A request that never comes, or is not
// one, is given up (m_storyStartRequest cleared) and the game opens its title.
std::optional<PlayerApp::StoryStart> PlayerApp::ReadStoryStart() {
    const std::string path = m_storyStartRequest;
    std::error_code error;
    if (!std::filesystem::exists(px::PathFromUtf8(path), error)) {
        if (SDL_GetTicks() - m_storyStartAwaitedSince < 60'000) return std::nullopt;
        PX_LOG_WARN("PRISMATIX_START_AT was not written; the game starts at its title: {}", path);
        m_storyStartRequest.clear();
        return std::nullopt;
    }
    m_storyStartRequest.clear();
    std::ifstream file(px::PathFromUtf8(path), std::ios::binary);
    auto start = ParseStoryStart(nlohmann::json::parse(file, nullptr, false));
    if (!start) {
        PX_LOG_WARN("PRISMATIX_START_AT is not a Story start request; the game starts at its title: {}", path);
        return std::nullopt;
    }
    return start;
}

std::optional<PlayerApp::StoryStart> PlayerApp::ParseStoryStart(const nlohmann::json& request) {
    StoryStart start;
    if (request.is_object() && request.value("operation", nlohmann::json()).is_string() &&
        request.value("attempts", nlohmann::json()).is_array()) {
        start.operation = request["operation"].get<std::string>();
        start.result = request.value("result", std::string{});
        for (const auto& attempt : request["attempts"]) {
            if (!attempt.is_object() || !attempt.value("from", nlohmann::json()).is_string()) continue;
            StoryStart::Attempt parsed{.from = attempt["from"].get<std::string>()};
            for (const auto& choice : attempt.value("choices", nlohmann::json::array()))
                if (choice.is_number_integer()) parsed.choices.push_back(choice.get<int>());
            start.attempts.push_back(std::move(parsed));
        }
    }
    if (start.operation.empty() || start.attempts.empty()) return std::nullopt;
    return start;
}

// Replays the story to the requested operation in one go, with nothing drawn:
// fast-forward lands every background, character and tween in its final
// state, voices and one-shot sounds are not played, a [video] is passed, and
// the Story's own variables and choices are what playing there produces. The
// first attempt that reaches the operation wins; when none does, the story
// plays from the last attempt's start (its scene's first line).
void PlayerApp::StartAtStoryPosition(const StoryStart& request) {
    MarkBoot("startRequest");
    const auto started = std::chrono::steady_clock::now();
    auto& vm = m_session->VM();
    vm.SetFastForward(true);
    vm.SetPassWaits(true, [this] {
        if (!m_scriptHost) return false;
        (void)m_scriptHost->CancelPendingCommands(script::CancellationReason::Skip);
        return !m_scriptHost->HasPendingCommand() && !m_scriptHost->HasPendingAction();
    });
    nlohmann::json result{{"operation", request.operation}, {"reached", false}};
    // The development session's Story debugger looks away while the story is
    // started and replayed (nothing it would stop on is really played), then
    // looks at the line the game opens at.
    auto* debugger = m_dev ? m_dev->StoryDebuggerIfAny() : nullptr;
    if (debugger) debugger->Attach(nullptr);
    bool pausedAtTarget = false;
    const bool committed = CommitStartGame();
    const auto& code = vm.CurrentProgram().code;
    const auto codeIndex = [&code](const std::string& operation) {
        const auto found = std::ranges::find(code, operation, &vn::Command::operationId);
        return found == code.end() ? -1 : static_cast<int>(found - code.begin());
    };
    const auto resetStory = [this] {
        if (m_scriptHost) (void)m_scriptHost->CancelPendingCommands(script::CancellationReason::Skip);
        m_session->Stage().ClearAll();
        m_session->Dialogue().Clear();
        m_session->Backlog().Clear();
        m_runtime.Audio().StopVoice();
        m_runtime.Audio().StopAmbience(0);
        m_runtime.Audio().StopBGM(0);
        ResetStoryVariables();
        SetStoryAuto(std::nullopt);
        m_nvlMode = false;
        m_nvlLines.clear();
        m_storyHudVisible = false;
    };
    const int target = committed ? codeIndex(request.operation) : -1;
    std::string reason = !committed ? "the game did not start"
        : target < 0 ? "the compiled story has no operation " + request.operation : "";
    int reached = -1;
    for (std::size_t index = 0; target >= 0 && index < request.attempts.size(); ++index) {
        const auto& attempt = request.attempts[index];
        const int from = codeIndex(attempt.from);
        if (from < 0 || from > target) continue;
        resetStory();
        (void)vm.RestartAt(from, /*run=*/false);
        std::size_t consumed = 0;
        const auto status = vm.ReplayCompiledProgramAt(target, attempt.choices, &consumed);
        if (status == vn::ProgramSeekStatus::Applied) {
            // A target that does not wait itself ([bg], a character) is
            // passed on to the line the story shows next (below).
            pausedAtTarget = vm.State() == vn::VMState::Paused;
            reached = static_cast<int>(index);
            result["choices"] = std::vector<int>(attempt.choices.begin(),
                attempt.choices.begin() + static_cast<std::ptrdiff_t>(consumed));
            break;
        }
        reason = status == vn::ProgramSeekStatus::ChoicePathRequired ? "a choice on the way needs another option"
            : status == vn::ProgramSeekStatus::UnsupportedBlockingState ? "an extension command on the way did not finish"
            : status == vn::ProgramSeekStatus::UnsafeOperation ? "an operation on the way cannot be replayed"
            : "the story does not reach it from there";
    }
    vm.SetPassWaits(false);
    vm.SetFastForward(false);
    if (debugger) debugger->Attach(m_session.get());
    // A breakpoint on the line opened at stops the story there, also when
    // that line does not wait ([bg], [show], [set]) and ran on the way.
    const bool stopped = reached >= 0 && debugger && debugger->StopAtOpenedLine(target);
    if (pausedAtTarget && !stopped) vm.DebugContinue();
    if (committed && reached < 0) {
        // The last start is the scene's own first line: play from there.
        const int from = codeIndex(request.attempts.back().from);
        resetStory();
        if (from >= 0) (void)vm.RestartAt(from);
        result["from"] = request.attempts.back().from;
    } else if (reached >= 0) {
        result["reached"] = true;
        result["from"] = request.attempts[static_cast<std::size_t>(reached)].from;
    }
    if (!reason.empty() && reached < 0) result["reason"] = reason;
    m_session->Stage().SettleTransitions();
    m_rollback.clear();
    m_lastBacklogSequence = m_session->Backlog().LastSequence();
    m_hudFadeSnap = true;
    MarkBoot("storyPosition");
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
    result["durationMs"] = elapsed;
    PX_LOG_INFO("Player started at a Story position operation={} reached={} durationMs={}",
                request.operation, reached >= 0, elapsed);
    // Written once the first frame at the position is on screen
    // (FinishBootTimeline), with the boot timeline.
    m_storyStartOutcome.emplace(request.result, std::move(result));
}

void PlayerApp::GameStartTransitionFrame(const float dt,
                                         const std::uint64_t now) {
    constexpr float duration=0.8f;
    // Capped like screen effects: the frame that commits the start loads the
    // story and its first images, and must not swallow the fade-in.
    m_gameStartTransitionElapsed+=std::clamp(dt,0.0f,1.0f/30.0f);
    int width=0,height=0;
    m_runtime.Renderer().GetLogicalSize(width,height);
    float alpha=1.0f;
    if(!m_gameStartTransitionCommitted){
        // Keep the authored title intact while it fades to black. Input is
        // intentionally not updated, so a second click cannot leak through.
        RenderUIWithScripts();
        alpha=std::clamp(m_gameStartTransitionElapsed/duration,0.0f,1.0f);
        if(m_gameStartTransitionElapsed>=duration){
            if (CommitStartGame()) {
                m_gameStartTransitionCommitted=true;
                m_gameStartTransitionElapsed=0.0f;
                alpha=1.0f;
            } else {
                // A replay/flowchart target can become stale after content is
                // rebuilt. Return to the still-mounted title route instead of
                // silently starting the story from its first instruction.
                m_gameStartTransitionActive=false;
                m_gameStartTransitionCommitted=false;
                m_gameStartTransitionElapsed=0.0f;
                alpha=0.0f;
                if (!m_quitRequested && !TitleBgmPath().empty()) {
                    (void)m_runtime.Audio().PlayBGM(TitleBgmPath(),true,300);
                }
            }
        }
    }else{
        GameFrame(dt,now);
        alpha=1.0f-std::clamp(m_gameStartTransitionElapsed/duration,0.0f,1.0f);
        if(m_gameStartTransitionElapsed>=duration){
            m_gameStartTransitionActive=false;
            m_gameStartTransitionCommitted=false;
            m_gameStartTransitionElapsed=0.0f;
            alpha=0.0f;
        }
    }
    if(alpha>0.0f){
        const float eased=alpha*alpha*(3.0f-2.0f*alpha);
        m_runtime.Renderer().DrawRect(
            Rect{0,0,static_cast<float>(width),static_cast<float>(height)},
            Color{0,0,0,static_cast<std::uint8_t>(std::lround(eased*255.0f))});
    }
}

void PlayerApp::PlayMotionMarker(const sdk::MotionAudioMarker& marker) {
    if (!m_runtime.VFS().Exists(marker.audio)) {
        diag::Diagnostic diagnostic{.severity=diag::Severity::Warning,
            .code="PXPLAYERMOTION1001", .category="Player.Motion",
            .message="Motion audio marker resource is missing: "+marker.audio};
        diagnostic.source.path=marker.audio;
        diag::Emit(diagnostic);
        return;
    }
    if (marker.bus == sdk::MotionAudioBus::Voice)
        m_runtime.Audio().PlayVoice(marker.audio);
    else
        m_runtime.Audio().PlaySE(marker.audio);
}

}  // namespace px::player
