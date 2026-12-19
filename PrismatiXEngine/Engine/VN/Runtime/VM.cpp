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
#include <tuple>
#include <utility>

namespace px::vn {

namespace {
using K = OperandKey;

// A Story colour written RRGGBB (the compiler drops the #), or `fallback`.
Color HexColor(const std::string& text, const Color fallback) {
    if (text.size() != 6) return fallback;
    const auto digit = [](const char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
             : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    std::uint8_t channels[3]{};
    for (int index = 0; index < 3; ++index) {
        const int high = digit(text[index * 2]);
        const int low = digit(text[index * 2 + 1]);
        if (high < 0 || low < 0) return fallback;
        channels[index] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return {channels[0], channels[1], channels[2], 255};
}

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
    m_randomInitial = m_randomState = SystemSeed();
    m_functions.nextRandom = [this] { return NextRandom(); };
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

std::shared_ptr<const Program> VM::CompileScript(const std::string& scriptPath) const {
    const std::string path = Resolve(m_config.scriptDir, scriptPath);
    if (!path.ends_with(".pxscenario")) return {};
    const auto text = m_vfs.ReadText(path);
    if (!text) return {};
    auto document = scenario::ParseScenario(*text, path);
    if (!document) return {};
    auto program = scenario::CompileScenario(document.Value(), *m_registry);
    if (!program.errors.empty()) return {};
    return std::make_shared<const Program>(std::move(program));
}

VM::~VM() {
    // The debugger lets go of this VM (VM.h, SetDebugStopHook).
    m_debugStopHook = {};
    if (auto gone = std::exchange(m_debugGone, {})) gone();
}

bool VM::LoadScript(const std::string& scriptPath) {
    m_callStack.clear(); m_vars.SetLocalFrames({});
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
    m_callStack.clear(); m_vars.SetLocalFrames({});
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
    m_callStack.clear(); m_vars.SetLocalFrames({});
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
    m_callStack.clear(); m_vars.SetLocalFrames({});
    m_debugResumeState.reset();
    m_seekTargetPc.reset();
    m_seeking = false;
    m_safetyRejected = false;
    m_pendingVoice.clear();
    m_choices.clear(); m_choiceTimeout.reset();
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
    // A story that has ended stands on no operation a patch could move.
    const std::string activeSource =
        m_pc >= static_cast<int>(m_program->code.size()) ? std::string{} : CurrentSourceId();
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
        // A patch shows the options again but keeps the time a timed choice
        // has left, and asking them again repeats their draws.
        RefreshPendingChoice();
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
    m_callStack.clear(); m_vars.SetLocalFrames({});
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
    state.callStack.reserve(m_callStack.size());
    const auto& locals = m_vars.LocalFrames();
    for (std::size_t index = 0; index < m_callStack.size(); ++index) {
        const auto& frame = m_callStack[index];
        VMCallFrameState saved{frame.script, frame.pc, frame.callSourceId, frame.callOperationId};
        if (index < locals.size())
            for (const auto& [name, value] : locals[index]) saved.locals.emplace(name, value.Clone());
        saved.result = frame.result;
        saved.resultType = frame.resultType;
        saved.resultScope = frame.resultScope;
        state.callStack.push_back(std::move(saved));
    }
    state.speaker=m_speaker;state.pendingVoice=m_pendingVoice;state.textColor=m_textColor;
    state.outlineColor=m_outlineColor;state.textSpeed=m_textSpeed;state.textEffect=m_textEffect;
    state.chapter=m_chapter;state.currentBgm=m_currentBgm;state.currentLineSeen=m_currentLineSeen;
    // A story that can draw saves the generator from the start, so a save
    // made before its first draw goes on with the same numbers.
    if (m_randomUsed || m_program->usesRandom) state.randomState = m_randomState;
    if (m_state == VMState::WaitingChoice) {
        state.choiceTimeout = m_choiceTimeout;
        state.choiceRandomState = m_choiceRandomState;
    }
    if (m_state == VMState::WaitingTimer) {
        const std::uint64_t elapsed = m_nowMs >= m_timerStart ? m_nowMs - m_timerStart : 0;
        state.timerRemainingMs = elapsed >= m_timerMs ? 0 : m_timerMs - elapsed;
    }
    // Inside an option's lines (not at a menu, which is anchored on itself).
    if (m_state != VMState::WaitingChoice) state.optionBody = OptionBodyResumeAt(*m_program, CurrentOperationIndex());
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
    m_commandRedirect.reset();
    m_pc=state.pc;m_state=state.state;m_choices=state.choices;m_callStack.clear();
    m_callStack.reserve(state.callStack.size());
    std::vector<VariantObject> localFrames;
    for (const auto& frame : state.callStack) {
        m_callStack.push_back({frame.script, frame.pc, frame.result, frame.resultType, frame.resultScope,
                               frame.callSourceId, frame.callOperationId});
        VariantObject locals;
        for (const auto& [name, value] : frame.locals) locals.emplace(name, value.Clone());
        localFrames.push_back(std::move(locals));
    }
    m_vars.SetLocalFrames(std::move(localFrames));
    m_speaker=state.speaker;m_pendingVoice=state.pendingVoice;m_textColor=state.textColor;
    m_outlineColor=state.outlineColor;m_textSpeed=state.textSpeed;m_textEffect=state.textEffect;
    m_chapter=state.chapter;m_currentBgm=state.currentBgm;m_currentLineSeen=state.currentLineSeen;
    m_nowMs=nowMs;m_timerStart=nowMs;m_timerMs=state.timerRemainingMs;m_skipBacklogOnce=false;
    m_randomState = state.randomState.value_or(m_randomInitial);
    m_randomUsed = state.randomState.has_value();
    m_choiceTimeout = m_state == VMState::WaitingChoice ? state.choiceTimeout : std::nullopt;
    m_choiceRandomState = m_state == VMState::WaitingChoice ? state.choiceRandomState : std::nullopt;
    // After a load the player gets a moment to see the choice again, and the
    // frame the load took is not counted.
    if (m_choiceTimeout) {
        m_choiceTimeout->remainingMs = std::max(
            m_choiceTimeout->remainingMs, std::min<std::uint64_t>(kChoiceTimeoutAfterLoadMs, m_choiceTimeout->totalMs));
        m_skipChoiceFrame = true;
    }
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

namespace {
// The longest list or table (Expression kMaxCollectionItems): the example
// the PXRUNTIME7311 details count in.
constexpr std::uint64_t kMaxStepsExampleItems = 10'000;
}  // namespace

VMRunResult VM::Run() {
    return RunSlice(m_config.maxInstructionsPerTick);
}

VMRunResult VM::RunSlice(const std::size_t maxInstructions) {
    const std::size_t sliceBudget = std::max<std::size_t>(1, maxInstructions);
    std::size_t executed = 0;
    m_waitRequested = false;
    const auto finishSlice = [this, &executed](const VMRunStatus status,
                                               const bool observableYield) {
        if (observableYield) {
            m_instructionsWithoutObservableYield = 0;
            m_loopHead = -1;
        }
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
                // Name the loop that keeps going: the place the last jump
                // back went to (a [while] line), else where it stopped.
                const bool loop = m_loopHead >= 0 &&
                                  m_loopHead < static_cast<int>(program.code.size());
                const Command& stalled =
                    program.code[static_cast<std::size_t>(loop ? m_loopHead : m_pc)];
                // In author terms: a [for] pass costs about 6 steps plus one
                // per line in its body ([while]: about 3 plus the body).
                const std::uint64_t limit = m_config.maxInstructionsWithoutYield;
                const std::string steps = std::to_string(limit);
                const std::string at = " (line " + std::to_string(stalled.line) + ")";
                diag::Diagnostic diagnostic{
                    .severity = diag::Severity::Fatal,
                    .code = "PXRUNTIME7311",
                    .category = "Runtime.VM",
                    .message = loop ? "The loop starting at line " + std::to_string(stalled.line) + " ran " + steps +
                                          " steps without showing a line, a choice or a wait"
                                    : "The story ran " + steps + " steps without showing a line, a choice or a wait" + at,
                    .details = loop ? "Each pass of a [for] takes about 6 steps plus one per line inside it, so a "
                                      "loop over " + std::to_string(kMaxStepsExampleItems) + " items fits about " +
                                      std::to_string(limit / kMaxStepsExampleItems > 6 ? limit / kMaxStepsExampleItems - 6 : 0) +
                                      " lines per pass. If the loop should end, check that its condition becomes "
                                      "false (or [break] out of it). Otherwise show a line or a [wait] inside it, or "
                                      "split the work into several loops with a line between them."
                                    : "Show a line, a choice or a [wait] between these steps, or split the work "
                                      "so that something is shown in between."};
                ApplyDiagnosticSource(diagnostic, stalled);
                m_lastStop = StoryStop{diagnostic.code, diagnostic.message, diagnostic.details,
                                       diagnostic.source.path, diagnostic.source.line,
                                       m_lastStop ? m_lastStop->serial + 1 : 1};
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

        if (m_executionSafetyHook) {
            const ExecutionVerdict verdict = m_executionSafetyHook(cmd, m_seeking);
            if (verdict == ExecutionVerdict::Reject) {
                m_safetyRejected = true;
                m_state = VMState::WaitingExternal;
                return finishSlice(VMRunStatus::AwaitingInput, true);
            }
            // A Preview passes the command without running it (the hook
            // already gave its `-> name` the declared stand-in value).
            if (verdict == ExecutionVerdict::Skip) {
                ++m_pc;
                continue;
            }
        }

        // Debugger: pause after a single-step, or on a breakpoint line.
        if (m_stepping) {
            if (m_stepBudget <= 0) {
                m_stepping = false;
                m_state = VMState::Paused;
                return finishSlice(VMRunStatus::AwaitingInput, true);
            }
            --m_stepBudget;
        } else if (!m_skipBreakOnce &&
                   ((!m_breakpoints.empty() && m_breakpoints.count(cmd.line) != 0) ||
                    (m_debugStopHook && !m_seeking && m_debugStopHook(m_pc)))) {
            m_state = VMState::Paused;
            return finishSlice(VMRunStatus::AwaitingInput, true);
        }
        m_skipBreakOnce = false;

        switch (Execute(cmd, program.OperandsAt(index))) {
            case Step::Next:
                // An extension command that ended at once may move the Story.
                if (auto redirect = std::exchange(m_commandRedirect, std::nullopt);
                    !redirect || !ApplyCommandRedirect(*redirect, m_pc + 1))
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
            // Every option hidden or greyed out by its condition: there is
            // nothing to ask, so the story goes on after the choice.
            // A timed choice stays up with its countdown (unless the player
            // turned timed choices off) and then takes its default.
            if (!AnyChoiceSelectable() && !(m_choiceTimeout && m_choiceTimeoutsEnabled)) {
                m_choices.clear();
                m_choiceTimeout.reset();
                SkipChoiceBlock();
                return Step::Continue;
            }
            m_state = VMState::WaitingChoice;
            return Step::Await;
        case CommandOpcode::Credits:
            return ExecuteCredits(ops);
        case CommandOpcode::Wait:
            ++m_pc;
            // Story [wait] without a time: a click wait without text
            // (KAG [waitclick], Ren'Py `pause`). What is on screen stays.
            if (ops.Has(K::click) && !ops.TextIs(K::click, operand::kFalse) && !m_passWaits) {
                m_state = VMState::WaitingClick;
                return Step::Await;
            }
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
            ApplyLabelParameters(cmd);
            ++m_pc;
            return Step::Continue;
        case CommandOpcode::Jump: {
            const int from = m_pc;
            const Program* program = m_program.get();
            if (m_program->branch[static_cast<std::size_t>(m_pc)] >= 0) {
                m_pc = m_program->branch[static_cast<std::size_t>(m_pc)];
            } else if (const Operand* target = ops.First({K::target, K::name});
                       target && target->key == K::target && target->Is(operand::kLabel) &&
                       target->side >= 0) {
                m_pc = target->side;
            } else if (!JumpToTarget(ops.Text(target))) {
                ++m_pc;
            }
            // A jump back (a Story [while] loop) remembers where the loop
            // starts, so an endless one is reported at its first line.
            if (m_pc <= from && program == m_program.get()) m_loopHead = m_pc;
            return Step::Continue;
        }
        case CommandOpcode::Call: {
            // Story subroutines: every [call] starts a frame of its own that
            // holds only its arguments, evaluated here (the label adds the
            // defaults of the parameters left out). The callee never sees the
            // caller's locals; globals are shared. `result` is where its
            // [return] value goes.
            if (m_callStack.size() >= kMaxCallDepth) {
                diag::Diagnostic diagnostic{.severity = diag::Severity::Fatal, .code = "PXVM7604",
                    .category = "VN.Runtime",
                    .message = "Subroutine calls nest more than " + std::to_string(kMaxCallDepth) + " deep",
                    .details = "A subroutine that calls itself needs a condition that stops it."};
                ApplyDiagnosticSource(diagnostic, cmd);
                diag::Emit(std::move(diagnostic));
                m_state = VMState::Finished;
                return Step::Finish;
            }
            const Variant* arguments = cmd.FindTyped("args");
            VariantObject locals;
            if (const auto* entries = arguments ? arguments->AsObject() : nullptr) {
                for (const auto& [name, encoded] : *entries) {
                    auto expression = ExpressionFromValue(encoded, m_scriptPath);
                    auto value = expression ? m_vars.Evaluate(expression.Value(), ExpressionContext())
                                            : Result<Value>::Failure(expression.Diagnostics());
                    if (!value) {
                        for (auto diagnostic : value.Diagnostics()) {
                            ApplyDiagnosticSource(diagnostic, cmd);
                            diag::Emit(std::move(diagnostic));
                        }
                        continue;
                    }
                    locals.insert_or_assign(name, value.TakeValue());
                }
            }
            m_callStack.push_back(CallFrame{m_scriptPath, m_pc + 1, cmd.Get("result"), cmd.Get("resultType"),
                                            cmd.Get("resultScope"), cmd.sourceId, cmd.operationId});
            m_vars.PushLocals(std::move(locals));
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
                // Call frames and local frames stay in step.
                m_callStack.pop_back();
                m_vars.PopLocals();
                ++m_pc;
            }
            return Step::Continue;
        }
        case CommandOpcode::Return:
            if (!m_callStack.empty()) {
                const CallFrame frame = m_callStack.back();
                // [return value]: computed with the callee's locals.
                std::optional<Value> returned;
                if (const Expression* expression = ops.ExpressionOf(K::expression)) {
                    auto result = m_vars.Evaluate(*expression, ExpressionContext());
                    if (result) returned = result.TakeValue();
                    else for (auto diagnostic : result.Diagnostics()) {
                        ApplyDiagnosticSource(diagnostic, cmd);
                        diag::Emit(std::move(diagnostic));
                    }
                }
                m_callStack.pop_back();
                m_vars.PopLocals();
                if (!frame.result.empty() && returned) {
                    VariantObject assignment{{"name", Variant(frame.result)}, {"value", returned->Clone()},
                                             {"scope", Variant(frame.resultScope)}};
                    if (!frame.resultType.empty()) {
                        // Checked like [set]: the caller's variable keeps its type.
                        assignment.erase("value");
                        assignment["expression"] = ExpressionToValue(Expression::Literal(returned->Clone()));
                        assignment["type"] = Variant(frame.resultType);
                    }
                    Assign(assignment, cmd);
                }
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
            m_stage.SetCharacterFade(ops.Text({K::name, K::id}), ops.Int(K::fade, 0));
            m_stage.ClearCharacter(ops.Text({K::name, K::id}), TruthyFlag(ops));
            return Step::Next;
        case CommandOpcode::CharClearAll:
            for (const auto& actor : m_stage.ActorViews()) m_stage.SetCharacterFade(actor.name, ops.Int(K::fade, 0));
            m_stage.ClearCharacters(TruthyFlag(ops));
            return Step::Next;
        case CommandOpcode::Bgm:
            ExecuteBgm(ops);
            return Step::Next;
        case CommandOpcode::BgmControl:
            ExecuteBgmControl(ops);
            return Step::Next;
        case CommandOpcode::Arrange:
            m_stage.SetAutoArrange(ops.Text(K::mode) != "off");
            return Step::Next;
        case CommandOpcode::Direction: {
            // [direction on|off] sets every part (on: the project's
            // defaults); focus=, camera=, motion= set one each.
            Stage::DirectionSettings settings = m_stage.Direction();
            if (ops.Has(K::mode)) {
                settings = ops.Text(K::mode) == "off" ? Stage::DirectionSettings{false, false, false}
                                                       : m_stage.DirectionDefaults();
            }
            if (ops.Has(K::focus)) settings.focus = !ops.TextIs(K::focus, operand::kFalse);
            if (ops.Has(K::camera)) settings.camera = !ops.TextIs(K::camera, operand::kFalse);
            if (ops.Has(K::motion)) settings.motion = !ops.TextIs(K::motion, operand::kFalse);
            m_stage.SetDirection(settings);
            return Step::Next;
        }
        // Stage dressing; `duration` is the fade, in milliseconds.
        case CommandOpcode::Particles: {
            const std::string& value = ops.Text(K::value);
            const std::string& layer = ops.Text(K::layer);
            if (value == "none") {
                m_stage.ClearWeather(layer, ops.Int(K::duration, 1500));
            } else if (const auto preset = ParticlePresetFromName(value)) {
                (void)m_stage.SetWeather(layer.empty() ? std::string("front") : layer, *preset,
                                         ops.Float(K::amount, 1.0f), ops.Float(K::wind, 0.0f),
                                         ops.Int(K::duration, 1000));
            }
            return Step::Next;
        }
        case CommandOpcode::Letterbox:
            m_stage.SetLetterbox(ops.Text(K::value) != "off", ops.Float(K::size, 0.12f),
                                 HexColor(ops.Text(K::color), {0, 0, 0, 255}), ops.Int(K::duration, 800));
            return Step::Next;
        case CommandOpcode::Curtain:
            m_stage.SetCurtain(ops.Text(K::value) != "off", HexColor(ops.Text(K::color), {0, 0, 0, 255}),
                               ops.Int(K::duration, 1000));
            return Step::Next;
        case CommandOpcode::Mask: {
            const std::string& image = ops.Text(K::image);
            m_stage.SetMask(ops.Text(K::value), image.empty() ? std::string{} : Resolve(m_config.bgDir, image),
                            ops.Float(K::amount, 1.0f), ops.Int(K::duration, 800));
            return Step::Next;
        }
        case CommandOpcode::Caption: {
            // A place card stays 4 s by default; a subtitle until the next.
            const std::string& style = ops.Text(K::style);
            // Filled in as a line is: its translation, inline [if]s, {name}.
            const std::string& written = ops.Text(K::text);
            m_stage.ShowCaption(written.empty() ? written : ShowText(FilterText(written, ops.Text(K::textId)), cmd),
                                style, ops.Text(K::at),
                                ops.Int(K::hold, style == "subtitle" ? 0 : 4000), cmd.operationId);
            return Step::Next;
        }
        case CommandOpcode::Notice: {
            // A short HUD notice, filled in as a line is (translation, [if]s,
            // {name}). Not shown again by a seek; a load or rollback restores
            // state without running it.
            if (m_seeking) return Step::Next;
            const std::string& written = ops.Text(K::text);
            if (written.empty()) return Step::Next;
            Command shown = cmd;
            const std::string text = ShowText(FilterText(written, ops.Text(K::textId)), cmd);
            for (auto& argument : shown.args)
                if (argument.key == "text") argument.value = text;
            return Delegate(shown);
        }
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
            ExecuteVar(cmd, ops);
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
    // A named position moves the character there with the same time and ease.
    if (ops.Has(K::slot) || ops.Has(K::pos))
        m_stage.MoveCharacter(target, Operands::Int(ops.First({K::slot, K::pos}), 2),
                              m_fastForward ? 0 : spec.durationMs, spec.ease);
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
    // Other transitions than its own crossfade play over the whole screen
    // (a screen_transition the Runtime IR adapter adds after this command).
    m_stage.SetBackground(file, TruthyFlag(ops), durationMs);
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
        const auto image = m_catalog.ResolveCharacterImage(name, expression);
        if (!image) {
            diag::Diagnostic diagnostic{.severity=diag::Severity::Error,
                .code="PXVN6101",.category="VN.Character",
                .message="The character or its expression is not in the project's characters",
                .details=expression.empty() ? name : name+" / "+expression};
            ApplyDiagnosticSource(diagnostic, cmd);
            diag::Emit(std::move(diagnostic));
            return;
        }
        file = image->lastKnownPath;
    }
    // A show without a position keeps a visible actor where it stands,
    // so an expression change does not snap it back to center. An
    // explicit position is a fresh placement with default offsets; the
    // character's own size (defaultScale/defaultY) replaces 1 and 0.
    const bool placed = ops.Has(K::slot) || ops.Has(K::pos);
    const auto current = placed ? std::nullopt : m_stage.FindCharacterPlacement(name);
    Stage::CharacterPlacement fresh;
    // A newcomer without a position joins the arranged characters.
    fresh.slot = Stage::kSlotArranged;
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
    // The character's own anchor before it is placed (offstage depends on it).
    ApplyCharacterLook(name, ops, true);
    if(ops.TextIs(K::transitionMode, operand::kAuto))
        m_stage.SetCharacterAuto(name,imagePath,slot,ox,oy,scale);
    else
        m_stage.SetCharacter(name,imagePath,slot,TruthyFlag(ops),ox,oy,scale);
    ApplyCharacterLook(name, ops, false);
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
    // A target that cannot be reached leaves the story where it was (the
    // caller decides how to go on), not in a half-loaded script.
    const auto previous = m_program;
    const std::string previousPath = m_scriptPath;
    const int previousPc = m_pc;
    std::string previousVoice = m_pendingVoice;
    if (LoadProgram(script)) {
        const int entryPc = entry.empty() ? 0 : m_program->LabelIndex(entry);
        if (entryPc >= 0) {
            m_pc = entryPc;
            return true;
        }
        PX_LOG_ERROR("VM: scenario entry '{}' not found in '{}'", entry, script);
    }
    InstallProgram(previous);
    m_scriptPath = previousPath;
    m_pc = previousPc;
    m_pendingVoice = std::move(previousVoice);
    return false;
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

void VM::DebugContinue(const bool skipCurrent) {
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
    m_skipBreakOnce = skipCurrent;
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
        // A seek shows no line, so the one on screen is not the one passed.
        if (m_seeking) {
            Run();
        } else if (!m_dialogue.Finished()) {
            m_dialogue.ShowAll();
        } else if (!m_dialogue.Continue()) {
            // Held at a [w] click wait, Continue reveals on; else the line is done.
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

void VM::Update(std::uint64_t nowMs, float dt, const float realDt) {
    m_nowMs = nowMs;
    // The line's character moves its mouth while its voice plays.
    m_stage.SetLipSync(m_dialogue.State().faceCharacter, m_audio.VoiceLevel());
    m_stage.Update(dt, realDt);
    if (m_state == VMState::Running) {
        Run();
    } else if (m_state == VMState::WaitingClick ||
               m_state == VMState::WaitingExternal) {
        m_dialogue.Update(nowMs);
        // [nw]: a line shown in full goes on without a click.
        if (m_state == VMState::WaitingClick && m_dialogue.AdvancesByItself() && m_pc > 0 &&
            m_program->instructions[static_cast<std::size_t>(m_pc - 1)].sayLike)
            Run();
    } else if (m_state == VMState::WaitingTimer) {
        if (nowMs - m_timerStart >= m_timerMs && !(m_timerHold && m_timerHold())) {
            EndTimerWait();
            Run();
        }
    } else if (m_state == VMState::WaitingChoice) {
        UpdateChoiceTimeout(dt);
    }
}

}
