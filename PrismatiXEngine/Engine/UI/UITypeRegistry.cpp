#include "Engine/UI/UITypeRegistry.h"
#include "Engine/UI/UITypeRegistryInternal.h"

#include "Engine/Core/TypeRegistry.h"
#include "Engine/UI/Control.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/VirtualizedView.h"
#include "Engine/UI/Widgets.h"
#include "Engine/Text/Typography.h"

#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace px::ui::builtin_types {

Status TypeError(std::string message) {
    return Status::Fail(diag::Diagnostic{.severity = diag::Severity::Error, .code = "PXUI2501",
        .category = "UI.TypeRegistry", .message = std::move(message)});
}
bool SafeSpritePath(const std::string_view path) {
    if (path.empty() || path.size() > 4096 || path.front() == '/' ||
        path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos) return false;
    std::size_t start = 0;
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto segment = path.substr(start, end == std::string_view::npos
            ? path.size() - start : end - start);
        if (segment == "..") return false;
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return true;
}
std::optional<double> GlyphNumber(const VariantObject& object,
                                  const std::string_view name) {
    const auto found = object.find(std::string(name));
    if (found == object.end()) return std::nullopt;
    if (const auto* value = found->second.TryGet<double>()) return *value;
    if (const auto* value = found->second.TryGet<std::int64_t>())
        return static_cast<double>(*value);
    return std::nullopt;
}

PropertyInfo StringProperty(std::string name, std::string category,
                            std::function<std::string(const Object&)> get,
                            std::function<Status(Object&, std::string)> set) {
    return {name,
            category,
            VariantType::String,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(std::string{}),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                const auto* text = value.TryGet<std::string>();
                return text ? set(object, *text) : TypeError(name + " expects String");
            }};
}
PropertyInfo BoolProperty(std::string name, std::string category,
                          std::function<bool(const Object&)> get,
                          std::function<Status(Object&, bool)> set) {
    return {name,
            category,
            VariantType::Bool,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(false),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                const auto* boolean = value.TryGet<bool>();
                return boolean ? set(object, *boolean) : TypeError(name + " expects Bool");
            }};
}
PropertyInfo NumberProperty(std::string name, std::string category,
                            std::function<double(const Object&)> get,
                            std::function<Status(Object&, double)> set) {
    return {name,
            category,
            VariantType::Number,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(0.0),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                if (const auto* number = value.TryGet<double>()) return set(object, *number);
                if (const auto* integer = value.TryGet<std::int64_t>())
                    return set(object, static_cast<double>(*integer));
                return TypeError(name + " expects Number");
            }};
}
PropertyInfo IntegerProperty(std::string name, std::string category,
                             std::function<std::int64_t(const Object&)> get,
                             std::function<Status(Object&, std::int64_t)> set) {
    return {name,
            category,
            VariantType::Integer,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(std::int64_t{}),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                if (const auto* integer = value.TryGet<std::int64_t>()) return set(object, *integer);
                // A whole number that arrives as a Number (all JavaScript numbers are).
                if (const auto* number = value.TryGet<double>();
                    number && std::isfinite(*number) && std::floor(*number) == *number &&
                    std::abs(*number) <= 9007199254740992.0)
                    return set(object, static_cast<std::int64_t>(*number));
                return TypeError(name + " expects Integer");
            }};
}
PropertyInfo Vec2Property(std::string name, std::string category,
                          std::function<Vec2(const Object&)> get,
                          std::function<Status(Object&, Vec2)> set) {
    return {name,
            category,
            VariantType::Vec2,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(Vec2{}),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                const auto* vector = value.TryGet<Vec2>();
                return vector ? set(object, *vector) : TypeError(name + " expects Vec2");
            }};
}
PropertyInfo ColorProperty(std::string name, std::string category,
                           std::function<Color(const Object&)> get,
                           std::function<Status(Object&, Color)> set) {
    return {name,
            category,
            VariantType::Color,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(Color{255, 255, 255, 255}),
            [get = std::move(get)](const Object& object) { return Variant(get(object)); },
            [set = std::move(set), name](Object& object, const Variant& value) {
                const auto* color = value.TryGet<Color>();
                return color ? set(object, *color) : TypeError(name + " expects Color");
            }};
}

std::string SizeFlagName(const SizeFlag value) {
    if (HasFlag(value, SizeFlag::Expand) && HasFlag(value, SizeFlag::Fill)) return "ExpandFill";
    if (HasFlag(value, SizeFlag::ShrinkCenter)) return "ShrinkCenter";
    if (HasFlag(value, SizeFlag::ShrinkEnd)) return "ShrinkEnd";
    if (HasFlag(value, SizeFlag::Fill)) return "Fill";
    return "ShrinkBegin";
}

bool ParseSizeFlag(const std::string_view text, SizeFlag& output) {
    if (text == "ExpandFill") output = SizeFlag::Expand | SizeFlag::Fill;
    else if (text == "Fill") output = SizeFlag::Fill;
    else if (text == "ShrinkCenter") output = SizeFlag::ShrinkCenter;
    else if (text == "ShrinkEnd") output = SizeFlag::ShrinkEnd;
    else if (text == "ShrinkBegin") output = SizeFlag::ShrinkBegin;
    else return false;
    return true;
}

}  // namespace px::ui::builtin_types

namespace px::ui {
namespace {

DesignerTypeMetadata DesignerMetadata(std::string displayName, std::string description,
                                      std::string category, std::string iconId,
                                      Vec2 defaultSize, bool canHaveChildren,
                                      VariantObject defaults = {},
                                      std::vector<std::string> acceptedAssets = {},
                                      bool paletteVisible = true) {
    defaults.try_emplace("anchors", Rect{});
    return DesignerTypeMetadata{
        .displayName = std::move(displayName),
        .description = std::move(description),
        .category = std::move(category),
        .iconId = std::move(iconId),
        .defaultSize = defaultSize,
        .defaultProperties = std::move(defaults),
        .acceptedAssetTypes = std::move(acceptedAssets),
        .canHaveChildren = canHaveChildren,
        .paletteVisible = paletteVisible,
    };
}

const DesignerTypeMetadata* BuiltinDesignerMetadata(std::string_view type) {
    // This is an explicit descriptor table, not a name/category heuristic. New
    // controls must opt in here (or provide metadata from their own registrar).
    static const std::unordered_map<std::string, DesignerTypeMetadata> metadata{
        {"Control", DesignerMetadata("Control", "Base UI control.", "Custom", "ui.control",
                                     {180, 52}, true, {}, {}, false)},
        {"Container", DesignerMetadata("Container", "Base managed layout container.", "Layout",
                                       "ui.container", {320, 180}, true, {}, {}, false)},
        {"EdgeRevealContainer", DesignerMetadata("Edge Reveal", "Container revealed from a screen edge.", "Layout",
                                                 "ui.layout.edge-reveal", {320, 180}, true)},
        {"BoxContainer", DesignerMetadata("Box Container", "Base linear layout container.", "Layout",
                                          "ui.layout.box", {320, 180}, true, {}, {}, false)},
        {"HBoxContainer", DesignerMetadata("Horizontal Box", "Arranges children from left to right.", "Layout",
                                           "ui.layout.horizontal", {420, 120}, true)},
        {"VBoxContainer", DesignerMetadata("Vertical Box", "Arranges children from top to bottom.", "Layout",
                                           "ui.layout.vertical", {280, 320}, true)},
        {"MarginContainer", DesignerMetadata("Margin Container", "Adds margins around a child.", "Layout",
                                             "ui.layout.margin", {320, 180}, true)},
        {"CenterContainer", DesignerMetadata("Center Container", "Centers its child in the available area.", "Layout",
                                             "ui.layout.center", {320, 180}, true)},
        {"GridContainer", DesignerMetadata("Grid", "Arranges children in a configurable grid.", "Layout",
                                           "ui.layout.grid", {420, 280}, true)},
        {"StackContainer", DesignerMetadata("Stack", "Stacks children in sibling drawing order.", "Layout",
                                            "ui.layout.stack", {320, 180}, true)},
        {"ScrollContainer", DesignerMetadata("Scroll Container", "Provides a scrollable child viewport.", "Layout",
                                             "ui.layout.scroll", {360, 280}, true)},
        {"AspectRatioContainer", DesignerMetadata("Aspect Ratio", "Keeps its child at a fixed aspect ratio.", "Layout",
                                                  "ui.layout.aspect", {320, 180}, true)},
        {"FlowContainer", DesignerMetadata("Flow", "Wraps children across rows.", "Layout",
                                           "ui.layout.flow", {420, 280}, true)},
        {"TabContainer", DesignerMetadata("Tabs", "Displays one child page at a time.", "Layout",
                                          "ui.layout.tabs", {480, 320}, true)},
        {"Panel", DesignerMetadata("Panel", "Visual grouping surface that can own children.", "Display",
                                   "ui.panel", {320, 180}, true)},
        {"Label", DesignerMetadata("Label", "Single or multiline text label.", "Display", "ui.label",
                                   {200, 40}, false, {{"text", std::string("Text")}}, {"font"})},
        {"Button", DesignerMetadata("Button", "Clickable text button.", "Input", "ui.button",
                                    {180, 52}, false, {{"text", std::string("Button")}}, {"font"})},
        {"TextureButton", DesignerMetadata("Texture Button", "Button with normal, hover, pressed, and disabled images.", "Input",
                                           "ui.texture-button", {180, 52}, false, {}, {"image"})},
        {"IconButton", DesignerMetadata("Icon Button", "Compact button intended for an icon.", "Input",
                                        "ui.icon-button", {52, 52}, false, {{"text", std::string{}}}, {"image"})},
        {"TextureRect", DesignerMetadata("Image", "Displays an image asset.", "Display", "ui.image",
                                         {320, 180}, false,
                                         {{"scaleMode", std::string("Fit")}, {"lockAspectRatio", true}}, {"image"})},
        {"MotionRect", DesignerMetadata("Layered Motion", "Displays a .pxmotion image-layer clip.", "Display",
                                        "ui.motion", {320, 180}, false, {}, {"motion", "image"})},
        {"SpriteText", DesignerMetadata("Sprite Text", "Displays text from a reusable sprite glyph map.", "Display",
                                        "ui.sprite-text", {320, 80}, false, {}, {"image", "text"})},
        {"NinePatchRect", DesignerMetadata("九宮格圖片", "以可伸縮九宮格邊界顯示圖片資源。", "Display", "ui.nine-patch",
                                            {320, 180}, false, {}, {"image"})},
        {"ProgressBar", DesignerMetadata("Progress Bar", "Displays a value between its minimum and maximum (0 to 100 unless set).", "Display",
                                         "ui.progress", {240, 24}, false)},
        {"VirtualizedView", DesignerMetadata("Virtualized View", "Base large-data view.", "Data",
                                             "ui.data.virtualized", {360, 280}, false, {}, {}, false)},
        {"ListView", DesignerMetadata("List View", "Virtualized vertical data list.", "Data",
                                      "ui.data.list", {360, 280}, false)},
        {"GridView", DesignerMetadata("Grid View", "Virtualized data grid.", "Data",
                                      "ui.data.grid", {420, 320}, false)},
        {"PlacedItemsView", DesignerMetadata("Placed Items", "Data-driven local item rectangles.", "Data",
                                             "ui.data.placed", {420, 320}, false)},
        {"ColorRect", DesignerMetadata("Color Rectangle", "Solid color display rectangle.", "Display",
                                       "ui.color-rect", {240, 160}, false)},
        {"CheckBox", DesignerMetadata("Check Box", "Toggleable checked input.", "Input",
                                      "ui.checkbox", {180, 40}, false, {{"text", std::string("Check Box")}})},
        {"Slider", DesignerMetadata("Slider", "Numeric range input.", "Input", "ui.slider",
                                    {240, 32}, false)},
        {"LineEdit", DesignerMetadata("Line Edit", "Single-line text input.", "Input", "ui.line-edit",
                                      {240, 44}, false)},
        {"TextEdit", DesignerMetadata("多行文字編輯", "可編輯多行文字輸入。", "Input", "ui.text-edit",
                                      {320, 180}, false)},
        {"OptionButton", DesignerMetadata("選項按鈕", "從一組選項中選取單一項目。", "Input", "ui.option-button",
                                          {220, 48}, false)},
        {"SpinBox", DesignerMetadata("數值輸入", "使用鍵盤或增減按鈕編輯數值。", "Input", "ui.spin-box",
                                     {160, 48}, false)},
        {"RadioButton", DesignerMetadata("單選按鈕", "同群組只能選取一項。", "Input", "ui.radio-button",
                                         {180, 40}, false, {{"text",std::string("Radio Button")}})},
        {"Separator", DesignerMetadata("分隔線", "水平或垂直的視覺分隔線。", "Display", "ui.separator",
                                       {180, 8}, false)},
        {"ScrollBar", DesignerMetadata("捲動條", "可控制連續捲動位置。", "Input", "ui.scroll-bar",
                                       {18, 180}, false)},
        {"VideoRect", DesignerMetadata("影片", "在 UI 版面中顯示影片內容。", "Display", "ui.video",
                                       {320, 180}, false, {}, {"video","image"})},
        {"RichTextLabel", DesignerMetadata("Rich Text", "Text label with rich markup and ruby support.", "Display",
                                           "ui.rich-text", {320, 120}, false,
                                           {{"text", std::string("Rich Text")}}, {"font"})},
        {"ComponentInstance", DesignerMetadata("Component", "Instance of a reusable UI component.", "Custom",
                                               "ui.component", {320, 180}, false, {}, {"component"})},
    };
    const auto found = metadata.find(std::string(type));
    return found == metadata.end() ? nullptr : &found->second;
}

}  // namespace

Status RegisterBuiltinUITypes() {
    static std::mutex registrationMutex;
    const std::lock_guard registrationLock(registrationMutex);
    auto& registry = TypeRegistry::Global();
    if (registry.Find("Button") &&
        registry.FindProperty("Button", "opacity"))
        return Status::Ok();
    Status combined;
    const builtin_types::AddType add = [&combined, &registry](TypeInfo type) {
        if (!type.designer) {
            if (const auto* metadata = BuiltinDesignerMetadata(type.name))
                type.designer = *metadata;
        }
        for (auto& property : type.properties) {
            property.bindable = HasFlag(property.flags, PropertyFlags::Bindable);
            property.animatable = property.set &&
                (property.type == VariantType::Bool || property.type == VariantType::Integer ||
                 property.type == VariantType::Number || property.type == VariantType::String ||
                 property.type == VariantType::Vec2 || property.type == VariantType::Rect ||
                 property.type == VariantType::Color);
            if (property.category == "Layout" || property.name == "visibility")
                property.impact = PropertyImpact::Layout | PropertyImpact::Paint;
            else if (property.category == "Theme")
                property.impact = PropertyImpact::Theme | PropertyImpact::Paint;
            else
                property.impact = PropertyImpact::Paint;
            if (property.name == "offsets")
                property.ownership = PropertyOwnership::ParentLayout;
            property.advanced = property.category == "Transform" ||
                                property.category == "Behavior";
        }
        auto status = registry.Register(std::move(type));
        for (const auto& d : status.Diagnostics()) combined.Add(d);
    };

    builtin_types::RegisterControlTypes(add);
    builtin_types::RegisterLayoutTypes(add);
    builtin_types::RegisterLabelAndButtonTypes(add);
    builtin_types::RegisterMediaAndViewTypes(add);
    builtin_types::RegisterInputTypes(add);
    return combined;
}

}  // namespace px::ui
