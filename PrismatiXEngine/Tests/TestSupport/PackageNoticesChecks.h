#pragma once

// Checks of a game's Notices/ shared by the Packager contract tests: the
// notices a packed game carries against the libraries it ships, the
// refusals when they do not match, and the fixture runtime's notices.

#include "Engine/Package/RuntimeLibraries.h"
#include "Engine/SDK/Packager.h"
#include "Engine/SDK/PackagerNoticeAudit.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace px::sdk::packager {
// The one sentence the Packager's JSON output adds to a diagnostic (PackagerHints.cpp).
std::string_view PackagerHint(std::string_view code);
}  // namespace px::sdk::packager


// Whether a shipped file is one of the libraries above, by name pattern.
inline bool ToolOrTestLibrary(std::string name) {
    std::ranges::transform(name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* marker : {"dxcompiler", "dxil", "shadercross", "spirv", "glslang", "clang_rt",
                               "testnativeplugin", "prismatixtest"})
        if (name.find(marker) != std::string::npos) return true;
    return false;
}

inline void WriteText(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}


// A packed game's Notices/ against the libraries it ships: each library is in
// the notice map and its ports' licences are there; each licence belongs to
// a shipped library or to the Player; the LGPL offer names each LGPL port
// that ships; the FreeType and IJG credits come with their libraries; no
// host tool (shader compilers, assemblers, pkgconf) or removed library
// (mpg123) leaves a trace.
inline void CheckShippedNotices(px::test::Suite& suite, const std::filesystem::path& game,
                         const std::vector<std::filesystem::path>& libraries) {
    const auto notices = game / "Notices";
    suite.Require(std::filesystem::is_directory(notices / "licenses"), "the game has Notices/licenses");
    std::ifstream input(notices / "notice-map.json", std::ios::binary);
    const auto map = nlohmann::json::parse(input, nullptr, false);
    suite.Require(!map.is_discarded() && map.contains("libraries"), "Notices/notice-map.json is readable");
    const auto lower = [](std::string text) {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    };
    std::set<std::string> expected;
    for (const auto& port : map.value("player", nlohmann::json::array())) expected.insert(port.get<std::string>());
    for (const auto& library : libraries) {
        const auto name = px::PathToUtf8(library.filename());
        bool found = false;
        for (const auto& [key, ports] : map["libraries"].items())
            if (lower(key) == lower(name)) {
                found = true;
                for (const auto& port : ports) expected.insert(port.get<std::string>());
            }
        suite.Expect(found, "every shipped library has a notice: " + name);
    }
    std::set<std::string> present;
    for (const auto& entry : std::filesystem::directory_iterator(notices / "licenses"))
        present.insert(px::PathToUtf8(entry.path().filename()));
    for (const auto& port : expected)
        suite.Expect(present.contains(port), "the licence of a shipped port is in Notices/licenses: " + port);
    for (const auto& port : present)
        suite.Expect(expected.contains(port), "every licence in Notices/licenses belongs to something shipped: " + port);
    bool lgpl = false;
    std::string offer;
    if (std::filesystem::is_regular_file(notices / "LGPL-SOURCE.txt")) {
        std::ifstream text(notices / "LGPL-SOURCE.txt", std::ios::binary);
        offer.assign(std::istreambuf_iterator<char>(text), {});
    }
    for (const auto& port : map.value("lgpl", nlohmann::json::array()))
        if (expected.contains(port.get<std::string>())) {
            lgpl = true;
            suite.Expect(offer.find("- " + port.get<std::string>() + " ") != std::string::npos,
                         "LGPL-SOURCE.txt names the shipped LGPL library " + port.get<std::string>());
        }
    suite.Expect(lgpl == !offer.empty(), "LGPL-SOURCE.txt ships exactly when an LGPL library does");
    if (lgpl)
        suite.Expect(offer.find("Written offer") != std::string::npos &&
                         offer.find("https://github.com/microsoft/vcpkg/tree/") != std::string::npos &&
                         offer.find("Replacing a library") != std::string::npos,
                     "LGPL-SOURCE.txt has the offer, the exact port sources and how to replace a library");
    std::ifstream noticeText(notices / "NOTICE.txt", std::ios::binary);
    const std::string notice((std::istreambuf_iterator<char>(noticeText)), {});
    suite.Expect((notice.find("The FreeType Project") != std::string::npos) == expected.contains("freetype"),
                 "the FreeType credit comes exactly with FreeType");
    suite.Expect((notice.find("Independent JPEG Group") != std::string::npos) ==
                     (expected.contains("libjpeg-turbo") || expected.contains("ffmpeg")),
                 "the IJG sentence comes exactly with libjpeg-turbo or FFmpeg (its IJG DCT files)");
    suite.Expect(notice.find("patents") != std::string::npos && notice.find("Owen Liu") != std::string::npos,
                 "NOTICE.txt names the engine's holder and the codec-patent note");
    // Every library file the game holds (derived from the files, not from the
    // Player's imports) is in the map, with its own port when its name is known.
    for (const auto& entry : std::filesystem::recursive_directory_iterator(game)) {
        if (!entry.is_regular_file() || entry.path().parent_path().filename() == "Plugins") continue;
        const auto file = px::PathToUtf8(entry.path().filename());
        if (const auto known = px::sdk::detail::KnownLibraryPort(file)) {
            bool mapped = false;
            for (const auto& [key, ports] : map["libraries"].items())
                if (lower(key) == lower(file))
                    for (const auto& port : ports) mapped = mapped || port.get<std::string>() == *known;
            suite.Expect(mapped, "a shipped library file is mapped to its own port: " + file);
        }
    }
    for (const auto& port : map.value("lgpl", nlohmann::json::array()))
        if (expected.contains(port.get<std::string>()))
            suite.Expect(std::filesystem::is_directory(notices / "lgpl-source" / port.get<std::string>()),
                         "the source of a shipped LGPL library ships: " + port.get<std::string>());
    if (expected.contains("sdl3"))
        suite.Expect(std::filesystem::is_regular_file(notices / "licenses/sdl3/sdl3-yuv2rgb.txt"),
                     "the notices of code bundled inside SDL ship with it (cmake/bundled-notices)");
    if (expected.contains("ffmpeg"))
        suite.Expect(std::filesystem::is_regular_file(notices / "licenses/ffmpeg/ffmpeg-AUTHORS.txt") &&
                         offer.find("#") != std::string::npos,
                     "FFmpeg's holders ship, and LGPL-SOURCE.txt gives its vcpkg port version");
    // The runtime gives no font licence: games ship their own fonts' (licenses/project).
    suite.Expect(!std::filesystem::exists(notices / "licenses/fonts"), "no licence for a font the game does not ship");
    const auto audited = px::sdk::detail::AuditPackageNotices(notices.parent_path());
    suite.Expect(audited.Valid(), "the packed game passes the notice audit: " + audited.message);
    for (const auto& entry : std::filesystem::recursive_directory_iterator(game)) {
        const auto name = lower(px::PathToUtf8(entry.path().lexically_relative(game)));
        // The LGPL sources hold build recipes that name tools (pkgconfig patches).
        if (name.find("lgpl-source") != std::string::npos) continue;
        for (const char* tool : {"mpg123", "dxcompiler", "dxil", "directx-dxc", "shadercross", "yasm", "pkgconf",
                                 "spirv"})
            suite.Expect(name.find(tool) == std::string::npos, "the game carries no " + std::string(tool) + ": " + name);
    }
}


// The fixture runtime's notices beside the Player's folder, as an installed
// runtime (and the build tree) has them: a shader tool's licence too, which a
// game that does not ship the tool must not carry.
inline void WriteFixtureRuntimeNotices(const std::filesystem::path& root) {
    const auto share = root / "share/PrismatiX";
    WriteText(share / "LICENSE", "engine licence");
    WriteText(share / "NOTICE.txt", "credits");
    WriteText(share / "LGPL-SOURCE.txt", "- late-runtime 1.0#1: late-runtime.dll\n  lgpl-source/late-runtime/\n");
    WriteText(share / "lgpl-source/late-runtime/late-runtime-1.0.tar.gz", "late-runtime source");
    WriteText(share / "licenses/runtime-fixture/copyright", "runtime fixture licence");
    WriteText(share / "licenses/late-runtime/copyright", "late runtime licence");
    for (const char* port : {"quickjs-ng", "libunibreak", "mbedtls", "nlohmann-json"})
        WriteText(share / "licenses" / port / "LICENSE", std::string(port) + " licence");
    WriteText(share / "licenses/directx-dxc/copyright", "dxc licence");
    WriteText(share / "notice-map.json", R"({"format":"PrismatiXNoticeMap","schemaRevision":1,
        "libraries":{"runtime-fixture.dll":["runtime-fixture"],"libruntime-fixture.dylib":["runtime-fixture"],
          "libruntime-fixture.so":["runtime-fixture"],"late-runtime.dll":["late-runtime"],
          "dxcompiler.dll":["directx-dxc"]},
        "player":["libunibreak","mbedtls","nlohmann-json","quickjs-ng"],"lgpl":["late-runtime"]})");
}

// The fixture game's Notices/: the licences of what it ships, nothing else.
inline void CheckFixtureNotices(px::test::Suite& suite, const std::filesystem::path& output) {
    std::set<std::string> licences;
    for (const auto& entry : std::filesystem::directory_iterator(output / "Notices/licenses"))
        licences.insert(px::PathToUtf8(entry.path().filename()));
    suite.Expect(licences == std::set<std::string>{"libunibreak", "mbedtls", "nlohmann-json", "quickjs-ng",
                                                   "runtime-fixture"},
                 "Notices/licenses holds the shipped library's and the Player's licences only");
    suite.Expect(std::filesystem::is_regular_file(output / "Notices/LICENSE") &&
                     std::filesystem::is_regular_file(output / "Notices/NOTICE.txt") &&
                     !std::filesystem::exists(output / "Notices/LGPL-SOURCE.txt") &&
                     !std::filesystem::exists(output / "Notices/lgpl-source"),
                 "the engine licence and credits ship; the LGPL offer only with an LGPL library");
}

// The audit of a packed game's notices against the files it ships
// (Engine/SDK/PackagerNoticeAudit.cpp), which does not trust the map: a
// Windows-like package with FFmpeg (LGPL), SDL and a library of its own.
inline void CheckNoticeAudit(px::test::Suite& suite, const std::filesystem::path& root) {
    namespace detail = px::sdk::detail;
    suite.Expect(detail::KnownLibraryPort("avcodec-62.dll") == "ffmpeg" &&
                     detail::KnownLibraryPort("libavcodec.so.62") == "ffmpeg" &&
                     detail::KnownLibraryPort("libavcodec.62.dylib") == "ffmpeg" &&
                     detail::KnownLibraryPort("libfribidi.so.0.4.0") == "fribidi" &&
                     detail::KnownLibraryPort("fribidi-0.dll") == "fribidi" &&
                     detail::KnownLibraryPort("SDL3_image.dll") == "sdl3-image" &&
                     detail::KnownLibraryPort("libpng16.so.16") == "libpng" &&
                     !detail::KnownLibraryPort("mylib.dll") && !detail::KnownLibraryPort("Content.pdx") &&
                     !detail::KnownLibraryPort("theme.sound"),
                 "library files are known by name on every platform");
    const auto make = [&](const std::string& name, const std::string& map) {
        const auto package = root / name;
        std::error_code ignored;
        std::filesystem::remove_all(package, ignored);
        WriteText(package / "PrismatiXPlayer.exe", "player");
        WriteText(package / "Content.pdx", "content");
        for (const char* library : {"avcodec-62.dll", "avutil-60.dll", "SDL3.dll", "mylib.dll"})
            WriteText(package / library, "library");
        for (const char* port : {"ffmpeg", "sdl3", "mylib", "libunibreak", "mbedtls", "nlohmann-json", "quickjs-ng"})
            WriteText(package / "Notices/licenses" / port / "copyright", "licence");
        WriteText(package / "Notices/LGPL-SOURCE.txt", "- ffmpeg 8.1.1#2: avcodec-62.dll, avutil-60.dll\n");
        WriteText(package / "Notices/lgpl-source/ffmpeg/ffmpeg-ffmpeg-n8.1.1.tar.gz", "source");
        if (!map.empty()) WriteText(package / "Notices/notice-map.json", map);
        return package;
    };
    const std::string player = R"("player":["libunibreak","mbedtls","nlohmann-json","quickjs-ng"])";
    const std::string good = R"({"format":"PrismatiXNoticeMap","schemaRevision":1,"libraries":{"avcodec-62.dll":["ffmpeg"],)"
                             R"("avutil-60.dll":["ffmpeg"],"SDL3.dll":["sdl3"],"mylib.dll":["mylib"]},)" + player +
                             R"(,"lgpl":["ffmpeg"]})";
    const auto audit = [&](const std::string& name, std::string map) { return detail::AuditPackageNotices(make(name, map)); };
    const auto passed = audit("Good", good);
    suite.Expect(passed.Valid(), "notices that match the shipped files pass: " + passed.message);
    const auto missing = audit("NoMap", "");
    suite.Expect(missing.code == "PXPKG1332", "a package without notice-map.json fails the audit");
    auto stale = good;
    stale.replace(stale.find(R"("mylib.dll":["mylib"])"), std::string(R"("mylib.dll":["mylib"])").size(),
                  R"("other.dll":["mylib"])");
    suite.Expect(audit("Stale", stale).code == "PXPKG1333", "a shipped library the map does not list fails (a stale map)");
    auto wrongPort = good;
    wrongPort.replace(wrongPort.find(R"("avcodec-62.dll":["ffmpeg"])"), std::string(R"("avcodec-62.dll":["ffmpeg"])").size(),
                      R"("avcodec-62.dll":["zlib"])");
    suite.Expect(audit("WrongPort", wrongPort).code == "PXPKG1333", "FFmpeg's library mapped to another port fails");
    auto noLgpl = good;
    noLgpl.replace(noLgpl.find(R"(,"lgpl":["ffmpeg"])"), std::string(R"(,"lgpl":["ffmpeg"])").size(), "");
    suite.Expect(audit("NoLgpl", noLgpl).code == "PXPKG1333", "a map without its LGPL list fails");
    auto noStatic = good;
    noStatic.replace(noStatic.find(player), player.size(), R"("player":["quickjs-ng"])");
    suite.Expect(audit("NoPlayerStatic", noStatic).code == "PXPKG1333",
                 "a map that leaves out the ports compiled into the Player fails");
    const auto noSource = make("NoSource", good);
    std::filesystem::remove_all(noSource / "Notices/lgpl-source");
    suite.Expect(detail::AuditPackageNotices(noSource).code == "PXPKG1333", "an LGPL library without its source fails");
    const auto noLicence = make("NoLicence", good);
    std::filesystem::remove_all(noLicence / "Notices/licenses/sdl3");
    suite.Expect(detail::AuditPackageNotices(noLicence).code == "PXPKG1333", "a shipped library without its licence fails");
}

// A shipped library the notice map does not cover refuses the package; so
// does a Player with no notices beside it at all.
inline void CheckNoticeRefusals(px::test::Suite& suite, const std::filesystem::path& bare,
                                const std::filesystem::path& fixturePlayer,
                                const std::function<px::sdk::PackageRequest()>& makeRequest) {
    std::filesystem::create_directories(bare / "bin");
    std::filesystem::copy_file(fixturePlayer, bare / "bin" / fixturePlayer.filename(),
                               std::filesystem::copy_options::overwrite_existing);
    for (const auto& library : px::sdk::detail::PlayerRuntimeLibraries(fixturePlayer).libraries)
        std::filesystem::copy_file(library, bare / "bin" / library.filename(),
                                   std::filesystem::copy_options::overwrite_existing);
    auto noShare = makeRequest();
    noShare.playerExecutable = bare / "bin" / fixturePlayer.filename();
    const auto refused = px::sdk::RunPackager(noShare);
    suite.Expect(!refused.Completed() && !refused.diagnostics.empty() &&
                     refused.diagnostics.front().code == "PXPKG1331" &&
                     !px::sdk::packager::PackagerHint(refused.diagnostics.front().code).empty(),
                 "a release packed without the runtime's notices is refused, with a hint: " +
                     (refused.diagnostics.empty() ? std::string{} : refused.diagnostics.front().code + " " +
                          refused.diagnostics.front().message));
    WriteText(bare / "share/PrismatiX/LICENSE", "engine licence");
    // A runtime built without a map (as Linux and macOS ones were) is refused, with a hint.
    const auto noMap = px::sdk::RunPackager(noShare);
    suite.Expect(!noMap.Completed() && !noMap.diagnostics.empty() && noMap.diagnostics.front().code == "PXPKG1332" &&
                     !px::sdk::packager::PackagerHint("PXPKG1332").empty(),
                 "a release packed with a runtime that has no notice map is refused, with a hint: " +
                     (noMap.diagnostics.empty() ? std::string{} : noMap.diagnostics.front().code));
    WriteText(bare / "share/PrismatiX/notice-map.json",
              R"({"format":"PrismatiXNoticeMap","schemaRevision":1,"libraries":{"other.dll":["other"]},"player":[]})");
    const auto uncovered = px::sdk::RunPackager(noShare);
    suite.Expect(!uncovered.Completed() && !uncovered.diagnostics.empty() &&
                     uncovered.diagnostics.front().code == "PXPKG1330",
                 "a shipped library without a licence notice is refused");
    CheckNoticeAudit(suite, bare / "Audit");
}

