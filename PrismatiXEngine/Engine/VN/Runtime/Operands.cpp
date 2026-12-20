#include "Engine/VN/Runtime/Operands.h"

#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/Program.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <unordered_map>

namespace px::vn {
namespace {

constexpr std::string_view kKeyNames[] = {
#define PX_VN_OPERAND_NAME(name, text) text,
    PX_VN_OPERAND_KEYS(PX_VN_OPERAND_NAME)
#undef PX_VN_OPERAND_NAME
};
static_assert(std::size(kKeyNames) == static_cast<std::size_t>(OperandKey::Count));

std::optional<OperandKey> KeyOf(const std::string_view name) {
    static const std::unordered_map<std::string_view, OperandKey> keys = [] {
        std::unordered_map<std::string_view, OperandKey> table;
        for (std::size_t index = 0; index < std::size(kKeyNames); ++index)
            table.emplace(kKeyNames[index], static_cast<OperandKey>(index));
        return table;
    }();
    const auto found = keys.find(name);
    return found == keys.end() ? std::nullopt : std::optional<OperandKey>(found->second);
}

// The VM's former ParseInt: std::from_chars over the whole text, keeping a
// parsed prefix ("12px" is 12) and failing on empty or non-numeric text.
bool ParseIntPrefix(const std::string& text, std::int32_t& value) {
    if (text.empty()) return false;
    int parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{}) return false;
    value = parsed;
    return true;
}

// The VM's former ParseFloat was std::stof, which is strtof that throws when
// nothing converts or the value is out of range. Linking reads every numeric
// argument of a large story, so it checks the same two conditions without
// paying for an exception per non-numeric text.
bool ParseFloatLikeStof(const std::string& text, float& value) {
    if (text.empty()) return false;
    const char* begin = text.c_str();
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof(begin, &end);
    if (end == begin || errno == ERANGE) return false;
    value = parsed;
    return true;
}

// The VM's former ParseColor: comma-separated channels in order, each
// ParseInt(part, 255) clamped to a byte; a trailing comma adds no channel
// (std::getline semantics).
void ParseColorPatch(const std::string& text, Operand& operand) {
    std::size_t start = 0;
    std::uint8_t channels = 0;
    while (channels < 4 && start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        if (comma == std::string::npos && start == text.size() && channels > 0) break;
        const std::string part =
            text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        std::int32_t value = 255;
        if (!ParseIntPrefix(part, value)) value = 255;
        operand.color[channels++] =
            static_cast<std::uint8_t>(value < 0 ? 0 : (value > 255 ? 255 : value));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    operand.channels = channels;
    operand.flags |= operand::kColor;
}

std::uint32_t WordFlags(const std::string& text) {
    if (text.empty()) return operand::kEmpty;
    if (text == "false") return operand::kFalse;
    if (text == "0") return operand::kZero;
    if (text == "no") return operand::kNo;
    if (text == "none") return operand::kNone;
    if (text == "auto") return operand::kAuto;
    if (text == "window") return operand::kWindow;
    if (text == "image") return operand::kImage;
    if (text == "*" || text == "all") return operand::kStarOrAll;
    if (text == "$window") return operand::kDollarWindow;
    return 0;
}

// Arguments some executor reads as a number. Others are names, paths or
// text: parsing them as numbers would only cost link time.
bool NumericKey(const OperandKey key) {
    switch (key) {
        case OperandKey::value: case OperandKey::time: case OperandKey::ms:
        case OperandKey::x: case OperandKey::y:
        case OperandKey::zoom: case OperandKey::rotate: case OperandKey::from_x:
        case OperandKey::from_y: case OperandKey::from_zoom: case OperandKey::scale:
        case OperandKey::alpha: case OperandKey::opacity: case OperandKey::from_alpha:
        case OperandKey::z: case OperandKey::defaultScale: case OperandKey::defaultY:
        case OperandKey::slot: case OperandKey::pos: case OperandKey::fade:
        case OperandKey::loop: case OperandKey::volume: case OperandKey::channel:
        case OperandKey::amp: case OperandKey::power: case OperandKey::count:
        case OperandKey::size: case OperandKey::speed: case OperandKey::duration:
        case OperandKey::timeout: case OperandKey::timeoutOption:
        // Stage dressing and the camera.
        case OperandKey::amount: case OperandKey::wind: case OperandKey::hold:
        case OperandKey::blur: case OperandKey::sway: case OperandKey::focus:
            return true;
        default:
            return false;
    }
}

Operand& OperandFor(std::vector<Operand>& operands, const std::size_t first,
                    const OperandKey key) {
    for (std::size_t index = first; index < operands.size(); ++index)
        if (operands[index].key == key) return operands[index];
    Operand& added = operands.emplace_back();
    added.key = key;
    return added;
}

}  // namespace

std::string_view OperandKeyName(const OperandKey key) {
    const auto index = static_cast<std::size_t>(key);
    return index < std::size(kKeyNames) ? kKeyNames[index] : std::string_view{};
}

const std::string& Operands::Text(const Operand* operand) const {
    static const std::string empty;
    if (!operand || !operand->Is(operand::kInArgs) ||
        operand->argIndex >= m_command.args.size())
        return empty;
    return m_command.args[operand->argIndex].value;
}

Color Operands::ColorOr(const OperandKey key, Color fallback) const {
    const Operand* operand = Arg(key);
    if (!operand || !operand->Is(operand::kColor)) return fallback;
    for (std::uint8_t channel = 0; channel < operand->channels; ++channel) {
        const std::uint8_t value = operand->color[channel];
        if (channel == 0) fallback.r = value;
        else if (channel == 1) fallback.g = value;
        else if (channel == 2) fallback.b = value;
        else fallback.a = value;
    }
    return fallback;
}

const Expression* Operands::ExpressionOf(const OperandKey key) const {
    const Operand* operand = Find(key);
    if (!operand || !operand->Is(operand::kExpression) || !m_tables.expressions) return nullptr;
    const auto index = static_cast<std::size_t>(operand->side);
    return index < m_tables.expressions->size() ? (*m_tables.expressions)[index].get() : nullptr;
}

const Variant* Operands::ValueOf(const OperandKey key) const {
    const Operand* operand = Find(key);
    if (!operand || !operand->Is(operand::kValue) || !m_tables.values) return nullptr;
    const auto index = static_cast<std::size_t>(operand->side);
    return index < m_tables.values->size() ? &(*m_tables.values)[index] : nullptr;
}

void LinkCommandOperands(const Command& command, const Program* program,
                         std::vector<Operand>& operands,
                         std::vector<std::shared_ptr<const Expression>>& expressions,
                         std::vector<Variant>& values) {
    const std::size_t first = operands.size();
    for (std::size_t index = 0; index < command.args.size(); ++index) {
        const Arg& argument = command.args[index];
        const auto key = KeyOf(argument.key);
        if (!key) continue;
        Operand& operand = OperandFor(operands, first, *key);
        // Command::Find returns the first argument with a name.
        if (operand.Is(operand::kInArgs) || index > 0xFFFF) continue;
        operand.flags |= operand::kInArgs;
        operand.argIndex = static_cast<std::uint16_t>(index);
        const std::string& text = argument.value;
        operand.flags |= WordFlags(text);
        switch (*key) {
            case OperandKey::color:
            case OperandKey::outline:
                if (!text.empty()) ParseColorPatch(text, operand);
                break;
            case OperandKey::anchor:
                if (const auto comma = text.find(','); comma != std::string::npos) {
                    float x = 0.0f;
                    float y = 0.0f;
                    if (!ParseFloatLikeStof(text.substr(0, comma), x)) x = 0.0f;
                    if (!ParseFloatLikeStof(text.substr(comma + 1), y)) y = 0.0f;
                    operand.number = x;
                    operand.number2 = y;
                    operand.flags |= operand::kAnchor;
                }
                break;
            case OperandKey::dir:
                if (!text.empty()) operand.integer = static_cast<unsigned char>(text.front());
                break;
            case OperandKey::target:
            case OperandKey::trueTarget:
            case OperandKey::falseTarget:
                if (program) {
                    operand.side = text.empty() ? -1 : program->LabelIndex(text);
                    operand.flags |= operand::kLabel;
                }
                break;
            default:
                // [speed value=] and [depth value=] are the numeric `value`s;
                // a say's text is not worth parsing.
                if (!NumericKey(*key) ||
                    (*key == OperandKey::value && command.opcode != CommandOpcode::Speed &&
                     command.opcode != CommandOpcode::Depth && command.opcode != CommandOpcode::None))
                    break;
                if (ParseIntPrefix(text, operand.integer)) operand.flags |= operand::kInt;
                if (ParseFloatLikeStof(text, operand.number)) operand.flags |= operand::kFloat;
                break;
        }
    }
    for (const auto& [name, value] : command.typedArgs) {
        const auto key = KeyOf(name);
        if (!key) continue;
        Operand& operand = OperandFor(operands, first, *key);
        operand.flags |= operand::kInTyped;
        switch (*key) {
            // The string path of these keys never uses `side`, so a key that
            // is both a string and a typed argument keeps both meanings.
            case OperandKey::condition:
            case OperandKey::expression: {
                // A failed parse keeps a null entry: execution parses again to
                // report the diagnostics against the script being run.
                auto parsed = ExpressionFromValue(value);
                operand.side = static_cast<std::int32_t>(expressions.size());
                expressions.push_back(parsed ? std::make_shared<const Expression>(parsed.TakeValue())
                                             : nullptr);
                operand.flags |= operand::kExpression;
                break;
            }
            case OperandKey::scope:
                if (const auto* text = value.TryGet<std::string>(); text && *text == "profile")
                    operand.flags |= operand::kProfile;
                break;
            case OperandKey::add:
                if (const auto* integer = value.TryGet<std::int64_t>())
                    operand.side = static_cast<int>(*integer);
                else if (const auto* number = value.TryGet<double>())
                    operand.side = static_cast<int>(*number);
                else
                    operand.side = 0;
                operand.flags |= operand::kDelta;
                break;
            case OperandKey::value:
            case OperandKey::items:
            case OperandKey::faces:
            case OperandKey::queue:
                operand.side = static_cast<std::int32_t>(values.size());
                values.push_back(value);
                operand.flags |= operand::kValue;
                break;
            default:
                break;
        }
    }
}

}  // namespace px::vn
