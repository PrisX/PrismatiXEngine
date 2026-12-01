#pragma once

#include "Engine/Core/Types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace px::vn {

struct DialogueState {
    std::string speaker;
    std::string fullText;
    std::string displayText;
    std::string voice;
    int currentChar = 0;
    int totalChars = 0;
    bool finished = false;
    Color textColor{ 245, 248, 255, 255 };
    Color outlineColor{ 0, 0, 0, 255 };
    std::string effect;
    float effectProgress = 0.0f;
    // Whose face the message window shows, and an expression that overrides
    // the one on stage for this line ("none" hides the face).
    std::string faceCharacter;
    std::string faceExpression;
    // Story `[w]` click waits inside the line: the glyph index each one holds
    // the reveal before, and how many the player has clicked past. While
    // `held`, the reveal rests at clickStops[stopsPassed] (`finished` is then
    // true too: the line is at rest and a click goes on).
    std::vector<int> clickStops;
    int stopsPassed = 0;
    bool held = false;
    // Story `[nw]`: once the whole line is shown the Story goes on by itself.
    bool advanceAtEnd = false;
    // Story `[extend]`: the glyph the message's last part starts at (0 for a
    // message of one line). The parts before it are shown in full.
    int extendedFrom = 0;
};

struct DialogueSnapshot {
    DialogueState state;
    int speedMs = 30;
};

class Dialogue {
public:
    void SetText(const std::string& speaker, const std::string& text, int speedMs, Color textColor,
                 Color outlineColor, const std::string& voice = "", const std::string& effect = "");
    void SetFace(std::string character, std::string expression) {
        m_state.faceCharacter = std::move(character);
        m_state.faceExpression = std::move(expression);
    }
    // Story `[extend]`: the line goes on in the same message. What is shown
    // stays (completed at once if it was still typing) and `text` types on
    // after it; speaker, colours and face stay the message's own.
    void Extend(const std::string& text, int speedMs, const std::string& voice = "");
    void Update(std::uint64_t nowMs);
    // Shows the line up to its next `[w]` click wait, or all of it.
    void ShowAll();
    // At a `[w]` click wait: reveals on. False when the line is not held.
    bool Continue();
    [[nodiscard]] bool Held() const { return m_state.held; }
    // The whole line is shown and `[nw]` asks the Story to go on.
    [[nodiscard]] bool AdvancesByItself() const {
        return m_state.advanceAtEnd && m_state.finished && !m_state.held;
    }
    // Rebuilds shaping/typewriter input for another locale while retaining the
    // user's visible progress through the current line. An [extend]ed message
    // passes its parts in order (the lines since the last one that was not an
    // [extend]): the earlier ones are shown in full and their `[w]` and `[nw]`
    // are done; progress carries over in the last.
    void Relocalize(const std::string& speaker, const std::string& text);
    void Relocalize(const std::string& speaker, const std::vector<std::string>& parts);
    // `text` without its reveal tags ([w], [w 300ms], [nw], [speed N%],
    // [nowait], {w=300}): what a line shows once it is fully revealed, as
    // the backlog records it.
    [[nodiscard]] static std::string WithoutRevealTags(const std::string& text);
    [[nodiscard]] DialogueSnapshot CaptureState() const { return {m_state, m_speedMs}; }
    void RestoreState(const DialogueSnapshot& snapshot);

    [[nodiscard]] const DialogueState& State() const { return m_state; }
    [[nodiscard]] bool Finished() const { return m_state.finished; }
    [[nodiscard]] bool Active() const { return !m_state.fullText.empty(); }
    void Clear() { m_state = DialogueState{}; }

private:
    // Splits `text` into typewriter glyphs after the ones already there,
    // reading reveal tags; returns whether it held `[nw]`.
    bool AppendGlyphs(const std::string& text);
    // Holds the reveal when the next glyph is behind a `[w]`.
    bool StopsBeforeNext();
    DialogueState m_state;
    std::vector<std::string> m_glyphs;
    std::vector<std::uint64_t> m_extraDelayMs;  // inline {w=ms} / [w ms] pause before each glyph
    std::vector<int> m_speedPercent;  // [speed N%] reveal rate per glyph; 0 = [nowait]
    int m_speedMs = 30;
    std::uint64_t m_lastStepMs = 0;
    std::uint64_t m_effectStartMs = 0;
};

}
