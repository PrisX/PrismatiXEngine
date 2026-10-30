// Package branding: the per-platform distribution layouts (Windows engine
// folder, macOS app bundle, Linux lib/ folder) a packed Player is moved into.
#include "Engine/SDK/PackageBranding.h"

#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

namespace px::sdk::branding {

namespace {

std::optional<Bytes> ReadFileBytes(const std::filesystem::path& path, const std::uintmax_t limit) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > limit) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    Bytes bytes(static_cast<std::size_t>(size));
    if (size > 0) input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!input) return std::nullopt;
    return bytes;
}

bool WriteFileBytes(const std::filesystem::path& path, const std::string_view bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(output);
}

std::string Lowercase(std::string value) {
    std::ranges::transform(value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool IsLibrary(const std::string& name, const LayoutPlatform platform) {
    const std::string lower = Lowercase(name);
    switch (platform) {
        case LayoutPlatform::Windows: return lower.ends_with(".dll");
        case LayoutPlatform::MacOS: return lower.ends_with(".dylib");
        case LayoutPlatform::Linux: return lower.ends_with(".so") || lower.find(".so.") != std::string::npos;
        default: return false;
    }
}

std::string Stem(const std::string& file) {
    const auto dot = file.rfind('.');
    return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

// The icon as RGBA for platforms that need raster sizes (macOS, Linux).
std::optional<RgbaImage> IconImage(const std::filesystem::path& icon, std::string& error) {
    const auto bytes = ReadFileBytes(icon, 4u * 1024u * 1024u);
    if (!bytes) {
        error = "icon could not be read";
        return std::nullopt;
    }
    return Lowercase(px::PathToUtf8(icon.extension())) == ".png" ? DecodePng(*bytes, error) : DecodeIcoLargest(*bytes, error);
}

// Moves every entry of `staging` except `keep` into `target` (same volume).
bool MoveEntries(const std::filesystem::path& staging, const std::filesystem::path& target,
                 const std::vector<std::filesystem::path>& keep, std::string& error) {
    std::error_code code;
    std::filesystem::create_directories(target, code);
    if (code) {
        error = "layout folder could not be created: " + code.message();
        return false;
    }
    std::vector<std::filesystem::path> entries;
    for (std::filesystem::directory_iterator iterator(staging, code);
         !code && iterator != std::filesystem::directory_iterator(); iterator.increment(code)) {
        const auto path = iterator->path();
        if (path == target || std::ranges::find(keep, path) != keep.end()) continue;
        entries.push_back(path);
    }
    if (code) {
        error = "staged distribution could not be listed: " + code.message();
        return false;
    }
    for (const auto& path : entries) {
        std::filesystem::rename(path, target / path.filename(), code);
        if (code) {
            error = "staged file could not be moved into the layout: " + code.message();
            return false;
        }
    }
    return true;
}

void MarkExecutable(const std::filesystem::path& path) {
    std::error_code ignored;
    std::filesystem::permissions(path,
        std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
            std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
            std::filesystem::perms::others_exec,
        std::filesystem::perm_options::replace, ignored);
}

bool ApplyWindowsLayout(const std::filesystem::path& staging, const LayoutRequest& request,
                        LayoutOutcome& outcome, std::string& error) {
    const auto player = staging / px::PathFromUtf8(request.playerFile);
    const auto executable = ReadFileBytes(player, 1024ull * 1024ull * 1024ull);
    const auto architecture = executable ? PeArchitecture(*executable) : std::nullopt;
    if (!architecture) {
        // Fixtures and script stand-ins are not PE images; a real branded
        // or bundled distribution needs one.
        if (!request.icon.empty() || !request.engineFolder.empty()) {
            error = "the Player is not a PE executable of a known architecture";
            return false;
        }
        outcome.notes.push_back("The Player is not a PE executable; version information skipped");
        outcome.player = player;
        return true;
    }
    WindowsResources resources;
    if (!request.icon.empty()) {
        if (Lowercase(px::PathToUtf8(request.icon.extension())) == ".png") {
            const auto bytes = ReadFileBytes(request.icon, 4u * 1024u * 1024u);
            std::string decodeError;
            const auto image = bytes ? DecodePng(*bytes, decodeError) : std::nullopt;
            if (!image) {
                error = "icon " + (bytes ? decodeError : std::string("could not be read"));
                return false;
            }
            resources.ico = BuildIco(*image, error);
            if (resources.ico.empty()) return false;
        } else {
            const auto bytes = ReadFileBytes(request.icon, 4u * 1024u * 1024u);
            if (!bytes) {
                error = "icon could not be read";
                return false;
            }
            resources.ico = *bytes;
        }
    }
    resources.version = BuildVersionResource({
        .productName = request.displayName,
        .fileDescription = request.displayName,
        .companyName = request.companyName,
        .legalCopyright = request.copyright,
        .productVersion = request.version,
        .originalFilename = request.playerFile,
        .internalName = Stem(request.playerFile)});
    if (!request.engineFolder.empty()) {
        resources.engineFolder = request.engineFolder;
        resources.architecture = *architecture;
        std::vector<std::string> libraries;
        std::error_code code;
        for (std::filesystem::directory_iterator iterator(staging, code);
             !code && iterator != std::filesystem::directory_iterator(); iterator.increment(code)) {
            const std::string name = px::PathToUtf8(iterator->path().filename());
            if (iterator->is_regular_file() && IsLibrary(name, LayoutPlatform::Windows)) libraries.push_back(name);
        }
        std::ranges::sort(libraries);
        const auto folder = staging / px::PathFromUtf8(request.engineFolder);
        if (!MoveEntries(staging, folder, {player}, error)) return false;
        if (!WriteFileBytes(folder / px::PathFromUtf8(request.engineFolder + ".manifest"),
                            AssemblyManifest(request.engineFolder, *architecture, libraries))) {
            error = "the engine folder's assembly manifest could not be written";
            return false;
        }
        outcome.notes.push_back("Runtime libraries and game data are in " + request.engineFolder + "/");
    }
    if (!WriteWindowsResources(player, resources, error)) return false;
    outcome.player = player;
    return true;
}

bool ApplyMacLayout(const std::filesystem::path& staging, const LayoutRequest& request,
                    LayoutOutcome& outcome, std::string& error) {
    const auto contents = staging / px::PathFromUtf8(request.appName + ".app") / "Contents";
    const auto macos = contents / "MacOS";
    const auto frameworks = contents / "Frameworks";
    const auto resourcesDirectory = contents / "Resources";
    const auto player = staging / px::PathFromUtf8(request.playerFile);
    std::error_code code;
    for (const auto& directory : {macos, frameworks, resourcesDirectory}) {
        std::filesystem::create_directories(directory, code);
        if (code) {
            error = "app bundle folder could not be created: " + code.message();
            return false;
        }
    }
    const auto bundleRoot = contents.parent_path();
    std::vector<std::filesystem::path> libraries;
    for (std::filesystem::directory_iterator iterator(staging, code);
         !code && iterator != std::filesystem::directory_iterator(); iterator.increment(code))
        if (iterator->is_regular_file() && IsLibrary(px::PathToUtf8(iterator->path().filename()), LayoutPlatform::MacOS))
            libraries.push_back(iterator->path());
    for (const auto& library : libraries) {
        std::filesystem::rename(library, frameworks / library.filename(), code);
        if (code) {
            error = "runtime library could not be moved into Frameworks: " + code.message();
            return false;
        }
    }
    const auto bundledPlayer = macos / px::PathFromUtf8(request.playerFile);
    std::filesystem::rename(player, bundledPlayer, code);
    if (code) {
        error = "the Player could not be moved into the app bundle: " + code.message();
        return false;
    }
    MarkExecutable(bundledPlayer);
    if (!MoveEntries(staging, resourcesDirectory, {bundleRoot}, error)) return false;
    std::string iconFile;
    if (!request.icon.empty()) {
        std::string iconError;
        const auto image = IconImage(request.icon, iconError);
        const Bytes icns = image ? BuildIcns(*image, iconError) : Bytes{};
        if (icns.empty()) {
            error = "icon could not be converted to .icns: " + iconError;
            return false;
        }
        iconFile = Stem(request.playerFile) + ".icns";
        if (!WriteFileBytes(resourcesDirectory / px::PathFromUtf8(iconFile),
                            std::string_view(reinterpret_cast<const char*>(icns.data()), icns.size()))) {
            error = "the .icns icon could not be written";
            return false;
        }
    }
    const auto executable = ReadFileBytes(bundledPlayer, 1024ull * 1024ull * 1024ull);
    const auto minimum = executable ? MachOMinimumSystemVersion(*executable) : std::nullopt;
    if (!minimum) outcome.notes.push_back("The Player has no macOS deployment target; LSMinimumSystemVersion is 11.0");
    const std::string plist = InfoPlist({
        .bundleName = request.displayName,
        .executable = request.playerFile,
        .identifier = request.bundleIdentifier,
        .version = request.version,
        .iconFile = iconFile,
        .minimumSystemVersion = minimum.value_or("11.0"),
        .copyright = request.copyright});
    if (!WriteFileBytes(contents / "Info.plist", plist) || !WriteFileBytes(contents / "PkgInfo", "APPL????")) {
        error = "Info.plist could not be written";
        return false;
    }
    std::filesystem::remove(frameworks, code);  // only when empty
    outcome.player = bundledPlayer;
    return true;
}

bool ApplyLinuxLayout(const std::filesystem::path& staging, const LayoutRequest& request,
                      LayoutOutcome& outcome, std::string& error) {
    const auto player = staging / px::PathFromUtf8(request.playerFile);
    std::error_code code;
    std::vector<std::filesystem::path> libraries;
    for (std::filesystem::directory_iterator iterator(staging, code);
         !code && iterator != std::filesystem::directory_iterator(); iterator.increment(code))
        if (iterator->is_regular_file() && IsLibrary(px::PathToUtf8(iterator->path().filename()), LayoutPlatform::Linux))
            libraries.push_back(iterator->path());
    if (!libraries.empty()) {
        std::filesystem::create_directories(staging / "lib", code);
        for (const auto& library : libraries) {
            if (!code) std::filesystem::rename(library, staging / "lib" / library.filename(), code);
        }
        if (code) {
            error = "runtime libraries could not be moved into lib/: " + code.message();
            return false;
        }
    }
    MarkExecutable(player);
    const std::string stem = Stem(request.playerFile);
    if (!request.icon.empty()) {
        std::string iconError;
        const auto image = IconImage(request.icon, iconError);
        if (!image) {
            error = "icon could not be read for the Linux icon theme: " + iconError;
            return false;
        }
        for (const int size : kLinuxIconSizes) {
            const auto directory = staging / "icons/hicolor" /
                (std::to_string(size) + "x" + std::to_string(size)) / "apps";
            std::filesystem::create_directories(directory, code);
            const Bytes png = code ? Bytes{} : EncodePng(ResizeSquare(*image, size), iconError);
            if (png.empty() ||
                !WriteFileBytes(directory / px::PathFromUtf8(stem + ".png"),
                                std::string_view(reinterpret_cast<const char*>(png.data()), png.size()))) {
                error = "Linux icon could not be written: " + iconError;
                return false;
            }
        }
    }
    if (!WriteFileBytes(staging / px::PathFromUtf8(stem + ".desktop"),
                        DesktopEntry({.name = request.displayName, .executable = request.playerFile,
                                      .icon = request.icon.empty() ? std::string{} : stem}))) {
        error = "the .desktop entry could not be written";
        return false;
    }
    outcome.player = player;
    return true;
}

}  // namespace

std::filesystem::path LaidOutPlayer(const LayoutRequest& request) {
    const auto file = px::PathFromUtf8(request.playerFile);
    if (request.platform == LayoutPlatform::MacOS && request.platformLayout)
        return px::PathFromUtf8(request.appName + ".app") / "Contents" / "MacOS" / file;
    return file;
}

bool ApplyLayout(const std::filesystem::path& staging, const LayoutRequest& request, LayoutOutcome& outcome,
                 std::string& error) {
    if (request.platform != LayoutPlatform::Windows && !request.engineFolder.empty())
        outcome.notes.push_back("layout \"bundled\" applies to Windows; this platform uses its own layout");
    switch (request.platform) {
        case LayoutPlatform::Windows: return ApplyWindowsLayout(staging, request, outcome, error);
        case LayoutPlatform::MacOS:
            if (request.platformLayout) return ApplyMacLayout(staging, request, outcome, error);
            break;
        case LayoutPlatform::Linux:
            if (request.platformLayout) return ApplyLinuxLayout(staging, request, outcome, error);
            break;
        default: break;
    }
    if (!request.icon.empty()) outcome.notes.push_back("Executable icons need a platform layout here; icon ignored");
    outcome.player = staging / px::PathFromUtf8(request.playerFile);
    return true;
}

}  // namespace px::sdk::branding
