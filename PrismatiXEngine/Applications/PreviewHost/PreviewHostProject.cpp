// PreviewHost: reading the project (characters, extensions, resolution),
// sizing the window and starting the Runtime.
#include "Applications/PreviewHost/PreviewHost.h"
#include "Engine/Preview/HudStatePreview.h"
#include "Engine/UI/Binding.h"
#include "Engine/VN/Runtime/DirectionSettings.h"

namespace px::preview_host {

bool PreviewHost::LoadCharacterCatalog(px::Runtime& runtime, px::vn::GameCatalog& catalog, bool& characterResourcesDeclared) {
    const auto projectManifest = runtime.VFS().ReadText("project.pxproject");
    if (!projectManifest) {
        m_runtimeStartupErrorCode = "PXCHAR1032";
        m_runtimeStartupErrorMessage = "Required project manifest is missing: project.pxproject";
        return false;
    }
    const auto characterResources = catalog.LoadCharacterResources(
        *projectManifest, [&runtime](const std::string_view uri) { return runtime.VFS().ReadText(std::string(uri)); },
        // The Preview draws a missing expression picture as a labelled stand-in.
        [&runtime](const std::string_view uri) {
            return runtime.VFS().Exists(std::string(uri)) || uri.ends_with(".png") || uri.ends_with(".jpg") ||
                   uri.ends_with(".jpeg") || uri.ends_with(".webp") || uri.ends_with(".avif");
        },
        characterResourcesDeclared);
    if (!characterResources) {
        m_runtimeStartupErrorCode = characterResources.Diagnostics().empty() ? "invalid-character-resources" : characterResources.Diagnostics().front().code;
        m_runtimeStartupErrorMessage = StatusMessage(characterResources, "characterResources validation failed");
        return false;
    }
    const Json project = Json::parse(*projectManifest, nullptr, false);
    const std::string catalogPath =
        project.is_object()
            ? project.value("gameCatalog", std::string{})
            : std::string{};
    const auto runtimeCatalog = catalogPath.empty()
                                    ? std::optional<std::string>{}
                                    : runtime.VFS().ReadText(catalogPath);
    if (!runtimeCatalog || !catalogPath.ends_with(".pxgame")) {
        m_runtimeStartupErrorCode = "PXCAT1120";
        m_runtimeStartupErrorMessage =
            "Canonical project gameCatalog is missing from Preview BuildArtifact";
        return false;
    }
    const auto catalogStatus = catalog.LoadCanonical(
        *runtimeCatalog, *projectManifest,
        [&runtime](const std::string_view uri) {
            return runtime.VFS().Exists(std::string(uri));
        },
        catalogPath);
    if (!catalogStatus) {
        m_runtimeStartupErrorCode =
            catalogStatus.Diagnostics().empty()
                ? "invalid-game-catalog"
                : catalogStatus.Diagnostics().front().code;
        m_runtimeStartupErrorMessage =
            StatusMessage(catalogStatus,
                          "Canonical GameCatalog is invalid");
        return false;
    }
    m_gameCatalogResourcesDeclared = true;
    m_gameCatalogVariableCount = catalog.Variables().size();
    m_gameCatalogGalleryItemCount = catalog.Gallery().size();
    return true;
}

std::optional<PreviewHost::PreviewExtensionSet> PreviewHost::ReadPreviewExtensions(px::Runtime& runtime) {
    const auto projectText = runtime.VFS().ReadText("project.pxproject");
    const Json project = projectText
                             ? Json::parse(*projectText, nullptr, false)
                             : Json(Json::value_t::discarded);
    if (!projectText || project.is_discarded() || !project.is_object() ||
        project.value("format", std::string{}) != "PrismatiXProject" ||
        project.value("schemaRevision", 0) != 1 ||
        !project.contains("extensions") || !project["extensions"].is_array() ||
        project["extensions"].size() > 1024) {
        m_runtimeStartupErrorCode = "PXPREVIEW-EXT-001";
        m_runtimeStartupErrorMessage =
            "Preview requires the canonical project extension list";
        return std::nullopt;
    }

    PreviewExtensionSet result;
    std::set<std::string> uniqueManifests;
    const auto appendIdentity = [&result](const std::string_view label,
                                          const std::string_view value) {
        result.buildIdentity.append(std::to_string(label.size()))
            .push_back(':');
        result.buildIdentity.append(label).push_back('=');
        result.buildIdentity.append(std::to_string(value.size()))
            .push_back(':');
        result.buildIdentity.append(value).push_back(';');
    };
    for (const auto& encodedPath : project["extensions"]) {
        if (!encodedPath.is_string()) {
            m_runtimeStartupErrorCode = "PXPREVIEW-EXT-002";
            m_runtimeStartupErrorMessage =
                "Project extension paths must be strings";
            return std::nullopt;
        }
        const std::string manifestPath = encodedPath.get<std::string>();
        const auto normalized = px::io::VFS::NormalizeVirtualPath(manifestPath);
        if (!normalized || *normalized != manifestPath ||
            !manifestPath.ends_with(".pxextension") ||
            !uniqueManifests.insert(manifestPath).second) {
            m_runtimeStartupErrorCode = "PXPREVIEW-EXT-003";
            m_runtimeStartupErrorMessage =
                "Project extension paths must be unique canonical .pxextension paths";
            return std::nullopt;
        }
        const auto manifestText = runtime.VFS().ReadText(manifestPath);
        const Json manifest = manifestText
                                  ? Json::parse(*manifestText, nullptr, false)
                                  : Json(Json::value_t::discarded);
        if (!manifestText || manifest.is_discarded() || !manifest.is_object() ||
            !manifest.contains("entry") || !manifest["entry"].is_string()) {
            m_runtimeStartupErrorCode = "PXPREVIEW-EXT-004";
            m_runtimeStartupErrorMessage =
                "A declared Preview extension manifest is missing or corrupt: " +
                manifestPath;
            return std::nullopt;
        }
        result.manifests.push_back(manifestPath);
        appendIdentity(manifestPath, *manifestText);

        std::vector<std::string> modules{
            manifest["entry"].get<std::string>()};
        if (const auto declared = manifest.find("modules");
            declared != manifest.end()) {
            if (!declared->is_array() || declared->size() > 1024) {
                m_runtimeStartupErrorCode = "PXPREVIEW-EXT-005";
                m_runtimeStartupErrorMessage =
                    "Extension modules must be a bounded array: " + manifestPath;
                return std::nullopt;
            }
            for (const auto& module : *declared) {
                if (!module.is_string()) {
                    m_runtimeStartupErrorCode = "PXPREVIEW-EXT-006";
                    m_runtimeStartupErrorMessage =
                        "Extension module paths must be strings: " + manifestPath;
                    return std::nullopt;
                }
                modules.push_back(module.get<std::string>());
            }
        }
        const auto separator = manifestPath.find_last_of('/');
        std::set<std::string> uniqueModules;
        for (const auto& module : modules) {
            const auto relative = px::io::VFS::NormalizeVirtualPath(module);
            const std::string resolved =
                separator == std::string::npos
                    ? module
                    : manifestPath.substr(0, separator + 1) + module;
            const auto normalizedModule =
                px::io::VFS::NormalizeVirtualPath(resolved);
            if (!relative || *relative != module || !module.ends_with(".js") ||
                !normalizedModule ||
                (!uniqueModules.insert(*normalizedModule).second &&
                 *normalizedModule !=
                     (separator == std::string::npos
                          ? manifest["entry"].get<std::string>()
                          : manifestPath.substr(0, separator + 1) +
                                manifest["entry"].get<std::string>()))) {
                m_runtimeStartupErrorCode = "PXPREVIEW-EXT-007";
                m_runtimeStartupErrorMessage =
                    "Extension module path is unsafe or duplicated: " + module;
                return std::nullopt;
            }
            const auto source = runtime.VFS().ReadText(*normalizedModule);
            if (!source) {
                m_runtimeStartupErrorCode = "PXPREVIEW-EXT-008";
                m_runtimeStartupErrorMessage =
                    "Extension module is missing: " + *normalizedModule;
                return std::nullopt;
            }
            appendIdentity(*normalizedModule, *source);
        }
    }
    return result;
}

std::optional<PreviewHost::PreviewResolution> PreviewHost::ReadProjectResolution(
    const std::filesystem::path& projectRoot) {
    const auto projectFile =
        ReadProjectFile(px::PathToUtf8(projectRoot), "project.pxproject");
    const Json project = projectFile
                             ? Json::parse(projectFile->second, nullptr, false)
                             : Json(Json::value_t::discarded);
    PreviewResolution resolution;
    if (!project.is_object()) return resolution;
    const auto declared = project.find("resolution");
    if (declared == project.end()) return resolution;
    const auto dimension = [&declared](const char* name) {
        const auto value = declared->find(name);
        return value != declared->end() && value->is_number_integer()
                   ? value->get<std::int64_t>()
                   : std::int64_t{0};
    };
    const auto width = declared->is_object() ? dimension("width") : 0;
    const auto height = declared->is_object() ? dimension("height") : 0;
    if (width < 16 || height < 16 || width > 16384 || height > 16384) {
        m_runtimeStartupErrorCode = "PXPREVIEW-RESOLUTION-001";
        m_runtimeStartupErrorMessage =
            "Compiled project resolution must be integer width and height between 16 and 16384";
        return std::nullopt;
    }
    resolution.width = static_cast<int>(width);
    resolution.height = static_cast<int>(height);
    return resolution;
}

std::pair<int, int> PreviewHost::PreviewWindowSize(
    const PreviewResolution& resolution,
    const std::optional<std::pair<int, int>>& previousWindow) {
    double scale = std::min({1.0, 1280.0 / resolution.width,
                             720.0 / resolution.height});
    if (previousWindow && previousWindow->first > 0 && previousWindow->second > 0)
        scale = std::min(static_cast<double>(previousWindow->first) / resolution.width,
                         static_cast<double>(previousWindow->second) / resolution.height);
    return {std::max(1, static_cast<int>(std::lround(resolution.width * scale))),
            std::max(1, static_cast<int>(std::lround(resolution.height * scale)))};
}

std::optional<std::pair<int, int>> PreviewHost::CurrentWindowSize() const {
    if (!m_runtime) return std::nullopt;
    int width = 0;
    int height = 0;
    m_runtime->GetWindow().GetSize(width, height);
    if (width <= 0 || height <= 0) return std::nullopt;
    return std::pair{width, height};
}

void PreviewHost::ApplyResolution(const PreviewResolution& resolution) {
    m_resolution = resolution;
    m_hud.SetBuiltinCanvas(resolution.width, resolution.height);
    if (!m_runtime) return;
    const auto previousWindow = CurrentWindowSize();
    m_runtime->Renderer().SetLogicalSize(resolution.width, resolution.height);
    m_runtime->GetWindow().SetAspectRatio(static_cast<float>(resolution.width) /
                                          static_cast<float>(resolution.height));
    const auto [width, height] = PreviewWindowSize(resolution, previousWindow);
    (void)m_runtime->GetWindow().Resize(width, height);
}

bool PreviewHost::EnsureRuntime(const std::filesystem::path& projectRoot) {
    m_runtimeStartupErrorCode.clear();
    m_runtimeStartupErrorMessage.clear();
    const auto resolution = ReadProjectResolution(projectRoot);
    if (!resolution) return false;
    if (m_runtime && m_projectRoot == projectRoot) {
        const auto extensions = ReadPreviewExtensions(*m_runtime);
        if (!extensions) return false;
        // A re-applied revision may change the project resolution.
        if (*resolution != m_resolution) ApplyResolution(*resolution);
        if (extensions->buildIdentity != m_extensionBuildIdentity) {
            spdlog::info(
                "Preview extension graph changed; rebuilding candidate Runtime session");
        } else {
        px::vn::GameCatalog catalog;
        bool characterResourcesDeclared = false;
        if (!LoadCharacterCatalog(*m_runtime, catalog, characterResourcesDeclared)) {
            return false;
        }
        m_gameCatalog = std::move(catalog);
        m_session->VM().SetGameCatalog(m_gameCatalog);
        m_characterCount = m_gameCatalog.Characters().size();
        m_characterResourcesDeclared = characterResourcesDeclared;
        return true;
        }
    }
    m_runtimeStartupErrorCode.clear();
    m_runtimeStartupErrorMessage.clear();
    m_core.Stop();
    m_previewSaves.clear();
    m_pendingPreviewSave.reset();
    m_previewActions.clear();
    // The Story debugger keeps its breakpoints for the next session.
    if (m_storyDebugger) m_storyDebugger->Attach(nullptr);
    m_session.reset();
    const auto previousWindow = CurrentWindowSize();
    m_runtime.reset();
    m_appliedRevisions.clear();
    m_appliedUiRevisions.clear();
    m_appliedUiDocuments.clear();
    m_runtimeSources.clear();
    m_showUiPreview = false;
    m_activeUiSceneId.clear();
    m_activeUiRevision = 0;
    m_lastRuntimeState.clear();
    m_lastDebugState.clear();
    m_lastUiDebugState.clear();
    m_characterCount = 0;
    m_characterResourcesDeclared = false;
    m_gameCatalogResourcesDeclared = false;
    m_gameCatalogVariableCount = 0;
    m_gameCatalogGalleryItemCount = 0;
    m_extensionBuildIdentity.clear();
    auto runtime = std::make_unique<px::Runtime>();
    px::RuntimeConfig config;
    config.title = "PrismatiX Preview";
    config.mountDirs = { px::PathToUtf8(projectRoot) };
    config.logicalWidth = resolution->width;
    config.logicalHeight = resolution->height;
    std::tie(config.width, config.height) =
        PreviewWindowSize(*resolution, previousWindow);
    spdlog::info("Initializing native runtime projectRoot={}", px::PathToUtf8(projectRoot));
    if (!runtime->Init(config)) {
        m_runtimeStartupErrorMessage = "Native preview runtime could not initialize";
        return false;
    }
    // Like the Player: built-in screens lay out on the project canvas.
    m_resolution = *resolution;
    m_hud.SetBuiltinCanvas(resolution->width, resolution->height);
    px::vn::GameCatalog catalog;
    bool characterResourcesDeclared = false;
    if (!LoadCharacterCatalog(*runtime, catalog, characterResourcesDeclared)) {
        return false;
    }
    const auto previewExtensions = ReadPreviewExtensions(*runtime);
    if (!previewExtensions) return false;
    spdlog::info("Constructing runtime session");
    auto session = std::make_unique<px::RuntimeSession>(
        px::RuntimeSession::Services{runtime->VFS(), runtime->Audio(), runtime->Renderer(), runtime->Assets()});
    m_gameCatalog = std::move(catalog);
    session->VM().SetGameCatalog(m_gameCatalog);
    // The compiled project carries the same locale and font chain used by
    // Player. A Preview launched from a clean npm install must not depend
    // on fonts or locale files from an engine checkout.
    const auto projectText = runtime->VFS().ReadText("project.pxproject");
    const auto project = projectText ? Json::parse(*projectText, nullptr, false) : Json{};
    if (!project.is_object() || !project.contains("defaultLocale") ||
        !project["defaultLocale"].is_string()) {
        m_runtimeStartupErrorMessage = "Compiled project has no default locale";
        return false;
    }
    const auto locale = project["defaultLocale"].get<std::string>();
    const auto localeFile = ReadProjectFile(px::PathToUtf8(projectRoot), "Content/Localization/" + locale + ".json");
    const auto localeDocument = localeFile ? Json::parse(localeFile->second, nullptr, false) : Json{};
    if (!localeDocument.is_object() ||
        localeDocument.value("format", std::string{}) != "PrismatiXLocale" ||
        localeDocument.value("schemaRevision", 0) != 1 ||
        localeDocument.value("locale", std::string{}) != locale ||
        !localeDocument.contains("strings") || !localeDocument["strings"].is_object()) {
        m_runtimeStartupErrorMessage = "Compiled project locale is missing or invalid";
        return false;
    }
    std::unordered_map<std::string, std::string> strings;
    for (auto it = localeDocument["strings"].begin(); it != localeDocument["strings"].end(); ++it) {
        if (!it.value().is_string()) {
            m_runtimeStartupErrorMessage = "Locale strings must contain text values";
            return false;
        }
        strings.emplace(it.key(), it.value().get<std::string>());
    }
    std::vector<std::string> fonts;
    if (const auto chain = localeDocument.find("fontChain"); chain != localeDocument.end()) {
        if (!chain->is_array() || chain->size() > 16) {
            m_runtimeStartupErrorMessage = "Locale fontChain must be a bounded array";
            return false;
        }
        std::set<std::string> unique;
        for (const auto& entry : *chain) {
            if (!entry.is_string()) return false;
            const auto font = entry.get<std::string>();
            if ((!font.ends_with(".ttf") && !font.ends_with(".otf")) ||
                !ReadProjectFile(px::PathToUtf8(projectRoot), font) || !unique.insert(font).second) {
                m_runtimeStartupErrorMessage = "Locale font is missing, unsafe, duplicated, or unsupported: " + font;
                return false;
            }
            fonts.push_back(font);
        }
    }
    // The Preview is where an author writes before the art exists: a missing
    // picture is a labelled stand-in.
    session->Stage().SetMissingPicturePlaceholders(true, fonts.empty() ? std::string{} : fonts.front());
    // The project's automatic direction, as the Player reads it.
    if (const auto settings = project.find("settings"); settings != project.end()) {
        if (const auto direction = px::vn::ReadProjectDirection(*settings))
            session->Stage().SetDirectionDefaults(*direction);
        // player.variableNotices, as the Player shows them (a bad one is the Player's error).
        if (std::string error; !m_variableData.ConfigureNotices(*settings, error))
            (void)m_variableData.ConfigureNotices(Json::object(), error);
    }
    // Controls without a font of their own: the project's UI font, or the
    // locale's first font, as in the Player.
    const auto projectSettings = project.find("settings");
    (void)m_hud.SetDefaultFont(px::preview::ProjectUiFont(
        projectSettings != project.end() ? projectSettings->dump() : std::string{}, fonts,
        [&runtime](const std::string& path) { return runtime->VFS().Exists(path); }));
    runtime->Renderer().SetTextLocale(locale, std::move(fonts));
    m_hud.SetStockTextLocale(locale);
    session->VM().SetCharacterLocale(locale);
    // As the Player: locale strings are UI data (a TSX textKey binds
    // strings.<key>; an extension reads its own text there, ctx.ui.text).
    for (const auto& [key, text] : strings) {
        const std::string path = "strings." + key;
        if (!px::ui::IsValidPropertyPath(path)) continue;  // a translated line's key (story-<id>)
        if (m_hud.HasUiData(path)) (void)m_hud.UpdateUiData(path, px::Variant(text));
        else (void)m_hud.DefineUiData(path, px::Variant(text));
    }
    session->VM().SetTextFilter([strings = std::move(strings)](const std::string& id, const std::string& fallback) {
        const auto found = strings.find(id);
        return found == strings.end() ? fallback : found->second;
    });
    m_authoredRoutes.clear();
    // Page tabs bind saveLoad.page<N> (and pageText): as many pages as the
    // project's player.saveLayout, ten at least, the first one current, as
    // the WASM Preview does, so a save screen with page tabs shows.
    int savePages = 10;
    if (const auto settings = project.find("settings"); settings != project.end() && settings->is_object())
        if (const auto layout = settings->find("player.saveLayout"); layout != settings->end() && layout->is_object())
            if (const auto pages = layout->find("pages"); pages != layout->end() && pages->is_number_integer())
                savePages = std::max(savePages, pages->get<int>());
    (void)m_hud.PublishSavePages(savePages, 1);
    if (const auto entries = project.find("uiEntryPoints"); entries != project.end() && entries->is_object()) {
        for (auto entry = entries->begin(); entry != entries->end(); ++entry) {
            if (!entry.value().is_string()) return false;
            m_authoredRoutes.insert(entry.key());
            const auto path = entry.value().get<std::string>();
            const auto scene = ReadProjectFile(px::PathToUtf8(projectRoot), path);
            if (!scene || !m_hud.RegisterRouteTemplate(entry.key(), scene->second, path)) {
                m_runtimeStartupErrorMessage = "Authored UI route could not be loaded: " + path;
                return false;
            }
        }
    }
    m_characterCount = m_gameCatalog.Characters().size();
    m_characterResourcesDeclared = characterResourcesDeclared;
    spdlog::info("Preview canonical catalog loaded characters={} variables={}",
                 m_gameCatalog.Characters().size(),
                 m_gameCatalog.Variables().size());
    m_hud.SetActionSink([this](const px::ui::GalgameAction& action) {
        // Replacing a UI tree from inside Button::Activate destroys the
        // active callback owner. Apply host actions at the next frame.
        if (m_previewActions.size() < 64) m_previewActions.push_back(action);
    });
    m_projectRoot = projectRoot;
    m_runtime = std::move(runtime);
    m_session = std::move(session);
    // The routes the Player has, so a Story command or an extension can open
    // one (an extension's map at the choice after [map.open]); the
    // presentation shows the project's own screen where the Story opens it.
    {
        std::set<std::string> routes = m_authoredRoutes;
        for (const std::string_view route :
             {"title", "hud", "game", "backlog", "save", "load", "gallery", "settings", "video", "licenses"})
            routes.emplace(route);
        for (const auto& route : routes)
            (void)m_session->Routes().Register(route, [route]() {
                return px::Result<std::unique_ptr<px::ui::Control>>::Success(
                    std::make_unique<px::ui::Control>("PreviewRoute:" + route));
            });
        m_session->SetRoutePresentationHandler(
            [this](const std::string_view route, const std::string_view operation) {
                PresentStoryRoute(route, operation);
            });
    }
    // Breakpoints set before, or for the last project, bind to this story.
    if (m_storyDebugger) m_storyDebugger->Attach(m_session.get());
    m_hud.SetTextRenderer(&m_runtime->Renderer());
    m_uiPreview.SetTextRenderer(&m_runtime->Renderer());
    m_session->SetUIStateHandler(
        [this] { return m_uiPreview.CaptureRuntimeState(); },
        [this](const px::ui::UIRuntimeState& state) {
            return m_uiPreview.RestoreRuntimeState(state);
        });
    px::preview::PreviewRuntime::Options options{
        .actions = &m_uiPreview.Actions(),
        .console = [events = m_events](const px::script::ConsoleMessage& message) {
            std::string_view level = "info";
            std::string_view stream = "stdout";
            if (message.level == px::script::ConsoleLevel::Warning) {
                level = "warning";
                stream = "stderr";
            }
            else if (message.level == px::script::ConsoleLevel::Error) {
                level = "error";
                stream = "stderr";
            }
            events->Push("output", Json{{"scope", "script"},
                                        {"stream", stream},
                                        {"level", level},
                                        {"message", message.text},
                                        {"source", message.source},
                                        {"line", message.line}});
        },
        .windowWidth = config.width,
        .windowHeight = config.height,
        .jsonActionArguments = true,
        .actionStartFailed = [](const px::Status& started) {
            for (const auto& diagnostic : started.Diagnostics()) px::diag::Emit(diagnostic);
        },
        .resize = [this](const int width, const int height, const float scale) {
            if (m_runtime && m_runtime->GetWindow().Resize(
                    std::max(1, static_cast<int>(width * scale)),
                    std::max(1, static_cast<int>(height * scale))))
                return px::Status::Ok();
            return PreviewSessionFailure(
                "PXPREVIEW-NATIVE-RESIZE-001",
                "Native Preview window could not be resized.");
        },
        .missingScriptHost = {.severity = px::diag::Severity::Error,
                              .code = "PXPREVIEW-NATIVE-SCRIPT-001",
                              .category = "Preview.Session",
                              .message = "JavaScript checkpoint cannot be restored without the script host."}};
    options.screens = &m_hud;
    // An extension's screen (TIPS, the map, the phone's replies) runs its
    // Actions from the game's screens, as in the Player.
    options.screenActions = &m_hud.Actions();
    if (const auto status = m_core.Start(*m_runtime, *m_session, std::move(options)); !status) {
        spdlog::error("Preview script Action provider registration failed: {}", StatusMessage(status, "unknown error"));
        return false;
    }
    // Apply() calls EnsureRuntime before StartRuntimeIrText. Register the
    // exact ordered canonical project list so Preview and packaged Player
    // compile against identical extension descriptors.
    for (const auto& manifest : previewExtensions->manifests) {
        if (!m_core.Scripts()->LoadExtensionManifest(manifest)) {
            return false;
        }
    }
    m_extensionBuildIdentity = previewExtensions->buildIdentity;
    m_core.ReapplyScriptBreakpoints();
    m_core.Scripts()->Emit("engine.ready");
    return true;
}

}  // namespace px::preview_host
