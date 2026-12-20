#include "Engine/Script/JavaScriptHostInternal.h"

#include <sstream>

// Helpers shared by the ScriptHost translation units.

namespace px::script::js_host {

diag::Diagnostic ScriptDiagnostic(std::string code, std::string message,
                                  std::string details, std::string source) {
    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                .code = std::move(code),
                                .category = "Script.JavaScript",
                                .message = std::move(message),
                                .details = std::move(details)};
    diagnostic.source.path = std::move(source);
    return diagnostic;
}

std::string NormalizeDebugSource(std::string source) {
    if (!source.empty() && source.front() == '@') source.erase(0, 1);
    std::ranges::replace(source, '\\', '/');
    return source;
}

bool IsJsonValue(const Variant& value, const int depth) {
    if (depth > 32) return false;
    switch (value.Type()) {
        case VariantType::Null:
        case VariantType::Bool:
        case VariantType::Integer:
        case VariantType::Number:
        case VariantType::String: return true;
        case VariantType::Array:
            return std::ranges::all_of(*value.AsArray(), [&](const Variant& item) {
                return IsJsonValue(item, depth + 1);
            });
        case VariantType::Object:
            return std::ranges::all_of(*value.AsObject(), [&](const auto& item) {
                return IsJsonValue(item.second, depth + 1);
            });
        default: return false;
    }
}

namespace {

void AppendValue(std::string& text, const Variant& value) {
    if (text.size() > 300) return;
    switch (value.Type()) {
        case VariantType::Null: text += "null"; return;
        case VariantType::Bool: text += *value.TryGet<bool>() ? "true" : "false"; return;
        case VariantType::Integer: text += std::to_string(*value.TryGet<std::int64_t>()); return;
        case VariantType::Number: {
            std::ostringstream number;
            number << *value.TryGet<double>();
            text += number.str();
            return;
        }
        case VariantType::String: {
            const std::string& string = *value.TryGet<std::string>();
            text += '"';
            text += string.size() > 80 ? string.substr(0, 77) + "..." : string;
            text += '"';
            return;
        }
        case VariantType::Array: {
            text += '[';
            bool first = true;
            for (const Variant& item : *value.AsArray()) {
                if (!std::exchange(first, false)) text += ", ";
                AppendValue(text, item);
            }
            text += ']';
            return;
        }
        case VariantType::Object: {
            text += '{';
            bool first = true;
            for (const auto& [key, item] : *value.AsObject()) {
                if (!std::exchange(first, false)) text += ", ";
                text += key + ": ";
                AppendValue(text, item);
            }
            text += '}';
            return;
        }
        default: text += ToString(value.Type()); return;
    }
}

}  // namespace

std::string JournalCallText(const std::string_view operation, const VariantArray& arguments) {
    std::string text(operation);
    text += '(';
    bool first = true;
    for (const Variant& argument : arguments) {
        if (!std::exchange(first, false)) text += ", ";
        AppendValue(text, argument);
    }
    return text + ')';
}

std::string JournalDivergence(const std::size_t call, const EngineOperationJournalEntry* recorded,
                              const std::string_view operation, const VariantArray* arguments) {
    std::string text = "engine operation journal diverged at engine call " + std::to_string(call) + ": ";
    if (recorded && arguments)
        text += "the replay called " + JournalCallText(operation, *arguments) + " where the handler first called " +
                JournalCallText(recorded->operation, recorded->arguments);
    else if (arguments)
        text += "the replay called " + JournalCallText(operation, *arguments) +
                ", one more call than the handler made when it first ran";
    else if (recorded)
        text += "the replay reached its wait without calling " +
                JournalCallText(recorded->operation, recorded->arguments) + ", which the handler called when it first ran";
    return text + ". A load or rollback runs each waiting command handler again from its start up to its wait; it must "
                  "make the same engine calls with the same arguments in the same order, so it may not choose them by "
                  "state that changed after it started (a ctx.state value it or an Action updated, for example)";
}

JSValue ThrowInternalError(JSContext* context, const std::string& message) {
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "name", JS_NewString(context, "InternalError"));
    JS_SetPropertyStr(context, error, "message", JS_NewStringLen(context, message.data(), message.size()));
    return JS_Throw(context, error);
}

}  // namespace px::script::js_host
