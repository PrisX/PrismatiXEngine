#pragma once

#include "Engine/SDK/PackagerNotices.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// The check of a packed game's Notices/ against the files it really ships,
// which trusts nothing the runtime's notice-map.json says: the shipped
// libraries are the library files in the package folder (.dll, .so, .so.N,
// .dylib), each must be in the map; a library whose name is known (FFmpeg's,
// FriBidi's, SDL's, ...) must be mapped to its own port; an LGPL library
// needs its port in the map's lgpl list, LGPL-SOURCE.txt naming it and its
// source in Notices/lgpl-source/<port>/; the ports compiled into every Player
// must be in the map's player list; every port a shipped library or the
// Player carries needs its licence in Notices/licenses/<port>/.
namespace px::sdk::detail {

// The vcpkg port a library file belongs to, by its name, for the libraries
// the engine ships; nothing for a name it does not know.
[[nodiscard]] std::optional<std::string> KnownLibraryPort(std::string_view fileName);

// Whether a port is under the LGPL (FFmpeg, FriBidi).
[[nodiscard]] bool LgplPort(std::string_view port);

// Checks `package` (the folder holding the Player and its libraries, with
// Notices/ inside it). Empty code on success; PXPKG1332 without a map,
// PXPKG1333 when the notices do not match what ships.
[[nodiscard]] PackageNoticesResult AuditPackageNotices(const std::filesystem::path& package);

}  // namespace px::sdk::detail
