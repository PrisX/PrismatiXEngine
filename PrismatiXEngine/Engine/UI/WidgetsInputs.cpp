// The value widgets: ProgressBar, ColorRect, CheckBox, Slider, OptionButton,
// SpinBox, RadioButton, Separator and ScrollBar.
#include "Engine/UI/Widgets.h"
#include "Engine/UI/WidgetsInternal.h"
#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Text/Typography.h"

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Platform/Input.h"
#include "Engine/UI/Theme.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_scancode.h>

namespace px::ui {

void ProgressBar::SetRange(double minimum, double maximum) {
    m_minimum = minimum;
    m_maximum = std::max(minimum, maximum);
    SetValue(m_given);
}
void ProgressBar::SetValue(double value) {
    m_given = std::isfinite(value) ? value : m_minimum;
    m_value = std::clamp(m_given, m_minimum, m_maximum);
}
Vec2 ProgressBar::MeasureOverride(Vec2) {
    return {160.0f, 18.0f};
}
void ProgressBar::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    renderer.DrawRoundedRect(LayoutRect(), LayoutRect().h * 0.5f, m_track.value_or(style.normal.background));
    const double range = m_maximum - m_minimum;
    const float ratio = range > 0.0 ? static_cast<float>((m_value - m_minimum) / range) : 0.0f;
    Rect fill = LayoutRect();
    fill.w *= ratio;
    renderer.DrawRoundedRect(fill, LayoutRect().h * 0.5f, m_fill.value_or(style.focused.border));
}

void ColorRect::DrawSelf(graphics::Renderer2D& renderer, const Theme&) {
    if (GetBoxDecoration()) return;
    renderer.DrawRect(LayoutRect(), m_color);
}

void CheckBox::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::Click || event.type == UIEventType::Activate) {
        m_checked = !m_checked;
        SetVisualChecked(m_checked);
        EmitSignal("toggled", {{"value", m_checked}});
        if (m_toggled) m_toggled(m_checked);
        Activate();
        event.handled = true;
        return;
    }
    Button::HandleEvent(event);
}
// The box reads at a glance on any background: an outline in the text's
// colour, filled in that colour with a dark tick when checked.
void CheckBox::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    Button::DrawSelf(renderer, theme);
    const auto& style = theme.Resolve(*this);
    const Rect r = LayoutRect();
    const float size = std::max(8.0f, std::min(22.0f, r.h - 12));
    const Rect box{r.x + std::min(10.0f, r.w * 0.05f), r.y + (r.h - size) * .5f, size, size};
    Color ink = Enabled() ? style.text : style.textDisabled;
    const float edge = std::max(1.5f, size / 12.0f);
    if (m_checked) {
        renderer.DrawRoundedRect(box, 4, ink);
        // A tick from two strokes, drawn as short squares along each line.
        const Color tick{12, 12, 14, 255};
        const auto stroke = [&](const Vec2 from, const Vec2 to) {
            const float steps = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
            for (float step = 0; step <= steps; step += 0.5f) {
                const float t = steps > 0 ? step / steps : 0.0f;
                renderer.DrawRect({from.x + (to.x - from.x) * t - edge, from.y + (to.y - from.y) * t - edge,
                                   edge * 2, edge * 2}, tick);
            }
        };
        stroke({box.x + size * 0.24f, box.y + size * 0.52f}, {box.x + size * 0.42f, box.y + size * 0.70f});
        stroke({box.x + size * 0.42f, box.y + size * 0.70f}, {box.x + size * 0.76f, box.y + size * 0.30f});
    } else {
        ink.a = static_cast<std::uint8_t>(ink.a * 0.85f);
        renderer.DrawRoundedRect(box, 4, ink);
        renderer.DrawRoundedRect({box.x + edge, box.y + edge, box.w - edge * 2, box.h - edge * 2},
                                 std::max(1.0f, 4 - edge), {18, 18, 22, 235});
    }
}

void Slider::SetRange(double minimum, double maximum, double step) {
    m_min = minimum;
    m_max = std::max(minimum, maximum);
    m_step = std::max(0.0, step);
    SetValue(m_value);
}
void Slider::SetValueSilently(double value) {
    value = std::clamp(value, m_min, m_max);
    if (m_step > 0) value = m_min + std::round((value - m_min) / m_step) * m_step;
    m_value = value;
}
void Slider::SetValue(double value) {
    const double previous = m_value;
    SetValueSilently(value);
    if (m_value == previous) return;
    EmitSignal("valueChanged", {{"value", m_value}});
    if (m_changed) m_changed(m_value);
}
void Slider::SetFromPosition(float x) {
    const Rect r = LayoutRect();
    const float knob = std::min(std::max(1.0f, m_knobSize), std::max(r.w, r.h));
    const float travel = r.w - knob;
    const double ratio = travel > 0 ? std::clamp((x - r.x - knob * .5f) / travel, 0.0f, 1.0f) : 0;
    SetValue(m_min + (m_max - m_min) * ratio);
}
void Slider::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::PointerDown || (event.type == UIEventType::PointerMove && Pressed())) {
        SetFromPosition(event.position.x);
        event.handled = true;
    } else if (event.type == UIEventType::KeyDown) {
        if (event.key == SDL_SCANCODE_LEFT)
            SetValue(m_value - (m_step > 0 ? m_step : (m_max - m_min) / 100));
        else if (event.key == SDL_SCANCODE_RIGHT)
            SetValue(m_value + (m_step > 0 ? m_step : (m_max - m_min) / 100));
        else
            return;
        event.handled = true;
    }
}
bool Slider::PerformAccessibilityAction(const std::string_view action,
                                        const std::string_view value) {
    if (!Enabled() || !IsVisibleInTree()) return false;
    const double step = m_step > 0.0 ? m_step : (m_max - m_min) / 100.0;
    if (action == "increment") SetValue(m_value + step);
    else if (action == "decrement") SetValue(m_value - step);
    else if (action == "setValue") {
        try {
            std::size_t consumed = 0;
            const double parsed = std::stod(std::string(value), &consumed);
            if (consumed != value.size() || !std::isfinite(parsed)) return false;
            SetValue(parsed);
        } catch (...) {
            return false;
        }
    } else return Control::PerformAccessibilityAction(action, value);
    return true;
}
Vec2 Slider::MeasureOverride(Vec2) {
    return {180, 26};
}
void Slider::CollectImageDependencies(std::vector<std::string>& paths) const {
    for (const auto* path : {&m_railPath, &m_railHoverPath,
                             &m_railPressedPath, &m_knobPath, &m_knobHoverPath,
                             &m_knobPressedPath})
        if (!path->empty()) paths.push_back(*path);
}

void Slider::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    const Rect r = LayoutRect();
    const float ratio = m_max > m_min ? static_cast<float>((m_value - m_min) / (m_max - m_min)) : 0;
    const float railHeight = std::min(r.h, m_railHeight);
    const Rect rail{r.x, r.y + (r.h - railHeight) * .5f, r.w, railHeight};
    const auto drawRail = [&](const std::string& path) {
        renderer.DrawImageInRect(path, rail, graphics::ContentScaleMode::Stretch,
                                 graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center,
                                 255);
    };
    if(m_fillRailToValue) {
        if(!m_railPath.empty()) drawRail(m_railPath);
        const std::string* fillPath = &m_railPressedPath;
        if(!Pressed()&&(Hovered()||FocusVisible())&&!m_railHoverPath.empty())
            fillPath = &m_railHoverPath;
        if (fillPath->empty()) fillPath = &m_railPath;
        if(!fillPath->empty()&&ratio>0) {
            renderer.PushClip({rail.x, rail.y, rail.w * ratio, rail.h});
            drawRail(*fillPath);
            renderer.PopClip();
        }
    } else if(!m_railPath.empty()||!m_railHoverPath.empty()||!m_railPressedPath.empty()) {
        const std::string* railPath = &m_railPath;
        if (Pressed() && !m_railPressedPath.empty())
            railPath = &m_railPressedPath;
        else if ((Hovered() || FocusVisible()) && !m_railHoverPath.empty())
            railPath = &m_railHoverPath;
        if(!railPath->empty()) drawRail(*railPath);
    } else {
        renderer.DrawRoundedRect(rail, railHeight * .5f, style.normal.background);
        Rect fill = rail;
        fill.w *= ratio;
        renderer.DrawRoundedRect(fill, railHeight * .5f, style.focused.border);
    }
    const float knobSize = std::min(std::max(1.0f, m_knobSize), std::max(r.w, r.h));
    const Rect knob{r.x + (r.w - knobSize) * ratio, r.y + (r.h - knobSize) * .5f, knobSize, knobSize};
    const std::string* knobPath = &m_knobPath;
    if (Pressed() && !m_knobPressedPath.empty())
        knobPath = &m_knobPressedPath;
    else if ((Hovered() || FocusVisible()) && !m_knobHoverPath.empty())
        knobPath = &m_knobHoverPath;
    if(!knobPath->empty())
        renderer.DrawImageInRect(*knobPath, knob, graphics::ContentScaleMode::Stretch,
                                 graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center,
                                 255);
    else
        renderer.DrawRoundedRect(knob, knobSize * .5f, style.text);
    // Keyboard and gamepad focus: a ring around the knob, plain to see.
    if (FocusVisible()) {
        const float ring = std::max(2.0f, knobSize * 0.12f);
        renderer.DrawRoundedBorder({knob.x - ring * 2, knob.y - ring * 2, knob.w + ring * 4, knob.h + ring * 4},
                                   ring, (knobSize + ring * 4) * .5f, style.focused.border.a > 0
                                       ? style.focused.border : style.text);
    }
}

OptionButton::OptionButton(std::string name) : Button({}, std::move(name)) {
}
void OptionButton::SetOptions(std::vector<std::string> options) {
    m_options = std::move(options);
    if (m_options.empty())
        m_selected = -1;
    else
        m_selected = std::clamp(m_selected < 0 ? 0 : m_selected, 0, static_cast<int>(m_options.size() - 1));
    SetText(m_selected >= 0 ? m_options[static_cast<std::size_t>(m_selected)] : std::string{});
}
void OptionButton::SetSelected(const int value) {
    if (m_options.empty()) {
        m_selected = -1;
        SetText({});
        return;
    }
    m_selected = std::clamp(value, 0, static_cast<int>(m_options.size() - 1));
    SetText(m_options[static_cast<std::size_t>(m_selected)]);
}
void OptionButton::SelectFromUser(const int value) {
    const int before = m_selected;
    SetSelected(value);
    if (m_selected != before)
        EmitSignal("itemSelected", {{"index", static_cast<std::int64_t>(m_selected)}, {"text", Text()}});
}
void OptionButton::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::Click || event.type == UIEventType::Activate) {
        if (!m_options.empty()) SelectFromUser((m_selected + 1) % static_cast<int>(m_options.size()));
        Activate();
        event.handled = true;
        return;
    }
    Button::HandleEvent(event);
}
void OptionButton::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    Button::DrawSelf(renderer, theme);
    const auto& style = theme.Resolve(*this);
    Rect arrow = LayoutRect();
    arrow.x = arrow.x + arrow.w - 30;
    arrow.w = 22;
    renderer.DrawTextInRect("▼", arrow, style.font, std::max(8, style.fontSize * 2 / 3), style.text,
                            graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center,
                            false);
}

SpinBox::SpinBox(std::string name) : Control(std::move(name)) {
    SetFocusMode(FocusMode::All);
}
void SpinBox::SetRange(const double minimum, const double maximum, const double step) {
    m_minimum = minimum;
    m_maximum = std::max(minimum, maximum);
    m_step = std::max(0.000001, step);
    SetValue(m_value);
}
void SpinBox::SetValue(double value) {
    value = std::clamp(value, m_minimum, m_maximum);
    value = m_minimum + std::round((value - m_minimum) / m_step) * m_step;
    m_value = std::clamp(value, m_minimum, m_maximum);
}
void SpinBox::ChangeFromUser(const double value) {
    const double before = m_value;
    SetValue(value);
    if (m_value != before) EmitSignal("valueChanged", {{"value", m_value}});
}
void SpinBox::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::Click) {
        const Rect area = LayoutRect();
        ChangeFromUser(m_value + (event.position.y < area.y + area.h * .5f ? m_step : -m_step));
        event.handled = true;
    } else if (event.type == UIEventType::KeyDown) {
        if (event.key == SDL_SCANCODE_UP)
            ChangeFromUser(m_value + m_step);
        else if (event.key == SDL_SCANCODE_DOWN)
            ChangeFromUser(m_value - m_step);
        else
            return;
        event.handled = true;
    }
}
Vec2 SpinBox::MeasureOverride(Vec2) {
    return {140, 44};
}
void SpinBox::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    widgets::DrawBox(renderer, LayoutRect(), widgets::StateBox(*this, style));
    std::ostringstream text;
    text << std::setprecision(8) << m_value;
    Rect valueArea = LayoutRect();
    valueArea.x += 10;
    valueArea.w = std::max(0.0f, valueArea.w - 42);
    renderer.DrawTextInRect(text.str(), valueArea, style.font, style.fontSize, style.text,
                            graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Center, false);
    Rect arrows = LayoutRect();
    arrows.x = arrows.x + arrows.w - 30;
    arrows.w = 26;
    renderer.DrawTextInRect("▲\n▼", arrows, style.font, std::max(10, style.fontSize / 2), style.text,
                            graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center, true);
}

void RadioButton::ClearGroup() {
    if (m_group.empty()) return;
    scene::Node* root = this;
    while (root->Parent())
        root = root->Parent();
    std::vector<scene::Node*> stack{root};
    while (!stack.empty()) {
        scene::Node* node = stack.back();
        stack.pop_back();
        if (auto* radio = dynamic_cast<RadioButton*>(node);
            radio && radio != this && radio->Group() == m_group && radio->Checked()) {
            radio->SetChecked(false);
            radio->EmitSignal("toggled", {{"value", false}});
        }
        for (const auto& child : node->Children())
            stack.push_back(child.get());
    }
}
void RadioButton::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::Click || event.type == UIEventType::Activate) {
        if (!Checked()) {
            ClearGroup();
            SetChecked(true);
            EmitSignal("toggled", {{"value", true}});
        }
        Activate();
        event.handled = true;
        return;
    }
    CheckBox::HandleEvent(event);
}
void RadioButton::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    // The button's box without CheckBox's square: the circle is drawn below.
    Button::DrawSelf(renderer, theme);  // NOLINT(bugprone-parent-virtual-call)
    const Rect area = LayoutRect();
    const float size = std::min(22.0f, area.h - 10);
    renderer.DrawRoundedRect({area.x + 8, area.y + (area.h - size) * .5f, size, size}, size * .5f,
                             {20, 23, 30, 255});
    if (Checked())
        renderer.DrawRoundedRect({area.x + 13, area.y + (area.h - size) * .5f + 5, size - 10, size - 10},
                                 (size - 10) * .5f, theme.Resolve(*this).focused.border);
}

Vec2 Separator::MeasureOverride(Vec2) {
    return m_orientation == SeparatorOrientation::Horizontal ? Vec2{80, 8} : Vec2{8, 80};
}
void Separator::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    Rect line = LayoutRect();
    if (m_orientation == SeparatorOrientation::Horizontal) {
        line.y += line.h * .5f;
        line.h = 1;
    } else {
        line.x += line.w * .5f;
        line.w = 1;
    }
    renderer.DrawRect(line, theme.Resolve(*this).normal.border);
}

void ScrollBar::SetFromPosition(const Vec2 position) {
    const Rect area = LayoutRect();
    const double ratio = m_vertical
                             ? (area.h > 0 ? std::clamp((position.y - area.y) / area.h, 0.0f, 1.0f) : 0.0)
                             : (area.w > 0 ? std::clamp((position.x - area.x) / area.w, 0.0f, 1.0f) : 0.0);
    SetValue(Minimum() + (Maximum() - Minimum()) * ratio);
}
void ScrollBar::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::PointerDown || (event.type == UIEventType::PointerMove && Pressed())) {
        SetFromPosition(event.position);
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::Scroll) {
        SetValue(Value() - event.wheel * (Step() > 0 ? Step() : (Maximum() - Minimum()) * .05));
        event.handled = true;
        return;
    }
    Slider::HandleEvent(event);
}
Vec2 ScrollBar::MeasureOverride(Vec2) {
    return m_vertical ? Vec2{18, 140} : Vec2{140, 18};
}
void ScrollBar::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    const Rect area = LayoutRect();
    renderer.DrawRoundedRect(area, std::min(area.w, area.h) * .5f, style.normal.background);
    const double range = Maximum() - Minimum();
    const float position = range > 0 ? static_cast<float>((Value() - Minimum()) / range) : 0;
    const float page = static_cast<float>(std::clamp(m_page, 0.05, 1.0));
    Rect thumb = area;
    if (m_vertical) {
        thumb.h = std::max(area.w, area.h * page);
        thumb.y = area.y + (area.h - thumb.h) * position;
    } else {
        thumb.w = std::max(area.h, area.w * page);
        thumb.x = area.x + (area.w - thumb.w) * position;
    }
    renderer.DrawRoundedRect(thumb, std::min(thumb.w, thumb.h) * .5f, style.focused.border);
}

}  // namespace px::ui
