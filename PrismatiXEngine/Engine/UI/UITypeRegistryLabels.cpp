// The built-in UI types: Label (with its text effects) and the buttons.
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

namespace {

// minFontSize, textOverflow and maxLines (TextFit.h) on a Label or a Button.
template <typename T>
void AddTextFitProperties(TypeInfo& type) {
    auto minimum = NumberProperty(
        "minFontSize", "Content",
        [](const Object& o) { return static_cast<double>(As<T>(o)->TextFit().minFontSize); },
        [](Object& o, const double v) {
            if (!std::isfinite(v) || v < 0.0 || v > 512.0)
                return TypeError("minFontSize expects a size from 0 (never shrinks) to 512");
            As<T>(o)->SetMinFontSize(static_cast<int>(std::lround(v)));
            return Status::Ok();
        });
    minimum.defaultValue = Variant(0.0);
    minimum.editor.displayName = "Shrink to fit down to";
    minimum.editor.description = "Text too long for the box shrinks down to this size; 0 never shrinks";
    minimum.editor.hasRange = true;
    minimum.editor.minimum = 0;
    minimum.editor.maximum = 512;
    minimum.editor.step = 1;
    type.properties.push_back(std::move(minimum));
    auto overflow = StringProperty(
        "textOverflow", "Content", [](const Object& o) { return TextOverflowName(As<T>(o)->TextFit().overflow); },
        [](Object& o, std::string v) {
            const auto value = ParseTextOverflow(v);
            if (!value) return TypeError("textOverflow expects clip or ellipsis");
            As<T>(o)->SetTextOverflow(*value);
            return Status::Ok();
        });
    overflow.defaultValue = Variant(std::string("clip"));
    overflow.editor.displayName = "Text that does not fit";
    overflow.editor.description = "clip cuts it at the box's edge; ellipsis ends it with ... where it is cut";
    overflow.editor.enumChoices = {"clip", "ellipsis"};
    type.properties.push_back(std::move(overflow));
    auto lines = NumberProperty(
        "maxLines", "Content", [](const Object& o) { return static_cast<double>(As<T>(o)->TextFit().maxLines); },
        [](Object& o, const double v) {
            if (!std::isfinite(v) || v < 0.0 || v > kMaxTextFitLines)
                return TypeError("maxLines expects 0 (as many as the box holds) to 64");
            As<T>(o)->SetMaxLines(static_cast<int>(std::lround(v)));
            return Status::Ok();
        });
    lines.defaultValue = Variant(0.0);
    lines.editor.displayName = "Most lines";
    lines.editor.description = "The most lines the text takes; 0 as many as the box holds";
    lines.editor.hasRange = true;
    lines.editor.minimum = 0;
    lines.editor.maximum = kMaxTextFitLines;
    lines.editor.step = 1;
    type.properties.push_back(std::move(lines));
}

}  // namespace

void RegisterLabelAndButtonTypes(const AddType& add) {
    TypeInfo label{"Label", "Control", "UI/Display", [] { return std::make_unique<Label>(); }};
    label.properties.push_back(StringProperty(
        "text", "Content", [](const Object& o) { return As<Label>(o)->Text(); },
        [](Object& o, std::string v) {
            As<Label>(o)->SetText(std::move(v));
            return Status::Ok();
        }));
    label.properties.push_back(BoolProperty(
        "wrap", "Content", [](const Object& o) { return As<Label>(o)->Wrap(); },
        [](Object& o, bool v) {
            As<Label>(o)->SetWrap(v);
            return Status::Ok();
        }));
    label.properties.push_back(NumberProperty(
        "fontSize", "Theme", [](const Object& o) { return As<Label>(o)->FontSize(); },
        [](Object& o, double v) {
            As<Label>(o)->SetFontSize(static_cast<int>(v));
            return Status::Ok();
        }));
    label.properties.push_back(NumberProperty(
        "letterSpacing", "Theme",
        [](const Object& o) { return static_cast<double>(As<Label>(o)->LetterSpacing()); },
        [](Object& o, double v) {
            As<Label>(o)->SetLetterSpacing(static_cast<float>(v));
            return Status::Ok();
        }));
    auto keepColor = BoolProperty(
        "keepColor", "Theme", [](const Object& o) { return As<Label>(o)->KeepColor(); },
        [](Object& o, bool v) {
            As<Label>(o)->SetKeepColor(v);
            return Status::Ok();
        });
    keepColor.defaultValue = Variant(false);
    keepColor.editor.description =
        "Keep this colour: the HUD's Speaker label does not take the speaking character's name colour";
    label.properties.push_back(std::move(keepColor));
    label.properties.push_back(StringProperty(
        "fontPath", "Theme", [](const Object& o) { return As<Label>(o)->FontPath(); },
        [](Object& o, std::string v) {
            As<Label>(o)->SetFontPath(std::move(v));
            return Status::Ok();
        }));
    auto labelOutlineSize = NumberProperty(
        "outlineSize", "Theme",
        [](const Object& o) { return static_cast<double>(As<Label>(o)->OutlineSize()); },
        [](Object& o, double v) {
            As<Label>(o)->SetOutlineSize(static_cast<int>(v));
            return Status::Ok();
        });
    labelOutlineSize.editor.hasRange = true;
    labelOutlineSize.editor.minimum = 0;
    labelOutlineSize.editor.maximum = 12;
    labelOutlineSize.editor.step = 1;
    label.properties.push_back(std::move(labelOutlineSize));
    label.properties.push_back(ColorProperty(
        "outlineColor", "Theme", [](const Object& o) { return As<Label>(o)->OutlineColor(); },
        [](Object& o, Color v) {
            As<Label>(o)->SetOutlineColor(v);
            return Status::Ok();
        }));
    // Text effects. Colours default to transparent (off); numbers carry
    // their editor ranges, and the Label clamps whatever is written.
    const auto textEffectNumber = [](std::string name, std::function<double(const Label&)> get,
                                     std::function<void(Label&, float)> set, const double minimum,
                                     const double maximum, const double step, const double fallback) {
        auto property = NumberProperty(
            name, "Theme", [get](const Object& o) { return get(*As<Label>(o)); },
            [set, name](Object& o, const double v) {
                if (!std::isfinite(v)) return TypeError(name + " expects a finite Number");
                set(*As<Label>(o), static_cast<float>(v));
                return Status::Ok();
            });
        property.defaultValue = Variant(fallback);
        property.editor.hasRange = true;
        property.editor.minimum = minimum;
        property.editor.maximum = maximum;
        property.editor.step = step;
        return property;
    };
    const auto textEffectColor = [](std::string name, std::function<Color(const Label&)> get,
                                    std::function<void(Label&, Color)> set) {
        auto property = ColorProperty(
            std::move(name), "Theme", [get](const Object& o) { return get(*As<Label>(o)); },
            [set](Object& o, const Color v) {
                set(*As<Label>(o), v);
                return Status::Ok();
            });
        property.defaultValue = Variant(Color{0, 0, 0, 0});
        return property;
    };
    label.properties.push_back(textEffectColor(
        "textShadowColor", [](const Label& l) { return l.TextShadowColor(); },
        [](Label& l, const Color v) { l.SetTextShadowColor(v); }));
    label.properties.push_back(textEffectNumber(
        "textShadowOffsetX", [](const Label& l) { return static_cast<double>(l.TextShadowOffset().x); },
        [](Label& l, const float v) { l.SetTextShadowOffset({v, l.TextShadowOffset().y}); }, -64, 64, 1, 2));
    label.properties.push_back(textEffectNumber(
        "textShadowOffsetY", [](const Label& l) { return static_cast<double>(l.TextShadowOffset().y); },
        [](Label& l, const float v) { l.SetTextShadowOffset({l.TextShadowOffset().x, v}); }, -64, 64, 1, 2));
    label.properties.push_back(textEffectNumber(
        "textShadowBlur", [](const Label& l) { return static_cast<double>(l.TextShadowBlur()); },
        [](Label& l, const float v) { l.SetTextShadowBlur(v); }, 0, 8, 0.5, 0));
    label.properties.push_back(textEffectColor(
        "textGradientFrom", [](const Label& l) { return l.TextGradientFrom(); },
        [](Label& l, const Color v) { l.SetTextGradientFrom(v); }));
    label.properties.push_back(textEffectColor(
        "textGradientTo", [](const Label& l) { return l.TextGradientTo(); },
        [](Label& l, const Color v) { l.SetTextGradientTo(v); }));
    auto gradientDirection = StringProperty(
        "textGradientDirection", "Theme",
        [](const Object& o) {
            return std::string(As<Label>(o)->TextGradientHorizontal() ? "horizontal" : "vertical");
        },
        [](Object& o, std::string v) {
            if (v == "vertical")
                As<Label>(o)->SetTextGradientHorizontal(false);
            else if (v == "horizontal")
                As<Label>(o)->SetTextGradientHorizontal(true);
            else
                return TypeError("textGradientDirection expects vertical or horizontal");
            return Status::Ok();
        });
    gradientDirection.defaultValue = Variant(std::string("vertical"));
    gradientDirection.editor.enumChoices = {"vertical", "horizontal"};
    label.properties.push_back(std::move(gradientDirection));
    auto fauxBold = textEffectNumber(
        "fauxBold", [](const Label& l) { return static_cast<double>(l.FauxBold()); },
        [](Label& l, const float v) { l.SetFauxBold(v); }, 0, 4, 0.25, 0);
    fauxBold.editor.description = "Pixels added on each side of the glyphs; -1 picks about 4% of the font size";
    label.properties.push_back(std::move(fauxBold));
    label.properties.push_back(textEffectNumber(
        "fauxItalic", [](const Label& l) { return static_cast<double>(l.FauxItalic()); },
        [](Label& l, const float v) { l.SetFauxItalic(v); }, -20, 20, 1, 0));
    auto labelH = StringProperty(
        "horizontalAlignment", "Content",
        [](const Object& o) {
            switch (As<Label>(o)->HorizontalAlignment()) {
                case HorizontalTextAlignment::Center:
                    return std::string("Center");
                case HorizontalTextAlignment::Right:
                    return std::string("Right");
                default:
                    return std::string("Left");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Left")
                As<Label>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Left);
            else if (v == "Center")
                As<Label>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Center);
            else if (v == "Right")
                As<Label>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Right);
            else
                return TypeError("horizontalAlignment expects Left, Center, or Right");
            return Status::Ok();
        });
    labelH.editor.displayName = "Horizontal alignment";
    labelH.editor.enumChoices = {"Left", "Center", "Right"};
    label.properties.push_back(std::move(labelH));
    auto labelV = StringProperty(
        "verticalAlignment", "Content",
        [](const Object& o) {
            switch (As<Label>(o)->VerticalAlignment()) {
                case VerticalTextAlignment::Center:
                    return std::string("Center");
                case VerticalTextAlignment::Bottom:
                    return std::string("Bottom");
                default:
                    return std::string("Top");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Top")
                As<Label>(o)->SetVerticalAlignment(VerticalTextAlignment::Top);
            else if (v == "Center")
                As<Label>(o)->SetVerticalAlignment(VerticalTextAlignment::Center);
            else if (v == "Bottom")
                As<Label>(o)->SetVerticalAlignment(VerticalTextAlignment::Bottom);
            else
                return TypeError("verticalAlignment expects Top, Center, or Bottom");
            return Status::Ok();
        });
    labelV.editor.displayName = "Vertical alignment";
    labelV.editor.enumChoices = {"Top", "Center", "Bottom"};
    label.properties.push_back(std::move(labelV));
    AddTextFitProperties<Label>(label);
    add(std::move(label));

    TypeInfo button{"Button", "Control", "UI/Input", [] { return std::make_unique<Button>(); }};
    button.properties.push_back(StringProperty(
        "fontPath", "Theme", [](const Object& o) { return As<Button>(o)->FontPath(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetFontPath(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "text", "Content", [](const Object& o) { return As<Button>(o)->Text(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "bindingAction", "Input", [](const Object& o) { return As<Button>(o)->BindingAction(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetBindingAction(std::move(v));
            return Status::Ok();
        }));
    auto bindingDevice = StringProperty(
        "bindingDevice", "Input",
        [](const Object& o) {
            return As<Button>(o)->GetBindingDevice() == BindingDevice::Wheel ? std::string("wheel")
                                                                             : std::string("keyboard");
        },
        [](Object& o, std::string v) {
            if (v == "keyboard")
                As<Button>(o)->SetBindingDevice(BindingDevice::Keyboard);
            else if (v == "wheel")
                As<Button>(o)->SetBindingDevice(BindingDevice::Wheel);
            else
                return TypeError("bindingDevice expects keyboard or wheel");
            return Status::Ok();
        });
    bindingDevice.editor.enumChoices = {"keyboard", "wheel"};
    button.properties.push_back(std::move(bindingDevice));
    auto wheelThreshold = NumberProperty(
        "wheelThreshold", "Input",
        [](const Object& o) { return static_cast<double>(As<Button>(o)->WheelThreshold()); },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.0 || v > 100.0 ||
                !As<Button>(o)->SetWheelThreshold(static_cast<float>(v)))
                return TypeError("wheelThreshold expects a finite number from 0 to 100");
            return Status::Ok();
        });
    wheelThreshold.editor.hasRange = true;
    wheelThreshold.editor.minimum = 0;
    wheelThreshold.editor.maximum = 100;
    wheelThreshold.editor.step = 0.1;
    button.properties.push_back(std::move(wheelThreshold));
    button.properties.push_back(StringProperty(
        "wheelUpText", "Input", [](const Object& o) { return As<Button>(o)->WheelUpText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetWheelUpText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "wheelDownText", "Input", [](const Object& o) { return As<Button>(o)->WheelDownText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetWheelDownText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "bindingPrompt", "Input", [](const Object& o) { return As<Button>(o)->BindingPrompt(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetBindingPrompt(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "unboundText", "Input", [](const Object& o) { return As<Button>(o)->UnboundText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetUnboundText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "bindingConflictText", "Input", [](const Object& o) { return As<Button>(o)->BindingConflictText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetBindingConflictText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "bindingConfirmText", "Input", [](const Object& o) { return As<Button>(o)->BindingConfirmText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetBindingConfirmText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(StringProperty(
        "bindingLimitText", "Input", [](const Object& o) { return As<Button>(o)->BindingLimitText(); },
        [](Object& o, std::string v) {
            As<Button>(o)->SetBindingLimitText(std::move(v));
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "escapeCancelsBinding", "Input",
        [](const Object& o) { return As<Button>(o)->EscapeCancelsBinding(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetEscapeCancelsBinding(v);
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "allowSharedBinding", "Input", [](const Object& o) { return As<Button>(o)->AllowSharedBinding(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetAllowSharedBinding(v);
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "confirmSharedBinding", "Input",
        [](const Object& o) { return As<Button>(o)->ConfirmSharedBinding(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetConfirmSharedBinding(v);
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "deleteClearsBinding", "Input", [](const Object& o) { return As<Button>(o)->DeleteClearsBinding(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetDeleteClearsBinding(v);
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "addCapturedBinding", "Input", [](const Object& o) { return As<Button>(o)->AddCapturedBinding(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetAddCapturedBinding(v);
            return Status::Ok();
        }));
    button.properties.push_back(BoolProperty(
        "selectableBindingKeys", "Input",
        [](const Object& o) { return As<Button>(o)->SelectableBindingKeys(); },
        [](Object& o, bool v) {
            As<Button>(o)->SetSelectableBindingKeys(v);
            return Status::Ok();
        }));
    auto buttonFontSize = NumberProperty(
        "fontSize", "Theme", [](const Object& o) { return As<Button>(o)->FontSize(); },
        [](Object& o, double v) {
            As<Button>(o)->SetFontSize(static_cast<int>(v));
            return Status::Ok();
        });
    buttonFontSize.editor.displayName = "Font size";
    buttonFontSize.editor.hasRange = true;
    buttonFontSize.editor.minimum = 0.0;
    buttonFontSize.editor.maximum = 512.0;
    buttonFontSize.editor.step = 1.0;
    button.properties.push_back(std::move(buttonFontSize));
    auto buttonTextColor = ColorProperty(
        "textColor", "Theme", [](const Object& o) { return As<Button>(o)->GetTextColor(); },
        [](Object& o, Color v) {
            As<Button>(o)->SetTextColor(v);
            return Status::Ok();
        });
    buttonTextColor.editor.displayName = "Text colour";
    buttonTextColor.editor.description = "Optional explicit caption colour. Authored UI appearance.textColor initializes this value.";
    buttonTextColor.editor.tokenBindable = true;
    button.properties.push_back(std::move(buttonTextColor));
    auto buttonH = StringProperty(
        "horizontalAlignment", "Content",
        [](const Object& o) {
            switch (As<Button>(o)->HorizontalAlignment()) {
                case HorizontalTextAlignment::Left:
                    return std::string("Left");
                case HorizontalTextAlignment::Right:
                    return std::string("Right");
                default:
                    return std::string("Center");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Left")
                As<Button>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Left);
            else if (v == "Center")
                As<Button>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Center);
            else if (v == "Right")
                As<Button>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Right);
            else
                return TypeError("horizontalAlignment expects Left, Center, or Right");
            return Status::Ok();
        });
    buttonH.editor.displayName = "Horizontal alignment";
    buttonH.editor.enumChoices = {"Left", "Center", "Right"};
    button.properties.push_back(std::move(buttonH));
    auto buttonV = StringProperty(
        "verticalAlignment", "Content",
        [](const Object& o) {
            switch (As<Button>(o)->VerticalAlignment()) {
                case VerticalTextAlignment::Top:
                    return std::string("Top");
                case VerticalTextAlignment::Bottom:
                    return std::string("Bottom");
                default:
                    return std::string("Center");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Top")
                As<Button>(o)->SetVerticalAlignment(VerticalTextAlignment::Top);
            else if (v == "Center")
                As<Button>(o)->SetVerticalAlignment(VerticalTextAlignment::Center);
            else if (v == "Bottom")
                As<Button>(o)->SetVerticalAlignment(VerticalTextAlignment::Bottom);
            else
                return TypeError("verticalAlignment expects Top, Center, or Bottom");
            return Status::Ok();
        });
    buttonV.editor.displayName = "Vertical alignment";
    buttonV.editor.enumChoices = {"Top", "Center", "Bottom"};
    button.properties.push_back(std::move(buttonV));
    {
        PropertyInfo padding{
            "contentPadding",
            "Content",
            VariantType::Rect,
            PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
            Variant(Rect{0, 0, 0, 0}),
            [](const Object& o) { return Variant(As<Button>(o)->ContentPadding()); },
            [](Object& o, const Variant& v) {
                const auto* padding = v.TryGet<Rect>();
                if (!padding) return TypeError("contentPadding expects Rect");
                for (const float side : {padding->x, padding->y, padding->w, padding->h})
                    if (!std::isfinite(side) || side < 0.0f || side > Button::kMaxContentPadding)
                        return TypeError("contentPadding must be four numbers from 0 to 2048");
                As<Button>(o)->SetContentPadding(*padding);
                return Status::Ok();
            }};
        padding.editor.displayName = "Content padding";
        padding.editor.description =
            "Insets the caption from the left, top, right and bottom of the button, in layout pixels, so text can be "
            "centred on uneven art such as a face with a drop shadow below it.";
        padding.editor.hasRange = true;
        padding.editor.minimum = 0.0;
        padding.editor.maximum = Button::kMaxContentPadding;
        padding.editor.step = 1.0;
        button.properties.push_back(std::move(padding));
    }
    button.signals.push_back({"activated", "啟用", "Button was activated by pointer or keyboard.", {}});
    AddTextFitProperties<Button>(button);
    add(std::move(button));
    add({"IconButton", "Button", "UI/Input", [] { return std::make_unique<IconButton>(); }});
    TypeInfo textureButton{"TextureButton", "Button", "UI/Input",
                           [] { return std::make_unique<TextureButton>(); }};
    const auto addTextureButtonPath = [&textureButton](const char* name,
                                                       const char* displayName,
                                                       auto getter,
                                                       auto setter) {
        auto property = StringProperty(
            name, "Content", std::move(getter), std::move(setter));
        property.flags = property.flags | PropertyFlags::ResourcePath;
        property.editor.displayName = displayName;
        property.editor.resourceFilter = "image";
        textureButton.properties.push_back(std::move(property));
    };
    addTextureButtonPath(
        "normalPath", "Normal texture", [](const Object& o) { return As<TextureButton>(o)->NormalPath(); },
        [](Object& o, std::string v) {
            As<TextureButton>(o)->SetNormalPath(std::move(v));
            return Status::Ok();
        });
    addTextureButtonPath(
        "hoverPath", "Hover texture", [](const Object& o) { return As<TextureButton>(o)->HoverPath(); },
        [](Object& o, std::string v) {
            As<TextureButton>(o)->SetHoverPath(std::move(v));
            return Status::Ok();
        });
    addTextureButtonPath(
        "pressedPath", "Pressed texture", [](const Object& o) { return As<TextureButton>(o)->PressedPath(); },
        [](Object& o, std::string v) {
            As<TextureButton>(o)->SetPressedPath(std::move(v));
            return Status::Ok();
        });
    addTextureButtonPath(
        "disabledPath", "Disabled texture",
        [](const Object& o) { return As<TextureButton>(o)->DisabledPath(); },
        [](Object& o, std::string v) {
            As<TextureButton>(o)->SetDisabledPath(std::move(v));
            return Status::Ok();
        });
    auto textureButtonScale = StringProperty(
        "scaleMode", "Display",
        [](const Object& o) {
            switch (As<TextureButton>(o)->ScaleMode()) {
                case TextureScaleMode::Fit: return std::string("Fit");
                case TextureScaleMode::Fill: return std::string("Fill");
                case TextureScaleMode::Original: return std::string("Original");
                default: return std::string("Stretch");
            }
        },
        [](Object& o, std::string v) {
            auto* value = As<TextureButton>(o);
            if (v == "Stretch") value->SetScaleMode(TextureScaleMode::Stretch);
            else if (v == "Fit") value->SetScaleMode(TextureScaleMode::Fit);
            else if (v == "Fill") value->SetScaleMode(TextureScaleMode::Fill);
            else if (v == "Original") value->SetScaleMode(TextureScaleMode::Original);
            else return TypeError("scaleMode expects Stretch, Fit, Fill, or Original");
            return Status::Ok();
        });
    textureButtonScale.editor.enumChoices = {"Stretch", "Fit", "Fill", "Original"};
    textureButton.properties.push_back(std::move(textureButtonScale));
    {
        PropertyInfo margins{"patchMargins",
                             "Display",
                             VariantType::Rect,
                             PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
                             Variant(Rect{0, 0, 0, 0}),
                             [](const Object& o) { return Variant(As<TextureButton>(o)->PatchMargins()); },
                             [](Object& o, const Variant& v) {
                                 const auto* margins = v.TryGet<Rect>();
                                 if (!margins) return TypeError("patchMargins expects Rect");
                                 for (const float side : {margins->x, margins->y, margins->w, margins->h})
                                     if (!std::isfinite(side) || side < 0.0f)
                                         return TypeError("patchMargins must be four non-negative numbers");
                                 As<TextureButton>(o)->SetPatchMargins(*margins);
                                 return Status::Ok();
                             }};
        margins.editor.displayName = "Nine-slice margins";
        margins.editor.description =
            "Image pixels kept unstretched at the left, top, right and bottom of every state image; zero draws the images by scaleMode.";
        textureButton.properties.push_back(std::move(margins));
        auto scale = NumberProperty(
            "patchScale", "Display",
            [](const Object& o) { return static_cast<double>(As<TextureButton>(o)->PatchScale()); },
            [](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.01 || v > 16.0)
                    return TypeError("patchScale must be between 0.01 and 16");
                As<TextureButton>(o)->SetPatchScale(static_cast<float>(v));
                return Status::Ok();
            });
        scale.editor.hasRange = true;
        scale.editor.minimum = 0.01;
        scale.editor.maximum = 16;
        scale.editor.step = 0.01;
        scale.editor.description = "Size of the drawn nine-slice border relative to patchMargins in the image.";
        textureButton.properties.push_back(std::move(scale));
    }
    add(std::move(textureButton));
}

}  // namespace px::ui::builtin_types
