// The built-in UI types: the value and text inputs (CheckBox, Slider, LineEdit,
// TextEdit, OptionButton, SpinBox, RadioButton, ScrollBar), RichTextLabel,
// ColorRect, NinePatchRect, Separator and VideoRect.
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

void RegisterInputTypes(const AddType& add) {
    TypeInfo colorRect{"ColorRect", "Control", "UI/Display", [] { return std::make_unique<ColorRect>(); }};
    colorRect.properties.push_back(
        {"color", "Display", VariantType::Color,
         PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable, Variant(Color{}),
         [](const Object& o) { return Variant(As<ColorRect>(o)->GetColor()); },
         [](Object& o, const Variant& v) {
             if (auto* c = v.TryGet<Color>()) {
                 As<ColorRect>(o)->SetColor(*c);
                 return Status::Ok();
             }
             return TypeError("color expects Color");
         }});
    add(std::move(colorRect));
    TypeInfo checkbox{"CheckBox", "Button", "UI/Input", [] { return std::make_unique<CheckBox>(); }};
    checkbox.properties.push_back(BoolProperty(
        "checked", "Value", [](const Object& o) { return As<CheckBox>(o)->Checked(); },
        [](Object& o, bool v) {
            As<CheckBox>(o)->SetChecked(v);
            return Status::Ok();
        }));
    checkbox.signals.push_back({"toggled", "切換", "Checked state changed.", {{"value", VariantType::Bool}}});
    add(std::move(checkbox));
    TypeInfo slider{"Slider", "Control", "UI/Input", [] { return std::make_unique<Slider>(); }};
    slider.properties.push_back(NumberProperty(
        "minimum", "Value", [](const Object& o) { return As<Slider>(o)->Minimum(); },
        [](Object& o, double v) {
            auto* s = As<Slider>(o);
            s->SetRange(v, s->Maximum(), s->Step());
            return Status::Ok();
        }));
    slider.properties.push_back(NumberProperty(
        "maximum", "Value", [](const Object& o) { return As<Slider>(o)->Maximum(); },
        [](Object& o, double v) {
            auto* s = As<Slider>(o);
            s->SetRange(s->Minimum(), v, s->Step());
            return Status::Ok();
        }));
    slider.properties.push_back(NumberProperty(
        "step", "Value", [](const Object& o) { return As<Slider>(o)->Step(); },
        [](Object& o, double v) {
            auto* s = As<Slider>(o);
            s->SetRange(s->Minimum(), s->Maximum(), v);
            return Status::Ok();
        }));
    slider.properties.push_back(NumberProperty(
        "value", "Value", [](const Object& o) { return As<Slider>(o)->Value(); },
        [](Object& o, double v) {
            As<Slider>(o)->SetValue(v);
            return Status::Ok();
        }));
    const auto addSliderTexture = [&slider](const char* name, const char* displayName, auto getter,
                                            auto setter) {
        auto property = StringProperty(name, "Skin", std::move(getter), std::move(setter));
        property.flags = property.flags | PropertyFlags::ResourcePath;
        property.editor.displayName = displayName;
        property.editor.resourceFilter = "image";
        slider.properties.push_back(std::move(property));
    };
    addSliderTexture(
        "railPath", "Rail texture", [](const Object& o) { return As<Slider>(o)->RailPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetRailPath(std::move(v));
            return Status::Ok();
        });
    addSliderTexture(
        "railHoverPath", "Rail hover texture", [](const Object& o) { return As<Slider>(o)->RailHoverPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetRailHoverPath(std::move(v));
            return Status::Ok();
        });
    addSliderTexture(
        "railPressedPath", "Rail pressed texture",
        [](const Object& o) { return As<Slider>(o)->RailPressedPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetRailPressedPath(std::move(v));
            return Status::Ok();
        });
    addSliderTexture(
        "knobPath", "Knob texture", [](const Object& o) { return As<Slider>(o)->KnobPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetKnobPath(std::move(v));
            return Status::Ok();
        });
    addSliderTexture(
        "knobHoverPath", "Knob hover texture", [](const Object& o) { return As<Slider>(o)->KnobHoverPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetKnobHoverPath(std::move(v));
            return Status::Ok();
        });
    addSliderTexture(
        "knobPressedPath", "Knob pressed texture",
        [](const Object& o) { return As<Slider>(o)->KnobPressedPath(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetKnobPressedPath(std::move(v));
            return Status::Ok();
        });
    auto railHeight = NumberProperty(
        "railHeight", "Skin", [](const Object& o) { return As<Slider>(o)->RailHeight(); },
        [](Object& o, double v) {
            As<Slider>(o)->SetRailHeight(static_cast<float>(v));
            return Status::Ok();
        });
    railHeight.editor.hasRange = true;
    railHeight.editor.minimum = 1;
    railHeight.editor.maximum = 128;
    railHeight.editor.step = 1;
    slider.properties.push_back(std::move(railHeight));
    auto knobSize = NumberProperty(
        "knobSize", "Skin", [](const Object& o) { return As<Slider>(o)->KnobSize(); },
        [](Object& o, double v) {
            As<Slider>(o)->SetKnobSize(static_cast<float>(v));
            return Status::Ok();
        });
    knobSize.editor.hasRange = true;
    knobSize.editor.minimum = 1;
    knobSize.editor.maximum = 256;
    knobSize.editor.step = 1;
    slider.properties.push_back(std::move(knobSize));
    slider.properties.push_back(BoolProperty(
        "fillRailToValue", "Skin", [](const Object& o) { return As<Slider>(o)->FillRailToValue(); },
        [](Object& o, bool v) {
            As<Slider>(o)->SetFillRailToValue(v);
            return Status::Ok();
        }));
    auto optionKey = StringProperty(
        "optionKey", "Value", [](const Object& o) { return As<Slider>(o)->OptionKey(); },
        [](Object& o, std::string v) {
            As<Slider>(o)->SetOptionKey(std::move(v));
            return Status::Ok();
        });
    optionKey.editor.description = "Name of the Player option (player.options) this slider edits.";
    slider.properties.push_back(std::move(optionKey));
    slider.signals.push_back(
        {"valueChanged", "數值變更", "Slider value changed.", {{"value", VariantType::Number}}});
    add(std::move(slider));
    TypeInfo lineEdit{"LineEdit", "Control", "UI/Input", [] { return std::make_unique<LineEdit>(); }};
    lineEdit.properties.push_back(StringProperty(
        "text", "Content", [](const Object& o) { return As<LineEdit>(o)->Text(); },
        [](Object& o, std::string v) {
            As<LineEdit>(o)->SetText(std::move(v));
            return Status::Ok();
        }));
    lineEdit.properties.push_back(StringProperty(
        "placeholder", "Content", [](const Object& o) { return As<LineEdit>(o)->Placeholder(); },
        [](Object& o, std::string v) {
            As<LineEdit>(o)->SetPlaceholder(std::move(v));
            return Status::Ok();
        }));
    lineEdit.properties.push_back(NumberProperty(
        "fontSize", "Theme", [](const Object& o) { return static_cast<double>(As<LineEdit>(o)->FontSize()); },
        [](Object& o, double v) {
            As<LineEdit>(o)->SetFontSize(static_cast<int>(v));
            return Status::Ok();
        }));
    auto maxLength = NumberProperty(
        "maxLength", "Content",
        [](const Object& o) { return static_cast<double>(As<LineEdit>(o)->MaxLength()); },
        [](Object& o, double v) {
            As<LineEdit>(o)->SetMaxLength(static_cast<std::size_t>(std::clamp(v, 0.0, 4096.0)));
            return Status::Ok();
        });
    maxLength.editor.hasRange = true;
    maxLength.editor.minimum = 0;
    maxLength.editor.maximum = 4096;
    maxLength.editor.step = 1;
    maxLength.editor.description = "Most characters the field takes; 0: no limit.";
    lineEdit.properties.push_back(std::move(maxLength));
    lineEdit.signals.push_back({"textChanged", "文字變更", "Text content changed.", {{"text", VariantType::String}}});
    lineEdit.signals.push_back({"submitted", "送出", "Text was submitted.", {{"text", VariantType::String}}});
    lineEdit.signals.push_back({"cancelled", "取消", "Escape was pressed in the field.", {}});
    add(std::move(lineEdit));
    TypeInfo rich{"RichTextLabel", "Label", "UI/Display", [] { return std::make_unique<RichTextLabel>(); }};
    rich.properties.push_back(StringProperty(
        "markup", "Content", [](const Object& o) { return As<RichTextLabel>(o)->Markup(); },
        [](Object& o, std::string v) {
            As<RichTextLabel>(o)->SetMarkup(std::move(v));
            return Status::Ok();
        }));
    rich.properties.push_back(BoolProperty(
        "vertical", "Content", [](const Object& o) { return As<RichTextLabel>(o)->Vertical(); },
        [](Object& o, bool v) {
            As<RichTextLabel>(o)->SetVertical(v);
            return Status::Ok();
        }));
    auto verticalRows = NumberProperty(
        "verticalRows", "Content",
        [](const Object& o) { return static_cast<double>(As<RichTextLabel>(o)->VerticalRows()); },
        [](Object& o, double v) {
            As<RichTextLabel>(o)->SetVerticalRows(static_cast<std::size_t>(std::max(0.0, v)));
            return Status::Ok();
        });
    verticalRows.editor.hasRange = true;
    verticalRows.editor.minimum = 0;
    verticalRows.editor.maximum = 4096;
    verticalRows.editor.step = 1;
    rich.properties.push_back(std::move(verticalRows));
    auto lineHeight = NumberProperty(
        "lineHeight", "Theme",
        [](const Object& o) { return static_cast<double>(As<RichTextLabel>(o)->LineHeight()); },
        [](Object& o, double v) {
            As<RichTextLabel>(o)->SetLineHeight(static_cast<float>(v));
            return Status::Ok();
        });
    lineHeight.editor.displayName = "Line height";
    lineHeight.editor.description = "Line to line as a multiple of the font size (1.5 reads well in CJK and Latin); 0: the font's own spacing";
    lineHeight.editor.hasRange = true;
    lineHeight.editor.minimum = 0;
    lineHeight.editor.maximum = 4;
    lineHeight.editor.step = 0.05;
    rich.properties.push_back(std::move(lineHeight));
    add(std::move(rich));
    TypeInfo ninePatch{"NinePatchRect", "Control", "UI/Display",
                       [] { return std::make_unique<NinePatchRect>(); }};
    auto ninePatchPath = StringProperty(
        "path", "Content", [](const Object& o) { return As<NinePatchRect>(o)->Path(); },
        [](Object& o, std::string v) {
            As<NinePatchRect>(o)->SetPath(std::move(v));
            return Status::Ok();
        });
    ninePatchPath.flags = ninePatchPath.flags | PropertyFlags::ResourcePath;
    ninePatchPath.editor.displayName = "圖片";
    ninePatchPath.editor.resourceFilter = "image";
    ninePatch.properties.push_back(std::move(ninePatchPath));
    ninePatch.properties.push_back(
        {"patchMargins", "Display", VariantType::Rect,
         PropertyFlags::Editable | PropertyFlags::Serializable | PropertyFlags::Bindable,
         Variant(Rect{16, 16, 16, 16}),
         [](const Object& o) { return Variant(As<NinePatchRect>(o)->PatchMargins()); },
         [](Object& o, const Variant& v) {
             const auto* margins = v.TryGet<Rect>();
             if (!margins) return TypeError("patchMargins expects Rect");
             As<NinePatchRect>(o)->SetPatchMargins(*margins);
             return Status::Ok();
         }});
    ninePatch.properties.push_back(BoolProperty(
        "drawCenter", "Display", [](const Object& o) { return As<NinePatchRect>(o)->DrawCenter(); },
        [](Object& o, bool v) {
            As<NinePatchRect>(o)->SetDrawCenter(v);
            return Status::Ok();
        }));
    auto ninePatchScale = NumberProperty(
        "patchScale", "Display",
        [](const Object& o) { return static_cast<double>(As<NinePatchRect>(o)->PatchScale()); },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.01 || v > 16.0)
                return TypeError("patchScale must be between 0.01 and 16");
            As<NinePatchRect>(o)->SetPatchScale(static_cast<float>(v));
            return Status::Ok();
        });
    ninePatchScale.editor.hasRange = true;
    ninePatchScale.editor.minimum = 0.01;
    ninePatchScale.editor.maximum = 16;
    ninePatchScale.editor.step = 0.01;
    ninePatchScale.editor.description =
        "Size of the drawn border relative to patchMargins in the image: 0.5 for an image made at twice the layout's resolution.";
    ninePatch.properties.push_back(std::move(ninePatchScale));
    add(std::move(ninePatch));

    TypeInfo textEdit{"TextEdit", "Control", "UI/Input", [] { return std::make_unique<TextEdit>(); }};
    auto multilineText = StringProperty(
        "text", "Content", [](const Object& o) { return As<TextEdit>(o)->Text(); },
        [](Object& o, std::string v) {
            As<TextEdit>(o)->SetText(std::move(v));
            return Status::Ok();
        });
    multilineText.editor.multiline = true;
    textEdit.properties.push_back(std::move(multilineText));
    textEdit.properties.push_back(StringProperty(
        "placeholder", "Content", [](const Object& o) { return As<TextEdit>(o)->Placeholder(); },
        [](Object& o, std::string v) {
            As<TextEdit>(o)->SetPlaceholder(std::move(v));
            return Status::Ok();
        }));
    textEdit.properties.push_back(BoolProperty(
        "readOnly", "Interaction", [](const Object& o) { return As<TextEdit>(o)->ReadOnly(); },
        [](Object& o, bool v) {
            As<TextEdit>(o)->SetReadOnly(v);
            return Status::Ok();
        }));
    textEdit.signals.push_back(
        {"textChanged", "文字變更", "Text content changed.", {{"text", VariantType::String}}});
    add(std::move(textEdit));

    TypeInfo optionButton{"OptionButton", "Button", "UI/Input",
                          [] { return std::make_unique<OptionButton>(); }};
    optionButton.properties.push_back({"options", "Content", VariantType::Array,
                                       PropertyFlags::Editable | PropertyFlags::Serializable,
                                       Variant(VariantArray{}),
                                       [](const Object& o) {
                                           VariantArray values;
                                           for (const auto& option : As<OptionButton>(o)->Options())
                                               values.emplace_back(option);
                                           return Variant(std::move(values));
                                       },
                                       [](Object& o, const Variant& v) {
                                           const auto* array = v.AsArray();
                                           if (!array) return TypeError("options expects Array");
                                           std::vector<std::string> values;
                                           for (const auto& item : *array) {
                                               const auto* text = item.TryGet<std::string>();
                                               if (!text) return TypeError("options entries must be String");
                                               values.push_back(*text);
                                           }
                                           As<OptionButton>(o)->SetOptions(std::move(values));
                                           return Status::Ok();
                                       }});
    optionButton.properties.push_back(IntegerProperty(
        "selected", "Value",
        [](const Object& o) { return static_cast<std::int64_t>(As<OptionButton>(o)->Selected()); },
        [](Object& o, std::int64_t v) {
            As<OptionButton>(o)->SetSelected(static_cast<int>(v));
            return Status::Ok();
        }));
    optionButton.signals.push_back({"itemSelected",
                                    "選項變更",
                                    "Selected option changed.",
                                    {{"index", VariantType::Integer}, {"text", VariantType::String}}});
    add(std::move(optionButton));

    TypeInfo spinBox{"SpinBox", "Control", "UI/Input", [] { return std::make_unique<SpinBox>(); }};
    spinBox.properties.push_back(NumberProperty(
        "minimum", "Value", [](const Object& o) { return As<SpinBox>(o)->Minimum(); },
        [](Object& o, double v) {
            auto* spin = As<SpinBox>(o);
            spin->SetRange(v, spin->Maximum(), spin->Step());
            return Status::Ok();
        }));
    spinBox.properties.push_back(NumberProperty(
        "maximum", "Value", [](const Object& o) { return As<SpinBox>(o)->Maximum(); },
        [](Object& o, double v) {
            auto* spin = As<SpinBox>(o);
            spin->SetRange(spin->Minimum(), v, spin->Step());
            return Status::Ok();
        }));
    spinBox.properties.push_back(NumberProperty(
        "step", "Value", [](const Object& o) { return As<SpinBox>(o)->Step(); },
        [](Object& o, double v) {
            auto* spin = As<SpinBox>(o);
            spin->SetRange(spin->Minimum(), spin->Maximum(), v);
            return Status::Ok();
        }));
    spinBox.properties.push_back(NumberProperty(
        "value", "Value", [](const Object& o) { return As<SpinBox>(o)->Value(); },
        [](Object& o, double v) {
            As<SpinBox>(o)->SetValue(v);
            return Status::Ok();
        }));
    spinBox.signals.push_back(
        {"valueChanged", "數值變更", "SpinBox value changed.", {{"value", VariantType::Number}}});
    add(std::move(spinBox));

    TypeInfo radio{"RadioButton", "CheckBox", "UI/Input", [] { return std::make_unique<RadioButton>(); }};
    radio.properties.push_back(StringProperty(
        "group", "Behavior", [](const Object& o) { return As<RadioButton>(o)->Group(); },
        [](Object& o, std::string v) {
            As<RadioButton>(o)->SetGroup(std::move(v));
            return Status::Ok();
        }));
    add(std::move(radio));

    TypeInfo separator{"Separator", "Control", "UI/Display", [] { return std::make_unique<Separator>(); }};
    auto separatorOrientation = StringProperty(
        "orientation", "Layout",
        [](const Object& o) {
            return As<Separator>(o)->Orientation() == SeparatorOrientation::Horizontal
                       ? std::string("Horizontal")
                       : std::string("Vertical");
        },
        [](Object& o, std::string v) {
            if (v == "Horizontal")
                As<Separator>(o)->SetOrientation(SeparatorOrientation::Horizontal);
            else if (v == "Vertical")
                As<Separator>(o)->SetOrientation(SeparatorOrientation::Vertical);
            else
                return TypeError("orientation expects Horizontal or Vertical");
            return Status::Ok();
        });
    separatorOrientation.editor.enumChoices = {"Horizontal", "Vertical"};
    separator.properties.push_back(std::move(separatorOrientation));
    add(std::move(separator));

    TypeInfo scrollBar{"ScrollBar", "Slider", "UI/Input", [] { return std::make_unique<ScrollBar>(); }};
    scrollBar.properties.push_back(BoolProperty(
        "vertical", "Layout", [](const Object& o) { return As<ScrollBar>(o)->Vertical(); },
        [](Object& o, bool v) {
            As<ScrollBar>(o)->SetVertical(v);
            return Status::Ok();
        }));
    scrollBar.properties.push_back(NumberProperty(
        "page", "Value", [](const Object& o) { return As<ScrollBar>(o)->Page(); },
        [](Object& o, double v) {
            As<ScrollBar>(o)->SetPage(v);
            return Status::Ok();
        }));
    add(std::move(scrollBar));

    TypeInfo videoRect{"VideoRect", "Control", "UI/Display", [] { return std::make_unique<VideoRect>(); }};
    auto videoPath = StringProperty(
        "path", "Content", [](const Object& o) { return As<VideoRect>(o)->Path(); },
        [](Object& o, std::string v) {
            As<VideoRect>(o)->SetPath(std::move(v));
            return Status::Ok();
        });
    videoPath.flags = videoPath.flags | PropertyFlags::ResourcePath;
    videoPath.editor.displayName = "影片";
    videoPath.editor.resourceFilter = "video";
    videoRect.properties.push_back(std::move(videoPath));
    auto videoPoster = StringProperty(
        "poster", "Content", [](const Object& o) { return As<VideoRect>(o)->Poster(); },
        [](Object& o, std::string v) {
            As<VideoRect>(o)->SetPoster(std::move(v));
            return Status::Ok();
        });
    videoPoster.flags = videoPoster.flags | PropertyFlags::ResourcePath;
    videoPoster.editor.displayName = "預覽圖片";
    videoPoster.editor.resourceFilter = "image";
    videoRect.properties.push_back(std::move(videoPoster));
    videoRect.properties.push_back(BoolProperty(
        "autoplay", "Playback", [](const Object& o) { return As<VideoRect>(o)->Autoplay(); },
        [](Object& o, bool v) {
            As<VideoRect>(o)->SetAutoplay(v);
            return Status::Ok();
        }));
    videoRect.properties.push_back(BoolProperty(
        "loop", "Playback", [](const Object& o) { return As<VideoRect>(o)->Loop(); },
        [](Object& o, bool v) {
            As<VideoRect>(o)->SetLoop(v);
            return Status::Ok();
        }));
    videoRect.properties.push_back(BoolProperty(
        "playing", "Playback", [](const Object& o) { return As<VideoRect>(o)->Playing(); },
        [](Object& o, bool v) {
            As<VideoRect>(o)->SetPlaying(v);
            return Status::Ok();
        }));
    videoRect.signals.push_back({"playbackStarted", "開始播放", "Video playback started.", {}});
    videoRect.signals.push_back({"playbackStopped", "停止播放", "Video playback stopped.", {}});
    add(std::move(videoRect));
}

}  // namespace px::ui::builtin_types
