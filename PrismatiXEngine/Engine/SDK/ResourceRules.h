// Checks shared by the SDK's project resource parsers (CharacterResources,
// GameCatalogResources, Motion and Portrait): one definition of what a
// resource id and a project-relative path may look like.
#pragma once

#include <cctype>
#include <cstddef>
#include <string_view>

namespace px::sdk::rules {

// The project manifest (project.pxproj) a resource parser reads its asset
// list from, and how many assets that list may hold.
inline constexpr std::size_t kMaxProjectManifestBytes = 16 * 1024 * 1024;
inline constexpr std::size_t kMaxProjectAssets = 1'000'000;

// A UUID in its canonical 8-4-4-4-12 hexadecimal form.
inline bool IsUuidText(const std::string_view value) {
    if (value.size() != 36 || value[8] != '-' || value[13] != '-' || value[18] != '-' || value[23] != '-') {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (index == 8 || index == 13 || index == 18 || index == 23) continue;
        if (std::isxdigit(static_cast<unsigned char>(value[index])) == 0) return false;
    }
    return true;
}

// A project-relative path of at most 4,096 bytes: '/'-separated components,
// none of them empty, "." or "..", and no '\\' or ':' anywhere.
inline bool IsSafeRelativeUri(const std::string_view uri) {
    if (uri.empty() || uri.size() > 4096 || uri.front() == '/' || uri.find('\\') != std::string_view::npos ||
        uri.find(':') != std::string_view::npos) {
        return false;
    }
    std::size_t start = 0;
    while (start < uri.size()) {
        const auto end = uri.find('/', start);
        const auto component = uri.substr(start, end == std::string_view::npos ? uri.size() - start : end - start);
        if (component.empty() || component == "." || component == "..") return false;
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return true;
}

}  // namespace px::sdk::rules
