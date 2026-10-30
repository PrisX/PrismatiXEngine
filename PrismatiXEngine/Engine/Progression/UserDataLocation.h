#pragma once

#include "Engine/Core/Result.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace px::progress {

// Packaged games use a stable per-user directory, independent of the install
// path and package fingerprint. PRISMATIX_PLAYER_DATA_ROOT may select an
// absolute parent directory for portable deployments and isolated tests.
[[nodiscard]] Result<std::filesystem::path> ResolvePackagedUserDataDirectory(
    std::string_view gameId);

// The optional packs the player enabled, sorted and unique, from
// optional-pack.txt in the game's user data (one ID per line; the file 0.1.0
// wrote holds one). Empty when none is enabled. At most 64.
[[nodiscard]] Result<std::vector<std::string>> ReadEnabledOptionalPackIds(
    const std::filesystem::path& userDataDirectory);
// Enables or disables one optional pack and keeps the others as they are.
[[nodiscard]] Result<bool> SetOptionalPackEnabled(
    const std::filesystem::path& userDataDirectory,
    std::string_view optionalPackId, bool enabled);

}  // namespace px::progress
