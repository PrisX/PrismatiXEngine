// Helpers shared by the widget sources (Widgets.cpp, WidgetsMedia.cpp,
// WidgetsInputs.cpp and WidgetsText.cpp); not part of the UI interface.
#pragma once

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/Theme.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <vector>

namespace px::ui::widgets {

inline const StyleBox& StateBox(const Control& control, const ControlStyle& style) {
    if (!control.Enabled()) return style.disabled;
    if (control.Pressed()) return style.pressed;
    if (control.Focused()) return style.focused;
    if (control.Hovered()) return style.hover;
    return style.normal;
}

// The font a control draws with: its own, else the theme's; a style suffix
// alone ("|b") is the theme font in that style.
inline std::string ControlFont(const std::string& own, const std::string& theme) {
    if (own.empty()) return theme;
    return own.front() == '|' ? theme + own : own;
}

// Resolves inline style runs against the control's font and size. An empty
// base font stays empty (plus a "|b"/"|i" suffix) for the UI context to fill
// with the theme font.
inline std::vector<text::TextFontRun> FontRuns(const std::vector<text::TextRun>& runs,
                                        const std::string& baseFont, const int baseSize,
                                        const float lineHeight = 0.0f) {
    std::vector<text::TextFontRun> resolved;
    resolved.reserve(runs.size());
    for (const auto& run : runs) {
        const int size = run.style.size > 0 ? run.style.size : baseSize;
        resolved.push_back({run.byteStart, run.byteLength,
                            text::StyledFontPath(run.style.font.empty() ? baseFont : run.style.font,
                                                 run.style.bold, run.style.italic),
                            std::max(1, static_cast<int>(std::lround(
                                static_cast<float>(size) * run.style.scale))), lineHeight});
    }
    return resolved;
}

// Inline runs over `length` bytes of text, or one run in the control's own
// style when the text has none (a ruby line). The last run is extended over
// text the runs were not parsed for.
inline std::vector<text::TextRun> RunsOver(const std::vector<text::TextRun>& runs,
                                    const std::size_t length) {
    if (runs.empty()) return {text::TextRun{0, length, {}}};
    auto result = runs;
    auto& last = result.back();
    if (last.byteStart + last.byteLength < length) last.byteLength = length - last.byteStart;
    return result;
}


// A caption with inline style runs, wrapped to the area and centred in it
// vertically: each run in its font, size and colour on a shared baseline,
// with [u] and [s] lines (WidgetsText.cpp).
// `plainInk`: every run in `color`, its own [color] ignored (a shadow).
void DrawStyledCaption(graphics::Renderer2D& renderer, const text::RichText& parsed, Rect area,
                       const std::string& font, int size, Color color, HorizontalTextAlignment alignment,
                       bool plainInk = false);

inline void DrawBox(graphics::Renderer2D& renderer, Rect area, const StyleBox& box) {
    renderer.DrawRoundedRect(area, box.cornerRadius, box.background);
    if (box.borderWidth <= 0.0f) return;
    if (box.cornerRadius > 0.5f) renderer.DrawRoundedBorder(area, box.borderWidth, box.cornerRadius, box.border);
    else
        renderer.DrawBorder(area, box.borderWidth, box.cornerRadius, box.border);
}

inline graphics::HorizontalAlignment Horizontal(HorizontalTextAlignment value) {
    switch (value) {
        case HorizontalTextAlignment::Center:
            return graphics::HorizontalAlignment::Center;
        case HorizontalTextAlignment::Right:
            return graphics::HorizontalAlignment::Right;
        default:
            return graphics::HorizontalAlignment::Left;
    }
}
inline graphics::VerticalAlignment Vertical(VerticalTextAlignment value) {
    switch (value) {
        case VerticalTextAlignment::Center:
            return graphics::VerticalAlignment::Center;
        case VerticalTextAlignment::Bottom:
            return graphics::VerticalAlignment::Bottom;
        default:
            return graphics::VerticalAlignment::Top;
    }
}

inline graphics::ContentScaleMode ToScaleMode(TextureScaleMode value) {
    switch (value) {
        case TextureScaleMode::Fit:
            return graphics::ContentScaleMode::Fit;
        case TextureScaleMode::Fill:
            return graphics::ContentScaleMode::Fill;
        case TextureScaleMode::Original:
            return graphics::ContentScaleMode::Original;
        default:
            return graphics::ContentScaleMode::Stretch;
    }
}

}  // namespace px::ui::widgets
