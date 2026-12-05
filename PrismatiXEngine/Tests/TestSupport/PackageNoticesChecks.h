#pragma once

// Checks of a game's Notices/ shared by the Packager contract tests: the
// notices a packed game carries against the libraries it ships, the
// refusals when they do not match, and the fixture runtime's notices.

#include "Engine/Package/RuntimeLibraries.h"
#include "Engine/SDK/Packager.h"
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
    suite.Expect((notice.find("Independent JPEG Group") != std::string::npos) == expected.contains("libjpeg-turbo"),
                 "the IJG sentence comes exactly with libjpeg-turbo");
    suite.Expect(notice.find("patents") != std::string::npos && notice.find("Owen Liu") != std::string::npos,
                 "NOTICE.txt names the engine's holder and the codec-patent note");
    for (const auto& entry : std::filesystem::recursive_directory_iterator(game)) {
        const auto name = lower(px::PathToUtf8(entry.path().lexically_relative(game)));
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
    WriteText(share / "LGPL-SOURCE.txt", "late-runtime source");
    WriteText(share / "licenses/runtime-fixture/copyright", "runtime fixture licence");
    WriteText(share / "licenses/late-runtime/copyright", "late runtime licence");
    WriteText(share / "licenses/quickjs-ng/LICENSE", "quickjs licence");
    WriteText(share / "licenses/directx-dxc/copyright", "dxc licence");
    WriteText(share / "notice-map.json", R"({"format":"PrismatiXNoticeMap","schemaRevision":1,
        "libraries":{"runtime-fixture.dll":["runtime-fixture"],"libruntime-fixture.dylib":["runtime-fixture"],
          "libruntime-fixture.so":["runtime-fixture"],"late-runtime.dll":["late-runtime"],
          "dxcompiler.dll":["directx-dxc"]},
        "player":["quickjs-ng"],"lgpl":["late-runtime"]})");
}

// The fixture game's Notices/: the licences of what it ships, nothing else.
inline void CheckFixtureNotices(px::test::Suite& suite, const std::filesystem::path& output) {
    std::set<std::string> licences;
    for (const auto& entry : std::filesystem::directory_iterator(output / "Notices/licenses"))
        licences.insert(px::PathToUtf8(entry.path().filename()));
    suite.Expect(licences == std::set<std::string>{"quickjs-ng", "runtime-fixture"},
                 "Notices/licenses holds the shipped library's and the Player's licences only");
    suite.Expect(std::filesystem::is_regular_file(output / "Notices/LICENSE") &&
                     std::filesystem::is_regular_file(output / "Notices/NOTICE.txt") &&
                     !std::filesystem::exists(output / "Notices/LGPL-SOURCE.txt"),
                 "the engine licence and credits ship; the LGPL offer only with an LGPL library");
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
    WriteText(bare / "share/PrismatiX/notice-map.json",
              R"({"format":"PrismatiXNoticeMap","schemaRevision":1,"libraries":{"other.dll":["other"]},"player":[]})");
    const auto uncovered = px::sdk::RunPackager(noShare);
    suite.Expect(!uncovered.Completed() && !uncovered.diagnostics.empty() &&
                     uncovered.diagnostics.front().code == "PXPKG1330",
                 "a shipped library without a licence notice is refused");
}

