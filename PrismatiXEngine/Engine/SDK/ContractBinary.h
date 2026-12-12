#pragma once

// Building blocks of the binary Runtime IR and source map (format revision 2;
// docs/authoring.md "Runtime IR format"). Both start with an 8-byte magic, a
// little-endian u32 format revision and a u32 of flags (none defined: must be
// 0), then a string table that every later string refers to by index.
//
// - varint: unsigned LEB128, at most 10 bytes.
// - string: varint byte length, then that many bytes of UTF-8.
// - identity (operationId, sourceId): varint tag = index << 1 | form. Form 0:
//   the identity is string `index`. Form 1: it is string `index` (a prefix)
//   followed by 16 lowercase hex digits, stored as 8 bytes of a little-endian
//   u64. Compiled identities ("op-" or "story-" and a 64-bit hash) take 9
//   bytes instead of 19 to 30 and no table entry.
//
// Readers bound every count by the bytes left, so a corrupt or hostile file
// is refused without a large allocation.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::sdk::binary {

inline constexpr std::size_t kHeaderBytes = 16;
// 0x89 and CR LF / 0x1A catch 7-bit, newline-translating and text-mode copies
// (as PNG's signature does); neither can start a JSON document.
inline constexpr std::string_view kRuntimeIrMagic{"\x89PXIR\r\n\x1a", 8};
inline constexpr std::string_view kSourceMapMagic{"\x89PXMP\r\n\x1a", 8};
// Revision 1 is the JSON form; 2 is this binary form.
inline constexpr std::uint32_t kFormatRevision = 2;

[[nodiscard]] inline bool HasMagic(const std::string_view data,
                                   const std::string_view magic) {
    return data.size() >= magic.size() && data.substr(0, magic.size()) == magic;
}

// True for a byte string that starts like either binary form's magic: a
// reader names a truncated or unknown binary file instead of calling it
// broken JSON.
[[nodiscard]] inline bool LooksBinary(const std::string_view data) {
    return !data.empty() && static_cast<unsigned char>(data.front()) == 0x89u;
}

[[nodiscard]] inline bool ValidUtf8(const std::string_view text) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    const std::size_t size = text.size();
    std::size_t index = 0;
    while (index < size) {
        // ASCII runs, eight bytes at a time.
        while (index + 8 <= size) {
            std::uint64_t word = 0;
            for (std::size_t offset = 0; offset < 8; ++offset)
                word |= static_cast<std::uint64_t>(bytes[index + offset]) << (offset * 8);
            if ((word & 0x8080808080808080ULL) != 0) break;
            index += 8;
        }
        if (index >= size) break;
        const unsigned char first = bytes[index];
        if (first < 0x80u) {
            ++index;
            continue;
        }
        std::size_t count = 0;
        unsigned char low = 0x80u, high = 0xBFu;
        if (first >= 0xC2u && first <= 0xDFu) {
            count = 1;
        } else if (first >= 0xE0u && first <= 0xEFu) {
            count = 2;
            if (first == 0xE0u) low = 0xA0u;
            if (first == 0xEDu) high = 0x9Fu;  // No UTF-16 surrogates.
        } else if (first >= 0xF0u && first <= 0xF4u) {
            count = 3;
            if (first == 0xF0u) low = 0x90u;
            if (first == 0xF4u) high = 0x8Fu;
        } else {
            return false;
        }
        if (size - index <= count) return false;
        const unsigned char second = bytes[index + 1];
        if (second < low || second > high) return false;
        for (std::size_t offset = 2; offset <= count; ++offset)
            if ((bytes[index + offset] & 0xC0u) != 0x80u) return false;
        index += count + 1;
    }
    return true;
}

class Writer {
public:
    std::string bytes;

    void Raw(const std::string_view value) { bytes.append(value); }
    void U32(const std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
    void U64(const std::uint64_t value) {
        for (int shift = 0; shift < 64; shift += 8)
            bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
    void Varint(std::uint64_t value) {
        while (value >= 0x80u) {
            bytes.push_back(static_cast<char>((value & 0x7Fu) | 0x80u));
            value >>= 7;
        }
        bytes.push_back(static_cast<char>(value));
    }
    void String(const std::string_view value) {
        Varint(value.size());
        Raw(value);
    }
    void Header(const std::string_view magic, const std::uint32_t flags = 0) {
        Raw(magic);
        U32(kFormatRevision);
        U32(flags);
    }
};

// A string table built in first-use order, as the TypeScript encoder builds
// it, so both write the same bytes for the same document.
class StringTable {
public:
    std::uint64_t Index(const std::string_view value) {
        const auto [found, added] = m_indices.try_emplace(std::string(value), m_strings.size());
        if (added) m_strings.push_back(&found->first);
        return found->second;
    }
    void Write(Writer& out) const {
        out.Varint(m_strings.size());
        for (const std::string* value : m_strings) out.String(*value);
    }

private:
    std::unordered_map<std::string, std::uint64_t> m_indices;
    std::vector<const std::string*> m_strings;
};

[[nodiscard]] inline int HexDigit(const char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

// An identity's table string and form. Encoders write the body first, adding
// strings to the table in the order the body uses them, then the table.
struct Identity {
    std::string_view text;
    std::string_view tableString;  // the prefix in the hex form, else the text
    bool hex = false;
    std::uint64_t value = 0;

    explicit Identity(const std::string_view identity) : text(identity), tableString(identity) {
        if (identity.size() < 16) return;
        std::uint64_t parsed = 0;
        for (const char digit : identity.substr(identity.size() - 16)) {
            const int nibble = HexDigit(digit);
            if (nibble < 0) return;
            parsed = (parsed << 4) | static_cast<std::uint64_t>(nibble);
        }
        hex = true;
        value = parsed;
        tableString = identity.substr(0, identity.size() - 16);
    }
    void Write(Writer& out, StringTable& table) const {
        out.Varint((table.Index(tableString) << 1) | (hex ? 1u : 0u));
        if (hex) out.U64(value);
    }
};

class Reader {
public:
    explicit Reader(const std::string_view data) : m_data(data) {}

    [[nodiscard]] std::size_t Remaining() const { return m_data.size() - m_offset; }
    [[nodiscard]] bool AtEnd() const { return m_offset == m_data.size(); }

    bool Raw(const std::size_t size, std::string_view& value) {
        if (size > Remaining()) return false;
        value = m_data.substr(m_offset, size);
        m_offset += size;
        return true;
    }
    bool U32(std::uint32_t& value) {
        std::string_view raw;
        if (!Raw(4, raw)) return false;
        value = 0;
        for (int index = 3; index >= 0; --index)
            value = (value << 8) | static_cast<unsigned char>(raw[static_cast<std::size_t>(index)]);
        return true;
    }
    bool U64(std::uint64_t& value) {
        std::string_view raw;
        if (!Raw(8, raw)) return false;
        value = 0;
        for (int index = 7; index >= 0; --index)
            value = (value << 8) | static_cast<unsigned char>(raw[static_cast<std::size_t>(index)]);
        return true;
    }
    bool Varint(std::uint64_t& value) {
        value = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (m_offset >= m_data.size()) return false;
            const auto byte = static_cast<unsigned char>(m_data[m_offset++]);
            const std::uint64_t bits = byte & 0x7Fu;
            // The tenth byte may only carry the top bit of a u64.
            if (shift == 63 && bits > 1) return false;
            value |= bits << shift;
            if ((byte & 0x80u) == 0) return true;
        }
        return false;
    }
    // A count of items that each take at least one byte: never more than
    // the bytes left, so a corrupt count cannot reserve gigabytes.
    bool Count(const std::uint64_t limit, std::size_t& value) {
        std::uint64_t raw = 0;
        if (!Varint(raw) || raw > limit || raw > Remaining()) return false;
        value = static_cast<std::size_t>(raw);
        return true;
    }
    bool Index(const std::size_t size, std::size_t& value) {
        std::uint64_t raw = 0;
        if (!Varint(raw) || raw >= size) return false;
        value = static_cast<std::size_t>(raw);
        return true;
    }

private:
    std::string_view m_data;
    std::size_t m_offset = 0;
};

// The table's strings, as views into the file, each checked for UTF-8 once.
[[nodiscard]] inline bool ReadStringTable(Reader& reader, const std::size_t maxStringBytes,
                                          std::vector<std::string_view>& strings) {
    std::size_t count = 0;
    if (!reader.Count(16U * 1024U * 1024U, count)) return false;
    strings.clear();
    strings.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        std::uint64_t size = 0;
        std::string_view value;
        if (!reader.Varint(size) || size > maxStringBytes ||
            !reader.Raw(static_cast<std::size_t>(size), value) || !ValidUtf8(value))
            return false;
        strings.push_back(value);
    }
    return true;
}

inline constexpr char kHexDigits[] = "0123456789abcdef";

[[nodiscard]] inline bool ReadIdentity(Reader& reader,
                                       const std::vector<std::string_view>& strings,
                                       std::string& value) {
    std::uint64_t tag = 0;
    if (!reader.Varint(tag) || (tag >> 1) >= strings.size()) return false;
    const std::string_view text = strings[static_cast<std::size_t>(tag >> 1)];
    if ((tag & 1u) == 0) {
        value.assign(text);
        return true;
    }
    std::uint64_t number = 0;
    if (!reader.U64(number)) return false;
    value.resize(text.size() + 16);
    text.copy(value.data(), text.size());
    for (std::size_t digit = 0; digit < 16; ++digit)
        value[text.size() + 15 - digit] = kHexDigits[(number >> (digit * 4)) & 0xFu];
    return true;
}

}  // namespace px::sdk::binary
