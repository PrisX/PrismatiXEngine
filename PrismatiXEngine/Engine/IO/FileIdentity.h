#pragma once

#include <filesystem>
#include <optional>

namespace px::io {

// Whether two existing paths name the same file or directory, or nullopt when
// either cannot be opened. Use this instead of std::filesystem::equivalent:
// MSVC's equivalent asks Windows only for FILE_ID_INFO, which FAT32 and exFAT
// (USB sticks, game drives) do not provide, so there it fails with "The
// parameter is incorrect" for every pair of paths.
[[nodiscard]] std::optional<bool> SameFile(const std::filesystem::path& left,
                                           const std::filesystem::path& right);

}  // namespace px::io
