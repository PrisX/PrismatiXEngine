#include "Engine/SDK/PackagerNoticeAudit.h"

#include "Engine/Support/Utf8Path.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

namespace px::sdk::detail {
namespace {

std::string AuditLower(std::string text) {
    std::ranges::transform(text, text.begin(),
                           [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool AuditDigits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](const unsigned char c) { return std::isdigit(c) != 0; });
}

// avcodec-62.dll, libavcodec.so.62, libavcodec.62.dylib -> avcodec.
std::optional<std::string> AuditLibraryStem(std::string name) {
    name = AuditLower(std::move(name));
    if (name.ends_with(".dll")) {
        name.resize(name.size() - 4);
    } else if (name.ends_with(".dylib")) {
        name.resize(name.size() - 6);
    } else if (const auto so = name.find(".so"); so != std::string::npos &&
               (so + 3 == name.size() || name[so + 3] == '.')) {
        // .so, or .so.<version>...: anything else (".sound") is not a library.
        for (std::size_t at = so + 3; at < name.size();) {
            const auto next = name.find('.', at + 1);
            if (!AuditDigits(std::string_view(name).substr(at + 1, next == std::string::npos ? std::string::npos
                                                                                       : next - at - 1)))
                return std::nullopt;
            at = next == std::string::npos ? name.size() : next;
        }
        name.resize(so);
    } else {
        return std::nullopt;
    }
    // Trailing versions: libavcodec.62 (macOS), avcodec-62 (Windows).
    for (;;) {
        const auto separator = name.find_last_of(".-");
        if (separator == std::string::npos || !AuditDigits(std::string_view(name).substr(separator + 1))) break;
        name.resize(separator);
    }
    if (name.starts_with("lib") && name.size() > 3) name.erase(0, 3);
    return name;
}

PackageNoticesResult AuditMismatch(std::string message) {
    PackageNoticesResult result;
    result.code = "PXPKG1333";
    result.message = std::move(message);
    return result;
}

std::string AuditReadText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

bool AuditNonEmptyDirectory(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) return false;
    for (auto entry = std::filesystem::recursive_directory_iterator(path, error);
         !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error))
        if (entry->is_regular_file(error)) return true;
    return false;
}

// Ports compiled into every Player (cmake: PRISMATIX_PLAYER_STATIC_PORTS and QuickJS-NG).
constexpr std::array<std::string_view, 4> kAuditPlayerPorts{"libunibreak", "mbedtls", "nlohmann-json", "quickjs-ng"};

}  // namespace

std::optional<std::string> KnownLibraryPort(const std::string_view fileName) {
    const auto stem = AuditLibraryStem(std::string(fileName));
    if (!stem) return std::nullopt;
    static const std::map<std::string, std::string, std::less<>> ports{
        {"avcodec", "ffmpeg"},      {"avformat", "ffmpeg"},     {"avutil", "ffmpeg"},
        {"avfilter", "ffmpeg"},     {"avdevice", "ffmpeg"},     {"swresample", "ffmpeg"},
        {"swscale", "ffmpeg"},      {"postproc", "ffmpeg"},     {"fribidi", "fribidi"},
        {"sdl3", "sdl3"},           {"sdl3_image", "sdl3-image"}, {"sdl3_ttf", "sdl3-ttf"},
        {"sdl3_mixer", "sdl3-mixer"}, {"freetype", "freetype"}, {"harfbuzz", "harfbuzz"},
        {"harfbuzz-subset", "harfbuzz"}, {"png16", "libpng"},   {"png", "libpng"},
        {"jpeg62", "libjpeg-turbo"}, {"jpeg", "libjpeg-turbo"}, {"turbojpeg", "libjpeg-turbo"},
        {"z", "zlib"},              {"zlib1", "zlib"},          {"zlib", "zlib"},
        {"bz2", "bzip2"},           {"zstd", "zstd"},           {"ogg", "libogg"},
        {"vorbis", "libvorbis"},    {"vorbisenc", "libvorbis"}, {"vorbisfile", "libvorbis"},
        {"opus", "opus"},           {"flac", "libflac"},        {"webp", "libwebp"},
        {"webpdemux", "libwebp"},   {"webpmux", "libwebp"},     {"webpdecoder", "libwebp"},
        {"sharpyuv", "libwebp"},    {"brotlicommon", "brotli"}, {"brotlidec", "brotli"},
        {"brotlienc", "brotli"},    {"fmt", "fmt"},             {"spdlog", "spdlog"},
        {"utf8proc", "utf8proc"},
    };
    const auto found = ports.find(*stem);
    if (found == ports.end()) return std::nullopt;
    return found->second;
}

bool LgplPort(const std::string_view port) { return port == "ffmpeg" || port == "fribidi"; }

PackageNoticesResult AuditPackageNotices(const std::filesystem::path& package) {
    const auto notices = package / "Notices";
    std::error_code error;
    // What ships: the library files beside the Player.
    std::vector<std::string> shipped;
    for (auto entry = std::filesystem::directory_iterator(package, error);
         !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        if (!entry->is_regular_file(error)) continue;
        auto name = px::PathToUtf8(entry->path().filename());
        if (AuditLibraryStem(name)) shipped.push_back(std::move(name));
    }
    std::ranges::sort(shipped);
    const auto mapPath = notices / "notice-map.json";
    if (!std::filesystem::is_regular_file(mapPath, error)) {
        PackageNoticesResult result;
        result.code = "PXPKG1332";
        result.message = "The game's Notices/ has no notice-map.json, so nothing says which licences its libraries need";
        return result;
    }
    const auto map = nlohmann::json::parse(AuditReadText(mapPath), nullptr, false);
    if (map.is_discarded() || !map.is_object() || !map.contains("libraries") || !map["libraries"].is_object())
        return AuditMismatch("Notices/notice-map.json could not be read");
    const auto strings = [](const nlohmann::json& value) {
        std::set<std::string> result;
        if (value.is_array())
            for (const auto& item : value)
                if (item.is_string()) result.insert(item.get<std::string>());
        return result;
    };
    std::map<std::string, std::set<std::string>> mapped;
    for (const auto& [library, ports] : map["libraries"].items()) mapped[AuditLower(library)] = strings(ports);
    const auto player = strings(map.value("player", nlohmann::json::array()));
    const auto lgpl = strings(map.value("lgpl", nlohmann::json::array()));
    std::set<std::string> carried(player.begin(), player.end());
    for (const auto port : kAuditPlayerPorts)
        if (!player.contains(std::string(port)))
            return AuditMismatch("Notices/notice-map.json leaves out " + std::string(port) +
                            ", which every Player carries compiled in");
    const auto offer = AuditReadText(notices / "LGPL-SOURCE.txt");
    for (const auto& library : shipped) {
        const auto found = mapped.find(AuditLower(library));
        if (found == mapped.end() || found->second.empty())
            return AuditMismatch(library + " ships with the game but Notices/notice-map.json does not list it");
        const auto known = KnownLibraryPort(library);
        if (known && !found->second.contains(*known))
            return AuditMismatch("Notices/notice-map.json maps " + library + " to the wrong licence (it is " + *known + ")");
        carried.insert(found->second.begin(), found->second.end());
        if (known && LgplPort(*known) && !lgpl.contains(*known))
            return AuditMismatch(library + " is LGPL (" + *known + ") but Notices/notice-map.json does not list it as LGPL");
    }
    for (const auto& port : carried) {
        if (port.empty() || port.find_first_of("/\\:") != std::string::npos || port == "." || port == "..")
            return AuditMismatch("Notices/notice-map.json names an invalid licence: " + port);
        if (!AuditNonEmptyDirectory(notices / "licenses" / px::PathFromUtf8(port)))
            return AuditMismatch("The game ships " + port + " but Notices/licenses/" + port + " is missing");
        if (!lgpl.contains(port) && !LgplPort(port)) continue;
        if (offer.find("- " + port + " ") == std::string::npos)
            return AuditMismatch("The game ships the LGPL library " + port + " but Notices/LGPL-SOURCE.txt does not name it");
        if (!AuditNonEmptyDirectory(notices / "lgpl-source" / px::PathFromUtf8(port)))
            return AuditMismatch("The game ships the LGPL library " + port + " without its source (Notices/lgpl-source/" +
                            port + ")");
    }
    PackageNoticesResult result;
    return result;
}

}  // namespace px::sdk::detail
