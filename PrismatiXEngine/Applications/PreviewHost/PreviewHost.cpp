// PreviewHost: the request and frame loop, responses, runtime state events
// and the protocol helpers the other PreviewHost files share.
#include "Applications/PreviewHost/PreviewHost.h"

namespace px::preview_host {

Json Response(const Json& request, const std::string& type) {
    return Json{ { "protocol", kProtocol },
                 { "schemaRevision", kSchemaRevision },
                 { "protocolVersion", kProtocolVersion },
                 { "type", type },
                 { "sessionId", request.value("sessionId", std::string{}) },
                 { "requestId", request.value("requestId", std::string{}) },
                 { "documentId", request.value("documentId", std::string{}) },
                 { "revision", request.value("revision", 0ULL) } };
}

Json Error(const Json& request, const std::string& code, const std::string& message) {
    Json response = Response(request, "error");
    response["code"] = code;
    response["message"] = message;
    return response;
}

std::optional<std::string> RequiredString(const Json& request, const char* key) {
    const auto found = request.find(key);
    if (found == request.end() || !found->is_string() || found->empty()) return std::nullopt;
    return found->get<std::string>();
}

std::string StatusMessage(const px::Status& status, const std::string_view fallback) {
    if (status.Diagnostics().empty()) return std::string(fallback);
    const auto& diagnostic = status.Diagnostics().front();
    return diagnostic.code + ": " + diagnostic.message;
}

Json PreviewDiagnosticJson(
    const px::sdk::PreviewSessionDiagnostic& diagnostic) {
    return {{"severity", px::preview::PreviewSeverityName(diagnostic.severity)},
            {"code", diagnostic.code},
            {"category", diagnostic.category},
            {"message", diagnostic.message},
            {"details", diagnostic.details},
            {"source",
             {{"resourceId", diagnostic.source.resourceId},
              {"path", diagnostic.source.path},
              {"nodeId", diagnostic.source.nodeId},
              {"property", diagnostic.source.property},
              {"line", diagnostic.source.line},
              {"column", diagnostic.source.column},
              {"endLine", diagnostic.source.endLine},
              {"endColumn", diagnostic.source.endColumn}}},
            {"documentId", diagnostic.documentId},
            {"sourceId", diagnostic.sourceId},
            {"operationId", diagnostic.operationId},
            {"quickFix", diagnostic.quickFix},
            {"hint", diagnostic.hint},
            {"cause", diagnostic.cause},
            {"operationIndex", diagnostic.operationIndex}};
}

px::Status PreviewSessionFailure(std::string code, std::string message) {
    px::diag::Diagnostic diagnostic{
        .severity = px::diag::Severity::Error,
        .code = std::move(code),
        .category = "Preview.Session",
        .message = std::move(message)};
    return px::Status::Fail(std::move(diagnostic));
}

Json WithoutKeys(Json value, const std::initializer_list<std::string_view> keys) {
    if (!value.is_object()) return value;
    for (const auto key : keys) value.erase(std::string(key));
    return value;
}

UiPreviewUpdatePlan PlanUiPreviewUpdate(const Json& before, const Json& after) {
    if (!before.is_object() || !after.is_object()) return { .reason = "invalidDocumentShape" };
    if (WithoutKeys(before, {"revision", "name", "nodes"}) != WithoutKeys(after, {"revision", "name", "nodes"}))
        return {.reason = "documentStructureOrRuntimeGraphChanged"};
    if (!before.contains("nodes") || !before["nodes"].is_array() || !after.contains("nodes") ||
        !after["nodes"].is_array() || before["nodes"].size() != after["nodes"].size())
        return {.reason = "nodeTopologyChanged"};

    std::size_t changedNodeCount = 0;
    for (std::size_t index = 0; index < before["nodes"].size(); ++index) {
        const auto& oldNode = before["nodes"][index];
        const auto& newNode = after["nodes"][index];
        if (!oldNode.is_object() || !newNode.is_object()) return { .reason = "invalidNodeShape" };
        if (oldNode != newNode) ++changedNodeCount;
        // Only ordinary authored layout, content, appearance, visibility and
        // TypeRegistry-backed property changes are safe in-place. Everything
        // that owns callbacks, bindings, components, or hierarchy reloads.
        if (WithoutKeys(oldNode,
                        {"name", "visible", "locked", "layout", "text",
                         "assetId", "appearance", "accessibilityLabel",
                         "accessibilityRole", "accessibilityDescription",
                         "accessibilityFocusOrder", "runtimeProperties"}) !=
            WithoutKeys(newNode,
                        {"name", "visible", "locked", "layout", "text",
                         "assetId", "appearance", "accessibilityLabel",
                         "accessibilityRole", "accessibilityDescription",
                         "accessibilityFocusOrder", "runtimeProperties"}))
            return { .reason = "nodeStructureOrInteractionChanged" };
    }
    return { .patch = true, .changedNodeCount = changedNodeCount, .reason = changedNodeCount == 0 ? "revisionOnly" : "propertyPatch" };
}

Json UiDiagnostic(
    const std::string_view severity,
    const std::string_view code,
    const std::string_view category,
    const std::string_view message,
    const std::string_view details,
    const std::string_view resourceId,
    const std::string_view path,
    const std::string_view nodeId,
    const std::string_view property,
    const int line,
    const int column) {
    return {{"severity", severity},
            {"code", code},
            {"category", category},
            {"message", message},
            {"details", details},
            {"source",
             {{"resourceId", resourceId},
              {"path", path},
              {"nodeId", nodeId},
              {"property", property},
              {"line", line},
              {"column", column}}}};
}

bool IsWithin(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    std::error_code error;
    const auto relative = std::filesystem::relative(candidate, root, error);
    if (error || relative.empty() || relative.is_absolute()) return false;
    return *relative.begin() != "..";
}

std::optional<std::string> SafeProjectRelativePath(const std::string& value) {
    const std::filesystem::path path = px::PathFromUtf8(value);
    if (path.empty() || path.is_absolute()) return std::nullopt;
    for (const auto& part : path) {
        if (part == "..") return std::nullopt;
    }
    return px::PathToUtf8(path);
}

bool IsProjectRegularFile(const std::filesystem::path& root, const std::string& relativePath) {
    std::error_code error;
    const auto candidate = std::filesystem::canonical(root / px::PathFromUtf8(relativePath), error);
    return !error && IsWithin(root, candidate) && std::filesystem::is_regular_file(candidate, error) && !error;
}

std::optional<std::pair<std::filesystem::path, std::string>> ReadProjectFile(const std::string& projectRoot, const std::string& relativePath) {
    std::error_code error;
    const auto root = std::filesystem::canonical(px::PathFromUtf8(projectRoot), error);
    if (error) return std::nullopt;
    const std::filesystem::path requested = px::PathFromUtf8(relativePath);
    if (requested.is_absolute()) return std::nullopt;
    const auto file = std::filesystem::canonical(root / requested, error);
    if (error || !IsWithin(root, file)) return std::nullopt;
    std::ifstream input(file, std::ios::binary);
    if (!input) return std::nullopt;
    std::ostringstream content;
    content << input.rdbuf();
    return std::pair{ root, content.str() };
}

PreviewHost::PreviewHost(RequestQueue& queue, std::shared_ptr<AsyncEventChannel> events) : m_queue(queue), m_events(std::move(events)) {
    (void)m_uiPreviewViewModel.Define("dialogue.speaker", px::Variant(std::string{ "Preview Speaker" }), true);
    (void)m_uiPreviewViewModel.Define("dialogue.text", px::Variant(std::string{ "Preview dialogue" }), true);
    (void)m_uiPreviewViewModel.Define("chapter.title", px::Variant(std::string{ "Preview Chapter" }), true);
    (void)m_uiPreviewViewModel.Define("music.title", px::Variant(std::string{ "Preview Music" }), true);
}

int PreviewHost::Run() {
    px::diag::Global().SetListener([events = m_events](const px::diag::Diagnostic& diagnostic) {
        Json source{ { "resourceId", diagnostic.source.resourceId }, { "path", diagnostic.source.path }, { "nodeId", diagnostic.source.nodeId },
                     { "property", diagnostic.source.property },     { "line", diagnostic.source.line }, { "column", diagnostic.source.column } };
        events->Push(
            "diagnostics",
            Json{ { "diagnostics",
                    Json::array(
                        { Json{ { "severity", px::diag::ToString(diagnostic.severity) },
                                { "code", diagnostic.code },
                                { "category", diagnostic.category },
                                { "message", diagnostic.message },
                                { "details", diagnostic.details },
                                { "source", std::move(source) } } }
                    ) } }
        );
    });
    while (!m_shutdown) {
        ProcessRequests();
        if (m_shutdown) break;
        {
            std::lock_guard lock(m_queue.mutex);
            if (m_queue.inputClosed && m_queue.requests.empty()) {
                QueueExited(m_queue.parentExited ? "parentExited" : "inputClosed", true);
                DrainEvents();
                break;
            }
        }
        if (!m_runtime) {
            std::unique_lock lock(m_queue.mutex);
            m_queue.condition.wait(lock, [this] { return !m_queue.requests.empty() || m_queue.inputClosed; });
            if (m_queue.inputClosed && m_queue.requests.empty()) {
                const bool parentExited = m_queue.parentExited;
                lock.unlock();
                QueueExited(parentExited ? "parentExited" : "inputClosed", true);
                DrainEvents();
                break;
            }
            continue;
        }
        if (!m_runtime->BeginFrame()) {
            QueueExited("runtimeWindowClosed", false);
            DrainEvents();
            break;
        }
        InjectPendingPointer();
        Frame();
        m_runtime->EndFrame();
        EmitRuntimeEventsIfChanged("frame");
        DrainEvents();
        SDL_Delay(1);
    }
    px::diag::Global().SetListener({});
    m_core.Stop();
    if (m_storyDebugger) m_storyDebugger->Attach(nullptr);
    m_session.reset();
    m_runtime.reset();
    return 0;
}

void PreviewHost::ProcessRequests() {
    std::optional<Json> pending;
    {
        std::lock_guard lock(m_queue.mutex);
        if (!m_queue.requests.empty()) {
            pending = std::move(m_queue.requests.front());
            m_queue.requests.pop_front();
        }
    }
    if (!pending) return;
    Handle(*pending);
    if (m_core.Preview()) (void)m_core.Preview()->Events();
    EmitRuntimeEventsIfChanged("request");
    DrainEvents();
}

void PreviewHost::Write(const Json& response) {
    m_stdout.Write(response);
    if (response.contains("diagnostics") && response["diagnostics"].is_array() && !response["diagnostics"].empty()) {
        m_events->Push("diagnostics", Json{ { "sourceResponseType", response.value("type", std::string{}) }, { "diagnostics", response["diagnostics"] } });
        return;
    }
    if (response.value("type", std::string{}) != "error") {
        return;
    }
    m_events->Push(
        "diagnostics",
        Json{{"sourceResponseType", "error"},
             {"diagnostics", Json::array({Json{{"severity", "error"},
                                               {"code", response.value("code", std::string{"preview-error"})},
                                               {"category", "Preview.Protocol"},
                                               {"message", response.value("message", std::string{})}}})}});
}

void PreviewHost::QueueExited(const std::string_view reason, const bool expected) {
    if (m_exitEventQueued) return;
    m_exitEventQueued = true;
    m_events->Push("exited", Json{ { "scope", "host" }, { "exitCode", 0 }, { "expected", expected }, { "reason", reason } });
}

namespace {

// The first 64 controls under `root` (name, type, enabled, visible, text),
// a bounded diagnostic snapshot; true when there were more.
bool ControlsSnapshot(const px::scene::Node* root, Json& controls) {
    const auto boundedText = [](const std::string& text) {
        auto length = std::min<std::size_t>(text.size(), 512);
        while (length < text.size() && length > 0 &&
               (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) --length;
        return text.substr(0, length);
    };
    std::vector<const px::scene::Node*> pending;
    bool truncated = false;
    if (root) pending.push_back(root);
    while (!pending.empty() && controls.size() < 64) {
        const auto* node = pending.back();
        pending.pop_back();
        if (const auto* control = dynamic_cast<const px::ui::Control*>(node)) {
            Json item{{"nodeId", control->Id().ToString()}, {"name", control->Name()},
                {"type", std::string(control->TypeName())}, {"enabled", control->Enabled()},
                {"visible", control->IsVisibleInTree()}};
            if (const auto* button = dynamic_cast<const px::ui::Button*>(control)) item["text"] = boundedText(button->Text());
            else if (const auto* label = dynamic_cast<const px::ui::Label*>(control)) item["text"] = boundedText(label->Text());
            controls.push_back(std::move(item));
        }
        for (const auto& child : node->Children()) {
            if (pending.size() >= 64) { truncated = true; break; }
            pending.push_back(child.get());
        }
    }
    return truncated || !pending.empty();
}

}  // namespace

[[nodiscard]] Json PreviewHost::RuntimeStatePayload() const {
    Json state;
    if (!m_session) {
        state["scope"] = "runtime";
        state["state"] = "stopped";
        state["programCounter"] = 0;
        state["sourceLine"] = 0;
        state["sourceId"] = "";
        state["sourceDocumentId"] = "";
        state["script"] = "";
        state["choiceCount"] = 0;
        return state;
    }
    state["scope"] = "runtime";
    state["uiRoute"] = std::string(m_hud.CurrentRoute());
    // Bounded diagnostic snapshot, not a serialized UI document or restore contract.
    state["uiControls"] = Json::array();
    state["uiControlsTruncated"] = ControlsSnapshot(m_hud.Root(), state["uiControls"]);
    state["state"] = px::preview::VMStateName(m_session->VM().State());
    state["programCounter"] = m_session->VM().ProgramCounter();
    state["sourceLine"] = m_session->VM().CurrentSourceLine();
    const std::string sourceId = m_session->VM().CurrentSourceId();
    const auto source = m_runtimeSources.find(sourceId);
    state["sourceId"] = sourceId;
    state["sourceDocumentId"] = source == m_runtimeSources.end() ? "" : source->second.documentId;
    state["script"] = source == m_runtimeSources.end() || source->second.uri.empty()
        ? m_session->VM().CurrentScript()
        : source->second.uri;
    state["choiceCount"] = m_session->VM().Choices().size();
    return state;
}

[[nodiscard]] Json PreviewHost::DebugPayload() const {
    Json debug{ { "scope", "debugger" }, { "state", "detached" }, { "paused", false } };
    if (!m_session) return debug;
    debug["state"] = "attached";
    debug["paused"] = m_session->VM().State() == px::vn::VMState::Paused;
    debug["pauseReason"] = m_session->VM().State() == px::vn::VMState::Paused ? (m_session->VM().ManuallyPaused() ? "manual" : "breakpoint") : "";
    debug["programCounter"] = m_session->VM().ProgramCounter();
    debug["sourceLine"] = m_session->VM().CurrentSourceLine();
    const std::string sourceId = m_session->VM().CurrentSourceId();
    const auto source = m_runtimeSources.find(sourceId);
    debug["sourceId"] = sourceId;
    debug["sourceDocumentId"] = source == m_runtimeSources.end() ? "" : source->second.documentId;
    debug["script"] = source == m_runtimeSources.end() || source->second.uri.empty()
        ? m_session->VM().CurrentScript()
        : source->second.uri;
    if (const auto* scripts = m_core.Scripts()) {
        const auto& script = scripts->CaptureDebugState();
        debug["scriptBackend"] = scripts->BackendId();
        debug["scriptPaused"] = script.paused;
        debug["scriptPauseReason"] = script.reason;
        debug["scriptCallStack"] = m_core.ScriptCallStack();
    }
    return debug;
}

[[nodiscard]] Json PreviewHost::RuntimeSnapshotPayload(const px::RuntimeSession::GameState& state) const {
    const bool uiPreview = m_showUiPreview && !m_activeUiSceneId.empty();
    return px::preview::RuntimeSnapshotJson(
        state, kRuntimeSnapshotItemLimit,
        uiPreview ? m_uiPreview.CaptureBehaviorState() : state.ui.behavior,
        uiPreview ? "uiPreview" : "runtime");
}

[[nodiscard]] Json PreviewHost::UiRuntimeDebugPayload() const {
    Json activeNodeIds = Json::array();
    std::set<std::string> uniqueNodeIds;
    for (const auto& fiber : m_uiPreview.CaptureBehaviorState().fibers) {
        if (fiber.current.Empty()) continue;
        if (const std::string nodeId = fiber.current.ToString(); uniqueNodeIds.insert(nodeId).second) {
            activeNodeIds.push_back(nodeId);
        }
    }
    const auto animation = m_uiPreview.CaptureAnimationState();
    // The previewed screen's controls as they show now (bound values,
    // conditions), bounded like the runtime state's.
    Json controls = Json::array();
    const bool truncated = ControlsSnapshot(m_uiPreview.Root(), controls);
    return Json{{"scope", "uiRuntime"},
                {"uiControls", std::move(controls)},
                {"uiControlsTruncated", truncated},
                {"sceneId", m_activeUiSceneId},
                {"appliedRevision", m_activeUiRevision},
                {"behavior", {{"activeNodeIds", std::move(activeNodeIds)}}},
                {"animation",
                 {{"activeStateId", animation.state.Empty() ? Json(nullptr) : Json(animation.state.ToString())},
                  {"activeTransitionId",
                   animation.transition.Empty() ? Json(nullptr) : Json(animation.transition.ToString())}}}};
}

void PreviewHost::EmitRuntimeEventsIfChanged(const std::string_view reason) {
    if (m_session) {
        Json state = RuntimeStatePayload();
        const std::string stateSignature = state.dump();
        if (stateSignature != m_lastRuntimeState) {
            m_lastRuntimeState = stateSignature;
            state["reason"] = reason;
            m_events->Push("state", std::move(state));
        }
        Json debug = DebugPayload();
        const std::string debugSignature = debug.dump();
        if (debugSignature != m_lastDebugState) {
            m_lastDebugState = debugSignature;
            debug["reason"] = reason;
            m_events->Push("debug", std::move(debug));
        }
    }
    if (m_showUiPreview && !m_activeUiSceneId.empty()) {
        Json debug = UiRuntimeDebugPayload();
        const std::string debugSignature = debug.dump();
        if (debugSignature != m_lastUiDebugState) {
            m_lastUiDebugState = debugSignature;
            debug["reason"] = reason;
            m_events->Push("debug", std::move(debug));
        }
    }
}

Json PreviewHost::RuntimeStateResponse(const Json& request, const std::string& type) const {
    Json response = Response(request, type);
    response.update(RuntimeStatePayload());
    const Json debug = DebugPayload();
    response["scriptBackend"] = debug.value("scriptBackend", std::string{});
    response["scriptPaused"] = debug.value("scriptPaused", false);
    response["scriptPauseReason"] = debug.value("scriptPauseReason", std::string{});
    response["scriptCallStack"] = debug.value("scriptCallStack", Json::array());
    return response;
}

void PreviewHost::InjectPendingPointer() {
    auto& input = m_runtime->GetInput();
    if (m_releaseInjectedPointer) {
        input.InjectFrame(m_lastInjectedPointer.x, m_lastInjectedPointer.y, false);
        m_releaseInjectedPointer = false;
    }
    if (!m_pendingPointerClick) return;
    const px::Vec2 point = *m_pendingPointerClick;
    // A control is pressed only under a pointer it already hovers: move
    // there for one frame first, as a real mouse does (the WASM Preview's
    // "input" control does the same).
    const bool hovering = m_pointerHovered && m_lastInjectedPointer.x == point.x &&
                          m_lastInjectedPointer.y == point.y;
    m_lastInjectedPointer = point;
    input.InjectFrame(point.x, point.y, hovering);
    m_pointerHovered = !hovering;
    if (hovering) {
        m_pendingPointerClick.reset();
        m_releaseInjectedPointer = true;
    }
}

void PreviewHost::PresentStoryRoute(const std::string_view route, const std::string_view operation) {
    const auto& router = m_session->Routes();
    std::string target(route);
    if (operation == "back")
        target = std::string(router.CurrentModalRoute().empty() ? router.CurrentRoute() : router.CurrentModalRoute());
    // An authored screen (not the HUD) is drawn as the Player draws it; the
    // HUD comes back when it closes.
    if (!target.empty() && target != "hud" && target != "game" && m_authoredRoutes.contains(target)) {
        // A chapter card pushed right after [chapter] binds its title.
        m_hud.PublishChapterTitle(m_session->VM().Chapter());
        if (const auto shown = m_hud.ShowRoute(target); shown) return;
        else
            for (const auto& diagnostic : shown.Diagnostics()) px::diag::Emit(diagnostic);
    }
    (void)m_hud.ShowHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
}

void PreviewHost::Frame() {
    while (!m_previewActions.empty()) {
        const auto action = std::move(m_previewActions.front());
        m_previewActions.pop_front();
        if (action.command == "choice.select")
            (void)m_core.Preview()->SelectChoice(std::atoi(action.argument.c_str()));
        else if (action.command == "game.start" || action.command == "overlay.close") {
            // A screen the Story opened closes like the Player's.
            if (action.command == "overlay.close") {
                auto& routes = m_session->Routes();
                if (!routes.CurrentModalRoute().empty()) (void)routes.CloseModal();
                // A screen the Story pushed over the HUD (a chapter card).
                else if (routes.CurrentRoute() != "hud" && routes.CurrentRoute() != "game" &&
                         routes.CaptureState().stack.size() > 1)
                    (void)routes.Back();
            }
            (void)m_hud.ShowHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
            (void)m_core.Preview()->Continue();
        } else if (action.command == "save.open" || action.command == "load.open") {
            const bool save = action.command == "save.open";
            if (save) {
                const auto captured = m_core.Preview()->CaptureCheckpoint();
                if (!captured.accepted || !captured.checkpoint) {
                    m_events->Push("diagnostics", Json{{"code", "PXPREVIEW1702"},
                        {"message", "Preview checkpoint capture failed; no slot was changed"}});
                    continue;
                }
                m_pendingPreviewSave = captured.checkpoint->id;
            }
            (void)m_core.Preview()->Pause();
            std::vector<px::ui::GalgameItem> slots;
            for (int slot = 0; slot < 4; ++slot) {
                const bool exists = m_previewSaves.contains(slot);
                slots.push_back({.key = std::to_string(slot),
                    .title = "Preview checkpoint " + std::to_string(slot + 1),
                    .subtitle = "Session only; cleared on rebuild or close",
                    .disabled = !save && !exists,
                    .command = save ? "save.slot" : "load.slot", .argument = std::to_string(slot)});
            }
            (void)m_hud.ShowSaveLoad(save, std::move(slots));
        } else if (action.command == "save.slot" || action.command == "load.slot") {
            const int slot = std::atoi(action.argument.c_str());
            if (slot < 0 || slot >= 4) continue;
            if (action.command == "save.slot") {
                if (m_pendingPreviewSave) m_previewSaves[slot] = *m_pendingPreviewSave;
            } else {
                const auto found = m_previewSaves.find(slot);
                if (found == m_previewSaves.end() || !m_core.Preview()->RestoreCheckpoint(found->second).accepted) {
                    m_events->Push("diagnostics", Json{{"code", "PXPREVIEW1703"},
                        {"message", "Preview checkpoint is unavailable or restore failed; it may have expired from bounded session history"}});
                    continue;
                }
            }
            (void)m_hud.ShowHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
            (void)m_core.Preview()->Continue();
        } else {
            m_events->Push("diagnostics", Json{{"code", "PXPREVIEW1701"},
                {"message", "This Player action is not available in safe Preview; test it in the built game"},
                {"action", action.command}});
        }
    }
    const float delta = m_runtime->GetClock().DeltaSeconds();
    const std::uint64_t now = m_runtime->GetClock().NowMs();
    if (m_core.Scripts()) {
        m_core.AdvanceScripts(delta);
        if (!m_showUiPreview) m_uiPreview.Actions().Update(delta);
    }
    if (m_showUiPreview) {
        auto& input = m_runtime->GetInput();
        int width = 0;
        int height = 0;
        m_runtime->Renderer().GetLogicalSize(width, height);
        (void)m_uiPreview.Update(input, width, height, delta);
        if (auto* scripts = m_core.Scripts())
            scripts->RenderRetained(px::script::RenderPhase::BeforeUI);
        m_uiPreview.Render(m_runtime->Renderer());
        if (auto* scripts = m_core.Scripts())
            scripts->RenderRetained(px::script::RenderPhase::AfterUI);
        return;
    }
    const auto ticked =
        m_core.Preview()->Tick(now, delta, m_runtime->GetClock().RealDeltaSeconds());
    if (m_storyDebugger) {
        m_storyDebugger->Poll();
        PushStoryDebugEvents();
    }
    if (!ticked.accepted) {
        Json diagnostics = Json::array();
        for (const auto& diagnostic : ticked.diagnostics)
            diagnostics.push_back(PreviewDiagnosticJson(diagnostic));
        m_events->Push("diagnostics",
                       Json{{"diagnostics", std::move(diagnostics)}});
    }
    m_choices = px::preview::CurrentChoices(*m_session);
    // Story variables as screen data, as in the Player (vars.<name>, ...).
    m_variableData.Publish(m_hud, m_gameCatalog.Variables(), &m_session->Variables(),
                           m_session->Variables().TextLocale(), false, false);
    if (m_hud.CurrentScreen() == px::ui::GalgameUI::Screen::HUD)
        (void)m_hud.RefreshHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
    auto& input = m_runtime->GetInput();
    int width = 0;
    int height = 0;
    m_runtime->Renderer().GetLogicalSize(width, height);
    const bool consumed = m_hud.Update(input, width, height, delta);
    if (m_settleHudFrames > 0) {
        m_hud.FinishShowTransitions();
        --m_settleHudFrames;
    }
    // On the HUD, or under a story overlay (the phone), a click no control
    // took advances the Story, as in the Player.
    if (!consumed && input.LeftClick() && m_core.ClickAdvancesStory(m_hud)) {
        (void)m_core.Preview()->Advance();
    }
    m_core.Render(m_hud, m_runtime->Renderer());
    (void)m_core.Preview()->Events();
}

}  // namespace px::preview_host
