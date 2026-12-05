#pragma once

#include <filesystem>
#include <string>
#include <vector>

// A game's Notices/: the runtime's notices (share/PrismatiX beside the
// Player's folder) for exactly what the game ships. With a notice map
// (share/PrismatiX/notice-map.json, written by
// cmake/PrismatiXRuntimeNotices.cmake) only the licences of the ports its
// libraries and its Player carry are copied, LGPL-SOURCE.txt only when an
// LGPL library ships (with its source, lgpl-source/<port>/); every shipped
// library must be in the map. A runtime without a map is refused
// (PXPKG1332) unless `requireMap` is false (a development run's loose package).
namespace px::sdk::detail {

struct PackageNoticesResult {
    // Empty on success, else a PXPKG code and one sentence saying what is wrong.
    std::string code;
    std::string message;
    // Paths written under Notices/, '/'-separated, sorted.
    std::vector<std::string> files;
    [[nodiscard]] bool Valid() const { return code.empty(); }
};

// Writes `notices` from `runtimeShare` for a Player that loads `libraries`
// (file names, as the Packager copies them).
[[nodiscard]] PackageNoticesResult CopyPackageNotices(
    const std::filesystem::path& runtimeShare, const std::filesystem::path& notices,
    const std::vector<std::filesystem::path>& libraries, bool requireMap = true);

}  // namespace px::sdk::detail
