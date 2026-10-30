// The built-in UI types: Node, Control (with everything every control shares:
// layout, display, transitions, sounds) and ComponentInstance.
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

void RegisterControlTypes(const AddType& add) {
    add({"Node", "", "Core", [] { return std::make_unique<scene::Node>(); }});
    TypeInfo control{"Control", "Node", "UI/Core", [] { return std::make_unique<Control>(); }};
    control.properties.push_back({"anchors", "Layout", VariantType::Rect,
                                  PropertyFlags::Editable | PropertyFlags::Serializable, Variant(Rect{}),
                                  [](const Object& o) { return Variant(As<Control>(o)->Anchors()); },
                                  [](Object& o, const Variant& v) {
                                      if (auto* p = v.TryGet<Rect>()) {
                                          As<Control>(o)->SetAnchors(*p);
                                          return Status::Ok();
                                      }
                                      return TypeError("anchors expects Rect");
                                  }});
    control.properties.push_back({"offsets", "Layout", VariantType::Rect,
                                  PropertyFlags::Editable | PropertyFlags::Serializable, Variant(Rect{}),
                                  [](const Object& o) { return Variant(As<Control>(o)->Offsets()); },
                                  [](Object& o, const Variant& v) {
                                      if (auto* p = v.TryGet<Rect>()) {
                                          As<Control>(o)->SetOffsets(*p);
                                          return Status::Ok();
                                      }
                                      return TypeError("offsets expects Rect");
                                  }});
    control.properties.push_back(BoolProperty(
        "enabled", "Interaction", [](const Object& o) { return As<Control>(o)->Enabled(); },
        [](Object& o, bool v) {
            As<Control>(o)->SetEnabled(v);
            return Status::Ok();
        }));
    // JSX exposes `visible` as a bool. Make the same property bindable at
    // Runtime, so authored modal surfaces can react to ViewModel state.
    control.properties.push_back(BoolProperty("visible", "Behavior", [](const Object& o) {
        return As<Control>(o)->GetVisibility() == Visibility::Visible;
    }, [](Object& o, bool v) {
        As<Control>(o)->SetVisibility(v ? Visibility::Visible : Visibility::Hidden);
        return Status::Ok();
    }));
    auto showTransition = NumberProperty("showTransitionSeconds", "Display", [](const Object& o) {
        return As<Control>(o)->ShowTransitionSeconds();
    }, [](Object& o, double v) {
        if (!std::isfinite(v) || v < 0.0 || v > 2.0)
            return TypeError("showTransitionSeconds must be between 0 and 2");
        As<Control>(o)->SetShowTransitionSeconds(static_cast<float>(v));
        return Status::Ok();
    });
    showTransition.editor.hasRange = true;
    showTransition.editor.minimum = 0;
    showTransition.editor.maximum = 2;
    showTransition.editor.step = 0.01;
    control.properties.push_back(std::move(showTransition));
    auto hideTransition = NumberProperty("hideTransitionSeconds", "Display", [](const Object& o) {
        return As<Control>(o)->HideTransitionSeconds();
    }, [](Object& o, double v) {
        if (!std::isfinite(v) || v < 0.0 || v > 2.0)
            return TypeError("hideTransitionSeconds must be between 0 and 2");
        As<Control>(o)->SetHideTransitionSeconds(static_cast<float>(v));
        return Status::Ok();
    });
    hideTransition.editor.hasRange = true;
    hideTransition.editor.minimum = 0;
    hideTransition.editor.maximum = 2;
    hideTransition.editor.step = 0.01;
    hideTransition.editor.description = "Keeps drawing the control while it fades out after it is hidden.";
    control.properties.push_back(std::move(hideTransition));
    for (const bool vertical : {true, false}) {
        for (const bool showing : {true, false}) {
            const std::string name = std::string(showing ? "show" : "hide") +
                                     (vertical ? "OffsetY" : "OffsetX");
            auto offset = NumberProperty(name, "Display",
                [showing, vertical](const Object& o) {
                    const auto* control = As<Control>(o);
                    return static_cast<double>(vertical
                        ? (showing ? control->ShowOffsetY() : control->HideOffsetY())
                        : (showing ? control->ShowOffsetX() : control->HideOffsetX()));
                }, [showing, vertical](Object& o, double v) {
                    if (!std::isfinite(v) || v < -2000.0 || v > 2000.0)
                        return TypeError("transition offsets must be between -2000 and 2000");
                    auto* control = As<Control>(o);
                    const float value = static_cast<float>(v);
                    if (vertical) {
                        if (showing)
                            control->SetShowOffsetY(value);
                        else
                            control->SetHideOffsetY(value);
                    } else {
                        if (showing)
                            control->SetShowOffsetX(value);
                        else
                            control->SetHideOffsetX(value);
                    }
                    return Status::Ok();
                });
            offset.editor.description = showing
                ? "Distance the control starts from its place while it appears."
                : "Distance the control travels while it disappears.";
            control.properties.push_back(std::move(offset));
        }
    }
    auto linearTransition = BoolProperty(
        "linearTransition", "Display", [](const Object& o) { return As<Control>(o)->LinearTransition(); },
        [](Object& o, bool v) {
            As<Control>(o)->SetLinearTransition(v);
            return Status::Ok();
        });
    linearTransition.editor.description = "Use linear instead of squared progress for show and hide transitions.";
    control.properties.push_back(std::move(linearTransition));
    for (const bool show : {true, false}) {
        const auto name = [](TransitionEase e) {
            switch (e) {
                case TransitionEase::Linear: return std::string("linear");
                case TransitionEase::Cubic: return std::string("cubic");
                case TransitionEase::Back: return std::string("back");
                default: return std::string("quad");
            }
        };
        auto ease = StringProperty(show ? "showTransitionEase" : "hideTransitionEase", "Display",
            [show, name](const Object& o) {
                const auto* c = As<Control>(o);
                return name(show ? c->ShowEase() : c->HideEase());
            },
            [show](Object& o, std::string v) {
                TransitionEase e;
                if (v == "quad") e = TransitionEase::Quad;
                else if (v == "linear") e = TransitionEase::Linear;
                else if (v == "cubic") e = TransitionEase::Cubic;
                else if (v == "back") e = TransitionEase::Back;
                else return TypeError("transition ease expects quad, linear, cubic or back");
                if (show)
                    As<Control>(o)->SetShowEase(e);
                else
                    As<Control>(o)->SetHideEase(e);
                return Status::Ok();
            });
        ease.editor.enumChoices = {"quad", "linear", "cubic", "back"};
        ease.editor.description = show
            ? "Curve of the show slide; back overshoots and settles."
            : "Curve of the hide slide; back pulls back before leaving.";
        control.properties.push_back(std::move(ease));
    }
    // Delay, wipe, scale, fade, stagger and hover: the rest of an authored
    // show/hide animation.
    const auto ranged = [](PropertyInfo info, double minimum, double maximum, double step,
                           std::string description) {
        info.editor.hasRange = true;
        info.editor.minimum = minimum;
        info.editor.maximum = maximum;
        info.editor.step = step;
        info.editor.description = std::move(description);
        return info;
    };
    control.properties.push_back(
        ranged(NumberProperty(
                   "showDelaySeconds", "Display",
                   [](const Object& o) { return static_cast<double>(As<Control>(o)->ShowDelaySeconds()); },
                   [](Object& o, double v) {
                       if (!std::isfinite(v) || v < 0.0 || v > 10.0)
                           return TypeError("showDelaySeconds must be between 0 and 10");
                       As<Control>(o)->SetShowDelaySeconds(static_cast<float>(v));
                       return Status::Ok();
                   }),
               0, 10, 0.01, "Seconds the control waits, unseen, before its show transition starts."));
    control.properties.push_back(ranged(
        NumberProperty(
            "staggerSeconds", "Display",
            [](const Object& o) { return static_cast<double>(As<Control>(o)->StaggerSeconds()); },
            [](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.0 || v > 2.0)
                    return TypeError("staggerSeconds must be between 0 and 2");
                As<Control>(o)->SetStaggerSeconds(static_cast<float>(v));
                return Status::Ok();
            }),
        0, 2, 0.01,
        "Each visible child (list or grid item) starts its show transition this much after the previous one."));
    control.properties.push_back(
        ranged(NumberProperty(
                   "hoverScale", "Display",
                   [](const Object& o) { return static_cast<double>(As<Control>(o)->HoverScale()); },
                   [](Object& o, double v) {
                       if (!std::isfinite(v) || v < 0.1 || v > 4.0)
                           return TypeError("hoverScale must be between 0.1 and 4");
                       As<Control>(o)->SetHoverScale(static_cast<float>(v));
                       return Status::Ok();
                   }),
               0.1, 4, 0.01, "Scale the control eases to while the pointer is over it; 1 is none."));
    control.properties.push_back(ranged(
        NumberProperty(
            "hoverTransitionSeconds", "Display",
            [](const Object& o) { return static_cast<double>(As<Control>(o)->HoverTransitionSeconds()); },
            [](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.0 || v > 2.0)
                    return TypeError("hoverTransitionSeconds must be between 0 and 2");
                As<Control>(o)->SetHoverTransitionSeconds(static_cast<float>(v));
                return Status::Ok();
            }),
        0, 2, 0.01, "Seconds the hover scale takes to settle."));
    for (const bool show : {true, false}) {
        auto wipe = StringProperty(show ? "showWipe" : "hideWipe", "Display",
            [show](const Object& o) {
                const auto* c = As<Control>(o);
                return std::string(TransitionWipeName(show ? c->ShowWipe() : c->HideWipe()));
            },
            [show](Object& o, std::string v) {
                const auto wipe = ParseTransitionWipe(v);
                if (!wipe) return TypeError("wipe expects none, left, right, up or down");
                if (show)
                    As<Control>(o)->SetShowWipe(*wipe);
                else
                    As<Control>(o)->SetHideWipe(*wipe);
                return Status::Ok();
            });
        wipe.editor.enumChoices = {"none", "left", "right", "up", "down"};
        wipe.editor.description = show
            ? "Reveals the control from this edge as it appears (left: left to right)."
            : "Takes the control away towards this edge as it disappears.";
        control.properties.push_back(std::move(wipe));
        control.properties.push_back(ranged(NumberProperty(show ? "showScale" : "hideScale", "Display",
            [show](const Object& o) {
                const auto* c = As<Control>(o);
                return static_cast<double>(show ? c->ShowScale() : c->HideScale());
            },
            [show](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.0 || v > 10.0) return TypeError("transition scale must be between 0 and 10");
                if (show) As<Control>(o)->SetShowScale(static_cast<float>(v));
                else As<Control>(o)->SetHideScale(static_cast<float>(v));
                return Status::Ok();
            }), 0, 10, 0.01, show ? "Scale the control grows from as it appears; 1 is none."
                                  : "Scale the control ends at as it disappears; 1 is none."));
        auto fade = BoolProperty(
            show ? "showFade" : "hideFade", "Display",
            [show](const Object& o) {
                const auto* c = As<Control>(o);
                return show ? c->ShowFade() : c->HideFade();
            },
            [show](Object& o, bool v) {
                if (show)
                    As<Control>(o)->SetShowFade(v);
                else
                    As<Control>(o)->SetHideFade(v);
                return Status::Ok();
            });
        fade.editor.description = "Whether the transition fades the opacity (on by default).";
        control.properties.push_back(std::move(fade));
    }
    auto visibilityProperty = StringProperty(
        "visibility", "Behavior",
        [](const Object& o) {
            switch (As<Control>(o)->GetVisibility()) {
                case Visibility::Visible:
                    return std::string("Visible");
                case Visibility::Hidden:
                    return std::string("Hidden");
                default:
                    return std::string("Collapsed");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Visible")
                As<Control>(o)->SetVisibility(Visibility::Visible);
            else if (v == "Hidden")
                As<Control>(o)->SetVisibility(Visibility::Hidden);
            else if (v == "Collapsed")
                As<Control>(o)->SetVisibility(Visibility::Collapsed);
            else
                return TypeError("visibility expects Visible, Hidden, or Collapsed");
            return Status::Ok();
        });
    visibilityProperty.editor.displayName = "Visibility";
    visibilityProperty.editor.enumChoices = {"Visible", "Hidden", "Collapsed"};
    visibilityProperty.editor.description = "Hidden keeps layout space; Collapsed removes it from layout.";
    control.properties.push_back(std::move(visibilityProperty));
    control.properties.push_back(Vec2Property(
        "minimumSize", "Layout", [](const Object& o) { return As<Control>(o)->CustomMinimumSize(); },
        [](Object& o, Vec2 v) {
            As<Control>(o)->SetCustomMinimumSize(v);
            return Status::Ok();
        }));
    control.properties.push_back(Vec2Property(
        "maximumSize", "Layout", [](const Object& o) { return As<Control>(o)->MaximumSize(); },
        [](Object& o, Vec2 v) {
            As<Control>(o)->SetMaximumSize(v);
            return Status::Ok();
        }));
    control.properties.push_back(NumberProperty(
        "stretchRatio", "Layout", [](const Object& o) { return As<Control>(o)->StretchRatio(); },
        [](Object& o, double v) {
            As<Control>(o)->SetStretchRatio(static_cast<float>(v));
            return Status::Ok();
        }));
    auto horizontalFlags = StringProperty(
        "horizontalSizeFlags", "Layout",
        [](const Object& o) { return SizeFlagName(As<Control>(o)->HorizontalSizeFlags()); },
        [](Object& o, std::string value) {
            SizeFlag parsed{};
            if (!ParseSizeFlag(value, parsed)) return TypeError("horizontalSizeFlags has an unknown value");
            auto* controlObject = As<Control>(o);
            controlObject->SetSizeFlags(parsed, controlObject->VerticalSizeFlags());
            return Status::Ok();
        });
    horizontalFlags.editor.displayName = "水平尺寸旗標";
    horizontalFlags.editor.enumChoices = {"ShrinkBegin", "Fill", "ExpandFill", "ShrinkCenter", "ShrinkEnd"};
    horizontalFlags.editor.description = "決定此元件在受管理容器中的水平配置方式。";
    control.properties.push_back(std::move(horizontalFlags));
    auto verticalFlags = StringProperty(
        "verticalSizeFlags", "Layout",
        [](const Object& o) { return SizeFlagName(As<Control>(o)->VerticalSizeFlags()); },
        [](Object& o, std::string value) {
            SizeFlag parsed{};
            if (!ParseSizeFlag(value, parsed)) return TypeError("verticalSizeFlags has an unknown value");
            auto* controlObject = As<Control>(o);
            controlObject->SetSizeFlags(controlObject->HorizontalSizeFlags(), parsed);
            return Status::Ok();
        });
    verticalFlags.editor.displayName = "垂直尺寸旗標";
    verticalFlags.editor.enumChoices = {"ShrinkBegin", "Fill", "ExpandFill", "ShrinkCenter", "ShrinkEnd"};
    verticalFlags.editor.description = "決定此元件在受管理容器中的垂直配置方式。";
    control.properties.push_back(std::move(verticalFlags));
    auto mouseFilter = StringProperty(
        "mouseFilter", "Interaction",
        [](const Object& o) {
            switch (As<Control>(o)->GetMouseFilter()) {
                case MouseFilter::Stop:
                    return std::string("Stop");
                case MouseFilter::Pass:
                    return std::string("Pass");
                default:
                    return std::string("Ignore");
            }
        },
        [](Object& o, std::string value) {
            if (value == "Stop")
                As<Control>(o)->SetMouseFilter(MouseFilter::Stop);
            else if (value == "Pass")
                As<Control>(o)->SetMouseFilter(MouseFilter::Pass);
            else if (value == "Ignore")
                As<Control>(o)->SetMouseFilter(MouseFilter::Ignore);
            else
                return TypeError("mouseFilter expects Stop, Pass, or Ignore");
            return Status::Ok();
        });
    mouseFilter.editor.displayName = "滑鼠過濾";
    mouseFilter.editor.enumChoices = {"Stop", "Pass", "Ignore"};
    mouseFilter.editor.description = "控制滑鼠事件是否停止、向父層傳遞，或完全忽略此元件。";
    control.properties.push_back(std::move(mouseFilter));
    control.properties.push_back(BoolProperty(
        "modalCapture", "Interaction", [](const Object& o) { return As<Control>(o)->ModalCapture(); },
        [](Object& o, bool value) {
            As<Control>(o)->SetModalCapture(value);
            return Status::Ok();
        }));
    auto focusMode = StringProperty(
        "focusMode", "Interaction",
        [](const Object& o) {
            switch (As<Control>(o)->GetFocusMode()) {
                case FocusMode::None:
                    return std::string("None");
                case FocusMode::Click:
                    return std::string("Click");
                default:
                    return std::string("All");
            }
        },
        [](Object& o, std::string value) {
            if (value == "None")
                As<Control>(o)->SetFocusMode(FocusMode::None);
            else if (value == "Click")
                As<Control>(o)->SetFocusMode(FocusMode::Click);
            else if (value == "All")
                As<Control>(o)->SetFocusMode(FocusMode::All);
            else
                return TypeError("focusMode expects None, Click, or All");
            return Status::Ok();
        });
    focusMode.editor.displayName = "焦點模式";
    focusMode.editor.enumChoices = {"None", "Click", "All"};
    focusMode.editor.description = "控制滑鼠點擊與 Tab 導覽是否能讓此元件取得鍵盤焦點。";
    control.properties.push_back(std::move(focusMode));
    control.properties.push_back(StringProperty(
        "tooltip", "Interaction", [](const Object& o) { return As<Control>(o)->Tooltip(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetTooltip(std::move(v));
            return Status::Ok();
        }));
    control.properties.push_back(StringProperty(
        "hoverSoundPath", "Audio", [](const Object& o) { return As<Control>(o)->HoverSoundPath(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetHoverSoundPath(std::move(v));
            return Status::Ok();
        }));
    control.properties.push_back(StringProperty(
        "activateSoundPath", "Audio", [](const Object& o) { return As<Control>(o)->ActivateSoundPath(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetActivateSoundPath(std::move(v));
            return Status::Ok();
        }));
    // A sound as the control appears (show) or starts to hide.
    for (const bool show : {true, false}) {
        const std::string prefix = show ? "showSound" : "hideSound";
        const auto sound = [show](Object& o) -> Control::Sound& {
            return show ? As<Control>(o)->EditShowSound() : As<Control>(o)->EditHideSound();
        };
        const auto read = [show](const Object& o) -> const Control::Sound& {
            return show ? As<Control>(o)->ShowSound() : As<Control>(o)->HideSound();
        };
        auto path = StringProperty(
            prefix + "Path", "Audio", [read](const Object& o) { return read(o).path; },
            [sound](Object& o, std::string v) {
                sound(o).path = std::move(v);
                return Status::Ok();
            });
        path.editor.description = show
            ? "Sound played as the control appears: when its show transition starts, after its delay and any stagger."
            : "Sound played as the control starts to hide.";
        control.properties.push_back(std::move(path));
        control.properties.push_back({prefix + "Variants", "Audio", VariantType::Array,
            PropertyFlags::Editable | PropertyFlags::Serializable, Variant(VariantArray{}),
            [read](const Object& o) {
                VariantArray values;
                for (const auto& variant : read(o).variants) values.emplace_back(variant);
                return Variant(std::move(values));
            },
            [sound, prefix](Object& o, const Variant& v) {
                const auto* array = v.AsArray();
                if (!array) return TypeError(prefix + "Variants expects Array");
                std::vector<std::string> values;
                for (const auto& item : *array) {
                    const auto* text = item.TryGet<std::string>();
                    if (!text || text->empty()) return TypeError(prefix + "Variants entries must be non-empty String");
                    values.push_back(*text);
                }
                sound(o).variants = std::move(values);
                return Status::Ok();
            }});
        auto volume = NumberProperty(
            prefix + "Volume", "Audio",
            [read](const Object& o) { return static_cast<double>(read(o).volume); },
            [sound, prefix](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.0 || v > 1.0)
                    return TypeError(prefix + "Volume must be between 0 and 1");
                sound(o).volume = static_cast<float>(v);
                return Status::Ok();
            });
        volume.editor.hasRange = true;
        volume.editor.minimum = 0;
        volume.editor.maximum = 1;
        volume.editor.step = 0.05;
        volume.editor.description = "Volume of the sound before the player's SE volume (1 is full).";
        control.properties.push_back(std::move(volume));
    }
    {
        auto delay = NumberProperty(
            "showSoundDelaySeconds", "Audio",
            [](const Object& o) { return static_cast<double>(As<Control>(o)->ShowSound().delaySeconds); },
            [](Object& o, double v) {
                if (!std::isfinite(v) || v < 0.0 || v > 10.0)
                    return TypeError("showSoundDelaySeconds must be between 0 and 10");
                As<Control>(o)->EditShowSound().delaySeconds = static_cast<float>(v);
                return Status::Ok();
            });
        delay.editor.hasRange = true;
        delay.editor.minimum = 0;
        delay.editor.maximum = 10;
        delay.editor.step = 0.05;
        delay.editor.description =
            "Seconds the show sound waits after the control begins to show; on a screen's root, after the screen opens.";
        control.properties.push_back(std::move(delay));
    }
    control.properties.push_back(StringProperty(
        "accessibilityLabel", "Accessibility",
        [](const Object& o) { return As<Control>(o)->AccessibilityLabel(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetAccessibilityLabel(std::move(v));
            return Status::Ok();
        }));
    control.properties.push_back(StringProperty(
        "accessibilityRole", "Accessibility",
        [](const Object& o) { return As<Control>(o)->AccessibilityRole(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetAccessibilityRole(std::move(v));
            return Status::Ok();
        }));
    control.properties.push_back(StringProperty(
        "accessibilityDescription", "Accessibility",
        [](const Object& o) { return As<Control>(o)->AccessibilityDescription(); },
        [](Object& o, std::string v) {
            As<Control>(o)->SetAccessibilityDescription(std::move(v));
            return Status::Ok();
        }));
    control.properties.push_back(IntegerProperty(
        "accessibilityFocusOrder", "Accessibility",
        [](const Object& o) { return static_cast<std::int64_t>(As<Control>(o)->AccessibilityFocusOrder()); },
        [](Object& o, std::int64_t v) {
            if (v < -1000000 || v > 1000000) return TypeError("accessibilityFocusOrder is out of range");
            As<Control>(o)->SetAccessibilityFocusOrder(static_cast<std::int32_t>(v));
            return Status::Ok();
        }));
    control.properties.push_back(Vec2Property(
        "pivot", "Transform", [](const Object& o) { return As<Control>(o)->Pivot(); },
        [](Object& o, Vec2 v) {
            As<Control>(o)->SetPivot(v);
            return Status::Ok();
        }));
    control.properties.push_back(Vec2Property(
        "scale", "Transform", [](const Object& o) { return As<Control>(o)->Scale(); },
        [](Object& o, Vec2 v) {
            As<Control>(o)->SetScale(v);
            return Status::Ok();
        }));
    control.properties.push_back(Vec2Property(
        "translation", "Transform", [](const Object& o) { return As<Control>(o)->Translation(); },
        [](Object& o, Vec2 v) {
            As<Control>(o)->SetTranslation(v);
            return Status::Ok();
        }));
    auto rotation = NumberProperty(
        "rotation", "Transform", [](const Object& o) { return As<Control>(o)->Rotation(); },
        [](Object& o, double v) {
            As<Control>(o)->SetRotation(static_cast<float>(v));
            return Status::Ok();
        });
    rotation.editor.displayName = "旋轉";
    rotation.editor.description = "以度數表示，繞 pivot 旋轉。";
    rotation.editor.hasRange = true;
    rotation.editor.minimum = -360.0;
    rotation.editor.maximum = 360.0;
    rotation.editor.step = 0.1;
    control.properties.push_back(std::move(rotation));
    auto controlOpacity = NumberProperty(
        "opacity", "Display", [](const Object& o) { return As<Control>(o)->Opacity(); },
        [](Object& o, double v) {
            As<Control>(o)->SetOpacity(static_cast<float>(v));
            return Status::Ok();
        });
    controlOpacity.editor.displayName = "不透明度";
    controlOpacity.editor.hasRange = true;
    controlOpacity.editor.minimum = 0.0;
    controlOpacity.editor.maximum = 1.0;
    controlOpacity.editor.step = 0.01;
    controlOpacity.editor.tokenBindable = true;
    control.properties.push_back(std::move(controlOpacity));
    auto modulate = ColorProperty(
        "modulate", "Display", [](const Object& o) { return As<Control>(o)->Modulate(); },
        [](Object& o, Color v) {
            As<Control>(o)->SetModulate(v);
            return Status::Ok();
        });
    modulate.editor.displayName = "調變色";
    modulate.editor.description = "與元件及其子元件的最終顏色相乘。";
    modulate.editor.tokenBindable = true;
    control.properties.push_back(std::move(modulate));
    PropertyInfo styleToken{"styleToken",
                            "Theme",
                            VariantType::TokenRef,
                            PropertyFlags::Editable | PropertyFlags::Serializable,
                            Variant(TokenRefValue{}),
                            [](const Object& o) { return Variant(As<Control>(o)->StyleToken()); },
                            [](Object& o, const Variant& value) {
                                const auto* token = value.TryGet<TokenRefValue>();
                                if (!token || token->name.empty())
                                    return TypeError("styleToken expects a non-empty TokenRef");
                                As<Control>(o)->SetStyleToken(*token);
                                return Status::Ok();
                            }};
    styleToken.editor.displayName = "Style token";
    styleToken.editor.description = "Stable theme token identity used by this control.";
    control.properties.push_back(std::move(styleToken));
    auto clipping = BoolProperty(
        "clipContent", "Display", [](const Object& o) { return As<Control>(o)->ClipContent(); },
        [](Object& o, bool v) {
            As<Control>(o)->SetClipContent(v);
            return Status::Ok();
        });
    clipping.editor.displayName = "裁切內容";
    clipping.editor.description = "將子元件繪製結果限制在此元件的邊界內。";
    control.properties.push_back(std::move(clipping));
    control.signals.push_back({"pointerEntered", "滑鼠進入", "Pointer entered this Control.", {}});
    control.signals.push_back({"pointerExited", "滑鼠離開", "Pointer exited this Control.", {}});
    control.signals.push_back({"pointerDown", "按下", "Primary pointer was pressed.", {{"position", VariantType::Vec2}}});
    control.signals.push_back({"pointerUp", "放開", "Primary pointer was released.", {{"position", VariantType::Vec2}}});
    control.signals.push_back({"clicked", "點擊", "Primary pointer clicked this Control.", {{"position", VariantType::Vec2}}});
    control.signals.push_back({"scrolled", "捲動", "Pointer wheel changed over this Control.", {{"value", VariantType::Number}}});
    control.signals.push_back({"focusEntered", "取得焦點", "Keyboard focus entered this Control.", {}});
    control.signals.push_back({"focusExited", "失去焦點", "Keyboard focus exited this Control.", {}});
    // Emitted on a scene's root Control by its animation state machine.
    control.signals.push_back({"animationStateEntered", "動畫狀態進入",
                               "The scene's animation state machine entered a state.",
                               {{"state", VariantType::String}}});
    control.signals.push_back({"animationStateFinished", "動畫狀態結束",
                               "The clip of the scene's current animation state reached its end.",
                               {{"state", VariantType::String}}});
    add(std::move(control));

    // ComponentInstance is expanded before runtime control construction.  It
    // is still registered as an editor-visible typed record so palettes and
    // property registries never need a hard-coded pseudo type.
    TypeInfo componentInstance{"ComponentInstance", "Control", "UI/Custom",
                               [] { return std::make_unique<Control>(); }};
    componentInstance.properties.push_back({
        "component", "Data", VariantType::ResourceRef,
        PropertyFlags::Editable | PropertyFlags::Serializable, Variant(ResourceRefValue{})});
    componentInstance.properties.push_back({
        "overrides", "Data", VariantType::Object,
        PropertyFlags::Editable | PropertyFlags::Serializable, Variant(VariantObject{})});
    componentInstance.properties.push_back({
        "componentProperties", "Data", VariantType::Object,
        PropertyFlags::Editable | PropertyFlags::Serializable, Variant(VariantObject{})});
    componentInstance.properties.push_back({
        "componentEvents", "Events", VariantType::Object,
        PropertyFlags::Editable | PropertyFlags::Serializable, Variant(VariantObject{})});
    add(std::move(componentInstance));
}

}  // namespace px::ui::builtin_types
