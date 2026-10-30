#pragma once

// Minimal executable images that import named libraries, for tests of the
// Packager's runtime-library set (Engine/Package/RuntimeLibraries.h). No host
// can run them; they only carry the tables a loader reads to find libraries.

#include <cstdint>
#include <string>
#include <vector>

namespace px::test {

namespace synthetic_image_detail {
inline void Put(std::string& bytes, const std::size_t at, const std::uint64_t value, const std::size_t width) {
    if (bytes.size() < at + width) bytes.resize(at + width, '\0');
    for (std::size_t index = 0; index < width; ++index)
        bytes[at + index] = static_cast<char>((value >> (8 * index)) & 0xffu);
}
inline void Align(std::string& bytes, const std::size_t alignment) {
    bytes.resize((bytes.size() + alignment - 1) / alignment * alignment, '\0');
}
}  // namespace synthetic_image_detail

// PE32+ with an import table for `imports` and a delay-import table for
// `delayed`, both in one .idata section, then an empty .rsrc section the
// Packager can brand.
inline std::string SyntheticPeImage(const std::vector<std::string>& imports,
                                    const std::vector<std::string>& delayed = {}) {
    using synthetic_image_detail::Put;
    constexpr std::uint32_t kSection = 0x1000;
    constexpr std::size_t kRaw = 0x400;
    const std::size_t importSize = 20 * (imports.size() + 1);
    const std::size_t delaySize = delayed.empty() ? 0 : 32 * (delayed.size() + 1);
    std::string data(importSize + delaySize, '\0');
    const auto name = [&](const std::string& value) {
        const auto rva = static_cast<std::uint32_t>(kSection + data.size());
        data += value;
        data.push_back('\0');
        return rva;
    };
    for (std::size_t index = 0; index < imports.size(); ++index) Put(data, 20 * index + 12, name(imports[index]), 4);
    for (std::size_t index = 0; index < delayed.size(); ++index) {
        Put(data, importSize + 32 * index, 1, 4);  // dlattrRva
        Put(data, importSize + 32 * index + 4, name(delayed[index]), 4);
    }
    synthetic_image_detail::Align(data, 0x200);

    std::string image(kRaw, '\0');
    image[0] = 'M';
    image[1] = 'Z';
    Put(image, 0x3c, 0x80, 4);
    image.replace(0x80, 4, std::string("PE\0\0", 4));
    Put(image, 0x84, 0x8664, 2);  // x64
    Put(image, 0x86, 2, 2);       // .idata and .rsrc
    Put(image, 0x94, 240, 2);     // PE32+ optional header
    Put(image, 0x96, 0x22, 2);
    constexpr std::size_t kOptional = 0x98;
    Put(image, kOptional, 0x20b, 2);
    Put(image, kOptional + 24, 0x140000000ull, 8);
    Put(image, kOptional + 32, 0x1000, 4);
    Put(image, kOptional + 36, 0x200, 4);
    const auto resourceAddress = static_cast<std::uint32_t>(kSection + (data.size() + 0xfff) / 0x1000 * 0x1000);
    Put(image, kOptional + 56, resourceAddress + 0x1000, 4);
    Put(image, kOptional + 60, kRaw, 4);
    Put(image, kOptional + 108, 16, 4);
    Put(image, kOptional + 112 + 8 * 1, kSection, 4);
    Put(image, kOptional + 112 + 8 * 1 + 4, importSize, 4);
    if (delaySize != 0) {
        Put(image, kOptional + 112 + 8 * 13, kSection + importSize, 4);
        Put(image, kOptional + 112 + 8 * 13 + 4, delaySize, 4);
    }
    constexpr std::size_t kHeader = kOptional + 240;
    image.replace(kHeader, 6, ".idata");
    Put(image, kHeader + 8, data.size(), 4);
    Put(image, kHeader + 12, kSection, 4);
    Put(image, kHeader + 16, data.size(), 4);
    Put(image, kHeader + 20, kRaw, 4);
    Put(image, kHeader + 36, 0xC0000040u, 4);
    image.replace(kHeader + 40, 5, ".rsrc");
    Put(image, kHeader + 40 + 8, 0x200, 4);
    Put(image, kHeader + 40 + 12, resourceAddress, 4);
    Put(image, kHeader + 40 + 16, 0x200, 4);
    Put(image, kHeader + 40 + 20, kRaw + data.size(), 4);
    Put(image, kHeader + 40 + 36, 0x40000040u, 4);
    return image + data + std::string(0x200, '\0');
}

// ELF64 little-endian with one PT_LOAD and a PT_DYNAMIC naming `needed`.
inline std::string SyntheticElfImage(const std::vector<std::string>& needed) {
    using synthetic_image_detail::Put;
    std::string image(64 + 2 * 56, '\0');
    image.replace(0, 4, "\x7f" "ELF");
    image[4] = 2;  // 64-bit
    image[5] = 1;  // little-endian
    image[6] = 1;
    Put(image, 16, 3, 2);   // ET_DYN
    Put(image, 18, 62, 2);  // x86-64
    Put(image, 20, 1, 4);
    Put(image, 32, 64, 8);  // e_phoff
    Put(image, 52, 64, 2);
    Put(image, 54, 56, 2);
    Put(image, 56, 2, 2);
    const std::size_t strings = image.size();
    image.push_back('\0');
    std::vector<std::size_t> offsets;
    for (const auto& name : needed) {
        offsets.push_back(image.size() - strings);
        image += name;
        image.push_back('\0');
    }
    synthetic_image_detail::Align(image, 8);
    const std::size_t dynamic = image.size();
    std::size_t at = dynamic;
    for (const auto offset : offsets) {
        Put(image, at, 1, 8);  // DT_NEEDED
        Put(image, at + 8, offset, 8);
        at += 16;
    }
    Put(image, at, 5, 8);  // DT_STRTAB
    Put(image, at + 8, strings, 8);
    at += 16;
    Put(image, at, 0, 8);  // DT_NULL
    Put(image, at + 8, 0, 8);
    at += 16;
    const std::size_t total = at;
    Put(image, 64, 1, 4);  // PT_LOAD of the whole file at address 0
    Put(image, 64 + 4, 5, 4);
    Put(image, 64 + 32, total, 8);
    Put(image, 64 + 40, total, 8);
    Put(image, 120, 2, 4);  // PT_DYNAMIC
    Put(image, 120 + 8, dynamic, 8);
    Put(image, 120 + 16, dynamic, 8);
    Put(image, 120 + 32, total - dynamic, 8);
    Put(image, 120 + 40, total - dynamic, 8);
    return image;
}

// A thin 64-bit Mach-O that loads each of `libraries` as @rpath/<name>.
inline std::string SyntheticMachOImage(const std::vector<std::string>& libraries) {
    using synthetic_image_detail::Put;
    std::string commands;
    for (const auto& library : libraries) {
        const std::string name = "@rpath/" + library;
        const std::size_t size = (24 + name.size() + 1 + 7) / 8 * 8;
        const std::size_t at = commands.size();
        Put(commands, at, 0xc, 4);  // LC_LOAD_DYLIB
        Put(commands, at + 4, size, 4);
        Put(commands, at + 8, 24, 4);
        commands.resize(at + size, '\0');
        commands.replace(at + 24, name.size(), name);
    }
    std::string image(32, '\0');
    Put(image, 0, 0xfeedfacfu, 4);
    Put(image, 4, 0x0100000cu, 4);  // arm64
    Put(image, 12, 2, 4);           // MH_EXECUTE
    Put(image, 16, libraries.size(), 4);
    Put(image, 20, commands.size(), 4);
    return image + commands;
}

// The image format of the host the test runs on.
inline std::string SyntheticHostImage(const std::vector<std::string>& imports) {
#ifdef _WIN32
    return SyntheticPeImage(imports);
#elif defined(__APPLE__)
    return SyntheticMachOImage(imports);
#else
    return SyntheticElfImage(imports);
#endif
}

}  // namespace px::test
