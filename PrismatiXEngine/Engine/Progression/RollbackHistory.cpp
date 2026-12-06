#include "Engine/Progression/RollbackHistory.h"

#include <algorithm>
#include <utility>

namespace px::progress {

bool RollbackHistory::Record(const SaveSnapshot& checkpoint, const std::uint64_t first, const std::uint64_t last,
                             const bool flowsOn, const bool startsWithLine) {
    auto sections = SnapshotToSections(checkpoint);
    if (!sections) return false;
    Step step{first, last, flowsOn};
    if (!m_entries.empty() && m_entries.back().step.flowsOn && startsWithLine) {
        step.firstBacklogSequence = m_entries.back().step.firstBacklogSequence;
        m_entries.pop_back();
        ResetTip();
    }
    Push(step, std::move(*sections), checkpoint.runtimeProgram);
    Trim();
    return true;
}

void RollbackHistory::Trim() {
    while (m_entries.size() > m_capacity) {
        // The step after the oldest becomes whole before the oldest goes.
        if (m_entries.size() >= 2 && !m_entries[1].delta.keyframe) {
            if (const auto second = Sections(1)) m_entries[1].delta = KeyframeOf(*second);
        }
        m_entries.pop_front();
    }
}

void RollbackHistory::Push(const Step& step, SnapshotSections sections, std::shared_ptr<const vn::Program> program) {
    // Changes since the newest whole step; a chain is at most kKeyframeInterval long.
    std::size_t chain = 0;
    while (chain < m_entries.size() && !m_entries[m_entries.size() - 1 - chain].delta.keyframe) ++chain;
    const bool keyframe = m_entries.empty() || chain + 1 >= kKeyframeInterval;
    m_entries.push_back({step, keyframe ? KeyframeOf(sections) : DiffSections(m_tip, sections), std::move(program)});
    m_tip = std::move(sections);
}

void RollbackHistory::ResetTip() {
    m_tip = {};
    if (m_entries.empty()) return;
    if (auto tip = ChainSections(m_entries.size() - 1)) m_tip = std::move(*tip);
    else m_entries.clear();  // unreachable: the chain was written by Push
}

std::optional<SnapshotSections> RollbackHistory::Sections(const std::size_t index) const {
    if (index + 1 == m_entries.size()) return m_tip;
    return ChainSections(index);
}

std::optional<SnapshotSections> RollbackHistory::ChainSections(const std::size_t index) const {
    if (index >= m_entries.size()) return std::nullopt;
    std::size_t start = index;
    while (start > 0 && !m_entries[start].delta.keyframe) --start;
    if (!m_entries[start].delta.keyframe) return std::nullopt;
    SnapshotSections sections;
    for (std::size_t step = start; step <= index; ++step)
        if (!ApplyDelta(sections, m_entries[step].delta)) return std::nullopt;
    return sections;
}

std::optional<SaveSnapshot> RollbackHistory::Snapshot(const std::size_t index) const {
    const auto sections = Sections(index);
    if (!sections) return std::nullopt;
    auto snapshot = SnapshotFromSections(*sections);
    if (snapshot) snapshot->runtimeProgram = m_entries[index].program;
    return snapshot;
}

std::optional<std::size_t> RollbackHistory::StepBackTarget() const {
    if (m_entries.size() < 2) return std::nullopt;
    return m_entries.size() - 2;
}

void RollbackHistory::StepBack() {
    if (m_entries.size() < 2) return;
    m_entries.pop_back();
    ResetTip();
}

std::optional<std::size_t> RollbackHistory::Find(const std::uint64_t sequence) const {
    for (std::size_t index = m_entries.size(); index > 0; --index) {
        const Step& step = m_entries[index - 1].step;
        if (sequence >= step.firstBacklogSequence && sequence <= step.backlogSequence) return index - 1;
    }
    return std::nullopt;
}

void RollbackHistory::TruncateAfter(const std::size_t index) {
    if (index + 1 >= m_entries.size()) return;
    m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index + 1), m_entries.end());
    ResetTip();
}

void RollbackHistory::clear() {
    m_entries.clear();
    m_tip = {};
}

std::size_t RollbackHistory::Bytes() const {
    std::size_t bytes = m_tip.Bytes();
    for (const auto& entry : m_entries) bytes += sizeof(Entry) + entry.delta.Bytes();
    return bytes;
}

std::size_t RollbackHistory::KeyframeCount() const {
    return static_cast<std::size_t>(std::count_if(m_entries.begin(), m_entries.end(),
                                                  [](const Entry& entry) { return entry.delta.keyframe; }));
}

std::optional<RollbackHistory> RollbackHistory::Rewritten(
    const std::function<Rewrite(SaveSnapshot&, const Step&)>& rewrite) const {
    RollbackHistory out(m_capacity);
    for (std::size_t index = 0; index < m_entries.size(); ++index) {
        auto snapshot = Snapshot(index);
        if (!snapshot) return std::nullopt;
        const Rewrite result = rewrite(*snapshot, m_entries[index].step);
        if (result == Rewrite::Fail) return std::nullopt;
        if (result == Rewrite::Drop) continue;
        auto sections = SnapshotToSections(*snapshot);
        if (!sections) return std::nullopt;
        out.Push(m_entries[index].step, std::move(*sections), snapshot->runtimeProgram);
    }
    return out;
}

std::vector<SavedRollbackStep> RollbackHistory::Saved(const std::size_t count) const {
    std::vector<SavedRollbackStep> steps;
    const std::size_t kept = std::min(count, m_entries.size());
    if (kept == 0) return steps;
    const std::size_t first = m_entries.size() - kept;
    auto previous = Sections(first);
    if (!previous) return steps;
    steps.push_back({m_entries[first].step.firstBacklogSequence, m_entries[first].step.backlogSequence,
                     m_entries[first].step.flowsOn, KeyframeOf(*previous)});
    for (std::size_t index = first + 1; index < m_entries.size(); ++index) {
        const Entry& entry = m_entries[index];
        SnapshotSections current = *previous;
        if (!ApplyDelta(current, entry.delta)) return {};
        steps.push_back({entry.step.firstBacklogSequence, entry.step.backlogSequence, entry.step.flowsOn,
                         entry.delta.keyframe ? DiffSections(*previous, current) : entry.delta});
        previous = std::move(current);
    }
    return steps;
}

std::optional<RollbackHistory> RollbackHistory::FromSaved(const std::vector<SavedRollbackStep>& steps,
                                                          const std::shared_ptr<const vn::Program>& program,
                                                          const std::size_t capacity) {
    RollbackHistory out(capacity);
    if (steps.empty()) return out;
    if (!steps.front().delta.keyframe) return std::nullopt;
    SnapshotSections sections;
    for (const auto& saved : steps) {
        if (!ApplyDelta(sections, saved.delta)) return std::nullopt;
        out.Push({saved.firstBacklogSequence, saved.backlogSequence, saved.flowsOn}, sections, program);
    }
    out.Trim();
    return out;
}

}  // namespace px::progress
