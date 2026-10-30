#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Which shared libraries a game ships with its Player. The Player's folder in
// a build tree or an installed runtime also holds the Packager's and the test
// suites' libraries (the DirectX Shader Compiler, SDL_shadercross, test
// plugins, sanitizer runtimes), so the set is derived from the Player itself:
// the libraries beside it that it imports, directly or through each other.
// The Packager copies exactly these, records them in
// Package/runtime-identity.json, and overlays compare the same set
// (packages/cli/src/runtime-libraries.ts mirrors it for the CLI).
namespace px::sdk::detail {

struct ImportedLibraries {
    // Library names as the image records them, in table order. Mach-O
    // install names are reduced to their file name (@rpath/libSDL3.0.dylib
    // becomes libSDL3.0.dylib).
    std::vector<std::string> names;
    // Windows (PE) resolves names case-insensitively.
    bool caseInsensitive = false;
};

// The libraries a PE (import and delay-import tables), ELF (DT_NEEDED) or
// Mach-O image, thin or universal (LC_LOAD_DYLIB and its variants), loads by
// name. nullopt when the bytes are none of these or are malformed.
[[nodiscard]] std::optional<ImportedLibraries> ReadImportedLibraries(
    const std::filesystem::path& image);

struct PlayerRuntimeLibrariesResult {
    // Paths beside the Player, sorted by file name, as the Player names them.
    std::vector<std::filesystem::path> libraries;
    // Empty on success; otherwise why the set could not be derived.
    std::string error;
    [[nodiscard]] bool Valid() const { return error.empty(); }
};

// The runtime libraries a Player loads from its own folder. Names the folder
// does not hold are the operating system's and are skipped. Fails when the
// Player or one of those libraries cannot be read as an executable image.
[[nodiscard]] PlayerRuntimeLibrariesResult PlayerRuntimeLibraries(
    const std::filesystem::path& playerExecutable);

}  // namespace px::sdk::detail
