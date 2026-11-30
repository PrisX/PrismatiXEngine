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

// Whether a file's current bytes are a complete write of this key: the
// authenticated decryption proves an encrypted file whole, a plain file has
// to parse.
bool StillReadable(const crypto::Bytes& bytes, const std::filesystem::path& path,
                   const crypto::Key* key) {
    if (!key) return DecodeJson(bytes, path, nullptr).has_value();
    const auto filename = path.filename().u8string();
    const crypto::Bytes plain = crypto::Decrypt(
        bytes, *key, crypto::DeriveIv(std::string(filename.begin(), filename.end())));
    return std::string_view(reinterpret_cast<const char*>(plain.data()), plain.size())
        .starts_with(kPersistMagic);
}

diag::Diagnostic PersistError(const std::string_view code, std::string message,
                              const std::string& path, std::string details = {}) {
    diag::Diagnostic d{.severity = diag::Severity::Error,
                       .code = std::string(code),
                       .category = "Persistence",
                       .message = std::move(message),
                       .details = std::move(details)};
    d.source.path = path;
    return d;
}

struct FileRead {
    PersistLoadResult result;
    std::optional<diag::Diagnostic> failure;
    // The bytes were read and are not a complete file (empty, cut short,
    // failing authentication or parsing), as a write interrupted by a crash
    // or power loss leaves it. An I/O error is no such evidence.
    bool damaged = false;
};

FileRead ReadPersistenceFile(const std::filesystem::path& nativePath,
                             const crypto::Key* primaryKey,
                             const std::span<const crypto::Key> fallbackKeys) {
    const auto utf8Path = nativePath.u8string();
    const std::string path(utf8Path.begin(), utf8Path.end());
    const auto failed = [&](const std::string_view code, std::string message,
                            const bool damaged, std::string details = {}) {
        return FileRead{.result = {.status = PersistLoadStatus::Failed},
                        .failure = PersistError(code, std::move(message), path,
                                                std::move(details)),
                        .damaged = damaged};
    };
    // A profile, config, or save slot is optional until the user creates it.
    // "Not present" is therefore a valid state, while an existing unreadable
    // file is a visible persistence failure.
    if (!std::filesystem::exists(nativePath)) {
        return {.result = {.status = PersistLoadStatus::Missing}};
    }
    std::ifstream in(nativePath, std::ios::binary | std::ios::ate);
    if (!in) return failed("PXPERSIST6001", "Persistence file could not be read: " + path, false);
    const std::streamsize size = in.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > kMaxPersistFileSize) {
        return failed("PXPERSIST6006",
                      "Persistence file has an invalid or excessive size: " + path, size >= 0);
    }
    in.seekg(0, std::ios::beg);
    crypto::Bytes bytes(static_cast<std::size_t>(size));
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), size))
        return failed("PXPERSIST6005", "Persistence file could not be fully read: " + path, false);

    if (auto json = DecodeJson(bytes, nativePath, primaryKey)) {
        return {.result = {.status = PersistLoadStatus::Loaded,
                           .value = std::move(json),
                           .readerIndex = 0}};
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
            return {.result = {.status = PersistLoadStatus::Loaded,
                               .value = std::move(json),
                               .readerIndex = index + 1}};
        }
    }
    return failed(
        "PXPERSIST6007",
        "Persistence file exists but no configured reader could authenticate it: " + path, true,
        "The original file was left unchanged. Restore a matching package key or backup before writing.");
}

std::optional<crypto::Bytes> ReadBoundedBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamsize size = in.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > kMaxPersistFileSize) return std::nullopt;
    in.seekg(0, std::ios::beg);
    crypto::Bytes bytes(static_cast<std::size_t>(size));
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), size)) return std::nullopt;
    return bytes;
}

void EmitStatus(const Status& status, const diag::Severity severity) {
    for (auto diagnostic : status.Diagnostics()) {
        diagnostic.severity = severity;
        diag::Emit(std::move(diagnostic));
    }
}
}

std::filesystem::path PreviousGenerationPath(const std::filesystem::path& path) {
    std::filesystem::path previous = path;
    previous += ".prev";
    return previous;
}

namespace {
// Makes the file being replaced the previous generation. A hard link costs
// no copy (its data is already on disk); where links are refused (FAT, the
// browser's in-memory file system) the bytes are copied. The directory is
// flushed by the write that follows.
Status KeepAsPreviousGeneration(const std::filesystem::path& path,
                                const std::filesystem::path& previous,
                                const std::optional<crypto::Bytes>& readBytes) {
    const std::filesystem::path staged = io::AtomicFile::TemporaryPathFor(previous);
    std::error_code error;
    std::filesystem::create_hard_link(path, staged, error);
    if (!error) {
        const Status renamed =
            io::AtomicFile::Replace(staged, previous, io::AtomicFile::DirectorySync::Later);
        if (!renamed) std::filesystem::remove(staged, error);
        return renamed;
    }
    const auto bytes = readBytes ? readBytes : ReadBoundedBytes(path);
    if (!bytes) {
        return Status::Fail(PersistError("PXPERSIST6011",
                                         "Persistence file could not be read to keep it: " +
                                             PathToUtf8(path),
                                         PathToUtf8(path)));
    }
    return io::AtomicFile::WriteBinary(previous, *bytes, io::AtomicFile::DirectorySync::Later);
}
}  // namespace

bool WritePersistenceFile(const std::filesystem::path& path,
                          const std::span<const std::uint8_t> bytes,
                          const crypto::Key* key, const ReplacedFile replaced) {
    const std::filesystem::path previous = PreviousGenerationPath(path);
    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        std::optional<crypto::Bytes> current;
        bool readable = replaced == ReplacedFile::Readable;
        if (replaced == ReplacedFile::Check) {
            current = ReadBoundedBytes(path);
            readable = current && StillReadable(*current, path, key);
        }
        if (readable) {
            // When this fails the write still goes ahead; the older previous
            // generation then stays in place.
            EmitStatus(KeepAsPreviousGeneration(path, previous, current), diag::Severity::Warning);
        } else if (!BackupPersistenceFile(PathToUtf8(path), "unreadable")) {
            // A file this build cannot read is never replaced without a copy:
            // it may be the only one there is.
            return false;
        }
    } else if (!error) {
        // A previous generation whose file is gone belongs to a deleted file.
        std::filesystem::remove(previous, error);
    }
    const Status status = io::AtomicFile::WriteBinary(path, bytes);
    if (!status) EmitStatus(status, diag::Severity::Error);
    return static_cast<bool>(status);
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
    if (identity.keyId != kGameDataPersistenceKeyId || identity.dataId.empty())
        return std::nullopt;
    return PersistenceKeys{.primary = DeriveGameDataPersistenceKey(identity.dataId)};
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

bool SaveJson(const std::string& path, const Json& json, const crypto::Key* key,
              const ReplacedFile replaced) {
    return SaveJsonText(path, json.dump(), key, replaced);
}

bool SaveJsonText(const std::string& path, const std::string_view jsonText,
                  const crypto::Key* key, const ReplacedFile replaced) {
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
    return WritePersistenceFile(AsPath(path), bytes, key, replaced);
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
    FileRead current = ReadPersistenceFile(nativePath, primaryKey, fallbackKeys);
    if (current.result.status != PersistLoadStatus::Failed) return std::move(current.result);
    if (!current.damaged) {
        diag::Emit(std::move(*current.failure));
        return std::move(current.result);
    }
    // A write cut short (a crash or power loss) can leave the file torn; the
    // generation before it is then the newest one that reads.
    const std::filesystem::path previousPath = PreviousGenerationPath(nativePath);
    FileRead previous = ReadPersistenceFile(previousPath, primaryKey, fallbackKeys);
    if (previous.result.Loaded()) {
        diag::Diagnostic d = *current.failure;
        d.severity = diag::Severity::Warning;
        d.code = "PXPERSIST6010";
        d.message = "Persistence file could not be read; its previous generation was loaded: " +
                    d.source.path;
        d.details = current.failure->message;
        diag::Emit(std::move(d));
        previous.result.previousGeneration = true;
        return std::move(previous.result);
    }
    diag::Emit(std::move(*current.failure));
    return std::move(current.result);
}

bool BackupPersistenceFile(const std::string& path, const std::string_view reason) {
    const std::filesystem::path source = AsPath(path);
    if (!std::filesystem::is_regular_file(source)) return false;
    const std::string kind(reason);
    for (std::size_t index = 0; index < 64; ++index) {
        std::filesystem::path backup = source;
        backup += index == 0
                      ? "." + kind + ".bak"
                      : "." + kind + "." + std::to_string(index) + ".bak";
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
            .message = "Persistence file could not be backed up before it is replaced: " +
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
        .message = "Persistence backup limit was reached before the file could be replaced: " +
                   path};
    diagnostic.source.path = path;
    diag::Emit(std::move(diagnostic));
    return false;
}

}
