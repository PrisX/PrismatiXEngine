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
    // The file itself could not be read and its previous generation
    // (PreviousGenerationPath) was loaded instead.
    bool previousGeneration = false;

    [[nodiscard]] bool Loaded() const {
        return status == PersistLoadStatus::Loaded && value.has_value();
    }
    [[nodiscard]] bool UsedFallback() const {
        return Loaded() && readerIndex > 0;
    }
};

// Packages derive persistence encryption solely from a stable game-data
// identity. DeriveLegacyPersistenceKey turns an explicit secret into a key
// (`--inspect-save --secret`, tests).
//
// Security: every input here ships in the game's own Package/manifest.json
// (the game ID), and the Player has to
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
    std::string keyId;   // kGameDataPersistenceKeyId
    std::string dataId;  // the game ID
};

struct PersistenceKeys {
    crypto::Key primary{};
    // Read-only keys a file may also open with; a file one of them opens is
    // backed up and rewritten with `primary` on its next save. Packages name
    // none: every release of a game uses the same game-data key.
    std::vector<crypto::Key> fallbacks;
};

// The one place the Player and `--inspect-save` choose persistence keys.
// Returns nothing when the identity names no key: there is deliberately no
// engine-wide default, since a constant shared by every game would let one
// game's saves load in (and be forged for) any other.
[[nodiscard]] std::optional<PersistenceKeys> SelectPersistenceKeys(
    const PersistenceIdentity& identity);

// Every persistence file keeps one previous generation beside it: before a
// write replaces the file, the file's current contents become
// `<file>.prev`, provided they still read with the writer's key. A file this
// build cannot read is instead kept as `<file>.unreadable.bak`
// (BackupPersistenceFile), and the write fails when that copy cannot be
// made; the previous generation stays as it was. Loading falls back to the
// previous generation only when the file was read and is damaged (empty, cut
// short, failing authentication or parsing), never on an I/O error, and a
// file that was deleted stays deleted.
[[nodiscard]] std::filesystem::path PreviousGenerationPath(
    const std::filesystem::path& path);

// What the caller knows about the file a write replaces.
enum class ReplacedFile {
    // Nothing: the write reads it to tell.
    Check,
    // The caller read it with this key in the same operation.
    Readable,
    // The caller found it unreadable (and loaded its previous generation).
    Unreadable,
};

// Replaces a persistence file with already encoded bytes, keeping its
// previous generation as described above.
bool WritePersistenceFile(const std::filesystem::path& path,
                          std::span<const std::uint8_t> bytes,
                          const crypto::Key* key,
                          ReplacedFile replaced = ReplacedFile::Check);

bool SaveJson(const std::string& path, const Json& json, const crypto::Key* key,
              ReplacedFile replaced = ReplacedFile::Check);
// Writes an already serialized JSON document. Thread-safe for distinct paths,
// so callers can serialize on the main thread and write from a worker.
bool SaveJsonText(const std::string& path, std::string_view jsonText,
                  const crypto::Key* key, ReplacedFile replaced = ReplacedFile::Check);
// Shared bounded JSON grammar for persistence readers and envelope inspection.
[[nodiscard]] std::optional<Json> ParsePersistenceJson(std::string_view text);
[[nodiscard]] std::optional<Json> LoadJson(const std::string& path, const crypto::Key* key);
[[nodiscard]] PersistLoadResult LoadJsonWithFallback(
    const std::string& path, const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {});
[[nodiscard]] PersistLoadResult LoadJsonPathWithFallback(
    const std::filesystem::path& path, const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {});
// Creates a non-overwriting sibling copy `<file>.<reason>.bak` before the
// file is replaced: a legacy-key payload promoted to the current writer, or a
// file this build cannot read. The backup is intentionally retained.
[[nodiscard]] bool BackupPersistenceFile(const std::string& path,
                                         std::string_view reason = "legacy");

[[nodiscard]] std::string Base64Encode(const std::vector<std::uint8_t>& data);
[[nodiscard]] std::vector<std::uint8_t> Base64Decode(const std::string& text);

}
