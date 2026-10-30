#include "Engine/VN/Runtime/VM.h"

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/IO/VFS.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Scenario/ScenarioDocument.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/Support/Logger.h"

#include <algorithm>
#include <utility>

namespace px::vn {

namespace {
using K = OperandKey;

// A cue's own level in 0..1, from the story's `volume` percentage.
float CueGain(const Operands& ops) {
    return std::clamp(ops.Float(K::volume, 100.0f), 0.0f, 100.0f) / 100.0f;
}

// Explicit image framing from x/y/zoom/rotate/anchor ("ax,ay"). Omitted
// fields keep `base`, so [bg same x=...] pans without resetting the zoom. The
// from-* form reads from_x/from_y/from_zoom with the target as the default.
std::optional<Stage::Placement> ParsePlacement(
    const Operands& ops, const std::optional<Stage::Placement>& base = std::nullopt) {
    if (!ops.Has(K::x) && !ops.Has(K::y) && !ops.Has(K::zoom) &&
        !ops.Has(K::rotate) && !ops.Has(K::anchor))
        return std::nullopt;
    Stage::Placement placement = base.value_or(Stage::Placement{});
    if (ops.Has(K::x)) placement.x = ops.Float(K::x, 0.0f);
    if (ops.Has(K::y)) placement.y = ops.Float(K::y, 0.0f);
    if (ops.Has(K::zoom)) placement.zoom = std::max(0.001f, ops.Float(K::zoom, 1.0f));
    if (ops.Has(K::rotate)) placement.rotation = ops.Float(K::rotate, 0.0f);
    if (const Operand* anchor = ops.Arg(K::anchor); anchor && anchor->Is(operand::kAnchor)) {
        placement.anchored = true;
        placement.anchorX = anchor->number;
        placement.anchorY = anchor->number2;
    }
    return placement;
}

std::optional<Stage::Placement> ParseFromPlacement(
    const Operands& ops, const std::optional<Stage::Placement>& target) {
    if (!target || (!ops.Has(K::from_x) && !ops.Has(K::from_y) && !ops.Has(K::from_zoom)))
        return std::nullopt;
    Stage::Placement from = *target;
    if (ops.Has(K::from_x)) from.x = ops.Float(K::from_x, 0.0f);
    if (ops.Has(K::from_y)) from.y = ops.Float(K::from_y, 0.0f);
    if (ops.Has(K::from_zoom)) from.zoom = std::max(0.001f, ops.Float(K::from_zoom, 1.0f));
    return from;
}

// `transition` defaults to true; none, false and 0 turn it off.
bool TruthyFlag(const Operands& ops) {
    const Operand* value = ops.Arg(K::transition);
    return !value || !value->Is(operand::kNone | operand::kFalse | operand::kZero);
}

// A `loop`/`skippable` style flag: false and 0 turn it off.
bool NotFalse(const Operand* value, const bool fallback) {
    if (!value) return fallback;
    return !value->Is(operand::kFalse | operand::kZero);
}

// A `wait` flag: empty, false, 0 and no turn it off.
bool WaitFlag(const Operand* value, const bool fallback) {
    if (!value) return fallback;
    return !value->Is(operand::kEmpty | operand::kFalse | operand::kZero | operand::kNo);
}

std::shared_ptr<const Program> EmptyProgram() {
    static const auto empty = std::make_shared<const Program>();
    return empty;
}

}  // namespace

VM::VM(io::VFS& vfs, audio::AudioEngine& audio, Stage& stage, Dialogue& dialogue,
       VariableStore& vars, Backlog& backlog)
    : m_vfs(vfs), m_audio(audio), m_stage(stage), m_dialogue(dialogue), m_vars(vars),
      m_backlog(backlog), m_program(EmptyProgram()) {
    m_textSpeed = m_config.defaultTextSpeed;
}

void VM::InstallProgram(Program program) {
    if (!program.Linked()) LinkProgram(program);
    m_program = std::make_shared<const Program>(std::move(program));
    m_extensionDescriptors.clear();
}

void VM::InstallProgram(std::shared_ptr<const Program> program) {
    if (!program) program = EmptyProgram();
    if (!program->Linked()) {
        Program linked = *program;
        LinkProgram(linked);
        program = std::make_shared<const Program>(std::move(linked));
    }
    m_program = std::move(program);
    m_extensionDescriptors.clear();
}

std::string VM::Resolve(const std::string& dir, const std::string& file) const {
    if (file.empty()) return "";
    if (file.find('/') != std::string::npos || file.find(':') != std::string::npos) {
        return file;
    }
    return dir + file;
}

bool VM::LoadProgram(const std::string& scriptPath) {
    const std::string path = Resolve(m_config.scriptDir, scriptPath);
    auto text = m_vfs.ReadText(path);
    if (!text) {
        PX_LOG_ERROR("VM: script not found '{}'", path);
        return false;
    }
    if (!path.ends_with(".pxscenario")) {
        PX_LOG_ERROR("VM: only strict Typed Format v4 .pxscenario files are executable: '{}'", path);
        return false;
    }
    auto document = scenario::ParseScenario(*text, path);
    Program program;
    if (!document) {
        for (const auto& diagnostic : document.Diagnostics()) {
            program.errors.push_back(diag::Describe(diagnostic));
        }
    } else {
        program = scenario::CompileScenario(document.Value(), *m_registry);
    }
    InstallProgram(std::move(program));
    for (const std::string& err : m_program->errors) {
        PX_LOG_ERROR("VM compile ({}) : {}", path, err);
    }
    if (!m_program->errors.empty()) return false;
    m_scriptPath = scriptPath;
    m_pc = 0;
    m_pendingVoice.clear();
    return true;
}

bool VM::LoadScript(const std::string& scriptPath) {
    m_callStack.clear();
    m_debugResumeState.reset();
    if (!LoadProgram(scriptPath)) {
        m_state = VMState::Finished;
        return false;
    }
    m_textSpeed = m_config.defaultTextSpeed;
    Run();
    return true;
}

bool VM::LoadScenarioText(const std::string_view text, const std::string& scriptPath) {
    m_callStack.clear();
    m_debugResumeState.reset();
    auto document = scenario::ParseScenario(text, scriptPath);
    if (!document) {
        Program failed;
        for (const auto& diagnostic : document.Diagnostics())
            failed.errors.push_back(diag::Describe(diagnostic));
        InstallProgram(std::move(failed));
        m_state = VMState::Finished;
        return false;
    }
    InstallProgram(scenario::CompileScenario(document.Value(), *m_registry));
    if (!m_program->errors.empty()) { m_state = VMState::Finished; return false; }
    m_scriptPath = scriptPath;
    m_pc = 0;
    m_pendingVoice.clear();
    m_textSpeed = m_config.defaultTextSpeed;
    Run();
    return true;
}

bool VM::LoadCompiledProgram(Program program, const std::string& scriptPath) {
    if (!program.Linked()) LinkProgram(program);
    return LoadCompiledProgram(std::make_shared<const Program>(std::move(program)), scriptPath);
}

bool VM::LoadCompiledProgram(std::shared_ptr<const Program> program,
                             const std::string& scriptPath) {
    m_callStack.clear();
    m_debugResumeState.reset();
    m_seekTargetPc.reset();
    m_seeking = false;
    m_safetyRejected = false;
    InstallProgram(std::move(program));
    if (!m_program->errors.empty()) {
        m_state = VMState::Finished;
        return false;
    }
    m_scriptPath = scriptPath;
    m_pc = 0;
    m_pendingVoice.clear();
    m_textSpeed = m_config.defaultTextSpeed;
    Run();
    return true;
}

bool VM::RestartAtLabel(const std::string_view label) {
    const int target = m_program->LabelIndex(std::string(label));
    return target >= 0 && RestartAt(target);
}

bool VM::RestartAt(const int target, const bool run) {
    if (target < 0 || target >= static_cast<int>(m_program->code.size())) return false;
    m_callStack.clear();
    m_debugResumeState.reset();
    m_seekTargetPc.reset();
    m_seeking = false;
    m_safetyRejected = false;
    m_pendingVoice.clear();
    m_choices.clear();
    m_pc = target;
    m_state = VMState::Idle;
    m_skipBacklogOnce = false;
    m_skipBreakOnce = false;
    m_stepping = false;
    m_stepBudget = 0;
    m_textSpeed = m_config.defaultTextSpeed;
    if (run) Run();
    return true;
}

ProgramSeekStatus VM::LoadCompiledProgramAt(Program program,
                                            const std::string& scriptPath,
                                            const int operationIndex) {
    if (!program.errors.empty()) return ProgramSeekStatus::InvalidProgram;
    if (operationIndex < 0 ||
        operationIndex >= static_cast<int>(program.code.size())) {
        return ProgramSeekStatus::InvalidOperation;
    }

    m_callStack.clear();
    m_debugResumeState.reset();
    InstallProgram(std::move(program));
    m_scriptPath = scriptPath;
    m_pc = 0;
    m_pendingVoice.clear();
    m_choices.clear();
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
    const int budgetLimit =
        std::max(16, static_cast<int>(m_program->code.size()) * 4);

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
            if (choice < 0 || choice >= static_cast<int>(m_choices.size())) {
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

std::optional<ProgramPatchStatus> VM::PatchRefusal(
    const Program& program, const std::string& scriptPath) const {
    if (!program.errors.empty()) return ProgramPatchStatus::InvalidProgram;
    if (scriptPath != m_scriptPath) return ProgramPatchStatus::ScriptMismatch;
    if (m_state == VMState::WaitingTimer ||
        m_state == VMState::WaitingVideo ||
        m_state == VMState::WaitingExternal) {
        return ProgramPatchStatus::UnsupportedState;
    }
    if (program.code.size() != m_program->code.size())
        return ProgramPatchStatus::StructuralChange;
    for (std::size_t index = 0; index < program.code.size(); ++index) {
        const Command& previous = m_program->code[index];
        const Command& next = program.code[index];
        if (previous.sourceId != next.sourceId || previous.type != next.type)
            return ProgramPatchStatus::StructuralChange;
    }

    const int activeIndex =
        m_state == VMState::WaitingClick && m_pc > 0 ? m_pc - 1 : m_pc;
    const std::string activeSource = CurrentSourceId();
    if (!activeSource.empty() &&
        (activeIndex < 0 ||
         activeIndex >= static_cast<int>(program.code.size()) ||
         program.code[static_cast<std::size_t>(activeIndex)].sourceId !=
             activeSource)) {
        return ProgramPatchStatus::MissingAnchor;
    }
    return std::nullopt;
}

void VM::ResumePatchedProgram(const int activeIndex) {
    if (m_state == VMState::WaitingClick && activeIndex >= 0 &&
        activeIndex < static_cast<int>(m_program->code.size())) {
        const auto index = static_cast<std::size_t>(activeIndex);
        if (m_program->instructions[index].sayLike)
            HandleSay(m_program->code[index], m_program->OperandsAt(index), false);
    } else if (m_state == VMState::WaitingChoice) {
        CollectChoices();
    }
}

ProgramPatchStatus VM::PatchCompiledProgram(Program program,
                                            const std::string& scriptPath) {
    if (const auto refused = PatchRefusal(program, scriptPath)) return *refused;
    const int activeIndex =
        m_state == VMState::WaitingClick && m_pc > 0 ? m_pc - 1 : m_pc;
    InstallProgram(std::move(program));
    ResumePatchedProgram(activeIndex);
    return ProgramPatchStatus::Applied;
}

ProgramPatchStatus VM::PatchCompiledProgram(std::shared_ptr<const Program> program,
                                            const std::string& scriptPath) {
    if (!program) return ProgramPatchStatus::InvalidProgram;
    if (const auto refused = PatchRefusal(*program, scriptPath)) return *refused;
    const int activeIndex =
        m_state == VMState::WaitingClick && m_pc > 0 ? m_pc - 1 : m_pc;
    InstallProgram(std::move(program));
    ResumePatchedProgram(activeIndex);
    return ProgramPatchStatus::Applied;
}

void VM::SeekTo(const std::string& scriptPath, int pc) {
    m_callStack.clear();
    m_debugResumeState.reset();
    if (LoadProgram(scriptPath)) {
        m_pc = pc;
        m_state = VMState::Idle;
        // A save made mid-line points at the say itself; re-executing it
        // re-displays the text, but its backlog entry was restored from the
        // save, so the next push must be skipped.
        if (pc >= 0 && pc < static_cast<int>(m_program->code.size()))
            m_skipBacklogOnce = m_program->instructions[static_cast<std::size_t>(pc)].sayLike;
    }
}

VMRuntimeState VM::CaptureState() const {
    VMRuntimeState state;
    state.scriptPath=m_scriptPath;state.pc=m_pc;state.state=m_state;state.choices=m_choices;
    state.callStack.reserve(m_callStack.size());for(const auto& frame:m_callStack)state.callStack.push_back({frame.script,frame.pc});
    state.speaker=m_speaker;state.pendingVoice=m_pendingVoice;state.textColor=m_textColor;
    state.outlineColor=m_outlineColor;state.textSpeed=m_textSpeed;state.textEffect=m_textEffect;
    state.chapter=m_chapter;state.currentBgm=m_currentBgm;state.currentLineSeen=m_currentLineSeen;
    if (m_state == VMState::WaitingTimer) {
        const std::uint64_t elapsed = m_nowMs >= m_timerStart ? m_nowMs - m_timerStart : 0;
        state.timerRemainingMs = elapsed >= m_timerMs ? 0 : m_timerMs - elapsed;
    }
    return state;
}

bool VM::RestoreState(const VMRuntimeState& state,std::uint64_t nowMs) {
    if(state.scriptPath.empty()||!LoadProgram(state.scriptPath))return false;
    return RestoreCompiledState(state, m_program, nowMs);
}

bool VM::RestoreCompiledState(const VMRuntimeState& state, Program program,
                              std::uint64_t nowMs) {
    if (state.scriptPath.empty() || !program.errors.empty()) return false;
    if (!program.Linked()) LinkProgram(program);
    return RestoreCompiledState(state, std::make_shared<const Program>(std::move(program)), nowMs);
}

bool VM::RestoreCompiledState(const VMRuntimeState& state,
                              std::shared_ptr<const Program> program,
                              std::uint64_t nowMs) {
    if (state.scriptPath.empty() || !program || !program->errors.empty()) return false;
    InstallProgram(std::move(program));
    if(state.pc<0||state.pc>static_cast<int>(m_program->code.size()))return false;
    m_scriptPath = state.scriptPath;
    m_pc=state.pc;m_state=state.state;m_choices=state.choices;m_callStack.clear();
    m_callStack.reserve(state.callStack.size());for(const auto& frame:state.callStack)m_callStack.push_back({frame.script,frame.pc});
    m_speaker=state.speaker;m_pendingVoice=state.pendingVoice;m_textColor=state.textColor;
    m_outlineColor=state.outlineColor;m_textSpeed=state.textSpeed;m_textEffect=state.textEffect;
    m_chapter=state.chapter;m_currentBgm=state.currentBgm;m_currentLineSeen=state.currentLineSeen;
    m_nowMs=nowMs;m_timerStart=nowMs;m_timerMs=state.timerRemainingMs;m_skipBacklogOnce=false;
    // A roll is not saved with the Stage: a save made during [credits]
    // resumes after it.
    m_creditsWait=false;m_timerUnskippable=false;
    if(m_state==VMState::WaitingTimer&&m_pc>0&&m_program->code[static_cast<std::size_t>(m_pc-1)].opcode==CommandOpcode::Credits)
        m_timerMs=0;
    m_skipBreakOnce=false;m_stepping=false;m_stepBudget=0;m_debugResumeState.reset();
    m_seekTargetPc.reset();m_seeking=false;m_safetyRejected=false;return true;
}

bool VM::Blocking() const {
    return m_state == VMState::WaitingClick || m_state == VMState::WaitingChoice ||
           m_state == VMState::WaitingTimer || m_state == VMState::WaitingVideo ||
           m_state == VMState::WaitingExternal;
}

VMRunResult VM::Run() {
    return RunSlice(m_config.maxInstructionsPerTick);
}

VMRunResult VM::RunSlice(const std::size_t maxInstructions) {
    const std::size_t sliceBudget = std::max<std::size_t>(1, maxInstructions);
    std::size_t executed = 0;
    m_waitRequested = false;
    const auto finishSlice = [this, &executed](const VMRunStatus status,
                                               const bool observableYield) {
        if (observableYield) m_instructionsWithoutObservableYield = 0;
        m_lastRunResult = {status, executed};
        return m_lastRunResult;
    };
    // Read the program on every instruction: a jump to another script or a
    // [return] across files replaces it.
    while (m_pc >= 0 && m_pc < static_cast<int>(m_program->code.size())) {
        const Program& program = *m_program;
        if (executed >= sliceBudget) {
            m_instructionsWithoutObservableYield += executed;
            if (m_instructionsWithoutObservableYield >=
                m_config.maxInstructionsWithoutYield) {
                const Command& stalled = program.code[static_cast<std::size_t>(m_pc)];
                diag::Diagnostic diagnostic{
                    .severity = diag::Severity::Fatal,
                    .code = "PXRUNTIME7311",
                    .category = "Runtime.VM",
                    .message = "Scenario exceeded the execution limit without yielding",
                    .details = "Add a dialogue, wait, choice, video, or asynchronous command to the loop."};
                ApplyDiagnosticSource(diagnostic, stalled);
                diag::Emit(std::move(diagnostic));
                m_state = VMState::Finished;
                return finishSlice(VMRunStatus::Faulted, true);
            }
            m_state = VMState::Running;
            return finishSlice(VMRunStatus::Yielded, false);
        }
        ++executed;
        const auto index = static_cast<std::size_t>(m_pc);
        const Command& cmd = program.code[index];

        if (m_seekTargetPc && m_pc == *m_seekTargetPc) {
            m_state = VMState::Paused;
            return finishSlice(VMRunStatus::AwaitingInput, true);
        }

        if (m_executionSafetyHook &&
            !m_executionSafetyHook(cmd, m_seeking)) {
            m_safetyRejected = true;
            m_state = VMState::WaitingExternal;
            return finishSlice(VMRunStatus::AwaitingInput, true);
        }

        // Debugger: pause after a single-step, or on a breakpoint line.
        if (m_stepping) {
            if (m_stepBudget <= 0) {
                m_stepping = false;
                m_state = VMState::Paused;
                return finishSlice(VMRunStatus::AwaitingInput, true);
            }
            --m_stepBudget;
        } else if (!m_breakpoints.empty() && m_breakpoints.count(cmd.line) != 0 &&
                   !m_skipBreakOnce) {
            m_state = VMState::Paused;
            return finishSlice(VMRunStatus::AwaitingInput, true);
        }
        m_skipBreakOnce = false;

        switch (Execute(cmd, program.OperandsAt(index))) {
            case Step::Next:
                ++m_pc;
                if (m_state == VMState::WaitingExternal || std::exchange(m_waitRequested, false))
                    return finishSlice(VMRunStatus::AwaitingInput, true);
                break;
            case Step::Continue:
                break;
            case Step::Await:
                return finishSlice(VMRunStatus::AwaitingInput, true);
            case Step::Finish:
                return finishSlice(VMRunStatus::Completed, true);
        }
    }
    m_state = VMState::Finished;
    return finishSlice(VMRunStatus::Completed, true);
}

VM::Step VM::StartTimer(const std::uint64_t milliseconds) {
    m_timerMs = milliseconds;
    m_timerStart = m_nowMs;
    m_state = VMState::WaitingTimer;
    return Step::Await;
}

// One switch over the opcode CommandRegistry resolved at load: every VM
// built-in has a case, Session and Player built-ins go to the command hook,
// and anything else is an extension command.
VM::Step VM::Execute(const Command& cmd, const Operands& ops) {
    switch (cmd.opcode) {
        case CommandOpcode::Text:
            // "text" is the Node Editor's dialogue command. With inline text
            // it is a full say; bare it only sets the speaker for the
            // following plain line.
            if (!ops.Has(K::value) && !ops.Has(K::text)) {
                ExecuteTextHeader(ops);
                return Step::Next;
            }
            [[fallthrough]];
        case CommandOpcode::Say:
            HandleSay(cmd, ops, !m_seeking);
            ++m_pc;
            m_state = VMState::WaitingClick;
            return Step::Await;
        case CommandOpcode::Choice:
            CollectChoices();
            // Every option hidden by its condition: there is nothing to ask.
            if (m_choices.empty()) {
                SkipChoiceBlock();
                return Step::Continue;
            }
            m_state = VMState::WaitingChoice;
            return Step::Await;
        case CommandOpcode::Credits:
            return ExecuteCredits(ops);
        case CommandOpcode::Wait:
            ++m_pc;
            return StartTimer(static_cast<std::uint64_t>(ops.Int(K::ms, 800)));
        case CommandOpcode::Camera:
            return ExecuteCamera(cmd, ops);
        case CommandOpcode::CharMove:
        case CommandOpcode::Move:
            return ExecuteMove(cmd, ops);
        case CommandOpcode::Anim:
        case CommandOpcode::Tween:
            return ExecuteAnimate(cmd, ops);
        case CommandOpcode::Video:
        case CommandOpcode::Movie:
            return ExecuteVideo(cmd, ops);
        case CommandOpcode::Branch: {
            const bool condition = EvaluateCondition(cmd, ops);
            const Operand* target = ops.Arg(condition ? K::trueTarget : K::falseTarget);
            if (target && target->Is(operand::kLabel) && target->side >= 0) {
                m_pc = target->side;
            } else if (!JumpToTarget(ops.Text(target))) {
                ++m_pc;
            }
            return Step::Continue;
        }
        case CommandOpcode::Label:
            ++m_pc;
            return Step::Continue;
        case CommandOpcode::Jump: {
            if (m_program->branch[static_cast<std::size_t>(m_pc)] >= 0) {
                m_pc = m_program->branch[static_cast<std::size_t>(m_pc)];
                return Step::Continue;
            }
            const Operand* target = ops.First({K::target, K::name});
            if (target && target->key == K::target && target->Is(operand::kLabel) &&
                target->side >= 0) {
                m_pc = target->side;
            } else if (!JumpToTarget(ops.Text(target))) {
                ++m_pc;
            }
            return Step::Continue;
        }
        case CommandOpcode::Call: {
            m_callStack.push_back(CallFrame{m_scriptPath, m_pc + 1});
            if (m_program->branch[static_cast<std::size_t>(m_pc)] >= 0) {
                m_pc = m_program->branch[static_cast<std::size_t>(m_pc)];
                return Step::Continue;
            }
            const Operand* target = ops.First({K::target, K::name});
            if (target && target->key == K::target && target->Is(operand::kLabel) &&
                target->side >= 0) {
                m_pc = target->side;
            } else if (!JumpToTarget(ops.Text(target))) {
                PX_LOG_WARN("VM: [call] target not found (line {})", cmd.line);
                m_callStack.pop_back();
                ++m_pc;
            }
            return Step::Continue;
        }
        case CommandOpcode::Return:
            if (!m_callStack.empty()) {
                const CallFrame frame = m_callStack.back();
                m_callStack.pop_back();
                if (frame.script != m_scriptPath && !LoadProgram(frame.script)) {
                    m_state = VMState::Finished;
                    return Step::Finish;
                }
                m_pc = frame.pc;
            } else {
                ++m_pc;
            }
            return Step::Continue;
        case CommandOpcode::Name:
        case CommandOpcode::Speaker:
            ExecuteTextHeader(ops);
            return Step::Next;
        case CommandOpcode::Bg:
            ExecuteBackground(ops);
            return Step::Next;
        case CommandOpcode::Layer:
            ExecuteLayer(ops);
            return Step::Next;
        case CommandOpcode::LayerClear:
            ExecuteLayerClear(ops);
            return Step::Next;
        case CommandOpcode::Char:
            ExecuteCharacter(cmd, ops);
            return Step::Next;
        case CommandOpcode::CharFace:
            ExecuteCharacterFace(cmd, ops);
            return Step::Next;
        case CommandOpcode::CharClear:
            m_stage.ClearCharacter(ops.Text({K::name, K::id}), TruthyFlag(ops));
            return Step::Next;
        case CommandOpcode::CharClearAll:
            m_stage.ClearCharacters(TruthyFlag(ops));
            return Step::Next;
        case CommandOpcode::Bgm:
            ExecuteBgm(ops);
            return Step::Next;
        case CommandOpcode::StopBgm:
            m_currentBgm.clear();
            m_audio.StopBGM(ops.Int(K::fade, 0));
            return Step::Next;
        case CommandOpcode::Se:
            ExecuteSe(ops);
            return Step::Next;
        case CommandOpcode::StopSe:
            m_audio.StopSE(ops.Int(K::fade, 0),
                           ops.Has(K::channel) ? ops.Int(K::channel, -1) : -1);
            return Step::Next;
        case CommandOpcode::StopVoice:
            m_audio.StopVoice();
            return Step::Next;
        case CommandOpcode::Voice:
            if (!m_fastForward)
                m_audio.PlayVoice(Resolve(m_config.voiceDir, ops.Text({K::file, K::value})));
            return Step::Next;
        case CommandOpcode::Var:
            ExecuteVar(ops);
            return Step::Next;
        case CommandOpcode::Chapter:
            m_chapter = ops.Text({K::title, K::value});
            return Step::Next;
        case CommandOpcode::Cg: {
            const std::string& id = ops.Text({K::id, K::image});
            const std::string& image = ops.Text({K::image, K::file});
            if (!image.empty())
                m_stage.SetBackground(Resolve(m_config.cgDir, image), TruthyFlag(ops));
            if (m_unlockHook && !id.empty()) m_unlockHook("cg", id);
            return Step::Next;
        }
        case CommandOpcode::Unlock: {
            static const std::string kScene = "scene";
            if (m_unlockHook) {
                const Operand* kind = ops.Arg(K::kind);
                m_unlockHook(kind ? ops.Text(kind) : kScene, ops.Text(K::id));
            }
            return Step::Next;
        }
        case CommandOpcode::Speed:
            m_textSpeed = ops.Int(K::value, m_config.defaultTextSpeed);
            return Step::Next;
        case CommandOpcode::Shake:
        case CommandOpcode::Quake:
            return ExecuteShake(cmd, ops);
        case CommandOpcode::ActorAction:
            return ExecuteActorAction(cmd, ops);
        case CommandOpcode::Nvl:
        case CommandOpcode::Adv:
        case CommandOpcode::Er:
        case CommandOpcode::NvlClear:
        case CommandOpcode::ScreenTransition:
        case CommandOpcode::StageMotion:
        case CommandOpcode::StageMotionStop:
        case CommandOpcode::Animation:
        case CommandOpcode::ScreenEffect:
        case CommandOpcode::Ambience:
        case CommandOpcode::StopAmbience:
        case CommandOpcode::Route:
        case CommandOpcode::AutoMode:
        case CommandOpcode::SkipControl:
        case CommandOpcode::TextInput:
        case CommandOpcode::HudVisibility:
            return Delegate(cmd);
        case CommandOpcode::None:
        case CommandOpcode::Count:
            break;
    }
    return ExecuteExtension(cmd);
}

VM::Step VM::Delegate(const Command& cmd) {
    // The hook may replace the running program (a host restarting the Story
    // from a command); keep the one `cmd` lives in until it returns.
    const auto running = m_program;
    if (m_commandHook && m_commandHook(cmd)) return Step::Next;
    PX_LOG_WARN("VM: unhandled command '{}' (line {})", cmd.type, cmd.line);
    return Step::Next;
}

VM::Step VM::ExecuteExtension(const Command& cmd) {
    const CommandDescriptor* descriptor = nullptr;
    if (m_registry->Generation() != m_extensionGeneration) {
        m_extensionDescriptors.clear();
        m_extensionGeneration = m_registry->Generation();
    }
    if (const auto found = m_extensionDescriptors.find(m_pc); found != m_extensionDescriptors.end()) {
        descriptor = found->second;
    } else {
        descriptor = m_registry->Find(cmd.type);
        m_extensionDescriptors.emplace(m_pc, descriptor);
    }
    if (!descriptor || !descriptor->executor) return Delegate(cmd);
    const auto running = m_program;
    CommandExecutionContext context = m_executionContext;
    const CommandExecutionResult result = descriptor->executor(context, cmd);
    if (result.state == CommandExecutionState::Suspended) {
        m_state = VMState::WaitingExternal;
    } else if (result.state == CommandExecutionState::Error) {
        for (auto diagnostic : result.status.Diagnostics()) {
            ApplyDiagnosticSource(diagnostic, cmd);
            diag::Emit(std::move(diagnostic));
        }
    }
    return Step::Next;
}

VM::Step VM::ExecuteCredits(const Operands& ops) {
    Stage::CreditsRoll roll;
    if (const Variant* items = ops.ValueOf(K::items); items && items->AsArray()) {
        for (const Variant& value : *items->AsArray()) {
            const auto* fields = value.AsObject();
            if (!fields) continue;
            Stage::CreditsItem item;
            const auto text = [&fields](const char* key) -> std::string {
                const auto found = fields->find(key);
                if (found == fields->end()) return {};
                if (const auto* reference = found->second.TryGet<ResourceRefValue>())
                    return reference->lastKnownPath;
                const auto* string = found->second.TryGet<std::string>();
                return string ? *string : std::string{};
            };
            item.text = text("text");
            item.image = text("image");
            if (!item.image.empty()) item.image = Resolve(m_config.bgDir, item.image);
            const auto heading = fields->find("heading");
            item.heading = heading != fields->end() && heading->second.TryGet<bool>() &&
                           *heading->second.TryGet<bool>();
            roll.items.push_back(std::move(item));
        }
    }
    roll.durationMs = std::max(1, ops.Int(K::ms, 30000));
    roll.size = ops.Int(K::size, 32);
    roll.color = ops.ColorOr(K::color, roll.color);
    roll.font = ops.Text(K::font);
    m_stage.StartCredits(std::move(roll));
    ++m_pc;
    m_timerMs = static_cast<std::uint64_t>(ops.Int(K::ms, 30000));
    m_timerStart = m_nowMs;
    m_creditsWait = true;
    m_timerUnskippable = ops.TextIs(K::skippable, operand::kFalse);
    m_state = VMState::WaitingTimer;
    return Step::Await;
}

VM::Step VM::ExecuteCamera(const Command& cmd, const Operands& ops) {
    Stage::TweenSpec spec;
    if (ops.Has(K::x)) { spec.hasX = true; spec.x = ops.Float(K::x, 0.0f); }
    if (ops.Has(K::y)) { spec.hasY = true; spec.y = ops.Float(K::y, 0.0f); }
    if (ops.Has(K::zoom)) {
        spec.hasScale = true;
        spec.scale = ops.Float(K::zoom, 1.0f);
    }
    spec.durationMs = ops.Int(K::duration, 600);
    static const std::string kOutCubic = "outCubic";
    const Operand* ease = ops.Arg(K::ease);
    spec.ease = ease ? ops.Text(ease) : kOutCubic;
    if (!m_stage.Animate("$camera", spec))
        PX_LOG_WARN("VM: [camera] invalid camera target (line {})", cmd.line);
    ++m_pc;
    if (WaitFlag(ops.Arg(K::wait), true) && spec.durationMs > 0)
        return StartTimer(static_cast<std::uint64_t>(spec.durationMs));
    return Step::Continue;
}

VM::Step VM::ExecuteMove(const Command& cmd, const Operands& ops) {
    const std::string& target = ops.Text({K::name, K::id});
    if (ops.Has(K::slot) || ops.Has(K::pos)) {
        const Operand* slot = ops.First({K::slot, K::pos});
        m_stage.MoveCharacter(target, Operands::Int(slot, 2));
    }
    Stage::TweenSpec spec;
    if (ops.Has(K::x)) { spec.hasX = true; spec.x = ops.Float(K::x, 0.0f); }
    if (ops.Has(K::y)) { spec.hasY = true; spec.y = ops.Float(K::y, 0.0f); }
    if (ops.Has(K::scale)) {
        spec.hasScale = true;
        spec.scale = ops.Float(K::scale, 1.0f);
    }
    if (ops.Has(K::rotate)) {
        spec.hasRotation = true;
        spec.rotation = ops.Float(K::rotate, 0.0f);
    }
    spec.durationMs = Operands::Int(ops.First({K::duration, K::time, K::ms}), 600);
    static const std::string kOutCubic = "outCubic";
    const Operand* ease = ops.Arg(K::ease);
    spec.ease = ease ? ops.Text(ease) : kOutCubic;
    if ((spec.hasX || spec.hasY || spec.hasScale || spec.hasRotation) &&
        !m_stage.Animate(target, spec)) {
        PX_LOG_WARN("VM: [move] target '{}' not found (line {})", target, cmd.line);
    }
    ++m_pc;
    if (WaitFlag(ops.Arg(K::wait), false))
        return StartTimer(static_cast<std::uint64_t>(std::max(0, spec.durationMs)));
    return Step::Continue;
}

VM::Step VM::ExecuteAnimate(const Command& cmd, const Operands& ops) {
    Stage::TweenSpec spec;
    if (ops.Has(K::x)) { spec.hasX = true; spec.x = ops.Float(K::x, 0.0f); }
    if (ops.Has(K::y)) { spec.hasY = true; spec.y = ops.Float(K::y, 0.0f); }
    if (ops.Has(K::scale) || ops.Has(K::zoom)) {
        spec.hasScale = true;
        spec.scale = Operands::Float(ops.First({K::scale, K::zoom}), 1.0f);
    }
    if (ops.Has(K::alpha) || ops.Has(K::opacity)) {
        spec.hasAlpha = true;
        spec.alpha = Operands::Float(ops.First({K::alpha, K::opacity}), 255.0f);
    }
    spec.durationMs = Operands::Int(ops.First({K::duration, K::time, K::ms}), 600);
    static const std::string kOutCubic = "outCubic";
    const Operand* ease = ops.Arg(K::ease);
    spec.ease = ease ? ops.Text(ease) : kOutCubic;
    const std::string& target = ops.Text({K::target, K::name});
    if (!m_stage.Animate(target, spec)) {
        PX_LOG_WARN("VM: [anim] target '{}' not found (line {})", target, cmd.line);
    }
    ++m_pc;
    if (WaitFlag(ops.Arg(K::wait), false))
        return StartTimer(static_cast<std::uint64_t>(std::max(0, spec.durationMs)));
    return Step::Continue;
}

VM::Step VM::ExecuteVideo(const Command& cmd, const Operands& ops) {
    const std::string& file = ops.Text({K::file, K::value});
    ++m_pc;
    if (m_passWaits) return Step::Continue;
    if (m_videoHook && !file.empty()) {
        m_state = VMState::WaitingVideo;
        m_videoHook(Resolve(m_config.videoDir, file), NotFalse(ops.Arg(K::skippable), true));
        return Step::Await;
    }
    PX_LOG_WARN("VM: [video] ignored (no video host) at line {}", cmd.line);
    return Step::Continue;
}

void VM::ExecuteTextHeader(const Operands& ops) {
    const std::string& speaker = ops.Text({K::speaker, K::name, K::value});
    if (!speaker.empty()) m_speaker = speaker;
    if (ops.Has(K::color)) m_textColor = ops.ColorOr(K::color, m_textColor);
    if (ops.Has(K::outline)) m_outlineColor = ops.ColorOr(K::outline, m_outlineColor);
    if (ops.Has(K::speed)) m_textSpeed = ops.Int(K::speed, m_textSpeed);
    // Text headers describe the following dialogue block. An omitted
    // effect intentionally clears the preceding block's effect.
    m_textEffect = ops.Text(K::effect);
    // A voice on the header belongs to the next spoken line.
    m_pendingVoice = ops.Text(K::voice);
}

void VM::ExecuteBackground(const Operands& ops) {
    const std::string file = Resolve(m_config.bgDir, ops.Text({K::file, K::value}));
    const int durationMs = Operands::Int(ops.First({K::time, K::ms}), 0);
    if (ops.Has(K::rule)) {
        m_stage.SetBackgroundRule(file, Resolve(m_config.ruleDir, ops.Text(K::rule)),
                                  durationMs > 0 ? durationMs : 600,
                                  ops.Int(K::vague, 64));
    } else {
        m_stage.SetBackground(file, TruthyFlag(ops), durationMs);
    }
    // Framing applies to a new background at once and pans or zooms an
    // unchanged one over the same duration.
    if (const auto placement = ParsePlacement(ops, m_stage.BackgroundPlacement())) {
        static const std::string kOutCubic = "outCubic";
        const Operand* ease = ops.Arg(K::ease);
        m_stage.PlaceBackground(placement, ParseFromPlacement(ops, placement),
                                durationMs, ease ? ops.Text(ease) : kOutCubic);
    }
}

void VM::ExecuteLayer(const Operands& ops) {
    const std::string& name = ops.Text({K::name, K::id});
    const Operand* fileOperand = ops.First({K::file, K::value});
    const std::string& file = ops.Text(fileOperand);
    const int durationMs = Operands::Int(ops.First({K::time, K::ms}), 0);
    if (ops.Has(K::clear) || (fileOperand && fileOperand->Is(operand::kNone))) {
        m_stage.FadeOutLayer(name, durationMs);
        return;
    }
    const bool existed = m_stage.HasLayer(name);
    const float x = ops.Float(K::x, 0.0f);
    const float y = ops.Float(K::y, 0.0f);
    const float zoom = std::max(0.001f, Operands::Float(ops.First({K::zoom, K::scale}), 1.0f));
    const int alpha = std::clamp(Operands::Int(ops.First({K::alpha, K::opacity}), 255), 0, 255);
    // A new layer with a duration fades in unless a start is authored.
    const int fromAlpha = std::clamp(
        ops.Int(K::from_alpha, !existed && durationMs > 0 ? 0 : alpha), 0, 255);
    const float fromX = ops.Has(K::from_x) ? ops.Float(K::from_x, 0.0f) : x;
    const float fromY = ops.Has(K::from_y) ? ops.Float(K::from_y, 0.0f) : y;
    const float fromZoom = ops.Has(K::from_zoom)
        ? std::max(0.001f, ops.Float(K::from_zoom, 1.0f)) : zoom;
    const bool animated = !m_fastForward && durationMs > 0 &&
        (fromX != x || fromY != y || fromZoom != zoom || fromAlpha != alpha);
    m_stage.SetLayerTransform(
        name, Resolve(m_config.bgDir, file), animated ? fromX : x,
        animated ? fromY : y, animated ? fromZoom : zoom,
        animated ? fromZoom : zoom, ops.Float(K::rotate, 0.0f),
        static_cast<std::uint8_t>(animated ? fromAlpha : alpha),
        ops.Int(K::z, 0));
    const auto placement = ParsePlacement(ops);
    m_stage.SetLayerAnchor(name, placement && placement->anchored,
                           placement ? placement->anchorX : 0.0f,
                           placement ? placement->anchorY : 0.0f);
    if (animated) {
        Stage::TweenSpec spec;
        spec.hasX = spec.hasY = spec.hasScale = spec.hasAlpha = true;
        spec.x = x;
        spec.y = y;
        spec.scale = zoom;
        spec.alpha = static_cast<float>(alpha);
        spec.durationMs = durationMs;
        static const std::string kOutCubic = "outCubic";
        const Operand* ease = ops.Arg(K::ease);
        spec.ease = ease ? ops.Text(ease) : kOutCubic;
        (void)m_stage.Animate(name, spec);
    }
}

void VM::ExecuteLayerClear(const Operands& ops) {
    const Operand* nameOperand = ops.First({K::name, K::id});
    const std::string& name = ops.Text(nameOperand);
    const int durationMs = Operands::Int(ops.First({K::time, K::ms}), 0);
    if (nameOperand && nameOperand->Is(operand::kStarOrAll)) {
        for (const auto& layer : m_stage.LayerNames())
            m_stage.FadeOutLayer(layer, durationMs);
    } else {
        m_stage.FadeOutLayer(name, durationMs);
    }
}

void VM::ExecuteCharacter(const Command& cmd, const Operands& ops) {
    const std::string& name = ops.Text({K::name, K::id});
    std::string file = ops.Text(K::file);
    if (file.empty()) {
        const std::string& expression = ops.Text({K::diff, K::expression, K::exp});
        if (const auto image = m_catalog.ResolveCharacterImage(name, expression)) {
            file = image->lastKnownPath;
        } else {
            const std::string fallbackExpression = expression.empty() ? "d" : expression;
            if (const auto* character = m_catalog.FindCharacter(name);
                character && !character->expressions.empty()) {
                diag::Diagnostic diagnostic{.severity=diag::Severity::Warning,
                    .code="PXVN6101",.category="VN.Character",
                    .message="Character expression was not found; using legacy filename fallback",
                    .details=name+" / "+fallbackExpression};
                ApplyDiagnosticSource(diagnostic, cmd);
                diag::Emit(std::move(diagnostic));
            }
            file = name + "_" + fallbackExpression + ".png";
        }
    }
    // A show without a position keeps a visible actor where it stands,
    // so an expression change does not snap it back to center. An
    // explicit position is a fresh placement with default offsets; the
    // character's own size (defaultScale/defaultY) replaces 1 and 0.
    const bool placed = ops.Has(K::slot) || ops.Has(K::pos);
    const auto current = placed ? std::nullopt : m_stage.FindCharacterPlacement(name);
    Stage::CharacterPlacement fresh;
    fresh.scale = ops.Float(K::defaultScale, 1.0f);
    fresh.offsetY = ops.Float(K::defaultY, 0.0f);
    const Stage::CharacterPlacement keep = current.value_or(fresh);
    // Get("slot", Get("pos", "2")): an absent slot and pos parse "2".
    const int slot = placed ? Operands::Int(ops.First({K::slot, K::pos}), 2) : keep.slot;
    const float ox = ops.Float(K::x, keep.offsetX);
    const float oy = ops.Float(K::y, keep.offsetY);
    const float scale = Operands::Float(ops.First({K::scale, K::zoom}), keep.scale);
    const float rotation = ops.Float(K::rotate, keep.rotation);
    const auto imagePath=Resolve(m_config.charDir, file);
    if(ops.TextIs(K::transitionMode, operand::kAuto))
        m_stage.SetCharacterAuto(name,imagePath,slot,ox,oy,scale);
    else
        m_stage.SetCharacter(name,imagePath,slot,TruthyFlag(ops),ox,oy,scale);
    // An expression change keeps a turn (and any turn in progress).
    if (placed || ops.Has(K::rotate)) (void)m_stage.SetCharacterRotation(name, rotation);
}

void VM::ExecuteCharacterFace(const Command& cmd, const Operands& ops) {
    // Story [face]: keep the body, pose and placement on stage and show
    // the expression that pairs this body with the requested face.
    const std::string& name = ops.Text(K::id);
    const auto base = m_stage.CharacterPortraitBase(name);
    std::string file;
    if (const Variant* faces = ops.ValueOf(K::faces); faces && base) {
        for (const Variant& entry : faces->AsArray() ? *faces->AsArray() : VariantArray{}) {
            const auto* fields = entry.AsObject();
            if (!fields) continue;
            const auto baseField = fields->find("base");
            const auto fileField = fields->find("file");
            const auto* entryBase = baseField == fields->end() ? nullptr
                                                               : baseField->second.TryGet<std::string>();
            if (!entryBase || *entryBase != *base || fileField == fields->end()) continue;
            if (const auto* reference = fileField->second.TryGet<ResourceRefValue>())
                file = reference->lastKnownPath;
            else if (const auto* text = fileField->second.TryGet<std::string>())
                file = *text;
            break;
        }
    }
    if (file.empty()) {
        diag::Diagnostic diagnostic{.severity=diag::Severity::Warning,
            .code="PXVN6102",.category="VN.Character",
            .message=base ? "No expression pairs this face with the body on stage"
                          : "[face] needs the character on stage in a layered portrait",
            .details=name};
        ApplyDiagnosticSource(diagnostic, cmd);
        diag::Emit(std::move(diagnostic));
        return;
    }
    const auto keep = m_stage.FindCharacterPlacement(name).value_or(Stage::CharacterPlacement{});
    const auto imagePath = Resolve(m_config.charDir, file);
    // transition defaults to "auto" here.
    const Operand* transition = ops.Arg(K::transition);
    if (!transition || transition->Is(operand::kAuto))
        m_stage.SetCharacterAuto(name, imagePath, keep.slot, keep.offsetX, keep.offsetY, keep.scale);
    else
        m_stage.SetCharacter(name, imagePath, keep.slot, TruthyFlag(ops), keep.offsetX,
                             keep.offsetY, keep.scale);
}

void VM::ExecuteBgm(const Operands& ops) {
    m_currentBgm = Resolve(m_config.bgmDir, ops.Text({K::file, K::value}));
    const int fade = ops.Int(K::fade, 0);
    const float gain = CueGain(ops);
    if (ops.Has(K::intro)) {
        // Intro plays once, then the body loops (saves store the body).
        m_audio.PlayBGMWithIntro(Resolve(m_config.bgmDir, ops.Text(K::intro)), m_currentBgm,
                                 fade, gain);
    } else {
        m_audio.PlayBGM(m_currentBgm, NotFalse(ops.Arg(K::loop), true), fade, gain);
    }
}

void VM::ExecuteSe(const Operands& ops) {
    // A numbered channel replaces its own cue (Artemis `se id=`); a loop
    // starts even while skipping, since it outlasts the skipped lines.
    const int channel = ops.Int(K::channel, 0);
    const bool loop = channel > 0 && NotFalse(ops.Arg(K::loop), false);
    const std::string file = Resolve(m_config.seDir, ops.Text({K::file, K::value}));
    if (channel > 0 && (loop || !m_fastForward))
        m_audio.PlaySEChannel(channel, file, CueGain(ops), loop, ops.Int(K::fade, 0));
    else if (channel > 0)
        m_audio.StopSE(0, channel);
    else if (!m_fastForward)
        m_audio.PlaySE(file, CueGain(ops));
}

void VM::ExecuteVar(const Operands& ops) {
    const std::string& name = ops.Text(K::name);
    const Operand* scopeOperand = ops.Find(K::scope);
    const VariableScope scope = scopeOperand && scopeOperand->Is(operand::kProfile)
                                    ? VariableScope::Profile
                                    : VariableScope::Session;
    if (const Operand* add = ops.Find(K::add); add && add->Is(operand::kDelta)) {
        m_vars.Add(name, add->side, scope);
    } else if (const Variant* value = ops.ValueOf(K::value)) {
        m_vars.SetValue(name, value->Clone(), scope);
    }
}

VM::Step VM::ExecuteShake(const Command& cmd, const Operands& ops) {
    // The message window belongs to the host UI; hosts without one
    // ignore a window shake instead of shaking the Stage.
    if (ops.TextIs(K::target, operand::kWindow)) {
        const auto running = m_program;
        if (m_commandHook) (void)m_commandHook(cmd);
        return Step::Next;
    }
    const int ms = Operands::Int(ops.First({K::ms, K::time}), 400);
    const int amp = Operands::Int(ops.First({K::amp, K::power}), 12);
    if (const Operand* dir = ops.Arg(K::dir); dir && !dir->Is(operand::kEmpty))
        m_stage.Quake(ms, static_cast<float>(amp), static_cast<char>(dir->integer),
                      ops.Int(K::count, 10));
    else
        m_stage.Shake(ms, static_cast<float>(amp));
    return Step::Next;
}

VM::Step VM::ExecuteActorAction(const Command& cmd, const Operands& ops) {
    ActorActionRequest request;
    request.preset = ops.Text(K::preset);
    request.size = ops.Float(K::size, 0.0f);
    request.timeMs = ops.Int(K::time, 0);
    request.loop = ops.Int(K::loop, 1);
    request.ease = ops.Text(K::ease);
    const Operand* nameOperand = ops.First({K::id, K::name});
    const std::string& name = ops.Text(nameOperand);
    // The message window belongs to the host UI, like a window shake.
    if (nameOperand && nameOperand->Is(operand::kDollarWindow)) {
        const auto running = m_program;
        if (m_commandHook) (void)m_commandHook(cmd);
        return Step::Next;
    }
    // target=image addresses an image layer, or the background as $bg.
    if (ops.TextIs(K::target, operand::kImage)) {
        if (!m_stage.PlayImageAction(name, request)) {
            diag::Diagnostic diagnostic{.severity=diag::Severity::Warning,
                .code="PXVN6111",.category="VN.Stage",
                .message="Image action needs a shown image or background and a known preset",
                .details=name+" / "+request.preset};
            ApplyDiagnosticSource(diagnostic, cmd);
            diag::Emit(std::move(diagnostic));
        }
        return Step::Next;
    }
    if (!m_stage.PlayActorAction(name, request)) {
        diag::Diagnostic diagnostic{.severity=diag::Severity::Warning,
            .code="PXVN6110",.category="VN.Character",
            .message="Character action needs a visible character and a known preset",
            .details=name+" / "+request.preset};
        ApplyDiagnosticSource(diagnostic, cmd);
        diag::Emit(std::move(diagnostic));
    }
    return Step::Next;
}

void VM::HandleSay(const Command& cmd, const Operands& ops, const bool recordPlayback) {
    if (m_seenHook) {
        const std::string source = cmd.sourceId.empty()
                                       ? std::to_string(cmd.line)
                                       : cmd.sourceId;
        const std::string operation = cmd.operationId.empty()
                                          ? source
                                          : cmd.operationId;
        m_currentLineSeen = m_seenHook(
            m_program->documentId + ":" + source + ":" + operation);
    }
    const std::string character = ops.Text({K::character_, K::character});
    std::string speaker = ops.Has(K::speaker) ? ops.Text(K::speaker) : m_speaker;
    if (!ops.Has(K::speaker) && !character.empty()) {
        speaker = m_catalog.CharacterDisplayName(character, m_characterLocale);
    }
    if (ops.Has(K::speaker) || !character.empty()) m_speaker = speaker;
    if (ops.Has(K::color)) m_textColor = ops.ColorOr(K::color, m_textColor);

    const std::string text = FilterText(m_vars.Substitute(ops.Text({K::value, K::text})),
                                        ops.Text(K::textId));
    std::string voice = ops.Text(K::voice);
    if (voice.empty()) {
        voice = m_pendingVoice;  // from the preceding [text voice=...] header
    }
    m_pendingVoice.clear();
    if (voice.empty() && !m_voiceDirs.empty()) {
        // Auto-voice convention: <voiceDir><scriptStem>_<line>.{ogg,wav,mp3}
        auto it = m_voiceDirs.find(character.empty() ? speaker : character);
        if (it == m_voiceDirs.end()) it = m_voiceDirs.find(speaker);
        if (it != m_voiceDirs.end() && !it->second.empty()) {
            std::string stem = m_scriptPath;
            if (const std::size_t slash = stem.find_last_of("/\\"); slash != std::string::npos) {
                stem = stem.substr(slash + 1);
            }
            if (const std::size_t dot = stem.rfind('.'); dot != std::string::npos) {
                stem = stem.substr(0, dot);
            }
            std::string dir = it->second;
            if (!dir.empty() && dir.back() != '/') dir += '/';
            const std::string base = dir + stem + "_" + std::to_string(cmd.line);
            for (const char* ext : { ".ogg", ".wav", ".mp3" }) {
                if (m_vfs.Exists(base + ext)) {
                    voice = base + ext;
                    break;
                }
            }
        }
    }
    const int speed = ops.Has(K::speed) ? ops.Int(K::speed, m_textSpeed) : m_textSpeed;

    const Operand* effect = ops.Arg(K::effect);
    PendingLine line{speaker, text, speed, m_textColor, m_outlineColor, voice,
                     effect ? ops.Text(effect) : m_textEffect, character, ops.Text(K::face)};
    // Lines a seek passes are never shown: only the last one before the
    // target is. Laying out every passed line (one string per glyph) was most
    // of the time a seek through a long scene took.
    if (m_seeking && m_seekTargetPc) {
        m_pendingLine = std::move(line);
    } else {
        m_pendingLine.reset();
        PresentLine(line);
    }
    if (recordPlayback && !m_skipBacklogOnce) {
        // Use the dialogue's cleaned text: inline tags like {w=300} are stripped.
        m_backlog.Push(speaker, m_dialogue.State().fullText, voice, false,
                       cmd.sourceId, cmd.operationId);
    }
    m_skipBacklogOnce = false;
    if (recordPlayback && !voice.empty()) {
        if (m_fastForward) m_audio.StopVoice();
        else m_audio.PlayVoice(Resolve(m_config.voiceDir, voice));
    }
}

void VM::PresentLine(const PendingLine& line) {
    m_dialogue.SetText(line.speaker, line.text, line.speed, line.textColor, line.outlineColor,
                       line.voice, line.effect);
    m_dialogue.SetFace(line.character, line.face);
}

void VM::PresentPendingLine() {
    if (!m_pendingLine) return;
    const PendingLine line = std::move(*m_pendingLine);
    m_pendingLine.reset();
    PresentLine(line);
}

Status VM::PresentScriptSay(const Command& command) {
    if (command.type != "say" || command.sourceId.empty() ||
        command.operationId.empty() || m_program->documentId.empty() ||
        (!command.Has("text") && !command.Has("value")) || m_seeking ||
        (m_state != VMState::Running && m_state != VMState::WaitingExternal &&
         m_state != VMState::WaitingClick)) {
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXVM7602",
            .category = "VN.Runtime",
            .message = "Script say requires a loaded Story, stable identities and text"};
        ApplyDiagnosticSource(diagnostic, command);
        diag::Emit(diagnostic);
        return Status::Fail(std::move(diagnostic));
    }
    // A script line is not part of the program: link it on its own.
    const LinkedCommand linked(command);
    HandleSay(command, linked.View(command));
    return Status::Ok();
}

void VM::CollectChoices() {
    m_choices.clear();
    const Program& program = *m_program;
    const auto& code = program.code;
    int i = m_pc;
    bool inBlock = false;
    while (i < static_cast<int>(code.size())) {
        const auto index = static_cast<std::size_t>(i);
        if (code[index].opcode == CommandOpcode::Choice) {
            inBlock = true;
            const Operands ops = program.OperandsAt(index);
            // A conditional option (Story `if=`) is offered only while true.
            const Operand* condition = ops.Find(K::condition);
            const bool offered = !condition || !condition->Is(operand::kInTyped) ||
                                 (ops.ExpressionOf(K::condition)
                                      ? EvaluateCompiled(*ops.ExpressionOf(K::condition), code[index])
                                      : EvaluateExpression(*code[index].FindTyped("condition"), code[index]));
            if (offered)
                m_choices.push_back(
                    Choice{ FilterText(m_vars.Substitute(ops.Text({K::text, K::value})),ops.Text(K::textId)),
                            ops.Text(K::target), code[index].sourceId,
                            code[index].operationId });
            ++i;
            continue;
        }
        // Scenario IR emits a stable statement label before every command.
        // Labels between linked Choice nodes are metadata, not a block break.
        if (inBlock && code[index].opcode == CommandOpcode::Label &&
            i + 1 < static_cast<int>(code.size()) && code[index + 1].opcode == CommandOpcode::Choice) {
            ++i;
            continue;
        }
        break;
    }
}

void VM::SkipChoiceBlock() {
    const auto& code = m_program->code;
    while (m_pc < static_cast<int>(code.size())) {
        const auto index = static_cast<std::size_t>(m_pc);
        if (code[index].opcode == CommandOpcode::Choice) { ++m_pc; continue; }
        if (code[index].opcode == CommandOpcode::Label && m_pc + 1 < static_cast<int>(code.size()) &&
            code[index + 1].opcode == CommandOpcode::Choice) { ++m_pc; continue; }
        break;
    }
}

bool VM::EvaluateCondition(const Command& cmd, const Operands& ops) const {
    const Operand* expression = ops.Find(K::expression);
    if (!expression || !expression->Is(operand::kInTyped)) return false;
    if (const Expression* compiled = ops.ExpressionOf(K::expression))
        return EvaluateCompiled(*compiled, cmd);
    // It did not parse when linked: parse again for the diagnostics.
    return EvaluateExpression(*cmd.FindTyped("expression"), cmd);
}

bool VM::EvaluateExpression(const Variant& encoded, const Command& cmd) const {
    const auto expression = ExpressionFromValue(encoded, m_scriptPath);
    if (!expression) {
        for (const auto& diagnostic : expression.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    return EvaluateCompiled(expression.Value(), cmd);
}

bool VM::EvaluateCompiled(const Expression& expression, const Command& cmd) const {
    const auto result = m_vars.Evaluate(expression);
    if (!result) {
        for (const auto& diagnostic : result.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    if (const bool* boolean = result.Value().TryGet<bool>()) return *boolean;
    diag::Diagnostic diagnostic{.severity=diag::Severity::Error,.code="PXVM7601",
                                .category="VN.Runtime",
                                .message="If expression did not evaluate to bool"};
    ApplyDiagnosticSource(diagnostic, cmd);
    diag::Emit(std::move(diagnostic));return false;
}

bool VM::JumpToTarget(std::string target) {
    if (target.empty()) {
        return false;
    }
    const int idx = m_program->LabelIndex(target);
    if (idx >= 0) {
        m_pc = idx;
        return true;
    }
    const std::size_t fragment = target.find('#');
    const std::string script = fragment == std::string::npos ? target : target.substr(0, fragment);
    const std::string entry = fragment == std::string::npos ? std::string{} : target.substr(fragment + 1);
    if (LoadProgram(script)) {
        m_pc = entry.empty() ? 0 : m_program->LabelIndex(entry);
        if (m_pc < 0) {
            PX_LOG_ERROR("VM: scenario entry '{}' not found in '{}'", entry, script);
            return false;
        }
        return true;
    }
    return false;
}

void VM::SelectChoice(int index) {
    if (m_state != VMState::WaitingChoice || index < 0 ||
        index >= static_cast<int>(m_choices.size())) {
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
    // Step past the whole consecutive choice block first; a choice without a
    // target then continues after the block instead of re-prompting the rest.
    SkipChoiceBlock();
    JumpToTarget(chosen.target);
    Run();
}

void VM::Resume() {
    if (m_state == VMState::Idle) {
        Run();
    }
}

void VM::NotifyVideoDone() {
    if (m_state == VMState::WaitingVideo) {
        Run();
    }
}

void VM::NotifyExternalDone() {
    if (m_state == VMState::WaitingExternal) {
        m_state = VMState::Idle;
        Run();
    }
}

void VM::ApplyDiagnosticSource(diag::Diagnostic& diagnostic,
                               const Command& command) const {
    diagnostic.source.path = m_scriptPath;
    diagnostic.source.resourceId = command.sourceId;
    diagnostic.source.nodeId = command.sourceId;
    diagnostic.source.line = command.line;
    diagnostic.operationId = command.operationId;
    diagnostic.documentId = m_program->documentId;
    diagnostic.sourceId = command.sourceId;
    if (m_diagnosticSourceResolver) {
        m_diagnosticSourceResolver(diagnostic, command);
    }
}

bool VM::DebugPause() {
    if (m_state == VMState::Paused || m_state == VMState::Finished) {
        return false;
    }
    m_debugResumeState = m_state;
    m_state = VMState::Paused;
    return true;
}

void VM::DebugContinue() {
    if (m_state != VMState::Paused) {
        return;
    }
    if (m_debugResumeState) {
        const VMState resumeState = *m_debugResumeState;
        m_debugResumeState.reset();
        m_state = resumeState;
        if (resumeState == VMState::Idle || resumeState == VMState::Running) {
            Run();
        }
        return;
    }
    m_skipBreakOnce = true;
    m_stepping = false;
    m_stepBudget = 0;
    Run();
}

void VM::DebugStep() {
    if (m_state != VMState::Paused || m_debugResumeState) {
        return;
    }
    m_skipBreakOnce = true;
    m_stepping = true;
    m_stepBudget = 1;
    Run();
    if (m_state != VMState::Paused) {
        // The stepped command entered a waiting state (say/choice/wait);
        // don't pause again on the user's next advance.
        m_stepping = false;
        m_stepBudget = 0;
    }
}

void VM::SetFastForward(const bool enabled) {
    m_fastForward = enabled;
    m_stage.SetFastForward(enabled);
}

void VM::OnAdvance() {
    if (m_state == VMState::WaitingClick) {
        if (!m_dialogue.Finished()) {
            m_dialogue.ShowAll();
        } else {
            Run();
        }
    } else if (m_state == VMState::WaitingTimer) {
        if (m_timerUnskippable) return;
        EndTimerWait();
        Run();
    }
}

void VM::EndTimerWait() {
    m_timerHold = {};
    m_timerUnskippable = false;
    if (std::exchange(m_creditsWait, false)) m_stage.StopCredits();
}

void VM::Update(std::uint64_t nowMs, float dt) {
    m_nowMs = nowMs;
    // The line's character moves its mouth while its voice plays.
    m_stage.SetLipSync(m_dialogue.State().faceCharacter, m_audio.VoiceLevel());
    m_stage.Update(dt);
    if (m_state == VMState::Running) {
        Run();
    } else if (m_state == VMState::WaitingClick ||
               m_state == VMState::WaitingExternal) {
        m_dialogue.Update(nowMs);
    } else if (m_state == VMState::WaitingTimer) {
        if (nowMs - m_timerStart >= m_timerMs && !(m_timerHold && m_timerHold())) {
            EndTimerWait();
            Run();
        }
    }
}

}
