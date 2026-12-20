#pragma once

#include "Engine/Core/Types.h"
#include "Engine/VN/Commands/Command.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace px::vn {

struct Expression;
struct Program;

// Every argument name a built-in executor reads. Linking turns a command's
// argument list into operands keyed by these, parsed once, so executing an
// instruction neither searches arguments by name nor parses numbers.
#define PX_VN_OPERAND_KEYS(X)                                                  \
    X(file, "file") X(value, "value") X(time, "time") X(ms, "ms")                \
    X(transition, "transition") X(x, "x")                                        \
    X(y, "y") X(zoom, "zoom") X(rotate, "rotate") X(anchor, "anchor")            \
    X(ease, "ease") X(from_x, "from_x") X(from_y, "from_y")                      \
    X(from_zoom, "from_zoom") X(name, "name") X(id, "id") X(clear, "clear")      \
    X(scale, "scale") X(alpha, "alpha") X(opacity, "opacity")                    \
    X(from_alpha, "from_alpha") X(z, "z") X(diff, "diff")                        \
    X(expression, "expression") X(exp, "exp") X(defaultScale, "defaultScale")    \
    X(defaultY, "defaultY") X(slot, "slot") X(pos, "pos")                        \
    X(transitionMode, "transitionMode") X(intro, "intro") X(fade, "fade")        \
    X(loop, "loop") X(volume, "volume") X(channel, "channel") X(title, "title")  \
    X(image, "image") X(kind, "kind") X(target, "target") X(amp, "amp")          \
    X(power, "power") X(dir, "dir") X(count, "count") X(preset, "preset")        \
    X(size, "size") X(speaker, "speaker") X(color, "color")                      \
    X(outline, "outline") X(speed, "speed") X(effect, "effect")                  \
    X(voice, "voice") X(character_, "char") X(character, "character")            \
    X(text, "text") X(textId, "textId") X(face, "face")                          \
    X(skippable, "skippable") X(duration, "duration") X(wait, "wait")            \
    X(trueTarget, "trueTarget") X(falseTarget, "falseTarget") X(font, "font")    \
    X(items, "items") X(faces, "faces") X(condition, "condition")                \
    X(scope, "scope") X(add, "add") X(type, "type")                              \
    X(timeout, "timeout") X(timeoutTarget, "timeoutTarget")                      \
    X(timeoutOption, "timeoutOption") X(otherwise, "else") X(reason, "reason")   \
    X(extend, "extend") X(click, "click") X(flip, "flip") X(queue, "queue")      \
    X(loopStart, "loopStart") X(loopEnd, "loopEnd") X(op, "op") X(mode, "mode")  \
    X(focus, "focus") X(camera, "camera") X(motion, "motion")                    \
    X(direction, "direction") X(amount, "amount") X(wind, "wind")                \
    X(layer, "layer") X(style, "style") X(at, "at") X(hold, "hold")              \
    X(blur, "blur") X(sway, "sway") X(move, "move")

enum class OperandKey : std::uint8_t {
#define PX_VN_OPERAND_ENUM(name, text) name,
    PX_VN_OPERAND_KEYS(PX_VN_OPERAND_ENUM)
#undef PX_VN_OPERAND_ENUM
    Count,
};

[[nodiscard]] std::string_view OperandKeyName(OperandKey key);

namespace operand {
// Where the argument was found. Command::Has is args or typed; Get is args.
inline constexpr std::uint32_t kInArgs = 1u << 0;
inline constexpr std::uint32_t kInTyped = 1u << 1;
// `integer` holds what ParseInt (std::from_chars, prefix) produced.
inline constexpr std::uint32_t kInt = 1u << 2;
// `number` holds what ParseFloat (std::stof semantics) produced.
inline constexpr std::uint32_t kFloat = 1u << 3;
// Exact argument texts the executors compare against.
inline constexpr std::uint32_t kEmpty = 1u << 4;
inline constexpr std::uint32_t kFalse = 1u << 5;       // "false"
inline constexpr std::uint32_t kZero = 1u << 6;        // "0"
inline constexpr std::uint32_t kNo = 1u << 7;          // "no"
inline constexpr std::uint32_t kNone = 1u << 8;        // "none"
inline constexpr std::uint32_t kAuto = 1u << 9;        // "auto"
inline constexpr std::uint32_t kWindow = 1u << 10;     // "window"
inline constexpr std::uint32_t kImage = 1u << 11;      // "image"
inline constexpr std::uint32_t kStarOrAll = 1u << 12;  // "*" or "all"
inline constexpr std::uint32_t kDollarWindow = 1u << 13;  // "$window"
// Typed scope "profile" (var).
inline constexpr std::uint32_t kProfile = 1u << 14;
// anchor "ax,ay": number and number2 hold the two components.
inline constexpr std::uint32_t kAnchor = 1u << 15;
// color/outline "r,g,b,a": `channels` components in `color`.
inline constexpr std::uint32_t kColor = 1u << 16;
// target/trueTarget/falseTarget: `side` is the label index (-1: unknown)
// in the program the operand was linked against.
inline constexpr std::uint32_t kLabel = 1u << 17;
// Typed expression (condition, branch expression): `side` indexes
// Program::expressions; a null entry did not parse.
inline constexpr std::uint32_t kExpression = 1u << 18;
// Typed value (var value, credits items, face table): `side` indexes
// Program::values.
inline constexpr std::uint32_t kValue = 1u << 19;
// Typed numeric add (var): `side` holds the delta.
inline constexpr std::uint32_t kDelta = 1u << 20;
}  // namespace operand

struct Operand {
    OperandKey key = OperandKey::Count;
    std::uint8_t channels = 0;
    std::uint16_t argIndex = 0;
    std::uint32_t flags = 0;
    std::int32_t integer = 0;
    float number = 0.0f;
    union {
        float number2;
        std::uint8_t color[4];
        std::int32_t side;
    };

    Operand() : side(0) {}
    [[nodiscard]] bool Is(const std::uint32_t flag) const { return (flags & flag) != 0; }
};

// Operands of one instruction, plus the side tables of the program (or the
// single command) they were linked from.
struct OperandTables {
    const std::vector<std::shared_ptr<const Expression>>* expressions = nullptr;
    const std::vector<Variant>* values = nullptr;
};

class Operands {
public:
    Operands(const Command& command, std::span<const Operand> operands,
             OperandTables tables)
        : m_command(command), m_operands(operands), m_tables(tables) {}

    [[nodiscard]] const Operand* Find(OperandKey key) const {
        for (const Operand& operand : m_operands)
            if (operand.key == key) return &operand;
        return nullptr;
    }
    // Command::Has: present as a string or typed argument.
    [[nodiscard]] bool Has(OperandKey key) const { return Find(key) != nullptr; }
    // Command::Find != nullptr: present as a string argument.
    [[nodiscard]] const Operand* Arg(OperandKey key) const {
        const Operand* operand = Find(key);
        return operand && operand->Is(operand::kInArgs) ? operand : nullptr;
    }
    // The first of `keys` present as a string argument: Get(a, Get(b, ...)).
    [[nodiscard]] const Operand* First(std::initializer_list<OperandKey> keys) const {
        for (const OperandKey key : keys)
            if (const Operand* operand = Arg(key)) return operand;
        return nullptr;
    }
    [[nodiscard]] const std::string& Text(const Operand* operand) const;
    [[nodiscard]] const std::string& Text(OperandKey key) const { return Text(Arg(key)); }
    [[nodiscard]] const std::string& Text(std::initializer_list<OperandKey> keys) const {
        return Text(First(keys));
    }
    // ParseInt(Get(...), fallback) / ParseFloat(Get(...), fallback).
    [[nodiscard]] static int Int(const Operand* operand, int fallback) {
        return operand && operand->Is(operand::kInt) ? operand->integer : fallback;
    }
    [[nodiscard]] static float Float(const Operand* operand, float fallback) {
        return operand && operand->Is(operand::kFloat) ? operand->number : fallback;
    }
    [[nodiscard]] int Int(OperandKey key, int fallback) const { return Int(Arg(key), fallback); }
    [[nodiscard]] float Float(OperandKey key, float fallback) const {
        return Float(Arg(key), fallback);
    }
    // ParseColor(Get(key), fallback).
    [[nodiscard]] Color ColorOr(OperandKey key, Color fallback) const;
    // A string argument whose text is exactly one of the flagged words.
    [[nodiscard]] bool TextIs(OperandKey key, std::uint32_t flag) const {
        const Operand* operand = Arg(key);
        return operand && operand->Is(flag);
    }
    [[nodiscard]] const Expression* ExpressionOf(OperandKey key) const;
    [[nodiscard]] const Variant* ValueOf(OperandKey key) const;
    [[nodiscard]] const Command& Source() const { return m_command; }

private:
    const Command& m_command;
    std::span<const Operand> m_operands;
    OperandTables m_tables;
};

// Parses the arguments of `command` the executors read into `operands`;
// typed expressions and values go to the side tables. A `program` resolves
// targets to label indices in it.
void LinkCommandOperands(const Command& command, const Program* program,
                         std::vector<Operand>& operands,
                         std::vector<std::shared_ptr<const Expression>>& expressions,
                         std::vector<Variant>& values);

// One command linked on its own, for a command that is not in a program
// (a script-presented say).
struct LinkedCommand {
    std::vector<Operand> operands;
    std::vector<std::shared_ptr<const Expression>> expressions;
    std::vector<Variant> values;

    explicit LinkedCommand(const Command& command) {
        LinkCommandOperands(command, nullptr, operands, expressions, values);
    }
    [[nodiscard]] Operands View(const Command& command) const {
        return Operands(command, operands, {&expressions, &values});
    }
};

}  // namespace px::vn
