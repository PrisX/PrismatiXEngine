#include "Engine/UI/Control.h"

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Core/TypeRegistry.h"
#include "Engine/UI/Theme.h"

#include <algorithm>
#include <cmath>

namespace px::ui {

StyleStateSet Control::ActiveStyleStates() const {
    StyleStateSet states;
    states.Set(StyleState::Checked, m_visualChecked);
    states.Set(StyleState::Selected, m_visualSelected);
    states.Set(StyleState::Focused, m_focused);
    states.Set(StyleState::Hover, m_hovered);
    states.Set(StyleState::Pressed, m_pressed);
    states.Set(StyleState::Disabled, !m_enabled);
    return states;
}
namespace {
float ClampAxis(float value, float minimum, float maximum) {
    return std::max(minimum, std::min(value, maximum));
}
}

const char* ChildLayoutPolicyName(ChildLayoutPolicy policy) {
    switch (policy) {
        case ChildLayoutPolicy::Free: return "自由佈局";
        case ChildLayoutPolicy::LinearX: return "水平排序";
        case ChildLayoutPolicy::LinearY: return "垂直排序";
        case ChildLayoutPolicy::Grid: return "網格排序";
        case ChildLayoutPolicy::Flow: return "流動排序";
        case ChildLayoutPolicy::SingleSlot: return "單一插槽";
        case ChildLayoutPolicy::Pages: return "頁面排序";
        case ChildLayoutPolicy::RuntimeManaged: return "執行期管理";
    }
    return "未知";
}

Rect ControlLayoutMath::ResolveChildRect(Rect parent, Rect anchors, Rect offsets,
                                         Vec2 desired) {
    const float left = parent.x + parent.w * anchors.x + offsets.x;
    const float top = parent.y + parent.h * anchors.y + offsets.y;
    const float right = parent.x + parent.w * anchors.w + offsets.w;
    const float bottom = parent.y + parent.h * anchors.h + offsets.h;
    const float width = anchors.w != anchors.x ? right - left : std::max(desired.x, offsets.w);
    const float height = anchors.h != anchors.y ? bottom - top : std::max(desired.y, offsets.h);
    return {left, top, std::max(0.0f, width), std::max(0.0f, height)};
}

Rect ControlLayoutMath::OffsetsForRect(Rect parent, Rect anchors, Rect child) {
    Rect offsets;
    offsets.x = child.x - (parent.x + parent.w * anchors.x);
    offsets.y = child.y - (parent.y + parent.h * anchors.y);
    offsets.w = anchors.w != anchors.x
                    ? child.x + child.w - (parent.x + parent.w * anchors.w)
                    : child.w;
    offsets.h = anchors.h != anchors.y
                    ? child.y + child.h - (parent.y + parent.h * anchors.h)
                    : child.h;
    return offsets;
}
void Control::SetAnchors(Rect value) { m_anchors = value; InvalidateLayout(); }
void Control::SetOffsets(Rect value) { m_offsets = value; InvalidateLayout(); }
void Control::SetCustomMinimumSize(Vec2 value) { m_customMinimum = value; InvalidateLayout(); }
void Control::SetMaximumSize(Vec2 value) { m_maximum = value; InvalidateLayout(); }
void Control::SetSizeFlags(SizeFlag h, SizeFlag v) { m_horizontalFlags = h; m_verticalFlags = v; InvalidateLayout(); }
void Control::SetStretchRatio(float value) { m_stretchRatio = std::max(0.001f, value); InvalidateLayout(); }
void Control::SetVisibility(Visibility value) {
    const bool wasVisible = m_visibility == Visibility::Visible;
    if (!wasVisible && value == Visibility::Visible) {
        m_showElapsed = 0.0f;
        m_hiding = false;
        m_showSignalPending = true;
        m_showSoundWait = -1.0f;
        m_visibleSeconds = 0.0f;
        m_hideSignalPending = false;
    } else if (value != Visibility::Visible) {
        m_showElapsed = ShowTotalSeconds();
        m_showSignalPending = false;
        // Only a control that was on screen has something to take away.
        if (wasVisible && m_presented) m_hideSignalPending = true;
        // A control that never reached the screen has nothing to fade out; a
        // screen rebuilt under a hidden binding must not flash its hidden parts.
        m_hiding = wasVisible && m_presented && m_hideTransitionSeconds > 0.0f;
        m_hideElapsed = 0.0f;
    }
    m_visibility = value;
    InvalidateLayout();
}

AccessibilitySemantics Control::DescribeAccessibility() const {
    AccessibilitySemantics semantics{
        .id = Id(),
        .role = m_accessibilityRole,
        .label = m_accessibilityLabel,
        .description = m_accessibilityDescription,
        .bounds = m_layoutRect,
        .focusOrder = m_accessibilityFocusOrder,
        .focusable = m_focusMode != FocusMode::None,
        .hidden = !IsVisibleInTree(),
    };

    const std::string type(TypeName());
    if (semantics.role.empty()) {
        if (type == "Button" || type == "IconButton") semantics.role = "button";
        else if (type == "CheckBox") semantics.role = "checkbox";
        else if (type == "RadioButton") semantics.role = "radio";
        else if (type == "Slider" || type == "ScrollBar" || type == "SpinBox") semantics.role = "slider";
        else if (type == "OptionButton") semantics.role = "combobox";
        else if (type == "LineEdit" || type == "TextEdit") semantics.role = "textbox";
        else if (type == "Label" || type == "RichTextLabel") semantics.role = "text";
        else if (type == "TextureRect" || type == "VideoRect") semantics.role = "image";
        else if (type == "ProgressBar") semantics.role = "progressbar";
        else if (type == "ListView" || type == "GridView") semantics.role = "list";
        else semantics.role = Children().empty() ? "presentation" : "group";
    }

    const auto propertyText = [this, &type](const std::string_view name) -> std::string {
        const auto* property = TypeRegistry::Global().FindProperty(type, std::string(name));
        if (!property || !property->get) return {};
        const Variant value = property->get(*this);
        if (const auto* text = value.TryGet<std::string>()) return *text;
        if (const auto* number = value.TryGet<double>()) return std::to_string(*number);
        if (const auto* integer = value.TryGet<std::int64_t>()) return std::to_string(*integer);
        if (const auto* boolean = value.TryGet<bool>()) return *boolean ? "true" : "false";
        return {};
    };
    const auto propertyNumber = [this, &type](const std::string_view name)
        -> std::optional<double> {
        const auto* property =
            TypeRegistry::Global().FindProperty(type, std::string(name));
        if (!property || !property->get) return std::nullopt;
        const Variant value = property->get(*this);
        if (const auto* number = value.TryGet<double>()) return *number;
        if (const auto* integer = value.TryGet<std::int64_t>())
            return static_cast<double>(*integer);
        return std::nullopt;
    };
    if (semantics.label.empty()) semantics.label = propertyText("text");
    if (semantics.label.empty() && semantics.role != "presentation" && semantics.role != "group")
        semantics.label = Name();
    if (semantics.value.empty()) {
        semantics.value = propertyText("value");
        if (semantics.value.empty() && semantics.role == "textbox") semantics.value = propertyText("text");
        if (semantics.value.empty() && semantics.role == "combobox") semantics.value = propertyText("selected");
    }
    if (!m_enabled) semantics.states.emplace_back("disabled");
    if (m_focused) semantics.states.emplace_back("focused");
    if (const std::string checked = propertyText("checked"); !checked.empty())
        semantics.states.emplace_back(checked == "true" ? "checked" : "unchecked");
    if (semantics.role == "button" || semantics.role == "checkbox" ||
        semantics.role == "radio" || semantics.role == "combobox")
        semantics.actions.emplace_back("activate");
    if (semantics.role == "slider") {
        const auto minimum = propertyNumber("minimum");
        const auto maximum = propertyNumber("maximum");
        const auto step = propertyNumber("step");
        if (minimum && maximum) {
            semantics.minimum = *minimum;
            semantics.maximum = *maximum;
            semantics.step = step.value_or(0.0);
            semantics.hasRange = true;
        }
        semantics.actions.emplace_back("setValue");
        semantics.actions.emplace_back("increment");
        semantics.actions.emplace_back("decrement");
    }
    if (semantics.role == "textbox") {
        semantics.readOnly = propertyText("readOnly") == "true";
        semantics.actions.emplace_back("setValue");
        if (type == "LineEdit") semantics.actions.emplace_back("submit");
    }
    if (semantics.role == "text" || semantics.role == "heading" ||
        semantics.role == "log" || semantics.role == "textbox") {
        const std::string content = propertyText("text");
        const int wrap = propertyText("wrap") == "true"
                             ? std::max(1, static_cast<int>(m_layoutRect.w))
                             : 0;
        text::TextLayout layout = MeasureTextLayout(content, 0, wrap)
                                      .value_or(text::TextLayout(
                                          content, "und", {}, {}));
        semantics.text = AccessibilityTextSemantics{
            .layout = std::move(layout),
            .editable = semantics.role == "textbox" && !semantics.readOnly,
            .multiline = type == "TextEdit",
        };
    }
    return semantics;
}

bool Control::PerformAccessibilityAction(const std::string_view action,
                                         const std::string_view) {
    if (!Enabled() || !IsVisibleInTree() || action != "activate") return false;
    UIEvent event;
    event.type = UIEventType::Activate;
    HandleEvent(event);
    return event.handled;
}

bool Control::IsVisibleInTree() const {
    if (m_visibility != Visibility::Visible) return false;
    for (auto* p = Parent(); p; p = p->Parent()) {
        if (const auto* control = dynamic_cast<const Control*>(p);
            control && control->GetVisibility() != Visibility::Visible) return false;
    }
    return true;
}

Vec2 Control::Measure(Vec2 available) {
    if (m_visibility == Visibility::Collapsed) return m_desiredSize = {};
    const Vec2 measured = MeasureOverride(available);
    m_desiredSize = {
        ClampAxis(measured.x, m_customMinimum.x, m_maximum.x),
        ClampAxis(measured.y, m_customMinimum.y, m_maximum.y)
    };
    return m_desiredSize;
}

void Control::Arrange(Rect finalRect) {
    m_layoutRect = finalRect;
    m_layoutDirty = false;
    ArrangeOverride(finalRect);
}

void Control::InvalidateLayout() {
    if (m_layoutDirty) return;
    m_layoutDirty = true;
    if (auto* parent = dynamic_cast<Control*>(Parent())) parent->InvalidateLayout();
}

bool Control::HitTest(Vec2 point) const {
    if(!IsVisibleInTree()||!m_enabled||m_mouseFilter==MouseFilter::Ignore)return false;
    std::vector<const Control*> chain;
    for (const Control* control = this; control; control = dynamic_cast<const Control*>(control->Parent()))
        chain.push_back(control);
    std::reverse(chain.begin(), chain.end());
    for (const auto* control : chain) {
        const float sx = std::abs(control->m_scale.x) < .0001f ? .0001f : control->m_scale.x,
                    sy = std::abs(control->m_scale.y) < .0001f ? .0001f : control->m_scale.y;
        const Vec2 pivot{control->m_layoutRect.x + control->m_pivot.x * control->m_layoutRect.w,
                         control->m_layoutRect.y + control->m_pivot.y * control->m_layoutRect.h};
        const Vec2 transformedPivot{pivot.x + control->m_translation.x, pivot.y + control->m_translation.y};
        const float radians = -control->m_rotation * 3.14159265358979323846f / 180.0f, cs = std::cos(radians),
                    sn = std::sin(radians);
        const float x = point.x - transformedPivot.x, y = point.y - transformedPivot.y;
        point = {pivot.x + (cs * x - sn * y) / sx, pivot.y + (sn * x + cs * y) / sy};
    }
    return m_layoutRect.Contains(point.x,point.y);
}

void Control::HandleEvent(UIEvent&) {}

Control::SignalConnection Control::ConnectSignal(std::string signal, SignalHandler handler) {
    if (signal.empty() || !handler) return 0;
    const SignalConnection connection = m_nextSignalConnection++;
    m_signalHandlers[std::move(signal)].push_back({connection, std::move(handler)});
    return connection;
}

bool Control::DisconnectSignal(const std::string_view signal, const SignalConnection connection) {
    const auto found = m_signalHandlers.find(std::string(signal));
    if (found == m_signalHandlers.end()) return false;
    auto& handlers = found->second;
    const auto before = handlers.size();
    std::erase_if(handlers, [connection](const SignalSlot& slot) { return slot.id == connection; });
    const bool removed = handlers.size() != before;
    if (handlers.empty()) m_signalHandlers.erase(found);
    return removed;
}

bool Control::HasSignalHandlers(const std::string_view signal) const {
    const auto found = m_signalHandlers.find(std::string(signal));
    return found != m_signalHandlers.end() && !found->second.empty();
}

void Control::EmitSignal(const std::string_view signal, const SignalArguments& arguments) {
    const auto found = m_signalHandlers.find(std::string(signal));
    if (found == m_signalHandlers.end()) return;
    // Handlers are copied so callbacks may safely connect/disconnect signals.
    const auto handlers = found->second;
    for (const auto& slot : handlers) if (slot.handler) slot.handler(arguments);
}

void Control::EmitInputSignal(const UIEvent& event) {
    SignalArguments arguments;
    switch (event.type) {
        case UIEventType::PointerEnter: EmitSignal("pointerEntered"); return;
        case UIEventType::PointerExit: EmitSignal("pointerExited"); return;
        case UIEventType::FocusGained: EmitSignal("focusEntered"); return;
        case UIEventType::FocusLost: EmitSignal("focusExited"); return;
        case UIEventType::PointerDown:
            arguments["position"] = event.position; EmitSignal("pointerDown", arguments); return;
        case UIEventType::PointerUp:
            arguments["position"] = event.position; EmitSignal("pointerUp", arguments); return;
        case UIEventType::Click:
            arguments["position"] = event.position; EmitSignal("clicked", arguments); return;
        case UIEventType::Scroll:
            arguments["value"] = static_cast<double>(event.wheel); EmitSignal("scrolled", arguments); return;
        default: return;
    }
}

const char* TransitionWipeName(const TransitionWipe wipe) {
    switch (wipe) {
        case TransitionWipe::Left: return "left";
        case TransitionWipe::Right: return "right";
        case TransitionWipe::Up: return "up";
        case TransitionWipe::Down: return "down";
        default: return "none";
    }
}

std::optional<TransitionWipe> ParseTransitionWipe(const std::string_view value) {
    if (value == "none") return TransitionWipe::None;
    if (value == "left") return TransitionWipe::Left;
    if (value == "right") return TransitionWipe::Right;
    if (value == "up") return TransitionWipe::Up;
    if (value == "down") return TransitionWipe::Down;
    return std::nullopt;
}

const char* TransitionEaseName(const TransitionEase ease) {
    switch (ease) {
        case TransitionEase::Linear: return "linear";
        case TransitionEase::Cubic: return "cubic";
        case TransitionEase::Back: return "back";
        default: return "quad";
    }
}

std::optional<TransitionEase> ParseTransitionEase(const std::string_view value) {
    if (value == "quad") return TransitionEase::Quad;
    if (value == "linear") return TransitionEase::Linear;
    if (value == "cubic") return TransitionEase::Cubic;
    if (value == "back") return TransitionEase::Back;
    return std::nullopt;
}

void Control::ApplyShowTransition(const ShowTransitionSpec& spec) {
    SetShowTransitionSeconds(spec.seconds);
    SetShowDelaySeconds(spec.delaySeconds);
    SetShowOffsetX(spec.offsetX);
    SetShowOffsetY(spec.offsetY);
    m_showEase = spec.ease;
    m_showWipe = spec.wipe;
    SetShowScale(spec.scale);
    m_showFade = spec.fade;
}

void Control::RestartShowTransition() {
    m_showElapsed = 0.0f;
    m_hiding = false;
    m_showSignalPending = true;
    m_showSoundWait = -1.0f;
    m_visibleSeconds = 0.0f;
}

void Control::FinishShowTransition() {
    m_showElapsed = ShowTotalSeconds();
    // Shown at once (an item scrolled into view): it does not announce itself.
    m_showSignalPending = false;
}

bool Control::ShowStartedInTree() const {
    for (const Control* control = this; control;
         control = dynamic_cast<const Control*>(control->Parent())) {
        if (control->m_visibility != Visibility::Visible) return false;
        if (control->m_showElapsed < control->m_showDelaySeconds + control->m_staggerDelaySeconds)
            return false;
    }
    return true;
}

void Control::Update(float deltaSeconds) {
    const bool advance = std::isfinite(deltaSeconds) && deltaSeconds > 0.0f;
    if (m_visibility == Visibility::Visible && m_showElapsed < ShowTotalSeconds() && advance)
        m_showElapsed = std::min(ShowTotalSeconds(), m_showElapsed + deltaSeconds);
    if (m_visibility == Visibility::Visible && advance) m_visibleSeconds += deltaSeconds;
    if (m_hiding && advance) {
        m_hideElapsed += deltaSeconds;
        if (m_hideElapsed >= m_hideTransitionSeconds) m_hiding = false;
    }
    // Parents update before their children, so the tree's clocks are current.
    // The show sound waits its own delay from the moment the control began
    // to show (a delay on a screen's root would hide the whole screen).
    if (m_showSignalPending) {
        if (m_showSoundWait >= 0.0f) {
            if (advance) m_showSoundWait += deltaSeconds;
        } else if (ShowStartedInTree()) {
            m_showSoundWait = 0.0f;
        }
        if (m_showSoundWait >= 0.0f && m_showSoundWait + 1e-4f >= m_showSound.delaySeconds) {
            m_showSignalPending = false;
            EmitSignal("showSound");
        }
    }
    if (m_hideSignalPending) {
        m_hideSignalPending = false;
        EmitSignal("hideSound");
    }
    if (m_hoverScale != 1.0f && advance) {
        const float target = m_hovered && m_enabled ? 1.0f : 0.0f;
        const float step = m_hoverTransitionSeconds > 0.0f ? deltaSeconds / m_hoverTransitionSeconds : 1.0f;
        m_hoverAmount = target > m_hoverAmount ? std::min(target, m_hoverAmount + step)
                                               : std::max(target, m_hoverAmount - step);
    }
    // A staggering parent starts each visible child a step after the last,
    // as each one begins to appear.
    std::size_t order = 0;
    for (const auto& child : Children()) {
        auto* control = dynamic_cast<Control*>(child.get());
        if (!control) continue;
        if (m_staggerSeconds > 0.0f && control->m_visibility == Visibility::Visible) {
            if (control->m_showElapsed <= 0.0f)
                control->SetStaggerDelaySeconds(m_staggerSeconds * static_cast<float>(order));
            ++order;
        }
        control->Update(deltaSeconds);
    }
}

void Control::Draw(graphics::Renderer2D& renderer, const Theme& theme) {
    if (m_visibility != Visibility::Visible && !m_hiding) return;
    m_presented = true;
    // `visible` is the fraction of the way to fully shown (1 when settled) and
    // `slide` the vertical offset left to travel.
    float visible = 1.0f;
    float slide = 0.0f;
    float slideX = 0.0f;
    // `reveal` is the share a wipe shows from `wipe`'s edge; `grow` the
    // transition scale.
    float reveal = 1.0f;
    float grow = 1.0f;
    TransitionWipe wipe = TransitionWipe::None;
    // Eased progress 0..1 for a show; Back may overshoot past 1.
    const auto easeOut = [](const TransitionEase ease, const float t) {
        const float u = 1.0f - t;
        switch (ease) {
            case TransitionEase::Linear: return t;
            case TransitionEase::Cubic: return 1.0f - u * u * u;
            case TransitionEase::Back: {
                constexpr float c1 = 1.70158f, c3 = c1 + 1.0f;
                return 1.0f + c3 * (t - 1.0f) * (t - 1.0f) * (t - 1.0f) + c1 * (t - 1.0f) * (t - 1.0f);
            }
            case TransitionEase::Quad: break;
        }
        return 1.0f - u * u;
    };
    const auto effective = [&](const TransitionEase ease) {
        return m_linearTransition && ease == TransitionEase::Quad ? TransitionEase::Linear : ease;
    };
    if (m_hiding) {
        const float gone = std::clamp(m_hideElapsed / m_hideTransitionSeconds, 0.0f, 1.0f);
        if (m_hideFade) visible = m_linearTransition ? 1.0f - gone : 1.0f - gone * gone;
        // A hide runs the curve backwards (ease-in).
        const float travelled = 1.0f - easeOut(effective(m_hideEase), 1.0f - gone);
        slide = m_hideOffsetY * travelled;
        slideX = m_hideOffsetX * travelled;
        wipe = m_hideWipe;
        reveal = std::clamp(1.0f - travelled, 0.0f, 1.0f);
        grow = 1.0f + (m_hideScale - 1.0f) * travelled;
    } else {
        // A delayed control stays unseen until its show begins.
        const float shown = m_showElapsed - m_showDelaySeconds - m_staggerDelaySeconds;
        if (shown < 0.0f) return;
        const float progress = m_showTransitionSeconds > 0.0f
            ? std::clamp(shown / m_showTransitionSeconds, 0.0f, 1.0f) : 1.0f;
        const float remaining = 1.0f - progress;
        if (m_showFade) visible = m_linearTransition ? progress : 1.0f - remaining * remaining;
        const float eased = easeOut(effective(m_showEase), progress);
        const float left = 1.0f - eased;
        slide = m_showOffsetY * left;
        slideX = m_showOffsetX * left;
        wipe = m_showWipe;
        reveal = std::clamp(eased, 0.0f, 1.0f);
        grow = m_showScale + (1.0f - m_showScale) * eased;
    }
    if (m_hoverScale != 1.0f && m_hoverAmount > 0.0f) {
        const float t = m_hoverAmount;
        grow *= 1.0f + (m_hoverScale - 1.0f) * (1.0f - (1.0f - t) * (1.0f - t));
    }
    Color tint=m_modulate;tint.a=static_cast<std::uint8_t>(static_cast<float>(tint.a)*m_opacity*visible);
    // Scale and rotation turn about the pivot; the transition's grow (and the
    // hover grow) about the centre whatever the pivot, since a document's
    // pivot is its layout pivot (the top-left corner unless authored). The
    // translation and the transition's slide then move the whole control, as
    // HitTest maps it (a pivot shift alone would leave an unscaled control in
    // place).
    {
        const Vec2 pivot{m_layoutRect.x + m_pivot.x * m_layoutRect.w,
                         m_layoutRect.y + m_pivot.y * m_layoutRect.h};
        const Vec2 centre{m_layoutRect.x + 0.5f * m_layoutRect.w,
                          m_layoutRect.y + 0.5f * m_layoutRect.h};
        const float radians = m_rotation * 3.14159265358979323846f / 180.0f;
        const float cs = std::cos(radians), sn = std::sin(radians);
        graphics::AffineTransform2D local{cs * m_scale.x * grow, sn * m_scale.x * grow,
                                          -sn * m_scale.y * grow, cs * m_scale.y * grow, 0.0f, 0.0f};
        // x -> centre + grow * (pivot + RS (x - pivot) - centre) + translation.
        const float turnedX = cs * m_scale.x * pivot.x - sn * m_scale.y * pivot.y;
        const float turnedY = sn * m_scale.x * pivot.x + cs * m_scale.y * pivot.y;
        local.tx = centre.x + grow * (pivot.x - turnedX - centre.x) + m_translation.x + slideX;
        local.ty = centre.y + grow * (pivot.y - turnedY - centre.y) + m_translation.y + slide;
        renderer.PushAffineTransform(local, tint);
    }
    // A wipe clips the whole control, panel included, to the revealed part.
    const bool wiping = wipe != TransitionWipe::None && reveal < 1.0f;
    if (wiping) {
        Rect shown = m_layoutRect;
        if (wipe == TransitionWipe::Left || wipe == TransitionWipe::Right) {
            if (wipe == TransitionWipe::Right) shown.x += shown.w * (1.0f - reveal);
            shown.w *= reveal;
        } else {
            if (wipe == TransitionWipe::Down) shown.y += shown.h * (1.0f - reveal);
            shown.h *= reveal;
        }
        renderer.PushClip(shown);
    }
    if (m_box) {
        BoxDecoration box = *m_box;
        if (!m_enabled) {
            // An authored disabled look stands as written; the rest dims.
            const auto dim = [&](Color& c) {
                c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * box.disabledOpacity);
            };
            dim(box.shadow);
            if (box.disabledFill) {
                box.fill = *box.disabledFill;
                box.fillEnd.reset();
            } else {
                dim(box.fill);
                if (box.fillEnd) dim(*box.fillEnd);
            }
            if (box.disabledBorder) box.border = *box.disabledBorder;
            else dim(box.border);
        }
        const Rect area = m_layoutRect;
        if (box.shadow.a > 0)
            renderer.DrawSoftShadow({area.x + box.shadowOffset.x, area.y + box.shadowOffset.y,
                                     area.w, area.h}, box.radius, box.shadowBlur, box.shadow);
        // Focus from the keyboard or a gamepad shows the hover look too, as
        // a TextureButton shows its hover image: the control under the
        // focus reads as the one the pointer would be on.
        const bool hover = (m_hovered || FocusVisible()) && m_enabled;
        // Pressed: held down with the pointer still over it.
        const bool pressed = hover && m_pressed;
        std::optional<Color> stateFill;
        if (pressed)
            stateFill = box.pressedFill ? box.pressedFill
                        : box.hoverFill ? std::optional<Color>(BoxDecoration::PressedShade(*box.hoverFill))
                                        : std::nullopt;
        else if (hover)
            stateFill = box.hoverFill;
        const Color fill = stateFill ? *stateFill : box.fill;
        if (box.fillEnd && !stateFill)
            renderer.DrawRoundedRectGradient(area, box.radius, fill, *box.fillEnd, box.horizontal);
        else if (fill.a > 0) renderer.DrawRoundedRect(area, box.radius, fill);
        const Color border = pressed && box.pressedBorder ? *box.pressedBorder
                             : hover && box.hoverBorder   ? *box.hoverBorder
                                                          : box.border;
        if (box.borderWidth > 0.0f && border.a > 0)
            renderer.DrawRoundedBorder(area, box.borderWidth, box.radius, border);
    }
    if(m_clipContent)renderer.PushClip(m_layoutRect);
    DrawSelf(renderer, theme);
    for(const auto& child:Children())if(auto* control=dynamic_cast<Control*>(child.get()))control->Draw(renderer,theme);
    if(m_clipContent)renderer.PopClip();
    if(wiping)renderer.PopClip();
    renderer.PopTransform();
}

void Control::SetInteractionState(bool hovered, bool pressed, bool focused,
                                  bool focusVisible) {
    m_hovered = hovered;
    m_pressed = pressed;
    m_focused = focused;
    m_focusVisible = focusVisible;
}

Vec2 Control::MeasureOverride(Vec2 available) {
    Vec2 result{};
    for (const auto& child : Children()) {
        auto* control = dynamic_cast<Control*>(child.get());
        if (!control || control->GetVisibility() == Visibility::Collapsed) continue;
        const Vec2 desired = control->Measure(available);
        result.x = std::max(result.x, desired.x);
        result.y = std::max(result.y, desired.y);
    }
    return result;
}

void Control::ArrangeOverride(Rect finalRect) {
    for (const auto& child : Children()) {
        auto* control = dynamic_cast<Control*>(child.get());
        if (!control || control->GetVisibility() == Visibility::Collapsed) continue;
        control->Arrange(ControlLayoutMath::ResolveChildRect(
            finalRect, control->Anchors(), control->Offsets(), control->DesiredSize()));
    }
}

void Control::DrawSelf(graphics::Renderer2D&, const Theme&) {}

}  // namespace px::ui
