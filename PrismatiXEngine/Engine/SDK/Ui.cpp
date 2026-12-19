#include "Engine/SDK/Ui.h"
#include "Engine/SDK/UiParseInternal.h"

#include "Engine/UI/Actions/PlayerActionContract.h"
#include "Engine/Core/IndexedPropertyPath.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <unordered_set>

namespace px::sdk {

using namespace ui_parse;

namespace {

bool OwnsLayout(const UiNodeKind kind) {
    return kind == UiNodeKind::Stack || kind == UiNodeKind::HBox ||
           kind == UiNodeKind::VBox || kind == UiNodeKind::Grid;
}

bool ParseActionValue(const Json& value, UiActionValue& output) {
    // Action ResourceRefs may point directly at an owned project resource;
    // control properties still use catalog UUIDs through ParseValue.
    if (value.is_object() && value.size() == 2 && value.contains("type") &&
        value["type"].is_string() && value["type"] == "resource" &&
        value.contains("value") && value["value"].is_string()) {
        const auto path = value["value"].get<std::string>();
        if (!path.empty() && path.size() <= 4096 && path.front() != '/' &&
            path.find('\\') == std::string::npos &&
            path.find(':') == std::string::npos &&
            path.find('\0') == std::string::npos) {
            bool safe = true;
            std::size_t start = 0;
            while (start < path.size()) {
                const auto end = path.find('/', start);
                const auto segment = std::string_view(path).substr(
                    start, end == std::string::npos ? end : end - start);
                if (segment.empty() || segment == "." || segment == "..") {
                    safe = false;
                    break;
                }
                if (end == std::string::npos) break;
                start = end + 1;
            }
            if (safe && path.back() != '/') {
                output = UiResourceValue{path};
                return true;
            }
        }
    }
    if (!ParseValue(value, output)) return false;
    return true;
}

bool ValidAction(const UiAction& action) {
    if (const auto* spec = ui::FindPlayerAction(action.id)) {
        if (spec->argument == ui::PlayerActionArgument::None) return action.arguments.empty();
        const auto found = action.arguments.find(std::string(spec->argumentKey));
        if (action.arguments.size() != 1 || found == action.arguments.end()) return false;
        const UiValue& value = found->second;
        switch (spec->argument) {
        case ui::PlayerActionArgument::Integer:
            if (const auto* text = std::get_if<std::string>(&value))
                return *text == "$index" || *text == "$key";
            return std::holds_alternative<std::int64_t>(value);
        case ui::PlayerActionArgument::Boolean: return std::holds_alternative<bool>(value);
        case ui::PlayerActionArgument::Text: return std::holds_alternative<std::string>(value);
        case ui::PlayerActionArgument::None: break;
        }
        return false;
    }
    // Extension Action identity and parameter contracts are owned by the
    // versioned runtime ActionCatalog loaded from the extension manifest. The
    // UI document parser only enforces a safe namespaced identity and values it
    // can round-trip; dispatch performs catalog/provider validation.
    return KnownAction(action.id);
}

bool ParsePublicSignalBinding(
    const Json& value, std::optional<UiComponentSignalBinding>& output) {
    if (value.is_null()) {
        output.reset();
        return true;
    }
    if (!value.is_object() || value.size() < 2 || value.size() > 3)
        return false;
    for (auto item = value.begin(); item != value.end(); ++item)
        if (item.key() != "id" && item.key() != "arguments" &&
            item.key() != "argumentBindings")
            return false;
    UiComponentSignalBinding binding;
    if (!ReadString(value, "id", binding.action.id) ||
        !KnownAction(binding.action.id))
        return false;
    const auto arguments = value.find("arguments");
    if (arguments == value.end() || !arguments->is_object()) return false;
    for (auto argument = arguments->begin(); argument != arguments->end();
         ++argument) {
        UiActionValue parsed;
        if (argument.key().empty() ||
            !ParseActionValue(argument.value(), parsed))
            return false;
        binding.action.arguments.emplace(argument.key(), std::move(parsed));
    }
    const auto mappings = value.find("argumentBindings");
    if (mappings != value.end()) {
        const auto identity = [](const std::string_view name) {
            if (name.empty() || name.size() > 128 ||
                !(std::isalpha(static_cast<unsigned char>(name.front())) ||
                  name.front() == '_'))
                return false;
            return std::ranges::all_of(name.substr(1), [](const char character) {
                return std::isalnum(static_cast<unsigned char>(character)) ||
                       character == '_' || character == '.' || character == '-';
            });
        };
        if (!mappings->is_object() || mappings->size() > 256)
            return false;
        for (auto mapping = mappings->begin(); mapping != mappings->end();
             ++mapping) {
            if (!identity(mapping.key()) || !mapping.value().is_string())
                return false;
            auto source = mapping.value().get<std::string>();
            if (!identity(source)) return false;
            binding.argumentBindings.emplace(mapping.key(), std::move(source));
        }
    }
    output = std::move(binding);
    return true;
}

}  // namespace

UiParseResult ParseUi(const std::string_view text) {
    UiParseResult result;
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        AddDiagnostic(result, "PXSDKUI1001", "UI document must be a JSON object");
        return result;
    }
    if (root.value("format", std::string{}) != "PrismatiXUIScene")
        AddDiagnostic(result, "PXSDKUI1002", "UI document format is not PrismatiXUIScene");
    const auto schemaRevision = root.find("schemaRevision");
    if (schemaRevision == root.end() || !schemaRevision->is_number_unsigned() ||
        schemaRevision->get<std::uint32_t>() != 1)
        AddDiagnostic(result, "PXSDKUI1003", "Unsupported UI document schema revision");
    else
        result.document.schemaRevision = schemaRevision->get<std::uint32_t>();
    if (!ReadString(root, "id", result.document.id) || !IsUuid(result.document.id))
        AddDiagnostic(result, "PXSDKUI1004", "UI document id must be a UUID");
    const auto revision = root.find("revision");
    if (revision == root.end() || !revision->is_number_unsigned())
        AddDiagnostic(result, "PXSDKUI1005", "UI document revision is required");
    else result.document.revision = revision->get<std::uint64_t>();
    if (!ReadString(root, "name", result.document.name))
        AddDiagnostic(result, "PXSDKUI1006", "UI document name is required");
    const auto width = root.find("width"), height = root.find("height");
    if (width == root.end() || !width->is_number_unsigned() || width->get<std::uint32_t>() == 0 ||
        height == root.end() || !height->is_number_unsigned() || height->get<std::uint32_t>() == 0) {
        AddDiagnostic(result, "PXSDKUI1007", "UI document artboard size must be positive");
    } else {
        result.document.width = width->get<std::uint32_t>();
        result.document.height = height->get<std::uint32_t>();
    }
    if (!ReadString(root, "rootId", result.document.rootId) || !IsUuid(result.document.rootId))
        AddDiagnostic(result, "PXSDKUI1008", "UI document rootId must be a UUID");

    const auto nodes = root.find("nodes");
    if (nodes == root.end() || !nodes->is_array()) {
        AddDiagnostic(result, "PXSDKUI1009", "UI document nodes must be an array");
        return result;
    }
    std::unordered_set<std::string> identities;
    std::unordered_set<std::string> siblingOrders;
    result.document.nodes.reserve(nodes->size());
    for (std::size_t index = 0; index < nodes->size(); ++index) {
        const Json& item = (*nodes)[index];
        if (!item.is_object()) {
            AddDiagnostic(result, "PXSDKUI1010", "UI node must be an object", index);
            continue;
        }
        UiNode node;
        bool valid = true;
        static const std::unordered_set<std::string> canonicalNodeFields{
            "id", "parentId", "order", "kind", "runtimeType", "name",
            "visible", "locked", "layout", "text", "assetId", "appearance",
            "onClick", "accessibilityLabel", "accessibilityRole",
            "accessibilityDescription", "accessibilityFocusOrder",
            "runtimeProperties", "bindings", "itemSource", "componentInstance", "componentSlot"};
        for (auto field = item.begin(); field != item.end(); ++field) {
            if (!canonicalNodeFields.contains(field.key())) {
                AddDiagnostic(result, "PXSDKUI1066",
                              "UI node contains a removed or unknown field: " + field.key(), index);
                valid = false;
            }
        }
        if (!ReadString(item, "id", node.id) || !IsUuid(node.id) ||
            !identities.insert(node.id).second) {
            AddDiagnostic(result, "PXSDKUI1011", "UI node id must be a unique UUID", index);
            valid = false;
        }
        const auto parentId = item.find("parentId");
        if (parentId == item.end() || (!parentId->is_null() && !parentId->is_string())) {
            AddDiagnostic(result, "PXSDKUI1012", "UI node parentId must be a UUID or null", index);
            valid = false;
        } else if (parentId->is_string()) {
            node.parentId = parentId->get<std::string>();
            if (!IsUuid(*node.parentId)) {
                AddDiagnostic(result, "PXSDKUI1012", "UI node parentId must be a UUID or null", index);
                valid = false;
            }
        }
        const auto order = item.find("order");
        if (order == item.end() || !order->is_number_unsigned()) {
            AddDiagnostic(result, "PXSDKUI1013", "UI node order must be unsigned", index);
            valid = false;
        } else node.order = order->get<std::uint32_t>();
        const std::string siblingKey = node.parentId.value_or("<root>") + ":" + std::to_string(node.order);
        if (!siblingOrders.insert(siblingKey).second) {
            AddDiagnostic(result, "PXSDKUI1014", "UI sibling order must be unique", index);
            valid = false;
        }
        std::string kind;
        const auto parsedKind = ReadString(item, "kind", kind)
                                    ? ParseKind(kind)
                                    : std::nullopt;
        if (!parsedKind) {
            AddDiagnostic(result, "PXSDKUI1015", "UI node kind is unsupported", index);
            valid = false;
        } else node.kind = *parsedKind;
        const auto runtimeType = item.find("runtimeType");
        if (runtimeType != item.end()) {
            std::string value;
            if (!runtimeType->is_string() ||
                !ReadString(item, "runtimeType", value) ||
                !std::all_of(value.begin(), value.end(), [](const char byte) {
                    const auto character = static_cast<unsigned char>(byte);
                    return std::isalnum(character) || byte == '_' ||
                           byte == '-' || byte == '.';
                })) {
                AddDiagnostic(result, "PXSDKUI1018",
                              "UI node runtimeType is invalid", index);
                valid = false;
            } else {
                node.runtimeType = std::move(value);
            }
        }
        if (node.kind == UiNodeKind::Leaf && !node.runtimeType) {
            AddDiagnostic(result, "PXSDKUI1018",
                          "UI leaf nodes require a runtimeType",
                          index);
            valid = false;
        }
        if (!ReadString(item, "name", node.name)) {
            AddDiagnostic(result, "PXSDKUI1016", "UI node name is required", index);
            valid = false;
        }
        const auto visible = item.find("visible"), locked = item.find("locked");
        if (visible == item.end() || !visible->is_boolean() ||
            locked == item.end() || !locked->is_boolean()) {
            AddDiagnostic(result, "PXSDKUI1017", "UI node visibility and lock state are required", index);
            valid = false;
        } else {
            node.visible = visible->get<bool>();
            node.locked = locked->get<bool>();
        }

        const auto layout = item.find("layout");
        if (layout == item.end() || !layout->is_object()) {
            AddDiagnostic(result, "PXSDKUI1020", "UI node layout is required", index);
            valid = false;
        } else {
            bool layoutValid = true;
            std::string mode;
            if (!ReadString(*layout, "mode", mode) || (mode != "free" && mode != "container")) layoutValid = false;
            else node.layout.mode = mode == "free" ? UiLayoutMode::Free : UiLayoutMode::Container;
            layoutValid = ReadFiniteFloat(*layout, "x", node.layout.x) &&
                          ReadFiniteFloat(*layout, "y", node.layout.y) &&
                          ReadFiniteFloat(*layout, "width", node.layout.width) &&
                          ReadFiniteFloat(*layout, "height", node.layout.height) &&
                          ReadFiniteFloat(*layout, "anchorX", node.layout.anchorX) &&
                          ReadFiniteFloat(*layout, "anchorY", node.layout.anchorY) &&
                          ReadFiniteFloat(*layout, "pivotX", node.layout.pivotX) &&
                          ReadFiniteFloat(*layout, "pivotY", node.layout.pivotY) &&
                          ReadFiniteFloat(*layout, "margin", node.layout.margin) &&
                          layoutValid;
            layoutValid = ReadString(*layout, "alignment", node.layout.alignment) &&
                          ReadString(*layout, "sizeRule", node.layout.sizeRule) &&
                          layoutValid;
            node.layout.anchorRight = node.layout.anchorX;
            node.layout.anchorBottom = node.layout.anchorY;
            layoutValid = ReadFiniteFloat(*layout, "anchorRight",
                                          node.layout.anchorRight) &&
                          ReadFiniteFloat(*layout, "anchorBottom",
                                          node.layout.anchorBottom) &&
                          layoutValid;
            if (!layoutValid || node.layout.width <= 0.0f || node.layout.height <= 0.0f ||
                node.layout.anchorX < 0.0f || node.layout.anchorX > 1.0f ||
                node.layout.anchorY < 0.0f || node.layout.anchorY > 1.0f ||
                node.layout.anchorRight < node.layout.anchorX ||
                node.layout.anchorRight > 1.0f ||
                node.layout.anchorBottom < node.layout.anchorY ||
                node.layout.anchorBottom > 1.0f ||
                node.layout.pivotX < 0.0f || node.layout.pivotX > 1.0f ||
                node.layout.pivotY < 0.0f || node.layout.pivotY > 1.0f ||
                (node.layout.alignment != "start" && node.layout.alignment != "center" &&
                 node.layout.alignment != "end" && node.layout.alignment != "fill") ||
                (node.layout.sizeRule != "fixed" && node.layout.sizeRule != "fill" &&
                 node.layout.sizeRule != "content")) {
                AddDiagnostic(result, "PXSDKUI1021", "UI node layout is invalid", index);
                valid = false;
            }
        }

        const auto nodeText = item.find("text");
        if (nodeText != item.end() && (!nodeText->is_string() ||
            nodeText->get_ref<const std::string&>().size() > 1048576)) {
            AddDiagnostic(result, "PXSDKUI1022", "UI node text is invalid", index);
            valid = false;
        } else if (nodeText != item.end()) node.text = nodeText->get<std::string>();
        const auto assetId = item.find("assetId");
        if (assetId != item.end() && !assetId->is_null()) {
            if (!assetId->is_string() || !IsUuid(assetId->get_ref<const std::string&>())) {
                AddDiagnostic(result, "PXSDKUI1022", "UI node assetId must be a UUID or null", index);
                valid = false;
            } else node.assetId = assetId->get<std::string>();
        }

        const auto appearance = item.find("appearance");
        if (appearance != item.end() && !appearance->is_object()) {
            AddDiagnostic(result, "PXSDKUI1023", "UI node appearance is invalid", index);
            valid = false;
        } else if (appearance != item.end()) {
            bool appearanceValid = true;
            const auto readOptionalColor = [&](const char* key, std::optional<std::string>& output) {
                const auto found = appearance->find(key);
                if (found == appearance->end() || found->is_null()) return true;
                if (!found->is_string()) return false;
                output = found->get<std::string>();
                return IsColor(*output);
            };
            const auto readColor = [&](const char* key, std::string& output) {
                const auto found = appearance->find(key);
                if (found == appearance->end()) return true;
                if (!found->is_string() || !IsColor(found->get_ref<const std::string&>())) return false;
                output = found->get<std::string>(); return true;
            };
            const auto styleToken = appearance->find("styleToken");
            if (styleToken != appearance->end() &&
                !styleToken->is_null() && !styleToken->is_string()) appearanceValid = false;
            else if (styleToken != appearance->end() && styleToken->is_string())
                node.appearance.styleToken = styleToken->get<std::string>();
            const auto opacity = appearance->find("opacity");
            if (opacity != appearance->end() &&
                (!opacity->is_number() || !ReadFiniteFloat(*appearance, "opacity", node.appearance.opacity)))
                appearanceValid = false;
            const auto disabledOpacity = appearance->find("disabledOpacity");
            if (disabledOpacity != appearance->end() &&
                (!disabledOpacity->is_number() || !ReadFiniteFloat(*appearance, "disabledOpacity", node.appearance.disabledOpacity)))
                appearanceValid = false;
            if (!readColor("backgroundColor", node.appearance.backgroundColor) ||
                !readColor("textColor", node.appearance.textColor) ||
                node.appearance.opacity < 0.0f || node.appearance.opacity > 1.0f ||
                node.appearance.disabledOpacity < 0.0f || node.appearance.disabledOpacity > 1.0f ||
                !readOptionalColor("hoverBackgroundColor", node.appearance.hoverBackgroundColor) ||
                !readOptionalColor("focusColor", node.appearance.focusColor) ||
                !readOptionalColor("borderColor", node.appearance.borderColor) ||
                !readOptionalColor("hoverBorderColor", node.appearance.hoverBorderColor) ||
                !readOptionalColor("hoverTextColor", node.appearance.hoverTextColor) ||
                !readOptionalColor("pressedBackgroundColor", node.appearance.pressedBackgroundColor) ||
                !readOptionalColor("pressedBorderColor", node.appearance.pressedBorderColor) ||
                !readOptionalColor("pressedTextColor", node.appearance.pressedTextColor) ||
                !readOptionalColor("disabledBackgroundColor", node.appearance.disabledBackgroundColor) ||
                !readOptionalColor("disabledBorderColor", node.appearance.disabledBorderColor) ||
                !readOptionalColor("disabledTextColor", node.appearance.disabledTextColor) ||
                !readOptionalColor("gradientColor", node.appearance.gradientColor) ||
                !readOptionalColor("shadowColor", node.appearance.shadowColor)) appearanceValid = false;
            const auto readBoxNumber = [&](const char* key, float& output,
                                           const float minimum, const float maximum) {
                const auto found = appearance->find(key);
                if (found == appearance->end()) return true;
                return found->is_number() && ReadFiniteFloat(*appearance, key, output) &&
                       output >= minimum && output <= maximum;
            };
            if (!readBoxNumber("cornerRadius", node.appearance.cornerRadius, 0.0f, 4096.0f) ||
                !readBoxNumber("borderWidth", node.appearance.borderWidth, 0.0f, 256.0f) ||
                !readBoxNumber("shadowBlur", node.appearance.shadowBlur, 0.0f, 2048.0f) ||
                !readBoxNumber("shadowOffsetX", node.appearance.shadowOffsetX, -4096.0f, 4096.0f) ||
                !readBoxNumber("shadowOffsetY", node.appearance.shadowOffsetY, -4096.0f, 4096.0f))
                appearanceValid = false;
            if (const auto direction = appearance->find("gradientDirection");
                direction != appearance->end()) {
                if (!direction->is_string() ||
                    (*direction != "vertical" && *direction != "horizontal"))
                    appearanceValid = false;
                else node.appearance.gradientHorizontal = *direction == "horizontal";
            }
            if (!appearanceValid) {
                AddDiagnostic(result, "PXSDKUI1023", "UI node appearance is invalid", index);
                valid = false;
            }
        }

        const auto onClick = item.find("onClick");
        if (onClick != item.end()) {
            if (!onClick->is_object()) {
                AddDiagnostic(result, "PXSDKUI1024", "UI node onClick must be an action", index);
                valid = false;
            } else {
                UiAction action;
                bool actionValid =
                                   (node.kind == UiNodeKind::Button ||
                                    node.runtimeType.has_value()) &&
                                   ReadString(*onClick, "id", action.id);
                const auto arguments = onClick->find("arguments");
                if (arguments == onClick->end() || !arguments->is_object()) actionValid = false;
                else for (auto argument = arguments->begin(); argument != arguments->end(); ++argument) {
                    UiActionValue value;
                    if (!ParseActionValue(argument.value(), value)) actionValid = false;
                    else action.arguments.emplace(argument.key(), std::move(value));
                }
                actionValid = actionValid && ValidAction(action);
                if (!actionValid) {
                    AddDiagnostic(result, "PXSDKUI1025", "UI node typed action is invalid", index);
                    valid = false;
                } else node.onClick = std::move(action);
            }
        }

        const auto readAccessibilityText = [&](const char* key, std::string& output,
                                               const std::size_t limit) {
            const auto found = item.find(key);
            if (found == item.end()) return true;
            if (!found->is_string() || found->get_ref<const std::string&>().size() > limit) return false;
            output = found->get<std::string>(); return true;
        };
        if (!readAccessibilityText("accessibilityLabel", node.accessibilityLabel, 1024) ||
            !readAccessibilityText("accessibilityRole", node.accessibilityRole, 128) ||
            !readAccessibilityText("accessibilityDescription", node.accessibilityDescription, 4096)) {
            AddDiagnostic(result, "PXSDKUI1026", "UI node accessibility metadata is invalid", index);
            valid = false;
        }
        const auto focusOrder = item.find("accessibilityFocusOrder");
        if (focusOrder != item.end()) {
            if (!focusOrder->is_number_integer() || *focusOrder < -1000000 || *focusOrder > 1000000) {
                AddDiagnostic(result, "PXSDKUI1026", "UI accessibility focus order is invalid", index);
                valid = false;
            } else node.accessibilityFocusOrder = focusOrder->get<std::int32_t>();
        }
        const auto runtimeProperties = item.find("runtimeProperties");
        if (runtimeProperties == item.end() ||
            !ReadValueMap(*runtimeProperties, node.runtimeProperties) ||
             node.runtimeProperties.size() > 256) {
            AddDiagnostic(
                result, "PXSDKUI1028",
                "UI node runtimeProperties must be a bounded typed value map",
                index);
            valid = false;
        }
        const auto bindings = item.find("bindings");
        if (bindings != item.end()) {
            bool bindingsValid = bindings->is_object() &&
                                 bindings->size() <= 256;
            if (bindings->is_object() && bindings->size() <= 256) {
                for (auto binding = bindings->begin(); binding != bindings->end();
                     ++binding) {
                    UiPropertyBinding descriptor;
                    // {path, formatter?}, {path, format} for a number shown
                    // as text, or {template, path?} for text with values.
                    const auto& fields = binding.value();
                    const bool object = fields.is_object();
                    const auto templateText = object ? fields.find("template") : fields.end();
                    const bool templated = object && templateText != fields.end();
                    if (templated) {
                        if (templateText->is_string() && templateText->get_ref<const std::string&>().size() <= 4096 &&
                            !templateText->get_ref<const std::string&>().empty())
                            descriptor.templateText = templateText->get<std::string>();
                    }
                    bool descriptorValid = IsIdentifier(binding.key()) && object &&
                                           (!templated || !descriptor.templateText.empty());
                    if (object && fields.contains("path"))
                        descriptorValid = descriptorValid && ReadString(fields, "path", descriptor.path) &&
                                          ParseIndexedPropertyPath(descriptor.path).has_value();
                    else descriptorValid = descriptorValid && templated;
                    if (object) {
                        for (auto field = fields.begin(); field != fields.end(); ++field)
                            if (field.key() != "path" && field.key() != "formatter" && field.key() != "template" &&
                                field.key() != "format" && field.key() != "compare")
                                descriptorValid = false;
                    }
                    // {path, compare: {op, value | path}}: true or false, alone.
                    if (const auto compare = object ? fields.find("compare") : fields.end();
                        object && compare != fields.end()) {
                        UiCompare condition;
                        bool compareValid = compare->is_object() && !descriptor.path.empty() && !templated &&
                                            !fields.contains("format") && !fields.contains("formatter") &&
                                            ReadString(*compare, "op", condition.op);
                        static constexpr std::string_view kOps[] = {"==", "!=", "<", "<=", ">", ">="};
                        compareValid = compareValid && std::ranges::find(kOps, std::string_view(condition.op)) != std::end(kOps);
                        const auto value = compareValid ? compare->find("value") : compare->end();
                        const auto other = compareValid ? compare->find("path") : compare->end();
                        if (compareValid && value != compare->end() && other == compare->end() && value->is_number() &&
                            std::isfinite(value->get<double>()))
                            condition.value = value->get<double>();
                        else if (compareValid && other != compare->end() && value == compare->end() && other->is_string() &&
                                 other->get_ref<const std::string&>().size() <= 512 &&
                                 ParseIndexedPropertyPath(other->get_ref<const std::string&>()).has_value())
                            condition.path = other->get<std::string>();
                        else compareValid = false;
                        if (compareValid && compare->size() != 2) compareValid = false;
                        descriptorValid = descriptorValid && compareValid;
                        if (compareValid) descriptor.compare = std::move(condition);
                    }
                    if (const auto format = object ? fields.find("format") : fields.end();
                        object && format != fields.end()) {
                        UiNumberFormat number;
                        bool formatValid = format->is_object();
                        if (formatValid) {
                            for (auto field = format->begin(); field != format->end(); ++field) {
                                const auto& entry = field.value();
                                if (field.key() == "decimals" && entry.is_number_integer() &&
                                    entry.get<std::int64_t>() >= 0 && entry.get<std::int64_t>() <= 10)
                                    number.decimals = static_cast<int>(entry.get<std::int64_t>());
                                else if (field.key() == "grouping" && entry.is_boolean())
                                    number.grouping = entry.get<bool>();
                                else if (field.key() == "scale" && entry.is_number() &&
                                         std::isfinite(entry.get<double>()))
                                    number.scale = entry.get<double>();
                                else if ((field.key() == "prefix" || field.key() == "suffix") && entry.is_string() &&
                                         entry.get_ref<const std::string&>().size() <= 64)
                                    (field.key() == "prefix" ? number.prefix : number.suffix) = entry.get<std::string>();
                                else formatValid = false;
                            }
                        }
                        descriptorValid = descriptorValid && formatValid;
                        if (formatValid) descriptor.format = std::move(number);
                    }
                    const auto formatter = object ? fields.find("formatter") : fields.end();
                    if (formatter != binding.value().end()) {
                        descriptorValid =
                            formatter->is_string() &&
                            formatter->get_ref<const std::string&>().size() <= 128 &&
                            IsIdentifier(formatter->get_ref<const std::string&>()) &&
                            descriptorValid;
                        if (formatter->is_string())
                            descriptor.formatter = formatter->get<std::string>();
                    }
                    bindingsValid = bindingsValid && descriptorValid;
                    if (descriptorValid)
                        node.bindings.emplace(binding.key(),
                                              std::move(descriptor));
                }
            }
            if (!bindingsValid) {
                AddDiagnostic(
                    result, "PXSDKUI1065",
                    "UI property bindings require bounded typed paths",
                    index);
                valid = false;
            }
        } else {
            AddDiagnostic(result, "PXSDKUI1065", "UI property bindings are required", index);
            valid = false;
        }
        const auto itemSource = item.find("itemSource");
        if (itemSource != item.end()) {
            UiItemSource source;
            const bool placed = node.runtimeType && *node.runtimeType == "PlacedItemsView";
            const auto placement = itemSource->is_object() ? itemSource->find("placement") : itemSource->end();
            const bool placementValid = placed
                ? placement != itemSource->end() && ReadString(*itemSource, "placement", source.placement) &&
                  source.placement.size() <= 256 && IsPropertyPath(source.placement)
                : placement == itemSource->end();
            const bool sourceValid = itemSource->is_object() &&
                itemSource->size() == (placed ? 3 : 2) && placementValid &&
                ReadString(*itemSource, "path", source.path) &&
                ParseIndexedPropertyPath(source.path).has_value() &&
                ReadString(*itemSource, "key", source.key) &&
                source.key.size() <= 256 && IsPropertyPath(source.key) &&
                node.runtimeType &&
                (*node.runtimeType == "GridView" || *node.runtimeType == "ListView" || placed);
            if (!sourceValid) {
                AddDiagnostic(
                    result, "PXSDKUI1190",
                    "UI itemSource requires GridView/ListView or PlacedItemsView with placement, array path and key field",
                    index);
                valid = false;
            } else node.itemSource = std::move(source);
        }
        const auto componentInstance = item.find("componentInstance");
        if (componentInstance != item.end() && !componentInstance->is_null()) {
            UiComponentInstance instance;
            static const std::unordered_set<std::string> overridePaths{
                "name", "visible", "locked", "layout.x", "layout.y",
                "layout.width", "layout.height", "layout.anchorX",
                "layout.anchorY", "layout.anchorRight", "layout.anchorBottom",
                "layout.pivotX", "layout.pivotY",
                "layout.margin", "layout.alignment", "layout.sizeRule",
                "text", "assetId",
                "appearance.backgroundColor", "appearance.textColor",
                "appearance.opacity", "appearance.styleToken",
                "appearance.hoverBackgroundColor", "appearance.focusColor",
                "appearance.disabledOpacity", "appearance.cornerRadius",
                "appearance.borderWidth", "appearance.borderColor",
                "appearance.hoverBorderColor", "appearance.hoverTextColor",
                "appearance.pressedBackgroundColor", "appearance.pressedBorderColor",
                "appearance.pressedTextColor", "appearance.disabledBackgroundColor",
                "appearance.disabledBorderColor", "appearance.disabledTextColor",
                "appearance.gradientColor", "appearance.gradientDirection",
                "appearance.shadowColor", "appearance.shadowBlur",
                "appearance.shadowOffsetX", "appearance.shadowOffsetY", "onClick",
                "accessibilityLabel", "accessibilityRole",
                "accessibilityDescription", "accessibilityFocusOrder"};
            bool instanceValid = componentInstance->is_object() &&
                                 ReadString(*componentInstance, "componentId",
                                            instance.componentId) &&
                                 IsUuid(instance.componentId) &&
                                 ReadString(*componentInstance, "instanceRootId",
                                            instance.instanceRootId) &&
                                 IsUuid(instance.instanceRootId) &&
                                 ReadString(*componentInstance, "sourceNodeId",
                                            instance.sourceNodeId) &&
                                 IsUuid(instance.sourceNodeId);
            const auto overrides = componentInstance->find("overrides");
            std::unordered_set<std::string> uniqueOverrides;
            if (overrides == componentInstance->end() ||
                !overrides->is_array()) {
                instanceValid = false;
            } else {
                for (const auto& path : *overrides) {
                    const std::string pathText =
                        path.is_string() ? path.get<std::string>()
                                         : std::string{};
                    const bool runtimeProperty =
                        pathText.starts_with("runtimeProperties.") &&
                        pathText.size() > std::string_view(
                                              "runtimeProperties.")
                                              .size();
                    if (!path.is_string() ||
                        (!overridePaths.contains(pathText) &&
                         !runtimeProperty) ||
                        !uniqueOverrides.insert(pathText).second) {
                        instanceValid = false;
                        continue;
                    }
                    instance.overrides.push_back(pathText);
                }
            }
            const auto sourcePath = componentInstance->find("sourcePath");
            if (sourcePath != componentInstance->end()) {
                if (!sourcePath->is_array() || sourcePath->size() < 2) {
                    instanceValid = false;
                } else {
                    for (const auto& identity : *sourcePath) {
                        if (!identity.is_string() || identity.empty() ||
                            !IsUuid(identity.get_ref<const std::string&>())) {
                            instanceValid = false;
                            continue;
                        }
                        instance.sourcePath.push_back(
                            identity.get<std::string>());
                    }
                }
            }
            const auto publicProperties =
                componentInstance->find("publicProperties");
            if (publicProperties != componentInstance->end()) {
                if (!publicProperties->is_object() ||
                    publicProperties->size() > 256) {
                    instanceValid = false;
                } else {
                    for (auto property = publicProperties->begin();
                         property != publicProperties->end(); ++property) {
                        if (property.key().empty() ||
                            !IsJsonValue(property.value())) {
                            instanceValid = false;
                            continue;
                        }
                        instance.publicProperties.emplace(
                            property.key(),
                            UiComponentPublicValue{
                                property.value().dump()});
                    }
                }
            }
            const auto publicSignals =
                componentInstance->find("publicSignals");
            if (publicSignals != componentInstance->end()) {
                if (!publicSignals->is_object() || publicSignals->size() > 256) {
                    instanceValid = false;
                } else {
                    for (auto signal = publicSignals->begin();
                         signal != publicSignals->end(); ++signal) {
                        std::optional<UiComponentSignalBinding> binding;
                        if (signal.key().empty() ||
                            !ParsePublicSignalBinding(signal.value(), binding)) {
                            AddDiagnostic(
                                result, "PXSDKUI1029",
                                "UI component public signal binding requires a "
                                "typed Action with Runtime-representable arguments",
                                index);
                            instanceValid = false;
                            continue;
                        }
                        instance.publicSignals.emplace(signal.key(),
                                                       std::move(binding));
                    }
                }
            }
            if (!instanceValid) {
                AddDiagnostic(result, "PXSDKUI1027",
                              "UI node component instance metadata is invalid",
                              index);
                valid = false;
            } else {
                node.componentInstance = std::move(instance);
            }
        }
        const auto componentSlot = item.find("componentSlot");
        if (componentSlot != item.end() && !componentSlot->is_null()) {
            UiComponentSlot slot;
            const bool slotValid =
                componentSlot->is_object() && componentSlot->size() == 2 &&
                ReadString(*componentSlot, "instanceRootId",
                           slot.instanceRootId) &&
                IsUuid(slot.instanceRootId) &&
                ReadString(*componentSlot, "slotId", slot.slotId);
            if (!slotValid) {
                AddDiagnostic(result, "PXSDKUI1035",
                              "UI node component slot metadata is invalid",
                              index);
                valid = false;
            } else {
                node.componentSlot = std::move(slot);
            }
        }
        if (valid) result.document.nodes.push_back(std::move(node));
    }

    const auto theme = root.find("theme");
    if (theme == root.end() || !theme->is_array()) {
        AddDiagnostic(result, "PXSDKUI1030", "UI document theme must be an array");
    } else {
        std::unordered_set<std::string> tokenIds;
        for (const auto& item : *theme) {
            UiThemeToken token;
            if (!item.is_object() || !ReadString(item, "id", token.id) ||
                !IsIdentifier(token.id) || !tokenIds.insert(token.id).second ||
                !ReadString(item, "name", token.name) ||
                !ReadString(item, "value", token.value)) {
                AddDiagnostic(result, "PXSDKUI1031",
                              "UI theme tokens require unique identifiers, display names, and values");
                continue;
            }
            result.document.theme.push_back(std::move(token));
        }
        for (const auto& node : result.document.nodes) {
            if (node.appearance.styleToken &&
                !tokenIds.contains(*node.appearance.styleToken))
                AddDiagnostic(result, "PXSDKUI1032", "UI node references a missing style token");
        }
    }

    std::unordered_map<std::string, const UiNode*> byId;
    for (const auto& node : result.document.nodes) byId.emplace(node.id, &node);
    for (const auto& node : result.document.nodes) {
        if (!node.itemSource) continue;
        std::size_t childCount = 0;
        for (const auto& candidate : result.document.nodes)
            if (candidate.parentId && *candidate.parentId == node.id) {
                ++childCount;
                if (!IsStructuralRoot(candidate.kind))
                    AddDiagnostic(result, "PXSDKUI1191",
                                  "UI item template root must be a structural control");
            }
        if (childCount != 1)
            AddDiagnostic(result, "PXSDKUI1191",
                          "UI itemSource requires exactly one authored child template");
        const UiNode* parent = node.parentId && byId.contains(*node.parentId)
            ? byId.at(*node.parentId) : nullptr;
        while (parent) {
            if (parent->itemSource) {
                AddDiagnostic(result, "PXSDKUI1191",
                              "Nested UI itemSource templates are not supported");
                break;
            }
            parent = parent->parentId && byId.contains(*parent->parentId)
                ? byId.at(*parent->parentId) : nullptr;
        }
    }
    for (const auto& node : result.document.nodes) {
        if (!node.onClick || (node.onClick->id != "choice.select" &&
                              node.onClick->id != "load.slot" &&
                              node.onClick->id != "save.slot")) continue;
        const auto name = node.onClick->id == "choice.select" ? "index" : "slot";
        const auto value = node.onClick->arguments.find(name);
        if (value == node.onClick->arguments.end() ||
            !std::holds_alternative<std::string>(value->second)) continue;
        const UiNode* cursor = &node;
        bool inTemplate = false;
        while (cursor && cursor->parentId) {
            const auto parent = byId.find(*cursor->parentId);
            cursor = parent == byId.end() ? nullptr : parent->second;
            if (cursor && cursor->itemSource) { inTemplate = true; break; }
        }
        if (!inTemplate) AddDiagnostic(result, "PXSDKUI1192",
            "$index or $key Action argument is only valid inside an itemSource template");
    }
    std::unordered_set<std::string> componentSources;
    for (const auto& node : result.document.nodes) {
        if (!node.componentInstance) continue;
        const auto& instance = *node.componentInstance;
        const auto instanceRoot = byId.find(instance.instanceRootId);
        if (instanceRoot == byId.end() ||
            !instanceRoot->second->componentInstance ||
            instanceRoot->second->componentInstance->componentId !=
                instance.componentId ||
            instanceRoot->second->componentInstance->instanceRootId !=
                instance.instanceRootId ||
            !componentSources
                 .insert(instance.instanceRootId + ":" + instance.sourceNodeId)
                 .second) {
            AddDiagnostic(
                result, "PXSDKUI1033",
                "UI component instances require one root and unique source nodes");
            continue;
        }
        bool inside = false;
        const UiNode* cursor = &node;
        while (cursor) {
            if (cursor->id == instance.instanceRootId) {
                inside = true;
                break;
            }
            if (!cursor->parentId) break;
            const auto parent = byId.find(*cursor->parentId);
            cursor = parent == byId.end() ? nullptr : parent->second;
        }
        if (!inside)
            AddDiagnostic(result, "PXSDKUI1034",
                          "UI node crosses its component instance boundary");
        if (node.id != instance.instanceRootId &&
            (!instance.publicProperties.empty() ||
             !instance.publicSignals.empty())) {
            AddDiagnostic(result, "PXSDKUI1036",
                          "Only a component instance root may own public values");
        }
        const bool directSourcePath =
            instance.sourcePath.size() == 2 &&
            instance.sourcePath.front() == instance.componentId &&
            instance.sourcePath.back() == instance.sourceNodeId;
        const bool nestedSourcePath =
            instance.sourcePath.size() == 4 &&
            instance.sourcePath.front() == instance.componentId;
        if (!instance.sourcePath.empty() && !directSourcePath &&
            !nestedSourcePath) {
            AddDiagnostic(result, "PXSDKUI1037",
                          "UI component sourcePath does not match its stable identities");
        }
    }
    for (const auto& node : result.document.nodes) {
        if (!node.componentSlot) continue;
        const auto instanceRoot = byId.find(node.componentSlot->instanceRootId);
        const auto parent = node.parentId ? byId.find(*node.parentId) : byId.end();
        if ((node.componentInstance &&
             node.id != node.componentInstance->instanceRootId) ||
            instanceRoot == byId.end() ||
            !instanceRoot->second->componentInstance ||
            instanceRoot->second->componentInstance->instanceRootId !=
                instanceRoot->second->id ||
            parent == byId.end() || !parent->second->componentInstance ||
            parent->second->componentInstance->instanceRootId !=
                node.componentSlot->instanceRootId) {
            AddDiagnostic(
                result, "PXSDKUI1038",
                "UI component slot content must be local content inside one instance");
        }
    }
    for (const auto& node : result.document.nodes) {
        if (node.componentInstance || node.componentSlot || !node.parentId) continue;
        const UiNode* cursor = nullptr;
        if (const auto parent = byId.find(*node.parentId); parent != byId.end())
            cursor = parent->second;
        std::unordered_set<std::string> visited;
        while (cursor && visited.insert(cursor->id).second) {
            // A nested component root owns a new immutable source boundary even
            // when it is itself projected through an outer named slot.
            if (cursor->componentInstance) {
                AddDiagnostic(
                    result, "PXSDKUI1039",
                    "Local UI content inside a component instance requires a named slot");
                break;
            }
            if (cursor->componentSlot) break;
            if (!cursor->parentId) break;
            const auto parent = byId.find(*cursor->parentId);
            cursor = parent == byId.end() ? nullptr : parent->second;
        }
    }
    ParseBehaviorSections(root, result, identities, byId);
    ParseVisualStateSection(root, result, byId);
    ParseAnimationSection(root, result, identities, byId);
    ValidateBehaviorAnimationReferences(result);
    const auto rootNode = byId.find(result.document.rootId);
    if (rootNode == byId.end() || rootNode->second->parentId ||
        !IsStructuralRoot(rootNode->second->kind)) {
        AddDiagnostic(result, "PXSDKUI1040",
                      "UI document root must be a parentless structural control");
    }
    if (std::count_if(result.document.nodes.begin(), result.document.nodes.end(),
                      [](const UiNode& node) { return !node.parentId; }) != 1)
        AddDiagnostic(result, "PXSDKUI1041", "UI document requires exactly one root");
    for (const auto& node : result.document.nodes) {
        if (!node.parentId) continue;
        const auto parent = byId.find(*node.parentId);
        if (parent == byId.end()) {
            AddDiagnostic(result, "PXSDKUI1042", "UI node references a missing parent");
            continue;
        }
        if (OwnsLayout(parent->second->kind) && node.layout.mode != UiLayoutMode::Container)
            AddDiagnostic(result, "PXSDKUI1043", "UI node layout must be container-owned");
        std::unordered_set<std::string> visited;
        auto cursor = node.parentId;
        while (cursor) {
            if (*cursor == node.id || !visited.insert(*cursor).second) {
                AddDiagnostic(result, "PXSDKUI1044", "UI hierarchy cannot contain a cycle");
                break;
            }
            const auto found = byId.find(*cursor);
            cursor = found == byId.end() ? std::nullopt : found->second->parentId;
        }
    }
    return result;
}

}  // namespace px::sdk
