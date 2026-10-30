// Reading the Variant objects a script hands the Runtime: shared by the raw
// graphics API (ScriptRawGraphics) and the render tree (ScriptRenderTree).
#pragma once

#include "Engine/Core/Variant.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace px::script {

// The value of `key` in `object`, or null when it has none.
inline const Variant* VariantField(const VariantObject& object, const std::string_view key) {
    const auto found = object.find(std::string(key));
    return found == object.end() ? nullptr : &found->second;
}

// A number, from either of the two numeric Variant types.
inline std::optional<double> VariantNumber(const Variant& value) {
    if (const auto* number = value.TryGet<double>()) return *number;
    if (const auto* integer = value.TryGet<std::int64_t>()) return static_cast<double>(*integer);
    return std::nullopt;
}

}  // namespace px::script
