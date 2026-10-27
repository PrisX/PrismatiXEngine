#include "Engine/Progression/Persist.h"
#include "Engine/Support/Utf8Path.h"

#include "Engine/Support/Logger.h"
#include "Engine/IO/AtomicFile.h"
#include "Engine/Diagnostics/Diagnostic.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <unordered_set>
#include <stdexcept>

namespace px::progress {

namespace {
constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::string_view kPersistMagic = "PRISMATIX-PERSIST\n";
constexpr std::uintmax_t kMaxPersistFileSize = 64ull * 1024ull * 1024ull;

std::filesystem::path AsPath(const std::string& path) {
    return PathFromUtf8(path);
}

std::optional<Json> DecodeJson(const crypto::Bytes& source,
                               const std::filesystem::path& path,
                               const crypto::Key* key) {
    crypto::Bytes bytes = source;
    if (key) {
        const auto filename = path.filename().u8string();
        bytes = crypto::Decrypt(
            bytes, *key, crypto::DeriveIv(std::string(filename.begin(), filename.end())));
        if (bytes.empty()) return std::nullopt;
    }
    const std::string_view payload(
        reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!payload.starts_with(kPersistMagic)) return std::nullopt;
    return ParsePersistenceJson(payload.substr(kPersistMagic.size()));
}
}

std::optional<Json> ParsePersistenceJson(const std::string_view text) {
    if (text.empty() || text.size() > kMaxPersistFileSize) return std::nullopt;
    try {
        std::vector<std::unordered_set<std::string>> objectKeys;
        auto parsed = Json::parse(text, [&](int depth, Json::parse_event_t event, Json& value) {
            if (depth > 128) throw std::invalid_argument("Persistence JSON exceeds 128 levels");
            if (event == Json::parse_event_t::object_start) objectKeys.emplace_back();
            else if (event == Json::parse_event_t::object_end) objectKeys.pop_back();
            else if (event == Json::parse_event_t::key &&
                     !objectKeys.back().insert(value.get<std::string>()).second)
                throw std::invalid_argument("Duplicate persistence JSON key");
            if (event == Json::parse_event_t::value && value.is_number_float() &&
                !std::isfinite(value.get<double>()))
                throw std::invalid_argument("Non-finite persistence number");
            return true;
        }, false);
        if (parsed.is_discarded()) return std::nullopt;
        return parsed;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

crypto::Key DeriveGameDataPersistenceKey(const std::string_view gameDataId) {
    return crypto::DeriveKey("PrismatiXPersistence|" +
                             std::string(kGameDataPersistenceKeyId) + "|" +
                             std::string(gameDataId));
}

crypto::Key DeriveLegacyPersistenceKey(const std::string_view legacySecret) {
    return crypto::DeriveKey(std::string(legacySecret) + "|px-save");
}

std::optional<PersistenceKeys> SelectPersistenceKeys(
    const PersistenceIdentity& identity) {
    PersistenceKeys keys;
    if (identity.keyId == kGameDataPersistenceKeyId) {
        if (identity.dataId.empty()) return std::nullopt;
        keys.primary = DeriveGameDataPersistenceKey(identity.dataId);
        for (const auto& secret : identity.legacyReaderSecrets) {
            if (secret.empty()) continue;
            const auto key = DeriveLegacyPersistenceKey(secret);
            if (key != keys.primary &&
                std::ranges::find(keys.fallbacks, key) == keys.fallbacks.end())
                keys.fallbacks.push_back(key);
        }
        return keys;
    }
    if (!identity.keyId.empty() || identity.legacySecret.empty())
        return std::nullopt;
    keys.primary = DeriveLegacyPersistenceKey(identity.legacySecret);
    return keys;
}

std::string Base64Encode(const std::vector<std::uint8_t>& data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        const std::uint32_t n = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += kAlphabet[(n >> 6) & 63];
        out += kAlphabet[n & 63];
    }
    if (i < data.size()) {
        std::uint32_t n = data[i] << 16;
        const bool two = (i + 1 < data.size());
        if (two) n |= data[i + 1] << 8;
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += two ? kAlphabet[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::vector<std::uint8_t> Base64Decode(const std::string& text) {
    std::array<int, 256> rev;
    rev.fill(-1);
    for (int i = 0; i < 64; ++i) {
        rev[static_cast<unsigned char>(kAlphabet[i])] = i;
    }
    std::vector<std::uint8_t> out;
    int val = 0, bits = 0;
    for (char c : text) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        const int d = rev[static_cast<unsigned char>(c)];
        if (d < 0) continue;
        val = (val << 6) | d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((val >> bits) & 0xFF));
        }
    }
    return out;
}

bool SaveJson(const std::string& path, const Json& json, const crypto::Key* key) {
    return SaveJsonText(path, json.dump(), key);
}

bool SaveJsonText(const std::string& path, const std::string_view jsonText,
                  const crypto::Key* key) {
    std::error_code ec;
    std::filesystem::create_directories(AsPath(path).parent_path(), ec);

    std::string text;
    text.reserve(kPersistMagic.size() + jsonText.size());
    text.append(kPersistMagic);
    text.append(jsonText);
    crypto::Bytes bytes(text.begin(), text.end());
    if (key) {
        bytes = crypto::Encrypt(bytes, *key, crypto::DeriveIv(AsPath(path).filename().string()));
    }
    const Status status = io::AtomicFile::WriteBinary(AsPath(path), bytes);
    if (!status) for (const auto& diagnostic : status.Diagnostics()) diag::Emit(diagnostic);
    return static_cast<bool>(status);
}

std::optional<Json> LoadJson(const std::string& path, const crypto::Key* key) {
    auto result = LoadJsonWithFallback(path, key);
    return result.Loaded() ? std::move(result.value) : std::nullopt;
}

PersistLoadResult LoadJsonWithFallback(
    const std::string& path, const crypto::Key* primaryKey,
    const std::span<const crypto::Key> fallbackKeys) {
    return LoadJsonPathWithFallback(AsPath(path), primaryKey, fallbackKeys);
}

PersistLoadResult LoadJsonPathWithFallback(
    const std::filesystem::path& nativePath, const crypto::Key* primaryKey,
    const std::span<const crypto::Key> fallbackKeys) {
    const auto utf8Path = nativePath.u8string();
    const std::string path(utf8Path.begin(), utf8Path.end());
    // A profile, config, or save slot is optional until the user creates it.
    // "Not present" is therefore a valid state, while an existing unreadable
    // file is a visible persistence failure.
    if (!std::filesystem::exists(nativePath)) {
        return {.status = PersistLoadStatus::Missing};
    }
    std::ifstream in(nativePath, std::ios::binary | std::ios::ate);
    if (!in) {
        diag::Diagnostic d{.severity=diag::Severity::Error,.code="PXPERSIST6001",.category="Persistence",.message="Persistence file could not be read: "+path};d.source.path=path;diag::Emit(d);return {.status = PersistLoadStatus::Failed};
    }
    const std::streamsize size = in.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > kMaxPersistFileSize) {
        diag::Diagnostic d{.severity=diag::Severity::Error,.code="PXPERSIST6006",.category="Persistence",.message="Persistence file has an invalid or excessive size: "+path};d.source.path=path;diag::Emit(d);return {.status = PersistLoadStatus::Failed};
    }
    in.seekg(0, std::ios::beg);
    crypto::Bytes bytes(static_cast<std::size_t>(size));
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), size)) {
        diag::Diagnostic d{.severity=diag::Severity::Error,.code="PXPERSIST6005",.category="Persistence",.message="Persistence file could not be fully read: "+path};d.source.path=path;diag::Emit(d);
        return {.status = PersistLoadStatus::Failed};
    }

    if (auto json = DecodeJson(bytes, nativePath, primaryKey)) {
        return {.status = PersistLoadStatus::Loaded,
                .value = std::move(json),
                .readerIndex = 0};
    }
    for (std::size_t index = 0; index < fallbackKeys.size(); ++index) {
        if (primaryKey && fallbackKeys[index] == *primaryKey) continue;
        bool duplicate = false;
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (fallbackKeys[prior] == fallbackKeys[index]) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (auto json = DecodeJson(bytes, nativePath, &fallbackKeys[index])) {
            return {.status = PersistLoadStatus::Loaded,
                    .value = std::move(json),
                    .readerIndex = index + 1};
        }
    }
    diag::Diagnostic d{
        .severity = diag::Severity::Error,
        .code = "PXPERSIST6007",
        .category = "Persistence",
        .message = "Persistence file exists but no configured reader could authenticate it: " +
                   path,
        .details =
            "The original file was left unchanged. Restore a matching package key or backup before writing."};
    d.source.path = path;
    diag::Emit(d);
    return {.status = PersistLoadStatus::Failed};
}

bool BackupPersistenceFile(const std::string& path) {
    const std::filesystem::path source = AsPath(path);
    if (!std::filesystem::is_regular_file(source)) return false;
    for (std::size_t index = 0; index < 64; ++index) {
        std::filesystem::path backup = source;
        backup += index == 0
                      ? ".legacy.bak"
                      : ".legacy." + std::to_string(index) + ".bak";
        std::error_code error;
        if (std::filesystem::exists(backup, error)) {
            if (!error) continue;
        } else if (!error &&
                   std::filesystem::copy_file(
                       source, backup,
                       std::filesystem::copy_options::none, error)) {
            return true;
        }
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXPERSIST6008",
            .category = "Persistence",
            .message = "Persistence file could not be backed up before key migration: " +
                       path,
            .details = error.message()};
        diagnostic.source.path = path;
        diag::Emit(std::move(diagnostic));
        return false;
    }
    diag::Diagnostic diagnostic{
        .severity = diag::Severity::Error,
        .code = "PXPERSIST6009",
        .category = "Persistence",
        .message = "Persistence backup limit was reached before key migration: " +
                   path};
    diagnostic.source.path = path;
    diag::Emit(std::move(diagnostic));
    return false;
}

}
