// WasmPreview: construction, resizing, ticks, frame capture and the
// compiled project's presentation (canvas, UI routes, strings and fonts).
#include "Applications/PreviewWasm/WasmPreview.h"
#include "Engine/UI/Binding.h"
#include "Engine/Text/LanguageTag.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/DirectionSettings.h"

#if defined(__EMSCRIPTEN__)
#include <SDL3/SDL_hints.h>
#endif

namespace px::preview_wasm {

std::string_view PreviewStatusName(const px::sdk::PreviewSessionStatus status) {
    switch (status) {
        case px::sdk::PreviewSessionStatus::Applied: return "applied";
        case px::sdk::PreviewSessionStatus::Patched: return "patched";
        case px::sdk::PreviewSessionStatus::Restarted: return "restarted";
        case px::sdk::PreviewSessionStatus::Running: return "running";
        case px::sdk::PreviewSessionStatus::Paused: return "paused";
        case px::sdk::PreviewSessionStatus::Advanced: return "advanced";
        case px::sdk::PreviewSessionStatus::ChoiceSelected: return "choiceSelected";
        case px::sdk::PreviewSessionStatus::StorySeeked: return "storySeeked";
        case px::sdk::PreviewSessionStatus::TimelineApplied: return "timelineApplied";
        case px::sdk::PreviewSessionStatus::TimelineSeeked: return "timelineSeeked";
        case px::sdk::PreviewSessionStatus::CheckpointCaptured: return "checkpointCaptured";
        case px::sdk::PreviewSessionStatus::CheckpointRestored: return "checkpointRestored";
        case px::sdk::PreviewSessionStatus::Resized: return "resized";
        case px::sdk::PreviewSessionStatus::Ticked: return "ticked";
        case px::sdk::PreviewSessionStatus::InvalidArgument: return "invalidArgument";
        case px::sdk::PreviewSessionStatus::NotReady: return "notReady";
        case px::sdk::PreviewSessionStatus::RevisionConflict: return "revisionConflict";
        case px::sdk::PreviewSessionStatus::RuntimeRejected: return "runtimeRejected";
        case px::sdk::PreviewSessionStatus::ChoicePathRequired: return "choicePathRequired";
        case px::sdk::PreviewSessionStatus::UnsafeOperation: return "unsafeOperation";
        case px::sdk::PreviewSessionStatus::UnsupportedAsync: return "unsupportedAsync";
        case px::sdk::PreviewSessionStatus::UnknownCheckpoint: return "unknownCheckpoint";
        case px::sdk::PreviewSessionStatus::TimelineRejected: return "timelineRejected";
        case px::sdk::PreviewSessionStatus::Finished: return "finished";
    }
    return "unknown";
}

Json PreviewDiagnosticJson(
    const px::sdk::PreviewSessionDiagnostic& diagnostic,
    const std::string_view fallbackDocumentId) {
    const std::string documentId = diagnostic.source.resourceId.empty()
        ? std::string(fallbackDocumentId)
        : diagnostic.source.resourceId;
    return {{"severity", px::preview::PreviewSeverityName(diagnostic.severity)},
            {"code", diagnostic.code},
            {"category", diagnostic.category},
            {"message", diagnostic.message},
            {"details", diagnostic.details},
            {"source",
             {{"documentId", documentId},
              {"resourceId", diagnostic.source.resourceId},
              {"path", diagnostic.source.path},
              {"blockId", diagnostic.source.nodeId},
              {"nodeId", diagnostic.source.nodeId},
              {"property", diagnostic.source.property},
              {"line", diagnostic.source.line},
              {"column", diagnostic.source.column},
              {"endLine", diagnostic.source.endLine},
              {"endColumn", diagnostic.source.endColumn},
              {"operation", diagnostic.operationIndex}}},
            {"documentId", diagnostic.documentId.empty()
                               ? documentId : diagnostic.documentId},
            {"sourceId", diagnostic.sourceId},
            {"operationId", diagnostic.operationId},
            {"quickFix", diagnostic.quickFix},
            {"hint", diagnostic.hint},
            {"cause", diagnostic.cause}};
}

WasmPreview::WasmPreview(const char* optionsUtf8) {
    Json options = Json::parse(optionsUtf8 ? optionsUtf8 : "{}", nullptr,
                               false);
    if (options.is_discarded() || !options.is_object()) options = Json::object();
    px::RuntimeConfig config;
    // "memory" draws each frame into an RGBA buffer the host reads with
    // px_preview_frame (SDL's dummy video driver and its software
    // renderer; audio advances with the ticks), so the module never
    // touches the DOM and can run in a Web Worker. "canvas" (the
    // default) draws into a page canvas with WebGL and plays audio.
    m_memorySurface = options.value("surface", std::string("canvas")) == "memory";
    const std::string canvasSelector =
        options.value("canvasSelector", std::string("#canvas"));
    const bool validCanvasSelector = m_memorySurface ||
        (canvasSelector.size() >= 2 && canvasSelector.size() <= 129 &&
         canvasSelector.front() == '#' &&
         std::isalpha(static_cast<unsigned char>(canvasSelector[1])) &&
         std::all_of(canvasSelector.begin() + 2, canvasSelector.end(),
                     [](const unsigned char value) {
                         return std::isalnum(value) || value == '_' ||
                                value == '-';
                     }));
    if (!validCanvasSelector) {
        m_protocol.Emit(
            "crashed",
            Json{{"code", "PXWASM-CANVAS-001"},
                 {"message", "Preview canvas selector is invalid."},
                 {"recoverable", true}}
                .dump());
        return;
    }
#if defined(__EMSCRIPTEN__)
    if (m_memorySurface) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
    } else {
        SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR,
                    canvasSelector.c_str());
        SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT,
                    canvasSelector.c_str());
    }
#endif
    config.title = "PrismatiX Studio Preview";
    config.width = std::max(1, options.value("width", 1280));
    config.height = std::max(1, options.value("height", 720));
    config.logicalWidth = std::max(1, options.value("logicalWidth", 1280));
    config.logicalHeight = std::max(1, options.value("logicalHeight", 720));
    config.resizable = true;
    config.asyncAssetPreload = false;
    config.mountDirs = {"/project"};
    config.mountArchives.clear();
    // The memory surface has no audio output: playback advances with
    // the host's ticks rather than a dummy device's ~48 Hz timer, so an
    // idle or paused preview runs nothing between ticks.
    config.audioFollowsFrames = m_memorySurface;
    if (!m_runtime.Init(config)) {
        m_protocol.Emit(
            "crashed",
            Json{{"code", "PXWASM-STARTUP-001"},
                 {"message", "SDL WASM preview runtime could not initialize."},
                 {"recoverable", true}}
                .dump());
        return;
    }
    m_session = std::make_unique<px::RuntimeSession>(
        px::RuntimeSession::Services{m_runtime.VFS(), m_runtime.Audio(),
                                     m_runtime.Renderer(),
                                     m_runtime.Assets()});
    m_hud.SetTextRenderer(&m_runtime.Renderer());
    m_hud.SetBehaviorVariableAccess(
        [this](const std::string_view name) -> std::optional<px::Variant> {
            const auto* value = m_session->Variables().GetValue(name);
            return value ? std::optional<px::Variant>{value->Clone()}
                         : std::nullopt;
        },
        [this](const std::string_view name, const px::Variant& value) {
            m_session->Variables().SetValue(
                std::string(name), value.Clone(),
                px::vn::VariableScope::Session);
            return px::Status::Ok();
        });
    m_hud.SetExternalAnimationServices(
        [this](const std::string_view path) {
            return m_session->PlayAnimationAsset(std::string(path));
        },
        [this](const std::uint64_t handle) {
            return m_session->Timeline().Playing(handle);
        });
    m_session->SetUIStateHandler(
        [this] { return m_hud.CaptureRuntimeState(); },
        [this](const px::ui::UIRuntimeState& state) {
            return m_hud.RestoreRuntimeState(state);
        });
    m_session->SetAnimationTargetHandler(
        px::animation::TargetKind::UI,
        [this](const auto& binding, const px::Variant& value) {
            return m_hud.ApplyAnimationProperty(binding, value);
        });
    m_session->SetAnimationTargetHandler(
        px::animation::TargetKind::Text,
        [this](const auto& binding, const px::Variant& value) {
            return m_hud.ApplyAnimationProperty(binding, value);
        });
    for (const std::string_view route :
         {"title", "hud", "game", "save", "load", "saveload",
          "settings", "backlog", "gallery"})
        (void)EnsurePreviewRoute(route);
    m_session->SetRoutePresentationHandler(
        [this](const std::string_view route,
               const std::string_view operation) {
            PresentPreviewRoute(route, operation);
        });
    m_hud.SetActionSink([this](const px::ui::GalgameAction& action) {
        const auto status = ExecuteUiAction(action.command, action.argument);
        if (!status)
            EmitStatusDiagnostics(status, "PXWASM-UI-ACTION-001");
    });
    const auto previewAction = [this](
                                   const px::ui::ActionInvocation& invocation) {
        m_lastUiAction = invocation.action;
        const auto status = ExecuteUiAction(invocation);
        if (!status)
            EmitStatusDiagnostics(status, "PXWASM-UI-ACTION-001");
        return status;
    };
    px::Status actionProviderStatus = px::Status::Ok();
    if (auto existing = std::dynamic_pointer_cast<
            px::ui::BuiltInActionProvider>(
            m_hud.Actions().FindProvider("builtin"))) {
        existing->SetFallback(previewAction);
    } else {
        auto actionProvider =
            std::make_shared<px::ui::BuiltInActionProvider>();
        actionProvider->SetFallback(previewAction);
        actionProviderStatus =
            m_hud.Actions().RegisterProvider(std::move(actionProvider));
    }
    if (!actionProviderStatus) {
        m_protocol.Emit(
            "crashed",
            Json{{"code", "PXWASM-UI-ACTIONS-001"},
                 {"message", "Runtime UI Action provider could not initialize."},
                 {"recoverable", true}}
                .dump());
        return;
    }
    px::preview::PreviewRuntime::Options scriptOptions{
        .actions = &m_hud.Actions(),
        .console = [this](const px::script::ConsoleMessage& message) {
            std::string_view level = "info";
            std::string_view stream = "stdout";
            if (message.level == px::script::ConsoleLevel::Warning) {
                level = "warning";
                stream = "stderr";
            } else if (message.level == px::script::ConsoleLevel::Error) {
                level = "error";
                stream = "stderr";
            }
            m_protocol.Emit(
                "output",
                Json{{"scope", "script"},
                     {"stream", stream},
                     {"level", level},
                     {"message", message.text},
                     {"source", message.source},
                     {"line", message.line}}
                    .dump());
        },
        .actionStartFailed = [this](const px::Status& started) {
            EmitStatusDiagnostics(started, "PXWASM-SCRIPT-ACTION-001");
        },
        .resize = [this](const int width, const int height, const float scale) {
            const int pixelWidth = std::max(
                1, static_cast<int>(static_cast<float>(width) * scale));
            const int pixelHeight = std::max(
                1, static_cast<int>(static_cast<float>(height) * scale));
            if (m_runtime.GetWindow().Resize(pixelWidth, pixelHeight))
                return px::Status::Ok();
            px::diag::Diagnostic diagnostic;
            diagnostic.severity = px::diag::Severity::Error;
            diagnostic.code = "PXWASM-RESIZE-001";
            diagnostic.category = "Preview.Viewport";
            diagnostic.message = "Preview canvas could not be resized.";
            return px::Status::Fail(std::move(diagnostic));
        },
        .missingScriptHost = {.severity = px::diag::Severity::Error,
                              .code = "PXWASM-CHECKPOINT-SCRIPT-001",
                              .category = "Preview.Script",
                              .message = "Script checkpoint cannot be restored without the JavaScript host."}};
    // The Player's reducedMotion setting, until the Studio or a screen's
    // settings change it.
    m_previewSettings.reducedMotion = options.value("reducedMotion", false);
    scriptOptions.screens = &m_hud;
    if (!m_core.Start(m_runtime, *m_session, std::move(scriptOptions))) {
        m_protocol.Emit(
            "crashed",
            Json{{"code", "PXWASM-SCRIPT-STARTUP-001"},
                 {"message", "WASM script Action provider could not initialize."},
                 {"recoverable", true}}
                .dump());
        return;
    }
    m_core.SetReducedMotion(m_previewSettings.reducedMotion);
    m_ready = true;
    m_protocol.Emit("state",
                    Json{{"status", "ready"}, {"mode", "wasm"}}.dump());
}

char* WasmPreview::StageRuntimeIr(const std::size_t byteLength) {
    m_stagedRuntimeIr = {};
    // ParseRuntimeIr's limit: nothing larger is ever accepted.
    if (byteLength == 0 || byteLength > 64U * 1024U * 1024U) return nullptr;
    m_stagedRuntimeIr.resize(byteLength);
    return m_stagedRuntimeIr.data();
}

int WasmPreview::Resize(const int width, const int height, const double dpr,
                        const bool visible) {
    m_visible = visible;
    if (!m_ready || width <= 0 || height <= 0 || dpr <= 0.0) return 0;
    const auto resized = m_core.Preview()->Resize(
        width, height, static_cast<float>(dpr));
    if (!resized.accepted) {
        EmitPreviewDiagnostics(resized, "PXWASM-RESIZE-001");
        return 0;
    }
    m_protocol.Emit("state",
                    Json{{"status", "resized"},
                         {"cssWidth", width},
                         {"cssHeight", height},
                         {"devicePixelRatio", dpr},
                         {"visible", visible}}
                        .dump());
    (void)m_core.Preview()->Events();
    return 1;
}

int WasmPreview::Tick(const double) {
    if (!m_ready || m_stopped || !m_visible || !m_session) return 0;
    if (!m_runtime.BeginFrame()) return 0;
    if (m_releaseInjectedPointer) {
        m_runtime.GetInput().InjectFrame(m_lastInjectedPointer.x,
                                         m_lastInjectedPointer.y, false);
        m_releaseInjectedPointer = false;
    }
    if (m_pendingPointerClick) {
        const px::Vec2 point = *m_pendingPointerClick;
        // A control is pressed only under a pointer it already hovers:
        // move there for one frame first, as a real mouse does.
        const bool hovering = m_pointerHovered &&
                              m_lastInjectedPointer.x == point.x &&
                              m_lastInjectedPointer.y == point.y;
        m_lastInjectedPointer = point;
        m_runtime.GetInput().InjectFrame(point.x, point.y, hovering);
        m_pointerHovered = !hovering;
        if (hovering) {
            m_pendingPointerClick.reset();
            m_releaseInjectedPointer = true;
        }
    }
    const float delta = m_runtime.GetClock().DeltaSeconds();
    if (m_core.Scripts()) {
        m_core.AdvanceScripts(delta);
        m_hud.Actions().Update(delta);
    }
    const std::uint64_t nowMs = m_runtime.GetClock().NowMs();
    if (!m_paused) {
        const auto ticked =
            m_core.Preview()->Tick(nowMs, delta, m_runtime.GetClock().RealDeltaSeconds());
        if (!ticked.accepted) {
            EmitPreviewDiagnostics(ticked, "PXWASM-TICK-001");
            m_paused = true;
            return 0;
        }
    }
    UpdatePlaybackModes(nowMs);
    EmitScriptDebugStateIfChanged();
    if (m_storyDebugger) {
        m_storyDebugger->Poll();
        EmitStoryDebugEvents();
    }
    m_choices = px::preview::CurrentChoices(*m_session);
    // Story variables as screen data, as in the Player (vars.<name>, ...).
    PublishStoryData(m_catalog.Variables(), false);
    if (!m_uiPreviewActive &&
        m_hud.CurrentScreen() == px::ui::GalgameUI::Screen::HUD)
        (void)m_hud.RefreshHUD(CurrentDialogueView());
    int width = 0;
    int height = 0;
    m_runtime.Renderer().GetLogicalSize(width, height);
    const bool consumed = m_hud.Update(m_runtime.GetInput(), width, height,
                                       delta);
    if (m_settleHudFrames > 0) {
        m_hud.FinishShowTransitions();
        --m_settleHudFrames;
    }
    // On the HUD, or under a story overlay (the phone), a click no control
    // took advances the Story, as in the Player.
    if (!consumed && m_runtime.GetInput().LeftClick() &&
        m_core.ClickAdvancesStory(m_hud)) {
        (void)m_core.Preview()->Advance();
        m_autoMode = false;
        m_skipMode = false;
        m_autoTimerStartedAtMs = 0;
    }
    m_core.Render(m_hud, m_runtime.Renderer(), !m_hudHidden);
    m_runtime.EndFrame();
    if (m_memorySurface) CaptureFrame();
    EmitFocus(false);
    (void)m_core.Preview()->Events();
    return 1;
}

WasmPreview::ProjectPresentation WasmPreview::LoadProjectPresentation(
    const std::string& projectManifest, const std::string& documentId) {
    ProjectPresentation presentation;
    const Json project = Json::parse(projectManifest, nullptr, false);
    if (!project.is_object()) return presentation;
    Json problems = Json::array();
    const auto problem = [&](std::string code, std::string message,
                             std::string path) {
        problems.push_back({{"severity", "warning"},
                            {"code", std::move(code)},
                            {"category", "Preview.Project"},
                            {"message", std::move(message)},
                            {"source", {{"documentId", documentId},
                                        {"path", std::move(path)}}}});
    };
    // A screen an earlier apply previewed (uiScene) is not this project's:
    // the stock screens and the project's routes start afresh each apply.
    int canvasWidth = 1280;
    int canvasHeight = 720;
    if (const auto resolution = project.find("resolution");
        resolution != project.end() && resolution->is_object()) {
        const int width = resolution->value("width", 0);
        const int height = resolution->value("height", 0);
        if (width > 0 && height > 0) {
            canvasWidth = width;
            canvasHeight = height;
        }
    }
    m_hud.ResetTemplates(canvasWidth, canvasHeight);
    // The project's automatic direction, as the Player reads it.
    if (const auto settings = project.find("settings"); settings != project.end() && m_session)
        if (const auto direction = px::vn::ReadProjectDirection(*settings))
            m_session->Stage().SetDirectionDefaults(*direction);
    // The dialogs the project asks with, defined as the Player defines them.
    const auto settings = project.find("settings");
    // player.variableNotices, as the Player shows them.
    if (std::string error; settings == project.end() || !m_variableData.ConfigureNotices(*settings, error))
        (void)m_variableData.ConfigureNotices(Json::object(), error);
    m_confirmKinds = settings != project.end() ? px::preview::ReadConfirmKinds(settings->dump())
                                               : px::preview::ConfirmKinds{};
    m_projectSettingsJson = settings != project.end() ? settings->dump() : std::string{};
    px::preview::ResetHudStates(m_hud, m_confirmKinds);
    m_hudHidden = false;
    m_authoredRoutes.clear();
    if (const auto entries = project.find("uiEntryPoints");
        entries != project.end() && entries->is_object()) {
        for (auto entry = entries->begin(); entry != entries->end(); ++entry) {
            if (!entry.value().is_string()) continue;
            // The router knows the route, so the Story can open it.
            m_authoredRoutes.insert(entry.key());
            (void)EnsurePreviewRoute(entry.key());
            const std::string path = entry.value().get<std::string>();
            const auto scene = m_runtime.VFS().ReadText(path);
            if (!scene || !m_hud.RegisterRouteTemplate(entry.key(), *scene, path))
                problem("PXWASM-UI-ROUTE-004",
                        "Authored UI route could not be loaded: " + path, path);
        }
    }
    const std::string locale = project.value("defaultLocale", std::string{});
    m_sourceLocale = locale;
    if (!locale.empty()) {
        if (auto read = ReadProjectLocale(locale)) {
            presentation = std::move(*read);
        } else {
            const std::string path = "Content/Localization/" + locale + ".json";
            problem("PXWASM-LOCALE-001",
                    "The project's default locale is missing or invalid: " + path, path);
        }
    }
    // Before a requested UI language changes it: the default locale's.
    ApplyUiFont(presentation.fonts);
    if (!problems.empty())
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", std::move(problems)}}.dump());
    return presentation;
}

void WasmPreview::ApplyUiFont(const std::vector<std::string>& localeFonts) {
    // Controls without a font of their own draw in the project's UI font, or
    // its locale's first font, as in the Player; not the stock bold face.
    (void)m_hud.SetDefaultFont(px::preview::ProjectUiFont(
        m_projectSettingsJson, localeFonts, [this](const std::string& path) { return m_runtime.VFS().Exists(path); }));
}

std::optional<WasmPreview::ProjectPresentation> WasmPreview::ReadProjectLocale(const std::string& locale) {
    const std::string path = "Content/Localization/" + locale + ".json";
    const auto text = m_runtime.VFS().ReadText(path);
    const Json document = text ? Json::parse(*text, nullptr, false) : Json{};
    if (!document.is_object() || document.value("format", std::string{}) != "PrismatiXLocale" ||
        document.value("locale", std::string{}) != locale)
        return std::nullopt;
    ProjectPresentation presentation;
    presentation.locale = locale;
    if (const auto strings = document.find("strings"); strings != document.end() && strings->is_object())
        for (auto item = strings->begin(); item != strings->end(); ++item)
            if (item.value().is_string()) presentation.strings.emplace(item.key(), item.value().get<std::string>());
    if (const auto chain = document.find("fontChain"); chain != document.end() && chain->is_array())
        for (const auto& font : *chain)
            if (font.is_string() && m_runtime.VFS().Exists(font.get<std::string>()))
                presentation.fonts.push_back(font.get<std::string>());
    return presentation;
}

void WasmPreview::ApplyUiLocale(const ProjectPresentation& presentation) {
    const std::string& locale = presentation.locale;
    m_previewSettings.language = locale;
    m_previewSettings.languages = {locale};
    m_previewSettings.languageNames = {px::language::DisplayName(locale)};
    m_runtime.Renderer().SetTextLocale(locale, presentation.fonts);
    ApplyUiFont(presentation.fonts);
    // Locale and font chain changes invalidate the UI's text layouts.
    m_hud.SetTextRenderer(&m_runtime.Renderer());
    m_session->VM().SetCharacterLocale(locale);
    m_session->VM().SetTextFilter(
        [strings = presentation.strings](const std::string& id, const std::string& fallback) {
            const auto found = strings.find(id);
            return found == strings.end() ? fallback : found->second;
        });
    // As the Player: locale strings are UI data (a TSX textKey binds
    // strings.<key>), and a project's ui.<key> replaces the stock wording.
    std::set<std::string> published;
    for (const auto& [key, text] : presentation.strings) {
        const std::string path = "strings." + key;
        if (!px::ui::IsValidPropertyPath(path)) continue;  // a translated line's key (story-<id>)
        if (m_uiStringPaths.contains(path)) (void)m_hud.UpdateUiData(path, px::Variant(text));
        else (void)m_hud.DefineUiData(path, px::Variant(text));
        published.insert(path);
    }
    for (const auto& path : m_uiStringPaths)
        if (!published.contains(path)) (void)m_hud.UpdateUiData(path, px::Variant(std::string{}));
    m_uiStringPaths.insert(published.begin(), published.end());
    m_hud.SetStockTextLocale(locale, [&strings = presentation.strings](const std::string_view key) {
        const auto found = strings.find("ui." + std::string(key));
        return found == strings.end() ? std::string{} : found->second;
    });
}

void WasmPreview::ApplyRequestedUiLocale(const std::string& uiLocaleJson, const std::string& documentId) {
    const Json request = Json::parse(uiLocaleJson, nullptr, false);
    const std::string locale = request.is_object() ? request.value("locale", std::string{}) : std::string{};
    if (locale.empty()) return;
    // Without a Story localization document: the project's own locale file
    // for the tag when there is one; the source language fills the strings
    // it lacks, the engine's stock text the rest.
    ProjectPresentation presentation;
    const auto own = ReadProjectLocale(locale);
    if (own) {
        presentation = *own;
    } else if (!request.contains("strings")) {
        m_protocol.Emit(
            "diagnostics",
            Json{{"diagnostics",
                  Json::array({{{"severity", "info"},
                                {"code", "PXWASM-LOCALE-002"},
                                {"category", "Preview.Project"},
                                {"message", "The project has no " + locale +
                                                " strings: screens show the source language's and the engine's own words in that language."},
                                {"quickFix", "Add Content/Localization/" + locale +
                                                 ".json (prismatix locale add " + locale + ") to translate the game."},
                                {"source", {{"documentId", documentId},
                                            {"path", "Content/Localization/" + locale + ".json"}}}}})}}
                .dump());
    }
    presentation.locale = locale;
    if (const auto strings = request.find("strings"); strings != request.end() && strings->is_object())
        for (auto item = strings->begin(); item != strings->end(); ++item)
            if (item.value().is_string()) presentation.strings[item.key()] = item.value().get<std::string>();
    // As the Player: an empty translation is none, and a UI string the
    // language lacks shows in the source language, never as an empty label
    // (Story lines fall back per line in the VM).
    std::erase_if(presentation.strings, [](const auto& entry) { return entry.second.empty(); });
    std::size_t fallbacks = 0;
    if (!m_sourceLocale.empty() && m_sourceLocale != locale)
        if (const auto source = ReadProjectLocale(m_sourceLocale))
            for (const auto& [key, text] : source->strings)
                if (!text.empty() && !key.starts_with("story-") && presentation.strings.emplace(key, text).second)
                    ++fallbacks;
    if (fallbacks > 0)
        m_protocol.Emit(
            "diagnostics",
            Json{{"diagnostics",
                  Json::array({{{"severity", "info"},
                                {"code", "PXWASM-LOCALE-003"},
                                {"category", "Preview.Project"},
                                {"message", std::to_string(fallbacks) + " UI string(s) have no " + locale +
                                                " text and show in " + m_sourceLocale},
                                {"quickFix", "Translate them in Content/Localization/" + locale + ".json."},
                                {"source", {{"documentId", documentId},
                                            {"path", "Content/Localization/" + locale + ".json"}}}}})}}
                .dump());
    if (const auto fonts = request.find("fonts"); fonts != request.end() && fonts->is_array()) {
        presentation.fonts.clear();
        for (const auto& font : *fonts)
            if (font.is_string() && m_runtime.VFS().Exists(font.get<std::string>()))
                presentation.fonts.push_back(font.get<std::string>());
    }
    ApplyUiLocale(presentation);
}

std::vector<std::string> WasmPreview::ProjectPictures(const std::string& projectManifest,
                                                     const px::vn::GameCatalog& catalog) {
    const Json project = Json::parse(projectManifest, nullptr, false);
    std::vector<std::string> backgrounds;
    std::vector<std::string> others;
    const auto lower = [](std::string text) {
        for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    if (project.is_object() && project.contains("assets") && project["assets"].is_array())
        for (const auto& asset : project["assets"]) {
            if (!asset.is_object() || !asset.contains("source") || !asset["source"].is_string()) continue;
            const std::string source = asset["source"].get<std::string>();
            const std::string name = lower(source);
            const bool picture = name.ends_with(".png") || name.ends_with(".jpg") || name.ends_with(".jpeg") ||
                                 name.ends_with(".webp") || name.ends_with(".avif");
            if (!picture || !m_runtime.VFS().Exists(source)) continue;
            if (name.find("background") != std::string::npos || name.find("/bg/") != std::string::npos)
                backgrounds.push_back(source);
            else if (name.find("/cg") != std::string::npos || name.find("gallery") != std::string::npos)
                others.push_back(source);
        }
    for (const auto& entry : catalog.Gallery())
        if (!entry.image.empty() && m_runtime.VFS().Exists(entry.image)) others.push_back(entry.image);
    backgrounds.insert(backgrounds.end(), others.begin(), others.end());
    backgrounds.erase(std::unique(backgrounds.begin(), backgrounds.end()), backgrounds.end());
    if (backgrounds.size() > 12) backgrounds.resize(12);
    return backgrounds;
}

void WasmPreview::CaptureFrame() {
    SDL_Window* window = m_runtime.GetWindow().Handle();
    SDL_Surface* surface = window ? SDL_GetWindowSurface(window) : nullptr;
    if (!surface || surface->w <= 0 || surface->h <= 0) return;
    const std::size_t pitch = static_cast<std::size_t>(surface->w) * 4;
    m_frame.resize(pitch * static_cast<std::size_t>(surface->h));
    if (!SDL_ConvertPixels(surface->w, surface->h, surface->format,
                           surface->pixels, surface->pitch,
                           SDL_PIXELFORMAT_RGBA32, m_frame.data(),
                           static_cast<int>(pitch)))
        return;
    // The window surface is XRGB: its unused byte is not opacity.
    for (std::size_t alpha = 3; alpha < m_frame.size(); alpha += 4)
        m_frame[alpha] = 0xff;
    m_frameHeader = {m_frameHeader[0] + 1,
                     static_cast<std::uint32_t>(surface->w),
                     static_cast<std::uint32_t>(surface->h),
                     static_cast<std::uint32_t>(
                         reinterpret_cast<std::uintptr_t>(m_frame.data()))};
}

void WasmPreview::UpdatePlaybackModes(const std::uint64_t nowMs) {
    if (!m_session || m_paused || m_uiPreviewActive ||
        (m_hud.CurrentScreen() != px::ui::GalgameUI::Screen::HUD && !m_core.StoryOverlayOpen())) {
        m_autoTimerStartedAtMs = 0;
        return;
    }
    const auto state = m_session->VM().State();
    if (state == px::vn::VMState::WaitingChoice) {
        m_skipMode = false;
        m_autoTimerStartedAtMs = 0;
        return;
    }
    if (m_skipMode && m_previewSettings.skipReadOnly &&
        !m_session->VM().CurrentLineSeen()) {
        m_skipMode = false;
    }
    if (m_skipMode &&
        (state == px::vn::VMState::WaitingClick ||
         state == px::vn::VMState::WaitingTimer)) {
        if (!m_session->Dialogue().Finished())
            m_session->Dialogue().ShowAll();
        (void)m_core.Preview()->Advance();
        m_autoTimerStartedAtMs = 0;
        return;
    }
    if (m_autoMode && state == px::vn::VMState::WaitingClick &&
        m_session->Dialogue().Finished()) {
        constexpr std::uint64_t kPreviewAutoWaitMs = 1000;
        if (m_autoTimerStartedAtMs == 0)
            m_autoTimerStartedAtMs = nowMs;
        else if (nowMs - m_autoTimerStartedAtMs >= kPreviewAutoWaitMs) {
            (void)m_core.Preview()->Advance();
            m_autoTimerStartedAtMs = 0;
        }
        return;
    }
    m_autoTimerStartedAtMs = 0;
}

std::optional<int> WasmPreview::ParseInteger(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' ||
        value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max())
        return std::nullopt;
    return static_cast<int>(value);
}

std::optional<bool> WasmPreview::ParseBoolean(const std::string& text) {
    if (text == "true") return true;
    if (text == "false") return false;
    return std::nullopt;
}

}  // namespace px::preview_wasm
