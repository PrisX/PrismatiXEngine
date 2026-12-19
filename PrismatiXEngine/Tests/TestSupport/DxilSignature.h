#pragma once

// Reads a DXIL container's input signature (the ISG1 part): how many inputs
// a pixel shader declares. Direct3D 12 links a pixel shader's inputs to the
// vertex shader's outputs by register, so the count says whether an unused
// input still holds its place.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace px::test {

inline std::uint32_t DxilInputCount(const std::optional<std::vector<std::uint8_t>>& dxil) {
    if (!dxil || dxil->size() < 32 || std::memcmp(dxil->data(), "DXBC", 4) != 0) return 0;
    const auto& bytes = *dxil;
    const auto word = [&bytes](const std::size_t at) -> std::uint32_t {
        if (at + 4 > bytes.size()) return 0;
        std::uint32_t value = 0;
        for (std::size_t index = 0; index < 4; ++index) value |= std::uint32_t{bytes[at + index]} << (8 * index);
        return value;
    };
    // Header: "DXBC", a 16-byte hash, version, total size, part count, then
    // each part's offset; a part is a four-letter code, its size and data.
    for (std::uint32_t part = 0; part < word(28); ++part) {
        const std::size_t at = word(32 + 4 * static_cast<std::size_t>(part));
        if (at + 12 <= bytes.size() && std::memcmp(bytes.data() + at, "ISG1", 4) == 0) return word(at + 8);
    }
    return 0;
}

}  // namespace px::test
