#pragma once

#include "Engine/Package/PackageManifest.h"
#include "Engine/SDK/Packager.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace px::io {

inline constexpr std::string_view kPackageOverlayPrefix =
    "__prismatix_overlay__/";
inline constexpr std::string_view kPackageOverlayManifestUri =
    "__prismatix_overlay__/manifest.json";
inline constexpr std::string_view kPackageOverlayTargetManifestUri =
    "__prismatix_overlay__/target-manifest.json";
inline constexpr std::string_view kPackageOverlayTargetIndexUri =
    "__prismatix_overlay__/target-content-index.json";
inline constexpr std::string_view kPackageOverlaySignatureUri =
    "__prismatix_overlay__/signature.bin";

struct PackageContentVerification {
    bool valid = false;
    std::string error;
    std::uint64_t resources = 0;
    std::uint64_t rawBytes = 0;
    std::uint64_t archives = 0;
};

using PackageVerificationProgress =
    std::function<void(std::uint64_t current, std::uint64_t total,
                       std::uint64_t rawBytes)>;

// Checks the packaged resource inventory against every mounted PDX entry.
// This is an integrity check, not signature/authenticity verification.
[[nodiscard]] PackageContentVerification VerifyPackageContents(
    const std::filesystem::path& distribution,
    const PackageVerificationProgress& onProgress = {},
    std::stop_token stop = {});

// The file name of the game's update in Package/updates. Each update is
// cumulative (built against the released base) and replaces the previous one
// by taking its name; other .pdx files there are optional packs.
inline constexpr std::string_view kPackageUpdateFileName = "update.pdx";

// When an overlay must carry a publisher signature.
enum class OverlaySignaturePolicy {
    // As the Player loads overlays: exactly when the base package pins a
    // publisher public key (the game was packed with --publisher-key).
    // Otherwise an unsigned overlay loads; a signed one still needs a key.
    Player,
    // Always (verify-overlay --require-signature).
    Required,
};

struct PackageOverlayVerification {
    bool valid = false;
    std::string error;
    std::string targetManifestJson;
    std::string targetContentIndexJson;
    std::string optionalPackId;
    std::vector<std::string> tombstones;
    // Every added or changed resource, sorted.
    std::vector<std::string> changedUris;
    std::uint64_t changedResources = 0;
    std::uint64_t changedRawBytes = 0;
};

// Verifies an exact-base-metadata PDX overlay before its entries or target
// manifest are used: its signature under `policy`, the exact base and target
// documents, and every changed payload. It does not rehash the base PDX data.
[[nodiscard]] PackageOverlayVerification VerifyPackageOverlay(
    const std::filesystem::path& distribution,
    const std::filesystem::path& overlayPath,
    OverlaySignaturePolicy policy = OverlaySignaturePolicy::Player);

// The same against base documents held in memory: an optional pack built on
// a verified update uses that update's target documents as its base.
[[nodiscard]] PackageOverlayVerification VerifyPackageOverlayFromDocuments(
    std::string_view baseManifestJson,
    std::string_view baseContentIndexJson,
    const std::filesystem::path& overlayPath,
    OverlaySignaturePolicy policy = OverlaySignaturePolicy::Player);

struct PackageOverlayBuildResult {
    bool created = false;
    bool planned = false;
    std::string error;
    std::uint64_t changedResources = 0;
    std::uint64_t removedResources = 0;
    std::uint64_t changedRawBytes = 0;
    std::vector<sdk::PackageDiagnostic> diagnostics;
};

struct PackageOverlayMount {
    std::filesystem::path path;
    std::vector<std::string> tombstones;
};

struct PackageOverlaySet {
    bool valid = false;
    std::string error;
    // The manifest the game runs with: the update's target manifest with each
    // applied optional pack's changes merged in. Empty when nothing mounts.
    std::optional<sdk::detail::PackageManifest> targetManifest;
    // In load order: the update, then optional packs by ascending ID.
    std::vector<PackageOverlayMount> mounts;
    bool updateApplied = false;
    // The base, or the update's target when one applies.
    std::string mainPackageFingerprint;
    std::vector<std::string> optionalPackIds;  // applied, in load order
    // "<file>: <why it was not loaded>" for every candidate left out.
    std::vector<std::string> ignored;
};

// Resolves what the Player mounts from a dedicated updates directory. An
// absent directory means no update.
//
// - Package/updates/update.pdx is the game's update: verified against the
//   installed base under OverlaySignaturePolicy::Player.
// - Each enabled optional pack ID (applied in ascending ID order) selects the
//   one optional pack with that ID built against the update's target (or
//   against the base when no update applies). A pack built against the base
//   still applies after an update unless the update changed a resource or
//   manifest field the pack also changes; it is then left out until it is
//   rebuilt against the update.
// - A later pack replaces what an earlier one set: the same resource, route,
//   effect or start setting.
// Invalid, stale and ambiguous candidates are left out and listed in
// `ignored`; the rest still load. An excluded path (a file being verified in
// place) is skipped.
[[nodiscard]] PackageOverlaySet ResolvePackageOverlays(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& updatesDirectory,
    const std::vector<std::string>& enabledOptionalPackIds = {},
    const std::filesystem::path& excludedOverlayPath = {});

// The target documents of `updateOverlay` once it verifies, as an update,
// against the installed base: the base an optional pack for that update is
// built on.
struct PackageUpdateDocuments {
    bool valid = false;
    std::string error;
    std::string manifestJson;
    std::string contentIndexJson;
};
[[nodiscard]] PackageUpdateDocuments VerifyPackageUpdate(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& updateOverlay);

using PackageOverlayBuildProgress = std::function<void(
    std::string_view phase, std::uint64_t current, std::uint64_t total,
    std::uint64_t rawBytes)>;

// Builds one content-only overlay from two complete distributions. Both are
// fully verified first, and non-content runtime files must match exactly.
// The output must be a new absolute .pdx path outside either distribution.
// A base that pins a publisher key needs `signingKeyFile`; otherwise signing
// is optional.
[[nodiscard]] PackageOverlayBuildResult CreatePackageOverlay(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& targetDistribution,
    const std::filesystem::path& outputPath,
    const PackageOverlayBuildProgress& onProgress = {},
    const std::filesystem::path& signingKeyFile = {},
    std::string_view optionalPackId = {});

// Creates a content-only overlay directly from a fully validated artifact
// plan. The caller must plan with AllInputs so unchanged artifact sources are
// checked before publication; changed file bytes are checked again by the
// streaming writer. The base runtime must match playerExecutable exactly.
// An update is always built against the installed base. An optional pack may
// name `updateOverlay`, the update it sits on: its verified target documents
// become the pack's exact base. planOnly performs full input/base preflight
// and returns a changed resource inventory without creating a staging
// directory or output PDX.
[[nodiscard]] PackageOverlayBuildResult CreatePackageOverlayFromPlan(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& artifactRoot,
    const sdk::PackagePlanResult& plan,
    const std::filesystem::path& playerExecutable,
    const std::filesystem::path& outputPath,
    const PackageOverlayBuildProgress& onProgress = {},
    const std::filesystem::path& signingKeyFile = {},
    std::string_view optionalPackId = {},
    const std::filesystem::path& updateOverlay = {},
    bool planOnly = false);

// Plans a fully verified artifact and verifies the independent base PDX shards
// at the same time. Both checks must finish before an overlay can be written;
// the base metadata and archive file stamps are pinned through publication.
[[nodiscard]] PackageOverlayBuildResult CreatePackageOverlayFromRequest(
    const std::filesystem::path& baseDistribution,
    const sdk::PackageRequest& request,
    const std::filesystem::path& outputPath,
    const sdk::PackageEventSink& onPackageEvent = {},
    const PackageOverlayBuildProgress& onProgress = {},
    const std::filesystem::path& signingKeyFile = {},
    std::string_view optionalPackId = {},
    const std::filesystem::path& updateOverlay = {},
    bool planOnly = false);

}  // namespace px::io
