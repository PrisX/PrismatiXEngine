#include "Engine/Session/RuntimeIrAdapter.h"

#include "Engine/Core/NumberParsing.h"
#include "Engine/SDK/RuntimeIrView.h"

#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Expression/Expression.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <string_view>
#include <type_traits>
#include <unordered_map>

namespace px {
namespace {

using Operation = sdk::RuntimeIrOperation;
using ViewOperation = sdk::RuntimeIrViewOperation;

std::string_view Argument(const Operation& operation, const std::string_view name) {
    const auto found = operation.arguments.find(std::string(name));
    return found == operation.arguments.end() ? std::string_view{} : std::string_view(found->second);
}
std::string_view Argument(const ViewOperation& operation, const std::string_view name) {
    const auto found = operation.arguments.find(name);
    return found == operation.arguments.end() ? std::string_view{} : found->second;
}

// An argument value for a command. From a document the caller gave up
// (CompileRuntimeIr(RuntimeIrDocument&&)) the string is moved out instead
// of copied; the operation keeps an empty value.
std::string Take(const Operation& operation, const std::string_view name) {
    return std::string(Argument(operation, name));
}
std::string Take(Operation& operation, const std::string_view name) {
    const auto found = operation.arguments.find(std::string(name));
    return found == operation.arguments.end() ? std::string{} : std::move(found->second);
}
std::string Take(const ViewOperation& operation, const std::string_view name) {
    return std::string(Argument(operation, name));
}

nlohmann::json ParseJson(const std::string_view text) {
    return nlohmann::json::parse(text.begin(), text.end(), nullptr, false);
}

void AddArgument(vn::Command& command, std::string key, std::string value) {
    if (!value.empty()) command.args.push_back({std::move(key), std::move(value)});
}

std::optional<Variant> UntypedJsonValue(const nlohmann::json& value, int depth = 0) {
    if (depth > 32) return std::nullopt;
    if (value.is_null()) return Variant{};
    if (value.is_boolean()) return Variant(value.get<bool>());
    if (value.is_number_integer()) return Variant(value.get<std::int64_t>());
    if (value.is_number()) return Variant(value.get<double>());
    if (value.is_string()) return Variant(value.get<std::string>());
    if (value.is_array()) {
        VariantArray result;
        for (const auto& item : value) {
            auto converted = UntypedJsonValue(item, depth + 1);
            if (!converted) return std::nullopt;
            result.push_back(std::move(*converted));
        }
        return Variant(std::move(result));
    }
    if (value.is_object()) {
        VariantObject result;
        for (auto item = value.begin(); item != value.end(); ++item) {
            auto converted = UntypedJsonValue(item.value(), depth + 1);
            if (!converted) return std::nullopt;
            result.emplace(item.key(), std::move(*converted));
        }
        return Variant(std::move(result));
    }
    return std::nullopt;
}

std::optional<Variant> TypedJsonValue(const nlohmann::json& value,
                                      const VariantType type) {
    if (type == VariantType::Null && value.is_null()) return Variant{};
    if (type == VariantType::Bool && value.is_boolean()) return Variant(value.get<bool>());
    if (type == VariantType::Integer && value.is_number_integer()) {
        return Variant(value.get<std::int64_t>());
    }
    if (type == VariantType::Number && value.is_number()) return Variant(value.get<double>());
    if (type == VariantType::String && value.is_string()) {
        return Variant(value.get<std::string>());
    }
    if (type == VariantType::Uuid && value.is_string()) {
        if (const auto parsed = Uuid::Parse(value.get<std::string>())) return Variant(*parsed);
        return std::nullopt;
    }
    if (type == VariantType::TokenRef && value.is_string()) {
        return Variant(TokenRefValue{value.get<std::string>()});
    }
    if (type == VariantType::Vec2) {
        if (value.is_array() && value.size() == 2 && value[0].is_number() &&
            value[1].is_number()) {
            return Variant(Vec2{value[0].get<float>(), value[1].get<float>()});
        }
        if (value.is_object() && value.contains("x") && value["x"].is_number() &&
            value.contains("y") && value["y"].is_number()) {
            return Variant(Vec2{value["x"].get<float>(), value["y"].get<float>()});
        }
        return std::nullopt;
    }
    if (type == VariantType::Rect && value.is_array() && value.size() == 4 &&
        std::ranges::all_of(value, [](const auto& item) { return item.is_number(); })) {
        return Variant(Rect{value[0].get<float>(), value[1].get<float>(),
                            value[2].get<float>(), value[3].get<float>()});
    }
    if (type == VariantType::Color && value.is_array() && value.size() == 4) {
        int channels[4]{};
        for (int index = 0; index < 4; ++index) {
            if (!value[index].is_number_integer()) return std::nullopt;
            channels[index] = value[index].get<int>();
            if (channels[index] < 0 || channels[index] > 255) return std::nullopt;
        }
        return Variant(Color{static_cast<std::uint8_t>(channels[0]),
                             static_cast<std::uint8_t>(channels[1]),
                             static_cast<std::uint8_t>(channels[2]),
                             static_cast<std::uint8_t>(channels[3])});
    }
    if (type == VariantType::ResourceRef) {
        if (value.is_string()) {
            const std::string path = value.get<std::string>();
            if (path.starts_with("asset:")) {
                if (const auto parsed = Uuid::Parse(path.substr(6))) {
                    return Variant(ResourceRefValue{*parsed, path});
                }
                return std::nullopt;
            }
            return Variant(ResourceRefValue{Uuid::FromName(path), path});
        }
        if (value.is_object()) {
            std::string idText;
            if (const auto id = value.find("id"); id != value.end() && id->is_string()) {
                idText = id->get<std::string>();
            } else if (const auto uuid = value.find("uuid");
                       uuid != value.end() && uuid->is_string()) {
                idText = uuid->get<std::string>();
            }
            std::string path;
            if (const auto found = value.find("path");
                found != value.end() && found->is_string()) {
                path = found->get<std::string>();
            }
            Uuid id;
            if (!idText.empty()) {
                const auto parsed = Uuid::Parse(idText);
                if (!parsed) return std::nullopt;
                id = *parsed;
            } else if (!path.empty()) {
                id = Uuid::FromName(path);
            } else {
                return std::nullopt;
            }
            return Variant(ResourceRefValue{id, std::move(path)});
        }
        return std::nullopt;
    }
    if (type == VariantType::Array && value.is_array()) return UntypedJsonValue(value);
    if (type == VariantType::Object && value.is_object()) return UntypedJsonValue(value);
    return std::nullopt;
}

void AddCommandValue(vn::Command& command, const std::string& name, Variant value) {
    if (const auto* text = value.TryGet<std::string>()) {
        command.args.push_back({name, *text});
    } else {
        command.typedArgs[name] = std::move(value);
    }
}

bool MapTypedCustomNode(vn::Command& command,
                        const vn::CommandDescriptor& descriptor,
                        const std::string_view payload,
                        const std::size_t operationIndex,
                        std::vector<std::string>& errors) {
    const nlohmann::json arguments = ParseJson(payload);
    if (arguments.is_discarded() || !arguments.is_object()) {
        errors.push_back("custom command '" + descriptor.id +
                         "' requires a JSON argument object at Runtime IR operation " +
                         std::to_string(operationIndex));
        return false;
    }
    std::unordered_map<std::string, const vn::CommandParameterDescriptor*> parameters;
    for (const auto& parameter : descriptor.parameters) {
        parameters.emplace(parameter.name, &parameter);
        const auto found = arguments.find(parameter.name);
        if (found == arguments.end()) {
            if (parameter.hasDefault) {
                AddCommandValue(command, parameter.name, parameter.defaultValue.Clone());
            }
            continue;
        }
        auto converted = TypedJsonValue(*found, parameter.type);
        if (!converted) {
            errors.push_back("custom command '" + descriptor.id + "' parameter '" +
                             parameter.name + "' has the wrong JSON type at Runtime IR operation " +
                             std::to_string(operationIndex));
            continue;
        }
        // A built-in reads numbers and switches as written text, as the
        // Story's own commands give them: a typed one would be passed over.
        if (vn::CommandRegistry::FindBuiltin(descriptor.id) && (found->is_number() || found->is_boolean()))
            command.args.push_back({parameter.name, found->dump()});
        else
            AddCommandValue(command, parameter.name, std::move(*converted));
    }
    for (auto field = arguments.begin(); field != arguments.end(); ++field) {
        if (parameters.contains(field.key())) continue;
        auto converted = UntypedJsonValue(field.value());
        if (!converted) {
            errors.push_back("custom command '" + descriptor.id + "' parameter '" +
                             field.key() + "' could not be converted at Runtime IR operation " +
                             std::to_string(operationIndex));
            continue;
        }
        AddCommandValue(command, field.key(), std::move(*converted));
    }
    return true;
}

std::string LabelTarget(const std::string_view name) {
    if (name.empty() || name.front() == '@') return std::string(name);
    return '@' + std::string(name);
}

std::string Trim(std::string_view value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) return {};
    const auto end = value.find_last_not_of(" \t\r\n");
    return std::string(value.substr(start, end - start + 1));
}

Variant ParseLiteral(const std::string_view text) {
    const std::string value = Trim(text);
    if (value == "true") return Variant(true);
    if (value == "false") return Variant(false);
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\''))) {
        return Variant(value.substr(1, value.size() - 2));
    }
    std::int64_t integer = 0;
    const auto integerResult =
        std::from_chars(value.data(), value.data() + value.size(), integer);
    if (integerResult.ec == std::errc{} && integerResult.ptr == value.data() + value.size()) {
        return Variant(integer);
    }
    double number = 0.0;
    if (ParseFiniteDouble(value, number)) {
        return Variant(number);
    }
    return Variant(value);
}

std::optional<Variant> ParseCatalogLiteral(const std::string_view text,
                                           const std::string_view type) {
    const std::string value = Trim(text);
    if (type == "boolean") {
        if (value == "true") return Variant(true);
        if (value == "false") return Variant(false);
        return std::nullopt;
    }
    if (type == "integer") {
        std::int64_t integer = 0;
        const auto parsed =
            std::from_chars(value.data(), value.data() + value.size(), integer);
        return parsed.ec == std::errc{} &&
                       parsed.ptr == value.data() + value.size()
                   ? std::optional<Variant>(Variant(integer))
                   : std::nullopt;
    }
    if (type == "number") {
        double number = 0.0;
        return ParseFiniteDouble(value, number)
                   ? std::optional<Variant>(Variant(number))
                   : std::nullopt;
    }
    if (type == "string") {
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            const auto decoded = nlohmann::json::parse(value, nullptr, false);
            if (decoded.is_discarded() || !decoded.is_string()) return std::nullopt;
            return Variant(decoded.get<std::string>());
        }
        if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'') {
            return Variant(value.substr(1, value.size() - 2));
        }
        return Variant(value);
    }
    return std::nullopt;
}

std::optional<vn::Expression> ParseSimpleExpression(const std::string& text) {
    struct Candidate {
        std::string_view token;
        vn::ExpressionOperator operation;
    };
    constexpr Candidate candidates[] = {
        {"==", vn::ExpressionOperator::Equal},
        {"!=", vn::ExpressionOperator::NotEqual},
        {">=", vn::ExpressionOperator::GreaterEqual},
        {"<=", vn::ExpressionOperator::LessEqual},
        {">", vn::ExpressionOperator::Greater},
        {"<", vn::ExpressionOperator::Less},
    };
    for (const auto& candidate : candidates) {
        const auto offset = text.find(candidate.token);
        if (offset == std::string::npos) continue;
        std::string variable = Trim(std::string_view(text).substr(0, offset));
        if (variable.starts_with('$')) variable.erase(0, 1);
        const std::string literal = Trim(
            std::string_view(text).substr(offset + candidate.token.size()));
        if (variable.empty() || literal.empty()) return std::nullopt;
        return vn::Expression::Binary(candidate.operation,
                                      vn::Expression::Variable(std::move(variable)),
                                      vn::Expression::Literal(ParseLiteral(literal)));
    }
    std::string variable = Trim(text);
    if (variable.starts_with('$')) variable.erase(0, 1);
    if (variable.empty()) return std::nullopt;
    return vn::Expression::Variable(std::move(variable));
}

std::optional<vn::Expression> ParseRuntimeExpression(const std::string_view text) {
    const std::string trimmed = Trim(text);
    if (trimmed.empty()) return std::nullopt;
    if (trimmed.front() != '{') return ParseSimpleExpression(trimmed);
    const nlohmann::json encoded = ParseJson(text);
    if (encoded.is_discarded() || !encoded.is_object()) return std::nullopt;
    auto value = UntypedJsonValue(encoded);
    if (!value) return std::nullopt;
    auto expression = vn::ExpressionFromValue(*value);
    return expression ? std::optional<vn::Expression>(expression.TakeValue())
                      : std::nullopt;
}

// A line's or an option's text expressions: `conditions` (Story inline
// [if x], read as [if=N]) and `interpolations` (Story {=N}), each a JSON list
// of at most 1024 encoded expressions. False when one is malformed.
template <typename AnyOperation>
bool TextExpressions(const AnyOperation& operation, vn::Command& command) {
    for (const char* name : {"conditions", "interpolations"}) {
        const std::string_view text = Argument(operation, name);
        if (text.empty()) continue;
        const nlohmann::json list = ParseJson(text);
        if (!list.is_array() || list.size() > 1024) return false;
        VariantArray expressions;
        expressions.reserve(list.size());
        for (const auto& item : list) {
            const auto expression = ParseRuntimeExpression(item.dump());
            if (!expression) return false;
            expressions.push_back(vn::ExpressionToValue(*expression));
        }
        command.typedArgs[std::string(name)] = Variant(std::move(expressions));
    }
    return true;
}

std::string DurationMilliseconds(const std::string_view value) {
    std::string_view number = value;
    double scale = 1.0;
    if (number.ends_with("ms")) {
        number.remove_suffix(2);
    } else if (number.ends_with('s')) {
        number.remove_suffix(1);
        scale = 1000.0;
    }
    double parsed = 0.0;
    if (!ParseFiniteDouble(number, parsed) || parsed < 0.0) {
        return {};
    }
    return std::to_string(static_cast<std::uint64_t>(parsed * scale));
}

// A Story transition other than a command's own dissolve plays over the whole
// screen from the frame shown before the command: the adapter puts that
// screen_transition right after the command, without holding the Story.
bool ScreenTransitionStyle(const std::string_view style) {
    return !style.empty() && style != "dissolve" && style != "none" && style != "auto";
}

template <typename Op>
vn::Command ScreenTransitionCommand(const Op& operation, const vn::Command& at, const std::string_view style,
                                    const std::string_view fallbackDuration, const bool holdStory) {
    vn::Command command;
    command.type = "screen_transition";
    command.line = at.line;
    command.sourceId = at.sourceId;
    command.operationId = at.operationId;
    const std::string_view duration = Argument(operation, "duration");
    AddArgument(command, "time", DurationMilliseconds(duration.empty() ? fallbackDuration : duration));
    AddArgument(command, "style", std::string(style));
    for (const char* name : {"color", "pattern", "rule", "softness", "reverse"})
        AddArgument(command, name, std::string(Argument(operation, name)));
    AddArgument(command, "hold", DurationMilliseconds(Argument(operation, "hold")));
    if (!holdStory) AddArgument(command, "wait", "false");
    return command;
}

// transition= on a stage command: `none` is instant, `dissolve` (or nothing)
// the command's own fade over `duration`, anything else instant plus a
// screen transition (ScreenTransitionCommand).
template <typename Op>
void AddStageTransition(vn::Command& command, const Op& operation) {
    const std::string_view style = Argument(operation, "transition");
    if (style == "none" || ScreenTransitionStyle(style)) AddArgument(command, "transition", "false");
    else if (!Argument(operation, "duration").empty())
        AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "duration")));
}

// [bgm a then b] and [bgm.queue]: `queue` is a JSON list of resource
// references (asset tokens resolve like any other typed argument).
template <typename Op>
bool MusicQueue(const Op& operation, vn::Command& command) {
    const std::string_view text = Argument(operation, "queue");
    if (text.empty()) return true;
    const nlohmann::json queue = ParseJson(text);
    if (!queue.is_array() || queue.empty() || queue.size() > 64) return false;
    VariantArray tracks;
    for (const auto& track : queue) {
        if (!track.is_string() || track.get<std::string>().empty()) return false;
        tracks.push_back(Variant(track.get<std::string>()));
    }
    command.typedArgs["queue"] = Variant(std::move(tracks));
    return true;
}

struct ConditionBoundaries {
    std::size_t elseIndex = (std::numeric_limits<std::size_t>::max)();
    std::size_t endIndex = (std::numeric_limits<std::size_t>::max)();
};

template <typename Operations>
std::unordered_map<std::size_t, ConditionBoundaries> FindConditionBoundaries(
    const Operations& operations,
    std::unordered_map<std::size_t, std::size_t>& ownerByBoundary) {
    std::unordered_map<std::size_t, ConditionBoundaries> boundaries;
    std::vector<std::size_t> stack;
    for (std::size_t index = 0; index < operations.size(); ++index) {
        if (operations[index].kind == "condition") {
            stack.push_back(index);
        } else if (operations[index].kind == "else" && !stack.empty()) {
            boundaries[stack.back()].elseIndex = index;
            ownerByBoundary[index] = stack.back();
        } else if (operations[index].kind == "endCondition" && !stack.empty()) {
            boundaries[stack.back()].endIndex = index;
            ownerByBoundary[index] = stack.back();
            stack.pop_back();
        }
    }
    return boundaries;
}

vn::Command LabelCommand(const std::string_view name, const int line, const std::string_view sourceId = {},
                  const std::string_view operationId = {}) {
    vn::Command command;
    command.type = "label";
    command.line = line;
    command.sourceId = sourceId;
    command.operationId = operationId;
    command.args.push_back({"name", LabelTarget(name)});
    return command;
}

// Lets a consumed document's operation go once it is a command, keeping
// what later operations read of it (its Story Block and kind): the program
// then reuses the memory the document gives back instead of adding to it.
template <typename Item>
struct ReleaseOnceCompiled {
    Item& operation;
    ~ReleaseOnceCompiled() {
        if constexpr (!std::is_const_v<Item>) {
            std::string().swap(operation.text);
            std::string().swap(operation.operationId);
            std::remove_cvref_t<decltype(operation.arguments)>().swap(operation.arguments);
        }
    }
};

// One implementation for a borrowed document (copies its strings), a
// consumed one (moves them) and a view of a binary file (copies them once,
// from the file).
template <typename Document>
vn::Program CompileRuntimeIrImpl(Document& document, const vn::CommandRegistry& registry) {
    std::vector<vn::Command> commands;
    // Conditions add a label or two; one reservation covers a typical story.
    commands.reserve(document.operations.size() + document.operations.size() / 8 + 2);
    std::unordered_map<std::size_t, std::size_t> ownerByBoundary;
    const auto conditions = FindConditionBoundaries(document.operations, ownerByBoundary);
    std::vector<std::string> adapterErrors;
    bool fragmentBoundaryInserted = false;

    for (std::size_t index = 0; index < document.operations.size(); ++index) {
        auto& operation = document.operations[index];
        const ReleaseOnceCompiled<std::remove_reference_t<decltype(operation)>> release{operation};
        const int line = operation.sourceLine > 0
                             ? static_cast<int>(operation.sourceLine)
                             : static_cast<int>(index + 1);
        vn::Command command;
        command.line = line;
        command.sourceId = operation.sourceId;
        command.operationId = operation.operationId;
        command.args.reserve(operation.arguments.size() + 1);
        // A screen transition a stage command plays after itself.
        std::optional<vn::Command> following;

        if (operation.kind == "scene") {
            command.type = "chapter";
            AddArgument(command, "title", Take(operation, "title"));
        } else if (operation.kind == "fragment") {
            if (!fragmentBoundaryInserted) {
                vn::Command skipFragments;
                skipFragments.type = "jump";
                skipFragments.line = line;
                skipFragments.sourceId = operation.sourceId;
                skipFragments.operationId = operation.operationId;
                AddArgument(skipFragments, "target", "@document-end");
                commands.push_back(std::move(skipFragments));
                fragmentBoundaryInserted = true;
            }
            commands.push_back(LabelCommand(Argument(operation, "target"), line,
                                     operation.sourceId, operation.operationId));
            continue;
        } else if (operation.kind == "callFragment") {
            command.type = "call";
            AddArgument(command, "target", LabelTarget(Argument(operation, "target")));
            // A Story subroutine call: arguments (encoded expressions by
            // parameter name) and where the [return] value goes.
            if (const std::string_view arguments = Argument(operation, "args"); !arguments.empty()) {
                const nlohmann::json values = ParseJson(arguments);
                VariantObject encoded;
                bool valid = values.is_object() && values.size() <= 256;
                if (valid) {
                    for (const auto& [name, value] : values.items()) {
                        const auto parsed = ParseRuntimeExpression(value.dump());
                        if (!parsed) { valid = false; break; }
                        encoded.emplace(name, vn::ExpressionToValue(*parsed));
                    }
                }
                if (!valid) {
                    adapterErrors.push_back("invalid call arguments at Runtime IR operation " + std::to_string(index));
                    continue;
                }
                command.typedArgs["args"] = Variant(std::move(encoded));
            }
            AddArgument(command, "result", Take(operation, "result"));
            AddArgument(command, "resultType", Take(operation, "resultType"));
            AddArgument(command, "resultScope", Take(operation, "resultScope"));
        } else if (operation.kind == "return") {
            command.type = "return";
            // [return value]: the subroutine's result.
            if (const std::string_view value = Argument(operation, "expression"); !value.empty()) {
                const auto expression = ParseRuntimeExpression(value);
                if (!expression) {
                    adapterErrors.push_back("invalid return value at Runtime IR operation " + std::to_string(index));
                    continue;
                }
                command.typedArgs["expression"] = vn::ExpressionToValue(*expression);
            }
        } else if (operation.kind == "endStory") {
            command.type = "jump";
            AddArgument(command, "target", "@document-end");
        } else if (operation.kind == "dialogue" || operation.kind == "narration") {
            command.type = "say";
            // Narration has no speaker. Say it explicitly: a say without one
            // keeps the previous line's speaker.
            if (operation.kind == "narration") command.args.push_back({"speaker", ""});
            else AddArgument(command, "speaker", Take(operation, "speaker"));
            AddArgument(command, "char", Take(operation, "character"));
            AddArgument(command, "value", Take(operation, "text"));
            AddArgument(command, "color", Take(operation, "color"));
            AddArgument(command, "outline", Take(operation, "outline"));
            AddArgument(command, "speed", Take(operation, "speed"));
            AddArgument(command, "effect", Take(operation, "effect"));
            AddArgument(command, "voice", Take(operation, "voice"));
            AddArgument(command, "face", Take(operation, "face"));
            // Story [extend]: goes on in the message on screen.
            AddArgument(command, "extend", Take(operation, "extend"));
            // `@name[direction=off]`: the line leaves automatic direction as it is.
            AddArgument(command, "direction", Take(operation, "direction"));
            // Story [if x]...[/if] in the line (`[if=N]` reads conditions[N])
            // and {=N} (interpolations[N]).
            if (!TextExpressions(operation, command)) {
                adapterErrors.push_back("invalid text conditions or interpolations at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            AddArgument(command, "textId", std::string(operation.sourceId));
        } else if (operation.kind == "choiceOption") {
            command.type = "choice";
            AddArgument(command, "text", Take(operation, "text"));
            AddArgument(command, "textId", std::string(operation.sourceId));
            // Inline [if]s and {=N} in the option's text, as in a line.
            if (!TextExpressions(operation, command)) {
                adapterErrors.push_back("invalid text conditions or interpolations at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            AddArgument(command, "target", LabelTarget(Argument(operation, "target")));
            // An optional condition hides the option while it is false.
            if (const auto condition = operation.arguments.find("condition");
                condition != operation.arguments.end()) {
                const auto expression = ParseRuntimeExpression(condition->second);
                if (!expression) {
                    adapterErrors.push_back("invalid choice condition at Runtime IR operation " +
                                            std::to_string(index));
                    continue;
                }
                command.typedArgs["condition"] = vn::ExpressionToValue(*expression);
            }
            // else=disabled: shown greyed out (with a reason) while false.
            AddArgument(command, "else", Take(operation, "else"));
            AddArgument(command, "reason", Take(operation, "reason"));
            // A timed choice (on its first option): when time runs out,
            // option `timeoutOption` (1-based) or the label is taken.
            if (const std::string_view timeout = Argument(operation, "timeout"); !timeout.empty()) {
                const std::string ms = DurationMilliseconds(timeout);
                // An option without a target is taken by its number alone.
                if (ms.empty() || (Argument(operation, "timeoutTarget").empty() &&
                                   Argument(operation, "timeoutOption").empty())) {
                    adapterErrors.push_back("invalid choice timeout at Runtime IR operation " +
                                            std::to_string(index));
                    continue;
                }
                AddArgument(command, "timeout", ms);
                AddArgument(command, "timeoutTarget", LabelTarget(Argument(operation, "timeoutTarget")));
                AddArgument(command, "timeoutOption", Take(operation, "timeoutOption"));
            }
        } else if (operation.kind == "background") {
            command.type = "bg";
            AddArgument(command, "file", Take(operation, "asset"));
            AddArgument(command, "time", DurationMilliseconds(Argument(operation, "duration")));
            // Its own crossfade, none, or instant under a screen transition.
            const std::string_view style = Argument(operation, "transition");
            if (style == "none" || ScreenTransitionStyle(style)) AddArgument(command, "transition", "false");
            if (ScreenTransitionStyle(style))
                following = ScreenTransitionCommand(operation, command, style, "500ms", true);
            for (const char* name : {"x", "y", "zoom", "rotate", "anchor", "ease"})
                AddArgument(command, name, Take(operation, name));
            AddArgument(command, "from_x", Take(operation, "fromX"));
            AddArgument(command, "from_y", Take(operation, "fromY"));
            AddArgument(command, "from_zoom", Take(operation, "fromZoom"));
        } else if (operation.kind == "image") {
            command.type = "layer";
            AddArgument(command, "name", Take(operation, "name"));
            AddArgument(command, "file", Take(operation, "asset"));
            AddArgument(command, "time", DurationMilliseconds(Argument(operation, "duration")));
            for (const char* name : {"x", "y", "zoom", "rotate", "anchor", "alpha", "z", "ease"})
                AddArgument(command, name, Take(operation, name));
            AddArgument(command, "from_x", Take(operation, "fromX"));
            AddArgument(command, "from_y", Take(operation, "fromY"));
            AddArgument(command, "from_zoom", Take(operation, "fromZoom"));
            AddArgument(command, "from_alpha", Take(operation, "fromAlpha"));
        } else if (operation.kind == "hideImage") {
            command.type = "layer_clear";
            AddArgument(command, "name", Take(operation, "name"));
            AddArgument(command, "time", DurationMilliseconds(Argument(operation, "duration")));
        } else if (operation.kind == "transition") {
            command = ScreenTransitionCommand(operation, command, Argument(operation, "style"), "500ms", true);
            AddArgument(command, "wait", Take(operation, "wait"));
            AddArgument(command, "effect", Take(operation, "effect"));
            AddArgument(command, "params", Take(operation, "params"));
        } else if (operation.kind == "showCharacter" &&
                   operation.arguments.contains("faces")) {
            // Story [face]: one expression per body; the VM picks the one
            // whose base layers match the portrait on stage.
            command.type = "char_face";
            AddArgument(command, "id", Take(operation, "character"));
            {
                const std::string_view style = Argument(operation, "transition");
                if (ScreenTransitionStyle(style)) {
                    AddArgument(command, "transition", "false");
                    following = ScreenTransitionCommand(operation, command, style, "500ms", true);
                } else if (style == "none") {
                    AddArgument(command, "transition", "false");
                } else if (style == "dissolve") {
                    AddArgument(command, "transition", "true");
                }
                if (!ScreenTransitionStyle(style) && !Argument(operation, "duration").empty())
                    AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "duration")));
            }
            const nlohmann::json faces =
                ParseJson(Argument(operation, "faces"));
            VariantArray entries;
            bool valid = faces.is_array() && !faces.empty();
            for (const auto& face : valid ? faces : nlohmann::json::array()) {
                if (!face.is_object() || !face.contains("base") || !face["base"].is_string() ||
                    !face.contains("sprite") || !face["sprite"].is_string()) {
                    valid = false;
                    break;
                }
                VariantObject entry;
                entry["base"] = Variant(face["base"].get<std::string>());
                entry["file"] = Variant(face["sprite"].get<std::string>());
                entries.push_back(Variant(std::move(entry)));
            }
            if (!valid) {
                adapterErrors.push_back("invalid face table at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            command.typedArgs["faces"] = Variant(std::move(entries));
        } else if (operation.kind == "showCharacter") {
            command.type = "char";
            AddArgument(command, "id", Take(operation, "character"));
            AddArgument(command, "file", Take(operation, "sprite"));
            AddArgument(command, "expression", Take(operation, "expression"));
            AddArgument(command, "pos", Take(operation, "position"));
            AddArgument(command, "x", Take(operation, "x"));
            AddArgument(command, "y", Take(operation, "y"));
            AddArgument(command, "scale", Take(operation, "scale"));
            AddArgument(command, "rotate", Take(operation, "rotate"));
            AddArgument(command, "defaultScale", Take(operation, "defaultScale"));
            AddArgument(command, "defaultY", Take(operation, "defaultY"));
            for (const char* name : {"z", "flip", "anchor"}) AddArgument(command, name, Take(operation, name));
            if (Argument(operation, "transition") == "auto")
                AddArgument(command, "transitionMode", "auto");
            else
                AddStageTransition(command, operation);
            if (ScreenTransitionStyle(Argument(operation, "transition")) && Argument(operation, "transition") != "auto")
                following = ScreenTransitionCommand(operation, command, Argument(operation, "transition"), "500ms", true);
        } else if (operation.kind == "hideCharacter" || operation.kind == "hideCharacters") {
            command.type = operation.kind == "hideCharacter" ? "char_clear" : "char_clear_all";
            if (operation.kind == "hideCharacter") AddArgument(command, "id", Take(operation, "character"));
            AddStageTransition(command, operation);
            if (ScreenTransitionStyle(Argument(operation, "transition")))
                following = ScreenTransitionCommand(operation, command, Argument(operation, "transition"), "500ms", true);
        } else if (operation.kind == "musicControl") {
            // [bgm.queue], [bgm.queue.clear], [bgm.next], [bgm.pause], [bgm.resume].
            command.type = "bgm_control";
            AddArgument(command, "op", Take(operation, "op"));
            AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "fade")));
            AddArgument(command, "loop", Take(operation, "loop"));
            AddArgument(command, "loopStart", Take(operation, "loopStart"));
            AddArgument(command, "loopEnd", Take(operation, "loopEnd"));
            if (!MusicQueue(operation, command)) {
                adapterErrors.push_back("invalid music queue at Runtime IR operation " + std::to_string(index));
                continue;
            }
        } else if (operation.kind == "voice" || operation.kind == "bgm" ||
                   operation.kind == "soundEffect" || operation.kind == "ambience") {
            command.type = operation.kind == "soundEffect" ? "se" : operation.kind;
            AddArgument(command, "file", Take(operation, "asset"));
            AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "fade")));
            AddArgument(command, "volume", Take(operation, "volume"));
            if (operation.kind == "bgm" || operation.kind == "ambience" ||
                operation.kind == "soundEffect")
                AddArgument(command, "loop", Take(operation, "loop"));
            if (operation.kind == "bgm" || operation.kind == "ambience") {
                AddArgument(command, "loopStart", Take(operation, "loopStart"));
                AddArgument(command, "loopEnd", Take(operation, "loopEnd"));
            }
            // [bgm a then b]: the tracks after the first.
            if (operation.kind == "bgm" && !MusicQueue(operation, command)) {
                adapterErrors.push_back("invalid music queue at Runtime IR operation " + std::to_string(index));
                continue;
            }
            if (operation.kind == "soundEffect")
                AddArgument(command, "channel", Take(operation, "channel"));
        } else if (operation.kind == "stopBgm" || operation.kind == "stopAmbience") {
            command.type = operation.kind == "stopBgm" ? "stopbgm" : "stopambience";
            AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "fade")));
        } else if (operation.kind == "video") {
            command.type = "video";
            AddArgument(command, "file", Take(operation, "asset"));
            AddArgument(command, "skippable", Take(operation, "skippable"));
        } else if (operation.kind == "setVariable") {
            command.type = "var";
            AddArgument(command, "name", Take(operation, "name"));
            const std::string_view scope = Argument(operation, "scope");
            if (!scope.empty()) {
                if (scope != "session" && scope != "profile" && scope != "local") {
                    adapterErrors.push_back(
                        "invalid variable scope at Runtime IR operation " +
                        std::to_string(index));
                    continue;
                }
                command.typedArgs["scope"] = Variant(std::string(scope));
            }
            const auto add = operation.arguments.find("add");
            const auto value = operation.arguments.find("value");
            const auto calculated = operation.arguments.find("expression");
            const std::string_view type = Argument(operation, "type");
            if (!type.empty() && type != "boolean" && type != "integer" && type != "number" &&
                type != "string" && type != "list" && type != "table") {
                adapterErrors.push_back("invalid variable type at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            if (calculated != operation.arguments.end()) {
                // Story [set x = a + b]: evaluated when the operation runs;
                // `type` says what the variable may hold.
                const auto expression = ParseRuntimeExpression(calculated->second);
                if (!expression) {
                    adapterErrors.push_back("invalid variable expression at Runtime IR operation " +
                                            std::to_string(index));
                    continue;
                }
                command.typedArgs["expression"] = vn::ExpressionToValue(*expression);
                AddArgument(command, "type", std::string(type));
            } else if (add != operation.arguments.end()) {
                command.typedArgs["add"] = ParseLiteral(add->second);
            } else if (value != operation.arguments.end()) {
                if (type.empty()) {
                    command.typedArgs["value"] = ParseLiteral(value->second);
                } else if (auto converted = ParseCatalogLiteral(value->second, type)) {
                    command.typedArgs["value"] = std::move(*converted);
                } else {
                    adapterErrors.push_back(
                        "invalid " + std::string(type) +
                        " variable value at Runtime IR operation " +
                        std::to_string(index));
                    continue;
                }
            }
        } else if (operation.kind == "condition") {
            const auto expression = ParseRuntimeExpression(Argument(operation, "expression"));
            const auto found = conditions.find(index);
            if (!expression || found == conditions.end()) {
                adapterErrors.push_back("invalid condition at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            const std::string suffix(operation.sourceId);
            command.type = "branch";
            command.typedArgs["expression"] = vn::ExpressionToValue(*expression);
            AddArgument(command, "trueTarget", "@if-true-" + suffix);
            AddArgument(command, "falseTarget",
                found->second.elseIndex == (std::numeric_limits<std::size_t>::max)()
                    ? "@if-end-" + suffix
                    : "@if-else-" + suffix);
            commands.push_back(std::move(command));
            commands.push_back(LabelCommand("if-true-" + suffix, line, operation.sourceId,
                                     operation.operationId));
            continue;
        } else if (operation.kind == "else") {
            const auto owner = ownerByBoundary.find(index);
            if (owner == ownerByBoundary.end()) continue;
            const std::string suffix(document.operations[owner->second].sourceId);
            command.type = "jump";
            AddArgument(command, "target", "@if-end-" + suffix);
            commands.push_back(std::move(command));
            commands.push_back(LabelCommand("if-else-" + suffix, line, operation.sourceId,
                                     operation.operationId));
            continue;
        } else if (operation.kind == "endCondition") {
            const auto owner = ownerByBoundary.find(index);
            if (owner != ownerByBoundary.end()) {
                commands.push_back(
                    LabelCommand("if-end-" + std::string(document.operations[owner->second].sourceId), line,
                          operation.sourceId, operation.operationId));
            }
            continue;
        } else if (operation.kind == "label") {
            command.type = "label";
            AddArgument(command, "name", LabelTarget(Argument(operation, "target")));
            // A subroutine's parameters: [{name, value, type}], the defaults.
            if (const std::string_view parameters = Argument(operation, "params"); !parameters.empty()) {
                const nlohmann::json entries = ParseJson(parameters);
                VariantArray defaults;
                bool valid = entries.is_array() && entries.size() <= 64;
                for (const auto& entry : valid ? entries : nlohmann::json::array()) {
                    if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() ||
                        !entry.contains("value") || !entry["value"].is_string()) { valid = false; break; }
                    const std::string type = entry.value("type", std::string{});
                    auto value = type.empty() ? std::optional<Variant>(ParseLiteral(entry["value"].get<std::string>()))
                                              : ParseCatalogLiteral(entry["value"].get<std::string>(), type);
                    if (!value) { valid = false; break; }
                    defaults.push_back(Variant(VariantObject{{"name", Variant(entry["name"].get<std::string>())},
                                                             {"value", std::move(*value)}}));
                }
                if (!valid) {
                    adapterErrors.push_back("invalid label parameters at Runtime IR operation " + std::to_string(index));
                    continue;
                }
                command.typedArgs["params"] = Variant(std::move(defaults));
            }
            // Runtime IR uses stable hashed targets for control flow, while
            // replay/flowchart UIs are naturally authored against the public
            // Story label. Preserve that source spelling as a second lookup
            // key instead of forcing games to reproduce the compiler hash.
            const std::string authored = Trim(operation.text);
            if (authored.size() > 1 && authored.front() == '*') {
                const std::string alias = Trim(std::string_view(authored).substr(1));
                if (!alias.empty() && alias != Argument(operation, "target"))
                    AddArgument(command, "alias", alias);
            }
        } else if (operation.kind == "jump") {
            command.type = "jump";
            AddArgument(command, "target", LabelTarget(Argument(operation, "target")));
        } else if (operation.kind == "wait") {
            command.type = "wait";
            AddArgument(command, "ms", DurationMilliseconds(Argument(operation, "duration")));
            // Story [wait] without a time waits for a click.
            AddArgument(command, "click", Take(operation, "click"));
        } else if (operation.kind == "timeline") {
            if (Argument(operation, "mode") == "stage-motion") {
                command.type = "stage_motion";
                AddArgument(command, "path", Take(operation, "timeline"));
                AddArgument(command, "await", Take(operation, "await"));
                AddArgument(command, "speed", Take(operation, "speed"));
            } else if (Argument(operation, "mode") == "stage-motion-stop") {
                command.type = "stage_motion_stop";
            } else if (Argument(operation, "mode") == "credits") {
                // Story [credits]: items is a JSON array of {text, heading}
                // or {image}; image asset tokens resolve as typed arguments.
                command.type = "credits";
                const nlohmann::json items =
                    ParseJson(Argument(operation, "items"));
                VariantArray entries;
                bool valid = items.is_array();
                for (const auto& item : valid ? items : nlohmann::json::array()) {
                    VariantObject entry;
                    if (item.is_object() && item.contains("text") && item["text"].is_string()) {
                        entry["text"] = Variant(item["text"].get<std::string>());
                        entry["heading"] = Variant(item.contains("heading") &&
                                                   item["heading"].is_boolean() &&
                                                   item["heading"].get<bool>());
                    } else if (item.is_object() && item.contains("image") && item["image"].is_string()) {
                        entry["image"] = Variant(item["image"].get<std::string>());
                    } else {
                        valid = false;
                        break;
                    }
                    entries.push_back(Variant(std::move(entry)));
                }
                if (!valid) {
                    adapterErrors.push_back("invalid credits items at Runtime IR operation " +
                                            std::to_string(index));
                    continue;
                }
                command.typedArgs["items"] = Variant(std::move(entries));
                AddArgument(command, "ms", DurationMilliseconds(Argument(operation, "duration")));
                for (const char* name : {"skippable", "size", "color", "font"})
                    AddArgument(command, name, Take(operation, name));
            } else if (Argument(operation, "mode") == "move") {
                command.type = "char_move";
                AddArgument(command, "id", Take(operation, "target"));
                AddArgument(command, "pos", Take(operation, "position"));
                for (const char* name : {"x", "y", "scale", "rotate", "ease", "wait"}) {
                    AddArgument(command, name, Take(operation, name));
                }
                AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            } else if (Argument(operation, "mode") == "depth") {
                // [depth hero near]: how far from the camera a target stands.
                command.type = "depth";
                for (const char* name : {"target", "value", "ease", "wait"})
                    AddArgument(command, name, Take(operation, name));
                AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            } else if (Argument(operation, "mode") == "arrange") {
                // [arrange on|off]: whether characters without a position spread out.
                command.type = "arrange";
                AddArgument(command, "mode", Take(operation, "value"));
            } else if (Argument(operation, "mode") == "direction") {
                // [direction on|off focus= camera= motion=]: automatic direction.
                command.type = "direction";
                AddArgument(command, "mode", Take(operation, "value"));
                for (const char* name : {"focus", "camera", "motion"})
                    AddArgument(command, name, Take(operation, name));
            } else if (Argument(operation, "mode") == "particles" || Argument(operation, "mode") == "letterbox" ||
                       Argument(operation, "mode") == "curtain" || Argument(operation, "mode") == "mask" ||
                       Argument(operation, "mode") == "caption") {
                // Stage dressing: [particles], [letterbox], [curtain], [mask], [caption].
                command.type = std::string(Argument(operation, "mode"));
                for (const char* name : {"value", "amount", "wind", "layer", "size", "color", "image",
                                         "text", "style", "at"})
                    AddArgument(command, name, Take(operation, name));
                AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
                AddArgument(command, "hold", DurationMilliseconds(Argument(operation, "hold")));
                if (command.type == "caption") {
                    // Shown as a line is: its translation (textId), inline
                    // [if]s and {=N} values.
                    AddArgument(command, "textId", std::string(operation.sourceId));
                    if (!TextExpressions(operation, command)) {
                        adapterErrors.push_back("invalid text conditions or interpolations at Runtime IR operation " +
                                                std::to_string(index));
                        continue;
                    }
                }
            } else if (Argument(operation, "mode") == "animate") {
                command.type = "anim";
                for (const char* name : {"target", "x", "y", "scale", "alpha", "ease", "wait"}) {
                    AddArgument(command, name, Take(operation, name));
                }
                AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            } else {
                command.type = "animation";
                AddArgument(command, "clip", Take(operation, "timeline"));
                AddArgument(command, "await", Take(operation, "await"));
                AddArgument(command, "speed", Take(operation, "speed"));
            }
        } else if (operation.kind == "effect") {
            command.type = "screen_effect";
            AddArgument(command, "preset", Take(operation, "value"));
            for (const char* name : {"color", "alpha", "loop", "mode", "params", "amount"})
                AddArgument(command, name, Take(operation, name));
            AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
        } else if (operation.kind == "shake") {
            command.type = "shake";
            AddArgument(command, "ms", DurationMilliseconds(Argument(operation, "duration")));
            AddArgument(command, "amp", Take(operation, "amplitude"));
            AddArgument(command, "target", Take(operation, "target"));
            AddArgument(command, "dir", Take(operation, "dir"));
            AddArgument(command, "count", Take(operation, "count"));
        } else if (operation.kind == "actorAction") {
            command.type = "actor_action";
            // An image layer name, or $bg, instead of a character.
            if (!Argument(operation, "image").empty()) {
                AddArgument(command, "id", Take(operation, "image"));
                AddArgument(command, "target", "image");
            } else {
                AddArgument(command, "id", Take(operation, "character"));
            }
            AddArgument(command, "preset", Take(operation, "preset"));
            AddArgument(command, "size", Take(operation, "size"));
            AddArgument(command, "time", DurationMilliseconds(Argument(operation, "time")));
            AddArgument(command, "loop", Take(operation, "loop"));
            AddArgument(command, "ease", Take(operation, "ease"));
        } else if (operation.kind == "stopSoundEffect") {
            command.type = "stopse";
            AddArgument(command, "fade", DurationMilliseconds(Argument(operation, "fade")));
            AddArgument(command, "channel", Take(operation, "channel"));
        } else if (operation.kind == "autoMode") {
            // [auto on speed= wait= lock=] / [auto off]; the Player drives it.
            command.type = "auto_mode";
            AddArgument(command, "mode", Take(operation, "mode"));
            AddArgument(command, "speed", Take(operation, "speed"));
            AddArgument(command, "wait", DurationMilliseconds(Argument(operation, "wait")));
            AddArgument(command, "lock", Take(operation, "lock"));
        } else if (operation.kind == "skipControl") {
            command.type = "skip_control";
            AddArgument(command, "op", Take(operation, "op"));
        } else if (operation.kind == "textMode") {
            // [nvl], [adv] and [nvl.clear]: the Player keeps the NVL page.
            const std::string_view mode = Argument(operation, "mode");
            if (mode != "nvl" && mode != "adv" && mode != "clear") {
                adapterErrors.push_back("invalid text mode at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
            command.type = mode == "clear" ? std::string_view("nvl_clear") : mode;
        } else if (operation.kind == "stopVoice") {
            command.type = "stopvoice";
        } else if (operation.kind == "ui" && Argument(operation, "operation") == "input") {
            // Story [input]: the Player asks for text and stores it in `variable`.
            command.type = "text_input";
            for (const char* name : {"variable", "prompt", "default", "maxLength", "scope"})
                AddArgument(command, name, Take(operation, name));
        } else if (operation.kind == "ui" && Argument(operation, "operation") == "notice") {
            // Story [notice]: a short HUD notice, shown as a line is (its
            // translation by textId, inline [if]s and {=N} values).
            command.type = "notice";
            AddArgument(command, "text", Take(operation, "text"));
            AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            AddArgument(command, "textId", std::string(operation.sourceId));
            if (!TextExpressions(operation, command)) {
                adapterErrors.push_back("invalid text conditions or interpolations at Runtime IR operation " +
                                        std::to_string(index));
                continue;
            }
        } else if (operation.kind == "ui") {
            command.type = "route";
            AddArgument(command, "route", Take(operation, "route"));
            AddArgument(command, "operation", Take(operation, "operation"));
        } else if (operation.kind == "hudVisibility") {
            command.type = "hud_visibility";
            AddArgument(command, "visible", Take(operation, "visible"));
            AddArgument(command, "time", DurationMilliseconds(Argument(operation, "time")));
        } else if (operation.kind == "unlock") {
            command.type = "unlock";
            AddArgument(command, "kind", Take(operation, "kind"));
            AddArgument(command, "id", Take(operation, "id"));
        } else if (operation.kind == "customNode") {
            command.type = Argument(operation, "type");
            const auto* descriptor = registry.Find(command.type);
            if (descriptor) {
                (void)MapTypedCustomNode(command, *descriptor,
                                         Argument(operation, "value"), index,
                                         adapterErrors);
                // `[command ... -> name]`: where the handler's result goes.
                for (const char* name : {"result", "resultType", "resultScope"})
                    if (const std::string_view value = Argument(operation, name); !value.empty())
                        AddArgument(command, std::string("$") + name, std::string(value));
            } else {
                const std::string_view payload = Argument(operation, "value");
                AddArgument(command, "value", std::string(payload));
                // Actions are routed through ActionCatalog rather than the VN
                // CommandRegistry. Preserve their argument object as typed VM
                // data so RuntimeAssetResolver can recursively turn
                // asset:<uuid> tokens into ResourceRef values before either
                // PreviewHost or Player dispatches the Action.
                if (command.type == "action") {
                    const auto action = ParseJson(payload);
                    if (!action.is_discarded() && action.is_object()) {
                        const auto arguments = action.find("arguments");
                        if (arguments != action.end() && arguments->is_object()) {
                            if (auto typed = UntypedJsonValue(*arguments)) {
                                command.typedArgs["arguments"] = std::move(*typed);
                            }
                        }
                    }
                }
            }
        } else if (operation.kind == "camera") {
            if (!Argument(operation, "move").empty()) {
                // [camera push-in hero]: a named move; its stock time when
                // duration= is left out.
                command.type = "camera_move";
                for (const char* name : {"move", "target", "amount", "ease", "wait"})
                    AddArgument(command, name, Take(operation, name));
                if (!Argument(operation, "duration").empty())
                    AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            } else if (!Argument(operation, "value").empty()) {
                command.type = "screen_effect";
                AddArgument(command, "preset", Take(operation, "value"));
            } else {
                command.type = "camera";
                for (const char* name : {"x", "y", "zoom", "ease", "wait", "rotate", "focus", "target", "blur", "sway"})
                    AddArgument(command, name, Take(operation, name));
                AddArgument(command, "duration", DurationMilliseconds(Argument(operation, "duration")));
            }
        } else {
            adapterErrors.push_back(
                "unknown or structural Runtime operation kind '" +
                std::string(operation.kind) + "' at Runtime IR operation " +
                std::to_string(index));
            continue;
        }
        commands.push_back(std::move(command));
        if (following) commands.push_back(std::move(*following));
    }

    if (fragmentBoundaryInserted ||
        std::ranges::any_of(document.operations,
                            [](const auto& operation) { return operation.kind == "endStory"; })) {
        commands.push_back(LabelCommand("document-end", static_cast<int>(document.operations.size() + 1)));
    }

    vn::Program program = vn::CompileProgram(std::move(commands), registry);
    program.documentId = document.documentId;
    program.errors.insert(program.errors.end(), adapterErrors.begin(), adapterErrors.end());
    return program;
}

}  // namespace

vn::Program CompileRuntimeIr(const sdk::RuntimeIrDocument& document) {
    return CompileRuntimeIrImpl(document, vn::CommandRegistry::Global());
}

vn::Program CompileRuntimeIr(const sdk::RuntimeIrDocument& document,
                             const vn::CommandRegistry& registry) {
    return CompileRuntimeIrImpl(document, registry);
}

vn::Program CompileRuntimeIr(sdk::RuntimeIrDocument&& document,
                             const vn::CommandRegistry& registry) {
    return CompileRuntimeIrImpl(document, registry);
}

vn::Program CompileRuntimeIr(const sdk::RuntimeIrView& view,
                             const vn::CommandRegistry& registry) {
    return CompileRuntimeIrImpl(view, registry);
}

}  // namespace px
