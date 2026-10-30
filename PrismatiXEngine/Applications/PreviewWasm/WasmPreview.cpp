// WasmPreview: construction, resizing, ticks, frame capture and the
// compiled project's presentation (canvas, UI routes, strings and fonts).
#include "Applications/PreviewWasm/WasmPreview.h"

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
    if (!m_core.Start(m_runtime, *m_session, std::move(scriptOptions))) {
        m_protocol.Emit(
            "crashed",
            Json{{"code", "PXWASM-SCRIPT-STARTUP-001"},
                 {"message", "WASM script Action provider could not initialize."},
                 {"recoverable", true}}
                .dump());
        return;
    }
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
    if (m_visible != visible && !m_paused)
        SetPerformanceAudioPaused(!visible);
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
        const auto ticked = m_core.Preview()->Tick(nowMs, delta);
        if (!ticked.accepted) {
            EmitPreviewDiagnostics(ticked, "PXWASM-TICK-001");
            m_paused = true;
            return 0;
        }
    }
    if (!m_paused && m_performanceSequence) {
        const double previousPerformanceTime = m_performanceTime;
        m_performanceTime = std::min(
            m_performanceSequence->duration,
            m_performanceTime + static_cast<double>(delta));
        const auto performancePlan =
            m_performanceSequence->Sample(m_performanceTime);
        const bool audioBoundaryChanged =
            performancePlan.audio.signature !=
            m_performanceAudioSignature;
        px::preview::ApplyPerformancePreviewPlan(
            *m_session, performancePlan, false, audioBoundaryChanged);
        if (!ApplyPerformanceUi(performancePlan)) {
            m_paused = true;
            return 0;
        }
        m_performanceAudioSignature = performancePlan.audio.signature;
        DispatchPerformanceEvents(previousPerformanceTime,
                                  m_performanceTime);
        if (m_performanceTime - m_lastPerformanceEventTime >=
            (1.0 / 15.0)) {
            m_lastPerformanceEventTime = m_performanceTime;
            m_protocol.Emit(
                "state",
                Json{{"status", "running"},
                     {"mode", "wasm"},
                     {"performanceTime", m_performanceTime},
                     {"performanceRevision", m_performanceRevision}}
                    .dump());
        }
        if (m_performanceTime >= m_performanceSequence->duration) {
            m_paused = true;
            m_protocol.Emit(
                "state",
                Json{{"status", "paused"},
                     {"mode", "wasm"},
                     {"reason", "performanceEnded"},
                     {"performanceTime", m_performanceTime},
                     {"performanceRevision", m_performanceRevision}}
                    .dump());
        }
    }
    UpdatePlaybackModes(nowMs);
    EmitScriptDebugStateIfChanged();
    m_choices = px::preview::CurrentChoices(*m_session);
    if (!m_uiPreviewActive &&
        m_hud.CurrentScreen() == px::ui::GalgameUI::Screen::HUD)
        (void)m_hud.RefreshHUD(CurrentDialogueView());
    int width = 0;
    int height = 0;
    m_runtime.Renderer().GetLogicalSize(width, height);
    const bool consumed = m_hud.Update(m_runtime.GetInput(), width, height,
                                       delta);
    if (!consumed && m_runtime.GetInput().LeftClick() &&
        m_hud.CurrentScreen() == px::ui::GalgameUI::Screen::HUD &&
        m_session->VM().State() != px::vn::VMState::WaitingChoice) {
        (void)m_core.Preview()->Advance();
        m_autoMode = false;
        m_skipMode = false;
        m_autoTimerStartedAtMs = 0;
    }
    m_core.Render(m_hud, m_runtime.Renderer());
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
    if (const auto resolution = project.find("resolution");
        resolution != project.end() && resolution->is_object()) {
        const int width = resolution->value("width", 0);
        const int height = resolution->value("height", 0);
        if (width > 0 && height > 0) m_hud.SetBuiltinCanvas(width, height);
    }
    if (const auto entries = project.find("uiEntryPoints");
        entries != project.end() && entries->is_object()) {
        for (auto entry = entries->begin(); entry != entries->end(); ++entry) {
            if (!entry.value().is_string()) continue;
            const std::string path = entry.value().get<std::string>();
            const auto scene = m_runtime.VFS().ReadText(path);
            if (!scene || !m_hud.RegisterRouteTemplate(entry.key(), *scene, path))
                problem("PXWASM-UI-ROUTE-004",
                        "Authored UI route could not be loaded: " + path, path);
        }
    }
    const std::string locale = project.value("defaultLocale", std::string{});
    if (!locale.empty()) {
        const std::string path = "Content/Localization/" + locale + ".json";
        const auto text = m_runtime.VFS().ReadText(path);
        const Json document = text ? Json::parse(*text, nullptr, false) : Json{};
        if (document.is_object() &&
            document.value("format", std::string{}) == "PrismatiXLocale" &&
            document.value("locale", std::string{}) == locale) {
            presentation.locale = locale;
            if (const auto strings = document.find("strings");
                strings != document.end() && strings->is_object())
                for (auto item = strings->begin(); item != strings->end(); ++item)
                    if (item.value().is_string())
                        presentation.strings.emplace(item.key(), item.value().get<std::string>());
            if (const auto chain = document.find("fontChain");
                chain != document.end() && chain->is_array())
                for (const auto& font : *chain)
                    if (font.is_string() && m_runtime.VFS().Exists(font.get<std::string>()))
                        presentation.fonts.push_back(font.get<std::string>());
        } else {
            problem("PXWASM-LOCALE-001",
                    "The project's default locale is missing or invalid: " + path, path);
        }
    }
    if (!problems.empty())
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", std::move(problems)}}.dump());
    return presentation;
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
        m_hud.CurrentScreen() != px::ui::GalgameUI::Screen::HUD) {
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
