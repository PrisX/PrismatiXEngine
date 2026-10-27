#pragma once

// Validation primitives and document sections shared by the translation units
// that parse a UI document (Ui.cpp, UiComponent.cpp, UiParse*.cpp). Nothing
// here is part of the SDK's public surface; see Ui.h for that.

#include "Engine/SDK/Ui.h"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace px::sdk::ui_parse {

using Json = nlohmann::json;

void AddDiagnostic(UiParseResult& result, std::string code,
                   std::string message, std::size_t nodeIndex = 0);

void AddDiagnostic(UiComponentParseResult& result, std::string code,
                   std::string message,
                   std::size_t nodeIndex = 0);

bool ReadString(const Json& object, const char* key, std::string& value,
                bool allowEmpty = false);

bool IsUuid(std::string_view value);

bool IsColor(std::string_view value);

bool IsIdentifier(std::string_view value);

bool IsPropertyPath(std::string_view value);

std::optional<UiNodeKind> ParseKind(std::string_view value);

bool IsStructuralRoot(UiNodeKind kind);

bool ReadFiniteFloat(const Json& object, const char* key, float& value);

bool IsJsonValue(const Json& value);

bool ParseValue(const Json& value, UiValue& output);

bool ReadValueMap(const Json& value,
                  std::unordered_map<std::string, UiValue>& output);

const UiValue* Property(const UiBehaviorNode& node,
                        std::string_view name);

bool IsNumber(const UiValue& value);

std::optional<double> Number(const UiValue* value);

const std::string* String(const UiValue* value);

bool KnownAction(std::string_view id);

bool SupportedRuntimeProperty(std::string_view property);

bool RuntimePropertyValueMatches(std::string_view property,
                                 const UiValue& value);

bool ValidSignal(UiNodeKind kind, std::string_view signal);

void ParseBehaviorSections(
    const Json& root, UiParseResult& result,
    std::unordered_set<std::string>& identities,
    const std::unordered_map<std::string, const UiNode*>& uiNodes);

void ParseVisualStateSection(
    const Json& root, UiParseResult& result,
    const std::unordered_map<std::string, const UiNode*>& uiNodes);

void ParseAnimationSection(
    const Json& root, UiParseResult& result,
    std::unordered_set<std::string>& identities,
    const std::unordered_map<std::string, const UiNode*>& uiNodes);

void ValidateBehaviorAnimationReferences(UiParseResult& result);

}  // namespace px::sdk::ui_parse
