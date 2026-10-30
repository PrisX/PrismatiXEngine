#include "Engine/SDK/UiParseInternal.h"

#include "Engine/UI/Actions/PlayerActionContract.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace px::sdk::ui_parse {

namespace {

// The number of bytes value.dump() would write for this string, including its
// quotes, counted without building it. Stops once `budget` is exceeded.
std::size_t DumpedStringSize(const std::string& text, const std::size_t budget) {
    std::size_t size = 2;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte == '"' || byte == '\\' || byte == '\b' || byte == '\f' ||
            byte == '\n' || byte == '\r' || byte == '\t')
            size += 2;
        else if (byte < 0x20)
            size += 6;  // \u00XX
        else
            ++size;
        if (size > budget) break;
    }
    return size;
}

// Checks the shape limits and that dump() would stay within `budget` bytes
// in one walk, so an oversized value is refused without serializing it.
bool IsJsonValueImpl(const Json& value, const std::size_t depth,
                     std::size_t& nodes, std::size_t& budget) {
    constexpr std::size_t kMaxDepth = 32;
    constexpr std::size_t kMaxNodes = 8192;
    constexpr std::size_t kMaxArrayEntries = 1024;
    constexpr std::size_t kMaxObjectEntries = 256;
    if (depth > kMaxDepth || ++nodes > kMaxNodes) return false;
    const auto spend = [&budget](const std::size_t size) {
        if (size > budget) return false;
        budget -= size;
        return true;
    };
    if (value.is_string())
        return spend(DumpedStringSize(value.get_ref<const std::string&>(), budget));
    // A scalar's own text is a few bytes; dump() gives its exact length.
    if (value.is_null() || value.is_boolean() || value.is_number_integer())
        return spend(value.dump().size());
    if (value.is_number_float())
        return std::isfinite(value.get<double>()) && spend(value.dump().size());
    if (value.is_array()) {
        if (value.size() > kMaxArrayEntries) return false;
        // Brackets and the commas between items.
        if (!spend(value.empty() ? 2 : value.size() + 1)) return false;
        return std::ranges::all_of(value, [&](const Json& item) {
            return IsJsonValueImpl(item, depth + 1, nodes, budget);
        });
    }
    if (value.is_object()) {
        if (value.size() > kMaxObjectEntries) return false;
        // Braces, the commas between entries and each entry's colon.
        if (!spend(value.empty() ? 2 : 2 * value.size() + 1)) return false;
        return std::ranges::all_of(value.items(), [&](const auto& item) {
            return !item.key().empty() && item.key().size() <= 256 &&
                   spend(DumpedStringSize(item.key(), budget)) &&
                   IsJsonValueImpl(item.value(), depth + 1, nodes, budget);
        });
    }
    return false;
}

}  // namespace

void AddDiagnostic(UiParseResult& result, std::string code,
                   std::string message, const std::size_t nodeIndex) {
    result.diagnostics.push_back(
        {std::move(code), std::move(message), nodeIndex});
}

void AddDiagnostic(UiComponentParseResult& result, std::string code,
                   std::string message,
                   const std::size_t nodeIndex) {
    result.diagnostics.push_back(
        {std::move(code), std::move(message), nodeIndex});
}

bool ReadString(const Json& object, const char* key, std::string& value,
                const bool allowEmpty) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string() ||
        (!allowEmpty && found->empty())) return false;
    value = found->get<std::string>();
    return true;
}

bool IsUuid(const std::string_view value) {
    if (value.size() != 36) return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (value[index] != '-') return false;
        } else if (!std::isxdigit(static_cast<unsigned char>(value[index]))) {
            return false;
        }
    }
    return true;
}

bool IsColor(const std::string_view value) {
    if (value.size() != 7 && value.size() != 9) return false;
    if (value.front() != '#') return false;
    return std::all_of(value.begin() + 1, value.end(), [](const char value) {
        return std::isxdigit(static_cast<unsigned char>(value)) != 0;
    });
}

bool IsIdentifier(const std::string_view value) {
    if (value.empty() || value.size() > 256) return false;
    const auto first = static_cast<unsigned char>(value.front());
    if (!std::isalnum(first)) return false;
    return std::all_of(value.begin() + 1, value.end(), [](const char value) {
        const auto byte = static_cast<unsigned char>(value);
        return value == '_' || value == '-' || value == '.' ||
               std::isalnum(byte) != 0;
    });
}

bool IsPropertyPath(const std::string_view value) {
    if (value.empty() || value.size() > 512) return false;
    bool segmentStart = true;
    for (const char character : value) {
        if (character == '.') {
            if (segmentStart) return false;
            segmentStart = true;
            continue;
        }
        const auto byte = static_cast<unsigned char>(character);
        if (segmentStart) {
            if (character != '_' && !std::isalpha(byte)) return false;
            segmentStart = false;
        } else if (character != '_' && !std::isalnum(byte)) {
            return false;
        }
    }
    return !segmentStart;
}

std::optional<UiNodeKind> ParseKind(const std::string_view value) {
    if (value == "control") return UiNodeKind::Control;
    if (value == "label") return UiNodeKind::Label;
    if (value == "button") return UiNodeKind::Button;
    if (value == "image") return UiNodeKind::Image;
    if (value == "stack") return UiNodeKind::Stack;
    if (value == "hbox") return UiNodeKind::HBox;
    if (value == "vbox") return UiNodeKind::VBox;
    if (value == "grid") return UiNodeKind::Grid;
    if (value == "group") return UiNodeKind::Group;
    if (value == "leaf") return UiNodeKind::Leaf;
    return std::nullopt;
}

bool IsStructuralRoot(const UiNodeKind kind) {
    return kind == UiNodeKind::Control || kind == UiNodeKind::Group ||
           kind == UiNodeKind::Stack || kind == UiNodeKind::HBox ||
           kind == UiNodeKind::VBox || kind == UiNodeKind::Grid;
}

bool ReadFiniteFloat(const Json& object, const char* key, float& value) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number()) return false;
    value = found->get<float>();
    return std::isfinite(value);
}

bool ParseValue(const Json& value, UiValue& output) {
    if (value.is_null()) output = std::monostate{};
    else if (value.is_boolean()) output = value.get<bool>();
    else if (value.is_number_integer()) output = value.get<std::int64_t>();
    else if (value.is_number()) output = value.get<double>();
    else if (value.is_string()) output = value.get<std::string>();
    else if (value.is_array()) {
        if (!IsJsonValue(value)) return false;
        output = UiArrayValue{value.dump()};
    } else if (value.is_object()) {
        const auto typeValue = value.find("type");
        const std::string type =
            typeValue != value.end() && typeValue->is_string()
                ? typeValue->get<std::string>()
                : std::string{};
        if (type == "vec2") {
            UiVec2Value parsed;
            if (value.size() != 3 || !ReadFiniteFloat(value, "x", parsed.x) ||
                !ReadFiniteFloat(value, "y", parsed.y)) return false;
            output = parsed;
        } else if (type == "rect") {
            UiRectValue parsed;
            if (value.size() != 5 || !ReadFiniteFloat(value, "x", parsed.x) ||
                !ReadFiniteFloat(value, "y", parsed.y) ||
                !ReadFiniteFloat(value, "width", parsed.width) ||
                !ReadFiniteFloat(value, "height", parsed.height)) return false;
            output = parsed;
        } else if (type == "color") {
            UiColorValue parsed;
            if (value.size() != 2 || !ReadString(value, "value", parsed.value) ||
                !IsColor(parsed.value)) return false;
            output = std::move(parsed);
        } else if (type == "uuid") {
            UiUuidValue parsed;
            if (value.size() != 2 || !ReadString(value, "value", parsed.value) ||
                !IsUuid(parsed.value)) return false;
            output = std::move(parsed);
        } else if (type == "resource") {
            UiResourceValue parsed;
            if (value.size() != 2 || !ReadString(value, "value", parsed.value) ||
                (!parsed.value.empty() && !IsUuid(parsed.value))) return false;
            output = std::move(parsed);
        } else if (type == "token") {
            UiTokenValue parsed;
            if (value.size() != 2 || !ReadString(value, "value", parsed.value) ||
                parsed.value.empty()) return false;
            output = std::move(parsed);
        } else if (type == "nodeReference") {
            UiNodeReferenceValue parsed;
            if (value.size() != 2 || !ReadString(value, "nodeId", parsed.nodeId) ||
                !IsUuid(parsed.nodeId)) return false;
            output = std::move(parsed);
        } else {
            if (!IsJsonValue(value)) return false;
            output = UiObjectValue{value.dump()};
        }
    } else return false;
    return true;
}

bool IsJsonValue(const Json& value) {
    constexpr std::size_t kMaxJsonBytes = 1024 * 1024;
    std::size_t nodes = 0;
    std::size_t budget = kMaxJsonBytes;
    return IsJsonValueImpl(value, 0, nodes, budget);
}

bool ReadValueMap(const Json& value,
                  std::unordered_map<std::string, UiValue>& output) {
    if (!value.is_object()) return false;
    for (auto item = value.begin(); item != value.end(); ++item) {
        UiValue parsed;
        if (item.key().empty() || !ParseValue(item.value(), parsed)) return false;
        output.emplace(item.key(), std::move(parsed));
    }
    return true;
}

const UiValue* Property(const UiBehaviorNode& node,
                              const std::string_view name) {
    const auto found = node.properties.find(std::string(name));
    return found == node.properties.end() ? nullptr : &found->second;
}

bool IsNumber(const UiValue& value) {
    return std::holds_alternative<std::int64_t>(value) ||
           std::holds_alternative<double>(value);
}

std::optional<double> Number(const UiValue* value) {
    if (!value) return std::nullopt;
    if (const auto* integer = std::get_if<std::int64_t>(value))
        return static_cast<double>(*integer);
    if (const auto* number = std::get_if<double>(value)) return *number;
    return std::nullopt;
}

const std::string* String(const UiValue* value) {
    return value ? std::get_if<std::string>(value) : nullptr;
}

bool KnownAction(const std::string_view id) {
    static const std::unordered_set<std::string_view> animationActions = {
        "animation.trigger", "animation.bool", "animation.number", "animation.travel"};
    if (ui::FindPlayerAction(id) || animationActions.contains(id)) return true;
    if (id.empty() || id.front() == '.' || id.back() == '.' ||
        id.find('.') == std::string_view::npos)
        return false;
    bool segmentHasCharacter = false;
    for (const char character : id) {
        if (character == '.') {
            if (!segmentHasCharacter) return false;
            segmentHasCharacter = false;
            continue;
        }
        if (!(std::isalnum(static_cast<unsigned char>(character)) ||
              character == '_' || character == '-'))
            return false;
        segmentHasCharacter = true;
    }
    return segmentHasCharacter;
}

bool SupportedRuntimeProperty(const std::string_view property) {
    static const std::unordered_set<std::string_view> names = {
        "opacity", "rotation", "scale", "translation", "pivot", "modulate", "visibility",
        "enabled", "offsets", "minimumSize"};
    return names.contains(property);
}

bool RuntimePropertyValueMatches(const std::string_view property,
                                 const UiValue& value) {
    if (property == "opacity" || property == "rotation") return IsNumber(value);
    if (property == "scale" || property == "translation" || property == "pivot" ||
        property == "minimumSize")
        return std::holds_alternative<UiVec2Value>(value);
    if (property == "modulate")
        return std::holds_alternative<UiColorValue>(value);
    if (property == "visibility")
        return std::get_if<std::string>(&value) &&
               (*std::get_if<std::string>(&value) == "Visible" ||
                *std::get_if<std::string>(&value) == "Hidden" ||
                *std::get_if<std::string>(&value) == "Collapsed");
    if (property == "enabled") return std::holds_alternative<bool>(value);
    if (property == "offsets")
        return std::holds_alternative<UiRectValue>(value);
    return false;
}

bool ValidSignal(const UiNodeKind kind, const std::string_view signal) {
    static const std::unordered_set<std::string_view> controlSignals = {
        "pointerEntered", "pointerExited", "pointerDown", "pointerUp", "clicked",
        "scrolled", "focusEntered", "focusExited",
        // Emitted on the scene root by its animation state machine.
        "animationStateEntered", "animationStateFinished"};
    return controlSignals.contains(signal) ||
           (kind == UiNodeKind::Button && signal == "activated");
}

}  // namespace px::sdk::ui_parse
