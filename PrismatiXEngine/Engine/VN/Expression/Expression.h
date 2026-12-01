#pragma once

#include "Engine/Core/Result.h"
#include "Engine/Core/Variant.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace px::vn {

// Value is the single runtime/scenario value model. Variant also carries
// editor-native values (resource refs, colors, vectors) while retaining the
// required null/bool/int/number/string/list/map data types.
using Value = Variant;
using ValueList = VariantArray;
using ValueMap = VariantObject;

// Call: one of the built-in functions (random, chance, min, max, abs, floor,
// ceil, round); `variable` holds its name.
enum class ExpressionKind : std::uint8_t { Literal, Variable, Unary, Binary, Call };
enum class ExpressionOperator : std::uint8_t {
    Not,
    Negate,
    Add,
    Subtract,
    Multiply,
    Divide,
    Modulo,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    And,
    Or,
};

struct Expression {
    ExpressionKind kind = ExpressionKind::Literal;
    ExpressionOperator op = ExpressionOperator::Equal;
    Value literal;
    std::string variable;
    std::shared_ptr<Expression> left;
    std::shared_ptr<Expression> right;
    std::vector<std::shared_ptr<Expression>> arguments;

    [[nodiscard]] static Expression Literal(Value value);
    [[nodiscard]] static Expression Variable(std::string name);
    [[nodiscard]] static Expression Unary(ExpressionOperator op, Expression operand);
    [[nodiscard]] static Expression Binary(ExpressionOperator op, Expression lhs, Expression rhs);
    [[nodiscard]] static Expression Call(std::string function, std::vector<Expression> arguments);
};

// Where a variable's value is kept, or null when there is no such variable.
// The evaluator reads it in place and copies only what it returns.
using VariableResolver = std::function<const Value*(std::string_view)>;

// What the functions that are not pure need. `nextRandom` returns 64 random
// bits for random() and chance(); left empty, those calls fail (PXEXPR7224).
struct ExpressionFunctions {
    std::function<std::uint64_t()> nextRandom;
};

// The built-in function names Story expressions may call.
[[nodiscard]] bool IsExpressionFunction(std::string_view name);

[[nodiscard]] Result<Value> EvaluateExpression(const Expression& expression,
                                               const VariableResolver& variables,
                                               const ExpressionFunctions* functions = nullptr);
[[nodiscard]] Value ExpressionToValue(const Expression& expression);
[[nodiscard]] Result<Expression> ExpressionFromValue(const Value& value,
                                                     const std::string& sourcePath = {});
[[nodiscard]] const char* ToString(ExpressionOperator op);

}  // namespace px::vn
