#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace px::progress {

// A game state as the sections of its save JSON (the save envelope without
// its integrity hash), each kept as compact JSON text. The rollback ring and
// the steps a save keeps store a step as the change from the step before.
struct SnapshotSections {
    // Every top-level field and every field of "state" ("state.vm",
    // "state.stage"...) except the ones below, replaced whole when it changes.
    std::map<std::string, std::string> whole;
    // "state.values": each typed variable by name.
    std::map<std::string, std::string> values;
    // "state.backlog" and "state.nvlLines": one text per line, so a step
    // keeps the lines it shares with the step before and adds the rest.
    std::map<std::string, std::vector<std::string>> lists;

    [[nodiscard]] std::size_t Bytes() const;
    bool operator==(const SnapshotSections&) const = default;
};

// What changed from one state to the next. A keyframe is the change from
// nothing: the whole state.
struct SectionDelta {
    struct ListChange {
        // The lines of the step before that stay, then the lines added.
        std::size_t keep = 0;
        std::vector<std::string> append;
        bool operator==(const ListChange&) const = default;
    };
    bool keyframe = false;
    // A section or variable without a value is gone (an optional field such
    // as "state.storyAuto", a variable no longer set).
    std::map<std::string, std::optional<std::string>> whole;
    std::map<std::string, std::optional<std::string>> values;
    std::map<std::string, ListChange> lists;

    [[nodiscard]] std::size_t Bytes() const;
    bool operator==(const SectionDelta&) const = default;
};

// The change that turns `from` into `to`.
[[nodiscard]] SectionDelta DiffSections(const SnapshotSections& from, const SnapshotSections& to);
// The whole of `state` as a keyframe.
[[nodiscard]] SectionDelta KeyframeOf(const SnapshotSections& state);
// Applies a change; a keyframe replaces the state. False when the change
// keeps more lines than `state` has (it was made from another state).
[[nodiscard]] bool ApplyDelta(SnapshotSections& state, const SectionDelta& delta);

// A rollback step a save keeps: which backlog lines it showed and the
// change from the step before (the first step is a keyframe).
struct SavedRollbackStep {
    std::uint64_t firstBacklogSequence = 0;
    std::uint64_t backlogSequence = 0;
    bool flowsOn = false;
    SectionDelta delta;
    bool operator==(const SavedRollbackStep&) const = default;
};

}  // namespace px::progress
