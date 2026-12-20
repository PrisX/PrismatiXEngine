// Text that fits its box: a label's, a button's or rich text's overflow
// policy. Too long for the box, the text first shrinks one pixel size at a
// time down to `minFontSize`, then, if it still does not fit, is cut at the
// box's edge (`clip`) or ends in an ellipsis (`ellipsis`) on its last line.
// `maxLines` caps how many lines it may take. Everything is decided on the
// whole text with the font the control draws with, so a typewriter reveal
// never changes the size, and the Player, the Preview Host and the WASM
// Preview, which share these controls, show the same thing.
#pragma once

#include "Engine/Core/Types.h"
#include "Engine/Text/TextLayout.h"
#include "Engine/Text/Typography.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace px::graphics { class Renderer2D; }

namespace px::ui {

enum class TextOverflow { Clip, Ellipsis };

struct TextFitPolicy {
    // The smallest size the text shrinks to; 0 never shrinks.
    int minFontSize = 0;
    TextOverflow overflow = TextOverflow::Clip;
    // The most lines shown; 0: as many as the box holds.
    int maxLines = 0;
    [[nodiscard]] bool Shrinks(const int size) const { return minFontSize > 0 && minFontSize < size; }
    [[nodiscard]] bool Active() const {
        return minFontSize > 0 || overflow == TextOverflow::Ellipsis || maxLines > 0;
    }
    [[nodiscard]] bool operator==(const TextFitPolicy&) const = default;
};

inline constexpr int kMaxTextFitLines = 64;
inline constexpr std::string_view kTextEllipsis = "\xE2\x80\xA6";

[[nodiscard]] std::optional<TextOverflow> ParseTextOverflow(std::string_view value);
[[nodiscard]] std::string TextOverflowName(TextOverflow value);

// A laid-out block of text: its widest line, its height and its lines
// (columns for vertical text).
struct TextBlock {
    float width = 0.0f;
    float height = 0.0f;
    std::size_t lines = 0;
};

[[nodiscard]] TextBlock BlockOf(const text::TextLayout& layout);

// No line wider than the box, at most `maxLines` lines (0: any), and a block
// of more than one line no taller than the box. One line always fits the
// height, so a box drawn tight around its text keeps its size.
[[nodiscard]] bool TextBlockFits(const TextBlock& block, Vec2 box, int maxLines);

// The largest size from `requested` down to the policy's minimum whose block
// fits; `requested` when it fits or the policy does not shrink, the minimum
// when nothing does.
[[nodiscard]] int FitFontSize(const TextFitPolicy& policy, int requested, Vec2 box,
                              const std::function<TextBlock(int)>& measure);

// Where `text` is cut for an ellipsis: the longest start of whole grapheme
// clusters, spaces before the cut dropped, for which `fits(end)` (the text
// up to `end` followed by the ellipsis fits) holds; 0 when none does.
[[nodiscard]] std::size_t EllipsisCut(std::string_view text, const std::function<bool(std::size_t)>& fits);

// Inline runs cut at `end`, with `extra` more bytes (the ellipsis) in the
// style of the run they follow.
[[nodiscard]] std::vector<text::TextRun> RunsBefore(const std::vector<text::TextRun>& runs, std::size_t end,
                                                    std::size_t extra);

// `text` broken into lines that fit `width` (UAX #14 with 禁則), as a
// wrapped Label draws it.
[[nodiscard]] std::string ReflowLines(graphics::Renderer2D& renderer, std::string_view text,
                                      const std::string& font, int size, float width);

// What a control shows: its size, and where its text is cut (npos: not
// cut), with the ellipsis after the cut or, for `clip` with `maxLines`,
// without.
struct FittedText {
    int size = 0;
    std::size_t cut = std::string::npos;
    bool ellipsis = false;
    [[nodiscard]] bool Cut() const { return cut != std::string::npos; }
    [[nodiscard]] std::size_t ShownBytes() const { return ellipsis ? kTextEllipsis.size() : 0; }
};

// `text` cut where `fitted` says, with the ellipsis after it.
[[nodiscard]] std::string WithEllipsis(std::string_view text, const FittedText& fitted);

// Remembers the last fit of a control, so an unchanged control does not
// measure again each frame.
class TextFitCache {
public:
    template <typename Compute>
    const FittedText& Get(std::string_view text, const std::string& font, int requested, Vec2 box,
                          const TextFitPolicy& policy, std::uint64_t variant, Compute&& compute) {
        if (!m_valid || text != m_text || font != m_font || requested != m_requested || box != m_box ||
            !(policy == m_policy) || variant != m_variant) {
            m_text = text;
            m_font = font;
            m_requested = requested;
            m_box = box;
            m_policy = policy;
            m_variant = variant;
            m_result = compute();
            m_valid = true;
            m_shown.clear();
            m_hasShown = false;
        }
        return m_result;
    }
    // What the control draws for the last fit (its text cut and broken into
    // lines), kept with it; `make` builds it once per fit.
    template <typename Make>
    const std::string& Shown(Make&& make) {
        if (!m_hasShown) {
            m_shown = make();
            m_hasShown = true;
        }
        return m_shown;
    }

private:
    bool m_valid = false;
    std::string m_text;
    std::string m_font;
    int m_requested = 0;
    Vec2 m_box{};
    TextFitPolicy m_policy;
    std::uint64_t m_variant = 0;
    FittedText m_result;
    std::string m_shown;
    bool m_hasShown = false;
};

// The fit of `text` in `box`: its size, then its cut. `measure(end,
// ellipsis, size)` lays out the text up to `end`, followed by the ellipsis
// when `ellipsis`, at `size`.
[[nodiscard]] FittedText FitText(std::string_view text, int requested, Vec2 box, const TextFitPolicy& policy,
                                 const std::function<TextBlock(std::size_t, bool, int)>& measure);

// The fit of plain text in `box`: one line unless `wrap` (broken to the
// box's width) or the text has line breaks. `measureLine` gives a single
// line's width at a size (a tracked label's own); empty uses the font's.
[[nodiscard]] FittedText FitPlainText(graphics::Renderer2D& renderer, std::string_view text, const std::string& font,
                                      int requested, Vec2 box, const TextFitPolicy& policy, bool wrap,
                                      const std::function<float(std::string_view, int)>& measureLine = {});

// The fit of styled text (inline runs resolved per size by `runsAt`) laid
// out by the run layout; `extraHeight` is room above the text (ruby).
[[nodiscard]] FittedText FitRunText(graphics::Renderer2D& renderer, std::string_view text,
                                    const std::vector<text::TextRun>& styleRuns,
                                    const std::function<std::vector<text::TextFontRun>(const std::vector<text::TextRun>&,
                                                                                       int)>& runsAt,
                                    int requested, Vec2 box, const TextFitPolicy& policy, bool wrap,
                                    float extraHeight = 0.0f);

}  // namespace px::ui
