#include "Engine/SDK/PackagerInternal.h"

// Writing PDX5 archives: compression, encryption, verified cached entries
// and whole-shard reuse.

namespace px::sdk::packager {

namespace {

using Iv = std::array<std::uint8_t, 16>;

constexpr char kArchiveMagic[4] = { 'P', 'D', 'X', '5' };
constexpr std::uint32_t kArchiveVersion = 5;
constexpr std::size_t kArchiveHeaderSize = 28;
constexpr std::uint8_t kEntryEncrypted = 0x01;
constexpr std::uint8_t kEntryCompressed = 0x02;
constexpr std::uint8_t kEntryChunkedEncrypted = 0x04;
constexpr std::uint32_t kArchiveEncrypted = 0x01;
constexpr char kIndexSalt[] = "__pdx5_index__";
constexpr std::uint32_t kStreamingChunkSize = 256u * 1024u;
constexpr std::size_t kAeadRecordOverhead = 12u + 16u;
constexpr std::uint64_t kMaxEntrySize = 8ull * 1024ull * 1024ull * 1024ull;

std::string ChunkContext(const std::string_view name,
                         const std::uint32_t index,
                         const std::uint32_t rawBytes) {
    return std::string(name) + "#pdx5:" + std::to_string(index) + ":" +
           std::to_string(rawBytes);
}

Iv DeriveIv(const std::string_view salt) {
    const auto digest = Sha256Text(salt).value_or(Key{});
    Iv result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index] = static_cast<std::uint8_t>(digest[index] ^ digest[index + result.size()]);
    }
    return result;
}

std::optional<Bytes> Encrypt(const Bytes& input, const Key& key, const Iv& iv,
                             const std::string_view context = {}) {
    constexpr std::size_t nonceSize = 12;
    constexpr std::size_t tagSize = 16;
    Bytes seed(iv.begin(), iv.end());
    seed.insert(seed.end(), input.begin(), input.end());
    const auto digest = Sha256Bytes(seed.data(), seed.size());
    if (!digest || !CryptoReady()) return std::nullopt;

    psa_key_attributes_t attributes = psa_key_attributes_init();
    psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attributes, key.size() * 8);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attributes, PSA_ALG_GCM);
    mbedtls_svc_key_id_t keyId = MBEDTLS_SVC_KEY_ID_INIT;
    const psa_status_t imported = psa_import_key(&attributes, key.data(), key.size(), &keyId);
    psa_reset_key_attributes(&attributes);
    if (imported != PSA_SUCCESS) return std::nullopt;

    Bytes output(nonceSize + input.size() + tagSize);
    std::copy_n(digest->begin(), nonceSize, output.begin());
    std::size_t written = 0;
    const psa_status_t encrypted = psa_aead_encrypt(
        keyId, PSA_ALG_GCM, output.data(), nonceSize, reinterpret_cast<const std::uint8_t*>(context.data()),
        context.size(), input.data(), input.size(), output.data() + nonceSize, output.size() - nonceSize, &written);
    psa_destroy_key(keyId);
    if (encrypted != PSA_SUCCESS) return std::nullopt;
    output.resize(nonceSize + written);
    return output;
}

std::uint64_t HashPath(const std::string_view path) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char character : path) {
        hash ^= static_cast<std::uint8_t>(character);
        hash *= 1099511628211ULL;
    }
    return hash;
}

void UpdateCrc32(std::uint32_t& crc, const std::uint8_t* data,
                 const std::size_t size) {
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t index = 0; index < values.size(); ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1u) ^ (0xedb88320u & (0u - (value & 1u)));
            values[index] = value;
        }
        return values;
    }();
    for (std::size_t index = 0; index < size; ++index)
        crc = (crc >> 8u) ^ table[(crc ^ data[index]) & 0xffu];
}

std::uint32_t Crc32(const Bytes& data) {
    std::uint32_t crc = 0xffffffffu;
    UpdateCrc32(crc, data.data(), data.size());
    return ~crc;
}

void PutU16(Bytes& bytes, const std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8u) & 0xFFu));
}

void PutU32(Bytes& bytes, const std::uint32_t value) {
    for (unsigned int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }
}

void PutU64(Bytes& bytes, const std::uint64_t value) {
    for (unsigned int shift = 0; shift < 64; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }
}

struct StreamDigest {
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    std::uint32_t crc = 0xFFFFFFFFu;
    std::uint64_t size = 0;
    bool valid = false;

    StreamDigest() {
        valid = CryptoReady() &&
                psa_hash_setup(&hash, PSA_ALG_SHA_256) == PSA_SUCCESS;
    }
    StreamDigest(const StreamDigest&) = delete;
    StreamDigest& operator=(const StreamDigest&) = delete;
    ~StreamDigest() {
        if (valid) psa_hash_abort(&hash);
    }

    bool Update(const std::uint8_t* bytes, const std::size_t count) {
        if (!valid || size > (std::numeric_limits<std::uint64_t>::max)() - count ||
            psa_hash_update(&hash, bytes, count) != PSA_SUCCESS)
            return false;
        UpdateCrc32(crc, bytes, count);
        size += count;
        return true;
    }

    std::optional<std::string> Finish() {
        if (!valid) return std::nullopt;
        Key digest{};
        std::size_t written = 0;
        if (psa_hash_finish(&hash, digest.data(), digest.size(), &written) !=
                PSA_SUCCESS ||
            written != digest.size()) {
            psa_hash_abort(&hash);
            valid = false;
            return std::nullopt;
        }
        valid = false;
        return Hex(digest);
    }
};

bool CopyStream(std::istream& input, std::ostream& output,
                StreamDigest* digest = nullptr) {
    std::array<std::uint8_t, kStreamingChunkSize> buffer{};
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()),
                   static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0) {
            const auto size = static_cast<std::size_t>(count);
            if (digest && !digest->Update(buffer.data(), size)) return false;
            output.write(reinterpret_cast<const char*>(buffer.data()), count);
            if (!output) return false;
        }
    }
    return input.eof();
}

bool EncryptStreamChunked(std::istream& input, std::ostream& output,
                          const Key& key, const std::string_view uri,
                          std::uint32_t& chunkCount,
                          std::uint64_t& storedSize,
                          StreamDigest* digest = nullptr) {
    std::array<std::uint8_t, kStreamingChunkSize> buffer{};
    chunkCount = 0;
    storedSize = 0;
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()),
                   static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count <= 0) break;
        const auto size = static_cast<std::size_t>(count);
        if (digest && !digest->Update(buffer.data(), size)) return false;
        if (chunkCount == (std::numeric_limits<std::uint32_t>::max)())
            return false;
        Bytes chunk(buffer.begin(), buffer.begin() + count);
        const std::string context =
            ChunkContext(uri, chunkCount, static_cast<std::uint32_t>(size));
        const auto encrypted = Encrypt(chunk, key, DeriveIv(context), context);
        if (!encrypted || encrypted->size() != size + kAeadRecordOverhead)
            return false;
        output.write(reinterpret_cast<const char*>(encrypted->data()),
                     static_cast<std::streamsize>(encrypted->size()));
        if (!output || storedSize >
                           (std::numeric_limits<std::uint64_t>::max)() -
                               encrypted->size())
            return false;
        storedSize += encrypted->size();
        ++chunkCount;
    }
    return input.eof();
}

bool CompressFile(const ArchiveEntry& entry,
                  const std::filesystem::path& destination, const int level,
                  StreamDigest& digest, std::uint64_t& compressedSize) {
    std::ifstream input(entry.source, std::ios::binary);
    std::ofstream output(destination, std::ios::binary | std::ios::trunc);
    if (!input || !output) return false;
    const auto context = std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)>(
        ZSTD_createCCtx(), &ZSTD_freeCCtx);
    if (!context || ZSTD_isError(ZSTD_CCtx_setParameter(
                        context.get(), ZSTD_c_compressionLevel, level)) != 0)
        return false;
    std::array<std::uint8_t, kStreamingChunkSize> source{};
    std::array<std::uint8_t, kStreamingChunkSize> target{};
    bool finished = false;
    while (!finished) {
        input.read(reinterpret_cast<char*>(source.data()),
                   static_cast<std::streamsize>(source.size()));
        const auto count = input.gcount();
        if (count > 0 &&
            !digest.Update(source.data(), static_cast<std::size_t>(count)))
            return false;
        if (!input && !input.eof()) return false;
        ZSTD_inBuffer in{source.data(), static_cast<std::size_t>(count), 0};
        const ZSTD_EndDirective directive = input.eof() ? ZSTD_e_end : ZSTD_e_continue;
        do {
            ZSTD_outBuffer out{target.data(), target.size(), 0};
            const std::size_t remaining =
                ZSTD_compressStream2(context.get(), &out, &in, directive);
            if (ZSTD_isError(remaining) != 0) return false;
            output.write(reinterpret_cast<const char*>(target.data()),
                         static_cast<std::streamsize>(out.pos));
            if (!output) return false;
            compressedSize += out.pos;
            finished = directive == ZSTD_e_end && remaining == 0;
        } while (in.pos < in.size || (directive == ZSTD_e_end && !finished));
    }
    return true;
}

}  // namespace

std::optional<std::string> ShardContentFingerprint(
    const std::string_view archiveName,
    const std::vector<ArchiveEntry>& entries,
    const PackageCompression compression,
    const bool encryption,
    const std::string_view encryptionKey) {
    std::string material = "PrismatiXArchiveShard|1|PDX5|";
    material += std::string(archiveName) + "|" +
                std::to_string(CompressionLevel(compression)) + "|";
    material += encryption ? std::string(encryptionKey) : "plaintext";
    for (const auto& entry : entries) {
        if (!IsFingerprint(entry.fingerprint)) return std::nullopt;
        material += "|" + std::to_string(entry.uri.size()) + ":" + entry.uri +
                    "|" + std::to_string(entry.size) + "|" + entry.fingerprint;
    }
    const auto digest = Sha256Text(material);
    return digest ? std::optional<std::string>(Hex(*digest)) : std::nullopt;
}

std::optional<ShardReuseIndex> LoadShardReuseIndex(
    const std::filesystem::path& previousOutput,
    const std::uint32_t shardCount,
    const PackageCompression compression,
    const bool encryption) {
    const auto indexPath = previousOutput / "Package/archive-shards.json";
    std::error_code error;
    const auto size = std::filesystem::file_size(indexPath, error);
    if (error || size == 0 || size > 64ull * 1024ull) return std::nullopt;
    std::ifstream input(indexPath, std::ios::binary);
    if (!input) return std::nullopt;
    std::string source(static_cast<std::size_t>(size), '\0');
    input.read(source.data(), static_cast<std::streamsize>(source.size()));
    if (!input) return std::nullopt;
    const Json root = Json::parse(source, nullptr, false);
    if (!root.is_object() || !root.contains("format") ||
        !root["format"].is_string() ||
        root["format"] != "PrismatiXArchiveShardIndex" ||
        !root.contains("schemaRevision") ||
        JsonInt(root["schemaRevision"]) != 1 ||
        !root.contains("archiveShards") ||
        JsonInt(root["archiveShards"]) != static_cast<int>(shardCount) ||
        !root.contains("compressionLevel") ||
        JsonInt(root["compressionLevel"]) != CompressionLevel(compression) ||
        !root.contains("encrypted") || !root["encrypted"].is_boolean() ||
        root["encrypted"].get<bool>() != encryption ||
        !root.contains("archives") || !root["archives"].is_array() ||
        root["archives"].size() > shardCount)
        return std::nullopt;
    ShardReuseIndex result;
    for (const auto& item : root["archives"]) {
        if (!item.is_object() || !item.contains("file") ||
            !item["file"].is_string() ||
            !item.contains("contentFingerprint") ||
            !item["contentFingerprint"].is_string() ||
            !item.contains("archiveFingerprint") ||
            !item["archiveFingerprint"].is_string())
            return std::nullopt;
        const std::string file = item["file"].get<std::string>();
        bool expectedName = false;
        for (std::uint32_t index = 0; index < shardCount; ++index)
            expectedName |= file == ShardArchiveName(index, shardCount);
        ShardReuseRecord record{
            item["contentFingerprint"].get<std::string>(),
            item["archiveFingerprint"].get<std::string>()};
        if (!expectedName || !IsFingerprint(record.contentFingerprint) ||
            !IsFingerprint(record.archiveFingerprint) ||
            !result.emplace(file, std::move(record)).second)
            return std::nullopt;
    }
    return result;
}

std::optional<ArchiveCache> LoadArchiveCache(
    const std::filesystem::path& previousOutput, const int compressionLevel,
    const std::string_view archiveName, const std::string_view cacheName) {
    const auto cachePath = previousOutput / "Package" / cacheName;
    const auto archivePath = previousOutput / archiveName;
    std::error_code error;
    const auto cacheSize = std::filesystem::file_size(cachePath, error);
    if (error || cacheSize == 0 || cacheSize > 64ull * 1024ull * 1024ull)
        return std::nullopt;
    error.clear();
    const auto archiveSize = std::filesystem::file_size(archivePath, error);
    if (error || archiveSize < kArchiveHeaderSize) return std::nullopt;
    std::ifstream input(cachePath, std::ios::binary);
    if (!input) return std::nullopt;
    std::string source(static_cast<std::size_t>(cacheSize), '\0');
    input.read(source.data(), static_cast<std::streamsize>(source.size()));
    if (!input) return std::nullopt;
    const Json root = Json::parse(source, nullptr, false);
    if (!root.is_object() || !root.contains("format") ||
        !root["format"].is_string() ||
        root["format"].get<std::string>() != "PrismatiXPackageEntryCache" ||
        !root.contains("schemaRevision") ||
        !root["schemaRevision"].is_number_integer() ||
        root["schemaRevision"].get<int>() != 1 ||
        !root.contains("compressionLevel") ||
        !root["compressionLevel"].is_number_integer() ||
        root["compressionLevel"].get<std::int64_t>() < 0 ||
        root["compressionLevel"].get<std::int64_t>() > 19 ||
        root["compressionLevel"].get<int>() != compressionLevel ||
        !root.contains("entries") || !root["entries"].is_array() ||
        root["entries"].size() > kMaxInputs) return std::nullopt;
    ArchiveCache cache{.archivePath = archivePath};
    for (const auto& item : root["entries"]) {
        if (!item.is_object() || !item.contains("uri") ||
            !item["uri"].is_string() || !item.contains("fingerprint") ||
            !item["fingerprint"].is_string() || !item.contains("offset") ||
            !item["offset"].is_number_unsigned() ||
            !item.contains("rawSize") || !item["rawSize"].is_number_unsigned() ||
            !item.contains("storedSize") || !item["storedSize"].is_number_unsigned() ||
            !item.contains("crc") || !item["crc"].is_number_unsigned() ||
            item["crc"].get<std::uint64_t>() >
                (std::numeric_limits<std::uint32_t>::max)())
            return std::nullopt;
        CachedArchiveEntry entry{
            .uri = item["uri"].get<std::string>(),
            .fingerprint = item["fingerprint"].get<std::string>(),
            .offset = item["offset"].get<std::uint64_t>(),
            .rawSize = item["rawSize"].get<std::uint64_t>(),
            .storedSize = item["storedSize"].get<std::uint64_t>(),
            .crc = item["crc"].get<std::uint32_t>()};
        if (!IsSafeUri(entry.uri) || !IsFingerprint(entry.fingerprint) ||
            entry.offset < kArchiveHeaderSize || entry.offset > archiveSize ||
            entry.storedSize == 0 || entry.storedSize >= entry.rawSize ||
            entry.storedSize > archiveSize - entry.offset)
            return std::nullopt;
        const std::string key = entry.uri;
        if (!cache.entries.emplace(key, std::move(entry)).second)
            return std::nullopt;
    }
    return cache;
}

namespace {

bool VerifyOrCopyCachedEntry(const ArchiveCache& cache,
                             const CachedArchiveEntry& entry,
                             std::ostream* output) {
    std::ifstream input(cache.archivePath, std::ios::binary);
    input.seekg(static_cast<std::streamoff>(entry.offset));
    const auto context = std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)>(
        ZSTD_createDCtx(), &ZSTD_freeDCtx);
    StreamDigest digest;
    if (!input || !context || !digest.valid) return false;
    std::array<std::uint8_t, kStreamingChunkSize> source{};
    std::array<std::uint8_t, kStreamingChunkSize> decoded{};
    std::uint64_t remaining = entry.storedSize;
    bool finished = false;
    while (remaining > 0) {
        const auto count = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, source.size()));
        input.read(reinterpret_cast<char*>(source.data()),
                   static_cast<std::streamsize>(count));
        if (input.gcount() != static_cast<std::streamsize>(count)) return false;
        if (output) {
            output->write(reinterpret_cast<const char*>(source.data()),
                          static_cast<std::streamsize>(count));
            if (!*output) return false;
        }
        remaining -= count;
        ZSTD_inBuffer compressed{source.data(), count, 0};
        while (compressed.pos < compressed.size) {
            const auto before = compressed.pos;
            ZSTD_outBuffer plain{decoded.data(), decoded.size(), 0};
            const auto needed = ZSTD_decompressStream(
                context.get(), &plain, &compressed);
            if (ZSTD_isError(needed) != 0 ||
                digest.size > entry.rawSize ||
                plain.pos > entry.rawSize - digest.size ||
                !digest.Update(decoded.data(), plain.pos)) return false;
            if (needed == 0) {
                finished = true;
                if (compressed.pos != compressed.size || remaining != 0)
                    return false;
            } else if (plain.pos == 0 && compressed.pos == before) {
                return false;
            }
        }
    }
    const auto fingerprint = digest.Finish();
    return finished && fingerprint && digest.size == entry.rawSize &&
           *fingerprint == Lower(entry.fingerprint) && ~digest.crc == entry.crc;
}

}  // namespace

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
                                    progress) {
    const auto failed = [&](std::string message) {
        failure = std::move(message);
        return ArchiveWriteResult::Failed;
    };
    Bytes index;
    PutU32(index, static_cast<std::uint32_t>(entries.size()));
    std::unordered_set<std::uint64_t> hashes;
    const int compressionLevel = CompressionLevel(compression);
    cacheEntries.clear();
    reusedEntries = 0;

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return failed("the output archive could not be opened");
    std::array<std::uint8_t, kArchiveHeaderSize> placeholder{};
    output.write(reinterpret_cast<const char*>(placeholder.data()),
                 static_cast<std::streamsize>(placeholder.size()));
    if (!output) return failed("the archive header placeholder could not be written");

    const auto workDirectory = path.parent_path() / ".pdx-work";
    std::error_code error;
    std::filesystem::create_directories(workDirectory, error);
    if (error) return failed("the compression work directory could not be created: " + error.message());
    ScopedDirectory cleanup{workDirectory};

    for (std::size_t entryIndex = 0; entryIndex < entries.size(); ++entryIndex) {
        const auto& entry = entries[entryIndex];
        // Every entry: one may take seconds to compress. Consumers that
        // stream the events limit their rate (Applications/PackagerMain.cpp).
        if (progress) progress(entryIndex + 1, entries.size(), "Writing " + entry.uri);
        const std::uint64_t rawSize = entry.FileBacked() ? entry.size : entry.data.size();
        if (!IsSafeUri(entry.uri) || entry.uri.size() > static_cast<std::size_t>((std::numeric_limits<std::uint16_t>::max)()) || rawSize > kMaxEntrySize) {
            return failed("invalid archive entry: " + entry.uri);
        }
        const std::uint64_t pathHash = HashPath(entry.uri);
        if (!hashes.insert(pathHash).second)
            return failed("archive path hash collision: " + entry.uri);

        std::uint8_t flags = 0;
        std::uint32_t crc = 0;
        std::uint32_t chunkCount = 0;
        std::uint64_t storedSize = 0;
        const std::uint64_t offset = static_cast<std::uint64_t>(output.tellp());
        const auto temporary = workDirectory / (std::to_string(entryIndex) + ".zst");
        bool useCompressedFile = false;
        bool useCachedEntry = false;

        if (cache && !encryption && entry.FileBacked() &&
            compressionLevel != 0 && rawSize > 0 &&
            !IsStreamingMediaPath(entry.uri) &&
            !IsAlreadyCompressedMediaPath(entry.uri)) {
            const auto found = cache->entries.find(entry.uri);
            if (found != cache->entries.end()) {
                const auto& cached = found->second;
                if (cached.rawSize == rawSize &&
                    Lower(cached.fingerprint) == Lower(entry.fingerprint) &&
                    VerifyOrCopyCachedEntry(*cache, cached, nullptr)) {
                    // The cache is only a transformed-byte optimization. The
                    // current source still gets a writer-time TOCTOU check.
                    if (ComputePackageFingerprint(entry.source) !=
                        Lower(entry.fingerprint))
                        return ArchiveWriteResult::InputChanged;
                    if (!VerifyOrCopyCachedEntry(*cache, cached, &output))
                        return failed("cached archive entry changed while copying: " + entry.uri);
                    useCachedEntry = true;
                    flags = kEntryCompressed;
                    storedSize = cached.storedSize;
                    crc = cached.crc;
                    ++reusedEntries;
                }
            }
        }

        if (!useCachedEntry && !encryption && entry.FileBacked() && compressionLevel != 0 && rawSize > 0 &&
            !IsStreamingMediaPath(entry.uri) &&
            !IsAlreadyCompressedMediaPath(entry.uri)) {
            StreamDigest digest;
            std::uint64_t compressedSize = 0;
            if (!digest.valid ||
                !CompressFile(entry, temporary, compressionLevel, digest,
                              compressedSize))
                return failed("archive entry could not be compressed: " + entry.uri);
            const auto fingerprint = digest.Finish();
            if (!fingerprint || digest.size != entry.size ||
                *fingerprint != Lower(entry.fingerprint))
                return ArchiveWriteResult::InputChanged;
            crc = ~digest.crc;
            useCompressedFile = compressedSize < rawSize;
            if (useCompressedFile) flags |= kEntryCompressed;
        }

        auto writeInput = [&](std::istream& input, StreamDigest* digest) {
            if (encryption) {
                if (rawSize == 0) {
                    const auto encrypted =
                        Encrypt(Bytes{}, key, DeriveIv(entry.uri));
                    if (!encrypted) return false;
                    flags |= kEntryEncrypted;
                    output.write(
                        reinterpret_cast<const char*>(encrypted->data()),
                        static_cast<std::streamsize>(encrypted->size()));
                    storedSize = encrypted->size();
                    return static_cast<bool>(output);
                }
                flags |= kEntryEncrypted | kEntryChunkedEncrypted;
                return EncryptStreamChunked(input, output, key, entry.uri,
                                            chunkCount, storedSize, digest);
            }
            const auto before = static_cast<std::uint64_t>(output.tellp());
            if (!CopyStream(input, output, digest)) return false;
            storedSize = static_cast<std::uint64_t>(output.tellp()) - before;
            return true;
        };

        if (useCachedEntry) {
            // Verified transformed bytes have already been appended.
        } else if (useCompressedFile) {
            std::ifstream transformed(temporary, std::ios::binary);
            if (!transformed || !writeInput(transformed, nullptr))
                return failed("compressed archive entry could not be written: " + entry.uri);
        } else if (entry.FileBacked()) {
            StreamDigest digest;
            std::ifstream input(entry.source, std::ios::binary);
            if (!digest.valid || !input || !writeInput(input, &digest))
                return failed("archive entry could not be read or written: " + entry.uri);
            const auto fingerprint = digest.Finish();
            if (!fingerprint || digest.size != entry.size ||
                *fingerprint != Lower(entry.fingerprint))
                return ArchiveWriteResult::InputChanged;
            crc = ~digest.crc;
        } else {
            crc = Crc32(entry.data);
            std::string bytes(reinterpret_cast<const char*>(entry.data.data()),
                              entry.data.size());
            std::istringstream input(std::move(bytes), std::ios::binary);
            if (!writeInput(input, nullptr))
                return failed("generated archive entry could not be written: " + entry.uri);
        }

        // Each transformed file has already been appended to Content.pdx. Keeping
        // every .zst until the whole archive completes doubles peak disk usage on
        // large projects and makes otherwise valid packages fail late.
        if (std::filesystem::exists(temporary, error)) {
            error.clear();
            std::filesystem::remove(temporary, error);
            if (error)
                return failed("temporary archive entry could not be removed: " +
                              entry.uri + ": " + error.message());
        }

        PutU64(index, pathHash);
        PutU16(index, static_cast<std::uint16_t>(entry.uri.size()));
        index.insert(index.end(), entry.uri.begin(), entry.uri.end());
        PutU64(index, offset);
        PutU64(index, rawSize);
        PutU64(index, storedSize);
        PutU32(index, crc);
        index.push_back(flags);
        if ((flags & kEntryChunkedEncrypted) != 0u) {
            PutU32(index, kStreamingChunkSize);
            PutU32(index, chunkCount);
        }
        if (entry.FileBacked() && !encryption &&
            (flags & kEntryCompressed) != 0u) {
            cacheEntries.push_back(CachedArchiveEntry{
                .uri = entry.uri, .fingerprint = Lower(entry.fingerprint),
                .offset = offset, .rawSize = rawSize,
                .storedSize = storedSize, .crc = crc});
        }
    }

    if (encryption) {
        auto encrypted = Encrypt(index, key, DeriveIv(kIndexSalt));
        if (!encrypted) return failed("the archive index could not be encrypted");
        index = std::move(*encrypted);
    }
    if (index.empty()) return failed("the archive index is empty");

    const std::uint64_t indexOffset = static_cast<std::uint64_t>(output.tellp());
    output.write(reinterpret_cast<const char*>(index.data()),
                 static_cast<std::streamsize>(index.size()));
    if (!output) return failed("the archive index could not be written");
    Bytes header;
    header.insert(header.end(), kArchiveMagic, kArchiveMagic + 4);
    PutU32(header, kArchiveVersion);
    PutU32(header, encryption ? kArchiveEncrypted : 0u);
    PutU64(header, indexOffset);
    PutU64(header, index.size());
    output.seekp(0);
    output.write(reinterpret_cast<const char*>(header.data()),
                 static_cast<std::streamsize>(header.size()));
    output.close();
    return output ? ArchiveWriteResult::Completed
                  : failed("the final archive header could not be written");
}

}  // namespace px::sdk::packager

namespace px::sdk {

using namespace packager;

std::string ComputePackageFingerprint(const std::filesystem::path& path) {
    if (!CryptoReady()) return {};
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};

    psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&operation, PSA_ALG_SHA_256) != PSA_SUCCESS) return {};
    std::array<std::uint8_t, 64 * 1024> buffer{};
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0 && psa_hash_update(&operation, buffer.data(), static_cast<std::size_t>(count)) != PSA_SUCCESS) {
            psa_hash_abort(&operation);
            return {};
        }
    }
    if (!input.eof()) {
        psa_hash_abort(&operation);
        return {};
    }
    Key digest{};
    std::size_t written = 0;
    if (psa_hash_finish(&operation, digest.data(), digest.size(), &written) != PSA_SUCCESS || written != digest.size()) {
        psa_hash_abort(&operation);
        return {};
    }
    return Hex(digest);
}

}  // namespace px::sdk
