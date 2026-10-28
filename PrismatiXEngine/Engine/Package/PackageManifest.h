#pragma once

#include "Engine/SDK/Packager.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Runtime-private package wire contract. This header is intentionally outside
// Engine/SDK and is not installed with the Native SDK; authoring integrations
// exchange PackageRequest/PackageEvent instead of depending on Player internals.
namespace px::sdk::detail {

struct PackageArchiveMount {
    std::string file;
    std::string group;
    bool optional = false;
};

struct PackagePersistenceReader {
    std::string keyId;
    std::string secret;
};

struct PackageManifestRoute {
    std::string id;
    std::string sceneId;
    std::string scene;
};

struct PackageEffectUniform {
    std::string name;
    std::string type;
    std::uint32_t slot = 0;
    std::array<float, 4> defaultValue{};
    float minimum = 0.0f;
    float maximum = 1.0f;
};

struct PackageShaderArtifact {
    std::string format;
    std::string asset;
    std::string fingerprint;
};

struct PackageCustomEffect {
    std::string id;
    std::uint32_t schemaRevision = 1;
    std::string targetLayer;
    std::vector<PackageEffectUniform> uniforms;
    std::vector<PackageShaderArtifact> artifacts;
    std::uint32_t samplerCount = 0;
    std::uint32_t uniformBufferCount = 0;
};

struct PackageManifest {
    std::string engineVersion;
    std::string gameId;
    std::string title;
    int width = 1280;
    int height = 720;
    std::string startRuntimeIr;
    std::string sourceMap;
    std::string startRoute;
    std::vector<PackageManifestRoute> routes;
    std::vector<PackageArchiveMount> archives;
    std::vector<PackageSaveMigration> saveMigrations;
    std::vector<std::string> extensions;
    std::vector<PackageCustomEffect> customEffects;
    std::string contentVersion;
    std::uint32_t saveVersion = 1;
    std::string packageFingerprint;
    // Content fingerprints and archive keys identify one build. Persistence
    // uses a stable game-data identity, bounded readers for already shipped
    // build-derived keys, and explicit same-version save ancestry.
    std::string persistenceDataId;
    std::string persistenceKeyId;
    std::vector<PackagePersistenceReader> legacyPersistenceReaders;
    // Explicit same-version save ancestry carried across in-place releases.
    std::vector<std::string> compatibleSaveFingerprints;
    bool encrypted = false;
    std::string archiveKey;
    std::string publisherPublicKey;
    std::string graphicsTier = "basic";
    // A development Play package (PackageRequest::looseContent): it has no
    // archives, and the Player reads content from the folders `prismatix run`
    // lists in PRISMATIX_CONTENT_FALLBACK, plus its own Content folder.
    bool looseContent = false;
};

struct PackageManifestParseResult {
    PackageManifest manifest;
    std::vector<PackageDiagnostic> diagnostics;

    [[nodiscard]] bool Valid() const { return diagnostics.empty(); }
};

[[nodiscard]] PackageManifestParseResult ParsePackageManifest(
    std::string_view json);
[[nodiscard]] std::string SerializePackageManifest(
    const PackageManifest& manifest);

// Package/runtime-identity.json: the Player and runtime libraries a
// distribution was packed with, hashed as the Packager received them, before
// branding, the platform layout or code signing changed the shipped bytes. A
// content-only overlay compares this record instead of the shipped binaries,
// which an engine folder, a branded executable or a signature makes differ
// from the Player that built the overlay.
inline constexpr std::string_view kRuntimeIdentityUri =
    "Package/runtime-identity.json";

struct PackageRuntimeFile {
    std::string file;    // file name, without directories
    std::string sha256;  // lowercase hex
    friend bool operator==(const PackageRuntimeFile&,
                           const PackageRuntimeFile&) = default;
};

struct PackageRuntimeIdentity {
    PackageRuntimeFile player;
    // Where the layout put the Player, relative to the distribution root
    // ("Hikari.exe", "Hikari.app/Contents/MacOS/Hikari").
    std::string executable;
    std::vector<PackageRuntimeFile> libraries;  // sorted by file name
    friend bool operator==(const PackageRuntimeIdentity&,
                           const PackageRuntimeIdentity&) = default;
};

// nullopt for anything but a complete, canonical revision 1 record.
[[nodiscard]] std::optional<PackageRuntimeIdentity> ParsePackageRuntimeIdentity(
    std::string_view json);
[[nodiscard]] std::string SerializePackageRuntimeIdentity(
    const PackageRuntimeIdentity& identity);

}  // namespace px::sdk::detail
