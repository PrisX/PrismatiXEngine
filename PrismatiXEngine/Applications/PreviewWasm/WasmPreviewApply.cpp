// WasmPreview: applying and patching a compiled project (px_preview_apply,
// px_preview_patch) and the performance preview it may carry.
#include "Applications/PreviewWasm/WasmPreview.h"
#include "Engine/Text/LanguageTag.h"

namespace px::preview_wasm {

int WasmPreview::Apply(const char* envelopeUtf8, const bool patch) {
    // Used by this apply or dropped with it.
    std::string staged = std::move(m_stagedRuntimeIr);
    m_stagedRuntimeIr = {};
    if (!envelopeUtf8) return 0;
    auto accepted = m_protocol.AcceptApply(envelopeUtf8, patch, &staged);
    staged = {};
    if (!accepted.Accepted() || !m_ready || !m_session) return 0;
    auto& request = *accepted.request;
    // The protocol parsed and checked the Runtime IR: its text is not
    // needed again (a large story's is tens of MB of wasm heap, which
    // never shrinks), and the session takes the parsed document.
    request.runtimeIr = {};
    // The routes it plays and the Story Block of each operation.
    std::vector<std::string> operationSourceIds;
    if (const auto& document = request.runtimeIrDocument) {
        operationSourceIds.reserve(document->operations.size());
        for (const auto& operation : document->operations) {
            operationSourceIds.push_back(operation.sourceId);
            if (operation.kind != "route") continue;
            const auto route = operation.arguments.find("route");
            if (route != operation.arguments.end())
                (void)EnsurePreviewRoute(route->second);
        }
    }
    px::vn::GameCatalog catalog;
    bool characterResourcesDeclared = false;
    const auto projectManifest = m_runtime.VFS().ReadText("project.pxproject");
    if (!projectManifest) {
        m_protocol.Emit(
            "diagnostics",
            Json{{"diagnostics",
                  Json::array({{{"severity", "error"},
                                {"code", "PXWASM-ASSET-002"},
                                {"category", "Preview.Assets"},
                                {"message", "Preview asset manifest is missing from MEMFS."},
                                {"source", {{"documentId", request.documentId}}}}})}}
                .dump());
        return 0;
    }
    const auto characterStatus = catalog.LoadCharacterResources(
        *projectManifest,
        [this](const std::string_view uri) {
            return m_runtime.VFS().ReadText(std::string(uri));
        },
        [this](const std::string_view uri) {
            return m_runtime.VFS().Exists(std::string(uri));
        },
        characterResourcesDeclared);
    if (!characterStatus) {
        Json diagnostics = Json::array();
        for (const auto& diagnostic : characterStatus.Diagnostics()) {
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", diagnostic.code},
                 {"category", diagnostic.category},
                 {"message", diagnostic.message},
                 {"details", diagnostic.details},
                 {"source",
                  {{"documentId", request.documentId},
                   {"blockId", diagnostic.source.nodeId},
                   {"path", diagnostic.source.path},
                   {"line", diagnostic.source.line}}}});
        }
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", diagnostics}}.dump());
        return 0;
    }
    const Json project = Json::parse(*projectManifest, nullptr, false);
    const std::string catalogPath =
        project.is_object()
            ? project.value("gameCatalog", std::string{})
            : std::string{};
    const auto catalogText = catalogPath.empty()
                                 ? std::optional<std::string>{}
                                 : m_runtime.VFS().ReadText(catalogPath);
    if (!catalogText || !catalogPath.ends_with(".pxgame")) {
        m_protocol.Emit(
            "diagnostics",
            Json{{"diagnostics",
                  Json::array({{{"severity", "error"},
                                {"code", "PXWASM-ASSET-003"},
                                {"category", "Preview.Assets"},
                                {"message", "Canonical GameCatalog is missing from the Preview BuildArtifact."},
                                {"source", {{"documentId", request.documentId}}}}})}}
                .dump());
        return 0;
    }
    const auto catalogStatus = catalog.LoadCanonical(
        *catalogText, *projectManifest,
        [this](const std::string_view uri) {
            return m_runtime.VFS().Exists(std::string(uri));
        }, catalogPath);
    if (!catalogStatus) {
        Json diagnostics = Json::array();
        for (const auto& value : catalogStatus.Diagnostics()) {
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", value.code},
                 {"category", value.category},
                 {"message", value.message},
                 {"details", value.details},
                 {"source", {{"documentId", request.documentId},
                              {"path", value.source.path}}}});
        }
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", diagnostics}}.dump());
        return 0;
    }
    m_session->VM().SetGameCatalog(catalog);
    const ProjectPresentation presentation =
        LoadProjectPresentation(*projectManifest, request.documentId);
    if (!InstallRuntimeFiles(request.runtimeFilesJson)) return 0;
    std::optional<px::preview::LocalizationPreviewTable>
        localizationTable;
    if (!request.localizationJson.empty()) {
        auto localized = px::preview::BuildLocalizationPreviewTable(
            request.localizationJson);
        if (!localized) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : localized.Diagnostics()) {
                diagnostics.push_back(
                    {{"severity", px::diag::ToString(diagnostic.severity)},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"source",
                      {{"documentId", diagnostic.source.resourceId},
                       {"blockId", diagnostic.source.nodeId},
                       {"path", diagnostic.source.path},
                       {"property", diagnostic.source.property},
                       {"line", diagnostic.source.line}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
            return 0;
        }
        localizationTable = localized.TakeValue();
        m_previewSettings.language = localizationTable->locale;
        m_previewSettings.languages = {localizationTable->locale};
        m_previewSettings.languageNames = {px::language::DisplayName(localizationTable->locale)};
        m_runtime.Renderer().SetTextLocale(localizationTable->locale);
        m_hud.SetStockTextLocale(localizationTable->locale);
        m_session->VM().SetCharacterLocale(localizationTable->locale);
        if (!localizationTable->diagnostics.empty()) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic :
                 localizationTable->diagnostics) {
                diagnostics.push_back(
                    {{"severity", px::diag::ToString(diagnostic.severity)},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"source",
                      {{"documentId", diagnostic.source.resourceId},
                       {"blockId", diagnostic.source.nodeId},
                       {"path", diagnostic.source.path},
                       {"property", diagnostic.source.property},
                       {"line", diagnostic.source.line}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
        }
        m_session->VM().SetTextFilter(
            [entries = localizationTable->entries](
                const std::string& sourceId,
                const std::string& fallback) {
                const auto found = entries.find(sourceId);
                return found == entries.end() ? fallback
                                              : found->second.text;
            });
    } else if (!presentation.locale.empty()) {
        // Like the Player and the native Preview: the project's default
        // locale, its strings and its font chain.
        m_previewSettings.language = presentation.locale;
        m_previewSettings.languages = {presentation.locale};
        m_previewSettings.languageNames = {px::language::DisplayName(presentation.locale)};
        m_runtime.Renderer().SetTextLocale(presentation.locale,
                                           presentation.fonts);
        m_hud.SetStockTextLocale(presentation.locale);
        m_session->VM().SetCharacterLocale(presentation.locale);
        m_session->VM().SetTextFilter(
            [strings = presentation.strings](const std::string& id,
                                             const std::string& fallback) {
                const auto found = strings.find(id);
                return found == strings.end() ? fallback : found->second;
            });
    } else {
        m_session->VM().SetTextFilter({});
        m_previewSettings.language.clear();
        m_previewSettings.languages.clear();
        m_runtime.Renderer().SetTextLocale("und");
        m_session->VM().SetCharacterLocale({});
    }
    const bool uiPreviewRequested = !request.uiSceneJson.empty();
    std::optional<px::preview::PerformancePreviewSequence>
        performanceSequence;
    std::optional<px::preview::PerformancePreviewPlan> performancePlan;
    if (!request.performanceJson.empty()) {
        auto compiled = px::preview::BuildPerformancePreviewSequence(
            request.performanceJson, *projectManifest, catalog,
            request.documentId,
            [this](const std::string_view uri) {
                return m_runtime.VFS().Exists(std::string(uri));
            });
        if (!compiled) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : compiled.Diagnostics()) {
                diagnostics.push_back(
                    {{"severity", "error"},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"source",
                      {{"documentId", request.documentId},
                       {"blockId", diagnostic.source.nodeId},
                       {"path", diagnostic.source.path},
                       {"property", diagnostic.source.property},
                       {"line", diagnostic.source.line}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
            return 0;
        }
        performanceSequence = compiled.TakeValue();
        if (!performanceSequence->uiSceneId.empty() &&
            !uiPreviewRequested) {
            m_protocol.Emit(
                "diagnostics",
                Json{{"diagnostics",
                      Json::array({{{"severity", "error"},
                                    {"code", "PXWASM-PERFORMANCE-UI-001"},
                                    {"category", "Preview.Performance"},
                                    {"message", "Timeline UI clips require a bound authored UI scene."},
                                    {"capability", "timeline.ui.scene"},
                                    {"nativeCheckAvailable", true},
                                    {"suggestion", "Bind a UI scene in Stage, or remove the UI track before Preview."},
                                    {"source", {{"documentId", request.documentId}, {"property", "stage.uiSceneId"}}}}})}}
                    .dump());
            return 0;
        }
        for (const auto& event : performanceSequence->events) {
            const auto* descriptor =
                m_hud.Actions().Catalog().Find(event.actionId);
            px::ui::ActionInvocation invocation;
            invocation.action = event.actionId;
            invocation.arguments = event.arguments;
            invocation.context.sourceScene =
                "performance://" + performanceSequence->sceneId;
            invocation.context.sourceNode =
                px::Uuid::Parse(event.id).value_or(px::Uuid::FromName(
                    "PrismatiX.Performance.Event/" + event.id));
            invocation.context.signal = "timeline.event";
            invocation.context.preview = true;
            bool argumentsValid = false;
            if (descriptor) {
                const auto normalized = m_hud.Actions()
                                            .Catalog()
                                            .ValidateAndNormalize(invocation);
                argumentsValid = static_cast<bool>(normalized);
            }
            if (descriptor && descriptor->available &&
                !descriptor->destructiveInPreview &&
                descriptor->previewSafe && descriptor->deterministic &&
                argumentsValid)
                continue;
            const std::string message = !descriptor
                ? "Timeline event references an Action that is absent from the pinned Runtime catalog."
                : !descriptor->available
                    ? "Timeline event Action is unavailable: " +
                          descriptor->unavailableReason
                    : descriptor->destructiveInPreview ||
                              !descriptor->previewSafe ||
                              !descriptor->deterministic
                        ? "Timeline event Action is blocked by Preview Safe Mode. Run Native Check to verify it."
                        : "Timeline event arguments do not satisfy the typed Action contract.";
            m_protocol.Emit(
                "diagnostics",
                Json{{"diagnostics",
                      Json::array({{{"severity", "error"},
                                    {"code", "PXWASM-PERFORMANCE-EVENT-001"},
                                    {"category", "Preview.Performance"},
                                    {"message", message},
                                    {"capability", "timeline.event.action"},
                                    {"nativeCheckAvailable", true},
                                    {"suggestion", "Choose an available, preview-safe Action with valid typed arguments, or use Ship > Native Check."},
                                    {"source", {{"documentId", request.documentId}, {"nodeId", event.id}, {"property", "payload.actionId"}}}}})}}
                    .dump());
            return 0;
        }
        performancePlan = performanceSequence->Sample(0.0);
    }
    Json uiScene = Json::parse(request.uiSceneJson, nullptr, false);
    std::unordered_map<std::string, px::ui::UiComponentSource>
        uiComponents;
    if (!request.uiSceneJson.empty()) {
        const auto parsedUi = px::sdk::ParseUi(request.uiSceneJson);
        if (!parsedUi.Valid()) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : parsedUi.diagnostics) {
                diagnostics.push_back(
                    {{"severity", "error"},
                     {"code", diagnostic.code},
                     {"category", "SDK.UI.Contract"},
                     {"message", diagnostic.message},
                     {"source",
                      {{"documentId", uiScene.value("id", std::string{})},
                       {"nodeIndex", diagnostic.nodeIndex}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
            return 0;
        }
        if (performanceSequence &&
            !performanceSequence->uiSceneId.empty() &&
            parsedUi.document.id != performanceSequence->uiSceneId) {
            m_protocol.Emit(
                "diagnostics",
                Json{{"diagnostics",
                      Json::array({{{"severity", "error"},
                                    {"code", "PXWASM-PERFORMANCE-UI-002"},
                                    {"category", "Preview.Performance"},
                                    {"message", "The applied UI scene does not match the Performance Stage binding."},
                                    {"capability", "timeline.ui.scene"},
                                    {"nativeCheckAvailable", true},
                                    {"suggestion", "Reapply the UI scene selected by stage.uiSceneId."},
                                    {"source", {{"documentId", request.documentId}, {"property", "stage.uiSceneId"}}}}})}}
                    .dump());
            return 0;
        }
        const Json components = Json::parse(request.uiComponentsJson,
                                            nullptr, false);
        if (components.is_discarded() || !components.is_array()) return 0;
        for (const auto& component : components) {
            if (!component.is_object() ||
                !component.contains("id") ||
                !component["id"].is_string() ||
                !component.contains("document") ||
                !component["document"].is_object()) {
                m_protocol.Emit(
                    "diagnostics",
                    Json{{"diagnostics",
                          Json::array({{{"severity", "error"},
                                        {"code", "PXWASM-UI-COMPONENT-001"},
                                        {"category", "Preview.UI"},
                                        {"message", "Preview UI component payload is invalid."}}})}}
                        .dump());
                return 0;
            }
            const std::string id = component["id"].get<std::string>();
            const std::string sourcePath = component.value(
                "uri", "memory://preview/components/" + id +
                           ".pxuicomponent");
            const std::string json = component["document"].dump();
            const auto parsedComponent =
                px::sdk::ParseUiComponent(json);
            if (!parsedComponent.Valid() ||
                parsedComponent.document.content.id != id) {
                m_protocol.Emit(
                    "diagnostics",
                    Json{{"diagnostics",
                          Json::array({{{"severity", "error"},
                                        {"code", "PXWASM-UI-COMPONENT-002"},
                                        {"category", "Preview.UI"},
                                        {"message", "Preview UI component identity or contract is invalid."},
                                        {"source", {{"documentId", id}, {"path", sourcePath}}}}})}}
                        .dump());
                return 0;
            }
            uiComponents.emplace(
                id, px::ui::UiComponentSource{sourcePath, json});
        }
    }
    constexpr std::string_view runtimeIrPath =
        "memory://preview/runtime-ir.json";
    const px::sdk::PreviewApplyRequest previewRequest{
        request.documentId, request.revision, std::string{},
        std::string(runtimeIrPath), std::move(request.runtimeIrDocument)};
    const px::sdk::PreviewApplyResult previewApply =
        patch ? m_core.Preview()->Patch(previewRequest)
              : m_core.Preview()->Apply(previewRequest);
    const bool runtimeInstalled = previewApply.accepted;
    if (!runtimeInstalled) {
        Json diagnostics = Json::array();
        for (const auto& diagnostic : previewApply.diagnostics) {
            diagnostics.push_back(
                PreviewDiagnosticJson(diagnostic, request.documentId));
        }
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", diagnostics}}.dump());
        return 0;
    }
    const bool performanceChanged =
        performancePlan &&
        (!patch || !previewApply.inPlace ||
         performancePlan->revision != m_performanceRevision);
    const bool performanceRemoved =
        !performancePlan && m_performanceSequence.has_value();
    if ((performanceChanged || performanceRemoved) &&
        m_performanceSequence)
        StopPerformanceAudio();
    if (performanceChanged) {
        px::preview::ApplyPerformancePreviewPlan(*m_session,
                                                 *performancePlan);
        m_performanceAudioSignature = performancePlan->audio.signature;
    }
    m_performanceRevision =
        performancePlan ? performancePlan->revision : 0;
    m_choices.clear();
    if (uiPreviewRequested) {
        std::unordered_map<std::string, std::string> uiAssets;
        const Json manifest = Json::parse(*projectManifest, nullptr, false);
        if (!manifest.is_discarded() && manifest.is_object() &&
            manifest.contains("assets") && manifest["assets"].is_array()) {
            for (const auto& asset : manifest["assets"]) {
                if (asset.is_object() && asset.contains("id") &&
                    asset["id"].is_string() && asset.contains("source") &&
                    asset["source"].is_string())
                    uiAssets.emplace(asset["id"].get<std::string>(),
                                     asset["source"].get<std::string>());
            }
        }
        m_hud.SetUiAssetResolver(
            [assets = std::move(uiAssets)](
                const std::string_view id) -> std::optional<std::string> {
                const auto found = assets.find(std::string(id));
                return found == assets.end()
                           ? std::nullopt
                           : std::optional<std::string>{found->second};
            });
        m_hud.SetUiComponentLoader(
            [components = std::move(uiComponents)](
                const std::string_view id)
                -> std::optional<px::ui::UiComponentSource> {
                const auto found = components.find(std::string(id));
                return found == components.end()
                           ? std::nullopt
                           : std::optional<px::ui::UiComponentSource>{
                                 found->second};
            });
        m_hud.SetUiMotionLoader([this](const std::string_view path) {
            return m_runtime.VFS().ReadText(std::string(path));
        });
        const std::string uiSource =
            "memory://preview/ui/" +
            uiScene.value("id", std::string{"scene"}) + ".pxui";
        const auto registered = m_hud.RegisterTemplate(
            px::ui::GalgameUI::Screen::Title, request.uiSceneJson,
            uiSource);
        const auto shown = registered ? m_hud.ShowTitle() : registered;
        if (!shown) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : shown.Diagnostics()) {
                diagnostics.push_back(
                    {{"severity", "error"},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"source",
                      {{"documentId", uiScene.value("id", std::string{})},
                       {"blockId", diagnostic.source.nodeId},
                       {"path", diagnostic.source.path},
                       {"property", diagnostic.source.property},
                       {"line", diagnostic.source.line}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
            return 0;
        }
    } else {
        (void)m_hud.ShowHUD(CurrentDialogueView());
    }
    if (performancePlan && !ApplyPerformanceUi(*performancePlan)) return 0;
    m_protocol.CommitApply(request);
    m_catalog = catalog;
    m_projectManifestJson = *projectManifest;
    m_operationSourceIds = std::move(operationSourceIds);
    m_performanceJson = request.performanceJson;
    m_performanceSequence = std::move(performanceSequence);
    m_performanceTime = 0.0;
    m_lastPerformanceEventTime = 0.0;
    m_uiPreviewActive = uiPreviewRequested;
    m_paused = false;
    m_operationFocusOverride.reset();
    m_lastFocus.clear();
    m_lastVmState.clear();
    m_protocol.Emit(
        "state",
        Json{{"status", "running"},
             {"mode", "wasm"},
             {"characterCount", catalog.Characters().size()},
             {"characterResourcesRevision",
              characterResourcesDeclared
                  ? px::sdk::kCharacterResourcesContractRevision
                  : 0},
             {"localizationRevision",
              localizationTable ? localizationTable->documentRevision : 0},
             {"locale",
              localizationTable ? localizationTable->locale
                                : std::string{}},
             {"pseudoLocale",
              localizationTable ? localizationTable->pseudo : false},
             {"localizationFocusSourceId",
              localizationTable ? localizationTable->focusSourceId
                                : std::string{}},
             {"performanceRevision",
              performancePlan ? performancePlan->revision : 0},
             {"performanceNodeCount",
              performancePlan ? performancePlan->nodes.size() : 0},
             {"uiSceneId",
              m_uiPreviewActive
                  ? uiScene.value("id", std::string{})
                  : std::string{}},
             {"uiRevision",
              m_uiPreviewActive ? uiScene.value("revision", 0ULL) : 0ULL},
             {"uiNodeCount",
              m_uiPreviewActive && uiScene.contains("nodes") &&
                      uiScene["nodes"].is_array()
                  ? uiScene["nodes"].size()
                  : 0},
             {"reloadPlan",
              !patch ? "fullApply"
                     : previewApply.inPlace ? "inPlaceRuntimeIrPatch"
                                            : "structuralRuntimeRestart"},
             {"patchFallbackReason",
              patch && !previewApply.inPlace
                  ? std::string(PreviewStatusName(previewApply.status))
                  : std::string{}},
             {"appliedRevision", request.revision}}
            .dump());
    (void)m_core.Preview()->Events();
    return 1;
}

bool WasmPreview::InstallRuntimeFiles(const std::string& filesJson) {
    if (!m_core.Scripts()) return false;
    if (m_runtimeFilesInstalled) {
        if (filesJson == m_runtimeFilesJson) return true;
        EmitControlDiagnostic(
            "PXWASM-SCRIPT-002",
            "The active script extension graph changed. Restart Preview before applying this revision.");
        return false;
    }
    const Json files = Json::parse(filesJson, nullptr, false);
    if (files.is_discarded() || !files.is_array()) {
        EmitControlDiagnostic(
            "PXWASM-SCRIPT-003",
            "The active script extension file contract is malformed.");
        return false;
    }
    std::vector<std::string> manifests;
    for (const auto& file : files) {
        if (!file.is_object() ||
            file.value("kind", std::string{}) != "extensionManifest")
            continue;
        std::string path = file.value("virtualPath", std::string{});
        constexpr std::string_view projectPrefix = "/project/";
        if (!path.starts_with(projectPrefix) ||
            !path.ends_with(".pxextension")) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-004",
                "A Preview extension manifest is outside the allowlisted project VFS root.");
            return false;
        }
        path.erase(0, projectPrefix.size());
        if (!path.starts_with("Content/Extensions/") ||
            path.find("..") != std::string::npos ||
            !m_runtime.VFS().Exists(path)) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-005",
                "A declared Preview extension manifest is missing from MEMFS.");
            return false;
        }
        manifests.push_back(std::move(path));
    }
    std::ranges::sort(manifests);
    if (std::ranges::adjacent_find(manifests) != manifests.end()) {
        EmitControlDiagnostic(
            "PXWASM-SCRIPT-006",
            "The active Preview extension graph contains duplicate manifests.");
        return false;
    }
    for (const auto& manifest : manifests) {
        if (!m_core.Scripts()->LoadExtensionManifest(manifest)) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-007",
                "A typed script extension failed validation or registration: " +
                    manifest);
            return false;
        }
    }
    m_core.Scripts()->Emit("engine.ready");
    m_runtimeFilesJson = filesJson;
    m_runtimeFilesInstalled = true;
    return true;
}

void WasmPreview::DispatchPerformanceEvents(const double fromTime,
                                            const double toTime) {
    if (!m_performanceSequence) return;
    for (const auto& event :
         m_performanceSequence->EventsBetween(fromTime, toTime)) {
        px::ui::ActionContext context;
        context.sourceScene = "performance://" +
                              m_performanceSequence->sceneId;
        context.sourceNode = px::Uuid::Parse(event.id).value_or(
            px::Uuid::FromName("PrismatiX.Performance.Event/" +
                               event.id));
        context.signal = "timeline.event";
        context.preview = true;
        const px::Status status = m_hud.Actions().Dispatch(
            {event.actionId, event.arguments, std::move(context)},
            {.previewSafeMode = true});
        if (status) continue;
        Json diagnostics = Json::array();
        for (const auto& diagnostic : status.Diagnostics()) {
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", diagnostic.code},
                 {"category", diagnostic.category},
                 {"message", diagnostic.message},
                 {"details", diagnostic.details},
                 {"source",
                  {{"documentId", m_performanceSequence->sceneId},
                   {"nodeId", event.id},
                   {"property", "payload.actionId"}}}});
        }
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", diagnostics}}.dump());
    }
}

bool WasmPreview::ApplyPerformanceUi(const px::preview::PerformancePreviewPlan& plan) {
    const px::Status status =
        px::preview::ApplyPerformancePreviewUiPlan(m_hud, plan);
    if (status) return true;
    const std::string sourceId = plan.uiAnimation
                                     ? plan.uiAnimation->clipId
                                 : !plan.uiControls.empty()
                                     ? plan.uiControls.front().clipId
                                     : std::string{};
    Json diagnostics = Json::array();
    for (const auto& diagnostic : status.Diagnostics()) {
        diagnostics.push_back(
            {{"severity", "error"},
             {"code", diagnostic.code},
             {"category", diagnostic.category},
             {"message", diagnostic.message},
             {"details", diagnostic.details},
             {"capability", "timeline.ui"},
             {"nativeCheckAvailable", true},
             {"suggestion", "Choose a control or animation UUID from the bound UI scene, then apply Preview again."},
             {"source",
              {{"documentId", plan.sceneId},
               {"nodeId", sourceId},
               {"property", "payload.targetId"}}}});
    }
    m_protocol.Emit("diagnostics",
                    Json{{"diagnostics", diagnostics}}.dump());
    return false;
}

void WasmPreview::SetPerformanceAudioPaused(const bool paused) {
    if (!m_session || !m_performanceSequence) return;
    const auto plan = m_performanceSequence->Sample(m_performanceTime);
    auto& audio = m_session->Audio();
    if (plan.audio.music.managed && plan.audio.music.playing)
        (void)audio.SetMusicPaused(paused);
    if (plan.audio.ambience.managed && plan.audio.ambience.playing)
        (void)audio.SetAmbiencePaused(paused);
    if (plan.audio.voice.managed && plan.audio.voice.playing)
        (void)audio.SetVoicePaused(paused);
    m_protocol.Emit(
        "audioState",
        Json{{"status", paused ? "paused" : "running"},
             {"source", "performance"}}
            .dump());
}

void WasmPreview::StopPerformanceAudio() {
    if (!m_session || !m_performanceSequence) return;
    const auto plan = m_performanceSequence->Sample(m_performanceTime);
    auto& audio = m_session->Audio();
    if (plan.audio.music.managed) audio.StopBGM(0);
    if (plan.audio.ambience.managed) audio.StopAmbience(0);
    if (plan.audio.voice.managed) audio.StopVoice();
    m_protocol.Emit(
        "audioState",
        Json{{"status", "stopped"}, {"source", "performance"}}
            .dump());
}

}  // namespace px::preview_wasm
