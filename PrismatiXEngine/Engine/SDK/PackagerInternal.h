#pragma once

// Types and helpers shared by the translation units of the native Packager
// (Packager*.cpp). Nothing here is part of the SDK's public surface; see
// Packager.h for that.

#include "Engine/Support/Utf8Path.h"
#include "Engine/SDK/Packager.h"
#include "Engine/SDK/PackageBranding.h"

#include "Engine/Package/PackageManifest.h"
#include "Engine/Package/RuntimeLibraries.h"

#include <psa/crypto.h>
#include <SDL3/SDL.h>
#ifndef PRISMATIX_OFFLINE_SHADER_COMPILER
#define PRISMATIX_OFFLINE_SHADER_COMPILER 1
#endif
#if PRISMATIX_OFFLINE_SHADER_COMPILER
#include <SDL3_shadercross/SDL_shadercross.h>
#endif
// SDL_shadercross links the DirectX Shader Compiler on Windows and x64 Linux.
// Elsewhere (macOS, arm64 Linux) DXIL for Windows comes from an external dxc.
#ifndef PRISMATIX_PACKAGER_LINKED_DXC
#if defined(__APPLE__)
#define PRISMATIX_PACKAGER_LINKED_DXC 0
#else
#define PRISMATIX_PACKAGER_LINKED_DXC 1
#endif
#endif
#include <SDL3_ttf/SDL_ttf.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "Engine/SDK/ContractVersions.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/SourceMap.h"
#include "Engine/Core/SemanticVersion.h"
#include "Engine/SDK/Ui.h"
#include "Engine/SDK/CharacterResources.h"
#include "Engine/SDK/FontIntegrity.h"
#include "Engine/SDK/GameCatalogResources.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace px::sdk::packager {

using Bytes = std::vector<std::uint8_t>;
using Json = nlohmann::json;
using Key = std::array<std::uint8_t, 32>;

constexpr std::size_t kMaxInputs = 1'000'000;

struct ScopedDirectory {
    std::filesystem::path path;
    bool keep = false;

    ~ScopedDirectory() {
        if (keep || path.empty()) return;
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

struct ValidatedInput {
    PackageInput input;
    std::filesystem::path source;
};

struct ArchiveEntry {
    std::string uri;
    std::filesystem::path source;
    Bytes data;
    std::uint64_t size = 0;
    std::string fingerprint;

    [[nodiscard]] bool FileBacked() const { return !source.empty(); }
};

struct CachedArchiveEntry {
    std::string uri;
    std::string fingerprint;
    std::uint64_t offset = 0;
    std::uint64_t rawSize = 0;
    std::uint64_t storedSize = 0;
    std::uint32_t crc = 0;
};

struct ArchiveCache {
    std::filesystem::path archivePath;
    std::unordered_map<std::string, CachedArchiveEntry> entries;
};

struct ValidationResult {
    std::vector<ValidatedInput> inputs;
    std::vector<PackageDiagnostic> diagnostics;
    std::uint64_t deferredMediaCount = 0;
    bool cancelled = false;
};

std::filesystem::path Utf8Path(const std::string_view value);

// What to do about a Packager diagnostic, in one sentence (PackagerHints.cpp);
// empty when the message itself says it. Failed events carry it as `hint`.
std::string_view PackagerHint(std::string_view code);

void AddDiagnostic(std::vector<PackageDiagnostic>& diagnostics, std::string code,
                   std::string message, const bool retryable = false,
                   std::string path = {});

// A bare file name that is portable across Windows and POSIX file systems.
bool PortableExecutableName(const std::string& name);

std::optional<int> JsonInt(const Json& value);

bool IsRequestId(const std::string_view value);

std::string Lower(std::string value);

bool IsStreamingMediaPath(const std::string_view uri);

bool IsAlreadyCompressedMediaPath(const std::string_view uri);

bool IsFingerprint(const std::string_view value);

bool IsSafeUri(const std::string_view uri);

bool CryptoReady();

std::optional<Key> Sha256Bytes(const std::uint8_t* data, const std::size_t size);

std::optional<Key> Sha256Text(const std::string_view text);

std::string Hex(const Key& digest);

int CompressionLevel(const PackageCompression compression);

enum class ArchiveWriteResult {
    Completed,
    InputChanged,
    Failed,
};

std::string ShardArchiveName(const std::uint32_t index,
                             const std::uint32_t count);

struct ShardReuseRecord {
    std::string contentFingerprint;
    std::string archiveFingerprint;
};

using ShardReuseIndex = std::unordered_map<std::string, ShardReuseRecord>;

std::optional<std::string> ShardContentFingerprint(
    const std::string_view archiveName,
    const std::vector<ArchiveEntry>& entries,
    const PackageCompression compression,
    const bool encryption,
    const std::string_view encryptionKey);

std::optional<ShardReuseIndex> LoadShardReuseIndex(
    const std::filesystem::path& previousOutput,
    const std::uint32_t shardCount,
    const PackageCompression compression,
    const bool encryption);

std::optional<ArchiveCache> LoadArchiveCache(
    const std::filesystem::path& previousOutput, const int compressionLevel,
    const std::string_view archiveName, const std::string_view cacheName);

ArchiveWriteResult WriteArchive(const std::filesystem::path& path,
                                const std::vector<ArchiveEntry>& entries,
                                const PackageCompression compression,
                                const bool encryption, const Key& key,
                                const ArchiveCache* cache,
                                std::vector<CachedArchiveEntry>& cacheEntries,
                                std::size_t& reusedEntries,
                                std::string& failure,
                                const std::function<void(std::size_t,
                                                         std::size_t,
                                                         const std::string&)>&
                                    progress);

std::optional<Bytes> ReadFile(const std::filesystem::path& path, const std::uint64_t expectedSize);

std::optional<std::string> ReadTextFile(const std::filesystem::path& path, const std::uint64_t expectedSize);

std::optional<std::string> PlayerUiSceneId(const std::string_view text);

const ArchiveEntry* FindArchiveEntry(const std::vector<ArchiveEntry>& entries,
                                     const std::string_view uri);

std::optional<Bytes> ReadArchiveEntry(const ArchiveEntry& entry,
                                      const std::uint64_t maximumSize =
                                          16ull * 1024ull * 1024ull);

struct CompiledEffects {
    std::vector<detail::PackageCustomEffect> manifests;
    std::vector<ArchiveEntry> artifacts;
    std::set<std::string> sourceAssets;
    std::vector<PackageDiagnostic> diagnostics;
};

CompiledEffects CompileCustomEffects(const std::vector<ArchiveEntry>& entries,
                                     const branding::LayoutPlatform target);

bool Cancelled(const PackageRequest& request);

void Emit(const PackageEventSink& sink, const PackageEvent& event);

void EmitProgress(const PackageRequest& request, const PackageEventSink& sink, std::string phase,
                  const std::uint64_t current, const std::uint64_t total, std::string message);

ValidationResult Validate(const PackageRequest& request,
                          const PackageEventSink& eventSink,
                          const PackageValidationDepth depth =
                              PackageValidationDepth::Structural,
                          const bool deferFingerprintsUntilArchive = false);

}  // namespace px::sdk::packager
