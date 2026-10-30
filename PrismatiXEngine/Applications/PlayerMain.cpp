#include "Applications/Player/PlayerApp.h"

#include "Engine/Diagnostics/FrameProfiler.h"

#include "Engine/IO/FileSource.h"
#include "Engine/Support/Logger.h"
#include "Engine/Progression/Persist.h"
#include "Engine/Progression/UserDataLocation.h"
#include "Engine/Package/PackageManifest.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL_main.h>
#include <SDL3/SDL_filesystem.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <string>
#include <fstream>
#include <iostream>
#include <optional>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
// On desktop the package sits next to the executable. On Android
// SDL_GetBasePath() is "./" and the package is in the APK's assets, which the
// package FileSource opens by relative path.
std::string PackageManifestPath(const std::filesystem::path& root) {
#if defined(__ANDROID__)
    (void)root;
    return "Package/manifest.json";
#else
    return px::PathToUtf8(root / "Package/manifest.json");
#endif
}

// The directory holding Package/manifest.json: the executable's own
// directory (flat; on macOS SDL_GetBasePath() is already the .app's
// Contents/Resources), or the engine folder the Packager recorded in the
// executable's PRISMATIX_LAYOUT resource (Windows "bundled" layout, where the
// runtime DLLs load from the same folder as a private assembly).
std::filesystem::path PackageDataRoot(const std::filesystem::path& base) {
#ifdef _WIN32
    if (HRSRC found = FindResourceW(nullptr, L"PRISMATIX_LAYOUT", MAKEINTRESOURCEW(10))) {
        const DWORD size = SizeofResource(nullptr, found);
        HGLOBAL loaded = LoadResource(nullptr, found);
        const auto* data = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
        if (data && size > 0 && size < 4096) {
            const auto layout = nlohmann::json::parse(std::string_view(data, size), nullptr, false);
            const auto folder = layout.is_object() && layout.value("format", "") == "PrismatiXLayout"
                ? layout.value("dataDirectory", "") : std::string{};
            const bool portable = !folder.empty() && folder.size() <= 64 && folder.front() != '.' &&
                std::ranges::all_of(folder, [](const unsigned char c) {
                    return std::isalnum(c) != 0 || c == '.' || c == '_' || c == '-';
                });
            if (portable) return base / px::PathFromUtf8(folder);
        }
    }
#endif
    return base;
}

// Whether the adjacent package is a development Play package (looseContent),
// the only kind that may open a development session (DevSession.h).
bool PackagedForDevelopment(const std::filesystem::path& root) {
    const auto text = px::io::ReadTextFile(*px::io::PackageFileSource(),
                                           PackageManifestPath(root),
                                           4u * 1024u * 1024u);
    if (!text || text->empty()) return false;
    const auto parsed = px::sdk::detail::ParsePackageManifest(*text);
    return parsed.Valid() && parsed.manifest.looseContent;
}

std::optional<std::string> PackagedGameId(const std::filesystem::path& root) {
    const auto text = px::io::ReadTextFile(*px::io::PackageFileSource(),
                                           PackageManifestPath(root),
                                           4u * 1024u * 1024u);
    if (!text || text->empty()) return std::nullopt;
    const auto parsed = px::sdk::detail::ParsePackageManifest(*text);
    if (!parsed.Valid()) return std::nullopt;
    return parsed.manifest.gameId;
}

// Keep this translation unit coupled to PlayerApp's complete class layout;
// localized MSVC /showIncludes output cannot currently drive Ninja header
// dependencies reliably on every host. Recompile this TU whenever PlayerApp's
// state layout changes.
int InspectSave(int argc, char* argv[]) {
    // Diagnostics are collected below on stderr; never initialize a file logger
    // or send the default spdlog console sink into the machine JSON channel.
    spdlog::set_level(spdlog::level::off);
    try {
        if (argc < 3) throw std::invalid_argument("--inspect-save requires a path");
        std::string packagePath, secret;
        bool json = false, secretProvided = false;
        for (int index = 3; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "--json") json = true;
            else if ((argument == "--package" || argument == "--secret") && index + 1 < argc) {
                (argument == "--package" ? packagePath : secret) = argv[++index];
                if (argument == "--secret") secretProvided = true;
            } else throw std::invalid_argument("Unknown or incomplete inspect-save option: " + argument);
        }
        std::optional<px::crypto::Key> key;
        std::vector<px::crypto::Key> fallback;
        if (!packagePath.empty()) {
            const std::filesystem::path path(std::u8string(packagePath.begin(), packagePath.end()));
            std::error_code error;
            const auto size = std::filesystem::file_size(path, error);
            if (error || size > 4u * 1024u * 1024u)
                throw std::invalid_argument("Package manifest is unreadable or exceeds 4 MiB");
            std::ifstream input(path, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(input), {}};
            const auto package = px::sdk::detail::ParsePackageManifest(text);
            if (!package.Valid()) throw std::invalid_argument("Package manifest is invalid");
            px::progress::PersistenceIdentity identity{
                .keyId = package.manifest.persistenceKeyId,
                .dataId = package.manifest.persistenceDataId,
                .legacySecret = package.manifest.archiveKey.empty()
                    ? package.manifest.packageFingerprint : package.manifest.archiveKey};
            if (!identity.keyId.empty()) identity.legacySecret.clear();
            for (const auto& reader : package.manifest.legacyPersistenceReaders)
                identity.legacyReaderSecrets.push_back(reader.secret);
            auto keys = px::progress::SelectPersistenceKeys(identity);
            if (!keys) throw std::invalid_argument("Package manifest names no persistence key");
            key = keys->primary;
            fallback = std::move(keys->fallbacks);
        } else if (secretProvided) key = px::progress::DeriveLegacyPersistenceKey(secret);
        const std::string saveArgument = argv[2];
        const std::filesystem::path savePath(std::u8string(saveArgument.begin(), saveArgument.end()));
        auto loaded = px::progress::LoadJsonPathWithFallback(savePath, key ? &*key : nullptr, fallback);
        if (!loaded.Loaded()) throw std::invalid_argument("Save cannot be read with the selected persistence key");
        const auto snapshot = px::progress::ParseSaveEnvelope(loaded.value->dump(), argv[2]);
        if (!snapshot) throw std::invalid_argument("Save envelope validation failed");
        const px::progress::Json metadata{
            {"format", "PrismatiXSave"}, {"schemaRevision", 1},
            {"engineVersion", snapshot->engineVersion}, {"gameId", snapshot->gameId},
            {"packageFingerprint", snapshot->packageFingerprint},
            {"contentVersion", snapshot->contentVersion}, {"saveVersion", snapshot->saveVersion},
            {"anchor", loaded.value->at("anchor")}, {"timestamp", snapshot->timestamp},
            {"playtimeMs", snapshot->playtimeMs}, {"chapter", snapshot->chapter}};
        std::cout << (json ? loaded.value->dump() : metadata.dump()) << '\n';
        return 0;
    } catch (const std::exception& error) {
        for (const auto& diagnostic : px::diag::Global().Snapshot())
            std::cerr << px::diag::Describe(diagnostic) << '\n';
        std::cerr << "PXPLAYER-INSPECT-SAVE: " << error.what() << '\n';
        return 1;
    }
}

int SetOptionalPack(int argc, char* argv[]) {
    if (argc != 4 ||
        (std::string_view(argv[3]) != "on" &&
         std::string_view(argv[3]) != "off")) {
        std::cerr << "Usage: PrismatiXPlayer --optional-pack <id> on|off\n";
        return 1;
    }
    const char* base = SDL_GetBasePath();
    if (!base) return 1;
    const auto packageRoot = PackageDataRoot(px::PathFromUtf8(base));
    const auto gameId = PackagedGameId(packageRoot);
    if (!gameId) {
        std::cerr << "Optional packs require an adjacent packaged game\n";
        return 1;
    }
    const auto userData =
        px::progress::ResolvePackagedUserDataDirectory(*gameId);
    if (!userData) {
        for (const auto& diagnostic : userData.Diagnostics())
            std::cerr << diagnostic.code << ": " << diagnostic.message << '\n';
        return 1;
    }
    const auto id = std::string_view(argv[2]);
    if (id.empty() || id.size() > 64 ||
        !std::ranges::all_of(id, [](const unsigned char c) {
            return (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '-';
        })) {
        std::cerr << "Optional pack ID must be lowercase letters, digits, or hyphens\n";
        return 1;
    }
    if (std::string_view(argv[3]) == "off") {
        const auto current = px::progress::ReadEnabledOptionalPackId(
            userData.Value());
        if (current && current.Value() != id) return 0;
    }
    const auto written = px::progress::WriteEnabledOptionalPackId(
        userData.Value(), std::string_view(argv[3]) == "on" ? id
                                                              : std::string_view{});
    if (!written) {
        for (const auto& diagnostic : written.Diagnostics())
            std::cerr << diagnostic.code << ": " << diagnostic.message << '\n';
        return 1;
    }
    std::cout << "Optional pack preference saved; restart Player to apply it\n";
    return 0;
}

#ifdef _WIN32
// The shipped Player is a GUI (WIN32 subsystem) application, so a
// double-clicked game opens no console window. Its log always goes to the log
// file. Launched from a terminal, it attaches to that console so diagnostics
// and `--inspect-save` output stay visible; `--console` opens a console of its
// own when there is none to attach to. Redirected output (pipes, files: the
// CLI, tests, CI) is left untouched, as is the console of a console build
// (PrismatiXPlayerQA).
void ConnectConsole(const bool requested) {
    if (GetConsoleWindow() != nullptr) return;
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output != nullptr && output != INVALID_HANDLE_VALUE && GetFileType(output) != FILE_TYPE_UNKNOWN)
        return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS) && !(requested && AllocConsole())) return;
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
    freopen_s(&stream, "CONIN$", "r", stdin);
    SetStdHandle(STD_OUTPUT_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stdout))));
    SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr))));
    SetStdHandle(STD_INPUT_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stdin))));
    std::ios::sync_with_stdio(true);
    std::cout.clear();
    std::cerr.clear();
    std::cin.clear();
}
#endif

// A double-clicked game that cannot start must say so in a message box; the
// shipped Player has no console. Tools read its log and output instead and
// must never wait on a modal dialog: `prismatix run`
// (PRISMATIX_EXIT_WITH_PROCESS), output redirected to a pipe or file (the
// CLI, tests, CI) and PRISMATIX_NO_ERROR_DIALOG=1.
bool BootFailureDialogWanted() {
    for (const char* name : {"PRISMATIX_EXIT_WITH_PROCESS", "PRISMATIX_NO_ERROR_DIALOG"})
        if (const char* value = SDL_getenv(name); value && *value) return false;
#ifdef _WIN32
    const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    if (output != nullptr && output != INVALID_HANDLE_VALUE) {
        const DWORD type = GetFileType(output);
        if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) return false;
    }
#elif !defined(__ANDROID__)
    // A tool that reads the output holds a pipe (a FIFO, or the socket pair
    // Node.js and other libuv hosts use for a child's output) or a file.
    struct stat output{};
    if (fstat(STDERR_FILENO, &output) == 0 &&
        (S_ISFIFO(output.st_mode) || S_ISSOCK(output.st_mode) || S_ISREG(output.st_mode)))
        return false;
#endif
    return true;
}
}

int main(int argc, char* argv[]) {
    // `--console` is a Player option, never a script path: remove it before
    // the remaining arguments are interpreted.
    std::vector<char*> arguments(argv, argv + argc);
    const auto console = std::ranges::find_if(arguments, [](const char* argument) {
        return argument != nullptr && std::string_view(argument) == "--console";
    });
    const bool consoleRequested = console != arguments.end();
    if (consoleRequested) arguments.erase(console);
    // `--profile-trace <file>` writes a Chrome/Perfetto trace of every frame
    // (docs/shipping.md, Profiling). The path is made absolute now: a
    // packaged Player changes into its package directory below.
    std::string profileTrace;
    const auto trace = std::ranges::find_if(arguments, [](const char* argument) {
        return argument != nullptr && std::string_view(argument) == "--profile-trace";
    });
    if (trace != arguments.end()) {
        if (trace + 1 != arguments.end() && *(trace + 1) != nullptr) {
            std::error_code ignored;
            profileTrace = px::PathToUtf8(
                std::filesystem::absolute(px::PathFromUtf8(*(trace + 1)), ignored));
            arguments.erase(trace, trace + 2);
        } else {
            std::fprintf(stderr, "--profile-trace needs a file name\n");
            arguments.erase(trace);
        }
    }
    argc = static_cast<int>(arguments.size());
    arguments.push_back(nullptr);
    argv = arguments.data();
#ifdef _WIN32
    ConnectConsole(consoleRequested);
#else
    (void)consoleRequested;
#endif
    if (argc > 1 && std::string_view(argv[1]) == "--inspect-save") return InspectSave(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "--optional-pack")
        return SetOptionalPack(argc, argv);
    // The package owns only immutable game content. A shortcut's working
    // directory never chooses persistence, which lives in per-user storage.
    // Keep the existing cwd-based developer launch when no adjacent package
    // exists; script arguments retain their original virtual asset paths.
    std::filesystem::path logDirectory = "logs";
    bool developmentPackage = false;
    if (const char* base = SDL_GetBasePath()) {
        const std::filesystem::path packageRoot = PackageDataRoot(std::filesystem::path(
            std::u8string(base, base + std::char_traits<char>::length(base))));
        std::error_code error;
        if (px::io::PackageFileSource()->IsFile(PackageManifestPath(packageRoot))) {
#if !defined(__ANDROID__)
            std::filesystem::current_path(packageRoot, error);
#endif
            if (error) {
                std::fprintf(stderr, "PXPLAYER5003: Cannot enter packaged game directory: %s\n",
                             error.message().c_str());
                return 1;
            }
            const auto userData = px::progress::ResolvePackagedUserDataDirectory(
                PackagedGameId(packageRoot).value_or("invalid-package"));
            if (!userData) {
                for (const auto& diagnostic : userData.Diagnostics())
                    std::fprintf(stderr, "%s: %s (%s)\n",
                                 diagnostic.code.c_str(),
                                 diagnostic.message.c_str(),
                                 diagnostic.details.c_str());
                return 1;
            }
            logDirectory = userData.Value() / "logs";
            developmentPackage = PackagedForDevelopment(packageRoot);
        }
    }
    if (!Logger::Initialize("PrismatiXPlayer", logDirectory)) return 1;
    if (!profileTrace.empty()) (void)px::diag::FrameProfiler::Instance().StartTrace(profileTrace);
    int result = 1;
    {
        // `prismatix run --dev` may reload the game in this process: each
        // reload is a new PlayerApp in the window, graphics device and audio
        // of the last (DevSession.h).
        const auto devSession = px::player::DevSession::StartFromEnvironment(developmentPackage);
        std::unique_ptr<px::Runtime> warmRuntime;
        for (;;) {
            // The Player is destroyed inside the logger's lifetime: after a
            // failed boot its members still release the runtime, and that
            // teardown logs.
            px::player::PlayerApp app(std::move(warmRuntime), devSession.get());
            app.SetBootFailureDialog(BootFailureDialogWanted());
            result = app.Run(argc, argv);
            if (!app.ReloadRequested()) break;
            warmRuntime = app.TakeRuntime();
        }
    }
    px::diag::FrameProfiler::Instance().FinishTrace();
    Logger::Shutdown();
    return result;
}
