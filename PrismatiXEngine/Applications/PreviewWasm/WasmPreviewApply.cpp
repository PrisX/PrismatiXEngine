// WasmPreview: applying and patching a compiled project (px_preview_apply,
// px_preview_patch).
#include "Applications/PreviewWasm/WasmPreview.h"
#include "Engine/IO/VFS.h"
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
    if (!InstallRuntimeFiles(request.runtimeFilesJson, *projectManifest)) return 0;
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
    } else if (!request.uiLocaleJson.empty()) {
        // A UI language without a Story localization document (the Screens
        // editor): the project's strings for it, the engine's stock words in
        // it and its font chain.
        ApplyRequestedUiLocale(request.uiLocaleJson, request.documentId);
    } else if (!presentation.locale.empty()) {
        // Like the Player and the native Preview: the project's default
        // locale, its strings and its font chain.
        ApplyUiLocale(presentation);
    } else {
        m_session->VM().SetTextFilter({});
        m_previewSettings.language.clear();
        m_previewSettings.languages.clear();
        m_runtime.Renderer().SetTextLocale("und");
        m_session->VM().SetCharacterLocale({});
    }
    const bool uiPreviewRequested = !request.uiSceneJson.empty();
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
    m_choices.clear();
    // One screen (the Screens editor): which one, and the sample data it
    // shows. Without uiScreen a uiScene is the title screen, as before.
    const bool screenPreview = !request.uiScreen.empty();
    const std::string screen = screenPreview ? request.uiScreen
                                             : (uiPreviewRequested ? std::string("title") : std::string{});
    m_uiScreen = screenPreview ? screen : std::string{};
    m_sample.reset();
    if (screenPreview) {
        px::preview::UiSampleContext context;
        context.locale = m_previewSettings.language.empty() ? std::string("en") : m_previewSettings.language;
        context.pictures = ProjectPictures(*projectManifest, catalog);
        context.exists = [this](const std::string_view path) { return m_runtime.VFS().Exists(std::string(path)); };
        m_sample = px::preview::ReadUiSampleData(request.uiSampleDataJson, context);
        if (m_sample->background.empty() && !context.pictures.empty())
            m_sample->background = context.pictures.front();
        px::preview::FillSampleVariables(*m_sample, catalog.Variables(), m_sampleVariables,
                                         &m_sample->diagnostics);
        if (!m_sample->diagnostics.empty()) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : m_sample->diagnostics)
                diagnostics.push_back({{"severity", px::diag::ToString(diagnostic.severity)},
                                       {"code", diagnostic.code},
                                       {"category", diagnostic.category},
                                       {"message", diagnostic.message},
                                       {"quickFix", diagnostic.quickFix},
                                       {"source", {{"documentId", request.documentId},
                                                   {"property", diagnostic.source.property}}}});
            m_protocol.Emit("diagnostics", Json{{"diagnostics", std::move(diagnostics)}}.dump());
        }
    }
    // The screen binds Story variables and extension data from its first
    // frame: the sample's values until the Story has run to a line.
    if (screenPreview) PublishStoryData(catalog.Variables(), true);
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
        // The screen it is: dialogue, choice and nvl are the HUD's.
        const std::string route = screen == "dialogue" || screen == "choice" || screen == "nvl" ||
                                          px::preview::IsHudState(screen)
                                      ? std::string("hud")
                                      : screen;
        // Page tabs bind saveLoad.page<N>: as many pages as the project's
        // player.saveLayout, the sample's, and ten at least, the current one
        // the sample's (PXUI2116 otherwise left such screens without a frame).
        int savePages = m_sample ? m_sample->savePages : 1;
        if (const auto settings = project.is_object() ? project.find("settings") : project.end();
            project.is_object() && settings != project.end() && settings->is_object())
            if (const auto layout = settings->find("player.saveLayout"); layout != settings->end() && layout->is_object())
                if (const auto pages = layout->find("pages"); pages != layout->end() && pages->is_number_integer())
                    savePages = std::max(savePages, pages->get<int>());
        (void)m_hud.PublishSavePages(std::max(savePages, 10), m_sample ? m_sample->savePage : 1);
        const auto registered = m_hud.RegisterRouteTemplate(route, request.uiSceneJson, uiSource);
        const auto shown = !registered ? registered
                           : screenPreview ? PresentSampleScreen(screen)
                                           : m_hud.ShowTitle();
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
    } else if (screenPreview) {
        // A stock screen, or the project's own for that route.
        if (const auto shown = PresentSampleScreen(screen); !shown) {
            EmitStatusDiagnostics(shown, "PXWASM-UI-ROUTE-002");
            return 0;
        }
    } else {
        (void)m_hud.ShowHUD(CurrentDialogueView());
    }
    m_protocol.CommitApply(request);
    m_catalog = catalog;
    m_projectManifestJson = *projectManifest;
    m_operationSourceIds = std::move(operationSourceIds);
    m_uiPreviewActive = uiPreviewRequested || screenPreview;
    // A screen with sample data holds still: the story underneath does not
    // play on and change what is behind it.
    m_paused = screenPreview;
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
             {"uiSceneId",
              uiPreviewRequested
                  ? uiScene.value("id", std::string{})
                  : std::string{}},
             {"uiRevision",
              uiPreviewRequested ? uiScene.value("revision", 0ULL) : 0ULL},
             {"uiNodeCount",
              uiPreviewRequested && uiScene.contains("nodes") &&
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
             {"uiScreen", m_uiScreen},
             {"uiLocale", m_previewSettings.language},
             {"sampleDataVersion", m_sample ? px::preview::kUiSampleDataVersion : 0},
             {"previewEngineVersion", px::sdk::kEngineVersion},
             {"appliedRevision", request.revision}}
            .dump());
    (void)m_core.Preview()->Events();
    return 1;
}

bool WasmPreview::InstallRuntimeFiles(const std::string& filesJson, const std::string& projectManifest) {
    if (!m_core.Scripts()) return false;
    // The project's extensions, in the order it lists them: installed
    // packages (Content/Extensions/<owner>/<name>/) and its own alike, as
    // the Preview Host and the Player load them.
    const Json project = Json::parse(projectManifest, nullptr, false);
    const auto listed = project.is_object() ? project.find("extensions") : project.end();
    if (project.is_object() && listed != project.end() && (!listed->is_array() || listed->size() > 1024)) {
        EmitControlDiagnostic("PXWASM-SCRIPT-008", "The project's extension list is malformed.");
        return false;
    }
    std::vector<std::string> manifests;
    std::string identity;
    for (const auto& entry : project.is_object() && listed != project.end() ? *listed : Json::array()) {
        const std::string path = entry.is_string() ? entry.get<std::string>() : std::string{};
        const auto normalized = px::io::VFS::NormalizeVirtualPath(path);
        if (!normalized || *normalized != path || !path.ends_with(".pxextension") ||
            std::ranges::find(manifests, path) != manifests.end()) {
            EmitControlDiagnostic("PXWASM-SCRIPT-008",
                                  "Project extension paths must be unique canonical .pxextension paths.");
            return false;
        }
        const auto text = m_runtime.VFS().ReadText(path);
        if (!text) {
            EmitControlDiagnostic("PXWASM-SCRIPT-005",
                                  "A declared Preview extension manifest is missing from MEMFS: " + path);
            return false;
        }
        identity.append(std::to_string(path.size())).append(":").append(path);
        identity.append(std::to_string(text->size())).append(":").append(*text);
        manifests.push_back(path);
    }
    // The manifests the editor names (runtimeFiles) are checked against it.
    const Json files = Json::parse(filesJson.empty() ? std::string("[]") : filesJson, nullptr, false);
    if (files.is_discarded() || !files.is_array()) {
        EmitControlDiagnostic(
            "PXWASM-SCRIPT-003",
            "The active script extension file contract is malformed.");
        return false;
    }
    std::vector<std::string> named;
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
        if (path.find("..") != std::string::npos || !m_runtime.VFS().Exists(path)) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-005",
                "A declared Preview extension manifest is missing from MEMFS.");
            return false;
        }
        if (std::ranges::find(named, path) != named.end()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-006",
                "The active Preview extension graph contains duplicate manifests.");
            return false;
        }
        if (std::ranges::find(manifests, path) == manifests.end()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-009",
                "A Preview extension manifest is not in the project's extensions, so the game would not load it: " +
                    path);
            return false;
        }
        named.push_back(std::move(path));
    }
    if (m_runtimeFilesInstalled) {
        if (identity == m_runtimeFilesJson) return true;
        EmitControlDiagnostic(
            "PXWASM-SCRIPT-002",
            "The active script extension graph changed. Restart Preview before applying this revision.");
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
    m_runtimeFilesJson = std::move(identity);
    m_runtimeFilesInstalled = true;
    return true;
}

}  // namespace px::preview_wasm
