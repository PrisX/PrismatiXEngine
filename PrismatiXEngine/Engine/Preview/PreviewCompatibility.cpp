#include "Engine/Preview/PreviewCompatibility.h"

#include <charconv>
#include <optional>
#include <vector>

namespace px::preview {
namespace {

struct Version {
    std::uint64_t major = 0, minor = 0, patch = 0;
    std::vector<std::string> prerelease;
};

std::optional<std::uint64_t> Number(const std::string_view text) {
    if (text.empty() || (text.size() > 1 && text.front() == '0')) return std::nullopt;
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

// major.minor.patch[-prerelease][+build], an optional leading v.
std::optional<Version> Parse(std::string_view text) {
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) text.remove_prefix(1);
    if (const auto plus = text.find('+'); plus != std::string_view::npos) text = text.substr(0, plus);
    std::string_view pre;
    if (const auto dash = text.find('-'); dash != std::string_view::npos) {
        pre = text.substr(dash + 1);
        text = text.substr(0, dash);
        if (pre.empty()) return std::nullopt;
    }
    Version version;
    std::uint64_t* parts[] = {&version.major, &version.minor, &version.patch};
    for (int index = 0; index < 3; ++index) {
        const auto dot = text.find('.');
        if ((index < 2) == (dot == std::string_view::npos)) return std::nullopt;
        const auto value = Number(text.substr(0, dot));
        if (!value) return std::nullopt;
        *parts[index] = *value;
        text = index < 2 ? text.substr(dot + 1) : std::string_view{};
    }
    while (!pre.empty()) {
        const auto dot = pre.find('.');
        const auto part = pre.substr(0, dot);
        if (part.empty()) return std::nullopt;
        version.prerelease.emplace_back(part);
        pre = dot == std::string_view::npos ? std::string_view{} : pre.substr(dot + 1);
    }
    return version;
}

// SemVer precedence.
int Compare(const Version& a, const Version& b) {
    for (const auto [x, y] : {std::pair{a.major, b.major}, std::pair{a.minor, b.minor}, std::pair{a.patch, b.patch}})
        if (x != y) return x < y ? -1 : 1;
    // A release is newer than its prereleases (0.1.0 > 0.1.0-rc.2).
    if (a.prerelease.empty() && b.prerelease.empty()) return 0;
    if (a.prerelease.empty()) return 1;
    if (b.prerelease.empty()) return -1;
    for (std::size_t index = 0; index < std::max(a.prerelease.size(), b.prerelease.size()); ++index) {
        if (index >= a.prerelease.size()) return -1;
        if (index >= b.prerelease.size()) return 1;
        const auto& x = a.prerelease[index];
        const auto& y = b.prerelease[index];
        if (x == y) continue;
        const auto nx = Number(x);
        const auto ny = Number(y);
        if (nx && ny) return *nx < *ny ? -1 : 1;
        if (nx) return -1;
        if (ny) return 1;
        return x < y ? -1 : 1;
    }
    return 0;
}

std::string Line(const Version& version) {
    return std::to_string(version.major) + "." + std::to_string(version.minor);
}

}  // namespace

std::string_view OlderSideName(const OlderSide side) {
    switch (side) {
        case OlderSide::Preview: return "preview";
        case OlderSide::Project: return "project";
        case OlderSide::None: break;
    }
    return "none";
}

PreviewCompatibility CheckPreviewCompatibility(const std::string_view previewVersion,
                                               const std::string_view projectVersion) {
    PreviewCompatibility result;
    if (projectVersion.empty()) return result;
    const auto preview = Parse(previewVersion);
    const auto project = Parse(projectVersion);
    if (!preview || !project) {
        result.code = "PXPREVIEW-VERSION-003";
        result.severity = diag::Severity::Warning;
        result.message = "The engine version of the " + std::string(!preview ? "preview" : "project") +
                         " cannot be read (" + std::string(!preview ? previewVersion : projectVersion) +
                         "): the project is shown, but the preview may differ from the Player.";
        result.fix = !preview ? "Rebuild the preview (pnpm run build:wasm-preview) so preview-contract.json names its engine version."
                              : "Set the project's @prisx/prismatix-cli to a released version such as 0.1.0.";
        return result;
    }
    const std::string previewText(previewVersion);
    const std::string projectText(projectVersion);
    if (preview->major != project->major || preview->minor != project->minor) {
        const bool previewOlder = std::pair{preview->major, preview->minor} < std::pair{project->major, project->minor};
        result.compatible = false;
        result.code = "PXPREVIEW-VERSION-001";
        result.severity = diag::Severity::Error;
        result.older = previewOlder ? OlderSide::Preview : OlderSide::Project;
        if (previewOlder) {
            result.message = "The preview is engine " + previewText + ", older than this project's " + projectText +
                             ": it cannot draw the project.";
            result.fix = "Update the preview (the editor's bundled engine, or the engine checkout it comes from) to engine " + Line(*project) +
                         ".";
        } else {
            result.message = "This project uses engine " + projectText + ", older than the preview's " + previewText +
                             ": the preview cannot draw it.";
            result.fix = "Update the project's PrismatiX packages (@prisx/prismatix-cli and the rest) to " +
                         Line(*preview) + ".x, or open it with an editor that bundles engine " + Line(*project) + ".";
        }
        return result;
    }
    const int order = Compare(*preview, *project);
    if (order == 0) return result;
    result.code = "PXPREVIEW-VERSION-002";
    result.severity = diag::Severity::Info;
    result.older = order < 0 ? OlderSide::Preview : OlderSide::Project;
    result.message = "The preview is engine " + previewText + " and this project " + projectText + ": the same " +
                     Line(*preview) + " line, so it is shown; the " + std::string(OlderSideName(result.older)) +
                     " is older.";
    result.fix = order < 0 ? "If something looks different from the Player, update the preview's engine to " +
                                 projectText + "."
                           : "If something looks different from the Player, update the project's PrismatiX packages to " +
                                 previewText + ".";
    return result;
}

}  // namespace px::preview
