#include "Engine/SDK/Ui.h"
#include "Engine/SDK/UiParseInternal.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace px::sdk {

using namespace ui_parse;

UiComponentParseResult ParseUiComponent(
    const std::string_view text) {
    UiComponentParseResult result;
    Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        AddDiagnostic(result, "PXSDKUICOMP1101",
                      "UI component must be a JSON object");
        return result;
    }
    if (root.value("format", std::string{}) != "PrismatiXUIComponent") {
        AddDiagnostic(result, "PXSDKUICOMP1102",
                      "UI component format is not PrismatiXUIComponent");
        return result;
    }
    for (const char* sceneOnly :
         {"behaviorGraph", "behaviorTriggers", "animations"}) {
        if (root.contains(sceneOnly))
            AddDiagnostic(result, "PXSDKUICOMP1103",
                          std::string("UI component contains scene-only field: ") +
                              sceneOnly);
    }

    Json scene = root;
    scene["format"] = "PrismatiXUIScene";
    const UiParseResult parsed = ParseUi(scene.dump());
    result.document.content = parsed.document;
    for (const auto& diagnostic : parsed.diagnostics) {
        // A reusable component may use any structural control/container as its
        // root. The stricter scene contract requires a Control root because it
        // owns the viewport, which does not apply to component sources.
        if (diagnostic.code != "PXSDKUI1040")
            result.diagnostics.push_back(diagnostic);
    }
    const auto componentRoot = std::ranges::find_if(
        result.document.content.nodes, [&](const UiNode& node) {
            return node.id == result.document.content.rootId;
        });
    if (componentRoot == result.document.content.nodes.end() ||
        componentRoot->parentId ||
        !IsStructuralRoot(componentRoot->kind)) {
        AddDiagnostic(result, "PXSDKUICOMP1108",
                      "UI component root must be a parentless structural node");
    }

    const auto parseValueType = [](const std::string_view name)
        -> std::optional<UiComponentValueType> {
        if (name == "null") return UiComponentValueType::Null;
        if (name == "boolean") return UiComponentValueType::Boolean;
        if (name == "integer") return UiComponentValueType::Integer;
        if (name == "number") return UiComponentValueType::Number;
        if (name == "string") return UiComponentValueType::String;
        if (name == "vec2") return UiComponentValueType::Vec2;
        if (name == "rect") return UiComponentValueType::Rect;
        if (name == "color") return UiComponentValueType::Color;
        if (name == "uuid") return UiComponentValueType::Uuid;
        if (name == "resource") return UiComponentValueType::Resource;
        if (name == "token") return UiComponentValueType::Token;
        if (name == "array") return UiComponentValueType::Array;
        if (name == "object") return UiComponentValueType::Object;
        return std::nullopt;
    };
    const auto valueMatches = [](const UiComponentValueType type,
                                 const Json& value) {
        switch (type) {
            case UiComponentValueType::Null: return value.is_null();
            case UiComponentValueType::Boolean: return value.is_boolean();
            case UiComponentValueType::Integer:
                return value.is_number_integer();
            case UiComponentValueType::Number:
                return value.is_number() &&
                       (!value.is_number_float() ||
                        std::isfinite(value.get<double>()));
            case UiComponentValueType::String: return value.is_string();
            case UiComponentValueType::Uuid:
                return value.is_string() &&
                       IsUuid(value.get_ref<const std::string&>());
            case UiComponentValueType::Resource:
                if (value.is_string())
                    return value.get_ref<const std::string&>().empty() ||
                           IsUuid(value.get_ref<const std::string&>());
                else {
                    UiValue parsed;
                    return ParseValue(value, parsed) &&
                           std::holds_alternative<UiResourceValue>(parsed);
                }
            case UiComponentValueType::Token:
                if (value.is_string())
                    return !value.get_ref<const std::string&>().empty();
                else {
                    UiValue parsed;
                    return ParseValue(value, parsed) &&
                           std::holds_alternative<UiTokenValue>(parsed);
                }
            case UiComponentValueType::Array:
                return value.is_array() && IsJsonValue(value);
            case UiComponentValueType::Object:
                return value.is_object() && IsJsonValue(value);
            case UiComponentValueType::Vec2: {
                UiValue ignored;
                return ParseValue(value, ignored) &&
                       std::holds_alternative<UiVec2Value>(ignored);
            }
            case UiComponentValueType::Rect: {
                UiValue ignored;
                return ParseValue(value, ignored) &&
                       std::holds_alternative<UiRectValue>(ignored);
            }
            case UiComponentValueType::Color: {
                UiValue ignored;
                return ParseValue(value, ignored) &&
                       std::holds_alternative<UiColorValue>(ignored);
            }
        }
        return false;
    };
    const auto metadataValid = [](const Json& owner) {
        const auto metadata = owner.find("metadata");
        return metadata == owner.end() ||
               (metadata->is_object() && IsJsonValue(*metadata));
    };
    const auto interface = root.find("componentInterface");
    if (interface == root.end()) return result;
    if (!interface->is_object() || !metadataValid(*interface)) {
        AddDiagnostic(result, "PXSDKUICOMP1104",
                      "UI component interface is malformed");
        return result;
    }
    const auto properties = interface->find("properties");
    const auto signals = interface->find("signals");
    const auto slots = interface->find("slots");
    if (properties == interface->end() || !properties->is_array() ||
        signals == interface->end() || !signals->is_array() ||
        slots == interface->end() || !slots->is_array()) {
        AddDiagnostic(result, "PXSDKUICOMP1104",
                      "UI component interface requires properties, signals and slots arrays");
        return result;
    }
    std::unordered_map<std::string, const Json*> sourceNodes;
    if (const auto nodes = root.find("nodes");
        nodes != root.end() && nodes->is_array()) {
        for (const auto& node : *nodes) {
            const auto id = node.find("id");
            if (node.is_object() && id != node.end() && id->is_string())
                sourceNodes.emplace(id->get<std::string>(), &node);
        }
    }
    const auto propertyAtPath = [](const Json& node,
                                   const std::string_view path)
        -> const Json* {
        const Json* current = &node;
        std::size_t start = 0;
        while (start < path.size()) {
            const std::size_t end = path.find('.', start);
            const std::string key(path.substr(
                start, end == std::string_view::npos ? path.size() - start
                                                      : end - start));
            if (!current->is_object()) return nullptr;
            const auto found = current->find(key);
            if (found == current->end()) return nullptr;
            current = &*found;
            if (end == std::string_view::npos) break;
            start = end + 1;
        }
        return current;
    };
    const auto publicId = [](const std::string_view value) {
        return IsIdentifier(value);
    };

    std::unordered_set<std::string> propertyIds;
    for (const auto& item : *properties) {
        UiComponentProperty property;
        std::string valueType;
        const bool fields = item.is_object() &&
                            ReadString(item, "id", property.id) &&
                            publicId(property.id) &&
                            propertyIds.insert(property.id).second &&
                            ReadString(item, "displayName",
                                       property.displayName) &&
                            ReadString(item, "nodeId", property.nodeId) &&
                            IsUuid(property.nodeId) &&
                            ReadString(item, "property", property.property) &&
                            IsPropertyPath(property.property) &&
                            ReadString(item, "valueType", valueType) &&
                            metadataValid(item);
        const auto type = fields ? parseValueType(valueType) : std::nullopt;
        const auto defaultValue = item.find("defaultValue");
        const auto source = sourceNodes.find(property.nodeId);
        const Json* authored =
            source == sourceNodes.end()
                ? nullptr
                : propertyAtPath(*source->second, property.property);
        if (!fields || !type || defaultValue == item.end() ||
            !valueMatches(*type, *defaultValue) || !authored ||
            !valueMatches(*type, *authored)) {
            AddDiagnostic(result, "PXSDKUICOMP1105",
                          "UI component exposed property is invalid" +
                              (property.id.empty()
                                   ? std::string{}
                                   : ": " + property.id));
            continue;
        }
        property.valueType = *type;
        property.defaultValue = {defaultValue->dump()};
        result.document.componentInterface.properties.push_back(
            std::move(property));
    }

    std::unordered_set<std::string> signalIds;
    for (const auto& item : *signals) {
        UiComponentSignal signal;
        const bool fields = item.is_object() &&
                            ReadString(item, "id", signal.id) &&
                            publicId(signal.id) &&
                            signalIds.insert(signal.id).second &&
                            ReadString(item, "displayName",
                                       signal.displayName) &&
                            ReadString(item, "nodeId", signal.nodeId) &&
                            IsUuid(signal.nodeId) &&
                            ReadString(item, "signal", signal.signal) &&
                            metadataValid(item);
        const auto source = sourceNodes.find(signal.nodeId);
        const auto arguments = item.find("arguments");
        bool valid = fields && source != sourceNodes.end() &&
                     arguments != item.end() && arguments->is_array();
        if (valid) {
            const auto kind = source->second->find("kind");
            const auto sourceKind =
                kind != source->second->end() && kind->is_string()
                    ? ParseKind(kind->get_ref<const std::string&>())
                    : std::nullopt;
            const auto runtimeType = source->second->find("runtimeType");
            const bool dynamicSignal =
                runtimeType != source->second->end() &&
                runtimeType->is_string() && !signal.signal.empty() &&
                signal.signal.size() <= 128;
            valid = sourceKind &&
                    (ValidSignal(*sourceKind, signal.signal) || dynamicSignal);
        }
        std::unordered_set<std::string> argumentIds;
        if (arguments != item.end() && arguments->is_array()) {
            for (const auto& argument : *arguments) {
                UiComponentSignalArgument parsedArgument;
                std::string typeName;
                const bool argumentFields =
                    argument.is_object() &&
                    ReadString(argument, "id", parsedArgument.id) &&
                    publicId(parsedArgument.id) &&
                    argumentIds.insert(parsedArgument.id).second &&
                    ReadString(argument, "valueType", typeName);
                const auto type = argumentFields
                                      ? parseValueType(typeName)
                                      : std::nullopt;
                if (!argumentFields || !type) {
                    valid = false;
                    continue;
                }
                parsedArgument.valueType = *type;
                signal.arguments.push_back(std::move(parsedArgument));
            }
        }
        if (!valid) {
            AddDiagnostic(result, "PXSDKUICOMP1106",
                          "UI component exposed signal is invalid");
            continue;
        }
        result.document.componentInterface.signals.push_back(std::move(signal));
    }

    std::unordered_set<std::string> slotIds;
    for (const auto& item : *slots) {
        UiComponentSlotDefinition slot;
        const bool fields = item.is_object() &&
                            ReadString(item, "id", slot.id) &&
                            publicId(slot.id) &&
                            slotIds.insert(slot.id).second &&
                            ReadString(item, "displayName", slot.displayName) &&
                            ReadString(item, "nodeId", slot.nodeId) &&
                            IsUuid(slot.nodeId) && metadataValid(item);
        const auto source = sourceNodes.find(slot.nodeId);
        bool valid = fields && source != sourceNodes.end();
        if (valid) {
            const auto kind = source->second->find("kind");
            valid = kind != source->second->end() && kind->is_string() &&
                    kind->get<std::string>() != "button" &&
                    kind->get<std::string>() != "label" &&
                    kind->get<std::string>() != "image";
        }
        if (!valid) {
            AddDiagnostic(result, "PXSDKUICOMP1107",
                          "UI component slot is invalid");
            continue;
        }
        result.document.componentInterface.slots.push_back(std::move(slot));
    }
    return result;
}

}  // namespace px::sdk
