#pragma once

// Whether a WASM Preview can draw a project, by their engine versions: the
// preview's (preview-contract.json engineVersion, px::sdk::kEngineVersion)
// and the project's (its @prisx/prismatix-cli). The rule, shared with the
// authoring SDK's previewCompatibility() (packages/authoring-sdk/src/
// preview-compatibility.ts) and pinned by Contracts/fixtures/
// preview-compatibility.json:
//
//   * the same major.minor line draws: 0.1.0, 0.1.3 and 0.1.0-rc.2 are one
//     line, and patch or prerelease differences are told (info) but shown;
//   * a different major or minor does not, and the diagnostic says which side
//     is older and what to update;
//   * an unknown project version (none sent) is accepted; one that cannot be
//     read is accepted with a warning.
//
// The protocol and schema revisions must still match exactly (PreviewProtocol).

#include "Engine/Diagnostics/Diagnostic.h"

#include <string>
#include <string_view>

namespace px::preview {

enum class OlderSide { None, Preview, Project };

struct PreviewCompatibility {
    bool compatible = true;
    // Empty for identical versions; PXPREVIEW-VERSION-001 (another line,
    // refused), -002 (same line, other patch or prerelease) or -003 (a version
    // that cannot be read).
    std::string code;
    diag::Severity severity = diag::Severity::Info;
    OlderSide older = OlderSide::None;
    std::string message;
    std::string fix;
};

[[nodiscard]] PreviewCompatibility CheckPreviewCompatibility(std::string_view previewVersion,
                                                             std::string_view projectVersion);

[[nodiscard]] std::string_view OlderSideName(OlderSide side);

}  // namespace px::preview
