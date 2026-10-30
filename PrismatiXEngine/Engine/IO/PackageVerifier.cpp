#include "Engine/IO/PackageVerifier.h"

#include "Engine/IO/Archive.h"
#include "Engine/IO/Crypto.h"
#include "Engine/IO/FileIdentity.h"
#include "Engine/IO/OverlaySignature.h"
#include "Engine/IO/VFS.h"
#include "Engine/Package/PackageManifest.h"
#include "Engine/Package/RuntimeLibraries.h"
#include "Engine/SDK/Packager.h"
#include "Engine/Support/Utf8Path.h"

#include <psa/crypto.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace px::io {
namespace {

using Json = nlohmann::json;

struct IndexedResource {
    std::string uri;
    std::string fingerprint;
    std::uint64_t size = 0;
    std::string archive;
};

struct BaseArchiveStamp {
    std::string name;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modified;
    bool operator==(const BaseArchiveStamp&) const = default;
};

#ifdef _WIN32
struct BaseArchiveReadLock {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit BaseArchiveReadLock(HANDLE value) : handle(value) {}
    BaseArchiveReadLock(const BaseArchiveReadLock&) = delete;
    BaseArchiveReadLock& operator=(const BaseArchiveReadLock&) = delete;
    BaseArchiveReadLock(BaseArchiveReadLock&& other) noexcept
        : handle(std::exchange(other.handle, INVALID_HANDLE_VALUE)) {}
    BaseArchiveReadLock& operator=(BaseArchiveReadLock&& other) noexcept {
        if (this != &other) {
            if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
            handle = std::exchange(other.handle, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    ~BaseArchiveReadLock() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
#endif

struct PreverifiedOverlayBase {
    std::filesystem::path directory;
    std::string manifest;
    std::string index;
    std::vector<BaseArchiveStamp> archives;
    PackageContentVerification contents;
    std::string error;
#ifdef _WIN32
    std::vector<BaseArchiveReadLock> readLocks;
#endif
};

PackageContentVerification Fail(std::string message) {
    return {.error = std::move(message)};
}

std::optional<std::string> ReadBoundedRegularFile(
    const std::filesystem::path& path, const std::uintmax_t limit) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::is_regular_file(status) ||
        std::filesystem::is_symlink(status)) return std::nullopt;
    const auto length = std::filesystem::file_size(path, error);
    if (error || length == 0 || length > limit ||
        length > static_cast<std::uintmax_t>(
            (std::numeric_limits<std::streamsize>::max)())) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::string value(static_cast<std::size_t>(length), '\0');
    if (!input.read(value.data(), static_cast<std::streamsize>(length)))
        return std::nullopt;
    return value;
}

std::optional<std::vector<BaseArchiveStamp>> BaseArchiveStamps(
    const std::filesystem::path& directory,
    const std::string_view manifestText) {
    const auto parsed = sdk::detail::ParsePackageManifest(manifestText);
    if (!parsed.Valid()) return std::nullopt;
    std::vector<BaseArchiveStamp> result;
    result.reserve(parsed.manifest.archives.size());
    for (const auto& mount : parsed.manifest.archives) {
        const auto path = directory / px::PathFromUtf8(mount.file);
        std::error_code error;
        const auto status = std::filesystem::symlink_status(path, error);
        if (error || !std::filesystem::is_regular_file(status) ||
            std::filesystem::is_symlink(status)) return std::nullopt;
        const auto size = std::filesystem::file_size(path, error);
        if (error) return std::nullopt;
        const auto modified = std::filesystem::last_write_time(path, error);
        if (error) return std::nullopt;
        result.push_back({mount.file, size, modified});
    }
    return result;
}

#ifdef _WIN32
std::optional<std::vector<BaseArchiveReadLock>> LockBaseArchives(
    const std::filesystem::path& directory,
    const std::string_view manifestText) {
    const auto parsed = sdk::detail::ParsePackageManifest(manifestText);
    if (!parsed.Valid()) return std::nullopt;
    std::vector<BaseArchiveReadLock> locks;
    locks.reserve(parsed.manifest.archives.size());
    for (const auto& mount : parsed.manifest.archives) {
        const auto path = directory / px::PathFromUtf8(mount.file);
        const auto handle = CreateFileW(
            path.c_str(), FILE_READ_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
        locks.emplace_back(handle);
    }
    return locks;
}
#endif

bool LowerFingerprint(const std::string_view value) {
    return value.size() == 64 &&
        std::ranges::all_of(value, [](const unsigned char byte) {
            return std::isdigit(byte) || (byte >= 'a' && byte <= 'f');
        });
}

bool ValidOptionalPackId(const std::string_view value) {
    return !value.empty() && value.size() <= 64 &&
        std::ranges::all_of(value, [](const unsigned char byte) {
            return (byte >= 'a' && byte <= 'z') ||
                   (byte >= '0' && byte <= '9') || byte == '-';
        });
}

unsigned VerificationWorkers(const std::size_t archives, const bool encrypted) {
    // Legacy encrypted+compressed entries still use a whole-entry buffer.
    // Never multiply that allocation across archive workers.
    if (encrypted) return archives == 0 ? 0 : 1;
    unsigned workers = std::min<unsigned>(4, std::thread::hardware_concurrency());
    if (workers == 0) workers = 1;
#ifdef _WIN32
    char* configuredStorage = nullptr;
    std::size_t configuredSize = 0;
    _dupenv_s(&configuredStorage, &configuredSize,
              "PRISMATIX_PACKAGE_VERIFY_WORKERS");
    const char* configured = configuredStorage;
#else
    const char* configured = std::getenv("PRISMATIX_PACKAGE_VERIFY_WORKERS");
#endif
    if (configured) {
        unsigned requested = 0;
        const auto end = configured + std::strlen(configured);
        const auto parsed = std::from_chars(configured, end, requested);
        if (parsed.ec == std::errc{} && parsed.ptr == end &&
            requested >= 1 && requested <= 8)
            workers = requested;
    }
#ifdef _WIN32
    std::free(configuredStorage);
#endif
    return static_cast<unsigned>(std::min<std::size_t>(workers, archives));
}

bool EnsureVerificationCryptoInitialized() {
    // Some distributions build Mbed TLS without MBEDTLS_THREADING_C. Its
    // process-global RNG/key-store initialization must never race between
    // archive workers, even though each SHA operation has its own context.
    static const bool initialized = psa_crypto_init() == PSA_SUCCESS;
    return initialized;
}

std::optional<std::string> FingerprintStream(
    SeekableReadStream& stream,
    const std::optional<std::uint32_t> expectedCrc = std::nullopt) {
    if (!EnsureVerificationCryptoInitialized()) return std::nullopt;
    psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&operation, PSA_ALG_SHA_256) != PSA_SUCCESS)
        return std::nullopt;
    std::array<std::uint8_t, 64 * 1024> buffer{};
    std::uint64_t remaining = stream.Size();
    std::uint32_t crc = 0xffffffffu;
    while (remaining > 0) {
        const auto requested = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        const auto received = stream.Read(buffer.data(), requested);
        if (received == 0 || received > requested || stream.Failed() ||
            psa_hash_update(&operation, buffer.data(), received) != PSA_SUCCESS) {
            psa_hash_abort(&operation);
            return std::nullopt;
        }
        if (expectedCrc)
            crc = crypto::UpdateCrc32(crc, buffer.data(), received);
        remaining -= received;
    }
    if (stream.Failed() || (expectedCrc && ~crc != *expectedCrc)) {
        psa_hash_abort(&operation);
        return std::nullopt;
    }
    std::array<std::uint8_t, 32> digest{};
    std::size_t length = 0;
    if (psa_hash_finish(&operation, digest.data(), digest.size(), &length) !=
            PSA_SUCCESS || length != digest.size()) {
        psa_hash_abort(&operation);
        return std::nullopt;
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string value;
    value.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        value.push_back(hex[byte >> 4]);
        value.push_back(hex[byte & 15]);
    }
    return value;
}

std::optional<std::string> FingerprintText(const std::string_view value) {
    if (!EnsureVerificationCryptoInitialized()) return std::nullopt;
    std::array<std::uint8_t, 32> digest{};
    std::size_t size = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256,
                         reinterpret_cast<const std::uint8_t*>(value.data()),
                         value.size(), digest.data(), digest.size(), &size) !=
            PSA_SUCCESS || size != digest.size()) return std::nullopt;
    constexpr char hex[] = "0123456789abcdef";
    std::string fingerprint;
    fingerprint.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        fingerprint.push_back(hex[byte >> 4]);
        fingerprint.push_back(hex[byte & 15]);
    }
    return fingerprint;
}

std::optional<std::string> ReadBoundedArchiveText(
    const Archive& archive, const std::string_view name,
    const std::uint64_t limit) {
    const auto found = std::ranges::find_if(
        archive.Entries(), [name](const Archive::Entry& entry) {
            return entry.name == name;
        });
    if (found == archive.Entries().end() || found->rawSize == 0 ||
        found->rawSize > limit) return std::nullopt;
    const auto bytes = archive.Read(name);
    if (!bytes || bytes->size() != found->rawSize) return std::nullopt;
    return std::string(bytes->begin(), bytes->end());
}

std::optional<std::map<std::string, IndexedResource>> ParseIndexedResources(
    const std::string_view text, const sdk::detail::PackageManifest& manifest) {
    const Json index = Json::parse(text, nullptr, false);
    if (!index.is_object() || !index.contains("format") ||
        !index["format"].is_string() ||
        index["format"] != "PrismatiXContentIndex" ||
        !index.contains("schemaRevision") ||
        !index["schemaRevision"].is_number_integer() ||
        index["schemaRevision"] != 1 ||
        !index.contains("gameId") || !index["gameId"].is_string() ||
        index["gameId"] != manifest.gameId ||
        !index.contains("packageFingerprint") ||
        !index["packageFingerprint"].is_string() ||
        index["packageFingerprint"] != manifest.packageFingerprint ||
        !index.contains("entries") || !index["entries"].is_array() ||
        index["entries"].empty() || index["entries"].size() > 1'000'000)
        return std::nullopt;
    std::set<std::string> archives;
    for (const auto& mount : manifest.archives) archives.insert(mount.file);
    std::map<std::string, IndexedResource> entries;
    std::string previous;
    for (const auto& value : index["entries"]) {
        if (!value.is_object() || !value.contains("uri") ||
            !value["uri"].is_string() || !value.contains("fingerprint") ||
            !value["fingerprint"].is_string() || !value.contains("size") ||
            !value["size"].is_number_unsigned() ||
            !value.contains("archive") || !value["archive"].is_string())
            return std::nullopt;
        IndexedResource resource{value["uri"].get<std::string>(),
                                 value["fingerprint"].get<std::string>(),
                                 value["size"].get<std::uint64_t>(),
                                 value["archive"].get<std::string>()};
        const auto normalized = VFS::NormalizeVirtualPath(resource.uri);
        if (!normalized || *normalized != resource.uri ||
            resource.uri.size() > 4096 || resource.uri <= previous ||
            resource.uri.starts_with(kPackageOverlayPrefix) ||
            !LowerFingerprint(resource.fingerprint) ||
            resource.size > 8ull * 1024ull * 1024ull * 1024ull ||
            !archives.contains(resource.archive) ||
            !entries.emplace(resource.uri, resource).second)
            return std::nullopt;
        previous = resource.uri;
    }
    return entries;
}

std::optional<std::string> FingerprintRegularFile(
    const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::is_regular_file(status) ||
        std::filesystem::is_symlink(status) ||
        !EnsureVerificationCryptoInitialized()) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    psa_hash_operation_t digest = PSA_HASH_OPERATION_INIT;
    if (!input || psa_hash_setup(&digest, PSA_ALG_SHA_256) != PSA_SUCCESS)
        return std::nullopt;
    std::array<std::uint8_t, 64 * 1024> buffer{};
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()),
                   static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0 && psa_hash_update(&digest, buffer.data(),
                                         static_cast<std::size_t>(count)) !=
                             PSA_SUCCESS) {
            psa_hash_abort(&digest);
            return std::nullopt;
        }
    }
    if (!input.eof()) {
        psa_hash_abort(&digest);
        return std::nullopt;
    }
    std::array<std::uint8_t, 32> hash{};
    std::size_t size = 0;
    if (psa_hash_finish(&digest, hash.data(), hash.size(), &size) !=
            PSA_SUCCESS || size != hash.size()) {
        psa_hash_abort(&digest);
        return std::nullopt;
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string fingerprint;
    fingerprint.reserve(64);
    for (const auto byte : hash) {
        fingerprint.push_back(hex[byte >> 4]);
        fingerprint.push_back(hex[byte & 15]);
    }
    return fingerprint;
}

bool IsOverlayMetadataFile(const std::string_view uri) {
    return uri == ".prismatix-output.json" ||
           uri == "Package/manifest.json" ||
           uri == "Package/content-index.json" ||
           uri == "Package/archive-shards.json" ||
           uri == "Package/cli-package-provenance.json" ||
           uri == "Package/entry-cache.json" ||
           (uri.starts_with("Package/entry-cache-") &&
            uri.ends_with(".json"));
}

// Package/runtime-identity.json of a distribution's data root. Distributions
// packed before the record existed have none; a damaged one is Invalid and
// never matches.
struct RecordedRuntime {
    enum class State { Absent, Invalid, Present } state = State::Absent;
    sdk::detail::PackageRuntimeIdentity identity;
};

RecordedRuntime ReadRecordedRuntime(const std::filesystem::path& root) {
    const auto path =
        root / px::PathFromUtf8(sdk::detail::kRuntimeIdentityUri);
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (status.type() == std::filesystem::file_type::not_found)
        return {};
    const auto text = ReadBoundedRegularFile(path, 256ull * 1024ull);
    auto identity = text ? sdk::detail::ParsePackageRuntimeIdentity(*text)
                         : std::nullopt;
    if (!identity) return {.state = RecordedRuntime::State::Invalid};
    return {.state = RecordedRuntime::State::Present,
            .identity = std::move(*identity)};
}

// The data-root files the record identifies: the laid-out Player when it sits
// in the data root (flat layouts) and the runtime libraries beside it or in
// lib/ (Linux). Branding and code signing change their bytes, so two
// distributions with the same record compare the record, not these files.
bool RecordedRuntimeBinary(const std::string_view uri,
                           const sdk::detail::PackageRuntimeIdentity& runtime) {
    if (uri == runtime.executable || uri == runtime.player.file) return true;
    const auto name = uri.starts_with("lib/") ? uri.substr(4) : uri;
    if (name.find('/') != std::string_view::npos) return false;
    return std::ranges::any_of(runtime.libraries, [&](const auto& library) {
        return library.file == name;
    });
}

std::optional<std::map<std::string, std::string>> StaticDistributionFiles(
    const std::filesystem::path& root,
    const sdk::detail::PackageManifest& manifest,
    const sdk::detail::PackageRuntimeIdentity* recordedRuntime = nullptr) {
    std::set<std::string> archives;
    for (const auto& mount : manifest.archives) archives.insert(mount.file);
    std::map<std::string, std::string> files;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(root, error);
    if (error) return std::nullopt;
    const std::filesystem::recursive_directory_iterator end;
    for (; iterator != end; iterator.increment(error)) {
        if (error) return std::nullopt;
        const auto status = std::filesystem::symlink_status(
            iterator->path(), error);
        if (error || std::filesystem::is_symlink(status)) return std::nullopt;
        if (std::filesystem::is_directory(status)) continue;
        if (!std::filesystem::is_regular_file(status)) return std::nullopt;
        const auto uri = px::PathToUtf8(
            iterator->path().lexically_relative(root));
        if (archives.contains(uri) || IsOverlayMetadataFile(uri) ||
            (recordedRuntime && RecordedRuntimeBinary(uri, *recordedRuntime)))
            continue;
        const auto fingerprint = FingerprintRegularFile(iterator->path());
        if (!fingerprint || !files.emplace(uri, *fingerprint).second)
            return std::nullopt;
    }
    return error ? std::nullopt
                 : std::optional<std::map<std::string, std::string>>{
                       std::move(files)};
}

bool ExistingDirectoryIsWithin(const std::filesystem::path& child,
                               const std::filesystem::path& parent) {
    for (auto current = child; !current.empty();) {
        if (SameFile(current, parent).value_or(false))
            return true;
        const auto next = current.parent_path();
        if (next == current) break;
        current = next;
    }
    return false;
}

struct OwnedOverlayStage {
    std::filesystem::path path;
    bool created = false;
    ~OwnedOverlayStage() {
        if (!created) return;
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// A shared library by its file name, for files already in a distribution.
// The Player's own set comes from its imports (PlayerRuntimeLibraries), the
// same set the Packager copies.
bool SharedLibraryName(const std::filesystem::path& path) {
    std::string name = px::PathToUtf8(path.filename());
    std::ranges::transform(name, name.begin(), [](const unsigned char byte) {
        return static_cast<char>(std::tolower(byte));
    });
#ifdef _WIN32
    return name.ends_with(".dll");
#elif defined(__APPLE__)
    return name.ends_with(".dylib");
#else
    return name.ends_with(".so") || name.find(".so.") != std::string::npos;
#endif
}

// The file names of the libraries the Player loads from its folder.
std::optional<std::set<std::string>> PlayerLibraryNames(
    const std::filesystem::path& playerExecutable) {
    const auto derived = sdk::detail::PlayerRuntimeLibraries(playerExecutable);
    if (!derived.Valid()) return std::nullopt;
    std::set<std::string> names;
    for (const auto& library : derived.libraries)
        names.insert(px::PathToUtf8(library.filename()));
    return names;
}

#ifdef _WIN32
struct LockedRuntimeInputs {
    std::set<std::string> baseNames;
    std::set<std::string> playerNames;
    std::vector<BaseArchiveReadLock> readLocks;
};

std::optional<std::set<std::string>> StaticDistributionFileNames(
    const std::filesystem::path& root,
    const sdk::detail::PackageManifest& manifest) {
    std::set<std::string> archives;
    for (const auto& mount : manifest.archives) archives.insert(mount.file);
    std::set<std::string> names;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(root, error);
    if (error) return std::nullopt;
    for (; iterator != std::filesystem::recursive_directory_iterator();
         iterator.increment(error)) {
        if (error) return std::nullopt;
        const auto status = std::filesystem::symlink_status(iterator->path(), error);
        if (error || std::filesystem::is_symlink(status)) return std::nullopt;
        if (std::filesystem::is_directory(status)) continue;
        if (!std::filesystem::is_regular_file(status)) return std::nullopt;
        const auto name = px::PathToUtf8(iterator->path().lexically_relative(root));
        if (archives.contains(name) || IsOverlayMetadataFile(name)) continue;
        if (!names.insert(name).second) return std::nullopt;
    }
    return error ? std::nullopt : std::optional{std::move(names)};
}

std::optional<std::set<std::string>> PlayerRuntimeFileNames(
    const std::filesystem::path& playerExecutable) {
    auto names = PlayerLibraryNames(playerExecutable);
    if (!names) return std::nullopt;
    names->insert(px::PathToUtf8(playerExecutable.filename()));
    return names;
}

std::optional<LockedRuntimeInputs> LockRuntimeInputs(
    const std::filesystem::path& base,
    const sdk::detail::PackageManifest& manifest,
    const std::filesystem::path& playerExecutable) {
    auto baseNames = StaticDistributionFileNames(base, manifest);
    auto playerNames = PlayerRuntimeFileNames(playerExecutable);
    if (!baseNames || !playerNames) return std::nullopt;
    LockedRuntimeInputs held{.baseNames = std::move(*baseNames),
                             .playerNames = std::move(*playerNames)};
    held.readLocks.reserve(held.baseNames.size() + held.playerNames.size());
    const auto lockFile = [&](const std::filesystem::path& path) {
        const auto handle = CreateFileW(
            path.c_str(), FILE_READ_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        held.readLocks.emplace_back(handle);
        return true;
    };
    for (const auto& name : held.baseNames)
        if (!lockFile(base / px::PathFromUtf8(name))) return std::nullopt;
    for (const auto& name : held.playerNames)
        if (!lockFile(playerExecutable.parent_path() / px::PathFromUtf8(name)))
            return std::nullopt;
    return held;
}

bool RuntimeInputNamesStillMatch(
    const std::filesystem::path& base,
    const sdk::detail::PackageManifest& manifest,
    const std::filesystem::path& playerExecutable,
    const LockedRuntimeInputs& held) {
    const auto baseNames = StaticDistributionFileNames(base, manifest);
    const auto playerNames = PlayerRuntimeFileNames(playerExecutable);
    return baseNames && playerNames && *baseNames == held.baseNames &&
           *playerNames == held.playerNames;
}
#endif

// The Player and every runtime library it loads are the runtime the record
// names, byte for byte.
bool PlayerMatchesRecordedRuntime(
    const std::filesystem::path& playerExecutable,
    const sdk::detail::PackageRuntimeIdentity& runtime) {
    if (FingerprintRegularFile(playerExecutable) != runtime.player.sha256)
        return false;
    const auto directory = playerExecutable.parent_path();
    for (const auto& library : runtime.libraries)
        if (FingerprintRegularFile(directory / px::PathFromUtf8(library.file)) !=
            library.sha256)
            return false;
    const auto loaded = PlayerLibraryNames(playerExecutable);
    if (!loaded) return false;
    return std::ranges::all_of(*loaded, [&](const std::string& name) {
        return std::ranges::any_of(runtime.libraries, [&](const auto& library) {
            return library.file == name;
        });
    });
}

bool RuntimeInputsMatchBase(
    const std::filesystem::path& base,
    const sdk::detail::PackageManifest& manifest,
    const std::filesystem::path& playerExecutable) {
    // A distribution records the runtime it was packed with: its shipped
    // executable is branded (and sits outside this data root, in front of the
    // Windows engine folder) and its binaries may be signed, so only
    // distributions without the record compare the shipped files.
    const auto recorded = ReadRecordedRuntime(base);
    if (recorded.state == RecordedRuntime::State::Invalid) return false;
    if (recorded.state == RecordedRuntime::State::Present)
        return PlayerMatchesRecordedRuntime(playerExecutable,
                                            recorded.identity);
    const auto baseFiles = StaticDistributionFiles(base, manifest);
    if (!baseFiles) return false;
    const auto playerName = px::PathToUtf8(playerExecutable.filename());
    const auto expectedPlayer = baseFiles->find(playerName);
    if (expectedPlayer == baseFiles->end() ||
        FingerprintRegularFile(playerExecutable) != expectedPlayer->second)
        return false;
    const auto loaded = PlayerLibraryNames(playerExecutable);
    if (!loaded) return false;
    for (const auto& name : *loaded) {
        const auto expected = baseFiles->find(name);
        if (expected == baseFiles->end() ||
            FingerprintRegularFile(playerExecutable.parent_path() /
                                   px::PathFromUtf8(name)) != expected->second)
            return false;
    }
    for (const auto& [name, fingerprint] : *baseFiles) {
        (void)fingerprint;
        if (name.find('/') == std::string::npos &&
            SharedLibraryName(px::PathFromUtf8(name)) &&
            !loaded->contains(name))
            return false;
    }
    return true;
}

}  // namespace

PackageContentVerification VerifyPackageContents(
    const std::filesystem::path& distribution,
    const PackageVerificationProgress& onProgress,
    const std::stop_token stop) {
    const auto manifestText = ReadBoundedRegularFile(
        distribution / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto indexText = ReadBoundedRegularFile(
        distribution / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (!manifestText || !indexText)
        return Fail("Package manifest or content index is missing, unsafe, or oversized");
    const auto parsed = sdk::detail::ParsePackageManifest(*manifestText);
    if (!parsed.Valid()) return Fail("Package manifest is invalid");
    const auto& manifest = parsed.manifest;
    const auto index = Json::parse(*indexText, nullptr, false);
    if (!index.is_object() || !index.contains("format") ||
        index["format"] != "PrismatiXContentIndex" ||
        !index.contains("schemaRevision") || index["schemaRevision"] != 1 ||
        !index.contains("gameId") || index["gameId"] != manifest.gameId ||
        !index.contains("packageFingerprint") ||
        index["packageFingerprint"] != manifest.packageFingerprint ||
        !index.contains("entries") || !index["entries"].is_array() ||
        index["entries"].empty() || index["entries"].size() > 1'000'000)
        return Fail("Content index identity or schema is invalid");

    std::map<std::string, std::vector<IndexedResource>> expected;
    for (const auto& archive : manifest.archives) expected.emplace(archive.file, std::vector<IndexedResource>{});
    std::string previousUri;
    for (const auto& value : index["entries"]) {
        if (!value.is_object() || !value.contains("uri") ||
            !value["uri"].is_string() || !value.contains("fingerprint") ||
            !value["fingerprint"].is_string() || !value.contains("size") ||
            !value["size"].is_number_unsigned() ||
            !value.contains("archive") || !value["archive"].is_string())
            return Fail("Content index has an invalid resource entry");
        const auto uri = value["uri"].get<std::string>();
        const auto fingerprint = value["fingerprint"].get<std::string>();
        const auto size = value["size"].get<std::uint64_t>();
        const auto archive = value["archive"].get<std::string>();
        const auto normalized = VFS::NormalizeVirtualPath(uri);
        const auto mount = expected.find(archive);
        if (!normalized || *normalized != uri || uri.size() > 4096 ||
            uri <= previousUri || !LowerFingerprint(fingerprint) ||
            size > 8ull * 1024ull * 1024ull * 1024ull ||
            mount == expected.end())
            return Fail("Content index has an unsafe, duplicate, or unmounted resource");
        mount->second.push_back({uri, fingerprint, size});
        previousUri = uri;
    }

    // Complete initialization on the caller before any archive worker starts.
    if (!EnsureVerificationCryptoInitialized())
        return Fail("Package verification crypto initialization failed");
    const auto key = manifest.encrypted
        ? std::optional<crypto::Key>{crypto::DeriveKey(manifest.archiveKey)}
        : std::nullopt;
    const auto resourceTotal =
        static_cast<std::uint64_t>(index["entries"].size());
    if (onProgress) onProgress(0, resourceTotal, 0);
    std::mutex progressMutex;
    std::uint64_t completedResources = 0;
    std::uint64_t completedBytes = 0;
    std::uint64_t lastReportedResources = 0;
    std::uint64_t lastReportedBytes = 0;
    const auto& expectedByArchive = expected;
    const auto verifyArchive = [&](const std::size_t archiveIndex) -> std::string {
        const auto& archiveMount = manifest.archives[archiveIndex];
        const auto path = distribution / px::PathFromUtf8(archiveMount.file);
        std::error_code error;
        const auto status = std::filesystem::symlink_status(path, error);
        if (error || !std::filesystem::is_regular_file(status) ||
            std::filesystem::is_symlink(status))
            return "Mounted PDX is missing or not a regular file: " + archiveMount.file;
        Archive archive;
        if (!archive.Open(px::PathToUtf8(path), key ? &*key : nullptr))
            return "Mounted PDX cannot be opened: " + archiveMount.file;
        const auto& resources = expectedByArchive.at(archiveMount.file);
        if (archive.Entries().size() != resources.size())
            return "PDX entry count differs from content index: " + archiveMount.file;
        std::map<std::string, const Archive::Entry*> actualEntries;
        for (const auto& entry : archive.Entries())
            if (!actualEntries.emplace(entry.name, &entry).second)
                return "PDX contains a duplicate resource: " + entry.name;
        for (const auto& resource : resources) {
            if (stop.stop_requested()) return "Package verification was cancelled";
            const auto found = actualEntries.find(resource.uri);
            if (found == actualEntries.end())
                return "Indexed resource is missing from PDX: " + resource.uri;
            auto stream = archive.OpenStreamForVerification(resource.uri);
            if (!stream || stream->Size() != resource.size)
                return "Indexed resource size differs from PDX: " + resource.uri;
            const auto fingerprint = FingerprintStream(*stream, found->second->crc);
            if (!fingerprint || *fingerprint != resource.fingerprint)
                return "Indexed resource SHA-256 or CRC differs from PDX: " + resource.uri;
            {
                std::lock_guard lock(progressMutex);
                ++completedResources;
                completedBytes += resource.size;
            }
        }
        return {};
    };
    std::vector<std::string> archiveErrors(manifest.archives.size());
    std::vector<std::uint8_t> archiveCompleted(manifest.archives.size(), 0);
    std::atomic<std::size_t> nextArchive{0};
    std::atomic<bool> failed{false};
    std::atomic<unsigned> completedWorkers{0};
    const auto work = [&] {
        while (!failed.load(std::memory_order_relaxed) &&
               !stop.stop_requested()) {
            const auto archiveIndex = nextArchive.fetch_add(1, std::memory_order_relaxed);
            if (archiveIndex >= manifest.archives.size()) break;
            try {
                archiveErrors[archiveIndex] = verifyArchive(archiveIndex);
            } catch (const std::exception& error) {
                archiveErrors[archiveIndex] =
                    "Package archive verification failed unexpectedly: " +
                    std::string(error.what());
            } catch (...) {
                archiveErrors[archiveIndex] =
                    "Package archive verification failed unexpectedly";
            }
            if (!archiveErrors[archiveIndex].empty())
                failed.store(true, std::memory_order_relaxed);
            else archiveCompleted[archiveIndex] = 1;
        }
        completedWorkers.fetch_add(1, std::memory_order_relaxed);
    };
    {
        std::vector<std::jthread> threads;
        const auto workers = VerificationWorkers(manifest.archives.size(),
                                                 manifest.encrypted);
        threads.reserve(workers);
        for (unsigned worker = 0; worker < workers; ++worker)
            threads.emplace_back(work);
        if (onProgress) {
            while (completedWorkers.load(std::memory_order_relaxed) < workers) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::uint64_t current = 0;
                std::uint64_t rawBytes = 0;
                {
                    std::lock_guard lock(progressMutex);
                    current = completedResources;
                    rawBytes = completedBytes;
                }
                if (current == resourceTotal ||
                    current - lastReportedResources >= 256 ||
                    rawBytes - lastReportedBytes >=
                        64ull * 1024ull * 1024ull) {
                    onProgress(current, resourceTotal, rawBytes);
                    lastReportedResources = current;
                    lastReportedBytes = rawBytes;
                }
            }
        }
    }
    for (const auto& error : archiveErrors)
        if (!error.empty()) return Fail(error);
    if (stop.stop_requested()) return Fail("Package verification was cancelled");
    PackageContentVerification result;
    result.archives = static_cast<std::uint64_t>(
        std::ranges::count(archiveCompleted, std::uint8_t{1}));
    result.resources = completedResources;
    result.rawBytes = completedBytes;
    if (result.archives != manifest.archives.size() ||
        result.resources != resourceTotal)
        return Fail("Package archive verification ended without covering every resource");
    if (onProgress && lastReportedResources != result.resources)
        onProgress(result.resources, resourceTotal, result.rawBytes);
    result.valid = true;
    return result;
}

static PreverifiedOverlayBase VerifyBaseForOverlay(
    const std::filesystem::path& distribution,
    const PackageOverlayBuildProgress& onProgress,
    const std::stop_token stop = {}) {
    PreverifiedOverlayBase result;
    std::error_code error;
    result.directory = std::filesystem::canonical(distribution, error);
    if (error || !std::filesystem::is_directory(result.directory)) {
        result.error = "Base distribution is not a readable directory";
        return result;
    }
    const auto manifest = ReadBoundedRegularFile(
        result.directory / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto index = ReadBoundedRegularFile(
        result.directory / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (!manifest || !index) {
        result.error = "Base package documents are unavailable or oversized";
        return result;
    }
#ifdef _WIN32
    auto locks = LockBaseArchives(result.directory, *manifest);
    if (!locks) {
        result.error = "Base package archives cannot be held read-only for verification";
        return result;
    }
    result.readLocks = std::move(*locks);
#endif
    const auto before = BaseArchiveStamps(result.directory, *manifest);
    if (!before) {
        result.error = "Base package archives are missing or unsafe";
        return result;
    }
    result.manifest = *manifest;
    result.index = *index;
    result.contents = VerifyPackageContents(
        result.directory, [&](const std::uint64_t current,
                              const std::uint64_t total,
                              const std::uint64_t rawBytes) {
            if (onProgress) onProgress("verify-base", current, total, rawBytes);
        }, stop);
    if (!result.contents.valid) {
        result.error = "Base distribution failed content verification: " +
                       result.contents.error;
        return result;
    }
    const auto after = BaseArchiveStamps(result.directory, result.manifest);
    if (!after || *after != *before ||
        ReadBoundedRegularFile(result.directory / "Package/manifest.json",
                               4ull * 1024ull * 1024ull) != manifest ||
        ReadBoundedRegularFile(result.directory / "Package/content-index.json",
                               128ull * 1024ull * 1024ull) != index) {
        result.error = "Base package changed during content verification";
        return result;
    }
    result.archives = std::move(*after);
    return result;
}

static PackageOverlayVerification VerifyOverlayImpl(
    const std::filesystem::path& distribution,
    const std::filesystem::path& overlayPath,
    const OverlaySignaturePolicy policy,
    const std::optional<std::pair<std::string_view, std::string_view>>
        baseDocuments = std::nullopt) {
    const auto fail = [](std::string message) {
        return PackageOverlayVerification{.error = std::move(message)};
    };
    std::optional<std::string> baseManifestFile;
    std::optional<std::string> baseIndexFile;
    if (!baseDocuments) {
        baseManifestFile = ReadBoundedRegularFile(
            distribution / "Package/manifest.json", 4ull * 1024ull * 1024ull);
        baseIndexFile = ReadBoundedRegularFile(
            distribution / "Package/content-index.json",
            128ull * 1024ull * 1024ull);
    }
    const std::optional<std::string_view> baseManifestText = baseDocuments
        ? std::optional<std::string_view>{baseDocuments->first}
        : (baseManifestFile
               ? std::optional<std::string_view>{*baseManifestFile}
               : std::nullopt);
    const std::optional<std::string_view> baseIndexText = baseDocuments
        ? std::optional<std::string_view>{baseDocuments->second}
        : (baseIndexFile
               ? std::optional<std::string_view>{*baseIndexFile}
               : std::nullopt);
    if (!baseManifestText || !baseIndexText)
        return fail("Base package manifest or content index is unavailable");
    if (baseManifestText->empty() || baseManifestText->size() > 4ull * 1024ull * 1024ull ||
        baseIndexText->empty() || baseIndexText->size() > 128ull * 1024ull * 1024ull)
        return fail("Base package manifest or content index is oversized");
    const auto baseParsed =
        sdk::detail::ParsePackageManifest(*baseManifestText);
    if (!baseParsed.Valid()) return fail("Base package manifest is invalid");
    const auto baseEntries =
        ParseIndexedResources(*baseIndexText, baseParsed.manifest);
    if (!baseEntries) return fail("Base content index is invalid");

    std::error_code error;
    const auto status = std::filesystem::symlink_status(overlayPath, error);
    if (error || !std::filesystem::is_regular_file(status) ||
        std::filesystem::is_symlink(status))
        return fail("Overlay PDX is missing or is not a regular file");
    Archive overlay;
    if (!overlay.Open(px::PathToUtf8(overlayPath)))
        return fail("Overlay PDX is unreadable or encrypted");
    const auto metadataText = ReadBoundedArchiveText(
        overlay, kPackageOverlayManifestUri, 16ull * 1024ull);
    const auto targetManifestText = ReadBoundedArchiveText(
        overlay, kPackageOverlayTargetManifestUri, 4ull * 1024ull * 1024ull);
    const auto targetIndexText = ReadBoundedArchiveText(
        overlay, kPackageOverlayTargetIndexUri, 128ull * 1024ull * 1024ull);
    if (!metadataText || !targetManifestText || !targetIndexText)
        return fail("Overlay metadata is missing, damaged, or oversized");

    const Json metadata = Json::parse(*metadataText, nullptr, false);
    static const std::set<std::string> baseFields{
        "format", "schemaRevision", "gameId", "basePackageFingerprint",
        "targetPackageFingerprint", "baseManifestSha256",
        "baseContentIndexSha256", "targetManifestSha256",
        "targetContentIndexSha256"};
    if (!metadata.is_object() ||
        !metadata.contains("schemaRevision") ||
        !metadata["schemaRevision"].is_number_integer() ||
        metadata["schemaRevision"] != 1)
        return fail("Overlay metadata schema is invalid");
    // An optional overlay is distinguished by its kind and optionalId fields;
    // a signed overlay by its publisher signature entry.
    const bool optionalOverlay =
        metadata.contains("kind") || metadata.contains("optionalId");
    if (metadata.size() != baseFields.size() + (optionalOverlay ? 2 : 0))
        return fail("Overlay metadata schema is invalid");
    if (optionalOverlay &&
        (!metadata.contains("kind") || metadata["kind"] != "optional" ||
         !metadata.contains("optionalId") ||
         !metadata["optionalId"].is_string() ||
         !ValidOptionalPackId(metadata["optionalId"].get<std::string>())))
        return fail("Optional overlay identity is invalid");
    const bool signedOverlay = std::ranges::any_of(
        overlay.Entries(), [](const auto& entry) {
            return entry.name == kPackageOverlaySignatureUri;
        });
    // A game packed with a publisher key loads only overlays signed with it.
    if (!signedOverlay && !baseParsed.manifest.publisherPublicKey.empty())
        return fail("This game pins a publisher key, so its overlays must be signed with it");
    if (!signedOverlay && policy == OverlaySignaturePolicy::Required)
        return fail("The overlay carries no publisher signature");
    for (const auto& field : baseFields) {
        if (!metadata.contains(field) ||
            (field != "schemaRevision" && !metadata[field].is_string()))
            return fail("Overlay metadata contains a missing or invalid field");
    }
    if (metadata["format"] != "PrismatiXPackageOverlay" ||
        metadata["gameId"] != baseParsed.manifest.gameId ||
        metadata["basePackageFingerprint"] !=
            baseParsed.manifest.packageFingerprint)
        return fail("Overlay targets a different game or base package");
    if (signedOverlay) {
        if (baseParsed.manifest.publisherPublicKey.empty())
            return fail("Base package has no pinned publisher public key");
        const auto signature = ReadBoundedArchiveText(
            overlay, kPackageOverlaySignatureUri, 64);
        if (!signature || signature->size() != 64)
            return fail("Overlay publisher signature is missing or damaged");
        constexpr char digits[] = "0123456789abcdef";
        std::string signatureHex;
        signatureHex.reserve(128);
        for (const unsigned char byte : *signature) {
            signatureHex.push_back(digits[byte >> 4]);
            signatureHex.push_back(digits[byte & 15]);
        }
        if (!VerifyOverlayMetadataSignature(
                *metadataText, signatureHex,
                baseParsed.manifest.publisherPublicKey))
            return fail("Overlay publisher signature is invalid");
    }
    const auto baseManifestSha = FingerprintText(*baseManifestText);
    const auto baseIndexSha = FingerprintText(*baseIndexText);
    const auto targetManifestSha = FingerprintText(*targetManifestText);
    const auto targetIndexSha = FingerprintText(*targetIndexText);
    if (!baseManifestSha || !baseIndexSha || !targetManifestSha ||
        !targetIndexSha ||
        metadata["baseManifestSha256"] != *baseManifestSha ||
        metadata["baseContentIndexSha256"] != *baseIndexSha ||
        metadata["targetManifestSha256"] != *targetManifestSha ||
        metadata["targetContentIndexSha256"] != *targetIndexSha)
        return fail("Overlay metadata does not match its exact base and target documents");

    const auto targetParsed =
        sdk::detail::ParsePackageManifest(*targetManifestText);
    if (!targetParsed.Valid() ||
        targetParsed.manifest.gameId != baseParsed.manifest.gameId ||
        targetParsed.manifest.engineVersion != baseParsed.manifest.engineVersion ||
        targetParsed.manifest.publisherPublicKey !=
            baseParsed.manifest.publisherPublicKey ||
        targetParsed.manifest.packageFingerprint ==
            baseParsed.manifest.packageFingerprint ||
        metadata["targetPackageFingerprint"] !=
            targetParsed.manifest.packageFingerprint)
        return fail("Overlay target manifest is incompatible or invalid");
    if (optionalOverlay &&
        (targetParsed.manifest.contentVersion !=
             baseParsed.manifest.contentVersion ||
         targetParsed.manifest.saveVersion != baseParsed.manifest.saveVersion ||
         targetParsed.manifest.persistenceDataId !=
             baseParsed.manifest.persistenceDataId ||
         targetParsed.manifest.persistenceKeyId !=
             baseParsed.manifest.persistenceKeyId))
        return fail("Optional overlay cannot change save or content version identity");
    const auto targetEntries =
        ParseIndexedResources(*targetIndexText, targetParsed.manifest);
    if (!targetEntries) return fail("Overlay target content index is invalid");
    const auto indexed = [&targetEntries](const std::string& uri) {
        return targetEntries->contains(uri);
    };
    if (!indexed(targetParsed.manifest.startRuntimeIr) ||
        !indexed(targetParsed.manifest.sourceMap))
        return fail("Overlay target index omits its Runtime IR or source map");
    for (const auto& route : targetParsed.manifest.routes)
        if (!indexed(route.scene))
            return fail("Overlay target index omits a route scene: " + route.scene);
    for (const auto& migration : targetParsed.manifest.saveMigrations)
        if (!indexed(migration.asset))
            return fail("Overlay target index omits a save migration: " + migration.asset);
    for (const auto& effect : targetParsed.manifest.customEffects)
        for (const auto& artifact : effect.artifacts)
            if (!indexed(artifact.asset))
                return fail("Overlay target index omits a shader artifact: " + artifact.asset);

    std::set<std::string> expectedNames{
        std::string(kPackageOverlayManifestUri),
        std::string(kPackageOverlayTargetManifestUri),
        std::string(kPackageOverlayTargetIndexUri)};
    if (signedOverlay)
        expectedNames.insert(std::string(kPackageOverlaySignatureUri));
    PackageOverlayVerification result;
    for (const auto& [uri, target] : *targetEntries) {
        const auto base = baseEntries->find(uri);
        if (base != baseEntries->end() &&
            base->second.fingerprint == target.fingerprint &&
            base->second.size == target.size) continue;
        expectedNames.insert(uri);
        auto stream = overlay.OpenStream(uri);
        if (!stream || stream->Size() != target.size)
            return fail("Overlay changed resource is missing or has the wrong size: " + uri);
        const auto fingerprint = FingerprintStream(*stream);
        if (!fingerprint || *fingerprint != target.fingerprint)
            return fail("Overlay changed resource differs from target index: " + uri);
        ++result.changedResources;
        result.changedRawBytes += target.size;
        result.changedUris.push_back(uri);
    }
    for (const auto& [uri, base] : *baseEntries) {
        if (!targetEntries->contains(uri)) result.tombstones.push_back(uri);
    }
    if (overlay.Entries().size() != expectedNames.size())
        return fail("Overlay PDX has missing or unexpected entries");
    for (const auto& entry : overlay.Entries()) {
        if (!expectedNames.contains(entry.name))
            return fail("Overlay PDX has an unexpected entry: " + entry.name);
    }
    result.targetManifestJson = *targetManifestText;
    result.targetContentIndexJson = *targetIndexText;
    if (optionalOverlay)
        result.optionalPackId = metadata["optionalId"].get<std::string>();
    result.valid = true;
    return result;
}

PackageOverlayVerification VerifyPackageOverlay(
    const std::filesystem::path& distribution,
    const std::filesystem::path& overlayPath,
    const OverlaySignaturePolicy policy) {
    return VerifyOverlayImpl(distribution, overlayPath, policy);
}

PackageOverlayVerification VerifyPackageOverlayFromDocuments(
    const std::string_view baseManifestJson,
    const std::string_view baseContentIndexJson,
    const std::filesystem::path& overlayPath,
    const OverlaySignaturePolicy policy) {
    return VerifyOverlayImpl({}, overlayPath, policy,
                             std::pair{baseManifestJson, baseContentIndexJson});
}

namespace {

// What an overlay's small manifest claims, read without verifying anything:
// only a hint for which base to verify a candidate against.
struct OverlayHint {
    bool readable = false;
    std::string baseFingerprint;
    std::optional<std::string> optionalId;
};

OverlayHint ReadOverlayHint(const std::filesystem::path& path) {
    OverlayHint hint;
    Archive archive;
    if (!archive.Open(px::PathToUtf8(path))) return hint;
    const auto text = ReadBoundedArchiveText(archive, kPackageOverlayManifestUri, 16ull * 1024ull);
    if (!text) return hint;
    const Json metadata = Json::parse(*text, nullptr, false);
    if (!metadata.is_object()) return hint;
    hint.readable = true;
    if (metadata.contains("basePackageFingerprint") &&
        metadata["basePackageFingerprint"].is_string())
        hint.baseFingerprint = metadata["basePackageFingerprint"].get<std::string>();
    if (metadata.contains("kind") && metadata["kind"] == "optional" &&
        metadata.contains("optionalId") && metadata["optionalId"].is_string() &&
        ValidOptionalPackId(metadata["optionalId"].get<std::string>()))
        hint.optionalId = metadata["optionalId"].get<std::string>();
    return hint;
}

bool SameEffect(const sdk::detail::PackageCustomEffect& left,
                const sdk::detail::PackageCustomEffect& right) {
    if (left.schemaRevision != right.schemaRevision || left.targetLayer != right.targetLayer ||
        left.samplerCount != right.samplerCount ||
        left.uniformBufferCount != right.uniformBufferCount ||
        left.uniforms.size() != right.uniforms.size() ||
        left.artifacts.size() != right.artifacts.size())
        return false;
    for (std::size_t index = 0; index < left.uniforms.size(); ++index) {
        const auto& a = left.uniforms[index];
        const auto& b = right.uniforms[index];
        if (a.name != b.name || a.type != b.type || a.slot != b.slot ||
            a.defaultValue != b.defaultValue || a.minimum != b.minimum || a.maximum != b.maximum)
            return false;
    }
    for (std::size_t index = 0; index < left.artifacts.size(); ++index) {
        const auto& a = left.artifacts[index];
        const auto& b = right.artifacts[index];
        if (a.format != b.format || a.asset != b.asset || a.fingerprint != b.fingerprint)
            return false;
    }
    return true;
}

bool SameMigration(const sdk::PackageSaveMigration& left, const sdk::PackageSaveMigration& right) {
    return left.fromContentVersion == right.fromContentVersion &&
           left.fromSaveVersion == right.fromSaveVersion &&
           left.toContentVersion == right.toContentVersion &&
           left.toSaveVersion == right.toSaveVersion && left.asset == right.asset;
}

template <typename Item, typename Same>
void DiffById(const std::vector<Item>& before, const std::vector<Item>& after,
              const std::string& prefix, const Same& same, std::set<std::string>& changed) {
    std::map<std::string, const Item*> old;
    for (const auto& item : before) old.emplace(item.id, &item);
    std::set<std::string> seen;
    for (const auto& item : after) {
        seen.insert(item.id);
        const auto found = old.find(item.id);
        if (found == old.end() || !same(*found->second, item)) changed.insert(prefix + item.id);
    }
    for (const auto& item : before)
        if (!seen.contains(item.id)) changed.insert(prefix + item.id);
}

// The manifest settings an overlay's target changes relative to its base, as
// keys ("startRuntimeIr", "route:<id>", "effect:<id>", ...).
std::set<std::string> ChangedSettings(const sdk::detail::PackageManifest& base,
                                      const sdk::detail::PackageManifest& target) {
    std::set<std::string> changed;
    if (base.title != target.title) changed.insert("title");
    if (base.width != target.width || base.height != target.height) changed.insert("resolution");
    if (base.startRuntimeIr != target.startRuntimeIr) changed.insert("startRuntimeIr");
    if (base.sourceMap != target.sourceMap) changed.insert("sourceMap");
    if (base.startRoute != target.startRoute) changed.insert("startRoute");
    if (base.graphicsTier != target.graphicsTier) changed.insert("graphicsTier");
    DiffById(base.routes, target.routes, "route:",
             [](const auto& a, const auto& b) { return a.sceneId == b.sceneId && a.scene == b.scene; },
             changed);
    DiffById(base.customEffects, target.customEffects, "effect:", SameEffect, changed);
    DiffById(base.saveMigrations, target.saveMigrations, "migration:", SameMigration, changed);
    const std::set<std::string> before(base.extensions.begin(), base.extensions.end());
    const std::set<std::string> after(target.extensions.begin(), target.extensions.end());
    for (const auto& name : before)
        if (!after.contains(name)) changed.insert("extension:" + name);
    for (const auto& name : after)
        if (!before.contains(name)) changed.insert("extension:" + name);
    return changed;
}

template <typename Item>
void ApplyById(std::vector<Item>& effective, const std::vector<Item>& target,
               const std::string& id) {
    std::erase_if(effective, [&](const Item& item) { return item.id == id; });
    for (const auto& item : target)
        if (item.id == id) effective.push_back(item);
}

// Copies the settings an optional pack changes onto the manifest the game
// runs with; a later pack overwrites what an earlier one set.
void ApplySettings(sdk::detail::PackageManifest& effective,
                   const sdk::detail::PackageManifest& target,
                   const std::set<std::string>& settings) {
    for (const auto& key : settings) {
        if (key == "title") effective.title = target.title;
        else if (key == "resolution") {
            effective.width = target.width;
            effective.height = target.height;
        } else if (key == "startRuntimeIr") effective.startRuntimeIr = target.startRuntimeIr;
        else if (key == "sourceMap") effective.sourceMap = target.sourceMap;
        else if (key == "startRoute") effective.startRoute = target.startRoute;
        else if (key == "graphicsTier") effective.graphicsTier = target.graphicsTier;
        else if (key.starts_with("route:")) ApplyById(effective.routes, target.routes, key.substr(6));
        else if (key.starts_with("effect:"))
            ApplyById(effective.customEffects, target.customEffects, key.substr(7));
        else if (key.starts_with("migration:"))
            ApplyById(effective.saveMigrations, target.saveMigrations, key.substr(10));
        else if (key.starts_with("extension:")) {
            const std::string name = key.substr(10);
            std::erase(effective.extensions, name);
            if (std::ranges::find(target.extensions, name) != target.extensions.end())
                effective.extensions.push_back(name);
        }
    }
    std::ranges::sort(effective.routes, {}, &sdk::detail::PackageManifestRoute::id);
}

bool Intersects(const std::set<std::string>& left, const std::set<std::string>& right) {
    return std::ranges::any_of(left, [&](const std::string& item) { return right.contains(item); });
}

std::set<std::string> TouchedResources(const PackageOverlayVerification& overlay) {
    std::set<std::string> touched(overlay.changedUris.begin(), overlay.changedUris.end());
    touched.insert(overlay.tombstones.begin(), overlay.tombstones.end());
    return touched;
}

}  // namespace

PackageUpdateDocuments VerifyPackageUpdate(const std::filesystem::path& baseDistribution,
                                           const std::filesystem::path& updateOverlay) {
    auto verified = VerifyPackageOverlay(baseDistribution, updateOverlay);
    if (!verified.valid) return {.error = "The update failed verification: " + verified.error};
    if (!verified.optionalPackId.empty())
        return {.error = "The update is an optional pack, not a game update"};
    return {.valid = true,
            .manifestJson = std::move(verified.targetManifestJson),
            .contentIndexJson = std::move(verified.targetContentIndexJson)};
}

PackageOverlaySet ResolvePackageOverlays(const std::filesystem::path& baseDistribution,
                                         const std::filesystem::path& updatesDirectory,
                                         const std::vector<std::string>& enabledOptionalPackIds,
                                         const std::filesystem::path& excludedOverlayPath) {
    const auto fail = [](std::string message) {
        return PackageOverlaySet{.error = std::move(message)};
    };
    for (const auto& id : enabledOptionalPackIds)
        if (!ValidOptionalPackId(id)) return fail("Enabled optional pack ID is invalid: " + id);
    std::error_code error;
    const auto directoryStatus = std::filesystem::symlink_status(updatesDirectory, error);
    if (error == std::errc::no_such_file_or_directory ||
        (!error && directoryStatus.type() == std::filesystem::file_type::not_found))
        return {.valid = true};
    if (error || !std::filesystem::is_directory(directoryStatus) ||
        std::filesystem::is_symlink(directoryStatus))
        return fail("Updates path is not a regular directory");

    const auto baseManifest = ReadBoundedRegularFile(
        baseDistribution / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto baseIndex = ReadBoundedRegularFile(
        baseDistribution / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (!baseManifest || !baseIndex)
        return fail("Base package manifest or content index is unavailable");
    const auto base = sdk::detail::ParsePackageManifest(*baseManifest);
    if (!base.Valid()) return fail("Base package manifest is invalid");

    std::vector<std::filesystem::path> candidates;
    std::filesystem::path update;
    std::filesystem::directory_iterator iterator(updatesDirectory, error);
    if (error) return fail("Updates directory cannot be listed");
    std::size_t inspected = 0;
    for (const std::filesystem::directory_iterator end; iterator != end; iterator.increment(error)) {
        if (error || ++inspected > 256)
            return fail("Updates directory has too many or unreadable entries");
        const auto& path = iterator->path();
        if (path.extension() != ".pdx") continue;
        if (!excludedOverlayPath.empty() &&
            (SameFile(path, excludedOverlayPath).value_or(false) ||
             path.lexically_normal() == excludedOverlayPath.lexically_normal()))
            continue;
        const auto status = std::filesystem::symlink_status(path, error);
        const auto size = error ? 0 : std::filesystem::file_size(path, error);
        if (error || !std::filesystem::is_regular_file(status) ||
            std::filesystem::is_symlink(status) || size == 0 ||
            size > 64ull * 1024ull * 1024ull * 1024ull || candidates.size() >= 64)
            return fail("An update PDX is not a bounded regular file, or there are too many");
        if (path.filename() == kPackageUpdateFileName) update = path;
        else candidates.push_back(path);
    }
    if (error) return fail("Updates directory cannot be listed");
    std::ranges::sort(candidates);

    PackageOverlaySet result{.valid = true};
    const auto ignore = [&result](const std::filesystem::path& path, const std::string& why) {
        result.ignored.push_back(px::PathToUtf8(path.filename()) + ": " + why);
    };
    // The game's update, verified against the installed base.
    std::string mainManifest = *baseManifest;
    std::string mainIndex = *baseIndex;
    PackageOverlayVerification updateVerified;
    auto effective = base.manifest;
    if (!update.empty()) {
        updateVerified = VerifyPackageOverlayFromDocuments(*baseManifest, *baseIndex, update);
        if (!updateVerified.valid) ignore(update, updateVerified.error);
        else if (!updateVerified.optionalPackId.empty())
            ignore(update, "it is an optional pack; only the game update may be named update.pdx");
        else {
            const auto target = sdk::detail::ParsePackageManifest(updateVerified.targetManifestJson);
            if (!target.Valid()) ignore(update, "its target manifest is invalid");
            else {
                effective = target.manifest;
                result.updateApplied = true;
                result.mounts.push_back({update, updateVerified.tombstones});
                mainManifest = updateVerified.targetManifestJson;
                mainIndex = updateVerified.targetContentIndexJson;
            }
        }
    }
    result.mainPackageFingerprint = effective.packageFingerprint;
    const auto mainParsed = effective;
    const auto updateSettings = result.updateApplied
        ? ChangedSettings(base.manifest, effective) : std::set<std::string>{};
    const auto updateResources = result.updateApplied
        ? TouchedResources(updateVerified) : std::set<std::string>{};

    // Optional packs, by ascending ID.
    std::vector<OverlayHint> hints;
    hints.reserve(candidates.size());
    for (const auto& candidate : candidates) hints.push_back(ReadOverlayHint(candidate));
    std::vector<bool> used(candidates.size());
    std::set<std::string> enabled(enabledOptionalPackIds.begin(), enabledOptionalPackIds.end());
    for (const auto& id : enabled) {
        struct Selected {
            std::size_t index;
            PackageOverlayVerification verified;
            sdk::detail::PackageManifest packBase;
        };
        std::optional<Selected> selected;
        bool ambiguous = false;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            if (hints[index].optionalId != id) continue;
            used[index] = true;
            // Built on the current update (or on the base, when none applies).
            const bool onMain = hints[index].baseFingerprint == effective.packageFingerprint;
            // Built on the base while an update applies.
            const bool onBase = result.updateApplied &&
                                hints[index].baseFingerprint == base.manifest.packageFingerprint;
            if (!onMain && !onBase) {
                ignore(candidates[index], "it was built for another release of the game");
                continue;
            }
            auto verified = onMain
                ? VerifyPackageOverlayFromDocuments(mainManifest, mainIndex, candidates[index])
                : VerifyPackageOverlayFromDocuments(*baseManifest, *baseIndex, candidates[index]);
            if (!verified.valid || verified.optionalPackId != id) {
                ignore(candidates[index], verified.valid ? "its optional pack ID differs"
                                                         : verified.error);
                continue;
            }
            const auto target = sdk::detail::ParsePackageManifest(verified.targetManifestJson);
            if (!target.Valid()) {
                ignore(candidates[index], "its target manifest is invalid");
                continue;
            }
            if (onBase &&
                (Intersects(TouchedResources(verified), updateResources) ||
                 Intersects(ChangedSettings(base.manifest, target.manifest), updateSettings))) {
                ignore(candidates[index],
                       "the update changes what this pack changes; rebuild it against the update");
                continue;
            }
            if (selected) {
                ambiguous = true;
                ignore(candidates[index], "another file is optional pack " + id + " too");
                continue;
            }
            selected = Selected{index, std::move(verified),
                                onMain ? mainParsed : base.manifest};
        }
        if (!selected) continue;
        if (ambiguous) {
            ignore(candidates[selected->index], "another file is optional pack " + id + " too");
            continue;
        }
        const auto target = sdk::detail::ParsePackageManifest(selected->verified.targetManifestJson);
        // A pack compares with what it was built on (the update, or the
        // base), not with what earlier packs made of it.
        const auto& packBase = selected->packBase;
        ApplySettings(effective, target.manifest, ChangedSettings(packBase, target.manifest));
        result.mounts.push_back({candidates[selected->index],
                                 std::move(selected->verified.tombstones)});
        result.optionalPackIds.push_back(id);
    }
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (used[index]) continue;
        if (!hints[index].readable) ignore(candidates[index], "it is not a readable overlay");
        else if (!hints[index].optionalId)
            ignore(candidates[index], "only update.pdx is loaded as the game update");
        // A pack that is not enabled is simply not loaded.
    }
    if (!result.mounts.empty()) result.targetManifest = std::move(effective);
    return result;
}

PackageOverlayBuildResult CreatePackageOverlay(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& targetDistribution,
    const std::filesystem::path& outputPath,
    const PackageOverlayBuildProgress& onProgress,
    const std::filesystem::path& signingKeyFile,
    const std::string_view optionalPackId) {
    const auto fail = [](std::string message) {
        return PackageOverlayBuildResult{.error = std::move(message)};
    };
    if (!baseDistribution.is_absolute() ||
        !targetDistribution.is_absolute() || !outputPath.is_absolute() ||
        outputPath.extension() != ".pdx" || outputPath.filename().empty())
        return fail("Base, target, and a new .pdx output must be absolute paths");
    std::error_code error;
    const auto base = std::filesystem::canonical(baseDistribution, error);
    if (error || !std::filesystem::is_directory(base))
        return fail("Base distribution is not a readable directory");
    error.clear();
    const auto target = std::filesystem::canonical(targetDistribution, error);
    if (error || !std::filesystem::is_directory(target) || target == base)
        return fail("Target distribution is missing or is the base directory");
    error.clear();
    const auto outputParent =
        std::filesystem::canonical(outputPath.parent_path(), error);
    if (error || !std::filesystem::is_directory(outputParent) ||
        ExistingDirectoryIsWithin(outputParent, base) ||
        ExistingDirectoryIsWithin(outputParent, target))
        return fail("Overlay output parent is missing or inside a distribution");
    error.clear();
    if (std::filesystem::exists(outputPath, error) || error)
        return fail("Overlay output already exists or cannot be inspected");

    const auto baseManifestBefore = ReadBoundedRegularFile(
        base / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto baseIndexBefore = ReadBoundedRegularFile(
        base / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    const auto targetManifestBefore = ReadBoundedRegularFile(
        target / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto targetIndexBefore = ReadBoundedRegularFile(
        target / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (!baseManifestBefore || !baseIndexBefore || !targetManifestBefore ||
        !targetIndexBefore)
        return fail("A distribution manifest or content index is unavailable");

    const auto baseVerified = VerifyPackageContents(
        base, [&](const std::uint64_t current, const std::uint64_t total,
                  const std::uint64_t rawBytes) {
            if (onProgress)
                onProgress("verify-base", current, total, rawBytes);
        });
    if (!baseVerified.valid)
        return fail("Base distribution failed content verification: " +
                    baseVerified.error);
    const auto targetVerified = VerifyPackageContents(
        target, [&](const std::uint64_t current, const std::uint64_t total,
                    const std::uint64_t rawBytes) {
            if (onProgress)
                onProgress("verify-target", current, total, rawBytes);
        });
    if (!targetVerified.valid)
        return fail("Target distribution failed content verification: " +
                    targetVerified.error);

    const auto baseManifestText = ReadBoundedRegularFile(
        base / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto baseIndexText = ReadBoundedRegularFile(
        base / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    const auto targetManifestText = ReadBoundedRegularFile(
        target / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto targetIndexText = ReadBoundedRegularFile(
        target / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (baseManifestText != baseManifestBefore ||
        baseIndexText != baseIndexBefore ||
        targetManifestText != targetManifestBefore ||
        targetIndexText != targetIndexBefore)
        return fail("A distribution manifest or content index changed after verification");
    const auto baseParsed =
        sdk::detail::ParsePackageManifest(*baseManifestText);
    const auto targetParsed =
        sdk::detail::ParsePackageManifest(*targetManifestText);
    if (!baseParsed.Valid() || !targetParsed.Valid() ||
        baseParsed.manifest.gameId != targetParsed.manifest.gameId ||
        baseParsed.manifest.engineVersion != targetParsed.manifest.engineVersion ||
        baseParsed.manifest.publisherPublicKey !=
            targetParsed.manifest.publisherPublicKey ||
        baseParsed.manifest.packageFingerprint ==
            targetParsed.manifest.packageFingerprint)
        return fail("Base and target are not distinct compatible package versions");
    const bool signedOverlay = !signingKeyFile.empty();
    if (!optionalPackId.empty() && !ValidOptionalPackId(optionalPackId))
        return fail("Optional pack ID must be 1-64 lowercase letters, digits or hyphens");
    if (!signedOverlay && !baseParsed.manifest.publisherPublicKey.empty())
        return fail("This game pins a publisher key: sign the overlay with its private key (--signing-key)");
    if (!optionalPackId.empty() &&
        (baseParsed.manifest.contentVersion !=
             targetParsed.manifest.contentVersion ||
         baseParsed.manifest.saveVersion != targetParsed.manifest.saveVersion ||
         baseParsed.manifest.persistenceDataId !=
             targetParsed.manifest.persistenceDataId ||
         baseParsed.manifest.persistenceKeyId !=
             targetParsed.manifest.persistenceKeyId))
        return fail("Optional overlays cannot change save or content version identity");
    if (signedOverlay && baseParsed.manifest.publisherPublicKey.empty())
        return fail("A signed overlay needs a game packed with --publisher-key");
    const auto baseEntries =
        ParseIndexedResources(*baseIndexText, baseParsed.manifest);
    const auto targetEntries =
        ParseIndexedResources(*targetIndexText, targetParsed.manifest);
    if (!baseEntries || !targetEntries)
        return fail("A distribution content index changed after verification");
    // Distributions that record the same runtime compare that record (it is
    // one of the static files) instead of their branded or signed binaries.
    const auto baseRuntime = ReadRecordedRuntime(base);
    const auto targetRuntime = ReadRecordedRuntime(target);
    const bool sameRecordedRuntime =
        baseRuntime.state == RecordedRuntime::State::Present &&
        targetRuntime.state == RecordedRuntime::State::Present &&
        baseRuntime.identity == targetRuntime.identity;
    const auto* recordedRuntime =
        sameRecordedRuntime ? &baseRuntime.identity : nullptr;
    const auto baseStatic =
        StaticDistributionFiles(base, baseParsed.manifest, recordedRuntime);
    const auto targetStatic = StaticDistributionFiles(
        target, targetParsed.manifest, recordedRuntime);
    if (!baseStatic || !targetStatic || *baseStatic != *targetStatic)
        return fail("Player/runtime files differ; a content-only overlay cannot update them");

    std::vector<IndexedResource> changed;
    for (const auto& [uri, resource] : *targetEntries) {
        const auto old = baseEntries->find(uri);
        if (old == baseEntries->end() ||
            old->second.fingerprint != resource.fingerprint ||
            old->second.size != resource.size)
            changed.push_back(resource);
    }
    std::uint64_t removed = 0;
    for (const auto& [uri, resource] : *baseEntries)
        if (!targetEntries->contains(uri)) ++removed;
    const auto baseManifestHash = FingerprintText(*baseManifestText);
    const auto baseIndexHash = FingerprintText(*baseIndexText);
    const auto targetManifestHash = FingerprintText(*targetManifestText);
    const auto targetIndexHash = FingerprintText(*targetIndexText);
    if (!baseManifestHash || !baseIndexHash || !targetManifestHash ||
        !targetIndexHash)
        return fail("Overlay metadata hashing failed");
    Json metadata{
        {"format", "PrismatiXPackageOverlay"},
        {"schemaRevision", 1},
        {"gameId", baseParsed.manifest.gameId},
        {"basePackageFingerprint", baseParsed.manifest.packageFingerprint},
        {"targetPackageFingerprint", targetParsed.manifest.packageFingerprint},
        {"baseManifestSha256", *baseManifestHash},
        {"baseContentIndexSha256", *baseIndexHash},
        {"targetManifestSha256", *targetManifestHash},
        {"targetContentIndexSha256", *targetIndexHash}};
    if (!optionalPackId.empty()) {
        metadata["kind"] = "optional";
        metadata["optionalId"] = optionalPackId;
    }
    const std::string metadataText = metadata.dump();
    if (metadataText.size() > 16ull * 1024ull)
        return fail("Overlay metadata exceeds its format limit");
    std::optional<Bytes> signature;
    if (signedOverlay) {
        auto keyText = ReadBoundedRegularFile(signingKeyFile, 256);
        if (!keyText)
            return fail("Overlay signing key file is missing or unsafe");
        const auto first = keyText->find_first_not_of(" \r\n\t");
        const auto last = keyText->find_last_not_of(" \r\n\t");
        if (first == std::string::npos)
            return fail("Overlay signing key file is empty");
        auto keyHex = keyText->substr(first, last - first + 1);
        const auto signedHex = SignOverlayMetadata(
            metadataText, keyHex, baseParsed.manifest.publisherPublicKey);
        std::fill(keyHex.begin(), keyHex.end(), '\0');
        std::fill(keyText->begin(), keyText->end(), '\0');
        if (!signedHex)
            return fail("Overlay signing key does not match the pinned publisher key");
        signature.emplace();
        signature->reserve(64);
        for (std::size_t index = 0; index < signedHex->size(); index += 2) {
            const auto nibble = [](const char value) -> std::uint8_t {
                return value <= '9' ? value - '0' : value - 'a' + 10;
            };
            signature->push_back(static_cast<std::uint8_t>(
                (nibble((*signedHex)[index]) << 4) |
                nibble((*signedHex)[index + 1])));
        }
    }

    const auto stagedName =
        px::PathToUtf8(outputPath.filename()) + ".staging-" +
        baseManifestHash->substr(0, 8) + targetManifestHash->substr(0, 8);
    OwnedOverlayStage stage{outputParent / px::PathFromUtf8(stagedName)};
    error.clear();
    if (!std::filesystem::create_directory(stage.path, error) || error)
        return fail("A prior overlay staging directory exists or cannot be created");
    stage.created = true;

    ArchiveStreamWriter writer;
    const auto addText = [&writer](const std::string_view uri,
                                   const std::string& value) {
        writer.AddData(std::string(uri), Bytes(value.begin(), value.end()));
    };
    addText(kPackageOverlayManifestUri, metadataText);
    addText(kPackageOverlayTargetManifestUri, *targetManifestText);
    addText(kPackageOverlayTargetIndexUri, *targetIndexText);
    if (signature)
        writer.AddData(std::string(kPackageOverlaySignatureUri),
                       std::move(*signature));
    const auto targetKey = targetParsed.manifest.encrypted
        ? std::optional<crypto::Key>{
              crypto::DeriveKey(targetParsed.manifest.archiveKey)}
        : std::nullopt;
    std::unordered_map<std::string, std::unique_ptr<Archive>> archives;
    std::uint64_t plannedBytes = 0;
    if (onProgress) onProgress("plan-changed", 0, changed.size(), 0);
    for (std::size_t index = 0; index < changed.size(); ++index) {
        const auto& resource = changed[index];
        auto found = archives.find(resource.archive);
        if (found == archives.end()) {
            const auto path = target / px::PathFromUtf8(resource.archive);
            error.clear();
            const auto status = std::filesystem::symlink_status(path, error);
            if (error || !std::filesystem::is_regular_file(status) ||
                std::filesystem::is_symlink(status))
                return fail("Target PDX disappeared: " + resource.archive);
            auto archive = std::make_unique<Archive>();
            if (!archive->Open(px::PathToUtf8(path),
                               targetKey ? &*targetKey : nullptr))
                return fail("Target PDX changed: " + resource.archive);
            found = archives.emplace(resource.archive, std::move(archive)).first;
        }
        Archive* source = found->second.get();
        writer.AddStream(
            resource.uri,
            [source, uri = resource.uri] { return source->OpenStream(uri); },
            resource.size, resource.fingerprint,
            resource.size >= 64ull * 1024ull);
        if (resource.size >
            (std::numeric_limits<std::uint64_t>::max)() - plannedBytes)
            return fail("Changed resource total exceeds the overlay limit");
        plannedBytes += resource.size;
        if (onProgress)
            onProgress("plan-changed", index + 1, changed.size(),
                       plannedBytes);
    }
    const auto stagedPdx = stage.path / "patch.pdx";
    if (!writer.Write(px::PathToUtf8(stagedPdx),
                      [&](const std::uint64_t current,
                          const std::uint64_t total) {
                          if (onProgress)
                              onProgress("write-overlay", current, total,
                                         current);
                      }))
        return fail("Overlay PDX could not be written from changed resources");
    const auto verified = VerifyPackageOverlay(base, stagedPdx);
    if (!verified.valid || verified.changedResources != changed.size() ||
        verified.tombstones.size() != removed)
        return fail("Created overlay failed verification: " + verified.error);
    if (StaticDistributionFiles(base, baseParsed.manifest, recordedRuntime) !=
            baseStatic ||
        StaticDistributionFiles(target, targetParsed.manifest,
                                recordedRuntime) != targetStatic)
        return fail("Distribution runtime files changed during overlay creation");
    if (ReadBoundedRegularFile(base / "Package/manifest.json",
                               4ull * 1024ull * 1024ull) != baseManifestBefore ||
        ReadBoundedRegularFile(base / "Package/content-index.json",
                               128ull * 1024ull * 1024ull) != baseIndexBefore ||
        ReadBoundedRegularFile(target / "Package/manifest.json",
                               4ull * 1024ull * 1024ull) != targetManifestBefore ||
        ReadBoundedRegularFile(target / "Package/content-index.json",
                               128ull * 1024ull * 1024ull) != targetIndexBefore)
        return fail("Distribution metadata changed during overlay creation");
#ifdef _WIN32
    // The stage and output share a parent, so this move is on one volume.
    // Omitting MOVEFILE_REPLACE_EXISTING makes a late competing output fail
    // atomically, including on volumes that do not support hard links.
    if (!MoveFileExW(stagedPdx.c_str(), outputPath.c_str(),
                     MOVEFILE_WRITE_THROUGH))
        return fail("Overlay could not be published without replacing existing data: "
                    "Win32 error " + std::to_string(GetLastError()));
#else
    error.clear();
    std::filesystem::create_hard_link(stagedPdx, outputPath, error);
    if (error)
        return fail("Overlay could not be published without replacing existing data: " +
                    error.message());
#endif
    return {.created = true,
            .changedResources = verified.changedResources,
            .removedResources = removed,
            .changedRawBytes = verified.changedRawBytes};
}

static PackageOverlayBuildResult CreatePackageOverlayFromPlanImpl(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& artifactRoot,
    const sdk::PackagePlanResult& plan,
    const std::filesystem::path& playerExecutable,
    const std::filesystem::path& outputPath,
    const PackageOverlayBuildProgress& onProgress,
    const std::filesystem::path& signingKeyFile,
    const std::string_view optionalPackId,
    const std::filesystem::path& updateOverlay,
    const bool planOnly,
    const PreverifiedOverlayBase* preverifiedBase) {
    const auto fail = [](std::string message) {
        return PackageOverlayBuildResult{.error = std::move(message)};
    };
    if (!plan.valid || !plan.allInputsVerified)
        return fail("Direct overlay requires a complete AllInputs package plan");
    if (!baseDistribution.is_absolute() || !artifactRoot.is_absolute() ||
        !playerExecutable.is_absolute() || !outputPath.is_absolute() ||
        outputPath.extension() != ".pdx" || outputPath.filename().empty())
        return fail("Base, artifact, Player, and new .pdx output must be absolute paths");
    std::error_code error;
    const auto base = std::filesystem::canonical(baseDistribution, error);
    if (error || !std::filesystem::is_directory(base))
        return fail("Base distribution is not a readable directory");
    error.clear();
    const auto artifact = std::filesystem::canonical(artifactRoot, error);
    if (error || !std::filesystem::is_directory(artifact) || artifact == base)
        return fail("Artifact is missing or is the base distribution");
    error.clear();
    const auto outputParent =
        std::filesystem::canonical(outputPath.parent_path(), error);
    if (error || !std::filesystem::is_directory(outputParent) ||
        ExistingDirectoryIsWithin(outputParent, base) ||
        ExistingDirectoryIsWithin(outputParent, artifact))
        return fail("Overlay output parent is missing or inside the base or artifact");
    error.clear();
    if (std::filesystem::exists(outputPath, error) || error)
        return fail("Overlay output already exists or cannot be inspected");
    const bool signedOverlay = !signingKeyFile.empty();
    if (!updateOverlay.empty() && optionalPackId.empty())
        return fail("A game update is built against the released base, not on another update; "
                    "it replaces the previous update");
    if (!updateOverlay.empty() && !updateOverlay.is_absolute())
        return fail("The update an optional pack sits on must be an absolute path");
    if (!optionalPackId.empty() && !ValidOptionalPackId(optionalPackId))
        return fail("Optional pack ID must be 1-64 lowercase letters, digits or hyphens");

    const auto baseManifestBefore = ReadBoundedRegularFile(
        base / "Package/manifest.json", 4ull * 1024ull * 1024ull);
    const auto baseIndexBefore = ReadBoundedRegularFile(
        base / "Package/content-index.json", 128ull * 1024ull * 1024ull);
    if (!baseManifestBefore || !baseIndexBefore ||
        plan.manifestJson.empty() ||
        plan.manifestJson.size() > 4ull * 1024ull * 1024ull ||
        plan.contentIndexJson.empty() ||
        plan.contentIndexJson.size() > 128ull * 1024ull * 1024ull)
        return fail("A base or planned package document is unavailable or oversized");
    if (preverifiedBase &&
        (!preverifiedBase->error.empty() ||
         preverifiedBase->directory != base ||
         preverifiedBase->manifest != *baseManifestBefore ||
         preverifiedBase->index != *baseIndexBefore ||
         BaseArchiveStamps(base, *baseManifestBefore) !=
             std::optional{preverifiedBase->archives}))
        return fail(preverifiedBase->error.empty()
                        ? "Base package changed after content verification"
                        : preverifiedBase->error);
    const auto baseVerified = preverifiedBase
        ? preverifiedBase->contents
        : VerifyPackageContents(
              base, [&](const std::uint64_t current,
                        const std::uint64_t total,
                        const std::uint64_t rawBytes) {
                  if (onProgress)
                      onProgress("verify-base", current, total, rawBytes);
              });
    if (!baseVerified.valid)
        return fail("Base distribution failed content verification: " +
                    baseVerified.error);
    if (ReadBoundedRegularFile(base / "Package/manifest.json",
                               4ull * 1024ull * 1024ull) != baseManifestBefore ||
        ReadBoundedRegularFile(base / "Package/content-index.json",
                               128ull * 1024ull * 1024ull) != baseIndexBefore)
        return fail("Base package documents changed during verification");
    const auto installedBaseParsed =
        sdk::detail::ParsePackageManifest(*baseManifestBefore);
    if (!installedBaseParsed.Valid())
        return fail("Installed base manifest is invalid");
    if (!signedOverlay && !installedBaseParsed.manifest.publisherPublicKey.empty())
        return fail("This game pins a publisher key: sign the overlay with its private key (--signing-key)");
    std::string effectiveBaseManifest = *baseManifestBefore;
    std::string effectiveBaseIndex = *baseIndexBefore;
    std::optional<PackageUpdateDocuments> onUpdate;
    if (!updateOverlay.empty()) {
        onUpdate = VerifyPackageUpdate(base, updateOverlay);
        if (!onUpdate->valid) return fail(onUpdate->error);
        effectiveBaseManifest = onUpdate->manifestJson;
        effectiveBaseIndex = onUpdate->contentIndexJson;
    }
    const auto baseParsed =
        sdk::detail::ParsePackageManifest(effectiveBaseManifest);
    const auto targetParsed = sdk::detail::ParsePackageManifest(plan.manifestJson);
    if (!baseParsed.Valid() || !targetParsed.Valid() ||
        baseParsed.manifest.gameId != targetParsed.manifest.gameId ||
        baseParsed.manifest.engineVersion != targetParsed.manifest.engineVersion ||
        baseParsed.manifest.publisherPublicKey !=
            targetParsed.manifest.publisherPublicKey ||
        baseParsed.manifest.packageFingerprint ==
            targetParsed.manifest.packageFingerprint)
        return fail("Base and plan are not distinct compatible package versions");
    if (signedOverlay && baseParsed.manifest.publisherPublicKey.empty())
        return fail("A signed overlay needs a game packed with --publisher-key");
    if (!optionalPackId.empty() &&
        (baseParsed.manifest.contentVersion !=
             targetParsed.manifest.contentVersion ||
         baseParsed.manifest.saveVersion != targetParsed.manifest.saveVersion ||
         baseParsed.manifest.persistenceDataId !=
             targetParsed.manifest.persistenceDataId ||
         baseParsed.manifest.persistenceKeyId !=
             targetParsed.manifest.persistenceKeyId))
        return fail("Optional overlays cannot change save or content version identity");
    const auto baseEntries =
        ParseIndexedResources(effectiveBaseIndex, baseParsed.manifest);
    const auto targetEntries =
        ParseIndexedResources(plan.contentIndexJson, targetParsed.manifest);
    if (!baseEntries || !targetEntries ||
        targetEntries->size() != plan.resources.size())
        return fail("Base or planned content inventory is invalid");
    std::unordered_map<std::string, const sdk::PackagePlannedResource*> sources;
    sources.reserve(plan.resources.size());
    for (const auto& source : plan.resources) {
        const auto indexed = targetEntries->find(source.uri);
        if (indexed == targetEntries->end() ||
            indexed->second.fingerprint != source.fingerprint ||
            indexed->second.size != source.size ||
            !sources.emplace(source.uri, &source).second)
            return fail("Planned source differs from its content index: " +
                        source.uri);
    }
#ifdef _WIN32
    auto runtimeInputs = LockRuntimeInputs(
        base, installedBaseParsed.manifest, playerExecutable);
    if (!runtimeInputs)
        return fail("Base runtime or Player inputs cannot be held read-only");
#endif
    if (!RuntimeInputsMatchBase(base, installedBaseParsed.manifest,
                                playerExecutable))
        return fail(
            ReadRecordedRuntime(base).state == RecordedRuntime::State::Absent
                ? "Player or runtime libraries differ from the base distribution, "
                  "which does not record the runtime it was packed with; repack "
                  "it with this Packager"
                : "Player or runtime libraries differ from the base distribution");

    std::vector<IndexedResource> changed;
    for (const auto& [uri, resource] : *targetEntries) {
        const auto old = baseEntries->find(uri);
        if (old == baseEntries->end() ||
            old->second.fingerprint != resource.fingerprint ||
            old->second.size != resource.size)
            changed.push_back(resource);
    }
    // AllInputs planning checked every artifact byte. The overlay writer only
    // opens changed sources; unchanged entries are supplied by the verified
    // base. Re-resolve the sources that can actually enter the new PDX so an
    // artifact with tens of thousands of unchanged files avoids another full
    // filesystem canonicalization pass.
    for (const auto& resource : changed) {
        const auto* source = sources.at(resource.uri);
        if (source->source.empty()) continue;
        error.clear();
        const auto canonicalSource =
            std::filesystem::canonical(source->source, error);
        if (error || !ExistingDirectoryIsWithin(
                         canonicalSource.parent_path(), artifact))
            return fail("Planned source escapes the artifact: " + resource.uri);
    }
    std::uint64_t removed = 0;
    for (const auto& [uri, resource] : *baseEntries) {
        (void)resource;
        if (!targetEntries->contains(uri)) ++removed;
    }
    std::uint64_t changedRawBytes = 0;
    for (const auto& resource : changed) {
        if (resource.size >
            (std::numeric_limits<std::uint64_t>::max)() - changedRawBytes)
            return fail("Changed resource total exceeds the overlay limit");
        changedRawBytes += resource.size;
    }
    const auto baseManifestHash = FingerprintText(effectiveBaseManifest);
    const auto baseIndexHash = FingerprintText(effectiveBaseIndex);
    const auto targetManifestHash = FingerprintText(plan.manifestJson);
    const auto targetIndexHash = FingerprintText(plan.contentIndexJson);
    if (!baseManifestHash || !baseIndexHash || !targetManifestHash ||
        !targetIndexHash)
        return fail("Overlay metadata hashing failed");
    Json metadata{
        {"format", "PrismatiXPackageOverlay"},
        {"schemaRevision", 1},
        {"gameId", baseParsed.manifest.gameId},
        {"basePackageFingerprint", baseParsed.manifest.packageFingerprint},
        {"targetPackageFingerprint", targetParsed.manifest.packageFingerprint},
        {"baseManifestSha256", *baseManifestHash},
        {"baseContentIndexSha256", *baseIndexHash},
        {"targetManifestSha256", *targetManifestHash},
        {"targetContentIndexSha256", *targetIndexHash}};
    if (!optionalPackId.empty()) {
        metadata["kind"] = "optional";
        metadata["optionalId"] = optionalPackId;
    }
    const std::string metadataText = metadata.dump();
    if (metadataText.size() > 16ull * 1024ull)
        return fail("Overlay metadata exceeds its format limit");
    std::optional<Bytes> signature;
    if (signedOverlay) {
        auto keyText = ReadBoundedRegularFile(signingKeyFile, 256);
        if (!keyText)
            return fail("Overlay signing key file is missing or unsafe");
        const auto first = keyText->find_first_not_of(" \r\n\t");
        const auto last = keyText->find_last_not_of(" \r\n\t");
        if (first == std::string::npos)
            return fail("Overlay signing key file is empty");
        auto keyHex = keyText->substr(first, last - first + 1);
        const auto signedHex = SignOverlayMetadata(
            metadataText, keyHex, baseParsed.manifest.publisherPublicKey);
        std::fill(keyHex.begin(), keyHex.end(), '\0');
        std::fill(keyText->begin(), keyText->end(), '\0');
        if (!signedHex)
            return fail("Overlay signing key does not match the pinned publisher key");
        signature.emplace();
        signature->reserve(64);
        for (std::size_t index = 0; index < signedHex->size(); index += 2) {
            const auto nibble = [](const char value) -> std::uint8_t {
                return value <= '9' ? value - '0' : value - 'a' + 10;
            };
            signature->push_back(static_cast<std::uint8_t>(
                (nibble((*signedHex)[index]) << 4) |
                nibble((*signedHex)[index + 1])));
        }
    }

    if (planOnly && preverifiedBase &&
        BaseArchiveStamps(base, *baseManifestBefore) !=
            std::optional{preverifiedBase->archives})
        return fail("Base package changed after content verification");
    if (planOnly)
        return {.planned = true,
                .changedResources = changed.size(),
                .removedResources = removed,
                .changedRawBytes = changedRawBytes};

    const auto stagedName =
        px::PathToUtf8(outputPath.filename()) + ".staging-" +
        baseManifestHash->substr(0, 8) + targetManifestHash->substr(0, 8);
    OwnedOverlayStage stage{outputParent / px::PathFromUtf8(stagedName)};
    error.clear();
    if (!std::filesystem::create_directory(stage.path, error) || error)
        return fail("A prior overlay staging directory exists or cannot be created");
    stage.created = true;
    ArchiveStreamWriter writer;
    const auto addText = [&writer](const std::string_view uri,
                                   const std::string& value) {
        writer.AddData(std::string(uri), Bytes(value.begin(), value.end()));
    };
    addText(kPackageOverlayManifestUri, metadataText);
    addText(kPackageOverlayTargetManifestUri, plan.manifestJson);
    addText(kPackageOverlayTargetIndexUri, plan.contentIndexJson);
    if (signature)
        writer.AddData(std::string(kPackageOverlaySignatureUri),
                       std::move(*signature));
    std::uint64_t plannedBytes = 0;
    if (onProgress) onProgress("plan-changed", 0, changed.size(), 0);
    for (std::size_t index = 0; index < changed.size(); ++index) {
        const auto& resource = changed[index];
        const auto* source = sources.at(resource.uri);
        if (!source->source.empty())
            writer.AddFile(resource.uri, source->source, resource.size,
                           resource.fingerprint,
                           resource.size >= 64ull * 1024ull);
        else
            writer.AddData(resource.uri, source->generatedData);
        if (resource.size >
            (std::numeric_limits<std::uint64_t>::max)() - plannedBytes)
            return fail("Changed resource total exceeds the overlay limit");
        plannedBytes += resource.size;
        if (onProgress)
            onProgress("plan-changed", index + 1, changed.size(), plannedBytes);
    }
    const auto stagedPdx = stage.path / "patch.pdx";
    if (!writer.Write(px::PathToUtf8(stagedPdx),
                      [&](const std::uint64_t current,
                          const std::uint64_t total) {
                          if (onProgress)
                              onProgress("write-overlay", current, total,
                                         current);
                      }))
        return fail("Overlay PDX could not be written from planned resources");
    const auto verified = VerifyPackageOverlayFromDocuments(
        effectiveBaseManifest, effectiveBaseIndex, stagedPdx);
    if (!verified.valid || verified.changedResources != changed.size() ||
        verified.tombstones.size() != removed)
        return fail("Created overlay failed verification: " + verified.error);
    if (onUpdate) {
        const auto current = VerifyPackageUpdate(base, updateOverlay);
        if (!current.valid || current.manifestJson != effectiveBaseManifest ||
            current.contentIndexJson != effectiveBaseIndex)
            return fail("The update changed during overlay creation");
    }
#ifdef _WIN32
    const bool runtimeUnchanged = RuntimeInputNamesStillMatch(
        base, installedBaseParsed.manifest, playerExecutable, *runtimeInputs);
#else
    const bool runtimeUnchanged = RuntimeInputsMatchBase(
        base, installedBaseParsed.manifest, playerExecutable);
#endif
    if (!runtimeUnchanged ||
        (preverifiedBase &&
         BaseArchiveStamps(base, *baseManifestBefore) !=
             std::optional{preverifiedBase->archives}) ||
        ReadBoundedRegularFile(base / "Package/manifest.json",
                               4ull * 1024ull * 1024ull) != baseManifestBefore ||
        ReadBoundedRegularFile(base / "Package/content-index.json",
                               128ull * 1024ull * 1024ull) != baseIndexBefore)
        return fail("Base runtime or metadata changed during overlay creation");
#ifdef _WIN32
    if (!MoveFileExW(stagedPdx.c_str(), outputPath.c_str(),
                     MOVEFILE_WRITE_THROUGH))
        return fail("Overlay could not be published without replacing existing data: "
                    "Win32 error " + std::to_string(GetLastError()));
#else
    error.clear();
    std::filesystem::create_hard_link(stagedPdx, outputPath, error);
    if (error)
        return fail("Overlay could not be published without replacing existing data: " +
                    error.message());
#endif
    return {.created = true,
            .changedResources = verified.changedResources,
            .removedResources = removed,
            .changedRawBytes = verified.changedRawBytes};
}

PackageOverlayBuildResult CreatePackageOverlayFromPlan(
    const std::filesystem::path& baseDistribution,
    const std::filesystem::path& artifactRoot,
    const sdk::PackagePlanResult& plan,
    const std::filesystem::path& playerExecutable,
    const std::filesystem::path& outputPath,
    const PackageOverlayBuildProgress& onProgress,
    const std::filesystem::path& signingKeyFile,
    const std::string_view optionalPackId,
    const std::filesystem::path& updateOverlay,
    const bool planOnly) {
    return CreatePackageOverlayFromPlanImpl(
        baseDistribution, artifactRoot, plan, playerExecutable, outputPath,
        onProgress, signingKeyFile, optionalPackId, updateOverlay,
        planOnly, nullptr);
}

PackageOverlayBuildResult CreatePackageOverlayFromRequest(
    const std::filesystem::path& baseDistribution,
    const sdk::PackageRequest& request,
    const std::filesystem::path& outputPath,
    const sdk::PackageEventSink& onPackageEvent,
    const PackageOverlayBuildProgress& onProgress,
    const std::filesystem::path& signingKeyFile,
    const std::string_view optionalPackId,
    const std::filesystem::path& updateOverlay,
    const bool planOnly) {
    std::mutex callbackMutex;
    const auto serializedProgress = [&](const std::string_view phase,
                                        const std::uint64_t current,
                                        const std::uint64_t total,
                                        const std::uint64_t rawBytes) {
        if (!onProgress) return;
        std::lock_guard lock(callbackMutex);
        onProgress(phase, current, total, rawBytes);
    };
    const auto serializedEvent = [&](const sdk::PackageEvent& event) {
        if (!onPackageEvent) return;
        std::lock_guard lock(callbackMutex);
        onPackageEvent(event);
    };
#ifdef _WIN32
    // Holding the base archives with FILE_SHARE_READ keeps their bytes fixed
    // while the independent artifact sources are hashed on the main thread.
    std::stop_source stopBase;
    auto baseFuture = std::async(std::launch::async, [&] {
        return VerifyBaseForOverlay(baseDistribution, serializedProgress,
                                    stopBase.get_token());
    });
#endif
    auto plan = sdk::PlanPackageRequest(
        request, serializedEvent, sdk::PackageValidationDepth::AllInputs);
#ifdef _WIN32
    if (!plan.valid) stopBase.request_stop();
    auto base = baseFuture.get();
#else
    // POSIX advisory locks cannot prevent another writer from replacing the
    // archive. Keep the original verification order on those platforms.
    auto base = VerifyBaseForOverlay(baseDistribution, serializedProgress);
#endif
    if (!plan.valid) {
        PackageOverlayBuildResult result;
        result.error = plan.diagnostics.empty()
            ? "Package planning failed"
            : plan.diagnostics.front().message;
        result.diagnostics = std::move(plan.diagnostics);
        return result;
    }
    if (!base.error.empty()) return {.error = std::move(base.error)};
    return CreatePackageOverlayFromPlanImpl(
        baseDistribution, request.projectRoot, plan, request.playerExecutable,
        outputPath, serializedProgress, signingKeyFile, optionalPackId,
        updateOverlay, planOnly, &base);
}

}  // namespace px::io
