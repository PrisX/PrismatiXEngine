#include "Engine/VN/Runtime/VM.h"

#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <vector>
#include <string>
#include <utility>

// Choices: collecting an option block, skipping it, selecting an option and
// counting a timed choice down.

namespace px::vn {

namespace {
using K = OperandKey;

// A frame longer than this (a stall, a window dragged) counts as this much,
// so a timed choice never runs out in one jump.
constexpr float kLongestCountedFrameSeconds = 0.25f;

// A Scenario statement label right before the choice it labels (they share
// a source). A Story label between two choices has its own and ends the first.
bool StatementLabelBeforeChoice(const std::vector<Command>& code, const std::size_t index) {
    return code[index].opcode == CommandOpcode::Label && index + 1 < code.size() &&
           code[index + 1].opcode == CommandOpcode::Choice &&
           code[index].sourceId == code[index + 1].sourceId;
}
}  // namespace

void VM::CollectChoices() {
    m_choices.clear();
    m_choiceTimeout.reset();
    m_skipChoiceFrame = false;
    // What the generator was before the options drew (a random condition or
    // {=N}): asking them again from there repeats the same draws.
    const std::uint64_t randomBefore = m_randomState;
    const Program& program = *m_program;
    const auto& code = program.code;
    int i = m_pc;
    bool inBlock = false;
    int written = 0;
    // The first option carries a timed choice's settings.
    std::optional<ChoiceTimeout> timeout;
    int timeoutOption = 0;
    while (i < static_cast<int>(code.size())) {
        const auto index = static_cast<std::size_t>(i);
        if (code[index].opcode == CommandOpcode::Choice) {
            const Operands ops = program.OperandsAt(index);
            if (!inBlock && ops.Has(K::timeout) &&
                (!ops.Text(K::timeoutTarget).empty() || ops.Int(K::timeoutOption, 0) > 0)) {
                timeout = ChoiceTimeout{};
                timeout->totalMs = timeout->remainingMs =
                    static_cast<std::uint64_t>(std::max(0, ops.Int(K::timeout, 0)));
                timeout->target = ops.Text(K::timeoutTarget);
                timeoutOption = ops.Int(K::timeoutOption, 0);
                timeout->option = timeoutOption > 0;
            }
            inBlock = true;
            ++written;
            // A conditional option (Story `if=`) is offered only while true;
            // with else=disabled it is shown greyed out instead of hidden.
            const Operand* condition = ops.Find(K::condition);
            const bool offered = !condition || !condition->Is(operand::kInTyped) ||
                                 (ops.ExpressionOf(K::condition)
                                      ? EvaluateCompiled(*ops.ExpressionOf(K::condition), code[index])
                                      : EvaluateExpression(*code[index].FindTyped("condition"), code[index]));
            const bool greyed = !offered && ops.Text(K::otherwise) == "disabled";
            if (offered || greyed) {
                // The translation, then inline [if]s, then {…}, as for a line.
                Choice choice{ShowText(FilterText(ops.Text({K::text, K::value}), ops.Text(K::textId)), code[index]),
                              ops.Text(K::target), code[index].sourceId, code[index].operationId};
                if (greyed) {
                    choice.disabled = true;
                    choice.reason = m_vars.Substitute(ops.Text(K::reason));
                }
                if (timeout && written == timeoutOption && !greyed)
                    timeout->choice = static_cast<int>(m_choices.size());
                m_choices.push_back(std::move(choice));
            }
            ++i;
            continue;
        }
        // Scenario IR emits a stable statement label before every command.
        // Labels between linked Choice nodes are metadata, not a block break.
        // A Story label (its own source) starts another choice.
        if (inBlock && StatementLabelBeforeChoice(code, index)) {
            ++i;
            continue;
        }
        break;
    }
    m_choiceTimeout = std::move(timeout);
    m_choiceRandomState = m_randomState != randomBefore ? std::optional(randomBefore) : std::nullopt;
}

void VM::RefreshPendingChoice() {
    // A save or checkpoint at a choice keeps the options it offered. Asked
    // again from the program that runs now (by the options' stable IDs, from
    // the start of the block), each option's text, condition, greyed-out
    // state and reason, target and [set] lines are the current Story's, for
    // the variables as loaded. Draws repeat from where the options first drew.
    if (m_state != VMState::WaitingChoice || m_pc < 0 ||
        m_pc >= static_cast<int>(m_program->code.size()) ||
        m_program->code[static_cast<std::size_t>(m_pc)].opcode != CommandOpcode::Choice)
        return;
    const auto saved = m_choiceTimeout;
    const bool skipFrame = m_skipChoiceFrame;
    if (m_choiceRandomState) m_randomState = *m_choiceRandomState;
    CollectChoices();
    m_skipChoiceFrame = skipFrame;
    // The countdown keeps the time it had; a choice that is timed only now
    // starts its own.
    if (saved && m_choiceTimeout) m_choiceTimeout->remainingMs = std::min(saved->remainingMs, m_choiceTimeout->totalMs);
    // Nothing left to pick (and no countdown): the story goes on after the
    // choice, as when it is first reached.
    if (!AnyChoiceSelectable() && !(m_choiceTimeout && m_choiceTimeoutsEnabled)) {
        m_choices.clear();
        m_choiceTimeout.reset();
        m_choiceRandomState.reset();
        SkipChoiceBlock();
        m_state = VMState::Running;
    }
}

bool VM::AnyChoiceSelectable() const {
    return std::ranges::any_of(m_choices, [](const Choice& choice) { return !choice.disabled; });
}

void VM::SkipChoiceBlock() {
    const auto& code = m_program->code;
    while (m_pc < static_cast<int>(code.size())) {
        const auto index = static_cast<std::size_t>(m_pc);
        if (code[index].opcode == CommandOpcode::Choice) { ++m_pc; continue; }
        if (StatementLabelBeforeChoice(code, index)) { ++m_pc; continue; }
        break;
    }
}

void VM::SelectChoice(int index) {
    if (m_state != VMState::WaitingChoice || index < 0 ||
        index >= static_cast<int>(m_choices.size()) ||
        m_choices[static_cast<std::size_t>(index)].disabled) {
        return;
    }
    const Choice chosen = m_choices[index];
    if (m_choiceSeenHook) {
        const std::string source = chosen.sourceId.empty()
                                       ? std::to_string(index)
                                       : chosen.sourceId;
        const std::string operation = chosen.operationId.empty()
                                          ? source
                                          : chosen.operationId;
        m_choiceSeenHook(m_program->documentId + ":" + source + ":" + operation);
    }
    m_backlog.Push("", chosen.text, "", /*isChoice=*/true, chosen.sourceId,
                   chosen.operationId);
    m_choices.clear();
    m_choiceTimeout.reset();
    // What the option sets (Story [set]/[add] lines under it), before the
    // story goes on; read from the running program, so a save made at the
    // choice sets what the current Story says.
    for (const Command& command : m_program->code) {
        if (command.opcode != CommandOpcode::Choice || command.operationId != chosen.operationId ||
            command.sourceId != chosen.sourceId)
            continue;
        if (const Variant* sets = command.FindTyped("set"); sets && sets->AsArray())
            for (const Variant& entry : *sets->AsArray())
                if (const auto* assignment = entry.AsObject()) Assign(*assignment, command);
        break;
    }
    // Step past the whole consecutive choice block first; a choice without a
    // target then continues after the block instead of re-prompting the rest.
    SkipChoiceBlock();
    JumpToTarget(chosen.target);
    Run();
}

void VM::UpdateChoiceTimeout(const float dt) {
    // Only the frames the story itself runs count: the Player does not
    // update the story while a menu, the backlog or a dialog is open, holds
    // it while the window is unfocused or the app is in the background, and
    // a seek or rollback never reaches here.
    if (m_state != VMState::WaitingChoice || !m_choiceTimeout || m_seeking) return;
    if (!m_choiceTimeoutsEnabled) {
        // Turned off with nothing to pick: go on, as an untimed choice does.
        if (!AnyChoiceSelectable()) ExpireChoice();
        return;
    }
    if (m_choiceTimeoutHeld || dt <= 0.0f) return;
    if (std::exchange(m_skipChoiceFrame, false)) return;
    const auto elapsed = static_cast<std::uint64_t>(
        std::min(dt, kLongestCountedFrameSeconds) * 1000.0f + 0.5f);
    if (elapsed < m_choiceTimeout->remainingMs) {
        m_choiceTimeout->remainingMs -= elapsed;
        return;
    }
    if (m_choiceTimeoutHook) m_choiceTimeoutHook();
    ExpireChoice();
}

bool VM::TimeOutChoice() {
    if (m_state != VMState::WaitingChoice || !m_choiceTimeout) return false;
    ExpireChoice();
    return true;
}

void VM::ExpireChoice() {
    const ChoiceTimeout expired = std::move(*m_choiceTimeout);
    m_choiceTimeout.reset();
    if (expired.option && expired.choice >= 0 && expired.choice < static_cast<int>(m_choices.size()) &&
        !m_choices[static_cast<std::size_t>(expired.choice)].disabled) {
        SelectChoice(expired.choice);
        return;
    }
    // default=<n> that cannot be picked now: the story goes on after the
    // choice, so waiting never gets past the option's condition. A label
    // (default=<label>) is gone to without choosing anything.
    m_choices.clear();
    SkipChoiceBlock();
    m_state = VMState::Idle;
    if (!expired.option) JumpToTarget(expired.target);
    Run();
}

}  // namespace px::vn
