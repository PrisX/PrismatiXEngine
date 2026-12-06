#include "Engine/Progression/UserDataLocation.h"

#include "Engine/IO/Crypto.h"
#include "Engine/IO/AtomicFile.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <system_error>

namespace px::progress {
namespace {

diag::Diagnostic DataError(const std::filesystem::path& path,
                           std::string message, std::string details = {}) {
    diag::Diagnostic diagnostic{
        .severity = diag::Severity::Fatal,
        .code = "PXPLAYER5025",
        .category = "Player.Persistence",
        .message = std::move(message),
        .details = std::move(details)};
    diagnostic.source.path = PathToUtf8(path);
    return diagnostic;
}

constexpr std::size_t kMaxEnabledOptionalPacks = 64;

bool ValidOptionalPackId(const std::string_view value) {
    return !value.empty() && value.size() <= 64 &&
           std::ranges::all_of(value, [](const unsigned char c) {
               return (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-';
           });
}

}  // namespace

Result<std::filesystem::path> ResolvePackagedUserDataDirectory(
    const std::string_view gameId, const UserDataKind kind) {
    if (gameId.empty())
        return Result<std::filesystem::path>::Failure(DataError(
            {}, "Cannot resolve user data without a game ID"));
    // Only letters, numbers and spaces enter SDL_GetPrefPath's app name.
    // Hashing also avoids collisions between identifiers containing punctuation.
    const std::string appName = "Game " + crypto::Sha256Hex(gameId) +
                                (kind == UserDataKind::Development ? " Dev" : "");
    std::filesystem::path directory;
#if defined(PRISMATIX_WEB_PLAYER)
    // SDL captures its environment before callMain, and its default Web
    // preference path is MEMFS. Always place shipped Web saves on IDBFS.
    directory = std::filesystem::path("/persist") / PathFromUtf8(appName);
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error)
        return Result<std::filesystem::path>::Failure(DataError(
            directory, "Could not create browser persistence directory", error.message()));
#else
    if (const char* overrideRoot = SDL_getenv("PRISMATIX_PLAYER_DATA_ROOT");
        overrideRoot && *overrideRoot) {
        const auto parent = PathFromUtf8(overrideRoot);
        if (!parent.is_absolute())
            return Result<std::filesystem::path>::Failure(DataError(
                parent, "PRISMATIX_PLAYER_DATA_ROOT must be an absolute path"));
        directory = parent / PathFromUtf8(appName);
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error)
            return Result<std::filesystem::path>::Failure(DataError(
                directory, "Could not create the packaged game's user data directory",
                error.message()));
    } else {
        char* prefPath = SDL_GetPrefPath("PrismatiXEngine", appName.c_str());
        if (!prefPath)
            return Result<std::filesystem::path>::Failure(DataError(
                {}, "Could not resolve the packaged game's user data directory",
                SDL_GetError()));
        directory = PathFromUtf8(prefPath);
        SDL_free(prefPath);
    }
#endif
    return Result<std::filesystem::path>::Success(directory.lexically_normal());
}

Result<std::vector<std::string>> ReadEnabledOptionalPackIds(
    const std::filesystem::path& userDataDirectory) {
    using Ids = std::vector<std::string>;
    const auto path = userDataDirectory / "optional-pack.txt";
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error == std::errc::no_such_file_or_directory ||
        (!error && status.type() == std::filesystem::file_type::not_found))
        return Result<Ids>::Success({});
    if (error || !std::filesystem::is_regular_file(status) ||
        std::filesystem::is_symlink(status))
        return Result<Ids>::Failure(DataError(
            path, "Optional pack preference is not a regular file"));
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > kMaxEnabledOptionalPacks * 66)
        return Result<Ids>::Failure(DataError(
            path, "Optional pack preference is oversized"));
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return Result<Ids>::Failure(DataError(
            path, "Optional pack preference cannot be read"));
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!input.read(text.data(), static_cast<std::streamsize>(size)))
        return Result<Ids>::Failure(DataError(
            path, "Optional pack preference cannot be read"));
    Ids ids;
    std::string_view rest = text;
    while (!rest.empty()) {
        const auto end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!line.empty()) {
            if (!ValidOptionalPackId(line))
                return Result<Ids>::Failure(DataError(
                    path, "Optional pack preference contains an invalid ID"));
            ids.emplace_back(line);
        }
        if (end == std::string_view::npos) break;
        rest.remove_prefix(end + 1);
    }
    std::ranges::sort(ids);
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (ids.size() > kMaxEnabledOptionalPacks)
        return Result<Ids>::Failure(DataError(
            path, "Optional pack preference lists too many packs"));
    return Result<Ids>::Success(std::move(ids));
}

Result<bool> SetOptionalPackEnabled(
    const std::filesystem::path& userDataDirectory,
    const std::string_view optionalPackId, const bool enabled) {
    const auto path = userDataDirectory / "optional-pack.txt";
    if (!ValidOptionalPackId(optionalPackId))
        return Result<bool>::Failure(DataError(
            path, "Optional pack ID is invalid"));
    auto current = ReadEnabledOptionalPackIds(userDataDirectory);
    if (!current) return Result<bool>::Failure(current.Diagnostics());
    auto ids = current.TakeValue();
    std::erase(ids, optionalPackId);
    if (enabled) {
        if (ids.size() >= kMaxEnabledOptionalPacks)
            return Result<bool>::Failure(DataError(
                path, "No more optional packs can be enabled"));
        ids.emplace_back(optionalPackId);
        std::ranges::sort(ids);
    }
    std::string text;
    for (const auto& id : ids) text += id + '\n';
    if (const auto written = io::AtomicFile::WriteText(path, text); !written)
        return Result<bool>::Failure(DataError(
            path, "Optional pack preference could not be saved",
            written.Diagnostics().empty() ? std::string{} :
                written.Diagnostics().front().message));
    return Result<bool>::Success(true);
}

}  // namespace px::progress
