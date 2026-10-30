#include "Engine/Script/JavaScriptHostInternal.h"

// Helpers shared by the JavaScriptHost translation units.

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

}  // namespace px::script::js_host
