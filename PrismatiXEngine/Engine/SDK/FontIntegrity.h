#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace px::sdk {

// Checks the table directory of a TrueType/OpenType font (or each face of a
// collection): every table must lie inside the file and match its checksum.
// FreeType ignores both, so a font damaged in transit (for example by a text
// tool converting line endings) still opens but draws no glyphs. Returns an
// empty string for a sound font and for data that is not sfnt at all, which
// font loading rejects on its own; otherwise a description of the damage.
[[nodiscard]] std::string FindFontFileDamage(std::span<const std::uint8_t> bytes);

// The named instance of a variable font (one with a `wght` axis in its
// `fvar` table) nearest to `weight` (400 Regular, 700 Bold), 1-based, as
// FreeType selects it with face index `(instance << 16)`; 0 for a static
// font, a collection, or data that is not sfnt. A variable font opened
// without an instance draws its default master, which for Noto Sans CJK is
// Thin.
[[nodiscard]] int VariableFontInstance(std::span<const std::uint8_t> bytes, float weight);

}  // namespace px::sdk
