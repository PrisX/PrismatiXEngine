#include "Engine/VN/Runtime/Dialogue.h"

#include "Engine/Core/NumberParsing.h"
#include "Engine/Text/Typography.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <string_view>
#include <system_error>

namespace px::vn {
namespace {

// Story reveal tags: `[w 500ms]` pauses before the next glyph, `[w]` waits
// for a click there, `[speed 50%]` ... `[/speed]` scales the reveal rate,
// `[nowait]` ... `[/nowait]` shows its text at once and `[nw]` lets the Story
// go on without a click once the line is shown. They are consumed here and
// never reach the visible text, the backlog or saves.
struct RevealTag {
    enum class Kind { Wait, ClickWait, Speed, SpeedEnd, NoWait, NoWaitEnd, NoClick };
    Kind kind = Kind::Wait;
    std::uint64_t waitMs = 0;
    int percent = 100;
    std::size_t length = 0;
};

std::optional<double> ParseNumber(const std::string_view value) {
    double number = 0.0;
    if (!ParseFiniteDouble(value, number) || number < 0.0) return std::nullopt;
    return number;
}

std::optional<RevealTag> ReadRevealTag(const std::string_view text) {
    if (!text.starts_with('[')) return std::nullopt;
    const std::size_t close = text.find(']');
    if (close == std::string_view::npos) return std::nullopt;
    const std::string_view body = text.substr(1, close - 1);
    RevealTag tag;
    tag.length = close + 1;
    if (body == "/speed") { tag.kind = RevealTag::Kind::SpeedEnd; return tag; }
    if (body == "nowait") { tag.kind = RevealTag::Kind::NoWait; return tag; }
    if (body == "/nowait") { tag.kind = RevealTag::Kind::NoWaitEnd; return tag; }
    if (body == "w") { tag.kind = RevealTag::Kind::ClickWait; return tag; }
    if (body == "nw") { tag.kind = RevealTag::Kind::NoClick; return tag; }
    if (body.starts_with("w ")) {
        std::string_view value = body.substr(2);
        double scale = 1.0;
        if (value.ends_with("ms")) value.remove_suffix(2);
        else if (value.ends_with('s')) { value.remove_suffix(1); scale = 1000.0; }
        const auto amount = ParseNumber(value);
        if (!amount || *amount * scale > 60'000.0) return std::nullopt;
        tag.kind = RevealTag::Kind::Wait;
        tag.waitMs = static_cast<std::uint64_t>(std::lround(*amount * scale));
        return tag;
    }
    if (body.starts_with("speed ") && body.ends_with('%')) {
        const auto amount = ParseNumber(body.substr(6, body.size() - 7));
        if (!amount || *amount < 10.0 || *amount > 1000.0) return std::nullopt;
        tag.kind = RevealTag::Kind::Speed;
        tag.percent = static_cast<int>(std::lround(*amount));
        return tag;
    }
    return std::nullopt;
}

}  // namespace

bool Dialogue::AppendGlyphs(const std::string& text) {
    // Split into observable grapheme/rich-text tokens, consuming inline
    // {w=ms} pauses. Ruby markup is one atomic token so an incomplete tag is
    // never exposed by the typewriter and then interpreted as visible text.
    // Style tags take no typewriter step: an opening tag rides on the next
    // glyph and a closing tag on the previous one, so revealed text always
    // carries its style and never shows a half-typed tag.
    const std::size_t first = m_glyphs.size();
    std::uint64_t carry = 0;
    std::string pendingTags;
    std::vector<int> speeds;
    int instant = 0;
    bool noClick = false;
    std::vector<int> stops;
    const auto push = [&](std::string glyph) {
        m_glyphs.push_back(std::move(pendingTags) + std::move(glyph));
        pendingTags.clear();
        m_extraDelayMs.push_back(carry);
        m_speedPercent.push_back(instant > 0 ? 0 : speeds.empty() ? 100 : speeds.back());
        carry = 0;
    };
    std::size_t i = 0;
    while (i < text.size()) {
        if (const auto reveal = ReadRevealTag(std::string_view(text).substr(i))) {
            switch (reveal->kind) {
            case RevealTag::Kind::Wait: carry += reveal->waitMs; break;
            case RevealTag::Kind::ClickWait: stops.push_back(static_cast<int>(m_glyphs.size())); break;
            case RevealTag::Kind::NoClick: noClick = true; break;
            case RevealTag::Kind::Speed: speeds.push_back(reveal->percent); break;
            case RevealTag::Kind::SpeedEnd: if (!speeds.empty()) speeds.pop_back(); break;
            case RevealTag::Kind::NoWait: ++instant; break;
            case RevealTag::Kind::NoWaitEnd: if (instant > 0) --instant; break;
            }
            i += reveal->length;
            continue;
        }
        if (const std::size_t tag = text::StyleTagLength(std::string_view(text).substr(i))) {
            if (text[i + 1] == '/' && m_glyphs.size() > first && pendingTags.empty())
                m_glyphs.back() += text.substr(i, tag);
            else
                pendingTags += text.substr(i, tag);
            i += tag;
            continue;
        }
        if (text[i] == '{') {
            const std::size_t close = text.find('}', i);
            if (close != std::string::npos && close > i + 3 &&
                text.compare(i + 1, 2, "w=") == 0) {
                int ms = 0;
                std::from_chars(text.data() + i + 3, text.data() + close, ms);
                carry += static_cast<std::uint64_t>(std::max(0, ms));
                i = close + 1;
                continue;
            }
        }
        if (text.compare(i, 6, "[ruby=") == 0) {
            const std::size_t header = text.find(']', i + 6);
            const std::size_t close = header == std::string::npos
                                          ? std::string::npos
                                          : text.find("[/ruby]", header + 1);
            if (close != std::string::npos) {
                const std::size_t len = close + 7 - i;
                push(text.substr(i, len));
                i += len;
                continue;
            }
        }
        // `[[`: a bracket shown as text, one glyph (the renderer reads it).
        if (text.compare(i, 2, "[[") == 0) {
            push("[[");
            i += 2;
            continue;
        }
        if (text.compare(i, 4, "[br]") == 0) {
            push("[br]");
            i += 4;
            continue;
        }
        const std::string_view remaining(text.data() + i, text.size() - i);
        const auto boundaries = text::GraphemeBoundaries(remaining);
        const std::size_t len = boundaries.size() > 1 ? boundaries[1] : 1;
        push(text.substr(i, len));
        i += len;
    }
    // Tags after the last glyph (or a line of tags only) still belong to it.
    if (!pendingTags.empty()) {
        if (m_glyphs.size() == first) push({});
        else m_glyphs.back() += pendingTags;
    }
    for (std::size_t index = first; index < m_glyphs.size(); ++index) m_state.fullText += m_glyphs[index];
    m_state.totalChars = static_cast<int>(m_glyphs.size());
    // A `[w]` with no text after it is the line's own end.
    for (const int stop : stops)
        if (stop < m_state.totalChars) m_state.clickStops.push_back(stop);
    return noClick;
}

void Dialogue::SetText(const std::string& speaker, const std::string& text, int speedMs,
                       Color textColor, Color outlineColor, const std::string& voice,
                       const std::string& effect) {
    m_state = DialogueState{};
    m_state.speaker = speaker;
    m_state.voice = voice;
    m_state.textColor = textColor;
    m_state.outlineColor = outlineColor;
    m_state.effect = effect;
    m_glyphs.clear();
    m_extraDelayMs.clear();
    m_speedPercent.clear();
    m_state.advanceAtEnd = AppendGlyphs(text);
    m_speedMs = speedMs;
    m_lastStepMs = 0;
    m_effectStartMs = 0;

    if (speedMs <= 0) {
        ShowAll();
    }
}

void Dialogue::Extend(const std::string& text, const int speedMs, const std::string& voice) {
    // What the message shows stays, complete; the new text types after it.
    m_state.displayText = m_state.fullText;
    m_state.currentChar = m_state.totalChars;
    m_state.extendedFrom = m_state.totalChars;
    m_state.stopsPassed = static_cast<int>(m_state.clickStops.size());
    m_state.held = false;
    m_state.advanceAtEnd = AppendGlyphs(text);
    if (!voice.empty()) m_state.voice = voice;
    m_state.finished = m_state.currentChar >= m_state.totalChars;
    m_speedMs = speedMs;
    m_lastStepMs = 0;
    if (speedMs <= 0) ShowAll();
}

bool Dialogue::StopsBeforeNext() {
    const auto passed = static_cast<std::size_t>(std::max(0, m_state.stopsPassed));
    if (passed >= m_state.clickStops.size() || m_state.clickStops[passed] > m_state.currentChar)
        return false;
    m_state.held = true;
    m_state.finished = true;
    return true;
}

void Dialogue::Update(std::uint64_t nowMs) {
    if (m_effectStartMs == 0) m_effectStartMs = nowMs;
    m_state.effectProgress = static_cast<float>(nowMs - m_effectStartMs) / 1000.0f;
    if (m_state.finished) {
        return;
    }
    if (m_lastStepMs == 0) {
        m_lastStepMs = nowMs;
    }
    const std::uint64_t step = static_cast<std::uint64_t>(std::max(1, m_speedMs));
    while (m_state.currentChar < m_state.totalChars) {
        if (StopsBeforeNext()) return;
        const std::size_t idx = static_cast<std::size_t>(m_state.currentChar);
        // [speed N%] scales the step; [nowait] (0%) reveals without one.
        const int percent = idx < m_speedPercent.size() ? m_speedPercent[idx] : 100;
        const std::uint64_t scaled = percent <= 0 ? 0 : percent == 100 ? step
            : std::max<std::uint64_t>(1, (step * 100 + static_cast<std::uint64_t>(percent) / 2) /
                                             static_cast<std::uint64_t>(percent));
        const std::uint64_t need = scaled + (idx < m_extraDelayMs.size() ? m_extraDelayMs[idx] : 0);
        if (nowMs - m_lastStepMs < need) {
            break;
        }
        m_state.displayText += m_glyphs[idx];
        ++m_state.currentChar;
        m_lastStepMs += need;
    }
    if (m_state.currentChar >= m_state.totalChars) {
        m_state.finished = true;
    }
}

void Dialogue::ShowAll() {
    // Up to the next `[w]`: a click while the line types shows the text the
    // player would see before that wait, never past it.
    const auto passed = static_cast<std::size_t>(std::max(0, m_state.stopsPassed));
    const int end = passed < m_state.clickStops.size()
                        ? std::max(m_state.currentChar, m_state.clickStops[passed])
                        : m_state.totalChars;
    if (end >= m_state.totalChars) {
        m_state.displayText = m_state.fullText;
    } else {
        for (int index = m_state.currentChar; index < end; ++index)
            m_state.displayText += m_glyphs[static_cast<std::size_t>(index)];
    }
    m_state.currentChar = std::min(end, m_state.totalChars);
    m_state.finished = true;
    m_state.held = end < m_state.totalChars;
}

bool Dialogue::Continue() {
    if (!m_state.held) return false;
    m_state.held = false;
    ++m_state.stopsPassed;
    m_state.finished = m_state.currentChar >= m_state.totalChars;
    m_lastStepMs = 0;
    if (m_speedMs <= 0) ShowAll();
    return true;
}

void Dialogue::Relocalize(const std::string& speaker, const std::string& text) {
    Relocalize(speaker, std::vector<std::string>{text});
}

void Dialogue::Relocalize(const std::string& speaker, const std::vector<std::string>& parts) {
    if (parts.empty()) return;
    const DialogueState previous = m_state;
    // Progress is kept within the part being read (the last); the parts
    // before it are shown in full, their `[w]`s clicked past.
    const int previousFrom = parts.size() > 1 ? std::clamp(previous.extendedFrom, 0, previous.totalChars) : 0;
    const int previousEarlierStops = static_cast<int>(std::ranges::count_if(
        previous.clickStops, [previousFrom](const int stop) { return stop < previousFrom; }));
    const int previousTotal = std::max(1, previous.totalChars - previousFrom);
    const float progress = previous.finished && !previous.held
                               ? 1.0f
                               : std::clamp(
                                     static_cast<float>(previous.currentChar - previousFrom) /
                                         static_cast<float>(previousTotal),
                                     0.0f, 1.0f);
    std::string earlier;
    for (std::size_t index = 0; index + 1 < parts.size(); ++index) earlier += WithoutRevealTags(parts[index]);
    SetText(speaker, parts.size() > 1 ? earlier : parts.front(), m_speedMs, previous.textColor,
            previous.outlineColor, previous.voice, previous.effect);
    if (parts.size() > 1) {
        m_state.extendedFrom = m_state.totalChars;
        m_state.advanceAtEnd = AppendGlyphs(parts.back());
    }
    m_state.effectProgress = previous.effectProgress;
    SetFace(previous.faceCharacter, previous.faceExpression);
    const int from = m_state.extendedFrom;
    // The translation waits at its own `[w]`s: keep the ones clicked past.
    m_state.stopsPassed = std::clamp(previous.stopsPassed - previousEarlierStops, 0,
                                     static_cast<int>(m_state.clickStops.size()));
    const int visible = previous.finished && !previous.held
                            ? m_state.totalChars
                            : previous.held && m_state.stopsPassed <
                                                   static_cast<int>(m_state.clickStops.size())
                                ? m_state.clickStops[static_cast<std::size_t>(m_state.stopsPassed)]
                                : std::clamp(from + static_cast<int>(std::lround(
                                                        progress * static_cast<float>(m_state.totalChars - from))),
                                             from, m_state.totalChars);
    m_state.displayText.clear();
    for (int index = 0; index < visible; ++index)
        m_state.displayText += m_glyphs[static_cast<std::size_t>(index)];
    m_state.currentChar = visible;
    m_state.finished = visible >= m_state.totalChars;
    m_state.held = false;
    if (!m_state.finished && previous.held) StopsBeforeNext();
}

std::string Dialogue::WithoutRevealTags(const std::string& text) {
    // The same reading as AppendGlyphs: a reveal tag at any position, `[[`
    // as a bracket shown as text, `{w=ms}` as a pause.
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (const auto reveal = ReadRevealTag(std::string_view(text).substr(i))) {
            i += reveal->length;
            continue;
        }
        if (text.compare(i, 2, "[[") == 0) {
            out += "[[";
            i += 2;
            continue;
        }
        if (text[i] == '{') {
            const std::size_t close = text.find('}', i);
            if (close != std::string::npos && close > i + 3 && text.compare(i + 1, 2, "w=") == 0) {
                i = close + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

void Dialogue::RestoreState(const DialogueSnapshot& snapshot) {
    // Rebuild glyph boundaries through the normal parser, then restore the
    // exact visible/typewriter state captured by the session, including the
    // `[w]` stops (the saved text no longer has its tags).
    SetText(snapshot.state.speaker, snapshot.state.fullText, std::max(1, snapshot.speedMs),
            snapshot.state.textColor, snapshot.state.outlineColor, snapshot.state.voice,
            snapshot.state.effect);
    m_state = snapshot.state;
    m_speedMs = snapshot.speedMs;
    m_lastStepMs = 0;
    m_effectStartMs = 0;
}

}
