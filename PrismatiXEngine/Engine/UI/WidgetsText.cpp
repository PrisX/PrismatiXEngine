// The text widgets: LineEdit, RichTextLabel and TextEdit, with their
// grapheme-aware cursor and selection helpers.
#include "Engine/UI/Widgets.h"
#include "Engine/UI/WidgetsInternal.h"
#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Text/GlyphEffects.h"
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

namespace {

std::size_t RunAt(const std::vector<text::TextRun>& runs, const std::size_t byte) {
    const auto found = std::upper_bound(runs.begin(), runs.end(), byte,
                                        [](const std::size_t value, const text::TextRun& run) {
                                            return value < run.byteStart;
                                        });
    return found == runs.begin() ? 0 : static_cast<std::size_t>(found - runs.begin() - 1);
}

std::size_t PreviousGrapheme(std::string_view value, std::size_t cursor) {
    const auto boundaries = text::GraphemeBoundaries(value);
    const auto found = std::lower_bound(boundaries.begin(), boundaries.end(), cursor);
    return found == boundaries.begin() ? 0 : *(found - 1);
}
std::size_t NextGrapheme(std::string_view value, std::size_t cursor) {
    const auto boundaries = text::GraphemeBoundaries(value);
    const auto found = std::upper_bound(boundaries.begin(), boundaries.end(), cursor);
    return found == boundaries.end() ? value.size() : *found;
}
std::size_t SnapGrapheme(std::string_view value, std::size_t cursor) {
    cursor = std::min(cursor, value.size());
    const auto boundaries = text::GraphemeBoundaries(value);
    const auto found = std::lower_bound(boundaries.begin(), boundaries.end(), cursor);
    if (found == boundaries.end()) return value.size();
    if (*found == cursor || found == boundaries.begin()) return *found;
    const auto previous = *std::prev(found);
    return cursor - previous <= *found - cursor ? previous : *found;
}
bool ParseByteRange(std::string_view value, std::size_t& start,
                    std::size_t& end) {
    const auto separator = value.find(':');
    if (separator == std::string_view::npos) return false;
    const auto parse = [](std::string_view part, std::size_t& output) {
        if (part.empty()) return false;
        const auto result = std::from_chars(part.data(), part.data() + part.size(),
                                            output);
        return result.ec == std::errc{} && result.ptr == part.data() + part.size();
    };
    return parse(value.substr(0, separator), start) &&
           parse(value.substr(separator + 1), end);
}
bool ParseByteOffset(std::string_view value, std::size_t& output) {
    if (value.empty()) return false;
    const auto result = std::from_chars(value.data(), value.data() + value.size(),
                                        output);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size();
}
void DrawSelection(graphics::Renderer2D& renderer,
                   const text::TextLayout& layout, const Vec2 origin,
                   const std::size_t start, const std::size_t end) {
    if (start >= end) return;
    for (const auto& cluster : layout.Clusters()) {
        const std::size_t clusterEnd = cluster.byteStart + cluster.byteLength;
        if (clusterEnd <= start || cluster.byteStart >= end) continue;
        renderer.DrawRect({origin.x + cluster.bounds.x,
                           origin.y + cluster.bounds.y,
                           cluster.bounds.w, cluster.bounds.h},
                          {70, 120, 210, 125});
    }
}

}  // namespace

LineEdit::LineEdit(std::string text, std::string name)
    : Control(std::move(name)),
      m_text(std::move(text)),
      m_cursor(m_text.size()),
      m_selectionAnchor(m_cursor) {
    SetFocusMode(FocusMode::All);
}
void LineEdit::SetSelectionBytes(const std::size_t start,
                                 const std::size_t end) {
    m_selectionAnchor = SnapGrapheme(m_text, start);
    m_cursor = SnapGrapheme(m_text, end);
}
void LineEdit::MoveCaret(const std::size_t value, const bool extend) {
    const std::size_t next = SnapGrapheme(m_text, value);
    if (!extend) m_selectionAnchor = next;
    m_cursor = next;
}
bool LineEdit::DeleteSelection() {
    const std::size_t start = SelectionStartByteOffset();
    const std::size_t end = SelectionEndByteOffset();
    if (start == end) return false;
    m_text.erase(start, end - start);
    m_cursor = m_selectionAnchor = start;
    return true;
}
void LineEdit::SetCaretFromPoint(const Vec2 point, const bool extend) {
    const auto layout = MeasureTextLayout(m_text, m_fontSize);
    const std::size_t target = layout
        ? layout->ByteOffsetAt({point.x - LayoutRect().x - m_textOffset.x,
                                point.y - LayoutRect().y - m_textOffset.y})
        : m_text.size();
    MoveCaret(target, extend);
    m_caretClock = 0.0f;
}
void LineEdit::InsertText(const std::string_view value) {
    (void)DeleteSelection();
    std::string inserted(value);
    // One line: a pasted line break ends the text.
    if (const auto end = inserted.find_first_of("\r\n"); end != std::string::npos) inserted.resize(end);
    if (m_maxLength > 0) {
        // Grapheme clusters, so a combined emoji or a decomposed kana counts once.
        // Boundaries list 0 and the end, so N clusters have N + 1 entries.
        const std::size_t have = text::GraphemeBoundaries(m_text).size() - 1;
        const std::size_t room = have >= m_maxLength ? 0 : m_maxLength - have;
        const auto boundaries = text::GraphemeBoundaries(inserted);
        if (boundaries.size() - 1 > room)
            inserted.resize(room == 0 ? 0 : boundaries[room]);
    }
    m_caretClock = 0.0f;
    if (inserted.empty()) return;
    m_text.insert(m_cursor, inserted);
    m_cursor += inserted.size();
    m_selectionAnchor = m_cursor;
    InvalidateLayout();
    EmitSignal("textChanged", {{"text", m_text}});
}
void LineEdit::Update(const float deltaSeconds) {
    Control::Update(deltaSeconds);
    if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f)
        m_caretClock = std::fmod(m_caretClock + deltaSeconds, 1.06f);
}
Rect LineEdit::CaretRect() const {
    const Rect area = LayoutRect();
    return {area.x + m_textOffset.x + m_caret.x, area.y + m_textOffset.y,
            1.0f, m_lineHeight};
}
void LineEdit::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::PointerDown) {
        SetCaretFromPoint(event.position, event.shift);
        m_pointerSelecting = true;
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::PointerMove && m_pointerSelecting) {
        SetCaretFromPoint(event.position, true);
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::PointerUp ||
        event.type == UIEventType::FocusLost)
        m_pointerSelecting = false;
    if (event.type == UIEventType::TextInput) {
        InsertText(event.text);
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::Activate) {
        EmitSignal("submitted", {{"text", m_text}});
        if (m_submitted) m_submitted(m_text);
        event.handled = true;
        return;
    }
    // Escape (or a gamepad's cancel button) arrives as Cancel.
    if (event.type == UIEventType::Cancel) {
        if (!m_cancelled) return;
        EmitSignal("cancelled");
        m_cancelled();
        event.handled = true;
        return;
    }
    if (event.type != UIEventType::KeyDown) return;
    bool changed = false;
    m_caretClock = 0.0f;
    if (event.control && event.key == SDL_SCANCODE_A) {
        SetSelectionBytes(0, m_text.size());
    } else if (event.control && event.key == SDL_SCANCODE_C) {
        if (SelectionStartByteOffset() != SelectionEndByteOffset())
            (void)SDL_SetClipboardText(m_text.substr(SelectionStartByteOffset(),
                SelectionEndByteOffset() - SelectionStartByteOffset()).c_str());
    } else if (event.control && event.key == SDL_SCANCODE_V) {
        if (char* clipboard = SDL_GetClipboardText()) {
            const std::string pasted(clipboard);
            SDL_free(clipboard);
            InsertText(pasted);
        }
    } else if (event.key == SDL_SCANCODE_BACKSPACE) {
        changed = DeleteSelection();
        if (!changed && m_cursor > 0) {
            const auto previous = PreviousGrapheme(m_text, m_cursor);
            m_text.erase(previous, m_cursor - previous);
            m_cursor = m_selectionAnchor = previous;
            changed = true;
        }
    } else if (event.key == SDL_SCANCODE_DELETE) {
        changed = DeleteSelection();
        if (!changed && m_cursor < m_text.size()) {
            const auto next = NextGrapheme(m_text, m_cursor);
            m_text.erase(m_cursor, next - m_cursor);
            m_selectionAnchor = m_cursor;
            changed = true;
        }
    } else if (event.key == SDL_SCANCODE_LEFT) {
        if (!event.shift && SelectionStartByteOffset() != SelectionEndByteOffset())
            MoveCaret(SelectionStartByteOffset(), false);
        else
            MoveCaret(PreviousGrapheme(m_text, m_cursor), event.shift);
    } else if (event.key == SDL_SCANCODE_RIGHT) {
        if (!event.shift && SelectionStartByteOffset() != SelectionEndByteOffset())
            MoveCaret(SelectionEndByteOffset(), false);
        else
            MoveCaret(NextGrapheme(m_text, m_cursor), event.shift);
    } else if (event.key == SDL_SCANCODE_HOME) {
        MoveCaret(0, event.shift);
    } else if (event.key == SDL_SCANCODE_END) {
        MoveCaret(m_text.size(), event.shift);
    } else {
        return;
    }
    if (changed) {
        InvalidateLayout();
        EmitSignal("textChanged", {{"text", m_text}});
    }
    event.handled = true;
}
AccessibilitySemantics LineEdit::DescribeAccessibility() const {
    auto semantics = Control::DescribeAccessibility();
    text::TextLayout layout = MeasureTextLayout(m_text, m_fontSize)
                                  .value_or(text::TextLayout(m_text, "und", {}, {}));
    semantics.text = AccessibilityTextSemantics{
        .layout = std::move(layout),
        .origin = m_textOffset,
        .caretByteOffset = m_cursor,
        .selectionStartByteOffset = SelectionStartByteOffset(),
        .selectionEndByteOffset = SelectionEndByteOffset(),
        .editable = true,
        .multiline = false,
    };
    semantics.actions.emplace_back("setCaret");
    semantics.actions.emplace_back("setSelection");
    return semantics;
}
bool LineEdit::PerformAccessibilityAction(const std::string_view action,
                                          const std::string_view value) {
    if (!Enabled() || !IsVisibleInTree()) return false;
    if (action == "setValue") {
        SetText(std::string(value));
        EmitSignal("textChanged", {{"text", m_text}});
        return true;
    }
    if (action == "setCaret") {
        std::size_t offset = 0;
        if (!ParseByteOffset(value, offset) || offset > m_text.size()) return false;
        MoveCaret(offset, false);
        return true;
    }
    if (action == "setSelection") {
        std::size_t start = 0, end = 0;
        if (!ParseByteRange(value, start, end) || start > m_text.size() ||
            end > m_text.size()) return false;
        SetSelectionBytes(start, end);
        return true;
    }
    if (action == "copyText") {
        std::size_t start = 0, end = 0;
        if (!ParseByteRange(value, start, end) || start > end ||
            end > m_text.size()) return false;
        return SDL_SetClipboardText(
            m_text.substr(start, end - start).c_str());
    }
    if (action == "pasteText") {
        std::size_t offset = 0;
        if (!ParseByteOffset(value, offset) || offset > m_text.size()) return false;
        char* clipboard = SDL_GetClipboardText();
        if (!clipboard) return false;
        const std::string inserted(clipboard);
        SDL_free(clipboard);
        m_text.insert(offset, inserted);
        m_cursor = m_selectionAnchor = offset + inserted.size();
        InvalidateLayout();
        EmitSignal("textChanged", {{"text", m_text}});
        return true;
    }
    if (action == "submit") {
        UIEvent event{.type = UIEventType::Activate};
        HandleEvent(event);
        return event.handled;
    }
    return Control::PerformAccessibilityAction(action, value);
}
Vec2 LineEdit::MeasureOverride(Vec2) {
    return {220, 44};
}
void LineEdit::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    m_themeFontSize = style.fontSize;
    const Rect area = LayoutRect();
    // An authored box (corner radius, border...) has been drawn by Control;
    // focus then shows as a ring in the focus colour over it.
    const auto& box = GetBoxDecoration();
    if (!box) widgets::DrawBox(renderer, area, widgets::StateBox(*this, style));
    const int size = EffectiveFontSize();
    const Color textColor = m_textColor.value_or(style.text);
    const bool placeholder = m_text.empty();
    Color hint = m_textColor ? textColor : style.textDisabled;
    if (m_textColor) hint.a = static_cast<std::uint8_t>(static_cast<float>(hint.a) * 0.42f);
    const auto layout = renderer.LayoutText(m_text, style.font, size);
    const auto hintLayout =
        renderer.LayoutText(placeholder ? m_placeholder : std::string(), style.font, size);
    // Side padding grows with the field, so a scaled-up field keeps its proportions.
    const float padding = std::clamp(area.h * 0.32f, 6.0f, 40.0f);
    const float lineHeight =
        std::max({layout.Size().y, hintLayout.Size().y, static_cast<float>(size) * 1.25f});
    const float inner = std::max(1.0f, area.w - padding * 2.0f);
    m_caret = layout.CaretPosition(m_cursor);
    // Scroll so the caret stays inside, never past the text's end.
    if (m_caret.x - m_scroll > inner) m_scroll = m_caret.x - inner;
    if (m_caret.x - m_scroll < 0.0f) m_scroll = m_caret.x;
    m_scroll = std::clamp(m_scroll, 0.0f, std::max(0.0f, layout.Size().x - inner + 1.0f));
    m_lineHeight = lineHeight;
    // Centred on the letters, as centred labels and buttons are; the caret
    // and selection follow the text. The hint and the typed text share the
    // reference, so the line does not move when typing starts.
    const float optical = renderer.OpticalCenterOffset(m_placeholder + m_text, style.font, size);
    m_textOffset = {padding - m_scroll, std::round((area.h - lineHeight) * 0.5f + optical)};
    const Vec2 origin{area.x + m_textOffset.x, area.y + m_textOffset.y};
    renderer.PushClip({area.x + padding * 0.5f, area.y, std::max(0.0f, area.w - padding), area.h});
    if (placeholder)
        renderer.DrawTextLayout(hintLayout, {area.x + padding, origin.y}, style.font, size, hint);
    else{
        DrawSelection(renderer, layout, origin, SelectionStartByteOffset(), SelectionEndByteOffset());
        renderer.DrawTextLayout(layout, origin, style.font, size, textColor);
    }
    // A blinking caret in the text colour, as tall as the line.
    if(Focused()&&m_caretClock<0.6f)
        renderer.DrawRect({std::round(origin.x + m_caret.x), origin.y,
                           std::max(1.0f, std::round(static_cast<float>(size) / 14.0f)), lineHeight},
                          textColor);
    renderer.PopClip();
    if (box && Focused()) {
        const Color ring = m_focusColor.value_or(style.focused.border);
        renderer.DrawRoundedBorder(area, std::max(1.0f, box->borderWidth), box->radius, ring);
    }
}

RichTextLabel::RichTextLabel(std::string markup, std::string name) : Label({}, std::move(name)) {
    SetWrap(true);
    SetMarkup(std::move(markup));
}
void RichTextLabel::SetMarkup(std::string markup) {
    if (m_markup == markup && Text() == m_markupPlain) return;
    auto parsed = text::ParseRubyMarkup(markup);
    m_markupPlain = parsed.plain;
    if (m_markup == markup && Text() == parsed.plain) return;
    m_markup = std::move(markup);
    m_ruby.clear();
    for (const auto& ruby : parsed.ruby)
        m_ruby.push_back({ruby.prefix, ruby.base, ruby.reading});
    if (m_runs.size() != parsed.runs.size() ||
        !std::equal(m_runs.begin(), m_runs.end(), parsed.runs.begin(),
                    [](const text::TextRun& a, const text::TextRun& b) {
                        return a.byteStart == b.byteStart && a.byteLength == b.byteLength &&
                               a.style == b.style;
                    }))
        InvalidateLayout();
    m_runs = std::move(parsed.runs);
    SetText(std::move(parsed.plain));
}
AccessibilitySemantics RichTextLabel::DescribeAccessibility() const {
    auto semantics = Label::DescribeAccessibility();
    const int wrap = m_vertical
                         ? std::max(1, static_cast<int>(LayoutRect().h))
                         : (Wrap() ? std::max(1, static_cast<int>(LayoutRect().w))
                                   : 0);
    const auto orientation = m_vertical ? text::TextOrientation::Vertical
                                        : text::TextOrientation::Horizontal;
    text::TextLayout layout = MeasureTextLayout(
        Text(), FontSize(), wrap, orientation, m_verticalRows)
                                  .value_or(text::TextLayout(
                                      Text(), "und", {}, {}, orientation));
    semantics.text = AccessibilityTextSemantics{.layout = std::move(layout)};
    if (m_vertical)
        semantics.text->origin.x =
            (LayoutRect().w - semantics.text->layout.Size().x) * 0.5f;
    return semantics;
}
Vec2 RichTextLabel::MeasureOverride(const Vec2 available) {
    if (UsesRunLayout()) {
        const int wrap =
            Wrap() && available.x > 0.0f ? std::max(1, static_cast<int>(std::floor(available.x))) : 0;
        if (const auto layout = MeasureTextRuns(
                Text(), widgets::FontRuns(widgets::RunsOver(m_runs, Text().size()), FontPath(), FontSize(), m_lineHeight), wrap))
            return layout->Size();
    }
    if (!m_vertical) return Label::MeasureOverride(available);
    const int height = available.y > 0.0f ? std::max(1, static_cast<int>(std::floor(available.y))) : 0;
    if (const auto layout =
            MeasureTextLayout(Text(), FontSize(), height, text::TextOrientation::Vertical, m_verticalRows))
        return layout->Size();
    return Label::MeasureOverride(available);
}
void RichTextLabel::SetLayoutReferenceMarkup(const std::string_view markup) {
    if (markup == m_referenceMarkup && LayoutReference() == m_referencePlain) return;
    auto parsed = text::ParseRubyMarkup(markup);
    m_referenceRuns = std::move(parsed.runs);
    m_referenceMarkup = markup;
    m_referencePlain = parsed.plain;
    SetLayoutReference(std::move(parsed.plain));
}

FittedText RichTextLabel::FitRich(graphics::Renderer2D& renderer, const std::string& font, const int size,
                                  const bool runLayout) {
    const Rect area = LayoutRect();
    const Vec2 box{area.w, area.h};
    if (runLayout) {
        // While a typewriter reveals the line, the fit is the whole line's.
        const std::string& reference = LayoutReference();
        const bool prefix = reference.size() > Text().size() && reference.compare(0, Text().size(), Text()) == 0;
        const std::string& laid = prefix ? reference : Text();
        const auto runs = widgets::RunsOver(prefix && !m_referenceRuns.empty() ? m_referenceRuns : m_runs, laid.size());
        const float rubyExtent = m_ruby.empty() ? 0.0f : static_cast<float>(std::max(8, size / 2));
        const std::uint64_t variant = 4u | (Wrap() ? 1u : 0u) |
                                      (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(m_lineHeight)) << 8);
        return m_fitCache.Get(laid, font, size, box, m_fit, variant, [&] {
            return FitRunText(renderer, laid, runs,
                              [&](const std::vector<text::TextRun>& at, const int fontSize) {
                                  return widgets::FontRuns(at, font, fontSize, m_lineHeight);
                              },
                              size, box, m_fit, Wrap(), rubyExtent);
        });
    }
    // Vertical text: columns from right to left, each as tall as the box; a
    // column is a line.
    const int column = std::max(1, static_cast<int>(std::floor(area.h)));
    return m_fitCache.Get(Text(), font, size, box, m_fit, 8u + m_verticalRows, [&] {
        return FitText(Text(), size, box, m_fit, [&](const std::size_t end, const bool ellipsis, const int at) {
            std::string candidate = Text().substr(0, end);
            if (ellipsis) candidate += kTextEllipsis;
            const auto layout = renderer.LayoutText(candidate, font, at, column, text::TextOrientation::Vertical,
                                                    m_verticalRows);
            auto block = BlockOf(layout);
            block.height = 0.0f;
            return block;
        });
    });
}

void RichTextLabel::DrawSelf(graphics::Renderer2D& renderer,
                             const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    int baseSize = FontSize() > 0 ? FontSize() : style.fontSize;
    const std::string font = widgets::ControlFont(FontPath(), style.font);
    const std::string& reference = LayoutReference();
    const bool typingStyled = !m_vertical && !m_referenceRuns.empty() &&
                              reference.size() > Text().size() &&
                              reference.compare(0, Text().size(), Text()) == 0;
    const bool runLayout = UsesRunLayout() || typingStyled;
    m_lastFit = FittedText{baseSize};
    if (m_fit.Active() && !Text().empty()) {
        if (runLayout || m_vertical) {
            m_lastFit = FitRich(renderer, font, baseSize, runLayout);
        } else {
            // Plain text fits as a Label's (Label::DrawSelf asks the same, cached).
            const bool typing = reference.size() > Text().size() && reference.compare(0, Text().size(), Text()) == 0;
            m_lastFit = FitWhole(renderer, typing ? reference : Text(), font, baseSize,
                                 {LayoutRect().w - 2.0f * static_cast<float>(OutlineSize()), LayoutRect().h});
        }
        baseSize = m_lastFit.size;
    }
    // A typewriter still in the plain start of a styled line lays it out as
    // the styled line it becomes, so nothing moves when the styles begin.
    // The end of the shown text (its last glyph's box), measured again only
    // when the text, its size or the box changes.
    if (m_vertical || Text().empty()) {
        m_textEnd.reset();
        m_textEndKey.clear();
    } else {
        const Rect area = LayoutRect();
        std::string key = Text();
        key += '\0' + font + '\0' + std::to_string(baseSize) + '\0' + std::to_string(area.w) + '\0' +
               std::to_string(area.x) + '\0' + std::to_string(area.y) + (Wrap() ? "w" : "");
        if (key != m_textEndKey) {
            m_textEndKey = std::move(key);
            m_textEnd.reset();
            const auto styleRuns = widgets::RunsOver(m_runs, Text().size());
            const auto runs = widgets::FontRuns(styleRuns, font, baseSize, m_lineHeight);
            const int wrapWidth = Wrap() ? std::max(1, static_cast<int>(std::floor(area.w))) : 0;
            const auto measured = renderer.LayoutTextRuns(Text(), runs, wrapWidth);
            for (auto cluster = measured.Clusters().rbegin(); cluster != measured.Clusters().rend(); ++cluster)
                if (cluster->bounds.w > 0.0f) {
                    m_textEnd = Rect{area.x + cluster->bounds.x + cluster->bounds.w, area.y + cluster->bounds.y,
                                     0.0f, cluster->bounds.h};
                    break;
                }
        }
    }
    if (runLayout) {
        DrawStyled(renderer, theme, baseSize, m_lastFit);
        return;
    }
    if (!m_vertical) {
        Label::DrawSelf(renderer, theme);
        return;
    }
    const std::string shown = WithEllipsis(Text(), m_lastFit);
    const auto layout = renderer.LayoutText(
        shown, font, baseSize,
        std::max(1, static_cast<int>(std::floor(LayoutRect().h))),
        text::TextOrientation::Vertical, m_verticalRows);
    // The column sits centred across the label; down it, where the label's
    // vertical alignment puts it. Its colour is the authored one, as for
    // horizontal text.
    float top = LayoutRect().y;
    if (VerticalAlignment() == VerticalTextAlignment::Center)
        top += std::max(0.0f, (LayoutRect().h - layout.Size().y) * 0.5f);
    else if (VerticalAlignment() == VerticalTextAlignment::Bottom)
        top += std::max(0.0f, LayoutRect().h - layout.Size().y);
    const Vec2 origin{LayoutRect().x +
                          (LayoutRect().w - layout.Size().x) * 0.5f,
                      top};
    const Color color = HasColor() ? GetColor() : (Enabled() ? style.text : style.textDisabled);
    renderer.PushClip(LayoutRect());
    renderer.DrawTextLayout(layout, origin, font, baseSize, color);
    for (const auto& ruby : m_ruby) {
        if (m_lastFit.Cut() && ruby.prefix.size() + ruby.base.size() > m_lastFit.cut) continue;
        const Rect base = layout.BoundsForRange(ruby.prefix.size(),
                                                ruby.base.size());
        const int rubySize = std::max(8, baseSize / 2);
        const auto rubyLayout = renderer.LayoutText(
            ruby.reading, font, rubySize, 0,
            text::TextOrientation::Vertical);
        renderer.DrawTextLayout(rubyLayout,
                                {origin.x + base.x + base.w,
                                 origin.y + base.y},
                                font, rubySize, color);
    }
    renderer.PopClip();
}

// Inline styles and ruby: each run is drawn in its own font, size and colour
// on a shared baseline, then ruby readings above their bases at half the
// base's run size. While a typewriter shows a prefix of the line, the whole
// line is laid out and only the visible part drawn, so nothing moves to
// another line as it appears.
void RichTextLabel::DrawStyled(graphics::Renderer2D& renderer, const Theme& theme,
                               const int baseSize, const FittedText& fit) {
    m_linkAreas.clear();
    const auto& style = theme.Resolve(*this);
    const std::string baseFont = widgets::ControlFont(FontPath(), style.font);
    const Color baseColor = HasColor() ? GetColor() : (Enabled() ? style.text : style.textDisabled);
    const std::string& text = Text();
    const std::string& reference = LayoutReference();
    const bool prefix = reference.size() > text.size() &&
                        reference.compare(0, text.size(), text) == 0;
    const std::string* laidText = prefix ? &reference : &text;
    const std::string* visibleText = &text;
    auto styleRuns = widgets::RunsOver(prefix && !m_referenceRuns.empty() ? m_referenceRuns : m_runs,
                                       laidText->size());
    // Cut for the ellipsis: the line up to the cut and the ellipsis in the
    // style before it; a typewriter past the cut shows all of it.
    std::string cutText;
    if (fit.Cut()) {
        styleRuns = RunsBefore(styleRuns, fit.cut, fit.ShownBytes());
        cutText = WithEllipsis(*laidText, fit);
        laidText = &cutText;
        if (!prefix || text.size() >= fit.cut) visibleText = &cutText;
    }
    const std::string& laid = *laidText;
    const std::string& visible = *visibleText;
    const auto runs = widgets::FontRuns(styleRuns, baseFont, baseSize, m_lineHeight);
    const Rect area = LayoutRect();
    const int wrap = Wrap() ? std::max(1, static_cast<int>(std::floor(area.w))) : 0;
    const auto layout = renderer.LayoutTextRuns(laid, runs, wrap);
    Vec2 origin{area.x, area.y};
    // Centred on the letters of the base font, as plain labels are.
    if (VerticalAlignment() == VerticalTextAlignment::Center)
        origin.y += (area.h - layout.Size().y) * 0.5f +
                    renderer.OpticalCenterOffset(laid, baseFont, baseSize);
    else if (VerticalAlignment() == VerticalTextAlignment::Bottom)
        origin.y += area.h - layout.Size().y;
    // Lines align on their own width, as SDL_ttf aligns wrapped lines.
    std::vector<float> lineShift;
    for (const auto& cluster : layout.Clusters()) {
        const auto line = static_cast<std::size_t>(cluster.line);
        if (lineShift.size() <= line) lineShift.resize(line + 1, 0.0f);
        lineShift[line] = std::max(lineShift[line], cluster.bounds.x + cluster.bounds.w);
    }
    for (float& shift : lineShift) {
        shift = HorizontalAlignment() == HorizontalTextAlignment::Center ? (area.w - shift) * 0.5f
              : HorizontalAlignment() == HorizontalTextAlignment::Right ? area.w - shift : 0.0f;
    }
    const auto shiftOf = [&](const int line) {
        return static_cast<std::size_t>(line) < lineShift.size()
            ? lineShift[static_cast<std::size_t>(line)] : 0.0f;
    };
    const float rubyExtent = static_cast<float>(std::max(8, baseSize / 2));
    const float edge = static_cast<float>(OutlineSize());
    // Effects apply to every run; a run with its own [color] keeps it
    // instead of the gradient, which spans the label's box.
    auto effects = TextEffects(baseSize);
    effects.gradientLeft = area.x;
    effects.gradientRight = area.x + area.w;
    auto runEffects = [&](const std::size_t run) {
        auto value = effects;
        if (styleRuns[run].style.color) value.gradient = false;
        return value;
    };
    const auto& clusters = layout.Clusters();
    // Text tags that move or fade glyphs ([wave], an extension's textTags)
    // draw their run glyph by glyph; `i` counts a run's glyphs in order.
    const auto& glyphEffects = text::GlyphEffectRegistry::Global();
    std::vector<int> glyphCount(styleRuns.size(), 0);
    std::vector<int> nextGlyph(styleRuns.size(), 0);
    bool moving = false;
    for (std::size_t index = 0; index < styleRuns.size(); ++index)
        moving = moving || (!styleRuns[index].style.effect.empty() && glyphEffects.Has(styleRuns[index].style.effect));
    double now = 0.0;
    if (moving) {
        // `t` is seconds since this text appeared: the line, not the typewriter step.
        const double clock = glyphEffects.Now();
        const std::string& key = m_referenceMarkup.empty() ? m_markup : m_referenceMarkup;
        if (key != m_glyphClockKey) {
            m_glyphClockKey = key;
            m_glyphClockStart = clock;
        }
        now = clock - m_glyphClockStart;
        for (const auto& cluster : clusters)
            if (laid.compare(cluster.byteStart, 1, "\n") != 0) ++glyphCount[RunAt(styleRuns, cluster.byteStart)];
    }
    // Moving glyphs may leave the box by their offset; the clip allows it.
    const float slack = moving ? static_cast<float>(baseSize) : 0.0f;
    renderer.PushClip({area.x - edge - slack, area.y - rubyExtent - edge - slack,
                       area.w + (edge + slack) * 2.0f, area.h + rubyExtent + (edge + slack) * 2.0f});
    for (std::size_t first = 0; first < clusters.size();) {
        if (clusters[first].byteStart >= visible.size()) {
            ++first;
            continue;
        }
        const std::size_t run = RunAt(styleRuns, clusters[first].byteStart);
        // The whole run on this line is drawn, with only its shown part
        // revealed: the piece is rasterized once, not once per character.
        std::size_t last = first;
        while (last + 1 < clusters.size() && clusters[last + 1].line == clusters[first].line &&
               RunAt(styleRuns, clusters[last + 1].byteStart) == run)
            ++last;
        const auto& head = clusters[first];
        const std::size_t end = clusters[last].byteStart + clusters[last].byteLength;
        std::string piece = laid.substr(head.byteStart, end - head.byteStart);
        std::erase(piece, '\n');
        std::size_t reveal = std::string::npos;
        if (end > visible.size()) {
            std::string shown = laid.substr(head.byteStart, visible.size() - head.byteStart);
            std::erase(shown, '\n');
            reveal = shown.size();
        }
        if (!piece.empty() && run < runs.size()) {
            const float width = clusters[last].bounds.x + clusters[last].bounds.w - head.bounds.x;
            const float left = origin.x + shiftOf(head.line) + head.bounds.x;
            const bool hoveredLink = !styleRuns[run].style.link.empty() && styleRuns[run].style.link == m_hoveredLink;
            // A link without a [color] of its own reads as a link: a light
            // blue (5.4:1 on the stock message window over a white picture,
            // AA) besides its underline, keeping the line's opacity.
            Color color = styleRuns[run].style.color.value_or(
                styleRuns[run].style.link.empty() ? baseColor : Color{140, 200, 255, baseColor.a});
            // A link under the pointer lights up toward white.
            if (hoveredLink)
                color = {static_cast<std::uint8_t>(color.r + (255 - color.r) / 2),
                         static_cast<std::uint8_t>(color.g + (255 - color.g) / 2),
                         static_cast<std::uint8_t>(color.b + (255 - color.b) / 2), color.a};
            const auto& effect = styleRuns[run].style.effect;
            if (!effect.empty() && glyphEffects.Has(effect)) {
                for (std::size_t index = first; index <= last; ++index) {
                    const auto& cluster = clusters[index];
                    if (cluster.byteStart >= visible.size()) break;
                    std::string glyph = laid.substr(cluster.byteStart, cluster.byteLength);
                    std::erase(glyph, '\n');
                    if (glyph.empty()) continue;
                    const auto state = glyphEffects.Evaluate(effect, styleRuns[run].style.effectArguments,
                                                             nextGlyph[run]++, glyphCount[run], now)
                                           .value_or(text::GlyphState{});
                    const auto opacity = static_cast<std::uint8_t>(std::lround(255.0f * state.alpha));
                    if (opacity == 0) continue;
                    renderer.DrawTextInRect(glyph,
                        {origin.x + shiftOf(cluster.line) + cluster.bounds.x + state.x,
                         origin.y + cluster.bounds.y + state.y,
                         cluster.bounds.w + static_cast<float>(runs[run].size), cluster.bounds.h},
                        runs[run].fontPath, runs[run].size, color,
                        graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Top, false,
                        opacity, OutlineSize(), OutlineColor(), false, {}, runEffects(run));
                }
            } else {
                renderer.DrawTextInRect(piece,
                    {left, origin.y + head.bounds.y,
                     width + static_cast<float>(runs[run].size), head.bounds.h},
                    runs[run].fontPath, runs[run].size, color,
                    graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Top, false,
                    255, OutlineSize(), OutlineColor(), false, {}, runEffects(run), reveal);
            }
            // [u], [s] and [link]: a line under or through what is shown.
            const auto& runStyle = styleRuns[run].style;
            if (runStyle.underline || runStyle.strike || !runStyle.link.empty()) {
                const float shown = reveal == std::string::npos ? width
                    : renderer.MeasureText(piece.substr(0, reveal), runs[run].fontPath, runs[run].size).x;
                const float thickness = std::max(1.0f, std::round(static_cast<float>(runs[run].size) / 16.0f));
                const float top = origin.y + head.bounds.y;
                if (runStyle.underline && shown > 0.0f)
                    renderer.DrawRect({left, std::round(top + head.bounds.h * 0.92f), shown,
                                       hoveredLink ? thickness * 2.0f : thickness}, color);
                if (runStyle.strike && shown > 0.0f)
                    renderer.DrawRect({left, std::round(top + head.bounds.h * 0.55f), shown, thickness}, color);
                if (!runStyle.link.empty() && shown > 0.0f)
                    m_linkAreas.push_back({{left, top, shown, head.bounds.h}, runStyle.link});
            }
        }
        first = last + 1;
    }
    // Where the last reading on each line ends: a reading wider than its base
    // (ちゅう over 注) moves right rather than run into the one before it.
    std::vector<float> readingEnd;
    for (const auto& ruby : m_ruby) {
        // A typewriter reveal shows a prefix of the text; a reading is drawn
        // only once its whole base is visible.
        if (ruby.prefix.size() + ruby.base.size() > visible.size()) continue;
        if (fit.Cut() && ruby.prefix.size() + ruby.base.size() > fit.cut) continue;
        const Rect base = layout.BoundsForRange(ruby.prefix.size(), ruby.base.size());
        if (base.w <= 0.0f) continue;
        const std::size_t run = RunAt(styleRuns, ruby.prefix.size());
        if (run >= runs.size()) continue;
        const int rubySize = std::max(8, runs[run].size / 2);
        const Vec2 reading = renderer.MeasureText(ruby.reading, runs[run].fontPath, rubySize);
        int line = 0;
        for (const auto& cluster : clusters)
            if (cluster.byteStart == ruby.prefix.size()) {
                line = cluster.line;
                break;
            }
        float readingLeft = origin.x + shiftOf(line) + base.x + base.w * 0.5f - reading.x * 0.5f;
        const auto lineIndex = static_cast<std::size_t>(std::max(0, line));
        if (readingEnd.size() <= lineIndex) readingEnd.resize(lineIndex + 1, -1e9f);
        readingLeft = std::max(readingLeft, readingEnd[lineIndex] + 1.0f);
        readingEnd[lineIndex] = readingLeft + reading.x;
        renderer.DrawTextInRect(ruby.reading,
            {readingLeft,
             origin.y + base.y - static_cast<float>(rubySize), reading.x + 2.0f,
             static_cast<float>(rubySize) * 1.5f},
            runs[run].fontPath, rubySize, styleRuns[run].style.color.value_or(baseColor),
            graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Top, false,
            255, OutlineSize(), OutlineColor(), false, {}, runEffects(run));
    }
    renderer.PopClip();
}

void widgets::DrawStyledCaption(graphics::Renderer2D& renderer, const text::RichText& parsed, const Rect area,
                                const std::string& font, const int size, const Color color,
                                const HorizontalTextAlignment alignment, const bool plainInk) {
    const std::string& plain = parsed.plain;
    const auto styleRuns = RunsOver(parsed.runs, plain.size());
    const auto runs = FontRuns(styleRuns, font, size);
    const auto layout = renderer.LayoutTextRuns(plain, runs, std::max(1, static_cast<int>(std::floor(area.w))));
    std::vector<float> lineWidth;
    for (const auto& cluster : layout.Clusters()) {
        const auto line = static_cast<std::size_t>(cluster.line);
        if (lineWidth.size() <= line) lineWidth.resize(line + 1, 0.0f);
        lineWidth[line] = std::max(lineWidth[line], cluster.bounds.x + cluster.bounds.w);
    }
    const auto shiftOf = [&](const int line) {
        const float width = static_cast<std::size_t>(line) < lineWidth.size()
                                ? lineWidth[static_cast<std::size_t>(line)] : 0.0f;
        return alignment == HorizontalTextAlignment::Center ? (area.w - width) * 0.5f
             : alignment == HorizontalTextAlignment::Right ? area.w - width : 0.0f;
    };
    const Vec2 origin{area.x, area.y + (area.h - layout.Size().y) * 0.5f +
                                  renderer.OpticalCenterOffset(plain, font, size)};
    const auto runAt = [&](const std::size_t byte) {
        for (std::size_t index = 0; index < styleRuns.size(); ++index)
            if (byte >= styleRuns[index].byteStart && byte < styleRuns[index].byteStart + styleRuns[index].byteLength)
                return index;
        return styleRuns.size() - 1;
    };
    const auto& clusters = layout.Clusters();
    for (std::size_t first = 0; first < clusters.size();) {
        const std::size_t run = runAt(clusters[first].byteStart);
        std::size_t last = first;
        while (last + 1 < clusters.size() && clusters[last + 1].line == clusters[first].line &&
               runAt(clusters[last + 1].byteStart) == run)
            ++last;
        const auto& head = clusters[first];
        std::string piece = plain.substr(head.byteStart,
                                         clusters[last].byteStart + clusters[last].byteLength - head.byteStart);
        std::erase(piece, '\n');
        if (!piece.empty() && run < runs.size()) {
            const float width = clusters[last].bounds.x + clusters[last].bounds.w - head.bounds.x;
            const float left = origin.x + shiftOf(head.line) + head.bounds.x;
            const float top = origin.y + head.bounds.y;
            const auto& style = styleRuns[run].style;
            // A run's own [color] keeps the caption's opacity (a greyed-out option stays greyed).
            Color ink = color;
            if (style.color && !plainInk)
                ink = {style.color->r, style.color->g, style.color->b,
                       static_cast<std::uint8_t>(style.color->a * color.a / 255)};
            renderer.DrawTextInRect(piece, {left, top, width + static_cast<float>(runs[run].size), head.bounds.h},
                                    runs[run].fontPath, runs[run].size, ink, graphics::HorizontalAlignment::Left,
                                    graphics::VerticalAlignment::Top, false);
            const float thickness = std::max(1.5f, std::round(static_cast<float>(runs[run].size) / 14.0f));
            if (style.underline) renderer.DrawRect({left, std::round(top + head.bounds.h * 0.92f), width, thickness}, ink);
            if (style.strike) renderer.DrawRect({left, std::round(top + head.bounds.h * 0.55f), width, thickness}, ink);
        }
        first = last + 1;
    }
}

void DrawStyledText(graphics::Renderer2D& renderer, const std::string_view markup, const Rect area,
                    const std::string& font, const int size, const Color color, const bool centred,
                    const bool plainInk) {
    const auto parsed = text::ParseRubyMarkup(markup);
    if (parsed.runs.empty()) {
        renderer.DrawTextInRect(parsed.plain.empty() ? std::string(markup) : parsed.plain, area, font, size, color,
                                centred ? graphics::HorizontalAlignment::Center : graphics::HorizontalAlignment::Left,
                                graphics::VerticalAlignment::Center, false);
        return;
    }
    widgets::DrawStyledCaption(renderer, parsed, area, font, size, color,
                               centred ? HorizontalTextAlignment::Center : HorizontalTextAlignment::Left, plainInk);
}

TextEdit::TextEdit(std::string text, std::string name)
    : Control(std::move(name)),
      m_text(std::move(text)),
      m_cursor(m_text.size()),
      m_selectionAnchor(m_cursor) {
    SetFocusMode(FocusMode::All);
}
void TextEdit::Changed() {
    InvalidateLayout();
    EmitSignal("textChanged", {{"text", m_text}});
}
void TextEdit::SetSelectionBytes(const std::size_t start,
                                 const std::size_t end) {
    m_selectionAnchor = SnapGrapheme(m_text, start);
    m_cursor = SnapGrapheme(m_text, end);
}
void TextEdit::MoveCaret(const std::size_t value, const bool extend) {
    const std::size_t next = SnapGrapheme(m_text, value);
    if (!extend) m_selectionAnchor = next;
    m_cursor = next;
}
bool TextEdit::DeleteSelection() {
    const std::size_t start = SelectionStartByteOffset();
    const std::size_t end = SelectionEndByteOffset();
    if (start == end) return false;
    m_text.erase(start, end - start);
    m_cursor = m_selectionAnchor = start;
    return true;
}
void TextEdit::SetCaretFromPoint(const Vec2 point, const bool extend) {
    const int wrap = std::max(1, static_cast<int>(LayoutRect().w - 20.0f));
    const auto layout = MeasureTextLayout(m_text, 0, wrap);
    const std::size_t target = layout
        ? layout->ByteOffsetAt({point.x - LayoutRect().x - 10.0f,
                                point.y - LayoutRect().y - 8.0f})
        : m_text.size();
    MoveCaret(target, extend);
}
void TextEdit::HandleEvent(UIEvent& event) {
    if (event.type == UIEventType::PointerDown) {
        SetCaretFromPoint(event.position, event.shift);
        m_pointerSelecting = true;
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::PointerMove && m_pointerSelecting) {
        SetCaretFromPoint(event.position, true);
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::PointerUp ||
        event.type == UIEventType::FocusLost)
        m_pointerSelecting = false;
    if (event.type == UIEventType::TextInput) {
        if (m_readOnly) return;
        (void)DeleteSelection();
        m_text.insert(m_cursor, event.text);
        m_cursor+=event.text.size();
        m_selectionAnchor = m_cursor;
        Changed();
        event.handled = true;
        return;
    }
    if (event.type == UIEventType::Activate) {
        if (m_readOnly) return;
        (void)DeleteSelection();
        m_text.insert(m_cursor, "\n");
        ++m_cursor;
        m_selectionAnchor = m_cursor;
        Changed();
        event.handled = true;
        return;
    }
    if(event.type!=UIEventType::KeyDown)return;
    bool changed = false;
    if (event.control && event.key == SDL_SCANCODE_A) {
        SetSelectionBytes(0, m_text.size());
    } else if (event.key == SDL_SCANCODE_BACKSPACE && !m_readOnly) {
        changed = DeleteSelection();
        if (!changed && m_cursor > 0) {
            const auto previous = PreviousGrapheme(m_text, m_cursor);
            m_text.erase(previous, m_cursor - previous);
            m_cursor = m_selectionAnchor = previous;
            changed = true;
        }
    } else if (event.key == SDL_SCANCODE_DELETE && !m_readOnly) {
        changed = DeleteSelection();
        if (!changed && m_cursor < m_text.size()) {
            const auto next = NextGrapheme(m_text, m_cursor);
            m_text.erase(m_cursor, next - m_cursor);
            m_selectionAnchor = m_cursor;
            changed = true;
        }
    } else if (event.key == SDL_SCANCODE_LEFT) {
        if (!event.shift && SelectionStartByteOffset() != SelectionEndByteOffset())
            MoveCaret(SelectionStartByteOffset(), false);
        else
            MoveCaret(PreviousGrapheme(m_text, m_cursor), event.shift);
    } else if (event.key == SDL_SCANCODE_RIGHT) {
        if (!event.shift && SelectionStartByteOffset() != SelectionEndByteOffset())
            MoveCaret(SelectionEndByteOffset(), false);
        else
            MoveCaret(NextGrapheme(m_text, m_cursor), event.shift);
    } else if (event.key == SDL_SCANCODE_UP || event.key == SDL_SCANCODE_DOWN) {
        const int wrap = std::max(1, static_cast<int>(LayoutRect().w - 20.0f));
        if (const auto layout = MeasureTextLayout(m_text, 0, wrap)) {
            Vec2 position = layout->CaretPosition(m_cursor);
            const float step =
                std::max(1.0f, layout->Size().y /
                                   static_cast<float>(std::max(
                                       1, layout->Clusters().empty()
                                              ? 1
                                              : 1 + std::ranges::max_element(layout->Clusters(), {},
                                                                             &text::TextClusterLayout::line)
                                                        ->line)));
            position.y+=event.key==SDL_SCANCODE_UP?-step:step;
            MoveCaret(layout->ByteOffsetAt(position), event.shift);
        }
    } else if (event.key == SDL_SCANCODE_HOME)
        MoveCaret(0, event.shift);
    else if (event.key == SDL_SCANCODE_END)
        MoveCaret(m_text.size(), event.shift);
    else return;
    if (changed) Changed();
    event.handled = true;
}
AccessibilitySemantics TextEdit::DescribeAccessibility() const {
    auto semantics = Control::DescribeAccessibility();
    const int wrap = std::max(1, static_cast<int>(LayoutRect().w - 20.0f));
    text::TextLayout layout =
        MeasureTextLayout(m_text, 0, wrap).value_or(text::TextLayout(m_text, "und", {}, {}));
    semantics.readOnly = m_readOnly;
    semantics.text = AccessibilityTextSemantics{
        .layout = std::move(layout),
        .origin = {10.0f, 8.0f},
        .caretByteOffset = m_cursor,
        .selectionStartByteOffset = SelectionStartByteOffset(),
        .selectionEndByteOffset = SelectionEndByteOffset(),
        .editable = !m_readOnly,
        .multiline = true,
    };
    semantics.actions.emplace_back("setCaret");
    semantics.actions.emplace_back("setSelection");
    return semantics;
}
bool TextEdit::PerformAccessibilityAction(const std::string_view action,
                                          const std::string_view value) {
    if(!Enabled()||!IsVisibleInTree())return false;
    if (action == "setValue") {
        if(m_readOnly)return false;
        SetText(std::string(value));
        Changed();
        return true;
    }
    if (action == "setCaret") {
        std::size_t offset = 0;
        if (!ParseByteOffset(value, offset) || offset > m_text.size()) return false;
        MoveCaret(offset, false);
        return true;
    }
    if (action == "setSelection") {
        std::size_t start = 0, end = 0;
        if (!ParseByteRange(value, start, end) || start > m_text.size() || end > m_text.size()) return false;
        SetSelectionBytes(start, end);
        return true;
    }
    if (action == "copyText") {
        std::size_t start = 0, end = 0;
        if (!ParseByteRange(value, start, end) || start > end || end > m_text.size()) return false;
        return SDL_SetClipboardText(m_text.substr(start, end - start).c_str());
    }
    if (action == "pasteText") {
        if(m_readOnly)return false;
        std::size_t offset = 0;
        if (!ParseByteOffset(value, offset) || offset > m_text.size()) return false;
        char* clipboard = SDL_GetClipboardText();
        if(!clipboard)return false;
        const std::string inserted(clipboard);
        SDL_free(clipboard);
        m_text.insert(offset, inserted);
        m_cursor = m_selectionAnchor = offset + inserted.size();
        Changed();
        return true;
    }
    return Control::PerformAccessibilityAction(action, value);
}
Vec2 TextEdit::MeasureOverride(Vec2 available) {
    return {std::min(360.0f, std::max(180.0f, available.x)), std::min(180.0f, std::max(88.0f, available.y))};
}
void TextEdit::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    widgets::DrawBox(renderer, LayoutRect(), widgets::StateBox(*this, style));
    Rect content = LayoutRect();
    content.x += 10;
    content.y += 8;
    content.w = std::max(0.0f, content.w - 20);
    content.h = std::max(0.0f, content.h - 16);
    const bool placeholder = m_text.empty();
    const std::string& shown = placeholder ? m_placeholder : m_text;
    const auto layout =
        renderer.LayoutText(shown, style.font, style.fontSize, std::max(1, static_cast<int>(content.w)));
    renderer.PushClip(content);
    if (!placeholder)
        DrawSelection(renderer, layout, {content.x, content.y}, SelectionStartByteOffset(),
                      SelectionEndByteOffset());
    renderer.DrawTextLayout(layout, {content.x, content.y}, style.font, style.fontSize,
                            placeholder ? style.textDisabled : style.text);
    if (Focused()) {
        const Vec2 caret = placeholder ? Vec2{} : layout.CaretPosition(m_cursor);
        renderer.DrawRect({content.x + caret.x, content.y + caret.y, 1,
                           static_cast<float>(style.fontSize + 4)},
                          style.focused.border);
    }
    renderer.PopClip();
}

}  // namespace px::ui
