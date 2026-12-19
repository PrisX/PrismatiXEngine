#include "Engine/UI/UiComponentResolution.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Engine/Core/Uuid.h"

namespace px::ui {
namespace {

using Json = nlohmann::json;

diag::Diagnostic ComponentError(std::string code, std::string message, const std::string& sourcePath, std::string nodeId = {}, std::string property = {}) {
    diag::Diagnostic diagnostic{ .severity = diag::Severity::Error, .code = std::move(code), .category = "UI.Application", .message = std::move(message) };
    diagnostic.source.path = sourcePath;
    diagnostic.source.nodeId = std::move(nodeId);
    diagnostic.source.property = std::move(property);
    return diagnostic;
}

std::vector<diag::Diagnostic> ComponentParseDiagnostics(const sdk::UiComponentParseResult& parsed, const std::string& sourcePath) {
    std::vector<diag::Diagnostic> diagnostics;
    diagnostics.reserve(parsed.diagnostics.size());
    for (const auto& source : parsed.diagnostics) {
        auto diagnostic = ComponentError(source.code, source.message, sourcePath);
        diagnostic.details = "nodeIndex=" + std::to_string(source.nodeIndex);
        diagnostics.push_back(std::move(diagnostic));
    }
    return diagnostics;
}

bool IsBoundedRuntimeJson(const Json& value, const std::size_t depth, std::size_t& nodes) {
    constexpr std::size_t kMaxDepth = 32;
    constexpr std::size_t kMaxNodes = 8192;
    constexpr std::size_t kMaxArrayEntries = 1024;
    constexpr std::size_t kMaxObjectEntries = 256;
    if (depth > kMaxDepth || ++nodes > kMaxNodes) return false;
    if (value.is_null() || value.is_boolean() || value.is_string() || value.is_number_integer()) return true;
    if (value.is_number_float()) return std::isfinite(value.get<double>());
    if (value.is_array()) {
        if (value.size() > kMaxArrayEntries) return false;
        return std::ranges::all_of(value, [&](const Json& item) { return IsBoundedRuntimeJson(item, depth + 1, nodes); });
    }
    if (value.is_object()) {
        if (value.size() > kMaxObjectEntries) return false;
        return std::ranges::all_of(value.items(), [&](const auto& item) {
            return !item.key().empty() && item.key().size() <= 256 &&
                   IsBoundedRuntimeJson(item.value(), depth + 1, nodes);
        });
    }
    return false;
}

bool IsBoundedRuntimeJson(const Json& value) {
    std::size_t nodes = 0;
    return IsBoundedRuntimeJson(value, 0, nodes);
}

std::optional<sdk::UiValue> ComponentValue(const sdk::UiComponentValueType type, const sdk::UiComponentPublicValue& source) {
    constexpr std::size_t kMaxJsonBytes = 1024 * 1024;
    if (source.json.size() > kMaxJsonBytes) return std::nullopt;
    const Json value = Json::parse(source.json, nullptr, false);
    if (value.is_discarded()) return std::nullopt;
    switch (type) {
        case sdk::UiComponentValueType::Null:
            return value.is_null() ? std::optional<sdk::UiValue>{ std::monostate{} } : std::nullopt;
        case sdk::UiComponentValueType::Boolean:
            return value.is_boolean() ? std::optional<sdk::UiValue>{ value.get<bool>() } : std::nullopt;
        case sdk::UiComponentValueType::Integer:
            return value.is_number_integer() ? std::optional<sdk::UiValue>{ value.get<std::int64_t>() } : std::nullopt;
        case sdk::UiComponentValueType::Number:
            return value.is_number() ? std::optional<sdk::UiValue>{ value.get<double>() } : std::nullopt;
        case sdk::UiComponentValueType::String:
            return value.is_string() ? std::optional<sdk::UiValue>{ value.get<std::string>() } : std::nullopt;
        case sdk::UiComponentValueType::Vec2:
            if (value.is_object() && value.value("type", std::string{}) == "vec2" && value.contains("x") &&
                value["x"].is_number() && value.contains("y") && value["y"].is_number())
                return sdk::UiVec2Value{ value["x"].get<float>(), value["y"].get<float>() };
            return std::nullopt;
        case sdk::UiComponentValueType::Rect:
            if (value.is_object() && value.value("type", std::string{}) == "rect" && value.contains("x") &&
                value["x"].is_number() && value.contains("y") && value["y"].is_number() && value.contains("width") &&
                value["width"].is_number() && value.contains("height") && value["height"].is_number())
                return sdk::UiRectValue{ value["x"].get<float>(), value["y"].get<float>(), value["width"].get<float>(), value["height"].get<float>() };
            return std::nullopt;
        case sdk::UiComponentValueType::Color:
            if (value.is_object() && value.value("type", std::string{}) == "color" && value.contains("value") &&
                value["value"].is_string())
                return sdk::UiColorValue{value["value"].get<std::string>()};
            return std::nullopt;
        case sdk::UiComponentValueType::Uuid:
            if (value.is_string()) {
                auto text = value.get<std::string>();
                if (Uuid::Parse(text)) return sdk::UiUuidValue{ std::move(text) };
            }
            return std::nullopt;
        case sdk::UiComponentValueType::Resource:
            if (value.is_string()) {
                auto text = value.get<std::string>();
                if (text.empty() || Uuid::Parse(text)) return sdk::UiResourceValue{ std::move(text) };
            }
            if (value.is_object() && value.value("type", std::string{}) == "resource" && value.contains("value") && value["value"].is_string()) {
                auto text = value["value"].get<std::string>();
                if (text.empty() || Uuid::Parse(text)) return sdk::UiResourceValue{ std::move(text) };
            }
            return std::nullopt;
        case sdk::UiComponentValueType::Token:
            if (value.is_string()) {
                auto text = value.get<std::string>();
                if (!text.empty()) return sdk::UiTokenValue{ std::move(text) };
            }
            if (value.is_object() && value.value("type", std::string{}) == "token" && value.contains("value") && value["value"].is_string()) {
                auto text = value["value"].get<std::string>();
                if (!text.empty()) return sdk::UiTokenValue{ std::move(text) };
            }
            return std::nullopt;
        case sdk::UiComponentValueType::Array:
            return value.is_array() && IsBoundedRuntimeJson(value) ? std::optional<sdk::UiValue>{ sdk::UiArrayValue{ value.dump() } } : std::nullopt;
        case sdk::UiComponentValueType::Object:
            return value.is_object() && IsBoundedRuntimeJson(value) ? std::optional<sdk::UiValue>{ sdk::UiObjectValue{ value.dump() } } : std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> ComponentNumber(const sdk::UiValue& value) {
    if (const auto* integer = std::get_if<std::int64_t>(&value)) return static_cast<double>(*integer);
    if (const auto* number = std::get_if<double>(&value)) return *number;
    return std::nullopt;
}

std::optional<std::string_view> ComponentText(const sdk::UiValue& value) {
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    if (const auto* uuid = std::get_if<sdk::UiUuidValue>(&value)) return uuid->value;
    if (const auto* resource = std::get_if<sdk::UiResourceValue>(&value)) return resource->value;
    if (const auto* token = std::get_if<sdk::UiTokenValue>(&value)) return token->value;
    return std::nullopt;
}

bool ApplyComponentProperty(sdk::UiNode& target, const std::string_view path, const sdk::UiValue& value) {
    const auto text = ComponentText(value);
    const auto* resource = std::get_if<sdk::UiResourceValue>(&value);
    const auto* boolean = std::get_if<bool>(&value);
    const auto number = ComponentNumber(value);
    const bool nullValue = std::holds_alternative<std::monostate>(value);
    if (path == "name" && text)
        target.name = *text;
    else if (path == "visible" && boolean)
        target.visible = *boolean;
    else if (path == "locked" && boolean)
        target.locked = *boolean;
    else if (path == "layout.x" && number)
        target.layout.x = static_cast<float>(*number);
    else if (path == "layout.y" && number)
        target.layout.y = static_cast<float>(*number);
    else if (path == "layout.width" && number)
        target.layout.width = static_cast<float>(*number);
    else if (path == "layout.height" && number)
        target.layout.height = static_cast<float>(*number);
    else if (path == "layout.anchorX" && number)
        target.layout.anchorX = static_cast<float>(*number);
    else if (path == "layout.anchorY" && number)
        target.layout.anchorY = static_cast<float>(*number);
    else if (path == "layout.anchorRight" && number)
        target.layout.anchorRight = static_cast<float>(*number);
    else if (path == "layout.anchorBottom" && number)
        target.layout.anchorBottom = static_cast<float>(*number);
    else if (path == "layout.pivotX" && number)
        target.layout.pivotX = static_cast<float>(*number);
    else if (path == "layout.pivotY" && number)
        target.layout.pivotY = static_cast<float>(*number);
    else if (path == "layout.margin" && number)
        target.layout.margin = static_cast<float>(*number);
    else if (path == "layout.alignment" && text)
        target.layout.alignment = *text;
    else if (path == "layout.sizeRule" && text)
        target.layout.sizeRule = *text;
    else if (path == "text" && text)
        target.text = *text;
    else if (path == "assetId" && resource && resource->value.empty())
        target.assetId.reset();
    else if (path == "assetId" && text)
        target.assetId = *text;
    else if (path == "assetId" && nullValue)
        target.assetId.reset();
    else if (path == "appearance.backgroundColor" && text)
        target.appearance.backgroundColor = *text;
    else if (path == "appearance.textColor" && text)
        target.appearance.textColor = *text;
    else if (path == "appearance.opacity" && number)
        target.appearance.opacity = static_cast<float>(*number);
    else if (path == "appearance.styleToken" && text)
        target.appearance.styleToken = *text;
    else if (path == "appearance.styleToken" && nullValue)
        target.appearance.styleToken.reset();
    else if (path == "appearance.hoverBackgroundColor" && text)
        target.appearance.hoverBackgroundColor = *text;
    else if (path == "appearance.hoverBackgroundColor" && nullValue)
        target.appearance.hoverBackgroundColor.reset();
    else if (path == "appearance.focusColor" && text)
        target.appearance.focusColor = *text;
    else if (path == "appearance.focusColor" && nullValue)
        target.appearance.focusColor.reset();
    else if (path == "appearance.disabledOpacity" && number)
        target.appearance.disabledOpacity = static_cast<float>(*number);
    else if (path == "appearance.cornerRadius" && number)
        target.appearance.cornerRadius = static_cast<float>(*number);
    else if (path == "appearance.borderWidth" && number)
        target.appearance.borderWidth = static_cast<float>(*number);
    else if (path == "appearance.shadowBlur" && number)
        target.appearance.shadowBlur = static_cast<float>(*number);
    else if (path == "appearance.shadowOffsetX" && number)
        target.appearance.shadowOffsetX = static_cast<float>(*number);
    else if (path == "appearance.shadowOffsetY" && number)
        target.appearance.shadowOffsetY = static_cast<float>(*number);
    else if (path == "appearance.gradientDirection" && text)
        target.appearance.gradientHorizontal = *text == "horizontal";
    else if (path.starts_with("appearance.") && (text || nullValue)) {
        std::optional<std::string>* color =
            path == "appearance.borderColor" ? &target.appearance.borderColor
            : path == "appearance.hoverBorderColor" ? &target.appearance.hoverBorderColor
            : path == "appearance.hoverTextColor" ? &target.appearance.hoverTextColor
            : path == "appearance.pressedBackgroundColor" ? &target.appearance.pressedBackgroundColor
            : path == "appearance.pressedBorderColor" ? &target.appearance.pressedBorderColor
            : path == "appearance.pressedTextColor" ? &target.appearance.pressedTextColor
            : path == "appearance.disabledBackgroundColor" ? &target.appearance.disabledBackgroundColor
            : path == "appearance.disabledBorderColor" ? &target.appearance.disabledBorderColor
            : path == "appearance.disabledTextColor" ? &target.appearance.disabledTextColor
            : path == "appearance.gradientColor" ? &target.appearance.gradientColor
            : path == "appearance.shadowColor" ? &target.appearance.shadowColor
            : nullptr;
        if (!color) return false;
        if (text) *color = *text; else color->reset();
    }
    else if (path == "accessibilityLabel" && text)
        target.accessibilityLabel = *text;
    else if (path == "accessibilityRole" && text)
        target.accessibilityRole = *text;
    else if (path == "accessibilityDescription" && text)
        target.accessibilityDescription = *text;
    else if (path == "accessibilityFocusOrder") {
        const auto* integer = std::get_if<std::int64_t>(&value);
        if (!integer || *integer < -1000000 || *integer > 1000000) return false;
        target.accessibilityFocusOrder = static_cast<std::int32_t>(*integer);
    }
    else if (path.starts_with("runtimeProperties.") && path.size() > std::string_view("runtimeProperties.").size()) {
        target.runtimeProperties[std::string(path.substr(std::string_view("runtimeProperties.").size()))] = value;
    }
    else
        return false;
    return true;
}

}  // namespace

Result<sdk::UiDocument> ResolveComponents(const sdk::UiDocument& source, const UiComponentLoader& loader, const std::string& scenePath) {
    sdk::UiDocument document = source;
    const bool hasInstances = std::ranges::any_of(document.nodes, [](const sdk::UiNode& node) { return node.componentInstance.has_value(); });
    if (!hasInstances) return Result<sdk::UiDocument>::Success(std::move(document));
    std::unordered_map<std::string, const sdk::UiNode*> sourceNodes;
    for (const auto& node : document.nodes) sourceNodes.emplace(node.id, &node);
    for (const auto& node : document.nodes) {
        if (node.componentInstance || node.componentSlot || !node.parentId) continue;
        const sdk::UiNode* cursor = nullptr;
        if (const auto parent = sourceNodes.find(*node.parentId); parent != sourceNodes.end()) cursor = parent->second;
        std::unordered_set<std::string> visited;
        while (cursor && visited.insert(cursor->id).second) {
            if (cursor->componentInstance)
                return Result<sdk::UiDocument>::Failure(ComponentError(
                    "PXUISTUDIO2127", "UI document local component structure requires a declared named slot", scenePath,
                    node.id));
            if (cursor->componentSlot || !cursor->parentId) break;
            const auto parent = sourceNodes.find(*cursor->parentId);
            cursor = parent == sourceNodes.end() ? nullptr : parent->second;
        }
    }
    if (!loader)
        return Result<sdk::UiDocument>::Failure(ComponentError(
            "PXUISTUDIO2110", "UI component instances require a production component loader", scenePath));

    constexpr std::size_t kMaxComponentDepth = 32;
    constexpr std::size_t kMaxComponentDocuments = 512;
    constexpr std::size_t kMaxComponentDocumentNodes = 4096;
    constexpr std::size_t kMaxComponentGraphNodes = 65'536;
    constexpr std::size_t kMaxComponentSourceBytes = 8 * 1024 * 1024;
    if (document.nodes.size() > kMaxComponentGraphNodes)
        return Result<sdk::UiDocument>::Failure(
            ComponentError("PXUISTUDIO2124", "UI component projection exceeds the 65536 node budget", scenePath));

    struct CachedComponent {
        sdk::UiComponentDocument document;
        std::string sourcePath;
    };
    std::unordered_map<std::string, CachedComponent> cache;
    std::unordered_set<std::string> active;
    std::unordered_set<std::string> discovered;
    std::size_t loadedNodeCount = document.nodes.size();
    std::vector<diag::Diagnostic> diagnostics;
    std::function<const CachedComponent*(const std::string&, std::size_t)> load;
    load = [&](const std::string& componentId, const std::size_t depth) -> const CachedComponent* {
        if (depth > kMaxComponentDepth) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2122", "UI component dependency graph exceeds depth 32", scenePath));
            return nullptr;
        }
        if (active.contains(componentId)) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2113", "UI component dependency cycle includes: " + componentId, scenePath));
            return nullptr;
        }
        if (const auto found = cache.find(componentId); found != cache.end()) return &found->second;
        if (discovered.insert(componentId).second && discovered.size() > kMaxComponentDocuments) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2123", "UI component dependency graph exceeds 512 documents", scenePath));
            return nullptr;
        }
        const auto sourceDocument = loader(componentId);
        if (!sourceDocument) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2111", "UI component source could not be loaded: " + componentId, scenePath));
            return nullptr;
        }
        if (sourceDocument->json.size() > kMaxComponentSourceBytes) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2125",
                                                   "UI component source exceeds the 8 MiB byte budget: " + componentId,
                                                   sourceDocument->sourcePath));
            return nullptr;
        }
        const auto parsed = sdk::ParseUiComponent(sourceDocument->json);
        if (!parsed.Valid()) {
            auto parsedDiagnostics = ComponentParseDiagnostics(parsed, sourceDocument->sourcePath);
            diagnostics.insert(diagnostics.end(), std::make_move_iterator(parsedDiagnostics.begin()), std::make_move_iterator(parsedDiagnostics.end()));
            return nullptr;
        }
        if (parsed.document.content.id != componentId) {
            diagnostics.push_back(ComponentError(
                "PXUISTUDIO2112", "UI component source identity does not match request: " + componentId,
                sourceDocument->sourcePath));
            return nullptr;
        }
        if (parsed.document.content.nodes.size() > kMaxComponentDocumentNodes) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2124", "UI component source exceeds the 4096 node document budget", sourceDocument->sourcePath));
            return nullptr;
        }
        if (parsed.document.content.nodes.size() > kMaxComponentGraphNodes - std::min(loadedNodeCount, kMaxComponentGraphNodes)) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2124", "UI component dependency graph exceeds 65536 nodes", sourceDocument->sourcePath));
            return nullptr;
        }
        loadedNodeCount += parsed.document.content.nodes.size();
        active.insert(componentId);
        for (const auto& node : parsed.document.content.nodes) {
            if (node.componentInstance && node.id == node.componentInstance->instanceRootId) (void)load(node.componentInstance->componentId, depth + 1);
        }
        active.erase(componentId);
        if (!diagnostics.empty()) return nullptr;
        auto [inserted, unused] = cache.emplace(componentId, CachedComponent{ parsed.document, sourceDocument->sourcePath });
        (void)unused;
        return &inserted->second;
    };

    using RuntimeMapping = std::unordered_map<std::string, sdk::UiNode*>;
    const auto completeProjection = [&](const CachedComponent& component, const RuntimeMapping& mapped, const std::string& runtimeRootId) {
        bool complete = true;
        if (mapped.size() != component.document.content.nodes.size()) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2114", "UI component instance is not a complete source projection", scenePath, runtimeRootId));
            complete = false;
        }
        for (const auto& sourceNode : component.document.content.nodes) {
            if (!mapped.contains(sourceNode.id)) {
                diagnostics.push_back(ComponentError("PXUISTUDIO2114",
                                                       "UI component instance is missing source node: " + sourceNode.id,
                                                       scenePath, runtimeRootId));
                complete = false;
            }
        }
        const auto root = mapped.find(component.document.content.rootId);
        if (root == mapped.end() || root->second->id != runtimeRootId) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2114", "UI component root projection lost its stable identity", scenePath, runtimeRootId));
            complete = false;
        }
        return complete;
    };

    const auto applyPublicApi = [&](const CachedComponent& component, const sdk::UiComponentInstance& instance,
                                    const RuntimeMapping& mapped, const std::string& runtimeRootId) {
        std::unordered_map<std::string, const sdk::UiComponentProperty*> properties;
        for (const auto& property : component.document.componentInterface.properties)
            properties.emplace(property.id, &property);
        for (const auto& [propertyId, authored] : instance.publicProperties) {
            const auto property = properties.find(propertyId);
            if (property == properties.end()) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2115", "UI component instance references an undeclared public property: " + propertyId,
                    scenePath, runtimeRootId));
                continue;
            }
            const auto value = ComponentValue(property->second->valueType, authored);
            const auto target = mapped.find(property->second->nodeId);
            if (!value || target == mapped.end() || !ApplyComponentProperty(*target->second, property->second->property, *value)) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2117",
                    "UI document public property cannot be applied to its declared target: " + propertyId, scenePath,
                    runtimeRootId, property->second->property));
            }
        }

        std::unordered_map<std::string, const sdk::UiComponentSignal*> signals;
        for (const auto& signal : component.document.componentInterface.signals) signals.emplace(signal.id, &signal);
        for (const auto& [signalId, action] : instance.publicSignals) {
            const auto signal = signals.find(signalId);
            if (signal == signals.end()) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2118", "UI component instance references an undeclared public signal: " + signalId,
                    scenePath, runtimeRootId));
                continue;
            }
            if (!action) continue;
            const auto target = mapped.find(signal->second->nodeId);
            std::unordered_set<std::string> arguments;
            for (const auto& argument : signal->second->arguments) arguments.insert(argument.id);
            const bool mappingValid = std::ranges::all_of(action->argumentBindings, [&](const auto& mapping) { return arguments.contains(mapping.second); });
            if (target == mapped.end() || !mappingValid) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2119", "UI document public signal target or argument mapping is invalid", scenePath,
                    runtimeRootId));
                continue;
            }
            target->second->resolvedSignalActions.push_back({ signal->second->signal, action->action, signal->second->arguments, action->argumentBindings });
        }

        std::unordered_map<std::string, const sdk::UiComponentSlotDefinition*> slots;
        for (const auto& slot : component.document.componentInterface.slots) slots.emplace(slot.id, &slot);
        for (const auto& slotNode : document.nodes) {
            if (!slotNode.componentSlot || slotNode.componentSlot->instanceRootId != runtimeRootId) continue;
            const auto slot = slots.find(slotNode.componentSlot->slotId);
            if (slot == slots.end()) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2120",
                    "UI component instance references an undeclared slot: " + slotNode.componentSlot->slotId, scenePath,
                    slotNode.id));
                continue;
            }
            const auto target = mapped.find(slot->second->nodeId);
            if (target == mapped.end() || !slotNode.parentId || *slotNode.parentId != target->second->id) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2121", "UI document slot content is not projected to its declared target", scenePath,
                    slotNode.id));
            }
        }
    };

    std::function<void(const CachedComponent&, const sdk::UiComponentInstance&, const RuntimeMapping&, const std::string&, std::size_t)> applyInstance;
    applyInstance = [&](const CachedComponent& component, const sdk::UiComponentInstance& instance,
                        const RuntimeMapping& mapped, const std::string& runtimeRootId, const std::size_t depth) {
        if (depth > kMaxComponentDepth) {
            diagnostics.push_back(ComponentError("PXUISTUDIO2122", "UI component application exceeds depth 32", scenePath, runtimeRootId));
            return;
        }
        if (!completeProjection(component, mapped, runtimeRootId)) return;
        applyPublicApi(component, instance, mapped, runtimeRootId);

        for (const auto& nestedRoot : component.document.content.nodes) {
            if (!nestedRoot.componentInstance || nestedRoot.id != nestedRoot.componentInstance->instanceRootId)
                continue;
            const auto& nestedInstance = *nestedRoot.componentInstance;
            const CachedComponent* nested = load(nestedInstance.componentId, depth + 1);
            if (!nested) continue;
            RuntimeMapping nestedMapped;
            bool nestedPathsValid = true;
            for (const auto& sourceNode : component.document.content.nodes) {
                if (!sourceNode.componentInstance || sourceNode.componentInstance->instanceRootId != nestedRoot.id ||
                    sourceNode.componentInstance->componentId != nestedInstance.componentId)
                    continue;
                const auto runtimeNode = mapped.find(sourceNode.id);
                if (runtimeNode == mapped.end()) continue;
                const auto nestedSourceNode =
                    std::ranges::find_if(nested->document.content.nodes, [&](const sdk::UiNode& candidate) {
                        return candidate.id == sourceNode.componentInstance->sourceNodeId;
                    });
                std::vector<std::string> expected{ nestedInstance.componentId };
                if (nestedSourceNode != nested->document.content.nodes.end() && nestedSourceNode->componentInstance) {
                    expected.push_back(nestedSourceNode->componentInstance->instanceRootId);
                    expected.push_back(nestedSourceNode->componentInstance->componentId);
                    expected.push_back(nestedSourceNode->componentInstance->sourceNodeId);
                }
                else {
                    expected.push_back(sourceNode.componentInstance->sourceNodeId);
                }
                if (sourceNode.componentInstance->sourcePath != expected) {
                    diagnostics.push_back(ComponentError(
                        "PXUISTUDIO2126",
                        "Nested UI document sourcePath does not match its UUID-authoritative source projection",
                        component.sourcePath, sourceNode.id));
                    nestedPathsValid = false;
                }
                nestedMapped.emplace(sourceNode.componentInstance->sourceNodeId, runtimeNode->second);
            }
            const auto nestedRuntimeRoot = mapped.find(nestedRoot.id);
            if (nestedRuntimeRoot == mapped.end()) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2114", "Nested UI component root is missing from the Runtime projection", scenePath,
                    runtimeRootId));
                continue;
            }
            if (!nestedPathsValid) continue;
            applyInstance(*nested, nestedInstance, nestedMapped, nestedRuntimeRoot->second->id, depth + 1);
        }
    };

    for (auto& root : document.nodes) {
        if (!root.componentInstance || root.id != root.componentInstance->instanceRootId) continue;
        const auto& instance = *root.componentInstance;
        const CachedComponent* component = load(instance.componentId, 1);
        if (!component) continue;
        RuntimeMapping mapped;
        for (auto& candidate : document.nodes) {
            if (candidate.componentInstance && candidate.componentInstance->instanceRootId == root.id &&
                candidate.componentInstance->componentId == instance.componentId)
                mapped.emplace(candidate.componentInstance->sourceNodeId, &candidate);
        }
        if (!completeProjection(*component, mapped, root.id)) continue;
        bool pathsValid = true;
        for (const auto& sourceNode : component->document.content.nodes) {
            const auto runtimeNode = mapped.find(sourceNode.id);
            if (runtimeNode == mapped.end() || !runtimeNode->second->componentInstance) continue;
            std::vector<std::string> expected{ instance.componentId };
            if (sourceNode.componentInstance) {
                expected.push_back(sourceNode.componentInstance->instanceRootId);
                expected.push_back(sourceNode.componentInstance->componentId);
                expected.push_back(sourceNode.componentInstance->sourceNodeId);
            }
            else {
                expected.push_back(sourceNode.id);
            }
            if (runtimeNode->second->componentInstance->sourcePath != expected) {
                diagnostics.push_back(ComponentError(
                    "PXUISTUDIO2126", "UI component sourcePath does not match the UUID-authoritative source projection",
                    scenePath, runtimeNode->second->id));
                pathsValid = false;
            }
        }
        if (pathsValid) applyInstance(*component, instance, mapped, root.id, 1);
    }
    if (!diagnostics.empty()) return Result<sdk::UiDocument>::Failure(std::move(diagnostics));
    return Result<sdk::UiDocument>::Success(std::move(document));
}

}  // namespace px::ui
