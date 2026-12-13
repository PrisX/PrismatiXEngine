// The built-in UI types: TextureRect, MotionRect, SpriteText, ProgressBar and
// the virtualized views.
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

void RegisterMediaAndViewTypes(const AddType& add) {
    TypeInfo texture{"TextureRect", "Control", "UI/Display", [] { return std::make_unique<TextureRect>(); }};
    auto texturePath = StringProperty(
        "path", "Content", [](const Object& o) { return As<TextureRect>(o)->Path(); },
        [](Object& o, std::string v) { return As<TextureRect>(o)->SetPath(std::move(v)); });
    texturePath.flags = texturePath.flags | PropertyFlags::ResourcePath;
    texturePath.editor.displayName = "Texture";
    texturePath.editor.resourceFilter = "image";
    texturePath.editor.description = "Image or .pxportrait descriptor used by this TextureRect.";
    texture.properties.push_back(std::move(texturePath));
    PropertyInfo textureReference{"texture",
                                  "Content",
                                  VariantType::ResourceRef,
                                  PropertyFlags::Editable | PropertyFlags::Serializable,
                                  Variant(ResourceRefValue{}),
                                  [](const Object& o) { return Variant(As<TextureRect>(o)->Texture()); },
                                  [](Object& o, const Variant& value) {
                                      const auto* reference = value.TryGet<ResourceRefValue>();
                                      if (!reference) return TypeError("texture expects a ResourceRef");
                                      return As<TextureRect>(o)->SetTexture(*reference);
                                  }};
    textureReference.editor.displayName = "Texture asset";
    textureReference.editor.description = "UUID-authoritative image resource.";
    textureReference.editor.resourceFilter = "image";
    texture.properties.push_back(std::move(textureReference));
    auto scaleMode = StringProperty(
        "scaleMode", "Display",
        [](const Object& o) {
            switch (As<TextureRect>(o)->ScaleMode()) {
                case TextureScaleMode::Fit:
                    return std::string("Fit");
                case TextureScaleMode::Fill:
                    return std::string("Fill");
                case TextureScaleMode::Original:
                    return std::string("Original");
                default:
                    return std::string("Stretch");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Stretch")
                As<TextureRect>(o)->SetScaleMode(TextureScaleMode::Stretch);
            else if (v == "Fit")
                As<TextureRect>(o)->SetScaleMode(TextureScaleMode::Fit);
            else if (v == "Fill")
                As<TextureRect>(o)->SetScaleMode(TextureScaleMode::Fill);
            else if (v == "Original")
                As<TextureRect>(o)->SetScaleMode(TextureScaleMode::Original);
            else
                return TypeError("scaleMode expects Stretch, Fit, Fill, or Original");
            return Status::Ok();
        });
    scaleMode.editor.displayName = "Scale mode";
    scaleMode.editor.enumChoices = {"Stretch", "Fit", "Fill", "Original"};
    texture.properties.push_back(std::move(scaleMode));
    PropertyInfo textureRegion{"region",
                               "Content",
                               VariantType::Rect,
                               PropertyFlags::Editable | PropertyFlags::Serializable |
                                   PropertyFlags::Bindable,
                               Variant(Rect{}),
                               [](const Object& o) { return Variant(As<TextureRect>(o)->Region()); },
                               [](Object& o, const Variant& v) {
                                   const auto* rect = v.TryGet<Rect>();
                                   if (!rect || rect->x < 0 || rect->y < 0 || rect->w < 0 || rect->h < 0)
                                       return TypeError("region expects a non-negative Rect in image pixels");
                                   As<TextureRect>(o)->SetRegion(*rect);
                                   return Status::Ok();
                               }};
    textureRegion.editor.displayName = "Region";
    textureRegion.editor.description = "Atlas cell in image pixels; empty shows the whole image.";
    texture.properties.push_back(std::move(textureRegion));
    texture.properties.push_back(BoolProperty(
        "lockAspectRatio", "Layout", [](const Object& o) { return As<TextureRect>(o)->LockAspectRatio(); },
        [](Object& o, bool v) {
            As<TextureRect>(o)->SetLockAspectRatio(v);
            return Status::Ok();
        }));
    auto textureH = StringProperty(
        "horizontalAlignment", "Display",
        [](const Object& o) {
            switch (As<TextureRect>(o)->HorizontalAlignment()) {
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
                As<TextureRect>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Left);
            else if (v == "Center")
                As<TextureRect>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Center);
            else if (v == "Right")
                As<TextureRect>(o)->SetHorizontalAlignment(HorizontalTextAlignment::Right);
            else
                return TypeError("horizontalAlignment expects Left, Center, or Right");
            return Status::Ok();
        });
    textureH.editor.displayName = "Horizontal alignment";
    textureH.editor.enumChoices = {"Left", "Center", "Right"};
    texture.properties.push_back(std::move(textureH));
    auto textureV = StringProperty(
        "verticalAlignment", "Display",
        [](const Object& o) {
            switch (As<TextureRect>(o)->VerticalAlignment()) {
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
                As<TextureRect>(o)->SetVerticalAlignment(VerticalTextAlignment::Top);
            else if (v == "Center")
                As<TextureRect>(o)->SetVerticalAlignment(VerticalTextAlignment::Center);
            else if (v == "Bottom")
                As<TextureRect>(o)->SetVerticalAlignment(VerticalTextAlignment::Bottom);
            else
                return TypeError("verticalAlignment expects Top, Center, or Bottom");
            return Status::Ok();
        });
    textureV.editor.displayName = "Vertical alignment";
    textureV.editor.enumChoices = {"Top", "Center", "Bottom"};
    texture.properties.push_back(std::move(textureV));
    auto opacity = NumberProperty(
        "opacity", "Display", [](const Object& o) { return As<TextureRect>(o)->Opacity(); },
        [](Object& o, double v) {
            As<TextureRect>(o)->SetOpacity(static_cast<float>(v));
            return Status::Ok();
        });
    opacity.editor.hasRange = true;
    opacity.editor.minimum = 0;
    opacity.editor.maximum = 1;
    opacity.editor.step = .01;
    opacity.editor.tokenBindable = true;
    texture.properties.push_back(std::move(opacity));
    add(std::move(texture));
    TypeInfo motion{"MotionRect", "Control", "UI/Display", [] { return std::make_unique<MotionRect>(); }};
    auto motionPath = StringProperty(
        "path", "Content", [](const Object& o) { return As<MotionRect>(o)->Path(); },
        [](Object& o, std::string v) { return As<MotionRect>(o)->SetPath(std::move(v)); });
    motionPath.flags = motionPath.flags | PropertyFlags::ResourcePath;
    motionPath.editor.displayName = "Motion clip";
    motionPath.editor.resourceFilter = "motion";
    motion.properties.push_back(std::move(motionPath));
    motion.properties.push_back(BoolProperty(
        "autoplay", "Playback", [](const Object& o) { return As<MotionRect>(o)->Autoplay(); },
        [](Object& o, bool v) {
            As<MotionRect>(o)->SetAutoplay(v);
            return Status::Ok();
        }));
    motion.properties.push_back(BoolProperty(
        "playing", "Playback", [](const Object& o) { return As<MotionRect>(o)->Playing(); },
        [](Object& o, bool v) {
            As<MotionRect>(o)->SetPlaying(v);
            return Status::Ok();
        }));
    auto motionSpeed = NumberProperty(
        "speed", "Playback", [](const Object& o) { return As<MotionRect>(o)->Speed(); },
        [](Object& o, double v) { return As<MotionRect>(o)->SetSpeed(v); });
    motionSpeed.editor.hasRange = true;
    motionSpeed.editor.minimum = 0.01;
    motionSpeed.editor.maximum = 16;
    motion.properties.push_back(std::move(motionSpeed));
    motion.properties.push_back(NumberProperty(
        "position", "Playback", [](const Object& o) { return As<MotionRect>(o)->Position(); },
        [](Object& o, double v) {
            As<MotionRect>(o)->Seek(v);
            return Status::Ok();
        }));
    motion.signals.push_back({"playbackFinished", "Playback finished",
                              "Non-looping motion reached its final frame.", {}});
    add(std::move(motion));
    TypeInfo spriteText{"SpriteText", "Control", "UI/Display", [] { return std::make_unique<SpriteText>(); }};
    spriteText.properties.push_back(StringProperty(
        "text", "Content", [](const Object& o) { return As<SpriteText>(o)->Text(); },
        [](Object& o, std::string value) {
            if (value.size() > 1024) return TypeError("SpriteText text exceeds 1024 bytes");
            As<SpriteText>(o)->SetText(std::move(value));
            return Status::Ok();
        }));
    spriteText.properties.push_back(NumberProperty(
        "advance", "Layout", [](const Object& o) { return As<SpriteText>(o)->Advance(); },
        [](Object& o, const double value) {
            if (!std::isfinite(value) || value < 0 || value > 4096)
                return TypeError("SpriteText advance must be between 0 and 4096");
            As<SpriteText>(o)->SetAdvance(static_cast<float>(value));
            return Status::Ok();
        }));
    spriteText.properties.push_back({"glyphs", "Content", VariantType::Array,
        PropertyFlags::Editable | PropertyFlags::Serializable,
        Variant(VariantArray{}),
        [](const Object& o) {
            VariantArray values;
            for (const auto& glyph : As<SpriteText>(o)->Glyphs()) {
                values.emplace_back(VariantObject{
                    {"character", Variant(glyph.character)},
                    {"path", Variant(glyph.path)},
                    {"x", Variant(glyph.x)}, {"y", Variant(glyph.y)},
                    {"width", Variant(glyph.width)},
                    {"height", Variant(glyph.height)},
                });
            }
            return Variant(std::move(values));
        },
        [](Object& o, const Variant& value) {
            const auto* array = value.AsArray();
            if (!array || array->empty() || array->size() > 128)
                return TypeError("SpriteText glyphs must contain 1 to 128 entries");
            std::vector<SpriteGlyph> glyphs;
            std::unordered_set<std::string> seen;
            glyphs.reserve(array->size());
            for (const auto& item : *array) {
                const auto* object = item.AsObject();
                if (!object || object->size() != 6)
                    return TypeError("SpriteText glyph entry requires character, path, x, y, width and height");
                const auto characterIt = object->find("character");
                const auto pathIt = object->find("path");
                if (characterIt == object->end() || pathIt == object->end())
                    return TypeError("SpriteText glyph character and path are required");
                const auto* character = characterIt->second.TryGet<std::string>();
                const auto* path = pathIt->second.TryGet<std::string>();
                const auto x = GlyphNumber(*object, "x"), y = GlyphNumber(*object, "y");
                const auto width = GlyphNumber(*object, "width");
                const auto height = GlyphNumber(*object, "height");
                if (!character || character->empty() ||
                    text::GraphemeBoundaries(*character).size() != 2 ||
                    !seen.insert(*character).second || !path || !SafeSpritePath(*path) ||
                    !x || !y || !width || !height ||
                    !std::isfinite(*x) || !std::isfinite(*y) ||
                    !std::isfinite(*width) || !std::isfinite(*height) ||
                    std::abs(*x) > 4096 || std::abs(*y) > 4096 ||
                    *width <= 0 || *width > 4096 ||
                    *height <= 0 || *height > 4096)
                    return TypeError("SpriteText glyph entry is invalid or duplicated");
                glyphs.push_back({*character, *path, static_cast<float>(*x),
                                  static_cast<float>(*y), static_cast<float>(*width),
                                  static_cast<float>(*height)});
            }
            As<SpriteText>(o)->SetGlyphs(std::move(glyphs));
            return Status::Ok();
        }});
    add(std::move(spriteText));
    TypeInfo progress{"ProgressBar", "Control", "UI/Display", [] { return std::make_unique<ProgressBar>(); }};
    progress.properties.push_back(NumberProperty(
        "value", "Value", [](const Object& o) { return As<ProgressBar>(o)->Value(); },
        [](Object& o, double v) {
            As<ProgressBar>(o)->SetValue(v);
            return Status::Ok();
        }));
    // The range the bar spans (0 to 100 unless set): bind a Story variable's
    // vars.<name>.minimum and .maximum, or set them as runtime properties.
    progress.properties.push_back(NumberProperty(
        "minimum", "Value", [](const Object& o) { return As<ProgressBar>(o)->Minimum(); },
        [](Object& o, double v) {
            if (!std::isfinite(v)) return TypeError("ProgressBar minimum must be a finite number");
            As<ProgressBar>(o)->SetMinimum(v);
            return Status::Ok();
        }));
    progress.properties.push_back(NumberProperty(
        "maximum", "Value", [](const Object& o) { return As<ProgressBar>(o)->Maximum(); },
        [](Object& o, double v) {
            if (!std::isfinite(v)) return TypeError("ProgressBar maximum must be a finite number");
            As<ProgressBar>(o)->SetMaximum(v);
            return Status::Ok();
        }));
    add(std::move(progress));
    TypeInfo virtualized{"VirtualizedView", "Control", "UI/Data",
                         [] { return std::make_unique<VirtualizedView>(); }};
    virtualized.properties.push_back(NumberProperty(
        "columns", "Data",
        [](const Object& o) { return static_cast<double>(As<VirtualizedView>(o)->GridColumns()); },
        [](Object& o, double v) {
            As<VirtualizedView>(o)->SetGridColumns(static_cast<std::size_t>(std::max(1.0, v)));
            return Status::Ok();
        }));
    virtualized.properties.push_back(Vec2Property(
        "itemExtent", "Data", [](const Object& o) { return As<VirtualizedView>(o)->ItemExtent(); },
        [](Object& o, Vec2 v) {
            As<VirtualizedView>(o)->SetItemExtent(v);
            return Status::Ok();
        }));
    virtualized.properties.push_back(Vec2Property(
        "gap", "Data", [](const Object& o) { return As<VirtualizedView>(o)->Gap(); },
        [](Object& o, Vec2 v) {
            As<VirtualizedView>(o)->SetGap(v);
            return Status::Ok();
        }));
    // The show transition every runtime-made item plays when the view fills;
    // `staggerSeconds` on the view spaces the items out.
    virtualized.properties.push_back(NumberProperty(
        "itemShowTransitionSeconds", "Display",
        [](const Object& o) {
            const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
            return static_cast<double>(s ? s->seconds : 0.0f);
        },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.0 || v > 2.0)
                return TypeError("itemShowTransitionSeconds must be between 0 and 2");
            As<VirtualizedView>(o)->EditItemShowTransition().seconds = static_cast<float>(v);
            return Status::Ok();
        }));
    virtualized.properties.push_back(NumberProperty(
        "itemShowDelaySeconds", "Display",
        [](const Object& o) {
            const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
            return static_cast<double>(s ? s->delaySeconds : 0.0f);
        },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.0 || v > 10.0)
                return TypeError("itemShowDelaySeconds must be between 0 and 10");
            As<VirtualizedView>(o)->EditItemShowTransition().delaySeconds = static_cast<float>(v);
            return Status::Ok();
        }));
    for (const bool vertical : {false, true})
        virtualized.properties.push_back(NumberProperty(
            vertical ? "itemShowOffsetY" : "itemShowOffsetX", "Display",
            [vertical](const Object& o) {
                const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
                return static_cast<double>(!s         ? (vertical ? 8.0f : 0.0f)
                                           : vertical ? s->offsetY
                                                      : s->offsetX);
            },
            [vertical](Object& o, double v) {
                if (!std::isfinite(v) || v < -2000.0 || v > 2000.0)
                    return TypeError("item transition offsets must be between -2000 and 2000");
                auto& s = As<VirtualizedView>(o)->EditItemShowTransition();
                (vertical ? s.offsetY : s.offsetX) = static_cast<float>(v);
                return Status::Ok();
            }));
    {
        auto ease = StringProperty(
            "itemShowTransitionEase", "Display",
            [](const Object& o) {
                const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
                return std::string(TransitionEaseName(s ? s->ease : TransitionEase::Quad));
            },
            [](Object& o, std::string v) {
                const auto ease = ParseTransitionEase(v);
                if (!ease) return TypeError("transition ease expects quad, linear, cubic or back");
                As<VirtualizedView>(o)->EditItemShowTransition().ease = *ease;
                return Status::Ok();
            });
        ease.editor.enumChoices = {"quad", "linear", "cubic", "back"};
        virtualized.properties.push_back(std::move(ease));
        auto wipe = StringProperty(
            "itemShowWipe", "Display",
            [](const Object& o) {
                const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
                return std::string(TransitionWipeName(s ? s->wipe : TransitionWipe::None));
            },
            [](Object& o, std::string v) {
                const auto wipe = ParseTransitionWipe(v);
                if (!wipe) return TypeError("wipe expects none, left, right, up or down");
                As<VirtualizedView>(o)->EditItemShowTransition().wipe = *wipe;
                return Status::Ok();
            });
        wipe.editor.enumChoices = {"none", "left", "right", "up", "down"};
        virtualized.properties.push_back(std::move(wipe));
    }
    virtualized.properties.push_back(NumberProperty(
        "itemShowScale", "Display",
        [](const Object& o) {
            const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
            return static_cast<double>(s ? s->scale : 1.0f);
        },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.0 || v > 10.0)
                return TypeError("itemShowScale must be between 0 and 10");
            As<VirtualizedView>(o)->EditItemShowTransition().scale = static_cast<float>(v);
            return Status::Ok();
        }));
    virtualized.properties.push_back(BoolProperty(
        "itemShowFade", "Display",
        [](const Object& o) {
            const auto& s = As<VirtualizedView>(o)->ItemShowTransition();
            return s ? s->fade : true;
        },
        [](Object& o, bool v) {
            As<VirtualizedView>(o)->EditItemShowTransition().fade = v;
            return Status::Ok();
        }));
    virtualized.properties.push_back(NumberProperty(
        "itemHoverScale", "Display",
        [](const Object& o) { return static_cast<double>(As<VirtualizedView>(o)->ItemHoverScale()); },
        [](Object& o, double v) {
            if (!std::isfinite(v) || v < 0.1 || v > 4.0)
                return TypeError("itemHoverScale must be between 0.1 and 4");
            As<VirtualizedView>(o)->SetItemHoverScale(static_cast<float>(v));
            return Status::Ok();
        }));
    virtualized.properties.push_back(NumberProperty(
        "overscan", "Data",
        [](const Object& o) { return static_cast<double>(As<VirtualizedView>(o)->Overscan()); },
        [](Object& o, double v) {
            As<VirtualizedView>(o)->SetOverscan(static_cast<std::size_t>(std::max(0.0, v)));
            return Status::Ok();
        }));
    add(std::move(virtualized));
    add({"ListView", "VirtualizedView", "UI/Data", [] { return std::make_unique<ListView>(); }});
    add({"GridView", "VirtualizedView", "UI/Data", [] { return std::make_unique<GridView>(); }});
    TypeInfo placed{"PlacedItemsView", "VirtualizedView", "UI/Data",
                    [] { return std::make_unique<PlacedItemsView>(); }};
    PropertyInfo choiceArea{"choiceArea",
                            "Choices",
                            VariantType::Rect,
                            PropertyFlags::Editable | PropertyFlags::Serializable,
                            Variant(Rect{}),
                            [](const Object& o) { return Variant(As<PlacedItemsView>(o)->ChoiceArea()); },
                            [](Object& o, const Variant& v) {
                                const auto* rect = v.TryGet<Rect>();
                                if (!rect || rect->w < 0 || rect->h < 0)
                                    return TypeError("choiceArea expects a Rect with a non-negative size");
                                As<PlacedItemsView>(o)->SetChoiceArea(*rect);
                                return Status::Ok();
                            }};
    choiceArea.editor.displayName = "Choice area";
    choiceArea.editor.description = "Rectangle of the middle choice bar, in this view's space.";
    placed.properties.push_back(std::move(choiceArea));
    placed.properties.push_back(NumberProperty(
        "choicePitch", "Choices",
        [](const Object& o) { return static_cast<double>(As<PlacedItemsView>(o)->ChoicePitch()); },
        [](Object& o, double v) {
            if (!std::isfinite(v)) return TypeError("choicePitch expects a finite number");
            As<PlacedItemsView>(o)->SetChoicePitch(static_cast<float>(v));
            return Status::Ok();
        }));
    placed.properties.push_back(StringProperty(
        "choiceRows", "Choices", [](const Object& o) { return As<PlacedItemsView>(o)->ChoiceRows(); },
        [](Object& o, std::string v) {
            if (!v.empty() && !ParseChoiceRows(v))
                return TypeError("choiceRows expects rows like \"2:-1,1;3:-1.5,0,1.5\"");
            As<PlacedItemsView>(o)->SetChoiceRows(std::move(v));
            return Status::Ok();
        }));
    add(std::move(placed));
}

}  // namespace px::ui::builtin_types
