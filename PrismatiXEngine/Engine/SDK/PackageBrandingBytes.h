// Byte helpers shared by the PackageBranding sources (icons and version
// resources in PackageBranding.cpp, PE resources in PackageBrandingPe.cpp).
#pragma once

#include "Engine/SDK/PackageBranding.h"

#include <cstddef>
#include <cstdint>

namespace px::sdk::branding {

// Little-endian (and, for U32BE, big-endian) fields of a byte buffer.
inline void SetU16(Bytes& out, const std::size_t at, const std::uint32_t value) {
    out[at] = static_cast<std::uint8_t>(value & 0xff);
    out[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xff);
}
inline std::uint16_t U16(const Bytes& in, const std::size_t at) {
    return static_cast<std::uint16_t>(in[at] | (in[at + 1] << 8));
}
inline std::uint32_t U32(const Bytes& in, const std::size_t at) {
    return static_cast<std::uint32_t>(in[at]) | (static_cast<std::uint32_t>(in[at + 1]) << 8) |
           (static_cast<std::uint32_t>(in[at + 2]) << 16) |
           (static_cast<std::uint32_t>(in[at + 3]) << 24);
}
inline std::uint32_t U32BE(const Bytes& in, const std::size_t at) {
    return (static_cast<std::uint32_t>(in[at]) << 24) | (static_cast<std::uint32_t>(in[at + 1]) << 16) |
           (static_cast<std::uint32_t>(in[at + 2]) << 8) | static_cast<std::uint32_t>(in[at + 3]);
}

}  // namespace px::sdk::branding
