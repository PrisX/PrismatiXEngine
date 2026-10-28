#pragma once

#include "Engine/IO/Crypto.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace px::progress {

using Json = nlohmann::json;

inline constexpr std::string_view kGameDataPersistenceKeyId = "game-data-v1";

enum class PersistLoadStatus {
    Missing,
    Loaded,
    Failed,
};

struct PersistLoadResult {
    PersistLoadStatus status = PersistLoadStatus::Missing;
    std::optional<Json> value;
    // Zero identifies the primary reader; fallback readers are one-based.
    std::size_t readerIndex = (std::numeric_limits<std::size_t>::max)();

    [[nodiscard]] bool Loaded() const {
        return status == PersistLoadStatus::Loaded && value.has_value();
    }
    [[nodiscard]] bool UsedFallback() const {
        return Loaded() && readerIndex > 0;
    }
};

// New packages derive persistence encryption solely from a stable game-data
// identity. Legacy packages used an archive key or content fingerprint.
//
// Security: every input here ships in the game's own Package/manifest.json
// (the game ID, a legacy archive key or fingerprint), and the Player has to
// open saves offline, so whoever has the game can derive its key. AES-GCM
// makes saves, settings and the profile tamper-evident against corruption and
// casual editing, and keeps one game's files out of another game; it is not
// secrecy from, or protection against, a player who reads the engine source.
// See docs/shipping.md#what-save-encryption-protects.
[[nodiscard]] crypto::Key DeriveGameDataPersistenceKey(
    std::string_view gameDataId);
[[nodiscard]] crypto::Key DeriveLegacyPersistenceKey(
    std::string_view legacySecret);

// What a package manifest says about its persistence key.
struct PersistenceIdentity {
    std::string keyId;   // kGameDataPersistenceKeyId, or empty for a legacy manifest
    std::string dataId;  // the game ID, for kGameDataPersistenceKeyId
    std::string legacySecret;  // a legacy manifest's archive key or fingerprint
    std::vector<std::string> legacyReaderSecrets;  // keys earlier releases wrote with
};

struct PersistenceKeys {
    crypto::Key primary{};
    // Read-only keys of earlier releases; a file one of them opens is backed
    // up and rewritten with `primary` on its next save.
    std::vector<crypto::Key> fallbacks;
};

// The one place the Player and `--inspect-save` choose persistence keys.
// Returns nothing when the identity names no key: there is deliberately no
// engine-wide default, since a constant shared by every game would let one
// game's saves load in (and be forged for) any other.
[[nodiscard]] std::optional<PersistenceKeys> SelectPersistenceKeys(
    const PersistenceIdentity& identity);

bool SaveJson(const std::string& path, const Json& json, const crypto::Key* key);
// Writes an already serialized JSON document. Thread-safe for distinct paths,
// so callers can serialize on the main thread and write from a worker.
bool SaveJsonText(const std::string& path, std::string_view jsonText,
                  const crypto::Key* key);
// Shared bounded JSON grammar for persistence readers and envelope inspection.
[[nodiscard]] std::optional<Json> ParsePersistenceJson(std::string_view text);
[[nodiscard]] std::optional<Json> LoadJson(const std::string& path, const crypto::Key* key);
[[nodiscard]] PersistLoadResult LoadJsonWithFallback(
    const std::string& path, const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {});
[[nodiscard]] PersistLoadResult LoadJsonPathWithFallback(
    const std::filesystem::path& path, const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {});
// Creates a non-overwriting sibling copy before a legacy-key payload is
// promoted to the current writer. The backup is intentionally retained.
[[nodiscard]] bool BackupPersistenceFile(const std::string& path);

[[nodiscard]] std::string Base64Encode(const std::vector<std::uint8_t>& data);
[[nodiscard]] std::vector<std::uint8_t> Base64Decode(const std::string& text);

}
