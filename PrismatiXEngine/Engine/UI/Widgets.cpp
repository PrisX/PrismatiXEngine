// The basic widgets: Panel, Label and the buttons. The image and video
// widgets are in WidgetsMedia.cpp, the value inputs in WidgetsInputs.cpp
// and the text editors and rich text in WidgetsText.cpp.
#include "Engine/UI/Widgets.h"
#include "Engine/UI/WidgetsInternal.h"
#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Text/Typography.h"

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Platform/Input.h"
#include "Engine/UI/Theme.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_scancode.h>

namespace px::ui {

Vec2 Panel::MeasureOverride(Vec2 available) {
    return Control::MeasureOverride(available);
}

void Panel::ArrangeOverride(Rect finalRect) {
    Control::ArrangeOverride(finalRect);
}

void Panel::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    // An authored box decoration replaces the theme's panel box.
    if (GetBoxDecoration()) return;
    widgets::DrawBox(renderer, LayoutRect(), widgets::StateBox(*this, theme.Resolve(*this)));
}

Vec2 Label::MeasureOverride(Vec2 available) {
    const int size = m_fontSize > 0 ? m_fontSize : 24;
    const int wrap = m_wrap && available.x > 0.0f
                         ? std::max(1, static_cast<int>(std::floor(available.x)))
                         : 0;
    if (const auto layout = MeasureTextLayout(m_text, m_fontSize, wrap))
        return layout->Size();
    const float estimatedWidth = static_cast<float>(m_text.size()) * static_cast<float>(size) * 0.55f;
    if (!m_wrap || available.x <= 0.0f) return {estimatedWidth, static_cast<float>(size) * 1.35f};
    const float lines = std::max(1.0f, std::ceil(estimatedWidth / available.x));
    return {std::min(estimatedWidth, available.x), lines * static_cast<float>(size) * 1.35f};
}

int Label::FontSizeToFit(std::string_view content, int requested,
                         float width, float height) const {
    if (width <= 0.0f || height <= 0.0f || content.empty()) return requested;
    const auto parsed = text::ParseRubyMarkup(content);
    const std::string& plain = parsed.plain;
    const int wrap = std::max(1, static_cast<int>(std::floor(width)));
    const auto fits = [&](const int size) {
        const auto layout = parsed.runs.empty() && parsed.ruby.empty() && LineHeight() <= 0.0f
            ? MeasureTextLayout(plain, size, wrap)
            : MeasureTextRuns(plain, widgets::FontRuns(widgets::RunsOver(parsed.runs, plain.size()), m_fontPath, size,
                                                       LineHeight()),
                              wrap);
        return !layout || layout->Size().y <= height - 8.0f;
    };
    if (fits(requested)) return requested;
    // Wrapped height grows with the size, so the largest fitting size is
    // found by bisection instead of shaping every size down to the minimum.
    int low = 12;
    int high = requested - 1;
    if (!fits(low)) return low;
    while (low < high) {
        const int middle = low + (high - low + 1) / 2;
        if (fits(middle)) low = middle;
        else high = middle - 1;
    }
    return low;
}

std::string Label::ReflowedText(graphics::Renderer2D& renderer, const std::string& font,
                                const int size, const float width, const std::string& text) const {
    if (text.empty() || width <= 0.0f) return text;
    const bool prefix = m_layoutReference.size() > text.size() &&
                        m_layoutReference.compare(0, text.size(), text) == 0;
    const std::string& source = prefix ? m_layoutReference : text;
    // Compared field by field: building a key string cost an allocation per
    // wrapped label per frame.
    const int pixels = static_cast<int>(width);
    if (source != m_reflowSource || font != m_reflowFont || size != m_reflowSize ||
        pixels != m_reflowWidth) {
        m_reflowSource = source;
        m_reflowFont = font;
        m_reflowSize = size;
        m_reflowWidth = pixels;
        ++m_reflowGeneration;
        m_reflowBreaks = text::WrapBreaks(source, width, [&](const std::string_view line) {
            return renderer.MeasureText(std::string(line), font, size).x;
        });
    }
    if (m_reflowBreaks.empty()) return text;
    std::string shown;
    shown.reserve(text.size() + m_reflowBreaks.size());
    std::size_t from = 0;
    for (const std::size_t at : m_reflowBreaks) {
        if (at >= text.size()) break;
        shown.append(text, from, at - from);
        // A break replaces the space it falls on (Latin text).
        while (!shown.empty() && shown.back() == ' ') shown.pop_back();
        shown += '\n';
        from = at;
    }
    shown.append(text, from, std::string::npos);
    return shown;
}

const std::string& Label::WholeReflowedText(graphics::Renderer2D& renderer, const std::string& font,
                                            const int size, const float width,
                                            const std::string& whole) const {
    // The breaks are found on the whole text itself, so they are current when
    // their inputs match; then the text built from them is too.
    if (!whole.empty() && width > 0.0f && m_reflowedGeneration == m_reflowGeneration &&
        whole == m_reflowSource && whole == m_reflowedFor && font == m_reflowFont &&
        size == m_reflowSize && static_cast<int>(width) == m_reflowWidth)
        return m_reflowed;
    m_reflowed = ReflowedText(renderer, font, size, width, whole);
    m_reflowedFor = whole;
    m_reflowedGeneration = m_reflowGeneration;
    return m_reflowed;
}

graphics::TextEffects Label::TextEffects(const int fontSize) const {
    graphics::TextEffects effects;
    effects.shadowColor = m_shadowColor;
    effects.shadowOffsetX = m_shadowOffset.x;
    effects.shadowOffsetY = m_shadowOffset.y;
    effects.shadowBlur = m_shadowBlur;
    effects.gradient = m_gradientFrom.a > 0 || m_gradientTo.a > 0;
    effects.gradientFrom = m_gradientFrom;
    effects.gradientTo = m_gradientTo;
    effects.gradientHorizontal = m_gradientHorizontal;
    effects.bold = m_fauxBold < 0.0f ? std::max(1.0f, static_cast<float>(fontSize) * 0.04f) : m_fauxBold;
    effects.italic = m_fauxItalic;
    return effects;
}

namespace {

// A tracked line's width: each character's advance and the gap between them.
float TrackedWidth(graphics::Renderer2D& renderer, const std::string_view line, const std::string& font,
                   const int size, const float spacing) {
    float width = 0.0f;
    bool first = true;
    for (std::size_t index = 0; index < line.size();) {
        const auto lead = static_cast<unsigned char>(line[index]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        const std::string character(line.substr(index, length));
        index += length;
        if (text::MakeDrawable(character).empty()) continue;
        width += renderer.MeasureText(character, font, size).x + (first ? 0.0f : spacing);
        first = false;
    }
    return width;
}

}  // namespace

const FittedText& Label::FitWhole(graphics::Renderer2D& renderer, const std::string& whole, const std::string& font,
                                  const int size, const Vec2 box) const {
    const bool tracked = !(m_letterSpacing == 0.0f || m_wrap || whole.find_first_of("\r\n") != std::string::npos);
    const std::uint64_t variant = (m_wrap ? 1u : 0u) | (tracked ? 2u : 0u) |
                                  (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(m_letterSpacing)) << 8);
    return m_fitCache.Get(whole, font, size, box, m_fit, variant, [&] {
        std::function<float(std::string_view, int)> measureLine;
        if (tracked)
            measureLine = [&](const std::string_view line, const int at) {
                return TrackedWidth(renderer, line, font, at, m_letterSpacing);
            };
        return FitPlainText(renderer, whole, font, size, box, m_fit, m_wrap, measureLine);
    });
}

void Label::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    int size = m_fontSize > 0 ? m_fontSize : style.fontSize;
    const std::string font = widgets::ControlFont(m_fontPath, style.font);
    const Color color = m_hasColor ? m_color : (Enabled() ? style.text : style.textDisabled);
    // While a typewriter shows the start of the layout reference, the
    // whole reference is drawn and only the shown part revealed: the
    // line is rasterized once and never moves as it grows.
    bool typing = m_layoutReference.size() > m_text.size() &&
                  m_layoutReference.compare(0, m_text.size(), m_text) == 0;
    const std::string& reference = typing ? m_layoutReference : m_text;
    // The fit is decided on the whole text, so the size never changes as a
    // typewriter reveals it.
    const float width = LayoutRect().w - 2.0f * static_cast<float>(m_outlineSize);
    m_lastFit = FittedText{size};
    if (m_fit.Active()) {
        m_lastFit = FitWhole(renderer, reference, font, size, {width, LayoutRect().h});
        size = m_lastFit.size;
    }
    std::string cutText;
    const std::string* whole = &reference;
    const std::string* visible = &m_text;
    if (m_lastFit.Cut()) {
        cutText = WithEllipsis(reference, m_lastFit);
        whole = &cutText;
        // A typewriter still before the cut shows its part of the line;
        // past it, the whole cut line shows.
        if (!typing || m_text.size() >= m_lastFit.cut) {
            typing = false;
            visible = &cutText;
        }
    }
    auto effects = TextEffects(size);
    if (m_letterSpacing == 0.0f || m_wrap || whole->find_first_of("\r\n") != std::string::npos) {
        // Reflowed text carries its own line breaks; SDL_ttf must not wrap it
        // again with its slightly different measurements.
        const bool reflow = m_wrap;
        const std::string& shown = reflow ? WholeReflowedText(renderer, font, size, width, *whole) : *whole;
        const std::size_t reveal = !typing ? std::string::npos
            : reflow ? ReflowedText(renderer, font, size, width, *visible).size() : visible->size();
        renderer.DrawTextInRect(shown, LayoutRect(), font, size, color, widgets::Horizontal(m_horizontalAlignment),
                                widgets::Vertical(m_verticalAlignment), m_wrap, 255, m_outlineSize, m_outlineColor,
                                reflow, {}, effects, reveal);
        return;
    }
    // Tracked text: lay each UTF-8 character out on its own so the gap between
    // characters can grow. Kerning pairs are not applied across the gap.
    const std::string& tracked = *visible;
    std::vector<std::pair<std::string, float>> characters;
    float trackedWidth = 0.0f;
    for (std::size_t index = 0; index < tracked.size();) {
        const auto lead = static_cast<unsigned char>(tracked[index]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        std::string character = tracked.substr(index, length);
        index += length;
        // A control character takes no cell and no gap.
        if (text::MakeDrawable(character).empty()) continue;
        const float advance = renderer.MeasureText(character, font, size).x;
        trackedWidth += advance + (characters.empty() ? 0.0f : m_letterSpacing);
        characters.emplace_back(std::move(character), advance);
    }
    const Rect area = LayoutRect();
    float x = area.x;
    if (m_horizontalAlignment == HorizontalTextAlignment::Center) x += (area.w - trackedWidth) / 2.0f;
    else if (m_horizontalAlignment == HorizontalTextAlignment::Right) x += area.w - trackedWidth;
    // A horizontal gradient runs across the whole caption, not each letter.
    effects.gradientLeft = x;
    effects.gradientRight = x + trackedWidth;
    // Every character centres on the whole caption's reference letter, so a
    // mixed caption ("第1章") keeps one baseline.
    for (const auto& [character, advance] : characters) {
        renderer.DrawTextInRect(character, {x, area.y, advance + 1.0f, area.h}, font, size, color,
                                graphics::HorizontalAlignment::Left, widgets::Vertical(m_verticalAlignment),
                                false, 255, m_outlineSize, m_outlineColor, false, tracked, effects);
        x += advance + m_letterSpacing;
    }
}

Button::Button(std::string text, std::string name) : Control(std::move(name)), m_text(std::move(text)) {
    SetFocusMode(FocusMode::All);
}

Button::~Button() {
    if (m_capturingBinding && m_bindingInput)
        m_bindingInput->CancelKeyCapture();
    if (m_capturingWheelBinding && m_bindingInput)
        m_bindingInput->CancelWheelCapture();
}

void Button::SetBindingAction(std::string action) {
    if (m_capturingBinding && m_bindingInput)
        m_bindingInput->CancelKeyCapture();
    if (m_capturingWheelBinding && m_bindingInput)
        m_bindingInput->CancelWheelCapture();
    m_capturingBinding = false;
    m_capturingWheelBinding = false;
    m_replacingBindingKey.reset();
    m_pendingSharedBinding.reset();
    m_selectedBindingIndex = 0;
    m_bindingFeedbackSeconds = 0.0f;
    m_bindingAction = std::move(action);
    RefreshBindingText();
}

void Button::SetBindingDevice(const BindingDevice device) {
    if (m_capturingBinding && m_bindingInput)
        m_bindingInput->CancelKeyCapture();
    if (m_capturingWheelBinding && m_bindingInput)
        m_bindingInput->CancelWheelCapture();
    m_capturingBinding = false;
    m_capturingWheelBinding = false;
    m_replacingBindingKey.reset();
    m_pendingSharedBinding.reset();
    m_selectedBindingIndex = 0;
    m_bindingDevice = device;
    m_bindingFeedbackSeconds = 0.0f;
    RefreshBindingText();
}

bool Button::SetWheelThreshold(const float threshold) {
    if (!std::isfinite(threshold) || threshold < 0.0f || threshold > 100.0f)
        return false;
    m_wheelThreshold = threshold;
    return true;
}

void Button::SetInputBindingService(Input* input,
                                    std::function<void()> onChanged) {
    if (m_capturingBinding && m_bindingInput != input)
        m_bindingInput->CancelKeyCapture();
    if (m_capturingWheelBinding && m_bindingInput != input)
        m_bindingInput->CancelWheelCapture();
    if (m_bindingInput != input) {
        m_capturingBinding = false;
        m_capturingWheelBinding = false;
        m_replacingBindingKey.reset();
        m_pendingSharedBinding.reset();
    }
    m_bindingInput = input;
    m_bindingChanged = std::move(onChanged);
    RefreshBindingText();
}

void Button::RefreshBindingText() {
    if (m_bindingAction.empty() || !m_bindingInput || m_capturingBinding ||
        m_capturingWheelBinding ||
        m_bindingFeedbackSeconds > 0.0f)
        return;
    if (!m_bindingInput->HasAction(m_bindingAction)) {
        if (m_text != "Unknown action") SetText("Unknown action");
        return;
    }
    if (m_bindingDevice == BindingDevice::Wheel) {
        const auto binding = m_bindingInput->GetWheelBinding(m_bindingAction);
        const std::string& caption = !binding ||
            binding->direction == WheelDirection::None ? m_unboundText :
            binding->direction == WheelDirection::Up ? m_wheelUpText :
            m_wheelDownText;
        if (m_text != caption) SetText(caption);
        return;
    }
    const auto keys = m_bindingInput->KeyBindings(m_bindingAction);
    if (keys.empty()) {
        m_selectedBindingIndex = 0;
        if (m_text != m_unboundText) SetText(m_unboundText);
        return;
    }
    m_selectedBindingIndex = std::min(m_selectedBindingIndex,
                                      keys.size() - 1);
    std::string caption;
    for (std::size_t index = 0; index < keys.size(); ++index) {
        if (!caption.empty()) caption += " / ";
        if (m_selectableBindingKeys && index == m_selectedBindingIndex)
            caption += '[';
        caption += Input::KeyName(keys[index]);
        if (m_selectableBindingKeys && index == m_selectedBindingIndex)
            caption += ']';
    }
    if (caption != m_text) SetText(std::move(caption));
}

void Button::Activate() {
    if (!Enabled()) return;
    EmitSignal("activated");
    if (!m_bindingAction.empty()) {
        if (m_bindingDevice == BindingDevice::Wheel) {
            if (!m_bindingInput || !m_bindingInput->HasAction(m_bindingAction)) {
                SetText("Unknown action");
                m_bindingFeedbackSeconds = 1.5f;
            } else if (m_capturingWheelBinding) {
                m_bindingInput->CancelWheelCapture();
                m_capturingWheelBinding = false;
                RefreshBindingText();
            } else if (m_bindingInput->BeginWheelCapture()) {
                m_capturingWheelBinding = true;
                SetText(m_bindingPrompt);
            }
            return;
        }
        if (!m_bindingInput || !m_bindingInput->HasAction(m_bindingAction)) {
            SetText("Unknown action");
            m_bindingFeedbackSeconds = 1.5f;
        } else if (m_pendingSharedBinding) {
            const auto pending = *m_pendingSharedBinding;
            m_pendingSharedBinding.reset();
            m_bindingFeedbackSeconds = 0.0f;
            ApplyBindingKey(pending.key, pending.replacingKey, pending.add,
                            true);
        } else if (m_capturingBinding) {
            m_bindingInput->CancelKeyCapture();
            m_capturingBinding = false;
            m_replacingBindingKey.reset();
            m_bindingFeedbackSeconds = 0.0f;
            RefreshBindingText();
        } else if (m_bindingInput->BeginKeyCapture()) {
            m_capturingBinding = true;
            m_replacingBindingKey.reset();
            if (m_selectableBindingKeys && !m_addCapturedBinding) {
                const auto keys = m_bindingInput->KeyBindings(m_bindingAction);
                if (m_selectedBindingIndex < keys.size())
                    m_replacingBindingKey = keys[m_selectedBindingIndex];
            }
            m_bindingFeedbackSeconds = 0.0f;
            SetText(m_bindingPrompt);
        }
        return;
    }
    if (m_activated) m_activated();
}

void Button::HandleEvent(UIEvent& event) {
    if (m_capturingWheelBinding && event.type == UIEventType::KeyDown &&
        ((event.key == SDL_SCANCODE_ESCAPE && m_escapeCancelsBinding) ||
         (event.key == SDL_SCANCODE_DELETE && m_deleteClearsBinding))) {
        m_bindingInput->CancelWheelCapture();
        m_capturingWheelBinding = false;
        if (event.key == SDL_SCANCODE_DELETE &&
            m_bindingInput->SetWheelBinding(m_bindingAction,
                                             WheelDirection::None)) {
            if (m_bindingChanged) m_bindingChanged();
        }
        RefreshBindingText();
        event.handled = true;
        return;
    }
    if (m_bindingDevice == BindingDevice::Keyboard &&
        m_selectableBindingKeys && !m_bindingAction.empty() &&
        m_bindingInput && !m_capturingBinding &&
        (event.type == UIEventType::KeyDown ||
         event.type == UIEventType::Scroll)) {
        const auto keys = m_bindingInput->KeyBindings(m_bindingAction);
        if (event.type == UIEventType::KeyDown &&
            event.key == SDL_SCANCODE_DELETE) {
            m_pendingSharedBinding.reset();
            m_bindingFeedbackSeconds = 0.0f;
            if (m_selectedBindingIndex < keys.size() &&
                m_bindingInput->RemoveKeyBinding(
                    m_bindingAction, keys[m_selectedBindingIndex])) {
                if (m_bindingChanged) m_bindingChanged();
                RefreshBindingText();
            }
            event.handled = true;
            return;
        }
        const bool previous =
            (event.type == UIEventType::KeyDown &&
             event.key == SDL_SCANCODE_PAGEUP) ||
            (event.type == UIEventType::Scroll && event.wheel > 0.0f);
        const bool next =
            (event.type == UIEventType::KeyDown &&
             event.key == SDL_SCANCODE_PAGEDOWN) ||
            (event.type == UIEventType::Scroll && event.wheel < 0.0f);
        if ((previous || next) && !keys.empty()) {
            m_pendingSharedBinding.reset();
            m_bindingFeedbackSeconds = 0.0f;
            m_selectedBindingIndex = previous
                ? (m_selectedBindingIndex + keys.size() - 1) % keys.size()
                : (m_selectedBindingIndex + 1) % keys.size();
            RefreshBindingText();
            event.handled = true;
            return;
        }
    }
    if (event.type == UIEventType::Click || event.type == UIEventType::Activate) {
        Activate();
        event.handled = true;
    }
}

void Button::Update(float deltaSeconds) {
    Control::Update(deltaSeconds);
    if (m_bindingAction.empty() || !m_bindingInput) return;
    if (m_bindingDevice == BindingDevice::Wheel) {
        if (m_capturingWheelBinding) {
            if (const auto direction = m_bindingInput->TakeCapturedWheel()) {
                m_capturingWheelBinding = false;
                if (m_bindingInput->SetWheelBinding(m_bindingAction,
                                                    *direction, m_wheelThreshold)) {
                    if (m_bindingChanged) m_bindingChanged();
                    RefreshBindingText();
                } else {
                    SetText("Invalid wheel binding");
                    m_bindingFeedbackSeconds = 1.5f;
                }
            } else if (!m_bindingInput->WheelCaptureActive()) {
                m_capturingWheelBinding = false;
                RefreshBindingText();
            }
            return;
        }
        if (m_bindingFeedbackSeconds > 0.0f)
            m_bindingFeedbackSeconds = std::max(0.0f,
                m_bindingFeedbackSeconds - std::max(0.0f, deltaSeconds));
        RefreshBindingText();
        return;
    }
    if (m_capturingBinding) {
        if (const auto key = m_bindingInput->TakeCapturedKey()) {
            m_capturingBinding = false;
            const auto replacingKey = m_replacingBindingKey;
            m_replacingBindingKey.reset();
            if (*key == SDL_SCANCODE_ESCAPE && m_escapeCancelsBinding) {
                RefreshBindingText();
            } else if (*key == SDL_SCANCODE_DELETE && m_deleteClearsBinding) {
                const bool removed = replacingKey
                    ? m_bindingInput->RemoveKeyBinding(m_bindingAction,
                                                       *replacingKey)
                    : m_bindingInput->ClearKeyboardBindings(m_bindingAction);
                if (removed) {
                    if (m_bindingChanged) m_bindingChanged();
                    RefreshBindingText();
                }
            } else {
                ApplyBindingKey(*key, replacingKey, m_addCapturedBinding,
                                m_allowSharedBinding);
            }
        } else if (!m_bindingInput->KeyCaptureActive()) {
            // A host can cancel a pending capture when changing input modes.
            m_capturingBinding = false;
            m_replacingBindingKey.reset();
            RefreshBindingText();
        }
        return;
    }
    if (m_bindingFeedbackSeconds > 0.0f) {
        m_bindingFeedbackSeconds = std::max(0.0f,
            m_bindingFeedbackSeconds - std::max(0.0f, deltaSeconds));
        if (m_bindingFeedbackSeconds == 0.0f)
            m_pendingSharedBinding.reset();
    }
    RefreshBindingText();
}

void Button::ApplyBindingKey(const int key,
                             const std::optional<int> replacingKey,
                             const bool add, const bool allowConflict) {
    const auto result = add
        ? m_bindingInput->AddKeyBinding(m_bindingAction, key, allowConflict)
        : replacingKey
        ? m_bindingInput->ReplaceKeyBinding(m_bindingAction, *replacingKey,
                                            key, allowConflict)
        : m_bindingInput->RebindKey(m_bindingAction, key, allowConflict);
    if (result.status == KeyRebindStatus::Applied) {
        if (m_selectableBindingKeys && add) {
            const auto keys = m_bindingInput->KeyBindings(m_bindingAction);
            const auto selected = std::ranges::find(keys, key);
            if (selected != keys.end())
                m_selectedBindingIndex = static_cast<std::size_t>(
                    std::distance(keys.begin(), selected));
        }
        if (m_bindingChanged) m_bindingChanged();
        RefreshBindingText();
        return;
    }
    if (result.status == KeyRebindStatus::Conflict &&
        !result.conflicts.empty() && m_confirmSharedBinding &&
        !allowConflict) {
        m_pendingSharedBinding = PendingSharedBinding{key, replacingKey, add};
        SetText(m_bindingConfirmText);
        m_bindingFeedbackSeconds = 4.0f;
        return;
    }
    SetText(result.status == KeyRebindStatus::Conflict
                ? m_bindingConflictText
                : result.status == KeyRebindStatus::LimitReached
                    ? m_bindingLimitText : "Invalid key");
    m_bindingFeedbackSeconds = 1.5f;
}

Vec2 Button::MeasureOverride(Vec2) {
    const float padX = m_contentPadding.x + m_contentPadding.w;
    const float padY = m_contentPadding.y + m_contentPadding.h;
    if (const auto layout = MeasureTextLayout(m_text, m_fontSize))
        return {std::max(88.0f, layout->Size().x + 28.0f + padX),
                std::max(48.0f, layout->Size().y + 16.0f + padY)};
    const float size = m_fontSize > 0 ? static_cast<float>(m_fontSize) : 24.0f;
    return {std::max(88.0f, static_cast<float>(m_text.size()) * size * 0.58f + 28.0f + padX),
            std::max(48.0f, 48.0f + padY)};
}

void Button::SetContentPadding(Rect value) {
    const auto side = [](float v) {
        return std::isfinite(v) ? std::clamp(v, 0.0f, kMaxContentPadding) : 0.0f;
    };
    const Rect next{side(value.x), side(value.y), side(value.w), side(value.h)};
    if (next.x == m_contentPadding.x && next.y == m_contentPadding.y &&
        next.w == m_contentPadding.w && next.h == m_contentPadding.h) return;
    m_contentPadding = next;
    InvalidateLayout();
}

Rect Button::CaptionArea() const {
    const Rect box = LayoutRect();
    Rect area{box.x + m_contentPadding.x, box.y + m_contentPadding.y,
              std::max(0.0f, box.w - m_contentPadding.x - m_contentPadding.w),
              std::max(0.0f, box.h - m_contentPadding.y - m_contentPadding.h)};
    // Narrow buttons (toolbar captions) keep less side room so text is not clipped.
    const float inset = std::min(12.0f, area.w * 0.08f);
    area.x += inset;
    area.w = std::max(0.0f, area.w - inset * 2.0f);
    return area;
}

void Button::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    // An authored box decoration (drawn by Control::Draw) replaces the theme box.
    if (!GetBoxDecoration()) {
        const auto& style = theme.Resolve(*this);
        widgets::DrawBox(renderer, LayoutRect(), widgets::StateBox(*this, style));
    }
    DrawTextContent(renderer, theme);
}

Color Button::DisabledCaptionColor(const Color themeDisabled) const {
    if (m_disabledTextColor) return *m_disabledTextColor;
    if (const auto& box = GetBoxDecoration(); box && box->disabledText) return *box->disabledText;
    if (!m_hasTextColor) return themeDisabled;
    Color color = m_textColor;
    color.a = static_cast<std::uint8_t>(static_cast<float>(color.a) * m_disabledOpacity);
    return color;
}

Color Button::CaptionColor(const Color themeText, const Color themeDisabled) const {
    Color color = Enabled() ? (m_hasTextColor ? m_textColor : themeText) : DisabledCaptionColor(themeDisabled);
    if (const auto& box = GetBoxDecoration(); box && Enabled()) {
        if (Hovered() && Pressed() && (box->pressedText || box->hoverText)) {
            color = box->pressedText ? *box->pressedText : *box->hoverText;
        } else if ((Hovered() || FocusVisible()) && box->hoverText) {
            // Keyboard or gamepad focus reads like the pointer on it: the
            // hover caption over the hover look (a TextureButton's hover skin).
            color = *box->hoverText;
        }
    }
    return color;
}

void Button::DrawTextContent(graphics::Renderer2D& renderer,
                             const Theme& theme) const {
    const auto& style = theme.Resolve(*this);
    DrawCaption(renderer, theme, CaptionColor(style.text, style.textDisabled), m_horizontalAlignment,
                m_verticalAlignment);
}

void Button::DrawCaption(graphics::Renderer2D& renderer, const Theme& theme, const Color color,
                         const HorizontalTextAlignment horizontal, const VerticalTextAlignment vertical) const {
    m_lastFit = {};
    if (m_text.empty()) return;
    const auto& style = theme.Resolve(*this);
    int fontSize = m_fontSize > 0 ? m_fontSize : style.fontSize;
    const Rect textArea = CaptionArea();
    const std::string font = widgets::ControlFont(m_fontPath, style.font);
    m_lastFit.size = fontSize;
    // A caption with inline styles (a Story choice option's [b], [i], [u],
    // [s], [color], [size]) is drawn styled, never with its tags showing.
    if (m_text.find('[') != std::string::npos) {
        auto parsed = text::ParseRubyMarkup(m_text);
        if (!parsed.runs.empty()) {
            if (m_fit.Active()) {
                const auto runs = widgets::RunsOver(parsed.runs, parsed.plain.size());
                m_lastFit = m_fitCache.Get(parsed.plain, font, fontSize, {textArea.w, textArea.h}, m_fit, 1, [&] {
                    return FitRunText(renderer, parsed.plain, runs,
                                      [&](const std::vector<text::TextRun>& at, const int size) {
                                          return widgets::FontRuns(at, font, size);
                                      },
                                      fontSize, {textArea.w, textArea.h}, m_fit, true);
                });
                fontSize = m_lastFit.size;
                if (m_lastFit.Cut()) {
                    parsed.runs = RunsBefore(runs, m_lastFit.cut, m_lastFit.ShownBytes());
                    parsed.plain = WithEllipsis(parsed.plain, m_lastFit);
                }
            }
            widgets::DrawStyledCaption(renderer, parsed, textArea, font, fontSize, color, horizontal);
            return;
        }
    }
    if (!m_fit.Active()) {
        renderer.DrawTextInRect(m_text, textArea, font, fontSize, color, widgets::Horizontal(horizontal),
                                widgets::Vertical(vertical), false);
        return;
    }
    // A caption with a policy wraps unless it is held to one line, broken
    // where the fit measured it.
    const bool wrap = m_fit.maxLines != 1;
    m_lastFit = m_fitCache.Get(m_text, font, fontSize, {textArea.w, textArea.h}, m_fit, wrap ? 2 : 0, [&] {
        return FitPlainText(renderer, m_text, font, fontSize, {textArea.w, textArea.h}, m_fit, wrap);
    });
    fontSize = m_lastFit.size;
    const std::string& shown = m_fitCache.Shown([&] {
        const std::string cut = WithEllipsis(m_text, m_lastFit);
        return wrap ? ReflowLines(renderer, cut, font, fontSize, textArea.w) : cut;
    });
    renderer.DrawTextInRect(shown, textArea, font,
                            fontSize, color, widgets::Horizontal(horizontal),
                            widgets::Vertical(vertical), false, 255, 0, {0, 0, 0, 255}, wrap);
}

Vec2 IconButton::MeasureOverride(Vec2) {
    return {44.0f, 44.0f};
}
void IconButton::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    Color color = Enabled() ? style.text : style.textDisabled;
    if (Hovered() && Enabled()) color = style.focused.border;
    renderer.DrawTextInRect(Text(), LayoutRect(), style.font, style.fontSize, color,
                            graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center,
                            false);
}

void TextureButton::DrawSelf(graphics::Renderer2D& renderer,
                             const Theme& theme) {
    const std::string* path = &m_normalPath;
    if (!Enabled() && !m_disabledPath.empty()) path = &m_disabledPath;
    else if (Pressed() && !m_pressedPath.empty()) path = &m_pressedPath;
    else if ((Hovered() || FocusVisible()) && !m_hoverPath.empty()) path = &m_hoverPath;
    if (!path->empty()) {
        if (NineSlice())
            renderer.DrawNinePatch(*path, LayoutRect(), m_patchMargins, true,
                                   Enabled() ? 255 : 128, m_patchScale);
        else
            renderer.DrawImageInRect(*path, LayoutRect(), widgets::ToScaleMode(m_scaleMode),
                                     graphics::HorizontalAlignment::Center,
                                     graphics::VerticalAlignment::Center,
                                     Enabled() ? 255 : 128);
        DrawTextContent(renderer, theme);
        return;
    }
    Button::DrawSelf(renderer, theme);
}

void TextureButton::CollectImageDependencies(std::vector<std::string>& paths) const {
    for (const auto* path : {&m_normalPath, &m_hoverPath, &m_pressedPath,
                             &m_disabledPath})
        if (!path->empty()) paths.push_back(*path);
}

}  // namespace px::ui
