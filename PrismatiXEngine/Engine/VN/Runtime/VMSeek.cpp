#include "Engine/VN/Runtime/VM.h"

#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <set>
#include <span>
#include <utility>

// Seeking: bringing the story to an operation at once (Play from here, the
// Preview's SeekStory), replaying the choices of a branch path on the way.

namespace px::vn {

ProgramSeekStatus VM::LoadCompiledProgramAt(Program program,
                                            const std::string& scriptPath,
                                            const int operationIndex) {
    if (!program.errors.empty()) return ProgramSeekStatus::InvalidProgram;
    if (operationIndex < 0 ||
        operationIndex >= static_cast<int>(program.code.size())) {
        return ProgramSeekStatus::InvalidOperation;
    }

    m_callStack.clear(); m_vars.SetLocalFrames({});
    m_debugResumeState.reset();
    InstallProgram(std::move(program));
    m_scriptPath = scriptPath;
    m_pc = 0;
    m_pendingVoice.clear();
    m_choices.clear(); m_choiceTimeout.reset();
    m_textSpeed = m_config.defaultTextSpeed;
    m_state = VMState::Idle;
    m_skipBacklogOnce = false;
    m_skipBreakOnce = false;
    m_stepping = false;
    m_stepBudget = 0;
    m_safetyRejected = false;

    return ReplayCompiledProgramAt(operationIndex);
}

ProgramSeekStatus VM::ReplayCompiledProgramAt(
    const int operationIndex, const std::span<const int> branchPath,
    std::size_t* choicesConsumed) {
    if (operationIndex < 0 ||
        operationIndex >= static_cast<int>(m_program->code.size())) {
        return ProgramSeekStatus::InvalidOperation;
    }
    std::size_t consumedChoices = 0;
    if (choicesConsumed) *choicesConsumed = 0;
    if (m_state == VMState::WaitingVideo ||
        (m_state == VMState::WaitingExternal && !m_safetyRejected)) {
        return ProgramSeekStatus::UnsupportedBlockingState;
    }

    m_seekTargetPc = operationIndex;
    m_seeking = true;
    m_safetyRejected = false;
    // A seek is a skip: backgrounds, characters and tweens crossed on the way
    // (and the target's own) land in their final state at once. Otherwise a
    // seek that stops paused, which does not tick the stage, would keep the
    // previous background and a character faded in at zero opacity.
    m_stage.SetFastForward(true);

    std::set<int> retainedBreakpoints = std::move(m_breakpoints);
    m_breakpoints.clear();
    ProgramSeekStatus result = ProgramSeekStatus::Unreachable;
    // Stops a seek that never arrives. A [while] loop passes its lines many
    // times, so the budget is not tied to the program's length alone.
    const int budgetLimit =
        std::max(65536, static_cast<int>(m_program->code.size()) * 4);

    Run();
    for (int budget = 0; budget < budgetLimit; ++budget) {
        if (m_state == VMState::Paused && m_pc == operationIndex) {
            m_seekTargetPc.reset();
            PresentPendingLine();
            DebugStep();
            result = m_safetyRejected ? ProgramSeekStatus::UnsafeOperation
                                      : ProgramSeekStatus::Applied;
            break;
        }
        if (m_safetyRejected) {
            result = ProgramSeekStatus::UnsafeOperation;
            break;
        }
        if (m_state == VMState::WaitingClick) {
            m_dialogue.ShowAll();
            OnAdvance();
            continue;
        }
        if (m_state == VMState::WaitingTimer) {
            EndTimerWait();
            m_state = VMState::Idle;
            Run();
            continue;
        }
        if (m_state == VMState::WaitingChoice) {
            if (consumedChoices >= branchPath.size()) {
                result = ProgramSeekStatus::ChoicePathRequired;
                break;
            }
            const int choice = branchPath[consumedChoices];
            // kChoiceTimedOut: the timed choice ran out.
            if (choice == kChoiceTimedOut && m_choiceTimeout) {
                ExpireChoice();
                ++consumedChoices;
                if (choicesConsumed) *choicesConsumed = consumedChoices;
                continue;
            }
            if (choice < 0 || choice >= static_cast<int>(m_choices.size()) ||
                m_choices[static_cast<std::size_t>(choice)].disabled) {
                result = ProgramSeekStatus::ChoicePathRequired;
                break;
            }
            SelectChoice(choice);
            ++consumedChoices;
            if (choicesConsumed) *choicesConsumed = consumedChoices;
            continue;
        }
        if (m_state == VMState::WaitingExternal && m_passWaits && !m_safetyRejected &&
            m_settleExternal && m_settleExternal()) {
            m_state = VMState::Idle;
            Run();
            continue;
        }
        if (m_state == VMState::WaitingVideo ||
            m_state == VMState::WaitingExternal) {
            result = ProgramSeekStatus::UnsupportedBlockingState;
            break;
        }
        if (m_state == VMState::Finished || m_state == VMState::Paused) break;
        Run();
    }

    m_breakpoints = std::move(retainedBreakpoints);
    m_seekTargetPc.reset();
    PresentPendingLine();
    m_seeking = false;
    m_stepping = false;
    m_stepBudget = 0;
    m_stage.SetFastForward(m_fastForward);
    if (result == ProgramSeekStatus::Applied) m_stage.SettleTransitions();
    return result;
}

}  // namespace px::vn
