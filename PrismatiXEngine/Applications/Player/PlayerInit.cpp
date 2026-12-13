#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/QaHooks.h"
#include "Applications/Player/QaIpc.h"
#include "Applications/Player/PlayerSupport.h"

#include "Engine/Platform/PlatformInfo.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Native/NativePluginHost.h"
#include "Engine/Progression/GlobalProfileStore.h"
#include "Engine/Progression/UserDataLocation.h"
#include "Engine/Script/VnModelSnapshots.h"
#include "Engine/SDK/Ui.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <spdlog/fmt/fmt.h>
#include <limits>
#include <optional>
#include <set>
#include <utility>

namespace px::player {

namespace {
bool ProfileFlagEnabled(const Variant* value) {
    if (!value) return false;
    if (const auto* integer = value->TryGet<std::int64_t>()) return *integer == 1;
    if (const auto* boolean = value->TryGet<bool>()) return *boolean;
    return false;
}
}  // namespace

bool PlayerApp::Init(int argc, char* argv[]) {
#if PRISMATIX_QA_HOOKS
    PX_LOG_WARN("PrismatiXPlayerQA serves PRISMATIX_QA_IPC test requests; "
                "package games with PrismatiXPlayer");
#endif
    MarkBoot("main");
    m_boot = LoadBootConfig();
    if (!m_boot.valid) return false;
    MarkBoot("package");
    if (m_runtimeAdopted && m_dev && m_dev->reload) {
        // A development session's reload: no splash, and the Story position
        // (or the title) comes with the request.
        m_storyStartBoot = true;
        if (const auto start = m_dev->reload->body.find("start"); start != m_dev->reload->body.end())
            m_devStart = ParseStoryStart(*start);
    } else if (const char* request = SDL_getenv("PRISMATIX_START_AT"); request && *request) {
        m_storyStartRequest = request;
        m_storyStartAwaitedSince = SDL_GetTicks();
        m_storyStartBoot = true;
    }
    if (!PrepareUserData()) return false;
    if (!StartRuntime()) return false;
    MarkBoot("runtime");
    InstallLifecyclePersistHandler();
    if (!ConfigurePersistence()) return false;
    ApplyStartupSettings();
    ConnectSessionAndUi();
    MarkBoot("persistence");
    if (!LoadProjectUiSources()) return false;
    if (!RegisterRuntimeRoutes()) return false;
    if (!LoadStartupLocale()) return false;
    MarkBoot("ui");
    ConfigureScriptHostServices();
    ConfigureScriptSaveServices();
    ConfigureScriptStoryServices();
    ConfigureScriptSettingUpdates();
    ConfigureScriptVideoServices();
    if (!StartScriptHost()) return false;
    MarkBoot("scripts");
    ConnectProgressionHooks();
    if (!ConnectGameUi()) return false;
    if (!LoadGameCatalog()) return false;
    if (!DefineUiDataModel()) return false;
    if (!RegisterCatalogInput()) return false;
    MarkBoot("catalog");
    return StartBootPresentation(argc, argv);
}

bool PlayerApp::PrepareUserData() {
    if (m_boot.packaged) {
        // A development Play package keeps saves of its own (UserDataLocation.h).
        const auto userData = progress::ResolvePackagedUserDataDirectory(
            m_boot.gameId, m_boot.development ? progress::UserDataKind::Development
                                              : progress::UserDataKind::Release);
        if (!userData) {
            for (const auto& diagnostic : userData.Diagnostics())
                diag::Emit(diagnostic);
            return false;
        }
        m_saveDirectory = userData.Value() / "Save";
        std::error_code error;
        std::filesystem::create_directories(m_saveDirectory, error);
        if (error) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXPLAYER5025",
                .category = "Player.Persistence",
                .message = "Could not create the packaged game's Save directory",
                .details = error.message()};
            diagnostic.source.path = PathToUtf8(m_saveDirectory);
            diag::Emit(diagnostic);
            return false;
        }
        PX_LOG_INFO("Player user data directory={}", PathToUtf8(userData.Value()));
    }
    return true;
}

bool PlayerApp::StartRuntime() {
    if (m_runtimeAdopted) {
        // The window, graphics device and audio of the game this one replaces.
        if (m_runtime.ReloadContent(m_boot.config)) return true;
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Fatal,
            .code = "PXPLAYER5007",
            .category = "Player.Boot",
            .message = "The runtime could not start",
            .details = m_runtime.InitFailure()});
        return false;
    }
    bool runtimeReady = m_runtime.Init(m_boot.config);
    if (!runtimeReady && m_boot.optionalPackApplied) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Warning,
            .code = "PXPLAYER5015",
            .category = "Player.Boot",
            .message = "An optional pack could not start; retrying without optional packs"});
        m_boot = LoadBootConfig(true, false);
        runtimeReady = m_boot.valid && m_runtime.Init(m_boot.config);
    }
    if (!runtimeReady && m_boot.overlayApplied) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Warning,
            .code = "PXPLAYER5015",
            .category = "Player.Boot",
            .message = "The update could not start; retrying the base package"});
        m_boot = LoadBootConfig(false);
        runtimeReady = m_boot.valid && m_runtime.Init(m_boot.config);
    }
    if (!runtimeReady) {
        if (m_boot.graphicsTier == "gpu-effects")
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXPLAYER5010",
                .category = "Player.Graphics",
                .message = "The required SDL_GPU effects tier could not initialize",
                .details = "The device must support D3D12, Metal, or Vulkan and a packaged shader format"});
        // Last, so a failed boot names this precise reason as its cause.
        if (m_boot.valid)
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXPLAYER5007",
                .category = "Player.Boot",
                .message = "The runtime could not start",
                .details = m_runtime.InitFailure()});
        PX_LOG_CRITICAL("Failed to initialize runtime.");
        return false;
    }
    return true;
}

void PlayerApp::InstallLifecyclePersistHandler() {
    // Android/iOS may kill a backgrounded app without warning: the Runtime
    // calls this before pausing media. It reuses the autosave slot and the
    // normal settings/profile writers, and waits for them to finish.
    m_runtime.SetLifecyclePersistHandler([this](platform::PersistReason) {
        if (m_appState == AppState::Game && m_session &&
            !m_gameStartTransitionActive)
            SaveSlotInBackground(kAutoSaveSlot);
        HarvestBackgroundSave(true);
        if (m_saveDirectory.empty()) return;
        (void)SaveSettingsIfWritable();
        (void)SaveProfileIfWritable();
    });
}

bool PlayerApp::ConfigurePersistence() {
    // Packages derive the key from the stable game-data identity, so every
    // release of a game reads the same saves. A manifest naming no key stops
    // here rather than falling back to a key every PrismatiX game would share.
    const auto persistenceKey = progress::SelectPersistenceKey(
        {.keyId = m_boot.persistenceKeyId, .dataId = m_boot.persistenceDataId});
    if (!persistenceKey) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Fatal,
            .code = "PXPLAYER5033",
            .category = "Player.Boot",
            .message = "The package names no persistence key for saves and settings",
            .details = "Package/manifest.json needs a persistence section; pack the game again"});
        return false;
    }
    m_saveKey = *persistenceKey;
    const auto profileLoad = progress::LoadGlobalProfileWithFallback(
        m_profile, PathToUtf8(m_saveDirectory / "profile.dat"),
        &m_saveKey, &m_profileNoticePending);
    const auto settingsLoad = m_settings.LoadWithInputBindings(
        PathToUtf8(m_saveDirectory / "config.dat"),
        m_runtime.GetInput(), &m_saveKey);
    m_profileWritable = profileLoad != progress::PersistLoadStatus::Failed;
    m_settingsWritable = settingsLoad != progress::PersistLoadStatus::Failed;
    m_settingsMissing = settingsLoad == progress::PersistLoadStatus::Missing;
    m_saves.Configure(PathToUtf8(m_saveDirectory), &m_saveKey);
    PX_LOG_DEBUG("Player boot: persistence configured");
    return true;
}

void PlayerApp::ApplyStartupSettings() {
    m_runtime.Audio().SetMainVolume(m_settings.masterMuted ? 0 : m_settings.masterVolume);
    m_runtime.Audio().SetBGMVolume(m_settings.bgmMuted ? 0 : m_settings.bgmVolume);
    m_runtime.Audio().SetSEVolume(m_settings.seMuted ? 0 : m_settings.seVolume);
    m_runtime.Audio().SetVoiceVolume(m_settings.voiceMuted ? 0 : m_settings.voiceVolume);
    m_runtime.Audio().SetVoiceDuckingEnabled(m_settings.duckBgmOnVoice);
    for (const auto& [profile, volume] : m_settings.voiceProfileVolumes)
        m_runtime.Audio().SetVoiceProfileVolume(profile,
            m_settings.voiceProfileMuted[profile] ? 0 : volume);
    for (const auto& [profile, muted] : m_settings.voiceProfileMuted)
        if (muted && !m_settings.voiceProfileVolumes.contains(profile))
            m_runtime.Audio().SetVoiceProfileVolume(profile, 0);
    // A phone or tablet has no windowed mode; a desktop settings file or a
    // stale toggle must not leave the game in a window there.
    if (CurrentPlatform().mobile) m_settings.fullscreen = true;
    // A reload keeps the window where and as large as the player left it.
    if (m_runtimeAdopted) return;
    if (m_settings.fullscreen) {
        if (!SDL_SetWindowFullscreen(m_runtime.GetWindow().Handle(), true) ||
            !SDL_SyncWindow(m_runtime.GetWindow().Handle()))
            PX_LOG_WARN("Player startup fullscreen request failed: {}", SDL_GetError());
    } else if (m_settings.windowWidth >= 320 && m_settings.windowHeight >= 180) {
        if (!ShowWindowed(m_runtime.GetWindow().Handle(), m_settings.windowWidth,
                          m_settings.windowHeight))
            PX_LOG_WARN("Player startup windowed size request failed: {}", SDL_GetError());
    }
}

void PlayerApp::ConnectSessionAndUi() {
    m_session = std::make_unique<RuntimeSession>(RuntimeSession::Services{
        m_runtime.VFS(), m_runtime.Audio(), m_runtime.Renderer(), m_runtime.Assets()});
    // A development session's Story debugger (breakpoints set at `run --dev`
    // or before a reload) watches this game's story from its first line.
    if (m_dev && m_dev->StoryDebuggerIfAny()) m_dev->StoryDebuggerIfAny()->Attach(m_session.get());
    // A development game plays on past a missing picture (a labelled stand-in).
    m_session->SetMissingPicturesAllowed(m_boot.development);
    m_ui.SetTextRenderer(&m_runtime.Renderer());
    m_session->Variables().SetProfileWriteHandler(
        [this](const std::string_view name, const vn::Value& value) {
            m_profile.SetVariable(std::string(name), value.Clone());
            if (const Status updated = m_ui.UpdateUiData("profileFlags." + std::string(name),
                                                         Variant(ProfileFlagEnabled(&value)));
                !updated)
                for (const auto& diagnostic : updated.Diagnostics())
                    diag::Emit(diagnostic);
            RefreshTitleProgressUi();
        });
    m_ui.SetBehaviorVariableAccess(
        [this](const std::string_view name) -> std::optional<Variant> {
            const auto* value = m_session->Variables().GetValue(name);
            return value ? std::optional<Variant>(value->Clone()) : std::nullopt;
        },
        [this](const std::string_view name, const Variant& value) {
            m_session->Variables().SetValue(std::string(name), value.Clone(), vn::VariableScope::Session);
            return Status::Ok();
        });
    m_ui.SetExternalAnimationServices(
        [this](const std::string_view path) { return m_session->PlayAnimationAsset(std::string(path)); },
        [this](const std::uint64_t handle) { return m_session->Timeline().Playing(handle); });
    m_ui.SetMotionAudioSink([this](const sdk::MotionAudioMarker& marker) { PlayMotionMarker(marker); });
    m_ui.SetInputBindingService(&m_runtime.GetInput(), [this] {
        (void)SaveSettingsIfWritable();
    });
    m_ui.SetControlRuntimeConfigurator([this](ui::Control& control) {
        if (auto* rectangle = dynamic_cast<ui::VideoRect*>(&control)) {
            auto player =
                std::make_shared<video::VideoPlayer>(m_runtime.Renderer().Handle(), m_runtime.VFS());
            rectangle->SetPlayback(
                {[player](const std::string_view path) { return player->Open(std::string(path)); },
                 [player] { player->Close(); }, [player](const float delta) { player->Update(delta); },
                 [player] { return player->Playing(); }, [player] { return player->Texture(); },
                 [player] {
                     return Vec2{static_cast<float>(player->Width()), static_cast<float>(player->Height())};
                 }});
        }
        // Any control may sound as it appears or starts to hide. The handler
        // lives on the control, so it goes with it; a tree configured again
        // keeps the one it has.
        if(!control.ShowSound().Empty()&&!control.HasSignalHandlers("showSound"))
            (void)control.ConnectSignal("showSound", [this, &control](const ui::Control::SignalArguments&) {
                PlayUiControlSound(control, true);
            });
        if(!control.HideSound().Empty()&&!control.HasSignalHandlers("hideSound"))
            (void)control.ConnectSignal("hideSound", [this, &control](const ui::Control::SignalArguments&) {
                PlayUiControlSound(control, false);
            });
        if (dynamic_cast<ui::Button*>(&control)) {
            const std::string hover =
                control.HoverSoundPath().empty() ? m_defaultUiHoverSound : control.HoverSoundPath();
            // Back/"no" controls default to the cancel sound when the
            // project provides one; an authored activateSoundPath wins.
            const std::string& actionId = static_cast<ui::Button&>(control).ActivationActionId();
            const bool cancels =
                actionId == "overlay.close" || actionId == "route.back" || actionId.ends_with(".cancel");
            const std::string activate = !control.ActivateSoundPath().empty() ? control.ActivateSoundPath()
                                         : cancels && !m_defaultUiCancelSound.empty()
                                             ? m_defaultUiCancelSound
                                             : m_defaultUiActivateSound;
            if (!hover.empty())
                (void)control.ConnectSignal("pointerEntered",
                                            [this, hover](const ui::Control::SignalArguments&) {
                                                m_runtime.Audio().PlaySE(hover);
                                            });
            if (!activate.empty())
                (void)control.ConnectSignal("activated",
                                            [this, activate](const ui::Control::SignalArguments&) {
                                                m_runtime.Audio().PlaySE(activate);
                                            });
        }
    });
    m_session->SetUIStateHandler(
        [this] { return m_ui.CaptureRuntimeState(); },
        [this](const ui::UIRuntimeState& state) { return m_ui.RestoreRuntimeState(state); },
        [this](const ui::UIRuntimeState& state) { return m_ui.ValidateRuntimeState(state); });
}

bool PlayerApp::LoadProjectUiSources() {
    if (const auto projectText = m_runtime.VFS().ReadText("project.pxproject")) {
        const auto project = nlohmann::json::parse(*projectText, nullptr, false);
        if (!project.is_discarded() && project.is_object() && project.contains("assets") &&
            project["assets"].is_array()) {
            for (const auto& asset : project["assets"]) {
                if(!asset.is_object()||!asset.contains("id")||
                   !asset["id"].is_string()||!asset.contains("source")||
                   !asset["source"].is_string())continue;
                const std::string source = asset["source"].get<std::string>();
                if(m_runtime.VFS().Exists(source))
                    m_uiAssets.emplace(asset["id"].get<std::string>(), source);
            }
        }
        if (!project.is_discarded() && project.is_object() && project.contains("uiComponents") &&
            project["uiComponents"].is_array()) {
            for (const auto& component : project["uiComponents"]) {
                if(!component.is_object()||!component.contains("id")||
                   !component["id"].is_string()||
                   !component.contains("source")||
                   !component["source"].is_string())continue;
                const auto source = SafeVfsRelativePath(component["source"].get<std::string>());
                if(source&&m_runtime.VFS().Exists(*source))
                    m_uiComponents.emplace(
                        component["id"].get<std::string>(),*source);
            }
        }
        if (!project.is_discarded() && project.is_object()) {
            const auto settings = project.find("settings");
            if (settings != project.end() && settings->is_object() &&
                !ApplyPlayerSettings(*settings))
                return false;
        }
    }
    m_ui.SetUiAssetResolver([this](const std::string_view assetId) -> std::optional<std::string> {
        const auto found = m_uiAssets.find(std::string(assetId));
        return found == m_uiAssets.end() ? std::nullopt : std::optional<std::string>{found->second};
    });
    m_ui.SetUiComponentLoader(
        [this](const std::string_view componentId)
            ->std::optional<ui::UiComponentSource>{
            const auto found=
                m_uiComponents.find(std::string(componentId));
            if(found==m_uiComponents.end())return std::nullopt;
            const auto source = m_runtime.VFS().ReadText(found->second);
            return source
                       ?std::optional<ui::UiComponentSource>{
                            ui::UiComponentSource{found->second,*source}}
                       :std::nullopt;
        });
    m_ui.SetUiMotionLoader([this](const std::string_view path) {
        return m_runtime.VFS().ReadText(std::string(path));
    });
    return true;
}

bool PlayerApp::RegisterRuntimeRoutes() {
    if (m_boot.routeScenes.empty() || !m_boot.routeScenes.contains(m_boot.startRoute)) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5004",
                                    .category = "Player.Boot",
                                    .message = "Route table or startRoute is invalid"};
        diag::Emit(diagnostic);
        return false;
    }
    std::set<std::string> runtimeRoutes;
    for (const auto& [route, _] : m_boot.routeScenes)
        runtimeRoutes.insert(route);
    for (const std::string_view route :
         {"title", "hud", "backlog", "save", "load", "gallery",
          "settings", "video", "licenses"})
        runtimeRoutes.emplace(route);
    for (const auto& route : runtimeRoutes) {
        const Status registered = m_session->Routes().Register(route, [route]() {
            return Result<std::unique_ptr<ui::Control>>::Success(
                std::make_unique<ui::Control>(std::string("Route:") + route));
        });
        if (!registered) {
            for(const auto& diagnostic:registered.Diagnostics())diag::Emit(diagnostic);
            return false;
        }
    }
    m_session->VM().SetDefaultTextSpeed(m_settings.textSpeedMs);
    PX_LOG_DEBUG("Player boot: VN runtime constructed");
    return true;
}

bool PlayerApp::LoadStartupLocale() {
    // Canonical locale documents are the only translation authority.
    m_supportedLocales.clear();
    if (const auto projectText = m_runtime.VFS().ReadText("project.pxproject")) {
        const auto project = nlohmann::json::parse(*projectText, nullptr, false);
        if (!project.is_discarded() && project.is_object()) {
            m_defaultLocale = project.value("defaultLocale", m_defaultLocale);
            const auto locales = project.find("supportedLocales");
            if (locales != project.end() && locales->is_array()) {
                for (const auto& locale : *locales)
                    if (locale.is_string()) m_supportedLocales.push_back(locale.get<std::string>());
            }
        }
    }
    if (std::find(m_supportedLocales.begin(), m_supportedLocales.end(),
                  m_settings.language) == m_supportedLocales.end())
        m_settings.language = m_defaultLocale;
    if (!LoadLocale(m_settings.language, false)) return false;
    return true;
}

void PlayerApp::ConfigureScriptHostServices() {
    PX_LOG_DEBUG("Player boot: constructing video player");
    m_video = std::make_unique<video::VideoPlayer>(
        m_runtime.GetWindow().Renderer(), m_runtime.VFS());
    // PRISMATIX_RANDOM_SEED makes extensions' ctx.random reproducible too.
    if (const auto seed = vn::RandomSeedSetting()) m_scriptServices.randomSeed = *seed;
    m_scriptServices.vfs = &m_runtime.VFS();
    m_scriptServices.renderer = &m_runtime.Renderer();
    m_scriptServices.audio = &m_runtime.Audio();
    // Native extension libraries sit beside Package/ (the working directory
    // is the distribution's data root), in Plugins/<extension id>/. On
    // Android Plugins/ is in the APK's assets, which dlopen cannot read, so
    // each extension's files are copied to the app's code cache first.
#if defined(__ANDROID__)
    if (auto bundled = native::BundledPluginDirectory(); !bundled.empty()) {
        m_scriptServices.nativePluginDirectories = {std::move(bundled)};
        m_scriptServices.nativePluginAssets = "Plugins";
    }
#else
    {
        std::error_code error;
        const auto root = std::filesystem::current_path(error);
        if (!error) m_scriptServices.nativePluginDirectories = {PathToUtf8(root / "Plugins")};
    }
#endif
    m_scriptServices.profile = &m_profile;
    m_scriptServices.profileChanged = [this] { MarkProfileDirty(true); };
    m_scriptServices.input = &m_runtime.GetInput();
    m_scriptServices.stage = &m_session->Stage();
    m_scriptServices.variables = &m_session->Variables();
    m_scriptServices.routes = &m_session->Routes();
    m_scriptServices.setUiData = [this](const std::string& path, const Variant& value) {
        if (m_ui.HasUiData(path)) return m_ui.UpdateUiData(path, value);
        return m_ui.DefineUiData(path, value.Clone());
    };
    m_scriptServices.readUiData = [this](const std::string& path) -> std::optional<Variant> {
        if (!m_ui.HasUiData(path)) return std::nullopt;
        auto value = m_ui.ReadUiData(path);
        if (!value) return std::nullopt;
        return value.Value().Clone();
    };
    m_scriptServices.defineStoryOverlay = [this](const std::string& route) {
        m_storyOverlays.insert(route);
        return true;
    };
    m_scriptServices.showNotice = [this](const std::string& text, const float seconds) {
        m_ui.ShowNotice(text, seconds);
        return true;
    };
    m_scriptServices.timeline = &m_session->Timeline();
    m_scriptServices.commands = m_session->SharedCommands();
    m_scriptServices.playScreenTransition = [this](const graphics::ScreenTransitionSpec& spec) {
        return m_session->PlayScreenTransition(spec);
    };
    m_scriptServices.loadAnimationAsset = [this](const std::string& path) {
        auto loaded = m_session->LoadAnimationAsset(path);
        if (!loaded)
            return Result<std::string>::Failure(loaded.Diagnostics());
        return Result<std::string>::Success(loaded.Value().ToString());
    };
}

void PlayerApp::ConfigureScriptSaveServices() {
    m_scriptServices.requestSave = [this](const int slot) {
        if (m_appState != AppState::Game || slot < -1 || slot > 999)
            return false;
        m_pendingScriptSave = slot;
        return true;
    };
    m_scriptServices.requestLoad = [this](const int slot) {
        if (slot < 0 || slot > 999 || !m_saves.Peek(slot).exists)
            return false;
        m_pendingScriptLoad = slot;
        return true;
    };
    m_scriptServices.deleteSave = [this](const int slot) {
        return slot >= 0 && slot <= 999 && m_saves.Delete(slot);
    };
    m_scriptServices.querySave = [this](const int slot) {
        const progress::SlotInfo info = m_saves.Peek(slot);
        VariantObject value;
        value.emplace("slot", Variant(static_cast<std::int64_t>(slot)));
        value.emplace("exists", Variant(info.exists));
        value.emplace("chapter", Variant(info.chapter));
        value.emplace("timestamp",
                      Variant(static_cast<std::int64_t>(std::min<std::uint64_t>(
                          info.timestamp,
                          static_cast<std::uint64_t>(
                              (std::numeric_limits<std::int64_t>::max)())))));
        value.emplace("hasThumbnail", Variant(!info.thumbnailPng.empty()));
        return Variant(std::move(value));
    };
    m_scriptServices.listSaves = [this](const int count) {
        VariantArray values;
        const auto slots = m_saves.List(count);
        values.reserve(slots.size());
        for (std::size_t index = 0; index < slots.size(); ++index) {
            const auto& info = slots[index];
            VariantObject value;
            value.emplace("slot",
                          Variant(static_cast<std::int64_t>(index)));
            value.emplace("exists", Variant(info.exists));
            value.emplace("chapter", Variant(info.chapter));
            value.emplace(
                "timestamp",
                Variant(static_cast<std::int64_t>(std::min<std::uint64_t>(
                    info.timestamp,
                    static_cast<std::uint64_t>(
                        (std::numeric_limits<std::int64_t>::max)())))));
            value.emplace("hasThumbnail", Variant(!info.thumbnailPng.empty()));
            values.emplace_back(std::move(value));
        }
        return Variant(std::move(values));
    };
}

void PlayerApp::ConfigureScriptStoryServices() {
    // A command, Action or listener that threw is logged and skipped. While
    // the game runs from `prismatix run --dev` (Studio's Play) the error is
    // also shown on screen, so it is not missed; a shipped game only logs it.
    if (m_dev)
        m_scriptServices.console = [this](const script::ConsoleMessage& message) {
            if (message.level != script::ConsoleLevel::Error) return;
            std::string first = message.text.substr(0, message.text.find('\n'));
            if (first.size() > 160) {
                std::size_t cut = 157;  // on a UTF-8 character boundary
                while (cut > 0 && (static_cast<unsigned char>(first[cut]) & 0xC0) == 0x80) --cut;
                first = first.substr(0, cut) + "...";
            }
            m_ui.ShowNotice("Extension error: " + first, 8.0f);
        };
    m_scriptServices.queryDialogue = [this] {
        return script::BuildDialogueModel(m_session->Dialogue());
    };
    m_scriptServices.presentScriptSay = [this](const vn::Command& command) {
        return m_session->VM().PresentScriptSay(command);
    };
    m_scriptServices.storyLabelExists = [this](const std::string_view label) {
        return m_session->VM().HasStoryLabel(label);
    };
    m_scriptServices.redirectStory = [this](const vn::Command& command, const bool call,
                                            const std::string& label) {
        return m_session->VM().RedirectFromCommand(command, call, label);
    };
    m_scriptServices.storeCommandResult = [this](const vn::Command& command,
                                                 const Variant& value) {
        return m_session->VM().AssignCommandResult(command, value);
    };
    m_scriptServices.queryChoices = [this] {
        return script::BuildChoiceModels(m_session->VM());
    };
    m_scriptServices.queryBacklog = [this] {
        return script::BuildBacklogModels(m_session->Backlog());
    };
    m_scriptServices.querySettings = [this] {
        VariantArray locales;
        locales.reserve(m_supportedLocales.size());
        for (const auto& locale : m_supportedLocales)
            locales.emplace_back(locale);
        return Variant(VariantObject{
            {"bgmVolume", Variant(m_settings.bgmVolume)},
            {"seVolume", Variant(m_settings.seVolume)},
            {"voiceVolume", Variant(m_settings.voiceVolume)},
            {"textSpeedMs", Variant(m_settings.textSpeedMs)},
            {"autoWaitMs", Variant(m_settings.autoWaitMs)},
            {"skipReadOnly", Variant(m_settings.skipReadOnly)},
            {"fullscreen", Variant(m_settings.fullscreen)},
            {"windowWidth", Variant(m_settings.windowWidth)},
            {"windowHeight", Variant(m_settings.windowHeight)},
            {"language", Variant(m_settings.language)},
            {"textScale", Variant(m_settings.textScale)},
            {"highContrast", Variant(m_settings.highContrast)},
            {"reducedMotion", Variant(m_settings.reducedMotion)},
            {"selfVoicing", Variant(m_settings.selfVoicing)},
            {"timedChoices", Variant(m_settings.timedChoices)},
            {"supportedLocales", Variant(std::move(locales))}});
    };
    m_scriptServices.advanceDialogue = [this] {
        if (m_appState != AppState::Game ||
            m_session->VM().State() == vn::VMState::WaitingChoice)
            return false;
        m_session->Advance();
        // As a click does: a Story [auto on] section (possibly started by
        // this very advance) keeps reading; the player's own auto stops.
        m_autoMode = m_storyAuto.has_value();
        m_skipMode = false;
        return true;
    };
    m_scriptServices.selectChoice = [this](const int index) {
        const auto& choices = m_session->VM().Choices();
        if (m_session->VM().State() != vn::VMState::WaitingChoice ||
            index < 0 || static_cast<std::size_t>(index) >= choices.size() ||
            choices[static_cast<std::size_t>(index)].disabled)
            return false;
        m_session->SelectChoice(index);
        return true;
    };
    m_scriptServices.replayBacklogVoice =
        [this](const std::uint64_t sequence) {
            const auto* entry = m_session->Backlog().Find(sequence);
            if (!entry || entry->voice.empty()) return false;
            const std::string path =
                entry->voice.find('/') != std::string::npos
                    ? entry->voice
                    : m_session->VM().Config().voiceDir + entry->voice;
            m_runtime.Audio().PlayVoice(path);
            return true;
        };
    m_scriptServices.rollbackBacklog =
        [this](const std::uint64_t sequence) {
            return RollbackToBacklogSequence(sequence);
        };
}

void PlayerApp::ConfigureScriptSettingUpdates() {
    m_scriptServices.updateSetting =
        [this](const std::string_view name, const Variant& value) {
            const auto integer = [&value]() -> std::optional<int> {
                if (const auto* exact = value.TryGet<std::int64_t>()) {
                    if (*exact < (std::numeric_limits<int>::min)() ||
                        *exact > (std::numeric_limits<int>::max)())
                        return std::nullopt;
                    return static_cast<int>(*exact);
                }
                if (const auto* number = value.TryGet<double>();
                    number && std::isfinite(*number) && std::floor(*number) == *number &&
                    *number >= (std::numeric_limits<int>::min)() &&
                    *number <= (std::numeric_limits<int>::max)())
                    return static_cast<int>(*number);
                return std::nullopt;
            };
            const auto number = [&value]() -> std::optional<double> {
                if (const auto* exact = value.TryGet<double>(); exact && std::isfinite(*exact)) return *exact;
                if (const auto* exact = value.TryGet<std::int64_t>())
                    return static_cast<double>(*exact);
                return std::nullopt;
            };
            bool changed = false;
            if (name == "bgmVolume") {
                if (const auto v = integer()) {
                    m_settings.bgmVolume = std::clamp(*v, 0, 128);
                    m_runtime.Audio().SetBGMVolume(m_settings.bgmVolume);
                    changed = true;
                }
            } else if (name == "seVolume") {
                if (const auto v = integer()) {
                    m_settings.seVolume = std::clamp(*v, 0, 128);
                    m_runtime.Audio().SetSEVolume(m_settings.seVolume);
                    changed = true;
                }
            } else if (name == "voiceVolume") {
                if (const auto v = integer()) {
                    m_settings.voiceVolume = std::clamp(*v, 0, 128);
                    m_runtime.Audio().SetVoiceVolume(m_settings.voiceVolume);
                    changed = true;
                }
            } else if (name == "textSpeedMs") {
                if (const auto v = integer()) {
                    m_settings.textSpeedMs = std::clamp(*v, 0, 120);
                    m_session->VM().SetDefaultTextSpeed(m_settings.textSpeedMs);
                    changed = true;
                }
            } else if (name == "autoWaitMs") {
                if (const auto v = integer()) {
                    m_settings.autoWaitMs = std::clamp(*v, 0, 60'000);
                    changed = true;
                }
            } else if (name == "windowWidth" || name == "windowHeight") {
                if (const auto v = integer()) {
                    if (name == "windowWidth")
                        m_settings.windowWidth = std::clamp(*v, 320, 16'384);
                    else
                        m_settings.windowHeight = std::clamp(*v, 180, 16'384);
                    if (!m_settings.fullscreen)
                        SDL_SetWindowSize(m_runtime.GetWindow().Handle(),
                                          m_settings.windowWidth,
                                          m_settings.windowHeight);
                    changed = true;
                }
            } else if (name == "textScale") {
                if (const auto v = number()) {
                    m_settings.textScale =
                        static_cast<float>(std::clamp(*v, 0.75, 2.0));
                    changed = true;
                }
            } else if (name == "language") {
                if (const auto* v = value.TryGet<std::string>())
                    changed = LoadLocale(*v, true);
            } else {
                const auto* v = value.TryGet<bool>();
                if (!v) return false;
                if (name == "skipReadOnly") m_settings.skipReadOnly = *v;
                else if (name == "fullscreen") {
                    return ApplyFullscreenSetting(*v);
                } else if (name == "highContrast") m_settings.highContrast = *v;
                else if (name == "reducedMotion") m_settings.reducedMotion = *v;
                else if (name == "timedChoices") {
                    m_settings.timedChoices = *v;
                    PublishTimedChoicesSetting();
                }
                else if (name == "selfVoicing") {
                    m_settings.selfVoicing = *v;
                    if (!*v) m_speech.Stop();
                } else return false;
                changed = true;
            }
            return changed && SaveSettingsIfWritable();
        };
}

void PlayerApp::ConfigureScriptVideoServices() {
    m_scriptServices.playVideo =
        [this](const std::string& path, const float volume,
               const bool skippable) -> std::uint64_t {
        if (!m_video || !m_runtime.VFS().Exists(path)) return 0;
        if (m_scriptVideoHandle != 0) {
            m_video->Stop();
            RecordScriptVideoTerminal(m_scriptVideoHandle, "stopped");
            m_scriptVideoHandle = 0;
        }
        const std::uint64_t handle = m_nextScriptVideoHandle++;
        if (handle == 0 || !m_video->Open(path, volume)) {
            RecordScriptVideoTerminal(handle, "failed", m_video->LastError());
            return 0;
        }
        m_scriptVideoHandle = handle;
        m_videoSkippable = skippable;
        m_scriptVideoStates[handle] = "playing";
        return handle;
    };
    m_scriptServices.pauseVideo = [this](const std::uint64_t handle) {
        if (!m_video || handle != m_scriptVideoHandle || !m_video->Pause())
            return false;
        m_scriptVideoStates[handle] = "paused";
        return true;
    };
    m_scriptServices.resumeVideo = [this](const std::uint64_t handle) {
        if (!m_video || handle != m_scriptVideoHandle || !m_video->Resume())
            return false;
        m_scriptVideoStates[handle] = "playing";
        return true;
    };
    m_scriptServices.stopVideo = [this](const std::uint64_t handle) {
        if (!m_video || handle != m_scriptVideoHandle) return false;
        m_video->Stop();
        RecordScriptVideoTerminal(handle, "stopped");
        m_scriptVideoHandle = 0;
        return true;
    };
    m_scriptServices.skipVideo = [this](const std::uint64_t handle) {
        if (!m_video || handle != m_scriptVideoHandle || !m_videoSkippable)
            return false;
        m_video->Skip();
        RecordScriptVideoTerminal(handle, "stopped");
        m_scriptVideoHandle = 0;
        return true;
    };
    m_scriptServices.videoStatus = [this](const std::uint64_t handle) {
        const auto found = m_scriptVideoStates.find(handle);
        return found == m_scriptVideoStates.end() ? std::string("unknown")
                                                  : found->second;
    };
    m_scriptServices.videoError = [this](const std::uint64_t handle) {
        const auto found = m_scriptVideoErrors.find(handle);
        return found == m_scriptVideoErrors.end() ? std::string{} : found->second;
    };
}

bool PlayerApp::StartScriptHost() {
    PX_LOG_DEBUG("Player boot: constructing script host");
    m_scriptHost = script::CreateScriptHost(m_scriptServices);
    m_session->SetDialogueAdvanceHandler([this](vn::Dialogue& dialogue) {
        return m_scriptHost && m_scriptHost->AdvanceDialogueWait(dialogue);
    });
    script::BindTimelineMarkerEvents(m_session->Timeline(), [this] { return m_scriptHost.get(); });
    PX_LOG_DEBUG("Player boot: script host constructed backend={}", m_scriptHost->BackendId());
    (void)m_ui.Actions().RegisterProvider(m_scriptHost->CreateActionProvider());
    PX_LOG_DEBUG("Player boot: script Action provider registered");
    m_session->SetExtensionCommandHandler(
        [this](const vn::Command& cmd) { return HandleHostCommand(cmd); });
    m_session->SetRoutePresentationHandler(
        [this](std::string_view route, std::string_view operation) {
            PresentRoute(std::string(route), std::string(operation));
        });
    // Load exactly the ordered extension set sealed into the package
    // manifest. No filename convention or working-directory fallback is part
    // of the formal Player path.
    for (const auto& extension : m_boot.extensions) {
        PX_LOG_DEBUG("Player boot: loading extension {}", extension);
        if (!m_scriptHost->LoadExtensionManifest(extension)) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXPLAYER5005",
                .category = "Player.Extensions",
                .message = "Declared extension manifest could not be loaded",
                .details = extension};
            diagnostic.source.path = extension;
            diag::Emit(std::move(diagnostic));
            return false;
        }
    }
    m_extensionCommandsRegistered = true;
    if (const Status ready = m_scriptHost->Emit("engine.ready"); !ready) {
        for (const auto& diagnostic : ready.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    PX_LOG_DEBUG("Player boot: engine.ready emitted");
    if (auto initial = m_scriptHost->CaptureExtensionState(); initial)
        m_initialExtensionState = initial.TakeValue();
    else
        for (const auto& diagnostic : initial.Diagnostics()) diag::Emit(diagnostic);
    return true;
}

bool PlayerApp::HandleHostCommand(const vn::Command& cmd) {
    // NVL/ADV mode switches are app-level state, handled before extensions.
    const std::string& t = cmd.type;
    if (t == "hud_visibility") {
        m_storyHudVisible = cmd.Get("visible") == "true";
        m_hudFadeSeconds = cmd.Has("time")
            ? std::clamp(std::atoi(cmd.Get("time").c_str()), 0, 10'000) / 1000.0f
            : kHudFadeSeconds;
        return true;
    }
    if (t == "actor_action" && cmd.Get("id") == "$window") {
        vn::ActorActionRequest request;
        request.preset = cmd.Get("preset");
        request.size = static_cast<float>(std::atof(cmd.Get("size", "0").c_str()));
        request.timeMs = std::atoi(cmd.Get("time", "0").c_str());
        request.loop = std::atoi(cmd.Get("loop", "1").c_str());
        request.ease = cmd.Get("ease");
        m_windowAction = request.preset == "stop" ? std::nullopt
                                                  : vn::ExpandActorAction(request);
        m_windowActionStart = std::chrono::steady_clock::now();
        return true;
    }
    if (t == "shake" && cmd.Get("target") == "window") {
        // Mirrors the Stage shake curve on the HUD layer only.
        m_windowShakeDuration = std::max(0, std::atoi(cmd.Get("ms", "400").c_str())) / 1000.0f;
        m_windowShakeAmplitude = static_cast<float>(std::atof(cmd.Get("amp", "12").c_str()));
        m_windowShakeStart = std::chrono::steady_clock::now();
        m_windowQuake.reset();
        if (const std::string dir = cmd.Get("dir"); !dir.empty()) {
            const int count = std::clamp(std::atoi(cmd.Get("count", "10").c_str()), 1, 100);
            m_windowQuake = vn::QuakeCurve{dir.front() == 'h' || dir.front() == 'v' ? dir.front() : 'r',
                m_windowShakeAmplitude, m_windowShakeDuration / (count + 0.5), count};
        }
        return true;
    }
    if (t == "text_input") {
        BeginTextInput(cmd);
        return true;
    }
    if (t == "auto_mode") {
        if (cmd.Get("mode") == "off") SetStoryAuto(std::nullopt);
        else {
            const auto number = [&](const char* key, const int high) {
                return cmd.Has(key) ? std::clamp(std::atoi(cmd.Get(key).c_str()), 0, high) : -1;
            };
            SetStoryAuto(StoryAuto{number("speed", 1000), number("wait", 60'000),
                                   cmd.Get("lock") == "true"});
        }
        return true;
    }
    if (t == "skip_control") {
        const std::string op = cmd.Get("op");
        if (op == "disable") m_skipDisabled = true;
        else if (op == "enable") m_skipDisabled = false;
        if (op != "enable") m_skipMode = false;
        return true;
    }
    if (t == "nvl") {
        m_nvlMode = true;
        if (cmd.Has("clear")) m_nvlLines.clear();
        return true;
    }
    if (t == "adv") {
        m_nvlMode = false;
        m_nvlLines.clear();
        return true;
    }
    if (t == "er" || t == "nvl_clear") {
        m_nvlLines.clear();
        return true;
    }
    if (t == "action") {
        const auto payload =
            nlohmann::json::parse(cmd.Get("value"), nullptr, false);
        if (payload.is_discarded() || !payload.is_object() ||
            !payload.contains("id") || !payload["id"].is_string() ||
            !payload.contains("arguments") ||
            !payload["arguments"].is_object()) {
            return false;
        }
        ui::ActionInvocation invocation;
        invocation.action = payload["id"].get<std::string>();
        invocation.context.sourceScene = m_script;
        invocation.context.preview = false;
        if (const auto* typed = cmd.FindTyped("arguments")) {
            const auto* arguments = typed->AsObject();
            if (!arguments) return false;
            for (const auto& [name, value] : *arguments) {
                invocation.arguments.emplace(name, value.Clone());
            }
        } else {
            for (auto argument = payload["arguments"].begin(); argument != payload["arguments"].end();
                 ++argument) {
                auto value = JsonVariant(argument.value());
                if (!value) return false;
                invocation.arguments.emplace(argument.key(), std::move(*value));
            }
        }
        const auto started = m_ui.Actions().Start(std::move(invocation));
        if (!started) {
            for (const auto& diagnostic : started.Diagnostics()) {
                diag::Emit(diagnostic);
            }
            return false;
        }
        if (m_scriptHost->HasPendingAction()) m_session->VM().WaitExternal();
        return true;
    }
    const bool handled = m_scriptHost->InvokeCommand(cmd);
    if(handled&&(m_scriptHost->HasPendingCommand()||m_scriptHost->HasPendingAction()))
        m_session->VM().WaitExternal();
    return handled;
}

void PlayerApp::ConnectProgressionHooks() {
    m_session->VM().SetUnlockHook([this](const std::string& kind, const std::string& id) {
        // Scripts repeat unlocks whenever an event image is shown again; only
        // a new unlock touches the UI model or the profile file.
        if (kind == "cg") {
            if (!m_profile.UnlockCG(id)) return;
        } else if (kind == "scene") {
            if (!m_profile.UnlockScene(id)) return;
            if (const Status updated = m_ui.UpdateUiData("sceneUnlocked." + id, Variant(true)); !updated)
                for (const auto& diagnostic : updated.Diagnostics())
                    diag::Emit(diagnostic);
        } else if (kind == "music") {
            if (!m_profile.UnlockMusic(id)) return;
            if (const Status updated = m_ui.UpdateUiData("musicUnlocked." + id, Variant(true)); !updated)
                for (const auto& diagnostic : updated.Diagnostics())
                    diag::Emit(diagnostic);
        } else return;
        MarkProfileDirty(true);
        PX_LOG_INFO("Player progression unlocked kind={} id={}", kind, id);
    });
    m_session->VM().SetSeenHook([this](const std::string& key) {
        const bool firstRead = m_profile.MarkSeen(key);
        if (firstRead) MarkProfileDirty(false);
        return !firstRead;
    });
    m_session->VM().SetChoiceSeenHook([this](const std::string& key) {
        m_profile.MarkChoiceSeen(key);
        MarkProfileDirty(false);
    });
    m_session->VM().SetVideoHook([this](const std::string& path, bool skippable) {
        // Deferred: opened on the next frame so we never re-enter VM::Run().
        m_pendingVideo = path;
        m_videoSkippable = skippable;
    });
}

bool PlayerApp::ConnectGameUi() {
    m_ui.SetActionSink([this](const ui::GalgameAction& action) { HandleUIAction(action); });
    m_ui.SetOptionSource([this](const std::string_view name)
                             -> std::optional<ui::GalgameUI::OptionRange> {
        const auto found = m_optionSpecs.find(name);
        if (found == m_optionSpecs.end()) return std::nullopt;
        return ui::GalgameUI::OptionRange{OptionValue(name), found->second.min,
                                          found->second.max};
    });
    m_ui.SetImagePreloadSink([this](const std::string_view path) {
        m_runtime.Assets().PreloadTexture(
            std::string(path), graphics::AssetPreloadPriority::Normal);
    });
    if (!RegisterUiActions()) return false;
    // The music room lists exactly player.musicTracks; nothing is guessed
    // from a folder of one sample project's file names.
    const auto validateUiAnimation =
        [this](const auto& binding, const Variant& value,
               const ui::UIRuntimeState& state) {
            return m_ui.ValidateAnimationProperty(binding, value, state);
        };
    m_session->SetAnimationTargetHandler(
        animation::TargetKind::UI,
        [this](const auto& binding, const Variant& value) {
            return m_ui.ApplyAnimationProperty(binding, value);
        },
        validateUiAnimation);
    m_session->SetAnimationTargetHandler(
        animation::TargetKind::Text,
        [this](const auto& binding, const Variant& value) {
            return m_ui.ApplyAnimationProperty(binding, value);
        },
        validateUiAnimation);
    m_ui.SetBuiltinCanvas(m_boot.config.logicalWidth, m_boot.config.logicalHeight, m_savePages);
    PX_LOG_DEBUG("Player boot: registering typed UI templates");
    const auto registerTemplate = [this](const std::string& route, const std::string& path) {
        auto text = m_runtime.VFS().ReadText(path);
        if (!text) {
            diag::Diagnostic d{.severity = diag::Severity::Error,
                               .code = "PXPLAYER5003",
                               .category = "Player.UI",
                               .message = "Required UI template is missing: " + path};
            d.source.path = path;
            diag::Emit(d);
            return false;
        }
        const Status status = m_ui.RegisterRouteTemplate(route, *text, path);
        if (!status)
            for (const auto& diagnostic : status.Diagnostics())
                diag::Emit(diagnostic);
        return status.IsOk();
    };
    for (const auto& [route, path] : m_boot.routeScenes)
        if (!registerTemplate(route, path)) return false;
    m_titlePreloadBatch = 0;
    auto titleImages = m_ui.RouteImageDependencies(m_boot.startRoute);
    if (!titleImages) {
        for (const auto& diagnostic : titleImages.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    std::vector<graphics::AssetPreloadRequest> titleRequests;
    titleRequests.reserve(titleImages.Value().size());
    for (const auto& path : titleImages.Value())
        titleRequests.push_back({path, graphics::AssetPreloadPriority::High});
    m_titlePreloadBatch = m_runtime.Assets().BeginTexturePreload(std::move(titleRequests));
    // SDL's dummy and offscreen video drivers make no OS window, so there is
    // nothing for a screen reader to attach to (headless tests and CI).
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver &&
        (std::strcmp(videoDriver, "dummy") == 0 || std::strcmp(videoDriver, "offscreen") == 0)) {
        PX_LOG_INFO("Player boot: no OS window ({} video driver); platform accessibility skipped",
                    videoDriver);
        PX_LOG_DEBUG("Player boot: typed UI templates registered");
        return true;
    }
    m_accessibilityAdapter = accessibility::CreatePlatformSemanticAdapter(
        m_runtime.GetWindow().Handle());
    if (!m_accessibilityAdapter) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXACCESS9001",
                                    .category = "Accessibility.Platform",
                                    .message = std::string(accessibility::PlatformAccessibilityBackend()) +
                                               " could not attach to the Player window"});
        return false;
    }
    m_ui.SetAccessibilityAdapter(m_accessibilityAdapter);
    PX_LOG_DEBUG("Player boot: typed UI templates registered");
    return true;
}

bool PlayerApp::LoadGameCatalog() {
    const auto projectManifest =
        m_runtime.VFS().ReadText("project.pxproject");
    if (!projectManifest) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5001",
                                    .category = "Player.Boot",
                                    .message = "Required project manifest is missing: project.pxproject"};
        diag::Emit(diagnostic);
        return false;
    }
    bool characterResourcesDeclared = false;
    const Status characterResources = m_catalog.LoadCharacterResources(
        *projectManifest,
        [this](const std::string_view uri) {
            return m_runtime.VFS().ReadText(std::string(uri));
        },
        [this](const std::string_view uri) {
            if (m_runtime.VFS().Exists(std::string(uri))) return true;
            // A development game draws a missing expression picture as a
            // labelled stand-in (Stage::MissingPicture) instead of refusing to
            // start; a shipped game was refused it at build time.
            if (m_boot.development && (uri.ends_with(".png") || uri.ends_with(".jpg") || uri.ends_with(".jpeg") ||
                                       uri.ends_with(".webp") || uri.ends_with(".avif"))) {
                PX_LOG_WARN("Player: picture {} is missing; a labelled stand-in shows in its place", uri);
                return true;
            }
            return false;
        },
        characterResourcesDeclared);
    if (!characterResources) return false;
    const auto projectJson = nlohmann::json::parse(*projectManifest, nullptr, false);
    const std::string catalogPath =
        projectJson.is_object()
            ? projectJson.value("gameCatalog", std::string{})
            : std::string{};
    const auto runtimeCatalog = catalogPath.empty()
                                    ? std::optional<std::string>{}
                                    : m_runtime.VFS().ReadText(catalogPath);
    if (!runtimeCatalog) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5006",
                                    .category = "Player.Boot",
                                    .message = "Canonical gameCatalog is missing",
                                    .details = catalogPath});
        return false;
    }
    if (const Status status = m_catalog.LoadCanonical(
            *runtimeCatalog, *projectManifest,
            [this](const std::string_view uri) {
                return m_runtime.VFS().Exists(std::string(uri));
            },
            catalogPath);
        !status) return false;
    PX_LOG_DEBUG("Player boot: {} character(s) loaded through {}",
                 m_catalog.Characters().size(),
                 characterResourcesDeclared ? "characterResources=2"
                                            : "canonical project without characters");
    PX_LOG_DEBUG(
        "Player boot: GameCatalog resources variables={} actions={} gallery={}",
        m_catalog.Variables().size(), m_catalog.InputActions().size(),
        m_catalog.Gallery().size());
    return true;
}

namespace {
// What a screen binds for a Story list or table: `items` (each with `key`,
// `text` and `value`, for an ItemsPlaced/list control) and `count`.
Variant CollectionUiItems(const Variant& value) {
    VariantArray items;
    if (const auto* list = value.AsArray()) {
        for (std::size_t index = 0; index < list->size(); ++index)
            items.push_back(Variant(VariantObject{{"key", Variant(static_cast<std::int64_t>(index + 1))},
                                                  {"text", Variant(vn::VariableStore::CollectionText(
                                                               Variant(VariantArray{(*list)[index].Clone()})))},
                                                  {"value", (*list)[index].Clone()}}));
    } else if (const auto* table = value.AsObject()) {
        for (const auto& [key, entry] : *table)
            items.push_back(Variant(VariantObject{{"key", Variant(key)},
                                                  {"text", Variant(key)},
                                                  {"value", entry.Clone()}}));
    }
    return Variant(std::move(items));
}
}  // namespace

void PlayerApp::PublishCollectionVariables(const bool define) {
    // Story lists and tables as UI data: vars.<name>.items / vars.<name>.count.
    for (const auto& variable : m_catalog.Variables()) {
        if (!variable.typedDefault.AsArray() && !variable.typedDefault.AsObject()) continue;
        const Variant* current = m_session ? m_session->Variables().GetValue(variable.name) : nullptr;
        const Variant& value = current ? *current : variable.typedDefault;
        auto& published = m_publishedCollections[variable.name];
        if (!define && published == value) continue;
        published = value.Clone();
        const std::size_t count = value.AsArray() ? value.AsArray()->size()
                                  : value.AsObject() ? value.AsObject()->size() : 0;
        const std::string root = "vars." + variable.name;
        if (define) {
            (void)m_ui.DefineUiData(root + ".items", CollectionUiItems(value));
            (void)m_ui.DefineUiData(root + ".count", Variant(static_cast<std::int64_t>(count)));
        } else {
            (void)m_ui.UpdateUiData(root + ".items", CollectionUiItems(value));
            (void)m_ui.UpdateUiData(root + ".count", Variant(static_cast<std::int64_t>(count)));
        }
    }
}

bool PlayerApp::DefineUiDataModel() {
    PublishCollectionVariables(true);
    for (const auto& variable : m_catalog.Variables()) {
        if (variable.scope != vn::CatalogVariable::Scope::Profile) continue;
        const Variant* stored = m_profile.Variable(variable.name);
        const Status defined = m_ui.DefineUiData(
            "profileFlags." + variable.name,
            Variant(ProfileFlagEnabled(stored ? stored : &variable.typedDefault)));
        if (!defined) {
            for (const auto& diagnostic : defined.Diagnostics())
                diag::Emit(diagnostic);
            return false;
        }
    }
    for (const auto& path : m_musicTracks) {
        const std::string id = px::PathStemUtf8(path);
        if (const Status defined =
                m_ui.DefineUiData("musicUnlocked." + id, Variant(m_profile.MusicUnlocked(id)));
            !defined) {
            for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
            return false;
        }
    }
    for (int number = 1; number <= 24; ++number) {
        const std::string id = fmt::format("scene{:02}", number);
        if (const Status defined =
                m_ui.DefineUiData("sceneUnlocked." + id, Variant(m_profile.SceneUnlocked(id)));
            !defined) {
            for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
            return false;
        }
    }
    for (int page = 1; page <= 4; ++page) {
        if (const Status defined =
                m_ui.DefineUiData("replay.page" + std::to_string(page), Variant(page == 1));
            !defined) {
            for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
            return false;
        }
        if (const Status defined =
                m_ui.DefineUiData("settings.page" + std::to_string(page), Variant(page == 1));
            !defined) {
            for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
            return false;
        }
    }
    if (const Status defined = DefineOptionData(); !defined) {
        for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    if (const Status defined = DefineDialogData(); !defined) {
        for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    ApplyAllOptions();
    PublishMuteData();
    (void)m_ui.UpdateUiData("saveLoad.pageText", Variant("1 / " + std::to_string(m_savePages)));
    for (int page = 1; page <= m_savePages; ++page) {
        if (const Status defined =
                m_ui.DefineUiData("saveLoad.page" + std::to_string(page), Variant(page == 1));
            !defined) {
            for (const auto& diagnostic : defined.Diagnostics()) diag::Emit(diagnostic);
            return false;
        }
    }
    RefreshTitleProgressUi();
    return true;
}

bool PlayerApp::RegisterCatalogInput() {
    for (const auto& action : m_catalog.InputActions()) {
        auto& input = m_runtime.GetInput();
        std::vector<int> keys;
        keys.reserve(action.keys.size());
        for (const auto& key : action.keys) {
            const auto scancode = Input::KeyCode(key);
            if (!scancode) {
                diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                            .code = "PXPLAYER5022",
                                            .category = "Player.Input",
                                            .message = "Unknown input key name",
                                            .details = action.id + ": " + key});
                return false;
            }
            keys.push_back(*scancode);
        }
        if ((!input.HasAction(action.id) && !input.RegisterAction(action.id)) ||
            !input.SetActionContext(action.id, action.context) ||
            (action.keysSpecified &&
             !input.SetDefaultKeyboardBindings(action.id, keys))) {
            diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                        .code = "PXPLAYER5021",
                                        .category = "Player.Input",
                                        .message = "Game input action could not be registered",
                                        .details = action.id});
            return false;
        }
        if (!m_settings.keyboardBindings.contains(action.id) &&
            action.keysSpecified) {
            if (keys.empty()) {
                if (!input.ClearKeyboardBindings(action.id)) return false;
            } else {
                if (input.RebindKey(action.id, keys.front(), true).status !=
                    KeyRebindStatus::Applied) return false;
                for (std::size_t index = 1; index < keys.size(); ++index)
                    if (!input.BindKey(action.id, keys[index])) return false;
            }
        }
        if (!action.wheelDirection.empty()) {
            const WheelDirection direction = action.wheelDirection == "up"
                ? WheelDirection::Up
                : action.wheelDirection == "down" ? WheelDirection::Down
                                                   : WheelDirection::None;
            if (!input.SetDefaultWheelBinding(action.id, direction,
                                              action.wheelThreshold) ||
                (!m_settings.wheelBindings.contains(action.id) &&
                 !input.SetWheelBinding(action.id, direction,
                                        action.wheelThreshold)))
                return false;
        }
        if (!action.route.empty()) m_screenTriggers[action.id] = action.route;
        if (!action.uiCommand.empty())
            m_uiActionTriggers[action.id] = {action.uiCommand, action.uiArgument};
    }
    m_session->VM().SetGameCatalog(m_catalog);
    return true;
}

bool PlayerApp::StartBootPresentation(int argc, char* argv[]) {
    m_script = argc > 1 ? argv[1]
                        : (m_script.empty() ? m_boot.startScript : m_script);
    if (m_runtimePreloadPath != m_script) BeginRuntimeIrPreload();
    m_splash =
        std::make_unique<ui::startup::SplashSequencePlayer>(ui::startup::SplashSequencePlayer::Services{
            .loadScene = [this](const ResourceRefValue& reference) -> Result<sdk::UiDocument> {
                const auto text = m_runtime.VFS().ReadText(reference.lastKnownPath);
                if (!text) {
                    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                                .code = "PXBOOT1201",
                                                .category = "Player.Splash",
                                                .message = "Splash scene is missing",
                                                .details = reference.lastKnownPath};
                    diagnostic.source.path = reference.lastKnownPath;
                    return Result<sdk::UiDocument>::Failure(std::move(diagnostic));
                }
                const auto parsed = sdk::ParseUi(*text);
                if(parsed.Valid())return Result<sdk::UiDocument>::Success(parsed.document);
                std::vector<diag::Diagnostic> diagnostics;
                for (const auto& error : parsed.diagnostics) {
                    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                                .code = error.code,
                                                .category = "Player.Splash",
                                                .message = error.message};
                    diagnostic.source.path = reference.lastKnownPath;
                    diagnostics.push_back(std::move(diagnostic));
                }
                return Result<sdk::UiDocument>::Failure(std::move(diagnostics));
            },
            .resolveAsset = [this](const std::string_view assetId) -> std::optional<std::string> {
                const auto found = m_uiAssets.find(std::string(assetId));
                return found == m_uiAssets.end() ? std::nullopt : std::optional<std::string>{found->second};
            },
            .loadComponent =
                [this](const std::string_view componentId) -> std::optional<ui::UiComponentSource> {
                const auto found = m_uiComponents.find(std::string(componentId));
                if(found==m_uiComponents.end())return std::nullopt;
                const auto source = m_runtime.VFS().ReadText(found->second);
                return source ? std::optional<ui::UiComponentSource>{ui::UiComponentSource{found->second,
                                                                                           *source}}
                              : std::nullopt;
            },
            .loadMotion =
                [this](const std::string_view path) { return m_runtime.VFS().ReadText(std::string(path)); },
            .preloadVisuals = [this](const std::vector<std::string>& paths) -> std::function<bool()> {
                std::vector<graphics::AssetPreloadRequest> requests;
                requests.reserve(paths.size());
                for(const auto& path:paths)
                    requests.push_back({path, graphics::AssetPreloadPriority::Critical});
                const auto batch = m_runtime.Assets().BeginTexturePreload(std::move(requests));
                return [this, batch] {
                    const auto progress = m_runtime.Assets().TexturePreloadProgress(batch);
                    return !progress.valid||progress.Finished();
                };
            },
            .completionVisualsReady = [this] { return TitleVisualsReady(); },
            .playAudio =
                [this](const ResourceRefValue& reference) {
                    if (!m_runtime.VFS().Exists(reference.lastKnownPath)) {
                        diag::Diagnostic diagnostic{
                            .severity = diag::Severity::Warning,
                            .code = "PXBOOT1202",
                            .category = "Player.Splash",
                            .message = "Splash audio is missing; visual playback will continue",
                            .details = reference.lastKnownPath};
                        diagnostic.source.path = reference.lastKnownPath;
                        return Status::Fail(std::move(diagnostic));
                    }
                    if (reference.lastKnownPath.starts_with("Assets/Audio/Voice/"))
                        m_runtime.Audio().PlayVoice(reference.lastKnownPath);
                    else
                        m_runtime.Audio().PlaySE(reference.lastKnownPath);
                    PX_LOG_INFO("Player splash audio started path={}", reference.lastKnownPath);
                    return Status::Ok();
                },
            .playMotionMarker = [this](const sdk::MotionAudioMarker& marker) { PlayMotionMarker(marker); },
            .diagnostics = [](const diag::Diagnostic& diagnostic) { diag::Emit(diagnostic); }});
    m_splash->Context().SetTextRenderer(&m_runtime.Renderer());
    m_splash->Context().SetDiagnosticOverlayEnabled(false);
    m_splash->SetCompletionCallback([this] { FinishBootPresentation(); });
    m_appState = AppState::BootSplash;
    // A start at a Story position shows no splash.
    if (!m_storyStartBoot) {
        const Status splashStarted = m_splash->Start(m_boot.splashes, m_settings.reducedMotion);
        if(!splashStarted)return false;
    }
    StartQaIpc();
    return true;
}

}  // namespace px::player
