#pragma once

#include "Engine/Progression/SaveSystem.h"
#include "Engine/Progression/SnapshotSections.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace px::progress {

// The Player's rollback ring: one checkpoint per step back. A step is the
// line(s) the story showed together; the newest entry is the step on screen.
//
// A line that goes on by itself ([nw]) is one step with what it flows into
// (an [extend] line, the next line), as in Ren'Py: a checkpoint at such a
// line would, once restored, reveal the line and go on again by itself, so
// the player could never get back past it. Rolling back from the line it
// flowed into lands before it. A choice it flows into ends the step (the
// choice waits), so rolling back from after the choice lands at it.
//
// A step is kept as the change from the step before (SnapshotSections), with
// the whole state every kKeyframeInterval steps, so restoring one applies at
// most that many changes. What a step restores is exactly the snapshot it
// recorded, as a save writes it.
class RollbackHistory {
public:
    struct Step {
        // Backlog sequences of the step's first and last line.
        std::uint64_t firstBacklogSequence = 0;
        std::uint64_t backlogSequence = 0;
        // The step's line goes on by itself ([nw]).
        bool flowsOn = false;
    };

    static constexpr std::size_t kKeyframeInterval = 16;

    explicit RollbackHistory(const std::size_t capacity = 64) : m_capacity(capacity) {}

    // The story showed backlog entries `first`..`last` and is now at
    // `checkpoint`. `flowsOn`: its line goes on by itself; `startsWithLine`:
    // the first new entry is a line (not a picked choice), so it can be what
    // the step before flowed into. False when the checkpoint holds state a
    // save cannot keep: it is then not a step.
    bool Record(const SaveSnapshot& checkpoint, std::uint64_t first, std::uint64_t last, bool flowsOn,
                bool startsWithLine);

    // Where one step back goes: the step before the one on screen.
    [[nodiscard]] std::optional<std::size_t> StepBackTarget() const;
    // After the target was restored: it is the step on screen.
    void StepBack();
    // The newest step that showed the backlog line `sequence`.
    [[nodiscard]] std::optional<std::size_t> Find(std::uint64_t sequence) const;
    // After restoring step `index`: it is the step on screen.
    void TruncateAfter(std::size_t index);

    // The state step `index` recorded, with its runtime program.
    [[nodiscard]] std::optional<SaveSnapshot> Snapshot(std::size_t index) const;

    [[nodiscard]] const Step& operator[](const std::size_t index) const { return m_entries[index].step; }
    [[nodiscard]] std::size_t size() const { return m_entries.size(); }
    [[nodiscard]] bool empty() const { return m_entries.empty(); }
    void clear();

    // Memory the steps hold: their text and an estimate of the containers.
    [[nodiscard]] std::size_t Bytes() const;
    [[nodiscard]] std::size_t KeyframeCount() const;

    enum class Rewrite : std::uint8_t { Keep, Drop, Fail };
    // Every step rewritten in order (a language switch, a load into another
    // program); a dropped step is left out. Nothing when one fails.
    [[nodiscard]] std::optional<RollbackHistory> Rewritten(
        const std::function<Rewrite(SaveSnapshot&, const Step&)>& rewrite) const;

    // The newest `count` steps as a save keeps them: the first whole, each
    // other the change from the one before.
    [[nodiscard]] std::vector<SavedRollbackStep> Saved(std::size_t count) const;
    // The ring the steps of a save describe, every step on `program`;
    // nothing when they do not form one chain.
    [[nodiscard]] static std::optional<RollbackHistory> FromSaved(
        const std::vector<SavedRollbackStep>& steps, const std::shared_ptr<const vn::Program>& program,
        std::size_t capacity = 64);

private:
    struct Entry {
        Step step;
        SectionDelta delta;
        std::shared_ptr<const vn::Program> program;
    };

    // The state of step `index` (the newest is m_tip) / rebuilt from its keyframe.
    [[nodiscard]] std::optional<SnapshotSections> Sections(std::size_t index) const;
    [[nodiscard]] std::optional<SnapshotSections> ChainSections(std::size_t index) const;
    void Push(const Step& step, SnapshotSections sections, std::shared_ptr<const vn::Program> program);
    void ResetTip();
    // Drops the oldest steps past the capacity.
    void Trim();

    std::deque<Entry> m_entries;
    // The newest step's whole state, what the next step is a change from.
    SnapshotSections m_tip;
    std::size_t m_capacity;
};

}  // namespace px::progress
