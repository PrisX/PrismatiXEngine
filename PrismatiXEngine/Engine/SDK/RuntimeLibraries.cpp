#include "Engine/Package/RuntimeLibraries.h"
#include "Engine/Support/Utf8Path.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <fstream>
#include <map>
#include <set>

namespace px::sdk::detail {
namespace {

// Reads byte ranges of a file without loading it: a Player is tens of MiB
// and only its headers and name tables matter.
class ImageReader {
public:
    explicit ImageReader(const std::filesystem::path& path) : input_(path, std::ios::binary) {
        std::error_code error;
        size_ = std::filesystem::file_size(path, error);
        if (error) input_.setstate(std::ios::failbit);
    }
    [[nodiscard]] bool Open() const { return static_cast<bool>(input_); }
    [[nodiscard]] std::uint64_t Size() const { return size_; }

    bool Read(const std::uint64_t offset, const std::size_t count, std::vector<std::uint8_t>& out) {
        if (offset > size_ || count > size_ - offset) return false;
        out.resize(count);
        input_.clear();
        input_.seekg(static_cast<std::streamoff>(offset));
        if (count > 0) input_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(count));
        return static_cast<bool>(input_);
    }
    // A NUL-terminated name of at most 1 KiB.
    std::optional<std::string> String(const std::uint64_t offset) {
        if (offset >= size_) return std::nullopt;
        std::vector<std::uint8_t> bytes;
        if (!Read(offset, static_cast<std::size_t>(std::min<std::uint64_t>(1024, size_ - offset)), bytes))
            return std::nullopt;
        const auto end = std::ranges::find(bytes, std::uint8_t{0});
        if (end == bytes.end() || end == bytes.begin()) return std::nullopt;
        return std::string(bytes.begin(), end);
    }

private:
    std::ifstream input_;
    std::uint64_t size_ = 0;
};

struct Bytes {
    const std::vector<std::uint8_t>& data;
    bool bigEndian = false;
    [[nodiscard]] std::uint64_t Uint(const std::size_t at, const std::size_t width) const {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < width; ++index) {
            const std::uint64_t byte = data[at + index];
            value |= bigEndian ? byte << (8 * (width - 1 - index)) : byte << (8 * index);
        }
        return value;
    }
    [[nodiscard]] std::uint16_t U16(const std::size_t at) const { return static_cast<std::uint16_t>(Uint(at, 2)); }
    [[nodiscard]] std::uint32_t U32(const std::size_t at) const { return static_cast<std::uint32_t>(Uint(at, 4)); }
    [[nodiscard]] std::uint64_t U64(const std::size_t at) const { return Uint(at, 8); }
};

constexpr std::size_t kMaxLibraries = 4096;

// PE: the import (data directory 1) and delay-import (13) tables.
std::optional<ImportedLibraries> ReadPe(ImageReader& reader) {
    std::vector<std::uint8_t> dos;
    if (!reader.Read(0, 64, dos)) return std::nullopt;
    const std::uint32_t peOffset = Bytes{dos}.U32(0x3c);
    std::vector<std::uint8_t> headers;
    if (!reader.Read(peOffset, 24, headers) || headers[0] != 'P' || headers[1] != 'E' || headers[2] != 0 || headers[3] != 0)
        return std::nullopt;
    const std::uint16_t sectionCount = Bytes{headers}.U16(6);
    const std::uint16_t optionalSize = Bytes{headers}.U16(20);
    std::vector<std::uint8_t> optional;
    if (optionalSize < 96 || !reader.Read(peOffset + 24ull, optionalSize, optional)) return std::nullopt;
    const Bytes opt{optional};
    const std::uint16_t magic = opt.U16(0);
    std::size_t directories = 0;
    std::uint64_t imageBase = 0;
    if (magic == 0x10b) {
        directories = 96;
        imageBase = opt.U32(28);
    } else if (magic == 0x20b) {
        directories = 112;
        imageBase = opt.U64(24);
    } else {
        return std::nullopt;
    }
    const std::uint32_t directoryCount = opt.U32(directories - 4);
    const auto directory = [&](const std::uint32_t index) -> std::pair<std::uint32_t, std::uint32_t> {
        const std::size_t at = directories + index * 8ull;
        if (index >= directoryCount || at + 8 > optional.size()) return {0, 0};
        return {opt.U32(at), opt.U32(at + 4)};
    };
    std::vector<std::uint8_t> sections;
    if (sectionCount > 96 || !reader.Read(peOffset + 24ull + optionalSize, sectionCount * 40ull, sections))
        return std::nullopt;
    const Bytes table{sections};
    const auto offsetOf = [&](const std::uint64_t rva) -> std::optional<std::uint64_t> {
        for (std::uint16_t index = 0; index < sectionCount; ++index) {
            const std::size_t at = index * 40ull;
            const std::uint64_t virtualAddress = table.U32(at + 12);
            const std::uint64_t rawSize = table.U32(at + 16);
            const std::uint64_t rawPointer = table.U32(at + 20);
            if (rva >= virtualAddress && rva < virtualAddress + rawSize)
                return rawPointer + (rva - virtualAddress);
        }
        return std::nullopt;
    };

    ImportedLibraries result;
    result.caseInsensitive = true;
    const auto addName = [&](const std::uint64_t rva) {
        const auto offset = offsetOf(rva);
        const auto name = offset ? reader.String(*offset) : std::nullopt;
        if (!name) return false;
        result.names.push_back(*name);
        return true;
    };
    // IMAGE_IMPORT_DESCRIPTOR: 20 bytes, Name at 12, a zero entry ends it.
    if (const auto [rva, size] = directory(1); rva != 0 && size != 0) {
        const auto offset = offsetOf(rva);
        if (!offset) return std::nullopt;
        for (std::size_t index = 0;; ++index) {
            if (index >= kMaxLibraries) return std::nullopt;
            std::vector<std::uint8_t> entry;
            if (!reader.Read(*offset + index * 20, 20, entry)) return std::nullopt;
            if (std::ranges::all_of(entry, [](const std::uint8_t byte) { return byte == 0; })) break;
            if (!addName(Bytes{entry}.U32(12))) return std::nullopt;
        }
    }
    // ImgDelayDescr: 32 bytes, DllNameRVA at 4; attribute bit 0 clear means
    // the old format, which stores addresses instead of RVAs.
    if (const auto [rva, size] = directory(13); rva != 0 && size != 0) {
        const auto offset = offsetOf(rva);
        if (!offset) return std::nullopt;
        for (std::size_t index = 0;; ++index) {
            if (index >= kMaxLibraries) return std::nullopt;
            std::vector<std::uint8_t> entry;
            if (!reader.Read(*offset + index * 32, 32, entry)) return std::nullopt;
            const Bytes descriptor{entry};
            const std::uint64_t name = descriptor.U32(4);
            if (name == 0) break;
            const bool relative = (descriptor.U32(0) & 1u) != 0;
            if (!relative && name < imageBase) return std::nullopt;
            if (!addName(relative ? name : name - imageBase)) return std::nullopt;
        }
    }
    return result;
}

// ELF: DT_NEEDED entries of PT_DYNAMIC, their names in DT_STRTAB.
std::optional<ImportedLibraries> ReadElf(ImageReader& reader) {
    std::vector<std::uint8_t> ident;
    if (!reader.Read(0, 64, ident)) {
        if (!reader.Read(0, 52, ident)) return std::nullopt;
    }
    const bool wide = ident[4] == 2;
    if ((ident[4] != 1 && ident[4] != 2) || (ident[5] != 1 && ident[5] != 2)) return std::nullopt;
    if (!wide && ident.size() < 52) return std::nullopt;
    const Bytes header{ident, ident[5] == 2};
    const std::uint64_t programOffset = wide ? header.U64(32) : header.U32(28);
    const std::uint16_t entrySize = header.U16(wide ? 54 : 42);
    const std::uint16_t entryCount = header.U16(wide ? 56 : 44);
    if (entrySize < (wide ? 56 : 32) || entryCount > 4096) return std::nullopt;
    std::vector<std::uint8_t> programs;
    if (!reader.Read(programOffset, static_cast<std::size_t>(entrySize) * entryCount, programs)) return std::nullopt;
    const Bytes table{programs, header.bigEndian};
    struct Segment {
        std::uint64_t offset, address, size;
    };
    std::vector<Segment> loads;
    std::optional<Segment> dynamic;
    for (std::uint16_t index = 0; index < entryCount; ++index) {
        const std::size_t at = static_cast<std::size_t>(index) * entrySize;
        const std::uint32_t type = table.U32(at);
        const Segment segment = wide ? Segment{table.U64(at + 8), table.U64(at + 16), table.U64(at + 32)}
                                     : Segment{table.U32(at + 4), table.U32(at + 8), table.U32(at + 16)};
        if (type == 1) loads.push_back(segment);
        else if (type == 2) dynamic = segment;
    }
    ImportedLibraries result;
    if (!dynamic) return result;  // statically linked
    const std::size_t dynamicEntry = wide ? 16 : 8;
    if (dynamic->size > 1024ull * 1024ull) return std::nullopt;
    std::vector<std::uint8_t> entries;
    if (!reader.Read(dynamic->offset, static_cast<std::size_t>(dynamic->size), entries)) return std::nullopt;
    const Bytes values{entries, header.bigEndian};
    std::vector<std::uint64_t> needed;
    std::optional<std::uint64_t> stringTable;
    for (std::size_t at = 0; at + dynamicEntry <= entries.size(); at += dynamicEntry) {
        const std::uint64_t tag = wide ? values.U64(at) : values.U32(at);
        const std::uint64_t value = wide ? values.U64(at + 8) : values.U32(at + 4);
        if (tag == 0) break;
        if (tag == 1) needed.push_back(value);
        else if (tag == 5) stringTable = value;
    }
    if (needed.size() > kMaxLibraries) return std::nullopt;
    if (needed.empty()) return result;
    if (!stringTable) return std::nullopt;
    std::optional<std::uint64_t> stringOffset;
    for (const auto& load : loads)
        if (*stringTable >= load.address && *stringTable < load.address + load.size)
            stringOffset = load.offset + (*stringTable - load.address);
    if (!stringOffset) return std::nullopt;
    for (const auto offset : needed) {
        const auto name = reader.String(*stringOffset + offset);
        if (!name) return std::nullopt;
        result.names.push_back(*name);
    }
    return result;
}

// One Mach-O slice at `base`: LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB,
// LC_REEXPORT_DYLIB, LC_LAZY_LOAD_DYLIB and LC_LOAD_UPWARD_DYLIB.
bool ReadMachOSlice(ImageReader& reader, const std::uint64_t base, ImportedLibraries& result) {
    std::vector<std::uint8_t> header;
    if (!reader.Read(base, 28, header)) return false;
    const std::uint32_t magic = Bytes{header}.U32(0);
    if (magic != 0xfeedfacfu && magic != 0xfeedfaceu) return false;
    const std::uint64_t headerSize = magic == 0xfeedfacfu ? 32 : 28;
    const std::uint32_t commandCount = Bytes{header}.U32(16);
    const std::uint32_t commandBytes = Bytes{header}.U32(20);
    if (commandBytes > 16u * 1024u * 1024u) return false;
    std::vector<std::uint8_t> commands;
    if (!reader.Read(base + headerSize, commandBytes, commands)) return false;
    const Bytes view{commands};
    std::size_t at = 0;
    for (std::uint32_t index = 0; index < commandCount; ++index) {
        if (at + 8 > commands.size()) return false;
        const std::uint32_t command = view.U32(at);
        const std::uint32_t size = view.U32(at + 4);
        if (size < 8 || at + size > commands.size()) return false;
        if (command == 0xc || command == 0x80000018u || command == 0x8000001fu || command == 0x20 ||
            command == 0x80000023u) {
            if (size < 12) return false;
            const std::uint32_t nameOffset = view.U32(at + 8);
            if (nameOffset >= size) return false;
            const auto begin = commands.begin() + static_cast<std::ptrdiff_t>(at + nameOffset);
            const auto limit = commands.begin() + static_cast<std::ptrdiff_t>(at + size);
            const auto end = std::find(begin, limit, std::uint8_t{0});
            std::string name(begin, end);
            if (const auto slash = name.rfind('/'); slash != std::string::npos) name.erase(0, slash + 1);
            if (name.empty()) return false;
            if (result.names.size() >= kMaxLibraries) return false;
            if (std::ranges::find(result.names, name) == result.names.end()) result.names.push_back(std::move(name));
        }
        at += size;
    }
    return true;
}

std::optional<ImportedLibraries> ReadMachO(ImageReader& reader) {
    std::vector<std::uint8_t> header;
    if (!reader.Read(0, 8, header)) return std::nullopt;
    const Bytes big{header, true};
    ImportedLibraries result;
    const std::uint32_t magic = big.U32(0);
    if (magic == 0xcafebabeu || magic == 0xcafebabfu) {
        const bool wide = magic == 0xcafebabfu;
        const std::uint32_t count = big.U32(4);
        if (count == 0 || count > 16) return std::nullopt;
        const std::size_t archSize = wide ? 32 : 20;
        std::vector<std::uint8_t> arches;
        if (!reader.Read(8, archSize * count, arches)) return std::nullopt;
        const Bytes table{arches, true};
        for (std::uint32_t index = 0; index < count; ++index) {
            const std::size_t at = index * archSize;
            const std::uint64_t offset = wide ? table.U64(at + 8) : table.U32(at + 8);
            if (!ReadMachOSlice(reader, offset, result)) return std::nullopt;
        }
        return result;
    }
    if (!ReadMachOSlice(reader, 0, result)) return std::nullopt;
    return result;
}

std::string Lowercase(std::string value) {
    std::ranges::transform(value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

}  // namespace

std::optional<ImportedLibraries> ReadImportedLibraries(const std::filesystem::path& image) {
    ImageReader reader(image);
    if (!reader.Open() || reader.Size() < 8) return std::nullopt;
    std::vector<std::uint8_t> magic;
    if (!reader.Read(0, 4, magic)) return std::nullopt;
    if (magic[0] == 'M' && magic[1] == 'Z') return ReadPe(reader);
    if (magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') return ReadElf(reader);
    return ReadMachO(reader);
}

PlayerRuntimeLibrariesResult PlayerRuntimeLibraries(const std::filesystem::path& playerExecutable) {
    PlayerRuntimeLibrariesResult result;
    const auto fail = [&](std::string message) {
        result.libraries.clear();
        result.error = std::move(message);
        return result;
    };
    const auto player = ReadImportedLibraries(playerExecutable);
    if (!player)
        return fail(px::PathToUtf8(playerExecutable.filename()) +
                    " is not a Windows, Linux or macOS executable whose libraries can be read");
    // The folder's files by exact name and, for PE lookups, lowercase name.
    std::map<std::string, std::filesystem::path> exact;
    std::map<std::string, std::filesystem::path> folded;
    std::error_code error;
    for (std::filesystem::directory_iterator iterator(playerExecutable.parent_path(), error);
         !error && iterator != std::filesystem::directory_iterator(); iterator.increment(error)) {
        std::error_code entryError;
        if (!iterator->is_regular_file(entryError) || entryError) continue;
        const std::string name = px::PathToUtf8(iterator->path().filename());
        exact.emplace(name, iterator->path());
        folded.emplace(Lowercase(name), iterator->path());
    }
    if (error) return fail("the Player's folder could not be listed");
    const std::string playerName = px::PathToUtf8(playerExecutable.filename());

    std::set<std::string> found;
    std::deque<std::pair<std::string, bool>> pending;
    for (const auto& name : player->names) pending.emplace_back(name, player->caseInsensitive);
    while (!pending.empty()) {
        const auto [name, caseInsensitive] = pending.front();
        pending.pop_front();
        if (name.find_first_of("/\\") != std::string::npos) continue;
        const std::filesystem::path* match = nullptr;
        if (const auto same = exact.find(name); same != exact.end()) match = &same->second;
        else if (const auto like = folded.find(Lowercase(name)); caseInsensitive && like != folded.end())
            match = &like->second;
        if (match == nullptr) continue;
        const std::string file = px::PathToUtf8(match->filename());
        if (file == playerName || !found.insert(file).second) continue;
        if (found.size() > kMaxLibraries) return fail("the Player imports too many libraries");
        const auto imports = ReadImportedLibraries(*match);
        if (!imports) return fail(file + " beside the Player is not a library whose imports can be read");
        for (const auto& next : imports->names) pending.emplace_back(next, imports->caseInsensitive);
    }
    for (const auto& file : found) result.libraries.push_back(playerExecutable.parent_path() / px::PathFromUtf8(file));
    return result;
}

}  // namespace px::sdk::detail
