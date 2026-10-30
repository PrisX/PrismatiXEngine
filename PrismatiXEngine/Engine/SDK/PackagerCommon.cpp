#include "Engine/SDK/PackagerInternal.h"

// Helpers shared by the Packager translation units.

namespace px::sdk::packager {

std::filesystem::path Utf8Path(const std::string_view value) { return px::PathFromUtf8(value); }

void AddDiagnostic(std::vector<PackageDiagnostic>& diagnostics, std::string code,
                   std::string message, const bool retryable,
                   std::string path) {
    PackageDiagnostic diagnostic{std::move(code), std::move(message), retryable};
    if (!path.empty()) {
        diagnostic.span = PackageDiagnostic::SourceSpan{.path = std::move(path)};
    }
    diagnostics.push_back(std::move(diagnostic));
}

bool PortableExecutableName(const std::string& name) {
    if (name.empty() || name.size() > 64 || name.back() == ' ' || name.back() == '.' ||
        name.front() == ' ' || name.front() == '.')
        return false;
    for (const unsigned char c : name)
        if (c < 0x20 || c == 0x7f || std::strchr("<>:\"/\\|?*", c)) return false;
    std::string stem = name.substr(0, name.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
    static constexpr std::array<std::string_view, 4> reserved{"CON", "PRN", "AUX", "NUL"};
    if (std::ranges::find(reserved, stem) != reserved.end()) return false;
    if (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
        stem[3] >= '1' && stem[3] <= '9')
        return false;
    return true;
}

std::optional<int> JsonInt(const Json& value) {
    if (!value.is_number_integer()) return std::nullopt;
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>((std::numeric_limits<int>::max)())) {
            return std::nullopt;
        }
        return static_cast<int>(number);
    }
    const auto number = value.get<std::int64_t>();
    if (number < (std::numeric_limits<int>::min)() || number > (std::numeric_limits<int>::max)()) {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

bool IsRequestId(const std::string_view value) {
    return !value.empty() && value.size() <= 128 && std::all_of(value.begin(), value.end(), [](const unsigned char c) {
        return std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.';
    });
}

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool IsStreamingMediaPath(const std::string_view uri) {
    const std::string extension =
        Lower(px::PathToUtf8(Utf8Path(uri).extension()));
    constexpr std::array<std::string_view, 9> extensions{
        ".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".ogv", ".ts", ".wmv"};
    return std::ranges::find(extensions, extension) != extensions.end();
}

bool IsAlreadyCompressedMediaPath(const std::string_view uri) {
    const std::string extension =
        Lower(px::PathToUtf8(Utf8Path(uri).extension()));
    constexpr std::array<std::string_view, 13> extensions{
        ".png", ".jpg", ".jpeg", ".webp", ".avif", ".gif",
        ".ogg", ".opus", ".mp3", ".flac", ".m4a", ".aac", ".wma"};
    return std::ranges::find(extensions, extension) != extensions.end();
}

bool IsFingerprint(const std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](const unsigned char c) { return std::isxdigit(c) != 0; });
}

bool IsSafeUri(const std::string_view uri) {
    if (uri.empty() || uri.size() > 4096 || uri.front() == '/' || uri.find('\\') != std::string_view::npos || uri.find(':') != std::string_view::npos) {
        return false;
    }
    const std::filesystem::path path = Utf8Path(uri);
    if (path.is_absolute() || px::PathToUtf8(path) != uri) return false;
    for (const auto& component : path) {
        if (component.empty() || component == "." || component == "..") return false;
    }
    return px::PathToUtf8(path.lexically_normal()) == uri;
}

bool CryptoReady() {
    static const bool ready = psa_crypto_init() == PSA_SUCCESS;
    return ready;
}

std::optional<Key> Sha256Bytes(const std::uint8_t* data, const std::size_t size) {
    if (!CryptoReady()) return std::nullopt;
    Key digest{};
    std::size_t written = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, data, size, digest.data(), digest.size(), &written) != PSA_SUCCESS || written != digest.size()) {
        return std::nullopt;
    }
    return digest;
}

std::optional<Key> Sha256Text(const std::string_view text) { return Sha256Bytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()); }

std::string Hex(const Key& digest) {
    std::ostringstream text;
    text << std::hex << std::setfill('0');
    for (const auto byte : digest) text << std::setw(2) << static_cast<int>(byte);
    return text.str();
}

int CompressionLevel(const PackageCompression compression) {
    switch (compression) {
        case PackageCompression::None:
            return 0;
        case PackageCompression::Fast:
            return 1;
        case PackageCompression::Balanced:
            return 9;
        case PackageCompression::Maximum:
            return 19;
    }
    return 0;
}

std::string ShardArchiveName(const std::uint32_t index,
                             const std::uint32_t count) {
    if (count == 1) return "Content.pdx";
    return "Content-" + (index < 10 ? std::string("0") : std::string{}) +
           std::to_string(index) + ".pdx";
}

std::optional<Bytes> ReadFile(const std::filesystem::path& path, const std::uint64_t expectedSize) {
    if (expectedSize > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)()) ||
        expectedSize > static_cast<std::uint64_t>((std::numeric_limits<std::streamsize>::max)())) {
        return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    Bytes result(static_cast<std::size_t>(expectedSize));
    if (!result.empty()) {
        input.read(reinterpret_cast<char*>(result.data()), static_cast<std::streamsize>(result.size()));
    }
    if (!input || input.peek() != std::ifstream::traits_type::eof()) {
        return std::nullopt;
    }
    return result;
}

std::optional<std::string> ReadTextFile(const std::filesystem::path& path, const std::uint64_t expectedSize) {
    auto bytes = ReadFile(path, expectedSize);
    if (!bytes) return std::nullopt;
    return std::string(bytes->begin(), bytes->end());
}

const ArchiveEntry* FindArchiveEntry(const std::vector<ArchiveEntry>& entries,
                                     const std::string_view uri) {
    const auto found = std::ranges::find_if(entries, [&](const auto& entry) {
        return entry.uri == uri;
    });
    return found == entries.end() ? nullptr : &*found;
}

std::optional<Bytes> ReadArchiveEntry(const ArchiveEntry& entry,
                                      const std::uint64_t maximumSize) {
    if (!entry.FileBacked()) {
        return entry.data.size() <= maximumSize
                   ? std::optional<Bytes>(entry.data)
                   : std::nullopt;
    }
    if (entry.size > maximumSize) return std::nullopt;
    auto bytes = ReadFile(entry.source, entry.size);
    if (!bytes) return std::nullopt;
    const auto digest = Sha256Bytes(bytes->data(), bytes->size());
    if (!digest || Hex(*digest) != Lower(entry.fingerprint)) return std::nullopt;
    return bytes;
}

bool Cancelled(const PackageRequest& request) {
    std::error_code error;
    return std::filesystem::is_regular_file(request.cancelFile, error);
}

void Emit(const PackageEventSink& sink, const PackageEvent& event) {
    if (sink) sink(event);
}

void EmitProgress(const PackageRequest& request, const PackageEventSink& sink, std::string phase,
                  const std::uint64_t current, const std::uint64_t total, std::string message) {
    PackageEvent event;
    event.kind = PackageEventKind::Progress;
    event.requestId = request.requestId;
    event.phase = std::move(phase);
    event.current = current;
    event.total = total;
    event.message = std::move(message);
    Emit(sink, std::move(event));
}

}  // namespace px::sdk::packager
