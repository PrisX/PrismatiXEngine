// Export logs (Engine/Platform/LogExport.h): the report holds the newest
// crash reports and the logs, newest first, without the player's home
// folder; a crash is offered once.
#include "Engine/Platform/LogExport.h"
#include "Tests/TestSupport/TestHarness.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;

void Write(const fs::path& path, const std::string& text, const int ageSeconds) {
    std::ofstream(path, std::ios::binary) << text;
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds));
}

}  // namespace

int main() {
    px::test::Suite suite("LogExport");
    const fs::path folder = fs::temp_directory_path() / "prismatix-log-export-test";
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(folder);

    suite.Run("the report holds crash reports then logs, newest first, without the home folder", [&] {
        Write(folder / "PrismatiXPlayer.1.log", "older line from C:\\Users\\aoi\\Game\n", 60);
        Write(folder / "PrismatiXPlayer.log", "newest line from /home/aoi/game\n", 1);
        Write(folder / "crash-20261201T000000Z-1.log", "fault in Renderer\n", 30);
        const auto report = px::platform::BuildLogReport(folder, "0.1.0", "Windows", "C:\\Users\\aoi",
                                                         "2026-12-13 10:00:00");
        suite.Expect(report.fileName == "prismatix-logs-2026-12-13_10-00-00.txt", "a dated file name",
                     report.fileName);
        const auto crash = report.text.find("fault in Renderer");
        const auto newest = report.text.find("newest line");
        const auto older = report.text.find("older line");
        suite.Expect(crash != std::string::npos && newest != std::string::npos && older != std::string::npos &&
                         crash < newest && newest < older,
                     "crash report, then the newest log, then the older one", report.text);
        suite.Expect(report.text.find("C:\\Users\\aoi") == std::string::npos &&
                         report.text.find("~\\Game") != std::string::npos,
                     "the player's home folder is written ~", report.text);
        const auto other = px::platform::BuildLogReport(folder, "0.1.0", "Linux", "/home/aoi", "t");
        suite.Expect(other.text.find("/home/aoi") == std::string::npos, "on any platform", "");
    });

    suite.Run("a crash is offered once, and a newer one again", [&] {
        suite.Expect(px::platform::UnofferedCrash(folder).has_value(), "a crash nobody was offered", "");
        px::platform::MarkCrashOffered(folder);
        suite.Expect(!px::platform::UnofferedCrash(folder), "offered once", "");
        Write(folder / "crash-20261213T000000Z-2.log", "another fault\n", 0);
        suite.Expect(px::platform::UnofferedCrash(folder).has_value(), "a newer crash is offered", "");
    });

    fs::remove_all(folder, ignored);
    return suite.Finish();
}
