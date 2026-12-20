#include "Engine/UI/TextFit.h"

#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>

namespace px::ui {

std::optional<TextOverflow> ParseTextOverflow(const std::string_view value) {
    if (value == "clip") return TextOverflow::Clip;
    if (value == "ellipsis") return TextOverflow::Ellipsis;
    return std::nullopt;
}

std::string TextOverflowName(const TextOverflow value) {
    return value == TextOverflow::Ellipsis ? "ellipsis" : "clip";
}

TextBlock BlockOf(const text::TextLayout& layout) {
    TextBlock block{layout.Size().x, layout.Size().y, 0};
    int last = -1;
    for (const auto& cluster : layout.Clusters()) last = std::max(last, cluster.line);
    block.lines = static_cast<std::size_t>(last + 1);
    if (block.lines == 0 && !layout.Text().empty()) block.lines = 1;
    return block;
}

bool TextBlockFits(const TextBlock& block, const Vec2 box, const int maxLines) {
    // Half a pixel: measuring and drawing round differently.
    constexpr float slack = 0.5f;
    if (block.width > box.x + slack) return false;
    if (maxLines > 0 && block.lines > static_cast<std::size_t>(maxLines)) return false;
    return block.lines <= 1 || block.height <= box.y + slack;
}

int FitFontSize(const TextFitPolicy& policy, const int requested, const Vec2 box,
                const std::function<TextBlock(int)>& measure) {
    const auto fits = [&](const int size) { return TextBlockFits(measure(size), box, policy.maxLines); };
    if (!policy.Shrinks(requested) || fits(requested)) return requested;
    // Wrapped text grows taller as it grows larger, so the largest size that
    // fits is found by bisection rather than by trying every size.
    int low = policy.minFontSize;
    int high = requested - 1;
    if (!fits(low)) return low;
    while (low < high) {
        const int middle = low + (high - low + 1) / 2;
        if (fits(middle)) low = middle;
        else high = middle - 1;
    }
    return low;
}

namespace {

// The cut without the spaces before it: "Long text …" reads as "Long text…".
std::size_t TrimmedEnd(const std::string_view text, std::size_t end) {
    while (end > 0) {
        const char last = text[end - 1];
        if (last == ' ' || last == '\n' || last == '\t') {
            --end;
            continue;
        }
        // U+3000 IDEOGRAPHIC SPACE.
        if (end >= 3 && text.substr(end - 3, 3) == "\xE3\x80\x80") {
            end -= 3;
            continue;
        }
        break;
    }
    return end;
}

}  // namespace

std::size_t EllipsisCut(const std::string_view text, const std::function<bool(std::size_t)>& fits) {
    const auto bounds = text::GraphemeBoundaries(text);
    if (bounds.size() < 2) return 0;
    // Candidates are every boundary but the end (the whole text did not fit).
    std::size_t low = 0;
    std::size_t high = bounds.size() - 2;
    if (!fits(TrimmedEnd(text, bounds[0]))) return 0;
    while (low < high) {
        const std::size_t middle = low + (high - low + 1) / 2;
        if (fits(TrimmedEnd(text, bounds[middle]))) low = middle;
        else high = middle - 1;
    }
    return TrimmedEnd(text, bounds[low]);
}

std::vector<text::TextRun> RunsBefore(const std::vector<text::TextRun>& runs, const std::size_t end,
                                      const std::size_t extra) {
    std::vector<text::TextRun> kept;
    for (const auto& run : runs) {
        if (run.byteStart >= end && !(kept.empty() && run.byteStart == end)) break;
        auto cut = run;
        cut.byteLength = std::min(run.byteLength, end - std::min(end, run.byteStart));
        kept.push_back(std::move(cut));
    }
    if (!kept.empty()) kept.back().byteLength += extra;
    return kept;
}

std::string ReflowLines(graphics::Renderer2D& renderer, const std::string_view text, const std::string& font,
                        const int size, const float width) {
    if (text.empty() || width <= 0.0f) return std::string(text);
    const auto breaks = text::WrapBreaks(text, width, [&](const std::string_view line) {
        return renderer.MeasureText(std::string(line), font, size).x;
    });
    std::string shown;
    shown.reserve(text.size() + breaks.size());
    std::size_t from = 0;
    for (const std::size_t at : breaks) {
        if (at >= text.size()) break;
        shown.append(text, from, at - from);
        // A break replaces the space it falls on (Latin text).
        while (!shown.empty() && shown.back() == ' ') shown.pop_back();
        shown += '\n';
        from = at;
    }
    shown.append(text, from, std::string_view::npos);
    return shown;
}

std::string WithEllipsis(const std::string_view text, const FittedText& fitted) {
    if (!fitted.Cut()) return std::string(text);
    std::string shown(text.substr(0, std::min(fitted.cut, text.size())));
    if (fitted.ellipsis) shown += kTextEllipsis;
    return shown;
}

FittedText FitText(const std::string_view text, const int requested, const Vec2 box, const TextFitPolicy& policy,
                   const std::function<TextBlock(std::size_t, bool, int)>& measure) {
    FittedText result{requested};
    if (text.empty() || box.x <= 0.0f || box.y <= 0.0f || !policy.Active()) return result;
    result.size = FitFontSize(policy, requested, box,
                              [&](const int size) { return measure(text.size(), false, size); });
    const TextBlock whole = measure(text.size(), false, result.size);
    if (policy.overflow == TextOverflow::Ellipsis) {
        if (TextBlockFits(whole, box, policy.maxLines)) return result;
        result.ellipsis = true;
        result.cut = EllipsisCut(text, [&](const std::size_t end) {
            return TextBlockFits(measure(end, true, result.size), box, policy.maxLines);
        });
        return result;
    }
    // Clipped: only the lines maxLines allows; the box's edge cuts the rest.
    const auto limit = static_cast<std::size_t>(std::max(0, policy.maxLines));
    if (limit == 0 || whole.lines <= limit) return result;
    result.cut = EllipsisCut(text, [&](const std::size_t end) { return measure(end, false, result.size).lines <= limit; });
    // The last line ends where the line would have broken, not inside a word.
    const auto breaks = text::LineBreakBoundaries(text);
    for (auto at = breaks.rbegin(); at != breaks.rend(); ++at)
        if (*at > 0 && *at <= result.cut) {
            result.cut = TrimmedEnd(text, *at);
            break;
        }
    return result;
}

FittedText FitPlainText(graphics::Renderer2D& renderer, const std::string_view text, const std::string& font,
                        const int requested, const Vec2 box, const TextFitPolicy& policy, const bool wrap,
                        const std::function<float(std::string_view, int)>& measureLine) {
    const auto lineWidth = [&](const std::string_view line, const int size) {
        return measureLine ? measureLine(line, size) : renderer.MeasureText(std::string(line), font, size).x;
    };
    return FitText(text, requested, box, policy, [&](const std::size_t end, const bool ellipsis, const int size) {
        std::string candidate(text.substr(0, end));
        if (ellipsis) candidate += kTextEllipsis;
        const std::string laid = wrap ? ReflowLines(renderer, candidate, font, size, box.x) : candidate;
        TextBlock block;
        for (std::size_t from = 0;;) {
            const std::size_t at = laid.find('\n', from);
            const std::string_view line = std::string_view(laid).substr(
                from, at == std::string::npos ? std::string_view::npos : at - from);
            block.width = std::max(block.width, lineWidth(line, size));
            ++block.lines;
            if (at == std::string::npos) break;
            from = at + 1;
        }
        if (block.lines > 1) block.height = renderer.MeasureText(laid, font, size).y;
        return block;
    });
}

FittedText FitRunText(graphics::Renderer2D& renderer, const std::string_view text,
                      const std::vector<text::TextRun>& styleRuns,
                      const std::function<std::vector<text::TextFontRun>(const std::vector<text::TextRun>&, int)>&
                          runsAt,
                      const int requested, const Vec2 box, const TextFitPolicy& policy, const bool wrap,
                      const float extraHeight) {
    const int wrapWidth = wrap ? std::max(1, static_cast<int>(std::floor(box.x))) : 0;
    return FitText(text, requested, box, policy, [&](const std::size_t end, const bool ellipsis, const int size) {
        std::string candidate(text.substr(0, end));
        if (ellipsis) candidate += kTextEllipsis;
        const auto runs = end == text.size() && !ellipsis
            ? runsAt(styleRuns, size)
            : runsAt(RunsBefore(styleRuns, end, ellipsis ? kTextEllipsis.size() : 0), size);
        auto block = BlockOf(renderer.LayoutTextRuns(candidate, runs, wrapWidth));
        block.height += extraHeight;
        return block;
    });
}

}  // namespace px::ui
