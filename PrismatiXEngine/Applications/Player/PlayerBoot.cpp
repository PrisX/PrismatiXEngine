#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/QaHooks.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/IO/PackageVerifier.h"
#include "Engine/Progression/UserDataLocation.h"
#include "Engine/Package/PackageManifest.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <filesystem>
#include <optional>
#include <tuple>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace px::player {

double MillisecondsSinceProcessStart() {
#ifdef _WIN32
    FILETIME creation{}, exit{}, kernel{}, user{}, now{};
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
        GetSystemTimePreciseAsFileTime(&now);
        const auto ticks = [](const FILETIME& time) {
            return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        return static_cast<double>(ticks(now) - ticks(creation)) / 10'000.0;
    }
#endif
    static const auto first = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - first).count();
}

void PlayerApp::MarkBoot(const std::string_view step) {
    if (m_bootTimelineDone) return;
    m_bootTimeline.push_back({std::string(step), MillisecondsSinceProcessStart()});
}

void PlayerApp::FinishBootTimeline() {
    if (m_bootTimelineDone || m_appState == AppState::BootSplash) return;
    // The frame before this one was the first to show the game.
    if (++m_bootContentFrames < 2) return;
    MarkBoot("firstFrame");
    m_bootTimelineDone = true;
    // A reload counts from the request that asked for it.
    const double base = m_dev && m_dev->reload ? m_dev->reloadRequestedMs : 0.0;
    nlohmann::json timeline = nlohmann::json::array();
    std::string line;
    double previous = base;
    for (const auto& mark : m_bootTimeline) {
        const double ms = mark.ms - base;
        timeline.push_back({{"step", mark.step}, {"ms", std::lround(ms * 10.0) / 10.0}});
        line += std::format(" {}={:.0f}(+{:.0f})", mark.step, ms, mark.ms - previous);
        previous = mark.ms;
    }
    PX_LOG_INFO("Player {} timeline ms since {}:{}", base > 0 ? "reload" : "boot",
                base > 0 ? "the reload request" : "process start", line);
    std::string path;
    nlohmann::json result = {{"title", true}};
    if (m_storyStartOutcome) {
        std::tie(path, result) = std::move(*m_storyStartOutcome);
        m_storyStartOutcome.reset();
    }
    result["timeline"] = std::move(timeline);
    if (m_dev && m_dev->reload) {
        m_dev->Reply(*m_dev->reload, std::move(result));
        m_dev->reload.reset();
        return;
    }
    if (path.empty()) return;
    const auto target = px::PathFromUtf8(path);
    auto partial = target;
    partial += ".partial";
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        out << result.dump();
    }
    std::error_code error;
    std::filesystem::rename(partial, target, error);
    if (error) PX_LOG_WARN("Story start outcome was not written: {}", error.message());
}

PlayerApp::PlayerApp(std::unique_ptr<Runtime> warmRuntime, DevSession* devSession)
    : m_runtimeAdopted(warmRuntime != nullptr),
      m_ownedRuntime(warmRuntime ? std::move(warmRuntime) : std::make_unique<Runtime>()),
      m_runtime(*m_ownedRuntime),
      m_dev(devSession) {}

PlayerApp::~PlayerApp() = default;

bool ShowWindowed(SDL_Window* window, int width, int height) {
    width = std::max(320, width);
    height = std::max(180, height);
    SDL_Rect usable{};
    if (const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        display != 0 && SDL_GetDisplayUsableBounds(display, &usable) &&
        usable.w > 0 && usable.h > 0) {
        const double scale = std::min({1.0, usable.w * 0.9 / width, usable.h * 0.9 / height});
        width = static_cast<int>(width * scale);
        height = static_cast<int>(height * scale);
    }
    SDL_RestoreWindow(window);
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    return SDL_SyncWindow(window);
}

namespace {
// Package files come from APK assets on Android, so read through the package
// FileSource rather than std::ifstream.
std::optional<std::string> ReadBoundedTextFile(const std::string& path,
                                               const std::uintmax_t limit) {
    auto text = io::ReadTextFile(*io::PackageFileSource(), path, limit);
    if (!text || text->empty()) return std::nullopt;
    return text;
}

std::string Shortened(std::string text, const std::size_t limit) {
    if (text.size() <= limit) return text;
    std::size_t cut = limit;
    // Never split a UTF-8 sequence.
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0u) == 0x80u) --cut;
    text.resize(cut);
    return text + "...";
}
}  // namespace


PlayerApp::Boot PlayerApp::LoadBootConfig(const bool allowOverlay,
                                         const bool allowOptionalPack) {
    Boot boot;
    boot.config.title = "PrismatiX Player";
    boot.config.mountDirs.clear();
    const auto text = ReadBoundedTextFile("Package/manifest.json", 4 * 1024 * 1024);
    if (!text) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5002",
                                    .category = "Player.Boot",
                                    .message = "Package/manifest.json is missing or unreadable"});
        return boot;
    }
    const auto parsed = sdk::detail::ParsePackageManifest(*text);
    if (!parsed.Valid()) {
        for (const auto& diagnostic : parsed.diagnostics) {
            diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                        .code = diagnostic.code,
                                        .category = "Player.Boot",
                                        .message = diagnostic.message});
        }
        return boot;
    }
    auto effectivePackage = parsed.manifest;
    std::string savePackageFingerprint = parsed.manifest.packageFingerprint;
    if (allowOverlay) {
        std::string enabledOptionalId;
        const auto userData = progress::ResolvePackagedUserDataDirectory(
            parsed.manifest.gameId);
        if (userData && allowOptionalPack) {
            const auto selected = progress::ReadEnabledOptionalPackId(
                userData.Value());
            if (selected) enabledOptionalId = selected.Value();
            else
                for (auto diagnostic : selected.Diagnostics()) {
                    diagnostic.severity = diag::Severity::Warning;
                    diag::Emit(std::move(diagnostic));
                }
        }
        const auto chain = io::ResolveSignedPackageOverlayChain(
            std::filesystem::current_path(),
            std::filesystem::path("Package/updates"), enabledOptionalId);
        if (!chain.valid) {
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Warning,
                .code = "PXPLAYER5014",
                .category = "Player.Boot",
                .message = "Single-file update was rejected; starting the base package",
                .details = chain.error});
        } else {
            if (!chain.mounts.empty()) {
                const auto target = sdk::detail::ParsePackageManifest(
                    chain.targetManifestJson);
                if (target.Valid()) {
                    effectivePackage = target.manifest;
                    savePackageFingerprint = chain.mainPackageFingerprint;
                    boot.compatibleSaveFingerprints =
                        chain.compatibleSaveFingerprints;
                    boot.compatibleSaveFingerprints.insert(
                        boot.compatibleSaveFingerprints.end(),
                        chain.mainCompatibleSaveFingerprints.begin(),
                        chain.mainCompatibleSaveFingerprints.end());
                    boot.legacyPersistenceSecrets.insert(
                        boot.legacyPersistenceSecrets.end(),
                        chain.mainLegacyPersistenceSecrets.begin(),
                        chain.mainLegacyPersistenceSecrets.end());
                    for (const auto& mount : chain.mounts)
                        boot.config.overlays.push_back(
                            {PathToUtf8(mount.path), mount.tombstones});
                    boot.overlayApplied = true;
                    if (!chain.optionalPackId.empty())
                        PX_LOG_INFO("Player optional pack enabled id={}",
                                    chain.optionalPackId);
                    boot.optionalPackApplied = !chain.optionalPackId.empty();
                }
            }
            if (!chain.ignoredFiles.empty()) {
                std::string ignored;
                for (const auto& name : chain.ignoredFiles) {
                    if (!ignored.empty()) ignored += ", ";
                    ignored += name;
                }
                diag::Emit(diag::Diagnostic{
                    .severity = diag::Severity::Warning,
                    .code = "PXPLAYER5014",
                    .category = "Player.Boot",
                    .message = "Single-file update was rejected or did not apply",
                    .details = ignored});
            }
        }
    }
    const auto& package = effectivePackage;
    boot.packaged = true;
    boot.development = package.looseContent;
    boot.config.title = package.title;
    boot.gameId = package.gameId;
    boot.packageFingerprint = package.packageFingerprint;
    if (!savePackageFingerprint.empty())
        boot.packageFingerprint = savePackageFingerprint;
    boot.compatibleSaveFingerprints.insert(
        boot.compatibleSaveFingerprints.end(),
        parsed.manifest.compatibleSaveFingerprints.begin(),
        parsed.manifest.compatibleSaveFingerprints.end());
    std::ranges::sort(boot.compatibleSaveFingerprints);
    boot.compatibleSaveFingerprints.erase(
        std::unique(boot.compatibleSaveFingerprints.begin(),
                    boot.compatibleSaveFingerprints.end()),
        boot.compatibleSaveFingerprints.end());
    std::erase(boot.compatibleSaveFingerprints, boot.packageFingerprint);
    boot.contentVersion = package.contentVersion;
    boot.saveVersion = package.saveVersion;
    for (const auto& migration : package.saveMigrations) {
        boot.saveMigrations.push_back(
            {migration.id, migration.fromContentVersion,
             migration.fromSaveVersion, migration.toContentVersion,
             migration.toSaveVersion, migration.asset});
    }
    boot.extensions = package.extensions;
    boot.graphicsTier = package.graphicsTier;
    boot.config.graphicsTier = package.graphicsTier;
    for (const auto& effect : package.customEffects) {
        graphics::CustomEffectDescriptor descriptor;
        descriptor.id = effect.id;
        descriptor.schemaRevision = effect.schemaRevision;
        descriptor.targetLayer = effect.targetLayer;
        descriptor.samplerCount = effect.samplerCount;
        descriptor.uniformBufferCount = effect.uniformBufferCount;
        for (const auto& uniform : effect.uniforms)
            descriptor.uniforms.push_back(
                {uniform.name, uniform.type, uniform.slot,
                 uniform.defaultValue, uniform.minimum, uniform.maximum});
        for (const auto& artifact : effect.artifacts)
            descriptor.artifacts.push_back(
                {artifact.format, artifact.asset, artifact.fingerprint});
        boot.config.customEffects.push_back(std::move(descriptor));
    }
    for (const auto& archive : parsed.manifest.archives)
        boot.config.mountArchives.push_back(archive.file);
    // A development Play package's own generated files (compiled shaders).
    if (package.looseContent) {
        std::error_code contentError;
        if (std::filesystem::is_directory("Content", contentError))
            boot.config.mountDirs.emplace_back("Content");
    }
    boot.config.archiveKey = parsed.manifest.archiveKey;
    boot.config.width = boot.config.logicalWidth = package.width;
    boot.config.height = boot.config.logicalHeight = package.height;
    boot.startScript = package.startRuntimeIr;
    boot.sourceMap = package.sourceMap;
    boot.startRoute = package.startRoute;
    for (const auto& route : package.routes)
        boot.routeScenes.emplace(route.id, route.scene);
    if (package.persistenceKeyId.empty()) {
        boot.saveSecret = parsed.manifest.archiveKey.empty()
                              ? parsed.manifest.packageFingerprint
                              : parsed.manifest.archiveKey;
    } else {
        boot.persistenceDataId = package.persistenceDataId;
        boot.persistenceKeyId = package.persistenceKeyId;
        for (const auto& reader : parsed.manifest.legacyPersistenceReaders)
            boot.legacyPersistenceSecrets.push_back(reader.secret);
        std::ranges::sort(boot.legacyPersistenceSecrets);
        boot.legacyPersistenceSecrets.erase(
            std::unique(boot.legacyPersistenceSecrets.begin(),
                        boot.legacyPersistenceSecrets.end()),
            boot.legacyPersistenceSecrets.end());
    }
#if !defined(PRISMATIX_WEB_PLAYER)
    // `prismatix run --dev` packs only what it compiled and lists the project
    // folder here: media the package lacks is read from it in place. The
    // folder comes after every archive, so it cannot replace packaged content.
    if (const char* fallback = SDL_getenv("PRISMATIX_CONTENT_FALLBACK"); fallback && *fallback) {
#if defined(_WIN32)
        constexpr char separator = ';';
#else
        constexpr char separator = ':';
#endif
        std::string_view list = fallback;
        while (!list.empty()) {
            const auto end = list.find(separator);
            const auto item = list.substr(0, end);
            if (!item.empty()) boot.config.fallbackDirs.emplace_back(item);
            if (end == std::string_view::npos) break;
            list.remove_prefix(end + 1);
        }
        PX_LOG_INFO("Development run: {} fallback content folder(s)", boot.config.fallbackDirs.size());
    }
#endif
    // A loose package has no archives: without the folders `prismatix run`
    // names, it has no game to show.
    if (package.looseContent && boot.config.fallbackDirs.empty()) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Fatal,
            .code = "PXPLAYER5032",
            .category = "Player.Boot",
            .message =
                "This is a development Play package without its content; start it with prismatix run --dev (or Play in the Studio)",
            .details =
                "A looseContent package reads the compiled game and its media from the folders listed in PRISMATIX_CONTENT_FALLBACK. Use prismatix pack for a package that runs on its own."});
        return boot;
    }
    boot.valid = true;
    PX_LOG_INFO("Packaged build: mounting {} content group(s), signed overlay={} count={}",
                boot.config.mountArchives.size(), boot.overlayApplied,
                boot.config.overlays.size());
    return boot;
}

void PlayerApp::FailBoot(const std::size_t firstDiagnostic) {
    // The cause is the last error the boot reported: what made Init stop.
    const auto diagnostics = diag::Global().Snapshot();
    std::optional<diag::Diagnostic> cause;
    for (std::size_t index = firstDiagnostic; index < diagnostics.size(); ++index)
        if (diagnostics[index].BlocksBuild()) cause = diagnostics[index];
    diag::Emit(diag::Diagnostic{
        .severity = diag::Severity::Fatal,
        .code = "PXPLAYER5031",
        .category = "Player.Boot",
        .message = "The game could not start",
        .details = cause ? diag::Describe(*cause)
                         : std::string("the Player log names the step that failed")});
    Logger::Flush();
    // Nothing of a partial boot may outlive this call: no event reaches the
    // extensions and nothing is persisted, since settings and profile may
    // not even have been read.
    ReleaseSubsystems();
    if (kQaHooks || !m_bootFailureDialog) return;
    const std::string title = m_boot.config.title.empty() ? std::string("PrismatiX Player")
                                                          : m_boot.config.title;
    std::string text = title + " could not start.\n\n";
    if (cause) {
        text += cause->message;
        if (!cause->details.empty()) text += ":\n" + Shortened(cause->details, 600);
        text += "\n\n(" + cause->code + ")\n\n";
    }
    std::error_code ignored;
    auto log = std::filesystem::absolute(Logger::CurrentLogPath(), ignored);
    log.make_preferred();
    if (!log.empty()) text += "Details are in the log:\n" + PathToUtf8(log);
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, (title + " could not start").c_str(),
                                  text.c_str(), nullptr))
        PX_LOG_WARN("Boot failure dialog could not be shown: {}", SDL_GetError());
}

int PlayerApp::Run(int argc, char* argv[]) {
    WatchOwnerProcess();
    const std::size_t firstBootDiagnostic = diag::Global().Snapshot().size();
    bool booted = false;
    try {
        booted = Init(argc, argv);
    } catch (const std::exception& error) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5008",
                                    .category = "Player.Boot",
                                    .message = "Boot stopped on an unexpected error",
                                    .details = error.what()});
    } catch (...) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Fatal,
                                    .code = "PXPLAYER5008",
                                    .category = "Player.Boot",
                                    .message = "Boot stopped on an unexpected error"});
    }
    if (!booted) {
        // A reload that could not start the game answers with the cause; the
        // Player then exits and the CLI starts a new one.
        if (m_dev && m_dev->reload) {
            std::string cause = "the Player log names the step that failed";
            const auto diagnostics = diag::Global().Snapshot();
            for (std::size_t index = firstBootDiagnostic; index < diagnostics.size(); ++index)
                if (diagnostics[index].BlocksBuild()) cause = diag::Describe(diagnostics[index]);
            m_dev->Fail(*m_dev->reload, "PXPLAYER5044", "The game could not start again: " + cause);
            m_dev->reload.reset();
        }
        FailBoot(firstBootDiagnostic);
        return 1;
    }
    MainLoop();
    if (m_reloadRequested) {
        ReleaseForReload();
        return 0;
    }
    Shutdown();
    return 0;
}

void PlayerApp::Shutdown() {
    if (m_routePreloadHold) m_runtime.Renderer().EndPresentationHold();
    if (m_scriptHost) m_scriptHost->Emit("engine.shutdown");
    if (!m_settings.fullscreen) {
        int w = 0, h = 0;
        SDL_GetWindowSize(m_runtime.GetWindow().Handle(), &w, &h);
        if (w >= 320 && h >= 180) {
            m_settings.windowWidth = w;
            m_settings.windowHeight = h;
        }
    }
    SaveSettingsIfWritable();
    SaveProfileIfWritable();
    ReleaseSubsystems();
}

void PlayerApp::ReleaseForReload() {
    if (m_routePreloadHold) m_runtime.Renderer().EndPresentationHold();
    if (m_scriptHost) m_scriptHost->Emit("engine.shutdown");
    // The next game keeps the window as it is now.
    if (!m_settings.fullscreen) {
        int w = 0, h = 0;
        SDL_GetWindowSize(m_runtime.GetWindow().Handle(), &w, &h);
        if (w >= 320 && h >= 180) {
            m_settings.windowWidth = w;
            m_settings.windowHeight = h;
        }
    }
    SaveSettingsIfWritable();
    SaveProfileIfWritable();
    if (m_sdlTextInputActive) SDL_StopTextInput(m_runtime.GetWindow().Handle());
    SDL_ShowCursor();
    // Nothing the runtime keeps may call back into this game.
    m_runtime.SetFrameActivityProvider({});
    m_runtime.SetLifecyclePersistHandler({});
    m_runtime.OnNextComposedFrame({});
    m_runtime.Audio().StopBGM(0);
    m_runtime.Audio().StopVoice();
    m_runtime.Audio().StopSE(0);
    m_runtime.Audio().StopAmbience(0);

    ReleaseSubsystems(/*keepRuntime=*/true);
}

void PlayerApp::ReleaseSubsystems(const bool keepRuntime) {
    // Subsystems referencing the runtime must go before Runtime::Shutdown.
    // Every step tolerates a boot that stopped part way.
    m_scriptHost.reset();
    m_splash.reset();
    HarvestBackgroundSave(true);
    // The video player owns an SDL audio stream and textures; it must close
    // before Runtime::Shutdown quits SDL.
    m_video.reset();
    if (m_runtimePreload.valid()) m_runtimePreload.wait();
    m_session.reset();
    if (!keepRuntime) m_runtime.Shutdown();
}

}  // namespace px::player
