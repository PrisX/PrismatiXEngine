#include "Engine/Platform/LogExport.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace px::platform {
namespace {

namespace fs = std::filesystem;

constexpr std::uintmax_t kCrashBytes = 256u * 1024u;
constexpr std::uintmax_t kLogBytes = 2u * 1024u * 1024u;
constexpr std::size_t kCrashReports = 3;
constexpr const char* kOfferedMarker = "crash-offered.txt";

struct Found {
    fs::path path;
    fs::file_time_type time;
};

// Files in `directory` whose name passes `keep`, newest first.
std::vector<Found> Newest(const fs::path& directory, const auto& keep) {
    std::vector<Found> files;
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error)) continue;
        const std::string name = it->path().filename().string();
        if (!keep(name)) continue;
        files.push_back({it->path(), it->last_write_time(error)});
    }
    std::ranges::sort(files, [](const Found& left, const Found& right) { return left.time > right.time; });
    return files;
}

bool IsCrashReport(const std::string_view name) {
    return name.starts_with("crash-") && name.ends_with(".log");
}

// The last `limit` bytes of a file: its end is what matters in a log.
std::string Tail(const fs::path& path, const std::uintmax_t limit) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    input.seekg(0, std::ios::end);
    const auto size = static_cast<std::uintmax_t>(std::max<std::streamoff>(0, input.tellg()));
    const std::uintmax_t start = size > limit ? size - limit : 0;
    input.seekg(static_cast<std::streamoff>(start));
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (start > 0) {
        // Start at a whole line.
        if (const auto newline = text.find('\n'); newline != std::string::npos) text.erase(0, newline + 1);
        text = "[... " + std::to_string(start) + " earlier bytes left out ...]\n" + text;
    }
    return text;
}

void Redact(std::string& text, std::string_view home) {
    while (!home.empty() && (home.back() == '/' || home.back() == '\\')) home.remove_suffix(1);
    if (home.size() < 3) return;
    for (std::string variant : {std::string(home), [&] {
             std::string slashes(home);
             std::ranges::replace(slashes, '\\', '/');
             return slashes;
         }()}) {
        for (std::size_t at = text.find(variant); at != std::string::npos; at = text.find(variant, at + 1))
            text.replace(at, variant.size(), "~");
    }
}

#if !defined(__EMSCRIPTEN__)
std::optional<fs::path> WritableFolder(const char* folder) {
    if (!folder || !*folder) return std::nullopt;
    const fs::path path = fs::path(reinterpret_cast<const char8_t*>(folder));
    std::error_code error;
    if (!fs::is_directory(path, error)) return std::nullopt;
    return path;
}
#endif

}  // namespace

LogReport BuildLogReport(const fs::path& logDirectory, const std::string_view engineVersion,
                         const std::string_view platform, const std::string_view home,
                         const std::string_view utcTime) {
    std::ostringstream out;
    out << "PrismatiX log report\n"
        << "Engine " << engineVersion << ", " << platform << ", made " << utcTime << " UTC\n"
        << "This file was made on the player's device and sent only by the player.\n";
    const auto crashes = Newest(logDirectory, IsCrashReport);
    out << "\n== Crash reports: " << crashes.size() << " ==\n";
    for (std::size_t index = 0; index < crashes.size() && index < kCrashReports; ++index)
        out << "\n--- " << crashes[index].path.filename().string() << " ---\n"
            << Tail(crashes[index].path, kCrashBytes) << "\n";
    const auto logs = Newest(logDirectory, [](const std::string_view name) {
        return name.ends_with(".log") && !IsCrashReport(name);
    });
    std::uintmax_t budget = kLogBytes;
    for (const auto& log : logs) {
        if (budget == 0) break;
        std::string text = Tail(log.path, budget);
        budget -= std::min<std::uintmax_t>(budget, text.size());
        out << "\n== " << log.path.filename().string() << " ==\n" << text << "\n";
    }
    std::string text = out.str();
    Redact(text, home);
    std::string stamp(utcTime);
    std::ranges::replace(stamp, ':', '-');
    std::ranges::replace(stamp, ' ', '_');
    return {"prismatix-logs-" + stamp + ".txt", std::move(text)};
}

std::optional<fs::path> UnofferedCrash(const fs::path& logDirectory) {
    const auto crashes = Newest(logDirectory, IsCrashReport);
    if (crashes.empty()) return std::nullopt;
    std::ifstream marker(logDirectory / kOfferedMarker);
    std::string offered;
    std::getline(marker, offered);
    if (offered == crashes.front().path.filename().string()) return std::nullopt;
    return crashes.front().path;
}

void MarkCrashOffered(const fs::path& logDirectory) {
    const auto crashes = Newest(logDirectory, IsCrashReport);
    if (crashes.empty()) return;
    std::ofstream marker(logDirectory / kOfferedMarker, std::ios::trunc);
    marker << crashes.front().path.filename().string() << "\n";
}

std::optional<std::string> SaveLogReport(const LogReport& report, const fs::path& logDirectory) {
#if defined(__EMSCRIPTEN__)
    // The browser downloads it, as a file the page made: nothing is sent.
    EM_ASM(
        {
            const text = UTF8ToString($0, $1);
            const name = UTF8ToString($2);
            const url = URL.createObjectURL(new Blob([text], {type : "text/plain;charset=utf-8"}));
            const link = document.createElement("a");
            link.href = url;
            link.download = name;
            document.body.appendChild(link);
            link.click();
            link.remove();
            setTimeout(() => URL.revokeObjectURL(url), 10000);
        },
        report.text.data(), static_cast<int>(report.text.size()), report.fileName.c_str());
    (void)logDirectory;
    return report.fileName;
#else
    std::vector<fs::path> folders;
    if (const auto downloads = WritableFolder(SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS))) folders.push_back(*downloads);
    if (const auto documents = WritableFolder(SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS))) folders.push_back(*documents);
#if defined(__ANDROID__)
    // The app's own folder on shared storage (Android/data/<app>/files),
    // which a file manager or a computer over USB opens.
    if (const auto external = WritableFolder(SDL_GetAndroidExternalStoragePath())) folders.push_back(*external);
#endif
    folders.push_back(logDirectory);
    for (const auto& folder : folders) {
        std::ofstream output(folder / fs::path(reinterpret_cast<const char8_t*>(report.fileName.c_str())),
                             std::ios::binary | std::ios::trunc);
        if (!output) continue;
        output.write(report.text.data(), static_cast<std::streamsize>(report.text.size()));
        if (!output) continue;
        const auto shown = folder.u8string();
        return std::string(shown.begin(), shown.end());
    }
    return std::nullopt;
#endif
}

}  // namespace px::platform
