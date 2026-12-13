#pragma once

// "Export logs": a text file the player can send to the game's author, made
// from the Player's recent logs and, after a crash, its crash report. Built
// and saved on the player's device only; nothing is uploaded anywhere.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace px::platform {

struct LogReport {
    std::string fileName;  // prismatix-logs-<UTC time>.txt
    std::string text;
};

// The report: a header (engine version, platform, time), the newest crash
// reports in `logDirectory` (crash-*.log), then the log files, newest
// first, within a size cap. `home` (the user's home folder) is written as
// "~" so the file does not carry the player's account name.
[[nodiscard]] LogReport BuildLogReport(const std::filesystem::path& logDirectory, std::string_view engineVersion,
                                       std::string_view platform, std::string_view home, std::string_view utcTime);

// A crash report in `logDirectory` the Player has not offered yet (newer
// than the one MarkCrashOffered recorded), else none.
[[nodiscard]] std::optional<std::filesystem::path> UnofferedCrash(const std::filesystem::path& logDirectory);
void MarkCrashOffered(const std::filesystem::path& logDirectory);

// Saves the report where the player finds it: Downloads, else Documents,
// else the app's own storage (Android), else beside the logs; on the Web
// the browser downloads it. Returns where it went (a folder path, or the
// file name on the Web), or nothing when it could not be written.
[[nodiscard]] std::optional<std::string> SaveLogReport(const LogReport& report,
                                                       const std::filesystem::path& logDirectory);

}  // namespace px::platform
