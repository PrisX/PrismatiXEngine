#include "Engine/VN/Runtime/StoryText.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/VN/Commands/Command.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <utility>
#include <vector>

namespace px::vn {
namespace {

void Report(const StoryTextReport& report, diag::Diagnostic diagnostic) {
    if (report) report(std::move(diagnostic));
    else diag::Emit(std::move(diagnostic));
}

std::optional<Value> Calculate(const Variant& encoded, const VariableStore& variables,
                               const ExpressionFunctions* functions, const std::string& sourcePath,
                               const StoryTextReport& report) {
    auto expression = ExpressionFromValue(encoded, sourcePath);
    if (!expression) {
        for (auto diagnostic : expression.Diagnostics()) Report(report, std::move(diagnostic));
        return std::nullopt;
    }
    auto result = variables.Evaluate(expression.Value(), functions);
    if (!result) {
        for (auto diagnostic : result.Diagnostics()) Report(report, std::move(diagnostic));
        return std::nullopt;
    }
    return result.TakeValue();
}

}  // namespace

std::string ResolveInlineConditions(const std::string_view text, const Variant* conditions,
                                    const VariableStore& variables, const ExpressionFunctions* functions,
                                    const std::string& sourcePath, const StoryTextReport& report) {
    if (text.find("[if=") == std::string_view::npos) return std::string(text);
    const VariantArray* list = conditions ? conditions->AsArray() : nullptr;
    struct Open { bool condition = false; bool otherwise = false; };
    std::vector<Open> open;
    const auto shown = [&open] {
        return std::ranges::all_of(open, [](const Open& entry) { return entry.condition != entry.otherwise; });
    };
    std::string out;
    out.reserve(text.size());
    for (std::size_t index = 0; index < text.size();) {
        const std::string_view rest = text.substr(index);
        // `[[` is a bracket shown as text (the layout turns it into `[`):
        // `[[if=0]` is the words "[if=0]", not a condition.
        if (rest.starts_with("[[")) {
            if (shown()) out += "[[";
            index += 2;
            continue;
        }
        if (rest.starts_with("[if=")) {
            const std::size_t close = rest.find(']');
            std::size_t number = 0;
            const auto parsed = std::from_chars(rest.data() + 4, rest.data() + (close == std::string_view::npos ? 4 : close), number);
            if (close != std::string_view::npos && parsed.ec == std::errc{} && parsed.ptr == rest.data() + close) {
                bool value = false;
                if (list && number < list->size())
                    if (const auto result = Calculate((*list)[number], variables, functions, sourcePath, report))
                        if (const bool* boolean = result->TryGet<bool>()) value = *boolean;
                open.push_back({value, false});
                index += close + 1;
                continue;
            }
        }
        if (!open.empty() && rest.starts_with("[else]")) { open.back().otherwise = true; index += 6; continue; }
        if (!open.empty() && rest.starts_with("[/if]")) { open.pop_back(); index += 5; continue; }
        if (shown()) out += text[index];
        ++index;
    }
    return out;
}

std::string ShowStoryText(const std::string_view text, const Command& command, const VariableStore& variables,
                          const ExpressionFunctions* functions, const std::string& sourcePath,
                          const StoryTextReport& report, bool* missing) {
    const std::string resolved =
        ResolveInlineConditions(text, command.FindTyped("conditions"), variables, functions, sourcePath, report);
    const Variant* interpolations = command.FindTyped("interpolations");
    const VariantArray* list = interpolations ? interpolations->AsArray() : nullptr;
    if (!list) return variables.Substitute(resolved, {}, missing);
    return variables.Substitute(resolved, [&](const std::size_t index) -> std::optional<Value> {
        if (index >= list->size()) return std::nullopt;
        return Calculate((*list)[index], variables, functions, sourcePath, report);
    }, missing);
}

}  // namespace px::vn
