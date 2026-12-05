#include "Engine/SDK/PackagerNotices.h"

#include "Engine/Support/Utf8Path.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <system_error>

namespace px::sdk::detail {
namespace {

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(),
                           [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

PackageNoticesResult Failure(std::string code, std::string message) {
    PackageNoticesResult result;
    result.code = std::move(code);
    result.message = std::move(message);
    return result;
}

// Copies `from` (a file or a folder) to `to`; false when it cannot.
bool Copy(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::create_directories(to.parent_path(), error);
    if (error) return false;
    if (std::filesystem::is_directory(from, error))
        std::filesystem::copy(from, to,
                              std::filesystem::copy_options::recursive |
                                  std::filesystem::copy_options::overwrite_existing,
                              error);
    else
        std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing,
                                   error);
    return !error;
}

void ListFiles(const std::filesystem::path& root, std::vector<std::string>& files) {
    std::error_code error;
    for (auto entry = std::filesystem::recursive_directory_iterator(root, error);
         !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error))
        if (entry->is_regular_file(error))
            files.push_back(px::PathToUtf8(entry->path().lexically_relative(root)));
    std::ranges::sort(files);
}

}  // namespace

PackageNoticesResult CopyPackageNotices(const std::filesystem::path& runtimeShare,
                                        const std::filesystem::path& notices,
                                        const std::vector<std::filesystem::path>& libraries,
                                        const bool requireMap) {
    std::error_code error;
    std::filesystem::create_directories(notices, error);
    if (error) return Failure("PXPKG1319", "Release notice directory could not be created");
    // Always: the engine's licence and inventory, and the delivery contract.
    for (const char* name : {"LICENSE", "THIRD_PARTY_NOTICES.md", "ASSET_PROVENANCE.json",
                             "release-inventory.json"})
        if (std::filesystem::is_regular_file(runtimeShare / name, error) &&
            !Copy(runtimeShare / name, notices / name))
            return Failure("PXPKG1319", std::string("Release notice could not be copied: ") + name);
    if (std::filesystem::is_directory(runtimeShare / "docs/releases", error) &&
        !Copy(runtimeShare / "docs/releases", notices / "docs/releases"))
        return Failure("PXPKG1319", "Release inventory could not be copied: docs/releases");

    const auto mapPath = runtimeShare / "notice-map.json";
    if (!std::filesystem::is_regular_file(mapPath, error)) {
        // Without a map nothing says which licences the libraries need: a
        // release is refused; a development run's loose package goes without.
        if (requireMap)
            return Failure("PXPKG1332", "The runtime has no notice-map.json (share/PrismatiX), so the game's "
                                        "libraries cannot be matched with their licences");
        PackageNoticesResult result;
        ListFiles(notices, result.files);
        return result;
    }
    nlohmann::json map;
    {
        std::ifstream input(mapPath, std::ios::binary);
        map = nlohmann::json::parse(input, nullptr, false);
    }
    if (map.is_discarded() || !map.is_object() || map.value("format", "") != "PrismatiXNoticeMap" ||
        !map.contains("libraries") || !map["libraries"].is_object())
        return Failure("PXPKG1319", "The runtime's notice-map.json could not be read");
    std::map<std::string, std::vector<std::string>> carried;
    for (const auto& [library, ports] : map["libraries"].items()) {
        auto& list = carried[Lower(library)];
        if (ports.is_array())
            for (const auto& port : ports)
                if (port.is_string()) list.push_back(port.get<std::string>());
    }
    std::set<std::string> selected;
    if (map.contains("player") && map["player"].is_array())
        for (const auto& port : map["player"])
            if (port.is_string()) selected.insert(port.get<std::string>());
    for (const auto& library : libraries) {
        const auto name = px::PathToUtf8(library.filename());
        const auto found = carried.find(Lower(name));
        if (found == carried.end() || found->second.empty())
            return Failure("PXPKG1330", name + " ships with the game but the runtime has no licence notice for it");
        selected.insert(found->second.begin(), found->second.end());
    }
    for (const auto& port : selected) {
        // A port name is a folder name: never a path.
        if (port.empty() || port.find_first_of("/\\:") != std::string::npos || port == "." || port == "..")
            return Failure("PXPKG1319", "The runtime's notice-map.json names an invalid notice: " + port);
        const auto source = runtimeShare / "licenses" / px::PathFromUtf8(port);
        if (!std::filesystem::is_directory(source, error))
            return Failure("PXPKG1330", "The runtime has no licence notice for " + port + ", which the game ships");
        if (!Copy(source, notices / "licenses" / px::PathFromUtf8(port)))
            return Failure("PXPKG1319", "Release notice could not be copied: licenses/" + port);
    }
    bool lgpl = false;
    if (map.contains("lgpl") && map["lgpl"].is_array())
        for (const auto& port : map["lgpl"])
            if (port.is_string() && selected.contains(port.get<std::string>())) lgpl = true;
    // Each shipped LGPL library's complete corresponding source.
    if (map.contains("lgpl") && map["lgpl"].is_array())
        for (const auto& port : map["lgpl"]) {
            if (!port.is_string() || !selected.contains(port.get<std::string>())) continue;
            const auto source = runtimeShare / "lgpl-source" / px::PathFromUtf8(port.get<std::string>());
            if (!std::filesystem::is_directory(source, error))
                return Failure("PXPKG1330", "The runtime has no source for " + port.get<std::string>() +
                                                " (share/PrismatiX/lgpl-source), an LGPL library the game ships");
            if (!Copy(source, notices / "lgpl-source" / px::PathFromUtf8(port.get<std::string>())))
                return Failure("PXPKG1319", "Release notice could not be copied: lgpl-source/" + port.get<std::string>());
        }
    for (const char* name : {"NOTICE.txt", "LGPL-SOURCE.txt"}) {
        if (std::string_view(name) == "LGPL-SOURCE.txt" && !lgpl) continue;
        if (!std::filesystem::is_regular_file(runtimeShare / name, error))
            return Failure("PXPKG1330", std::string("The runtime has no ") + name + " for the libraries the game ships");
        if (!Copy(runtimeShare / name, notices / name))
            return Failure("PXPKG1319", std::string("Release notice could not be copied: ") + name);
    }
    if (!Copy(mapPath, notices / "notice-map.json"))
        return Failure("PXPKG1319", "Release notice could not be copied: notice-map.json");
    PackageNoticesResult result;
    ListFiles(notices, result.files);
    return result;
}

}  // namespace px::sdk::detail
