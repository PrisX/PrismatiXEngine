#include "Engine/VN/Expression/Expression.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>

namespace px::vn {
namespace {

diag::Diagnostic ExpressionError(std::string code, std::string message,
                                 const std::string& path = {}) {
    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                .code = std::move(code),
                                .category = "VN.Expression",
                                .message = std::move(message)};
    diagnostic.source.path = path;
    return diagnostic;
}

std::optional<double> NumberValue(const Value& value) {
    if (const auto* integer = value.TryGet<std::int64_t>()) {
        return static_cast<double>(*integer);
    }
    if (const auto* number = value.TryGet<double>()) return *number;
    return std::nullopt;
}

bool IsInteger(const Value& value) {
    return value.Type() == VariantType::Integer;
}

Result<Value> TypeError(const ExpressionOperator op, const char* expected) {
    return Result<Value>::Failure(ExpressionError(
        "PXEXPR7201", std::string("Operator '") + ToString(op) + "' requires " + expected));
}

std::optional<ExpressionOperator> OperatorFromString(const std::string& value) {
    for (const auto op : {ExpressionOperator::Not, ExpressionOperator::Negate,
                          ExpressionOperator::Add, ExpressionOperator::Subtract,
                          ExpressionOperator::Multiply, ExpressionOperator::Divide,
                          ExpressionOperator::Modulo, ExpressionOperator::Equal,
                          ExpressionOperator::NotEqual, ExpressionOperator::Less,
                          ExpressionOperator::LessEqual, ExpressionOperator::Greater,
                          ExpressionOperator::GreaterEqual, ExpressionOperator::And,
                          ExpressionOperator::Or}) {
        if (value == ToString(op)) return op;
    }
    return std::nullopt;
}

constexpr std::int64_t kMaxInteger = (std::numeric_limits<std::int64_t>::max)();
constexpr std::int64_t kMinInteger = (std::numeric_limits<std::int64_t>::min)();

// Whole-number arithmetic that reports overflow instead of wrapping.
std::optional<std::int64_t> CheckedInteger(const ExpressionOperator op, const std::int64_t a,
                                           const std::int64_t b) {
    switch (op) {
        case ExpressionOperator::Add:
            if ((b > 0 && a > kMaxInteger - b) || (b < 0 && a < kMinInteger - b)) return std::nullopt;
            return a + b;
        case ExpressionOperator::Subtract:
            if ((b < 0 && a > kMaxInteger + b) || (b > 0 && a < kMinInteger + b)) return std::nullopt;
            return a - b;
        case ExpressionOperator::Multiply:
            if (a == 0 || b == 0) return 0;
            if (a > 0 ? (b > 0 ? a > kMaxInteger / b : b < kMinInteger / a)
                      : (b > 0 ? a < kMinInteger / b : b < kMaxInteger / a))
                return std::nullopt;
            return a * b;
        default: return std::nullopt;
    }
}

Result<Value> IntegerOverflow() {
    return Result<Value>::Failure(
        ExpressionError("PXEXPR7207", "Whole number is too large (integer overflow)"));
}

Result<Value> EvaluateBinary(const ExpressionOperator op, const Value& lhs, const Value& rhs) {
    if (op == ExpressionOperator::Equal || op == ExpressionOperator::NotEqual) {
        bool equal = false;
        const auto leftNumber = NumberValue(lhs);
        const auto rightNumber = NumberValue(rhs);
        if (leftNumber && rightNumber) {
            equal = *leftNumber == *rightNumber;
        } else {
            equal = lhs == rhs;
        }
        return Result<Value>::Success(Value(op == ExpressionOperator::Equal ? equal : !equal));
    }

    if (op == ExpressionOperator::Add && lhs.Type() == VariantType::String &&
        rhs.Type() == VariantType::String) {
        return Result<Value>::Success(
            Value(*lhs.TryGet<std::string>() + *rhs.TryGet<std::string>()));
    }

    if (op == ExpressionOperator::Less || op == ExpressionOperator::LessEqual ||
        op == ExpressionOperator::Greater || op == ExpressionOperator::GreaterEqual) {
        if (lhs.Type() == VariantType::String && rhs.Type() == VariantType::String) {
            const auto& left = *lhs.TryGet<std::string>();
            const auto& right = *rhs.TryGet<std::string>();
            bool result = false;
            if (op == ExpressionOperator::Less) result = left < right;
            if (op == ExpressionOperator::LessEqual) result = left <= right;
            if (op == ExpressionOperator::Greater) result = left > right;
            if (op == ExpressionOperator::GreaterEqual) result = left >= right;
            return Result<Value>::Success(Value(result));
        }
    }

    const auto left = NumberValue(lhs);
    const auto right = NumberValue(rhs);
    if (!left || !right) return TypeError(op, "numeric operands");

    switch (op) {
        case ExpressionOperator::Add:
            if (IsInteger(lhs) && IsInteger(rhs)) {
                const auto value = CheckedInteger(op, *lhs.TryGet<std::int64_t>(), *rhs.TryGet<std::int64_t>());
                return value ? Result<Value>::Success(Value(*value)) : IntegerOverflow();
            }
            return Result<Value>::Success(Value(*left + *right));
        case ExpressionOperator::Subtract:
            if (IsInteger(lhs) && IsInteger(rhs)) {
                const auto value = CheckedInteger(op, *lhs.TryGet<std::int64_t>(), *rhs.TryGet<std::int64_t>());
                return value ? Result<Value>::Success(Value(*value)) : IntegerOverflow();
            }
            return Result<Value>::Success(Value(*left - *right));
        case ExpressionOperator::Multiply:
            if (IsInteger(lhs) && IsInteger(rhs)) {
                const auto value = CheckedInteger(op, *lhs.TryGet<std::int64_t>(), *rhs.TryGet<std::int64_t>());
                return value ? Result<Value>::Success(Value(*value)) : IntegerOverflow();
            }
            return Result<Value>::Success(Value(*left * *right));
        case ExpressionOperator::Divide:
            if (*right == 0.0) {
                return Result<Value>::Failure(
                    ExpressionError("PXEXPR7202", "Division by zero"));
            }
            return Result<Value>::Success(Value(*left / *right));
        case ExpressionOperator::Modulo: {
            const auto* leftInteger = lhs.TryGet<std::int64_t>();
            const auto* rightInteger = rhs.TryGet<std::int64_t>();
            if (!leftInteger || !rightInteger) return TypeError(op, "integer operands");
            if (*rightInteger == 0) {
                return Result<Value>::Failure(
                    ExpressionError("PXEXPR7202", "Modulo by zero"));
            }
            // INT64_MIN % -1 traps on some machines; any x % -1 is 0.
            if (*rightInteger == -1) return Result<Value>::Success(Value(std::int64_t{0}));
            return Result<Value>::Success(Value(*leftInteger % *rightInteger));
        }
        case ExpressionOperator::Less: return Result<Value>::Success(Value(*left < *right));
        case ExpressionOperator::LessEqual:
            return Result<Value>::Success(Value(*left <= *right));
        case ExpressionOperator::Greater: return Result<Value>::Success(Value(*left > *right));
        case ExpressionOperator::GreaterEqual:
            return Result<Value>::Success(Value(*left >= *right));
        default: return TypeError(op, "compatible operands");
    }
}

struct Arity {
    std::size_t fewest;
    std::size_t most;
};

Arity FunctionArity(const std::string_view name) {
    if (name == "random") return {2, 2};
    if (name == "min" || name == "max") return {2, 16};
    // Lists and tables (Story [var x=[]], [var x={}]).
    if (name == "has" || name == "item" || name == "listAdd" || name == "listRemove" ||
        name == "tableRemove")
        return {2, 2};
    if (name == "get") return {2, 3};
    if (name == "tablePut" || name == "tableAdd") return {3, 3};
    return {1, 1};  // chance, abs, floor, ceil, round, count, keys, pick, listClear, tableClear
}

// The most items a Story list or table holds; more is an error, not a stall.
constexpr std::size_t kMaxCollectionItems = 10'000;

// A list item or table value: text or a number.
bool CollectionValue(const Value& value) {
    return value.TryGet<std::string>() || value.TryGet<std::int64_t>() || value.TryGet<double>();
}

bool SameItem(const Value& left, const Value& right) {
    const auto leftNumber = NumberValue(left);
    const auto rightNumber = NumberValue(right);
    if (leftNumber && rightNumber) return *leftNumber == *rightNumber;
    return left == right;
}

// Text a table key is written as: text as it is, a whole number as digits.
std::optional<std::string> KeyText(const Value& value) {
    if (const auto* text = value.TryGet<std::string>()) return *text;
    if (const auto* integer = value.TryGet<std::int64_t>()) return std::to_string(*integer);
    return std::nullopt;
}

// A call's argument values. A variable argument is read where it is stored,
// not copied: count(L) and item(L, i) in a [for] over a long list would
// otherwise copy the whole list on every pass.
struct EvaluatedOperand {
    const Value* borrowed = nullptr;
    Value owned;
    [[nodiscard]] const Value& Get() const { return borrowed ? *borrowed : owned; }
};

class Arguments {
public:
    explicit Arguments(const std::vector<EvaluatedOperand>& values) : m_values(values) {}
    [[nodiscard]] const Value& operator[](const std::size_t index) const { return m_values[index].Get(); }
    [[nodiscard]] std::size_t size() const { return m_values.size(); }

private:
    const std::vector<EvaluatedOperand>& m_values;
};

Result<Value> CollectionCall(const std::string& function, const Arguments& arguments,
                             const ExpressionFunctions* functions);

std::string ArityText(const std::size_t fewest, const std::size_t most) {
    if (fewest == most) return std::to_string(fewest) + (fewest == 1 ? " value" : " values");
    return std::to_string(fewest) + " or more values";
}

Result<Value> FunctionError(const std::string& function, const std::string& problem) {
    return Result<Value>::Failure(ExpressionError("PXEXPR7222", function + "(): " + problem));
}

// A whole double as an integer, when it fits.
std::optional<std::int64_t> WholeInteger(const double value) {
    if (!std::isfinite(value) || value < -9.2233720368547758e18 || value >= 9.2233720368547758e18)
        return std::nullopt;
    return static_cast<std::int64_t>(value);
}

Result<Value> EvaluateCall(const std::string& function, const Arguments& arguments,
                           const ExpressionFunctions* functions) {
    if (function == "count" || function == "has" || function == "item" || function == "get" || function == "keys" ||
        function == "pick" || function.starts_with("list") || function.starts_with("table"))
        return CollectionCall(function, arguments, functions);
    if (function == "random") {
        const auto* low = arguments[0].TryGet<std::int64_t>();
        const auto* high = arguments[1].TryGet<std::int64_t>();
        if (!low || !high) return FunctionError(function, "needs two whole numbers");
        if (*low > *high) return FunctionError(function, "the first value is larger than the second");
        if (!functions || !functions->nextRandom)
            return Result<Value>::Failure(ExpressionError("PXEXPR7224", "random() has no generator here"));
        // Uniform over [low, high]: reject the draws that would favour the
        // low end, so every value is equally likely.
        const std::uint64_t span = static_cast<std::uint64_t>(*high) - static_cast<std::uint64_t>(*low) + 1;
        std::uint64_t bits = functions->nextRandom();
        if (span != 0) {
            const std::uint64_t threshold = (0 - span) % span;
            while (bits < threshold) bits = functions->nextRandom();
            bits %= span;
        }
        return Result<Value>::Success(
            Value(static_cast<std::int64_t>(static_cast<std::uint64_t>(*low) + bits)));
    }
    if (function == "chance") {
        const auto percent = NumberValue(arguments[0]);
        if (!percent) return FunctionError(function, "needs a percentage");
        if (!functions || !functions->nextRandom)
            return Result<Value>::Failure(ExpressionError("PXEXPR7224", "chance() has no generator here"));
        // Always one draw, so what follows does not depend on the percentage.
        const double unit = static_cast<double>(functions->nextRandom() >> 11) * 0x1.0p-53;
        return Result<Value>::Success(Value(unit * 100.0 < *percent));
    }
    if (function == "min" || function == "max") {
        bool integral = true;
        double best = 0.0;
        std::int64_t bestInteger = 0;
        for (std::size_t index = 0; index < arguments.size(); ++index)
            if (!NumberValue(arguments[index])) return FunctionError(function, "needs numbers");
            else integral = integral && arguments[index].TryGet<std::int64_t>();
        // Whole numbers compare as whole numbers: a double cannot hold every
        // 64-bit integer exactly.
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (integral) {
                const std::int64_t value = *arguments[index].TryGet<std::int64_t>();
                if (index == 0 || (function == "min" ? value < bestInteger : value > bestInteger))
                    bestInteger = value;
            } else {
                const double value = *NumberValue(arguments[index]);
                if (index == 0 || (function == "min" ? value < best : value > best)) best = value;
            }
        }
        return Result<Value>::Success(integral ? Value(bestInteger) : Value(best));
    }
    const auto number = NumberValue(arguments[0]);
    if (!number) return FunctionError(function, "needs a number");
    if (function == "abs") {
        if (const auto* integer = arguments[0].TryGet<std::int64_t>()) {
            if (*integer == (std::numeric_limits<std::int64_t>::min)())
                return FunctionError(function, "the value is too large");
            return Result<Value>::Success(Value(*integer < 0 ? -*integer : *integer));
        }
        return Result<Value>::Success(Value(std::fabs(*number)));
    }
    if (arguments[0].TryGet<std::int64_t>()) return Result<Value>::Success(arguments[0].Clone());
    // floor, ceil, round give a whole number; round takes halves away from 0.
    const double rounded = function == "floor" ? std::floor(*number)
                         : function == "ceil"  ? std::ceil(*number)
                                               : std::round(*number);
    const auto whole = WholeInteger(rounded);
    if (!whole) return FunctionError(function, "the value is too large");
    return Result<Value>::Success(Value(*whole));
}

Result<Expression> ParseExpression(const Value& value, const std::string& path, const int depth) {
    if (depth > 64) {
        return Result<Expression>::Failure(
            ExpressionError("PXEXPR7210", "Expression nesting exceeds 64 levels", path));
    }
    const ValueMap* object = value.AsObject();
    if (!object) {
        return Result<Expression>::Failure(
            ExpressionError("PXEXPR7211", "Expression must be an object", path));
    }
    const auto kindIt = object->find("kind");
    if (kindIt == object->end() || !kindIt->second.TryGet<std::string>()) {
        return Result<Expression>::Failure(
            ExpressionError("PXEXPR7212", "Expression kind is missing", path));
    }
    const std::string& kind = *kindIt->second.TryGet<std::string>();
    if (kind == "literal") {
        const auto found = object->find("value");
        return found == object->end()
                   ? Result<Expression>::Failure(
                         ExpressionError("PXEXPR7213", "Literal value is missing", path))
                   : Result<Expression>::Success(Expression::Literal(found->second.Clone()));
    }
    if (kind == "variable") {
        const auto found = object->find("name");
        if (found == object->end() || !found->second.TryGet<std::string>() ||
            found->second.TryGet<std::string>()->empty()) {
            return Result<Expression>::Failure(
                ExpressionError("PXEXPR7214", "Variable name is missing", path));
        }
        return Result<Expression>::Success(Expression::Variable(*found->second.TryGet<std::string>()));
    }
    if (kind == "call") {
        const auto name = object->find("name");
        const auto* function = name == object->end() ? nullptr : name->second.TryGet<std::string>();
        if (!function || !IsExpressionFunction(*function)) {
            return Result<Expression>::Failure(
                ExpressionError("PXEXPR7220", "Expression function is unknown", path));
        }
        const auto arguments = object->find("arguments");
        const ValueList* list = arguments == object->end() ? nullptr : arguments->second.AsArray();
        if (!list || list->size() > 16) {
            return Result<Expression>::Failure(
                ExpressionError("PXEXPR7221", "Function arguments must be a list of at most 16", path));
        }
        const auto [fewest, most] = FunctionArity(*function);
        if (list->size() < fewest || list->size() > most) {
            return Result<Expression>::Failure(ExpressionError(
                "PXEXPR7221", *function + "() takes " + ArityText(fewest, most), path));
        }
        std::vector<Expression> parsed;
        for (const Value& argument : *list) {
            auto child = ParseExpression(argument, path, depth + 1);
            if (!child) return child;
            parsed.push_back(child.TakeValue());
        }
        return Result<Expression>::Success(Expression::Call(*function, std::move(parsed)));
    }
    const auto opIt = object->find("op");
    if (opIt == object->end() || !opIt->second.TryGet<std::string>()) {
        return Result<Expression>::Failure(
            ExpressionError("PXEXPR7215", "Expression operator is missing", path));
    }
    const auto op = OperatorFromString(*opIt->second.TryGet<std::string>());
    if (!op) {
        return Result<Expression>::Failure(
            ExpressionError("PXEXPR7216", "Expression operator is unknown", path));
    }
    if (kind == "unary") {
        const auto operand = object->find("operand");
        if (operand == object->end()) {
            return Result<Expression>::Failure(
                ExpressionError("PXEXPR7217", "Unary operand is missing", path));
        }
        auto parsed = ParseExpression(operand->second, path, depth + 1);
        if (!parsed) return parsed;
        return Result<Expression>::Success(Expression::Unary(*op, parsed.TakeValue()));
    }
    if (kind == "binary") {
        const auto left = object->find("left");
        const auto right = object->find("right");
        if (left == object->end() || right == object->end()) {
            return Result<Expression>::Failure(
                ExpressionError("PXEXPR7218", "Binary operand is missing", path));
        }
        auto parsedLeft = ParseExpression(left->second, path, depth + 1);
        if (!parsedLeft) return parsedLeft;
        auto parsedRight = ParseExpression(right->second, path, depth + 1);
        if (!parsedRight) return parsedRight;
        return Result<Expression>::Success(
            Expression::Binary(*op, parsedLeft.TakeValue(), parsedRight.TakeValue()));
    }
    return Result<Expression>::Failure(
        ExpressionError("PXEXPR7219", "Expression kind is unknown", path));
}

}  // namespace

Expression Expression::Literal(Value value) {
    Expression result;
    result.literal = std::move(value);
    return result;
}

Expression Expression::Variable(std::string name) {
    Expression result;
    result.kind = ExpressionKind::Variable;
    result.variable = std::move(name);
    return result;
}

Expression Expression::Unary(const ExpressionOperator op, Expression operand) {
    Expression result;
    result.kind = ExpressionKind::Unary;
    result.op = op;
    result.left = std::make_shared<Expression>(std::move(operand));
    return result;
}

Expression Expression::Binary(const ExpressionOperator op, Expression lhs, Expression rhs) {
    Expression result;
    result.kind = ExpressionKind::Binary;
    result.op = op;
    result.left = std::make_shared<Expression>(std::move(lhs));
    result.right = std::make_shared<Expression>(std::move(rhs));
    return result;
}

Expression Expression::Call(std::string function, std::vector<Expression> arguments) {
    Expression result;
    result.kind = ExpressionKind::Call;
    result.variable = std::move(function);
    for (auto& argument : arguments)
        result.arguments.push_back(std::make_shared<Expression>(std::move(argument)));
    return result;
}

namespace {
Result<Value> CollectionCall(const std::string& function, const Arguments& arguments,
                             const ExpressionFunctions* functions) {
    const VariantArray* list = arguments[0].AsArray();
    const VariantObject* table = arguments[0].AsObject();
    if (function == "count") {
        if (list) return Result<Value>::Success(Value(static_cast<std::int64_t>(list->size())));
        if (table) return Result<Value>::Success(Value(static_cast<std::int64_t>(table->size())));
        return FunctionError(function, "needs a list or a table");
    }
    if (function == "has") {
        if (list)
            return Result<Value>::Success(Value(std::ranges::any_of(*list, [&](const Value& entry) {
                return SameItem(entry, arguments[1]);
            })));
        const auto key = KeyText(arguments[1]);
        if (table && key) return Result<Value>::Success(Value(table->contains(*key)));
        return FunctionError(function, "needs a list or a table, and an item or key");
    }
    if (function == "item") {
        // The n-th item, counting from 1, as people count.
        const auto* index = arguments[1].TryGet<std::int64_t>();
        if (!list || !index) return FunctionError(function, "needs a list and a whole number");
        if (*index < 1 || static_cast<std::uint64_t>(*index) > list->size())
            return FunctionError(function, "the list has " + std::to_string(list->size()) +
                                               " items, so there is no item " + std::to_string(*index));
        return Result<Value>::Success((*list)[static_cast<std::size_t>(*index - 1)].Clone());
    }
    if (function == "get") {
        // A table's value for a key; a key it does not have gives the
        // default (third value), else 0.
        const auto key = KeyText(arguments[1]);
        if (!table || !key) return FunctionError(function, "needs a table and a key");
        if (const auto found = table->find(*key); found != table->end())
            return Result<Value>::Success(found->second.Clone());
        return Result<Value>::Success(arguments.size() > 2 ? arguments[2].Clone() : Value(std::int64_t{0}));
    }
    if (function == "pick") {
        if (!list || list->empty()) return FunctionError(function, "needs a list with items");
        if (!functions || !functions->nextRandom)
            return Result<Value>::Failure(ExpressionError("PXEXPR7224", "pick() has no generator here"));
        const std::uint64_t span = list->size();
        std::uint64_t bits = functions->nextRandom();
        const std::uint64_t threshold = (0 - span) % span;
        while (bits < threshold) bits = functions->nextRandom();
        return Result<Value>::Success((*list)[static_cast<std::size_t>(bits % span)].Clone());
    }
    if (function == "keys") {
        // A table's names, in their (sorted) order, as a list.
        if (!table) return FunctionError(function, "needs a table");
        VariantArray names;
        for (const auto& [key, _] : *table) names.push_back(Value(key));
        return Result<Value>::Success(Value(std::move(names)));
    }
    if (function == "listClear") {
        if (!list) return FunctionError("list.clear", "needs a list");
        return Result<Value>::Success(Value(VariantArray{}));
    }
    if (function == "tableClear") {
        if (!table) return FunctionError("table.clear", "needs a table");
        return Result<Value>::Success(Value(VariantObject{}));
    }
    if (function == "listAdd" || function == "listRemove") {
        if (!list || !CollectionValue(arguments[1]))
            return FunctionError(function == "listAdd" ? "list.add" : "list.remove", "needs a list and text or a number");
        VariantArray next;
        next.reserve(list->size() + 1);
        bool removed = false;
        for (const Value& entry : *list) {
            // list.remove takes out the first equal item.
            if (function == "listRemove" && !removed && SameItem(entry, arguments[1])) {
                removed = true;
                continue;
            }
            next.push_back(entry.Clone());
        }
        if (function == "listAdd") {
            if (next.size() >= kMaxCollectionItems)
                return FunctionError("list.add", "a list holds at most " + std::to_string(kMaxCollectionItems) + " items");
            next.push_back(arguments[1].Clone());
        }
        return Result<Value>::Success(Value(std::move(next)));
    }
    if (function == "tablePut" || function == "tableAdd" || function == "tableRemove") {
        const char* name = function == "tablePut" ? "table.set" : function == "tableAdd" ? "table.add" : "table.remove";
        const auto key = KeyText(arguments[1]);
        if (!table || !key || key->empty()) return FunctionError(name, "needs a table and a key");
        VariantObject next;
        for (const auto& [entryKey, entryValue] : *table) next.emplace(entryKey, entryValue.Clone());
        if (function == "tableRemove") {
            next.erase(*key);
            return Result<Value>::Success(Value(std::move(next)));
        }
        if (!next.contains(*key) && next.size() >= kMaxCollectionItems)
            return FunctionError(name, "a table holds at most " + std::to_string(kMaxCollectionItems) + " entries");
        if (function == "tablePut") {
            if (!CollectionValue(arguments[2])) return FunctionError(name, "a table value is text or a number");
            next.insert_or_assign(*key, arguments[2].Clone());
        } else {
            // A counter: adds to the number there (0 when the key is new).
            const auto found = next.find(*key);
            const auto* base = found == next.end() ? nullptr : found->second.TryGet<std::int64_t>();
            const auto* amount = arguments[2].TryGet<std::int64_t>();
            if (!amount || (found != next.end() && !base))
                return FunctionError(name, "adds a whole number to a whole number");
            const auto sum = CheckedInteger(ExpressionOperator::Add, base ? *base : 0, *amount);
            if (!sum) return IntegerOverflow();
            next.insert_or_assign(*key, Value(*sum));
        }
        return Result<Value>::Success(Value(std::move(next)));
    }
    return FunctionError(function, "is not a function");
}
}  // namespace

bool IsExpressionFunction(const std::string_view name) {
    for (const std::string_view known : {"random", "chance", "min", "max", "abs", "floor", "ceil", "round",
                                         "count", "has", "item", "get", "keys", "pick", "listAdd", "listRemove",
                                         "listClear", "tablePut", "tableAdd", "tableRemove", "tableClear"})
        if (name == known) return true;
    return false;
}

namespace {
// Evaluates `expression` into `out`; a variable is borrowed, not copied.
Result<Value> EvaluateOperand(const Expression& expression, const VariableResolver& variables,
                              const ExpressionFunctions* functions, EvaluatedOperand& out) {
    if (expression.kind == ExpressionKind::Variable) {
        if (const Value* value = variables(expression.variable)) {
            out.borrowed = value;
            return Result<Value>::Success(Value{});
        }
        return Result<Value>::Failure(ExpressionError(
            "PXEXPR7203", "Unknown variable '" + expression.variable + "'"));
    }
    auto value = EvaluateExpression(expression, variables, functions);
    if (!value) return value;
    out.borrowed = nullptr;
    out.owned = value.TakeValue();
    return Result<Value>::Success(Value{});
}
}  // namespace

Result<Value> EvaluateExpression(const Expression& expression, const VariableResolver& variables,
                                 const ExpressionFunctions* functions) {
    if (expression.kind == ExpressionKind::Literal) {
        return Result<Value>::Success(expression.literal.Clone());
    }
    if (expression.kind == ExpressionKind::Variable) {
        if (const Value* value = variables(expression.variable)) {
            return Result<Value>::Success(value->Clone());
        }
        return Result<Value>::Failure(ExpressionError(
            "PXEXPR7203", "Unknown variable '" + expression.variable + "'"));
    }
    if (expression.kind == ExpressionKind::Call) {
        // Arguments left to right, then the call: draws happen in that order.
        std::vector<EvaluatedOperand> values(expression.arguments.size());
        for (std::size_t index = 0; index < expression.arguments.size(); ++index) {
            const auto& argument = expression.arguments[index];
            if (!argument) {
                return Result<Value>::Failure(
                    ExpressionError("PXEXPR7206", "Expression is missing a function argument"));
            }
            if (auto evaluated = EvaluateOperand(*argument, variables, functions, values[index]); !evaluated)
                return evaluated;
        }
        const auto [fewest, most] = FunctionArity(expression.variable);
        if (!IsExpressionFunction(expression.variable) || values.size() < fewest || values.size() > most)
            return Result<Value>::Failure(ExpressionError(
                "PXEXPR7220", "Expression function call is invalid: " + expression.variable));
        return EvaluateCall(expression.variable, Arguments(values), functions);
    }
    if (!expression.left) {
        return Result<Value>::Failure(
            ExpressionError("PXEXPR7204", "Expression is missing its left operand"));
    }
    EvaluatedOperand left;
    if (auto evaluated = EvaluateOperand(*expression.left, variables, functions, left); !evaluated)
        return evaluated;
    if (expression.kind == ExpressionKind::Unary) {
        if (expression.op == ExpressionOperator::Not) {
            const auto* value = left.Get().TryGet<bool>();
            return value ? Result<Value>::Success(Value(!*value))
                         : TypeError(expression.op, "a boolean operand");
        }
        if (expression.op == ExpressionOperator::Negate) {
            if (const auto* value = left.Get().TryGet<std::int64_t>()) {
                if (*value == (std::numeric_limits<std::int64_t>::min)()) {
                    return Result<Value>::Failure(
                        ExpressionError("PXEXPR7205", "Integer negation overflow"));
                }
                return Result<Value>::Success(Value(-*value));
            }
            if (const auto* value = left.Get().TryGet<double>()) {
                return Result<Value>::Success(Value(-*value));
            }
        }
        return TypeError(expression.op, "a numeric operand");
    }

    if (expression.op == ExpressionOperator::And || expression.op == ExpressionOperator::Or) {
        const auto* leftBoolean = left.Get().TryGet<bool>();
        if (!leftBoolean) return TypeError(expression.op, "boolean operands");
        if (expression.op == ExpressionOperator::And && !*leftBoolean) {
            return Result<Value>::Success(Value(false));
        }
        if (expression.op == ExpressionOperator::Or && *leftBoolean) {
            return Result<Value>::Success(Value(true));
        }
    }
    if (!expression.right) {
        return Result<Value>::Failure(
            ExpressionError("PXEXPR7206", "Expression is missing its right operand"));
    }
    EvaluatedOperand right;
    if (auto evaluated = EvaluateOperand(*expression.right, variables, functions, right); !evaluated)
        return evaluated;
    if (expression.op == ExpressionOperator::And || expression.op == ExpressionOperator::Or) {
        const auto* rightBoolean = right.Get().TryGet<bool>();
        return rightBoolean ? Result<Value>::Success(Value(*rightBoolean))
                            : TypeError(expression.op, "boolean operands");
    }
    return EvaluateBinary(expression.op, left.Get(), right.Get());
}

Value ExpressionToValue(const Expression& expression) {
    ValueMap object;
    if (expression.kind == ExpressionKind::Literal) {
        object["kind"] = "literal";
        object["value"] = expression.literal.Clone();
    } else if (expression.kind == ExpressionKind::Variable) {
        object["kind"] = "variable";
        object["name"] = expression.variable;
    } else if (expression.kind == ExpressionKind::Call) {
        object["kind"] = "call";
        object["name"] = expression.variable;
        ValueList arguments;
        for (const auto& argument : expression.arguments)
            arguments.push_back(argument ? ExpressionToValue(*argument) : Value{});
        object["arguments"] = Value(std::move(arguments));
    } else if (expression.kind == ExpressionKind::Unary) {
        object["kind"] = "unary";
        object["op"] = ToString(expression.op);
        object["operand"] = expression.left ? ExpressionToValue(*expression.left) : Value{};
    } else {
        object["kind"] = "binary";
        object["op"] = ToString(expression.op);
        object["left"] = expression.left ? ExpressionToValue(*expression.left) : Value{};
        object["right"] = expression.right ? ExpressionToValue(*expression.right) : Value{};
    }
    return Value(std::move(object));
}

Result<Expression> ExpressionFromValue(const Value& value, const std::string& sourcePath) {
    return ParseExpression(value, sourcePath, 0);
}

const char* ToString(const ExpressionOperator op) {
    switch (op) {
        case ExpressionOperator::Not: return "not";
        case ExpressionOperator::Negate: return "negate";
        case ExpressionOperator::Add: return "add";
        case ExpressionOperator::Subtract: return "subtract";
        case ExpressionOperator::Multiply: return "multiply";
        case ExpressionOperator::Divide: return "divide";
        case ExpressionOperator::Modulo: return "modulo";
        case ExpressionOperator::Equal: return "equal";
        case ExpressionOperator::NotEqual: return "not-equal";
        case ExpressionOperator::Less: return "less";
        case ExpressionOperator::LessEqual: return "less-equal";
        case ExpressionOperator::Greater: return "greater";
        case ExpressionOperator::GreaterEqual: return "greater-equal";
        case ExpressionOperator::And: return "and";
        case ExpressionOperator::Or: return "or";
    }
    return "unknown";
}

}  // namespace px::vn
