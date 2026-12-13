// Export logs: the settings' "Export logs" (logs.export) saves the Player's
// recent logs and its crash reports in a text file the player can send to
// the game's author. Made on the player's device; nothing is uploaded. After
// a crash, the title offers it once (system.crashReport).
#include "Applications/Player/PlayerAppInternal.h"

#include "Engine/Platform/LogExport.h"
#include "Engine/SDK/ContractVersions.h"
#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <chrono>
#include <ctime>
#include <string>

namespace px::player {
namespace {

std::filesystem::path LogDirectory() {
    const auto log = Logger::CurrentLogPath();
    return log.empty() ? std::filesystem::path("logs") : log.parent_path();
}

std::string UtcNow() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char text[32]{};
    (void)std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &utc);
    return text;
}

}  // namespace

Status PlayerApp::DefineLogsData() {
    // The title's offer after a crash: once, for the newest report.
    bool crashed = false;
    if (platform::UnofferedCrash(LogDirectory())) {
        crashed = true;
        platform::MarkCrashOffered(LogDirectory());
    }
    // GalgameUI defines the paths (its stock screens bind them).
    return m_ui.UpdateUiData("system.crashReport", Variant(crashed));
}

void PlayerApp::DismissCrashOffer() {
    (void)m_ui.UpdateUiData("system.crashReport", Variant(false));
}

void PlayerApp::ExportLogs() {
    Logger::Flush();
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    const auto report = platform::BuildLogReport(LogDirectory(), sdk::kEngineVersion, SDL_GetPlatform(),
                                                 home ? std::string_view(home) : std::string_view{}, UtcNow());
    const auto saved = platform::SaveLogReport(report, LogDirectory());
    const auto stock = [this](const std::string& key) {
        const auto text = m_ui.ReadUiData("stockText." + key);
        const auto* value = text ? text.Value().TryGet<std::string>() : nullptr;
        return value ? *value : std::string{};
    };
    // Where it went, in the system's own form: a folder and the file (the
    // file name alone on the Web, where the browser downloads it).
    std::string where;
    if (saved && saved->ends_with(".txt")) where = *saved;
    else if (saved) {
        const auto file = (std::filesystem::path(std::u8string(saved->begin(), saved->end())) /
                           std::filesystem::path(std::u8string(report.fileName.begin(), report.fileName.end())))
                              .make_preferred()
                              .u8string();
        where.assign(file.begin(), file.end());
    }
    const std::string message = saved ? stock("logs.saved") + " " + where : stock("logs.failed");
    PX_LOG_INFO("Export logs: {}", saved ? where : std::string("not saved"));
    (void)m_ui.UpdateUiData("logs.message", Variant(message));
    (void)m_ui.UpdateUiData("logs.exported", Variant(true));
    (void)m_ui.UpdateUiData("system.crashReport", Variant(false));
    m_ui.ShowNotice(message, 8.0f);
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IPHONE)
    // On a computer, show the file where it was saved.
    if (saved) {
        std::string url = "file:///" + *saved;
        for (char& character : url)
            if (character == '\\') character = '/';
        (void)SDL_OpenURL(url.c_str());
    }
#endif
}

}  // namespace px::player
