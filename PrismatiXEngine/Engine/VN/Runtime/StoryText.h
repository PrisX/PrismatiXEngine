#pragma once

#include "Engine/Core/Variant.h"
#include "Engine/VN/Expression/Expression.h"

#include <functional>
#include <string>
#include <string_view>

namespace px::diag {
struct Diagnostic;
}

namespace px::vn {

struct Command;
class VariableStore;

// Where an expression that fails while text is shown is reported; empty:
// diag::Emit as it is.
using StoryTextReport = std::function<void(diag::Diagnostic)>;

// Story `[if x]...[else]...[/if]` in a line or an option, compiled to
// `[if=N]` with the expressions in `conditions` (a list): the fragments shown
// for the current variables. `[[` is a bracket shown as text and never opens
// a condition.
[[nodiscard]] std::string ResolveInlineConditions(std::string_view text, const Variant* conditions,
                                                  const VariableStore& variables,
                                                  const ExpressionFunctions* functions,
                                                  const std::string& sourcePath = {},
                                                  const StoryTextReport& report = {});

// The one way Story text is shown, for a line, a choice option and a
// language switch alike: `text` is the line's text already in the player's
// language (its translation when there is one); then the inline conditions
// `command` carries (`conditions`) are resolved; then `{name}` and `{=N}`
// (`command`'s `interpolations`) are filled in. `missing`, when given, is set
// when a `{name}` or `{=N}` had no value (it stays as written).
[[nodiscard]] std::string ShowStoryText(std::string_view text, const Command& command,
                                        const VariableStore& variables,
                                        const ExpressionFunctions* functions,
                                        const std::string& sourcePath = {},
                                        const StoryTextReport& report = {},
                                        bool* missing = nullptr);

}  // namespace px::vn
