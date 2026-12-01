#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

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
template <class Checkpoint>
class RollbackHistory {
public:
    struct Entry {
        Checkpoint checkpoint;
        // Backlog sequences of the step's first and last line.
        std::uint64_t firstBacklogSequence = 0;
        std::uint64_t backlogSequence = 0;
        // The step's line goes on by itself ([nw]).
        bool flowsOn = false;
    };

    explicit RollbackHistory(const std::size_t capacity = 64) : m_capacity(capacity) {}

    // The story showed backlog entries `first`..`last` and is now at
    // `checkpoint`. `flowsOn`: its line goes on by itself; `startsWithLine`:
    // the first new entry is a line (not a picked choice), so it can be what
    // the step before flowed into.
    void Record(Checkpoint checkpoint, const std::uint64_t first, const std::uint64_t last,
                const bool flowsOn, const bool startsWithLine) {
        Entry entry{std::move(checkpoint), first, last, flowsOn};
        if (!m_entries.empty() && m_entries.back().flowsOn && startsWithLine) {
            entry.firstBacklogSequence = m_entries.back().firstBacklogSequence;
            m_entries.pop_back();
        }
        m_entries.push_back(std::move(entry));
        while (m_entries.size() > m_capacity) m_entries.pop_front();
    }

    // Where one step back goes: the step before the one on screen.
    [[nodiscard]] const Entry* StepBackTarget() const {
        return m_entries.size() < 2 ? nullptr : &m_entries[m_entries.size() - 2];
    }
    // After the target was restored: it is the step on screen.
    void StepBack() {
        if (m_entries.size() >= 2) m_entries.pop_back();
    }
    // The newest step that showed the backlog line `sequence`.
    [[nodiscard]] std::optional<std::size_t> Find(const std::uint64_t sequence) const {
        for (std::size_t index = m_entries.size(); index > 0; --index) {
            const Entry& entry = m_entries[index - 1];
            if (sequence >= entry.firstBacklogSequence && sequence <= entry.backlogSequence) return index - 1;
        }
        return std::nullopt;
    }
    // After restoring entry `index`: it is the step on screen.
    void TruncateAfter(const std::size_t index) {
        if (index + 1 < m_entries.size())
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index + 1), m_entries.end());
    }

    [[nodiscard]] const Entry& operator[](const std::size_t index) const { return m_entries[index]; }
    [[nodiscard]] std::size_t size() const { return m_entries.size(); }
    [[nodiscard]] bool empty() const { return m_entries.empty(); }
    void clear() { m_entries.clear(); }
    auto begin() { return m_entries.begin(); }
    auto end() { return m_entries.end(); }
    auto begin() const { return m_entries.begin(); }
    auto end() const { return m_entries.end(); }

private:
    std::deque<Entry> m_entries;
    std::size_t m_capacity;
};

}  // namespace px::progress
