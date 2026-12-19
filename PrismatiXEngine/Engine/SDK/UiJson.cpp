#include "Engine/SDK/UiJson.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <type_traits>
#include <vector>

namespace px::sdk {
namespace {

using OrderedJson = nlohmann::ordered_json;

const char* KindName(const UiNodeKind kind) {
    switch (kind) {
        case UiNodeKind::Control: return "control";
        case UiNodeKind::Label: return "label";
        case UiNodeKind::Button: return "button";
        case UiNodeKind::Image: return "image";
        case UiNodeKind::Stack: return "stack";
        case UiNodeKind::HBox: return "hbox";
        case UiNodeKind::VBox: return "vbox";
        case UiNodeKind::Grid: return "grid";
        case UiNodeKind::Group: return "group";
        case UiNodeKind::Leaf: return "leaf";
    }
    return "control";
}

OrderedJson Value(const UiValue& value) {
    return std::visit([](const auto& item) -> OrderedJson {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::monostate>) return nullptr;
        else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::int64_t> ||
                           std::is_same_v<T, double> || std::is_same_v<T, std::string>)
            return item;
        else if constexpr (std::is_same_v<T, UiVec2Value>)
            return OrderedJson{{"type", "vec2"}, {"x", item.x}, {"y", item.y}};
        else if constexpr (std::is_same_v<T, UiRectValue>)
            return OrderedJson{{"type", "rect"}, {"x", item.x}, {"y", item.y},
                        {"width", item.width}, {"height", item.height}};
        else if constexpr (std::is_same_v<T, UiColorValue>)
            return OrderedJson{{"type", "color"}, {"value", item.value}};
        else if constexpr (std::is_same_v<T, UiNodeReferenceValue>)
            return OrderedJson{{"type", "nodeReference"}, {"nodeId", item.nodeId}};
        else if constexpr (std::is_same_v<T, UiUuidValue>)
            return OrderedJson{{"type", "uuid"}, {"value", item.value}};
        else if constexpr (std::is_same_v<T, UiResourceValue>)
            return OrderedJson{{"type", "resource"}, {"value", item.value}};
        else if constexpr (std::is_same_v<T, UiTokenValue>)
            return OrderedJson{{"type", "token"}, {"value", item.value}};
        else return OrderedJson::parse(item.json);  // UiArrayValue / UiObjectValue
    }, value);
}

// Sorted keys keep the export stable across runs of the unordered maps.
template <typename Map, typename Encode>
OrderedJson SortedObject(const Map& map, Encode encode) {
    std::vector<std::string> keys;
    keys.reserve(map.size());
    for (const auto& [key, _] : map) keys.push_back(key);
    std::ranges::sort(keys);
    OrderedJson object = OrderedJson::object();
    for (const auto& key : keys) object[key] = encode(map.at(key));
    return object;
}

OrderedJson Node(const UiNode& node) {
    OrderedJson layout{
        {"mode", node.layout.mode == UiLayoutMode::Free ? "free" : "container"},
        {"x", node.layout.x}, {"y", node.layout.y},
        {"width", node.layout.width}, {"height", node.layout.height},
        {"anchorX", node.layout.anchorX}, {"anchorY", node.layout.anchorY},
        {"anchorRight", node.layout.anchorRight}, {"anchorBottom", node.layout.anchorBottom},
        {"pivotX", node.layout.pivotX}, {"pivotY", node.layout.pivotY},
        {"margin", node.layout.margin},
        {"alignment", node.layout.alignment}, {"sizeRule", node.layout.sizeRule}};
    OrderedJson appearance{{"backgroundColor", node.appearance.backgroundColor},
                    {"textColor", node.appearance.textColor},
                    {"opacity", node.appearance.opacity},
                    {"disabledOpacity", node.appearance.disabledOpacity}};
    if (node.appearance.styleToken) appearance["styleToken"] = *node.appearance.styleToken;
    if (node.appearance.hoverBackgroundColor)
        appearance["hoverBackgroundColor"] = *node.appearance.hoverBackgroundColor;
    if (node.appearance.focusColor) appearance["focusColor"] = *node.appearance.focusColor;
    // Box decoration is written only when used, so documents without it keep
    // their canonical bytes.
    const auto& box = node.appearance;
    if (box.cornerRadius != 0.0f) appearance["cornerRadius"] = box.cornerRadius;
    if (box.borderWidth != 0.0f) appearance["borderWidth"] = box.borderWidth;
    if (box.borderColor) appearance["borderColor"] = *box.borderColor;
    if (box.hoverBorderColor) appearance["hoverBorderColor"] = *box.hoverBorderColor;
    if (box.hoverTextColor) appearance["hoverTextColor"] = *box.hoverTextColor;
    if (box.pressedBackgroundColor) appearance["pressedBackgroundColor"] = *box.pressedBackgroundColor;
    if (box.pressedBorderColor) appearance["pressedBorderColor"] = *box.pressedBorderColor;
    if (box.pressedTextColor) appearance["pressedTextColor"] = *box.pressedTextColor;
    if (box.disabledBackgroundColor) appearance["disabledBackgroundColor"] = *box.disabledBackgroundColor;
    if (box.disabledBorderColor) appearance["disabledBorderColor"] = *box.disabledBorderColor;
    if (box.disabledTextColor) appearance["disabledTextColor"] = *box.disabledTextColor;
    if (box.gradientColor) appearance["gradientColor"] = *box.gradientColor;
    if (box.gradientHorizontal) appearance["gradientDirection"] = "horizontal";
    if (box.shadowColor) appearance["shadowColor"] = *box.shadowColor;
    if (box.shadowBlur != 0.0f) appearance["shadowBlur"] = box.shadowBlur;
    if (box.shadowOffsetX != 0.0f) appearance["shadowOffsetX"] = box.shadowOffsetX;
    if (box.shadowOffsetY != 0.0f) appearance["shadowOffsetY"] = box.shadowOffsetY;

    OrderedJson out{{"id", node.id},
             {"parentId", node.parentId ? OrderedJson(*node.parentId) : OrderedJson(nullptr)},
             {"order", node.order}, {"kind", KindName(node.kind)}};
    if (node.runtimeType) out["runtimeType"] = *node.runtimeType;
    out["name"] = node.name;
    out["visible"] = node.visible;
    out["locked"] = node.locked;
    out["layout"] = std::move(layout);
    if (!node.text.empty()) out["text"] = node.text;
    if (node.assetId) out["assetId"] = *node.assetId;
    out["appearance"] = std::move(appearance);
    if (node.onClick)
        out["onClick"] = OrderedJson{{"id", node.onClick->id},
                              {"arguments", SortedObject(node.onClick->arguments, Value)}};
    if (!node.accessibilityLabel.empty()) out["accessibilityLabel"] = node.accessibilityLabel;
    if (!node.accessibilityRole.empty()) out["accessibilityRole"] = node.accessibilityRole;
    if (!node.accessibilityDescription.empty())
        out["accessibilityDescription"] = node.accessibilityDescription;
    if (node.accessibilityFocusOrder != 0)
        out["accessibilityFocusOrder"] = node.accessibilityFocusOrder;
    out["runtimeProperties"] = SortedObject(node.runtimeProperties, Value);
    out["bindings"] = SortedObject(node.bindings, [](const UiPropertyBinding& binding) {
        OrderedJson value = OrderedJson::object();
        if (!binding.path.empty()) value["path"] = binding.path;
        if (!binding.formatter.empty()) value["formatter"] = binding.formatter;
        if (!binding.templateText.empty()) value["template"] = binding.templateText;
        if (binding.format) {
            OrderedJson format = OrderedJson::object();
            if (binding.format->decimals) format["decimals"] = *binding.format->decimals;
            if (binding.format->grouping) format["grouping"] = true;
            if (binding.format->scale != 1.0) format["scale"] = binding.format->scale;
            if (!binding.format->prefix.empty()) format["prefix"] = binding.format->prefix;
            if (!binding.format->suffix.empty()) format["suffix"] = binding.format->suffix;
            value["format"] = std::move(format);
        }
        if (binding.compare) {
            OrderedJson compare{{"op", binding.compare->op}};
            if (binding.compare->value) compare["value"] = *binding.compare->value;
            else compare["path"] = binding.compare->path;
            value["compare"] = std::move(compare);
        }
        return value;
    });
    if (node.itemSource) {
        OrderedJson source{{"path", node.itemSource->path}, {"key", node.itemSource->key}};
        if (!node.itemSource->placement.empty()) source["placement"] = node.itemSource->placement;
        out["itemSource"] = std::move(source);
    }
    return out;
}

}  // namespace

std::optional<std::string> WriteUiSceneJson(const UiDocument& document) {
    if (!document.behaviorGraph.nodes.empty() || !document.behaviorTriggers.empty() ||
        !document.visualStateGroups.empty() || document.animations.has_value())
        return std::nullopt;
    for (const auto& node : document.nodes)
        if (node.componentInstance || node.componentSlot) return std::nullopt;
    OrderedJson nodes = OrderedJson::array();
    for (const auto& node : document.nodes) nodes.push_back(Node(node));
    OrderedJson theme = OrderedJson::array();
    for (const auto& token : document.theme)
        theme.push_back(OrderedJson{{"id", token.id}, {"name", token.name}, {"value", token.value}});
    const OrderedJson out{{"format", "PrismatiXUIScene"}, {"schemaRevision", document.schemaRevision},
                   {"id", document.id}, {"revision", document.revision},
                   {"name", document.name}, {"width", document.width},
                   {"height", document.height}, {"rootId", document.rootId},
                   {"nodes", std::move(nodes)}, {"theme", std::move(theme)},
                   {"behaviorGraph", OrderedJson{{"nodes", OrderedJson::array()}, {"links", OrderedJson::array()},
                                          {"groups", OrderedJson::array()}}},
                   {"behaviorTriggers", OrderedJson::array()},
                   {"visualStateGroups", OrderedJson::array()}};
    return out.dump(2);
}

}  // namespace px::sdk
