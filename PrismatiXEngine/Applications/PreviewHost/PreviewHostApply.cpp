// PreviewHost: applying a story, a UI scene or a performance, activating UI
// controls and seeking a performance.
#include "Applications/PreviewHost/PreviewHost.h"

namespace px::preview_host {

void PreviewHost::Apply(const Json& request, const bool incremental) {
    spdlog::info("Preview apply request received");
    const auto projectRoot = RequiredString(request, "projectRoot");
    const auto documentId = RequiredString(request, "documentId");
    const auto irPath = RequiredString(request, "irPath");
    const auto revision = request.find("committedRevision");
    if (!projectRoot || !documentId || !irPath || revision == request.end() || !revision->is_number_unsigned()) {
        Write(Error(request, "invalid-apply-request", "projectRoot, documentId, committedRevision and irPath are required"));
        return;
    }
    const std::uint64_t committedRevision = revision->get<std::uint64_t>();
    if (const auto current = m_appliedRevisions.find(*documentId); current != m_appliedRevisions.end() && committedRevision <= current->second) {
        Json response = Response(request, "staleRevision");
        response["documentId"] = *documentId;
        response["requestedRevision"] = committedRevision;
        response["appliedRevision"] = current->second;
        Write(response);
        return;
    }
    const auto current = m_appliedRevisions.find(*documentId);
    if (incremental && (current == m_appliedRevisions.end() || committedRevision != current->second + 1)) {
        Json response = Response(request, "resyncRequired");
        response["documentId"] = *documentId;
        response["requestedRevision"] = committedRevision;
        response["appliedRevision"] = current == m_appliedRevisions.end() ? 0 : current->second;
        response["reason"] = "revisionGap";
        Write(response);
        return;
    }
    const auto loaded = ReadProjectFile(*projectRoot, *irPath);
    if (!loaded) {
        Write(Error(request, "invalid-ir-path", "Runtime IR must be an existing file inside the project root"));
        return;
    }
    const px::sdk::RuntimeIrParseResult parsed = px::sdk::ParseRuntimeIr(loaded->second);
    spdlog::info("Runtime IR parsed operations={}", parsed.document.operations.size());
    if (!parsed.Valid()) {
        Json response = Response(request, "runtimeIrRejected");
        response["documentId"] = *documentId;
        response["requestedRevision"] = committedRevision;
        response["diagnostics"] = Json::array();
        for (const auto& diagnostic : parsed.diagnostics) {
            response["diagnostics"].push_back({ { "code", diagnostic.code }, { "message", diagnostic.message }, { "operationIndex", diagnostic.operationIndex } });
        }
        Write(response);
        return;
    }
    if (parsed.document.documentId != *documentId || parsed.document.committedRevision != committedRevision) {
        Write(Error(request, "ir-identity-mismatch", "Runtime IR identity or committed revision does not match the request"));
        return;
    }
    std::unordered_map<std::string, RuntimeSourceLocation> runtimeSources;
    std::optional<std::string> runtimeSourceMapText;
    std::string runtimeSourceMapPath;
    std::filesystem::path sourceMapPath = px::PathFromUtf8(*irPath);
    sourceMapPath.replace_extension(".pxmap");
    std::error_code sourceMapError;
    const bool sourceMapExists = std::filesystem::is_regular_file(
        px::PathFromUtf8(*projectRoot) / sourceMapPath, sourceMapError);
    if (!sourceMapError && sourceMapExists) {
        const auto sourceMapFile = ReadProjectFile(*projectRoot, px::PathToUtf8(sourceMapPath));
        const auto sourceMap = sourceMapFile
            ? px::sdk::ParseSourceMap(sourceMapFile->second)
            : px::sdk::SourceMapParseResult{};
        if (!sourceMapFile || !sourceMap.Valid() ||
            sourceMap.document.documentId != *documentId ||
            sourceMap.document.mappings.size() !=
                parsed.document.operations.size()) {
            Write(Error(request, "source-map-rejected", "Runtime source map identity or schema is invalid"));
            return;
        }
        for (const auto& entry : sourceMap.document.mappings) {
            if (!runtimeSources.emplace(
                    entry.sourceId,
                    RuntimeSourceLocation{sourceMap.document.documentId,
                                          entry.sourceUri})
                     .second) {
                Write(Error(request, "source-map-rejected", "Runtime source map sourceId values must be unique"));
                return;
            }
        }
        for (const auto& operation : parsed.document.operations) {
            const auto* mapping =
                sourceMap.document.Find(operation.operationId);
            if (!mapping || mapping->sourceId != operation.sourceId ||
                mapping->startLine != operation.sourceLine) {
                Write(Error(request, "source-map-rejected", "Runtime source map does not cover every Runtime IR operation"));
                return;
            }
        }
        runtimeSourceMapText = sourceMapFile->second;
        runtimeSourceMapPath = px::PathToUtf8(sourceMapPath);
    }
    // A patch keeps the running session: `prismatix dev` sends one only
    // when Story text alone changed (the media the session reads from its
    // own revision folder are the same), from the next revision's folder.
    const bool keepRuntime = incremental && m_runtime && m_session && m_core.Preview();
    if (!keepRuntime && !EnsureRuntime(loaded->first)) {
        Write(Error(request, m_runtimeStartupErrorCode.empty() ? "runtime-start-failed" : m_runtimeStartupErrorCode, m_runtimeStartupErrorMessage.empty() ? "Native preview runtime could not start" : m_runtimeStartupErrorMessage));
        return;
    }
    if (runtimeSourceMapText &&
        !m_session->SetSourceMapText(*runtimeSourceMapText,
                                     runtimeSourceMapPath)) {
        Write(Error(request, "source-map-rejected",
                    "Runtime session rejected the canonical source map"));
        return;
    }
    spdlog::info("Native runtime ready");
    const px::sdk::PreviewApplyRequest previewRequest{
        *documentId, committedRevision, loaded->second, *irPath};
    const px::sdk::PreviewApplyResult previewApply =
        incremental ? m_core.Preview()->Patch(previewRequest)
                    : m_core.Preview()->Apply(previewRequest);
    if (!previewApply.accepted) {
        Json response = Error(request, "runtime-program-rejected", "RuntimeSession rejected the compiled Runtime IR program");
        response["diagnostics"] = Json::array();
        for (const auto& diagnostic : previewApply.diagnostics) {
            response["diagnostics"].push_back(
                PreviewDiagnosticJson(diagnostic));
        }
        Write(response);
        (void)m_core.Preview()->Events();
        return;
    }
    spdlog::info("Runtime IR program started");
    if (!previewApply.inPlace) {
        m_previewSaves.clear();
        m_pendingPreviewSave.reset();
        m_previewActions.clear();
    }
    m_runtimeSources = std::move(runtimeSources);
    m_showUiPreview = false;
    m_activeUiSceneId.clear();
    m_activeUiRevision = 0;
    m_lastUiDebugState.clear();
    m_activePerformanceSceneId.clear();
    m_choices.clear();
    (void)m_hud.ShowHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
    m_appliedRevisions[*documentId] = committedRevision;
    Json response = Response(request, "runtimeIrApplied");
    response["documentId"] = *documentId;
    response["appliedRevision"] = committedRevision;
    response["operationCount"] = parsed.document.operations.size();
    response["applyMode"] = !incremental
        ? "fullRuntimeRestart"
        : previewApply.inPlace ? "inPlaceRuntimeIrPatch"
                               : "structuralRuntimeRestart";
    response["characterCount"] = m_characterCount;
    response["characterResourcesRevision"] = m_characterResourcesDeclared ? px::sdk::kCharacterResourcesContractRevision : 0;
    response["gameCatalogResourcesRevision"] = m_gameCatalogResourcesDeclared ? px::sdk::kGameCatalogResourcesContractRevision : 0;
    response["gameCatalogVariableCount"] = m_gameCatalogVariableCount;
    response["gameCatalogInputBindingCount"] = m_gameCatalogInputBindingCount;
    response["gameCatalogGalleryItemCount"] = m_gameCatalogGalleryItemCount;
    response["renderMode"] = "nativeWindow";
    response["logicalWidth"] = m_resolution.width;
    response["logicalHeight"] = m_resolution.height;
    Write(response);
    (void)m_core.Preview()->Events();
}

void PreviewHost::ApplyUiScene(const Json& request) {
    const auto projectRoot = RequiredString(request, "projectRoot");
    const auto sceneId = RequiredString(request, "sceneId");
    const auto uiPath = RequiredString(request, "uiPath");
    const auto revision = request.find("revision");
    if (!projectRoot || !sceneId || !uiPath || revision == request.end() || !revision->is_number_unsigned()) {
        Write(Error(request, "invalid-ui-apply-request", "projectRoot, sceneId, uiPath and revision are required"));
        return;
    }
    const std::uint64_t requestedRevision = revision->get<std::uint64_t>();
    if (const auto current = m_appliedUiRevisions.find(*sceneId); current != m_appliedUiRevisions.end() && requestedRevision <= current->second) {
        Json response = Response(request, "staleUiRevision");
        response["sceneId"] = *sceneId;
        response["requestedRevision"] = requestedRevision;
        response["appliedRevision"] = current->second;
        Write(response);
        return;
    }
    const auto loaded = ReadProjectFile(*projectRoot, *uiPath);
    const auto project = ReadProjectFile(*projectRoot, "project.pxproject");
    if (!loaded || !project) {
        Write(Error(request, "invalid-ui-path", "UI scene and project manifest must exist inside the project root"));
        return;
    }
    const Json authoredDocument = Json::parse(loaded->second, nullptr, false);
    const px::sdk::UiParseResult parsed = px::sdk::ParseUi(loaded->second);
    if (!parsed.Valid()) {
        Json response = Response(request, "uiRejected");
        response["sceneId"] = *sceneId;
        response["requestedRevision"] = requestedRevision;
        response["diagnostics"] = Json::array();
        for (const auto& diagnostic : parsed.diagnostics) {
            std::string nodeId;
            if (authoredDocument.is_object() && authoredDocument.contains("nodes") && authoredDocument["nodes"].is_array() && diagnostic.nodeIndex < authoredDocument["nodes"].size()) {
                nodeId = authoredDocument["nodes"][diagnostic.nodeIndex].value("id", std::string{});
            }
            response["diagnostics"].push_back(UiDiagnostic("error", diagnostic.code, "SDK.UI.Contract", diagnostic.message, "nodeIndex=" + std::to_string(diagnostic.nodeIndex), *sceneId, *uiPath, nodeId));
        }
        Write(response);
        return;
    }
    if (parsed.document.id != *sceneId || parsed.document.revision != requestedRevision) {
        Write(Error(request, "ui-identity-mismatch", "UI scene identity or revision does not match the request"));
        return;
    }
    Json manifest = Json::parse(project->second, nullptr, false);
    if (manifest.is_discarded() || !manifest.is_object()) {
        Write(Error(request, "invalid-project-manifest", "Project manifest is not valid JSON"));
        return;
    }
    std::unordered_map<std::string, std::string> assets;
    if (manifest.contains("assets") && manifest["assets"].is_array()) {
        for (const auto& asset : manifest["assets"]) {
            if (!asset.contains("id") || !asset["id"].is_string() || !asset.contains("source") || !asset["source"].is_string()) continue;
            const auto source = SafeProjectRelativePath(asset["source"].get<std::string>());
            if (source && IsProjectRegularFile(loaded->first, *source)) assets.emplace(asset["id"].get<std::string>(), *source);
        }
    }
    std::unordered_map<std::string, std::string> components;
    if (manifest.contains("uiComponents") && manifest["uiComponents"].is_array()) {
        for (const auto& component : manifest["uiComponents"]) {
            if (!component.is_object() || !component.contains("id") || !component["id"].is_string() || !component.contains("source") || !component["source"].is_string()) continue;
            const auto source = SafeProjectRelativePath(component["source"].get<std::string>());
            if (source && IsProjectRegularFile(loaded->first, *source)) components.emplace(component["id"].get<std::string>(), *source);
        }
    }
    if (!EnsureRuntime(loaded->first)) {
        Write(Error(request, m_runtimeStartupErrorCode.empty() ? "runtime-start-failed" : m_runtimeStartupErrorCode, m_runtimeStartupErrorMessage.empty() ? "Native preview runtime could not start" : m_runtimeStartupErrorMessage));
        return;
    }
    const std::uint64_t actionCountBefore = m_uiActionCount;
    const auto previewAction = [this](const px::ui::ActionInvocation& invocation) {
        if (invocation.context.signal != "ui.onClick") {
            m_lastUiAction = invocation.action;
            ++m_uiActionCount;
        }
        spdlog::info("Native UI preview behavior action {}", invocation.action);
        return px::Status::Ok();
    };
    if (auto provider = std::dynamic_pointer_cast<px::ui::BuiltInActionProvider>(m_uiPreview.Actions().FindProvider("builtin"))) {
        provider->SetFallback(previewAction);
    }
    else {
        auto createdProvider = std::make_shared<px::ui::BuiltInActionProvider>();
        createdProvider->SetFallback(previewAction);
        if (const auto status = m_uiPreview.Actions().RegisterProvider(std::move(createdProvider)); !status) {
            Write(Error(request, "ui-action-provider-rejected", StatusMessage(status, "Runtime UI action provider could not be configured")));
            return;
        }
    }
    const auto applicationOptions = [&]() {
        return px::ui::UiApplicationOptions{ .sourcePath = *uiPath,
                                                   .resolveAsset = [&assets](const std::string_view assetId) -> std::optional<std::string> {
                                                       const auto found = assets.find(std::string(assetId));
                                                       return found == assets.end() ? std::nullopt : std::optional<std::string>{ found->second };
                                                   },
                                                   .loadComponent = [&components, projectRoot = *projectRoot](const std::string_view componentId) -> std::optional<px::ui::UiComponentSource> {
                                                       const auto found = components.find(std::string(componentId));
                                                       if (found == components.end()) return std::nullopt;
                                                       const auto source = ReadProjectFile(projectRoot, found->second);
                                                       return source ? std::optional<px::ui::UiComponentSource>{ px::ui::UiComponentSource{ found->second, source->second } } : std::nullopt;
                                                   },
                                                   .loadMotion = [projectRoot = *projectRoot](const std::string_view path) -> std::optional<std::string> {
                                                       const auto source = ReadProjectFile(projectRoot, std::string(path));
                                                       return source ? std::optional<std::string>{source->second} : std::nullopt;
                                                   },
                                                   .viewModel = &m_uiPreviewViewModel,
                                                   .previewSafeMode = true,
                                                   .diagnosticOverlay = false,
                                                   .observeAction =
                                                       [this](const px::sdk::UiAction& action, const px::Status& status) {
                                                           if (!status) {
                                                               spdlog::warn("Native UI preview Action {} was rejected: {}", action.id, StatusMessage(status, "unknown error"));
                                                               return;
                                                           }
                                                           m_lastUiAction = action.id;
                                                           ++m_uiActionCount;
                                                           spdlog::info("Native UI preview Action {} dispatched", action.id);
                                                       } };
    };
    UiPreviewUpdatePlan updatePlan;
    if (m_activeUiSceneId == *sceneId) {
        if (const auto previous = m_appliedUiDocuments.find(*sceneId); previous != m_appliedUiDocuments.end())
            updatePlan = PlanUiPreviewUpdate(previous->second, authoredDocument);
        else
            updatePlan.reason = "missingPreviousDocument";
    }
    else if (!m_activeUiSceneId.empty()) {
        updatePlan.reason = "activeSceneChanged";
    }
    px::ui::UiApplication application(m_uiPreview);
    auto applied = updatePlan.patch ? application.PatchDocumentProperties(parsed.document, applicationOptions()) : application.ApplyDocument(parsed.document, applicationOptions());
    bool patchFallback = false;
    if (!applied && updatePlan.patch) {
        for (const auto& diagnostic : applied.Diagnostics()) spdlog::warn("Native UI preview property patch rejected: {} {}", diagnostic.code, diagnostic.message);
        patchFallback = true;
        updatePlan.patch = false;
        updatePlan.reason = "propertyPatchFailed";
        applied = application.ApplyDocument(parsed.document, applicationOptions());
    }
    if (!applied) {
        Json response = Response(request, "uiRejected");
        response["sceneId"] = *sceneId;
        response["requestedRevision"] = requestedRevision;
        response["diagnostics"] = Json::array();
        for (const auto& diagnostic : applied.Diagnostics()) {
            response["diagnostics"].push_back(UiDiagnostic(
                px::diag::ToString(diagnostic.severity),
                diagnostic.code,
                diagnostic.category,
                diagnostic.message,
                diagnostic.details,
                diagnostic.source.resourceId.empty() ? std::string_view(*sceneId) : std::string_view(diagnostic.source.resourceId),
                diagnostic.source.path.empty() ? std::string_view(*uiPath) : std::string_view(diagnostic.source.path),
                diagnostic.source.nodeId,
                diagnostic.source.property,
                diagnostic.source.line,
                diagnostic.source.column
            ));
        }
        Write(response);
        return;
    }
    const auto summary = applied.TakeValue();
    m_showUiPreview = true;
    m_activeUiSceneId = *sceneId;
    m_activeUiRevision = requestedRevision;
    m_activePerformanceSceneId.clear();
    m_lastUiDebugState.clear();
    m_appliedUiRevisions[*sceneId] = requestedRevision;
    m_appliedUiDocuments[*sceneId] = authoredDocument;
    Json response = Response(request, "uiApplied");
    response["sceneId"] = *sceneId;
    response["appliedRevision"] = requestedRevision;
    response["nodeCount"] = summary.nodeCount;
    response["actionBindingCount"] = summary.actionBindingCount;
    response["behaviorNodeCount"] = summary.behaviorNodeCount;
    response["behaviorTriggerCount"] = summary.behaviorTriggerCount;
    response["animationClipCount"] = summary.animationClipCount;
    response["animationTrackCount"] = summary.animationTrackCount;
    response["actionsDispatchedDuringApply"] = m_uiActionCount - actionCountBefore;
    response["renderMode"] = "nativeWindow";
    response["updateKind"] = updatePlan.patch ? "patch" : "reload";
    response["changedNodeCount"] = updatePlan.changedNodeCount;
    response["reloadReason"] = updatePlan.patch ? "" : updatePlan.reason;
    response["patchFallback"] = patchFallback;
    Write(response);
    m_events->Push("state", Json{ { "scope", "uiPreview" }, { "state", updatePlan.patch ? "patched" : "reloaded" }, { "sceneId", *sceneId }, { "appliedRevision", requestedRevision } });
}

void PreviewHost::ActivateUiControl(const Json& request) {
    const auto nodeId = RequiredString(request, "nodeId");
    if (!nodeId) {
        Write(Error(request, "invalid-ui-control-activation", "nodeId is required"));
        return;
    }
    if (!m_showUiPreview && m_core.Preview() && m_hud.Root()) {
        const auto state = m_core.Preview()->State();
        if (request.value("documentId", std::string{}) != state.documentId ||
            request.value("revision", 0ULL) != state.revision) {
            Write(Error(request, "ui-preview-identity-mismatch", "Control activation must target the applied Runtime revision"));
            return;
        }
        const auto activated = m_hud.ActivateUiControl(*nodeId);
        if (!activated) {
            Write(Error(request, "ui-control-not-activatable", StatusMessage(activated, "Control action was rejected")));
            return;
        }
        Write(RuntimeStateResponse(request, "uiControlActivated"));
        return;
    }
    if (!m_showUiPreview || m_activeUiSceneId.empty() || !m_uiPreview.Root()) {
        Write(Error(request, "ui-preview-not-active", "Apply a UI scene before activating a control"));
        return;
    }
    if (request.value("documentId", std::string{}) != m_activeUiSceneId || request.value("revision", 0ULL) != m_activeUiRevision) {
        Write(Error(request, "ui-preview-identity-mismatch", "Control activation must target the active UI scene revision"));
        return;
    }
    const auto parsedNodeId = px::Uuid::Parse(*nodeId);
    if (!parsedNodeId) {
        Write(Error(request, "invalid-ui-control-id", "nodeId must be a canonical Runtime UUID"));
        return;
    }
    auto* button = dynamic_cast<px::ui::Button*>(m_uiPreview.Root()->Find(*parsedNodeId));
    if (!button) {
        Write(Error(request, "ui-control-not-activatable", "nodeId must identify a Button-compatible control in the active UI scene"));
        return;
    }
    const std::uint64_t actionCountBefore = m_uiActionCount;
    button->Activate();
    if (m_uiActionCount == actionCountBefore) {
        Write(Error(request, "ui-control-action-not-dispatched", "The selected control is disabled, unbound, or its Action was rejected"));
        return;
    }
    Json response = Response(request, "uiControlActivated");
    response["sceneId"] = m_activeUiSceneId;
    response["nodeId"] = *nodeId;
    response["actionId"] = m_lastUiAction;
    Write(response);
    m_events->Push("state", Json{ { "scope", "uiPreview" },
                                  { "state", "controlActivated" },
                                  { "sceneId", m_activeUiSceneId },
                                  { "nodeId", *nodeId },
                                  { "actionId", m_lastUiAction },
                                  { "appliedRevision", m_activeUiRevision } });
}

void PreviewHost::SeekPerformance(const Json& request) {
    const auto projectRoot = RequiredString(request, "projectRoot");
    const auto sceneId = RequiredString(request, "sceneId");
    const auto performancePath = RequiredString(request, "performancePath");
    const auto revision = request.find("revision");
    const auto time = request.find("time");
    if (!projectRoot || !sceneId || !performancePath || revision == request.end() || !revision->is_number_unsigned() || time == request.end() || !time->is_number()) {
        Write(Error(request, "invalid-performance-seek", "projectRoot, sceneId, performancePath, revision and time are required"));
        return;
    }
    const auto loaded = ReadProjectFile(*projectRoot, *performancePath);
    const auto project = ReadProjectFile(*projectRoot, "project.pxproject");
    if (!loaded || !project) {
        Write(Error(request, "invalid-performance-path", "Performance and project manifest must exist inside the project root"));
        return;
    }
    Json document = Json::parse(loaded->second, nullptr, false);
    const std::uint64_t requestedRevision = revision->get<std::uint64_t>();
    const double requestedTime = time->get<double>();
    if (const auto current = m_appliedPerformanceRevisions.find(*sceneId);
        current != m_appliedPerformanceRevisions.end() && requestedRevision < current->second) {
        Write(Error(request, "stale-performance-revision", "Performance revision is older than the applied Runtime state"));
        return;
    }
    if (!EnsureRuntime(loaded->first)) {
        Write(Error(request, m_runtimeStartupErrorCode.empty() ? "runtime-start-failed" : m_runtimeStartupErrorCode, m_runtimeStartupErrorMessage.empty() ? "Native preview runtime could not start" : m_runtimeStartupErrorMessage));
        return;
    }
    const auto previewPlan = px::preview::BuildPerformancePreviewPlan(
        loaded->second, project->second, m_gameCatalog, *sceneId,
        requestedTime, [this](const std::string_view path) {
            return m_runtime && m_runtime->VFS().Exists(std::string(path));
        });
    if (!previewPlan) {
        const auto& diagnostics = previewPlan.Diagnostics();
        Write(Error(
            request,
            diagnostics.empty() ? "invalid-performance-preview"
                                : diagnostics.front().code,
            diagnostics.empty()
                ? "Performance could not be planned by RuntimeCore"
                : diagnostics.front().message));
        return;
    }
    if (previewPlan.Value().revision != requestedRevision) {
        Write(Error(request, "performance-identity-mismatch",
                    "Performance revision does not match the requested revision"));
        return;
    }
    const auto& plan = previewPlan.Value();
    const double seekTime = plan.seekTime;

    std::uint64_t performanceUiRevision = 0;
    if (!plan.uiSceneId.empty()) {
        const auto uiPath = RequiredString(request, "uiPath");
        if (!uiPath) {
            Write(Error(request, "missing-performance-ui-scene",
                        "A Performance with stage.uiSceneId requires a project-relative uiPath"));
            return;
        }
        const auto loadedUi = ReadProjectFile(*projectRoot, *uiPath);
        if (!loadedUi) {
            Write(Error(request, "invalid-performance-ui-path",
                        "The bound Performance UI scene must exist inside the project root"));
            return;
        }
        const auto parsedUi = px::sdk::ParseUi(loadedUi->second);
        if (!parsedUi.Valid() || parsedUi.document.id != plan.uiSceneId) {
            Write(Error(request, "performance-ui-identity-mismatch",
                        "The UI scene identity does not match stage.uiSceneId"));
            return;
        }
        performanceUiRevision = parsedUi.document.revision;
        const Json manifest = Json::parse(project->second, nullptr, false);
        std::unordered_map<std::string, std::string> assets;
        if (manifest.is_object() && manifest.contains("assets") &&
            manifest["assets"].is_array()) {
            for (const auto& asset : manifest["assets"]) {
                if (!asset.is_object() || !asset.contains("id") ||
                    !asset["id"].is_string() ||
                    !asset.contains("source") ||
                    !asset["source"].is_string())
                    continue;
                const auto source = SafeProjectRelativePath(
                    asset["source"].get<std::string>());
                if (source && IsProjectRegularFile(loadedUi->first, *source))
                    assets.emplace(asset["id"].get<std::string>(),
                                   *source);
            }
        }
        std::unordered_map<std::string, std::string> components;
        if (manifest.is_object() && manifest.contains("uiComponents") &&
            manifest["uiComponents"].is_array()) {
            for (const auto& component : manifest["uiComponents"]) {
                if (!component.is_object() || !component.contains("id") ||
                    !component["id"].is_string() ||
                    !component.contains("source") ||
                    !component["source"].is_string())
                    continue;
                const auto source = SafeProjectRelativePath(
                    component["source"].get<std::string>());
                if (source && IsProjectRegularFile(loadedUi->first, *source))
                    components.emplace(
                        component["id"].get<std::string>(), *source);
            }
        }
        m_hud.SetUiAssetResolver(
            [assets = std::move(assets)](
                const std::string_view id) -> std::optional<std::string> {
                const auto found = assets.find(std::string(id));
                return found == assets.end()
                           ? std::nullopt
                           : std::optional<std::string>{found->second};
            });
        m_hud.SetUiComponentLoader(
            [components = std::move(components),
             root = *projectRoot](const std::string_view id)
                -> std::optional<px::ui::UiComponentSource> {
                const auto found = components.find(std::string(id));
                if (found == components.end()) return std::nullopt;
                const auto source = ReadProjectFile(root, found->second);
                return source
                           ? std::optional<px::ui::UiComponentSource>{
                                 px::ui::UiComponentSource{
                                     found->second, source->second}}
                           : std::nullopt;
            });
        m_hud.SetUiMotionLoader(
            [root = *projectRoot](const std::string_view path) -> std::optional<std::string> {
                const auto source = ReadProjectFile(root, std::string(path));
                return source ? std::optional<std::string>{source->second} : std::nullopt;
            });
        const auto registered = m_hud.RegisterTemplate(
            px::ui::GalgameUI::Screen::Title, loadedUi->second, *uiPath);
        const auto shown = registered ? m_hud.ShowTitle() : registered;
        if (!shown) {
            Write(Error(request, "performance-ui-apply-failed",
                        StatusMessage(shown,
                                      "The bound UI scene could not be installed")));
            return;
        }
    } else {
        (void)m_hud.ShowHUD(px::preview::DialogueView(*m_session, m_choices, &m_gameCatalog));
    }

    m_showUiPreview = false;
    m_activeUiSceneId.clear();
    m_activeUiRevision = 0;
    m_lastUiDebugState.clear();
    UiPreviewUpdatePlan updatePlan;
    if (m_activePerformanceSceneId == *sceneId) {
        if (const auto previous = m_appliedPerformanceDocuments.find(*sceneId); previous != m_appliedPerformanceDocuments.end())
            updatePlan = PlanPerformancePreviewUpdate(previous->second, document);
        else
            updatePlan.reason = "missingPreviousPerformance";
    }
    else if (!m_activePerformanceSceneId.empty() || m_session) {
        updatePlan.reason = "activePreviewChanged";
    }
    px::preview::ApplyPerformancePreviewPlan(*m_session, plan);
    if (!plan.uiSceneId.empty()) {
        const auto uiStatus =
            px::preview::ApplyPerformancePreviewUiPlan(m_hud, plan);
        if (!uiStatus) {
            Write(Error(request, "performance-ui-plan-rejected",
                        StatusMessage(uiStatus,
                                      "The sampled UI Timeline plan was rejected")));
            return;
        }
    }
    const std::size_t nodeCount = plan.nodes.size();
    Json response = Response(request, "performanceSeeked");
    response["sceneId"] = *sceneId;
    response["revision"] = requestedRevision;
    response["time"] = seekTime;
    response["nodeCount"] = nodeCount;
    response["unsafeEventsSkipped"] = plan.unsafeEventsSkipped;
    response["uiSceneId"] = plan.uiSceneId;
    response["uiRevision"] = performanceUiRevision;
    response["uiControls"] = Json::array();
    for (const auto& control : plan.uiControls) {
        response["uiControls"].push_back(
            {{"clipId", control.clipId},
             {"targetId", control.targetId},
             {"visible", control.visible}});
    }
    response["uiAnimation"] = plan.uiAnimation
                                  ? Json{{"clipId", plan.uiAnimation->clipId},
                                         {"animationClipId", plan.uiAnimation->animationClipId},
                                         {"offsetSeconds", plan.uiAnimation->offsetSeconds},
                                         {"playing", plan.uiAnimation->playing}}
                                  : Json(nullptr);
    response["updateKind"] = updatePlan.patch ? "patch" : "reload";
    response["changedNodeCount"] = updatePlan.changedNodeCount;
    response["reloadReason"] = updatePlan.patch ? "" : updatePlan.reason;
    m_activePerformanceSceneId = *sceneId;
    m_appliedPerformanceRevisions[*sceneId] = requestedRevision;
    m_appliedPerformanceDocuments[*sceneId] = document;
    Write(response);
    m_events->Push("state", Json{ { "scope", "performancePreview" },
                                  { "state", updatePlan.patch ? "patched" : "reloaded" },
                                  { "sceneId", *sceneId },
                                  { "revision", requestedRevision },
                                  { "time", seekTime } });
}

}  // namespace px::preview_host
