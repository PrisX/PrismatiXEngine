#include "Engine/VN/Runtime/VM.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/StoryText.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <optional>
#include <random>
#include <unordered_map>
#include <string>
#include <string_view>
#include <utility>

// Story variables and expressions: [set], [add], conditions and the Story's
// random generator.

namespace px::vn {

namespace {
using K = OperandKey;

// What a [set x = ...] result becomes in a variable of `type` (empty: as it
// is). An integer variable takes a whole number, also a whole fraction such
// as 4.0; any other fraction is refused rather than silently cut.
std::optional<Value> AssignableValue(Value value, const std::string& type, std::string& problem) {
    const auto* integer = value.TryGet<std::int64_t>();
    const auto* number = value.TryGet<double>();
    if (type.empty()) {
        if (value.Type() == VariantType::Null) {
            problem = "the expression gave no value";
            return std::nullopt;
        }
        return value;
    }
    if (type == "integer") {
        if (integer) return value;
        if (number && std::isfinite(*number) && std::trunc(*number) == *number &&
            *number >= -9.2233720368547758e18 && *number < 9.2233720368547758e18)
            return Value(static_cast<std::int64_t>(*number));
        problem = number ? "an integer variable cannot hold " + std::to_string(*number) +
                               "; use round(), floor() or ceil()"
                         : "an integer variable needs a number";
        return std::nullopt;
    }
    if (type == "number") {
        if (integer) return Value(static_cast<double>(*integer));
        if (number) return value;
        problem = "a number variable needs a number";
        return std::nullopt;
    }
    if ((type == "boolean" && value.TryGet<bool>()) ||
        (type == "string" && value.TryGet<std::string>()) ||
        (type == "list" && value.AsArray()) || (type == "table" && value.AsObject()))
        return value;
    problem = "a " + type + " variable cannot hold this value";
    return std::nullopt;
}

}  // namespace

std::optional<std::uint64_t> RandomSeedSetting() {
    // PRISMATIX_RANDOM_SEED (`prismatix run --random-seed`, QA runs, Preview
    // hosts): every new session draws the same numbers.
#if defined(_MSC_VER)
    char* buffer = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&buffer, &length, "PRISMATIX_RANDOM_SEED") != 0 || !buffer) return std::nullopt;
    const std::string text(buffer);
    std::free(buffer);
#else
    const char* found = std::getenv("PRISMATIX_RANDOM_SEED");
    const std::string text = found ? found : "";
#endif
    if (text.empty()) return std::nullopt;
    std::uint64_t value = 0;
    const std::string_view view(text);
    if (std::from_chars(view.data(), view.data() + view.size(), value).ptr != view.data() + view.size())
        return std::nullopt;
    return value;
}

std::uint64_t VM::SystemSeed() {
    if (const auto seed = RandomSeedSetting()) return *seed;
    std::random_device device;
    return (static_cast<std::uint64_t>(device()) << 32) ^ device() ^
           static_cast<std::uint64_t>(
               std::chrono::steady_clock::now().time_since_epoch().count());
}

std::uint64_t VM::NextRandom() {
    m_randomUsed = true;
    std::uint64_t value = (m_randomState += 0x9e3779b97f4a7c15ULL);
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

void VM::ExecuteVar(const Command& cmd, const Operands& ops) {
    const std::string& name = ops.Text(K::name);
    const Operand* scopeOperand = ops.Find(K::scope);
    const Variant* typedScope = cmd.FindTyped("scope");
    // [local x=0]: a variable of the running subroutine.
    const bool local = typedScope && typedScope->TryGet<std::string>() &&
                       *typedScope->TryGet<std::string>() == "local";
    const VariableScope scope = local ? VariableScope::Local
                                : scopeOperand && scopeOperand->Is(operand::kProfile)
                                    ? VariableScope::Profile
                                    : VariableScope::Session;
    if (const Operand* calculated = ops.Find(K::expression);
        calculated && calculated->Is(operand::kInTyped)) {
        // [list.add x item] is listAdd(x, item) assigned to x: append in
        // place rather than copy the list each time (10,000 adds took 2.3 s).
        // The item is evaluated exactly once, so a pick() or random() in it
        // draws once whichever path stores it.
        std::optional<Expression> evaluatedOnce;
        if (const Expression* compiled = ops.ExpressionOf(K::expression);
            compiled && compiled->kind == ExpressionKind::Call && compiled->variable == "listAdd" &&
            compiled->arguments.size() == 2 && compiled->arguments[0] &&
            compiled->arguments[0]->kind == ExpressionKind::Variable &&
            compiled->arguments[0]->variable == name && compiled->arguments[1]) {
            auto item = m_vars.Evaluate(*compiled->arguments[1], ExpressionContext());
            if (item) {
                Value value = item.TakeValue();
                if ((value.TryGet<std::string>() || value.TryGet<std::int64_t>() ||
                     value.TryGet<double>()) &&
                    m_vars.AppendToList(name, std::move(value), 10'000))
                    return;
                // Not a list, a full one or an item a list cannot hold: the
                // general path below reports it, with the item as evaluated.
                evaluatedOnce = Expression::Call(
                    "listAdd", {Expression::Variable(name), Expression::Literal(std::move(value))});
            } else {
                const std::string problem = item.Diagnostics().empty()
                                                ? "the expression is invalid"
                                                : item.Diagnostics().front().message;
                diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                            .code = "PXVM7603",
                                            .category = "VN.Runtime",
                                            .message = "[set] left " + name + " unchanged: " + problem};
                ApplyDiagnosticSource(diagnostic, cmd);
                diag::Emit(std::move(diagnostic));
                return;
            }
        }
        // Story [set x = a + b]. A failure (division by zero, a value the
        // variable cannot hold) leaves the variable as it was.
        auto result = [&]() -> Result<Value> {
            if (evaluatedOnce) return m_vars.Evaluate(*evaluatedOnce, ExpressionContext());
            if (const Expression* compiled = ops.ExpressionOf(K::expression))
                return m_vars.Evaluate(*compiled, ExpressionContext());
            // It did not parse when linked: parse again for the diagnostics.
            auto parsed = ExpressionFromValue(*cmd.FindTyped("expression"), m_scriptPath);
            if (!parsed) return Result<Value>::Failure(parsed.Diagnostics());
            return m_vars.Evaluate(parsed.Value(), ExpressionContext());
        }();
        std::optional<Value> stored;
        std::string problem;
        if (!result) {
            problem = result.Diagnostics().empty() ? "the expression is invalid"
                                                   : result.Diagnostics().front().message;
        } else {
            stored = AssignableValue(result.TakeValue(), ops.Text(K::type), problem);
        }
        if (!stored) {
            diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                        .code = "PXVM7603",
                                        .category = "VN.Runtime",
                                        .message = "[set] left " + name + " unchanged: " + problem};
            ApplyDiagnosticSource(diagnostic, cmd);
            diag::Emit(std::move(diagnostic));
            return;
        }
        m_vars.SetValue(name, std::move(*stored), scope);
        return;
    }
    if (const Operand* add = ops.Find(K::add); add && add->Is(operand::kDelta)) {
        m_vars.Add(name, add->side, scope);
    } else if (const Variant* value = ops.ValueOf(K::value)) {
        m_vars.SetValue(name, value->Clone(), scope);
    }
}

void VM::SetGameCatalog(const GameCatalog& catalog) {
    m_catalog = catalog;
    std::unordered_map<std::string, VariableStore::Range> clamps;
    for (const auto& variable : m_catalog.Variables())
        if (variable.clamp) clamps.emplace(variable.name, VariableStore::Range{variable.minimum, variable.maximum});
    m_vars.SetClampRanges(std::move(clamps));
    m_voiceDirs.clear();
    for (const auto& character : m_catalog.Characters()) {
        if (character.voiceDirectory.empty()) continue;
        if (!character.id.empty()) m_voiceDirs[character.id] = character.voiceDirectory;
        if (!character.name.empty()) m_voiceDirs[character.name] = character.voiceDirectory;
    }
}

std::string VM::ShowText(const std::string_view text, const Command& cmd) const {
    return ShowStoryText(text, cmd, m_vars, ExpressionContext(), m_scriptPath,
                         [this, &cmd](diag::Diagnostic diagnostic) {
                             ApplyDiagnosticSource(diagnostic, cmd);
                             diag::Emit(std::move(diagnostic));
                         });
}

void VM::Assign(const VariantObject& assignment, const Command& cmd) {
    const auto text = [&assignment](const char* key) -> std::string {
        const auto found = assignment.find(key);
        const auto* value = found == assignment.end() ? nullptr : found->second.TryGet<std::string>();
        return value ? *value : std::string{};
    };
    const std::string name = text("name");
    if (name.empty()) return;
    // "local": a parameter or [local] of the running subroutine (a [set] under
    // a choice option inside it, a [call ... -> r] made from it).
    const std::string scopeName = text("scope");
    const VariableScope scope = scopeName == "profile" ? VariableScope::Profile
                                : scopeName == "local" ? VariableScope::Local
                                                       : VariableScope::Session;
    std::string problem;
    std::optional<Value> stored;
    if (const auto expression = assignment.find("expression"); expression != assignment.end()) {
        auto parsed = ExpressionFromValue(expression->second, m_scriptPath);
        auto result = parsed ? m_vars.Evaluate(parsed.Value(), ExpressionContext())
                             : Result<Value>::Failure(parsed.Diagnostics());
        if (!result) problem = result.Diagnostics().empty() ? "the expression is invalid"
                                                            : result.Diagnostics().front().message;
        else stored = AssignableValue(result.TakeValue(), text("type"), problem);
    } else if (const auto add = assignment.find("add"); add != assignment.end()) {
        const auto* integer = add->second.TryGet<std::int64_t>();
        m_vars.Add(name, integer ? static_cast<int>(*integer) : 0, scope);
        return;
    } else if (const auto value = assignment.find("value"); value != assignment.end()) {
        stored = value->second.Clone();
    }
    if (!stored) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                    .code = "PXVM7603",
                                    .category = "VN.Runtime",
                                    .message = "[set] left " + name + " unchanged: " + problem};
        ApplyDiagnosticSource(diagnostic, cmd);
        diag::Emit(std::move(diagnostic));
        return;
    }
    m_vars.SetValue(name, std::move(*stored), scope);
}

void VM::ApplyLabelParameters(const Command& label) {
    // A subroutine's parameters (Story `*name x=1 y=""`): the ones the
    // [call] left out take their defaults, in the innermost call only.
    const Variant* parameters = label.FindTyped("params");
    const auto* entries = parameters ? parameters->AsArray() : nullptr;
    if (!entries || m_vars.LocalFrames().empty()) return;
    for (const Variant& entry : *entries) {
        const auto* fields = entry.AsObject();
        const auto name = fields ? fields->find("name") : VariantObject::const_iterator{};
        const auto value = fields ? fields->find("value") : VariantObject::const_iterator{};
        if (!fields || name == fields->end() || value == fields->end()) continue;
        const auto* text = name->second.TryGet<std::string>();
        if (!text || m_vars.LocalFrames().back().contains(*text)) continue;
        m_vars.SetValue(*text, value->second.Clone(), VariableScope::Local);
    }
}

bool VM::EvaluateCondition(const Command& cmd, const Operands& ops) const {
    const Operand* expression = ops.Find(K::expression);
    if (!expression || !expression->Is(operand::kInTyped)) return false;
    if (const Expression* compiled = ops.ExpressionOf(K::expression))
        return EvaluateCompiled(*compiled, cmd);
    // It did not parse when linked: parse again for the diagnostics.
    return EvaluateExpression(*cmd.FindTyped("expression"), cmd);
}

bool VM::EvaluateExpression(const Variant& encoded, const Command& cmd) const {
    const auto expression = ExpressionFromValue(encoded, m_scriptPath);
    if (!expression) {
        for (const auto& diagnostic : expression.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    return EvaluateCompiled(expression.Value(), cmd);
}

bool VM::EvaluateCompiled(const Expression& expression, const Command& cmd) const {
    const auto result = m_vars.Evaluate(expression, ExpressionContext());
    if (!result) {
        for (const auto& diagnostic : result.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    if (const bool* boolean = result.Value().TryGet<bool>()) return *boolean;
    diag::Diagnostic diagnostic{.severity=diag::Severity::Error,.code="PXVM7601",
                                .category="VN.Runtime",
                                .message="If expression did not evaluate to bool"};
    ApplyDiagnosticSource(diagnostic, cmd);
    diag::Emit(std::move(diagnostic));return false;
}

}  // namespace px::vn
