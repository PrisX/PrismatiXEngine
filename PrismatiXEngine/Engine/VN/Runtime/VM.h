#pragma once

#include "Engine/Core/Types.h"
#include "Engine/Core/Result.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/LineFilter.h"
#include "Engine/VN/Runtime/Program.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace px::io {
class VFS;
}
namespace px::audio {
class AudioEngine;
}
namespace px::diag {
struct Diagnostic;
}

namespace px::vn {

class Stage;
class Dialogue;
class VariableStore;
class Backlog;

// What a host's execution hook decides for a command about to run.
enum class ExecutionVerdict : std::uint8_t { Run, Skip, Reject };

enum class VMState {
    Idle,
    Running,
    WaitingClick,
    WaitingChoice,
    WaitingTimer,
    WaitingVideo,  // a [video] is playing; host calls NotifyVideoDone()
    WaitingExternal, // an awaitable extension command resumes at a safe point
    Paused,        // stopped at a breakpoint (debugger)
    Finished,
};

enum class ProgramPatchStatus {
    Applied,
    InvalidProgram,
    ScriptMismatch,
    UnsupportedState,
    MissingAnchor,
    StructuralChange,
};

enum class ProgramSeekStatus {
    Applied,
    InvalidProgram,
    InvalidOperation,
    ChoicePathRequired,
    UnsupportedBlockingState,
    UnsafeOperation,
    Unreachable,
};

enum class VMRunStatus {
    Yielded,
    AwaitingInput,
    Completed,
    Faulted,
};

struct VMRunResult {
    VMRunStatus status = VMRunStatus::Completed;
    std::size_t instructions = 0;
};

struct Choice {
    std::string text;
    std::string target;
    std::string sourceId{};
    std::string operationId{};
    // Story `else=disabled`: shown greyed out, with `reason`, and not
    // selectable while its condition is false.
    bool disabled = false;
    std::string reason{};
};

// A timed choice ([choice duration=5s default=2]) while it is up.
struct ChoiceTimeout {
    std::uint64_t totalMs = 0;
    std::uint64_t remainingMs = 0;
    // What running out takes. With `option` (default=<n>): that option when
    // it can be picked (`choice`, an index into the choices), else the story
    // goes on after the choice. Without (default=<label>): a jump to `target`.
    int choice = -1;
    std::string target;
    bool option = false;
};

// A branch path entry (Preview, Play from here) for a timed choice that ran
// out instead of being answered.
inline constexpr int kChoiceTimedOut = -1;

// The least time a loaded save's timed choice still has.
inline constexpr std::uint64_t kChoiceTimeoutAfterLoadMs = 1500;

// PRISMATIX_RANDOM_SEED as a number, when it is set: reproducible random()
// draws for QA, Play from here and Preview.
[[nodiscard]] std::optional<std::uint64_t> RandomSeedSetting();

struct VMCallFrameState {
    std::string script;
    int pc = 0;
    // The [call] the frame returns after, by its stable line identity, so a
    // save made inside a subroutine finds its way back after lines were added
    // or removed above the call (progress::PlaceSaveInProgram).
    std::string callSourceId{};
    std::string callOperationId{};
    // A Story subroutine call: its parameters and [local] variables, and the
    // variable its [return] value goes to (with that variable's type and scope).
    VariantObject locals{};
    std::string result{};
    std::string resultType{};
    std::string resultScope{};
};

// How deep Story subroutine calls may nest before the story stops (PXVM7604).
inline constexpr std::size_t kMaxCallDepth = 256;

// Where a save inside an option's lines (Story `- text` with lines under it)
// may go on when the saved line is gone, without running again what already
// ran (an [add] would add twice).
struct OptionBodyResume {
    struct Line {
        std::string sourceId;
        std::string operationId;
    };
    // The option's stable identity (its body label is named after it).
    std::string optionSourceId;
    // The lines after the saved one, to the end of the option's lines.
    std::vector<Line> following;
    // Whether anything before the saved line in the option's lines may have
    // changed a variable: when nothing did, the variables as saved are the
    // ones the menu was answered with.
    bool effectsBefore = true;
    // Where the option's lines go on: after the choice, or the option's target.
    std::string after;
};

struct VMRuntimeState {
    std::string scriptPath;
    int pc = 0;
    VMState state = VMState::Idle;
    std::vector<VMCallFrameState> callStack;
    std::vector<Choice> choices;
    std::string speaker;
    std::string pendingVoice;
    Color textColor{245,248,255,255};
    Color outlineColor{0,0,0,255};
    int textSpeed = 28;
    std::string textEffect;
    std::string chapter;
    std::string currentBgm;
    std::uint64_t timerRemainingMs = 0;
    bool currentLineSeen = true;
    // The Story's random generator (random(), chance()) once the Story has
    // drawn from it; saved, and part of every rollback checkpoint, so the
    // same draws follow a load or rollback. Unset (also in saves from before
    // it existed) restores the generator to this session's first state, so
    // stories that never draw keep saving the same bytes.
    std::optional<std::uint64_t> randomState;
    // A timed choice that is up, with the time it has left.
    std::optional<ChoiceTimeout> choiceTimeout;
    // At a choice whose options drew from the generator (a random condition
    // or {=N}): the generator before they drew, so asking them again
    // (VM::RefreshPendingChoice) draws the same.
    std::optional<std::uint64_t> choiceRandomState;
    // Saved inside an option's lines: where a load may go on when a game
    // update removed the saved line (progress::PlaceSaveInProgram).
    std::optional<OptionBodyResume> optionBody;
};

// The OptionBodyResume of a save at `anchor` (the saved line's index), when
// that line is inside an option's lines.
[[nodiscard]] std::optional<OptionBodyResume> OptionBodyResumeAt(const Program& program, int anchor);

struct VMConfig {
    std::string bgDir = "Content/Images/Background/";
    std::string ruleDir = "Content/Images/Rules/";
    std::string charDir = "Content/Images/Character/";
    std::string cgDir = "Content/Images/CG/";
    std::string bgmDir = "Content/Audio/Music/";
    std::string seDir = "Content/Audio/SFX/";
    std::string voiceDir = "Content/Audio/Voice/";
    std::string videoDir = "Content/Video/";
    std::string scriptDir = "Content/Scenario/";
    int defaultTextSpeed = 28;
    std::size_t maxInstructionsPerTick = 10'000;
    std::uint64_t maxInstructionsWithoutYield = 1'000'000;
};

class VM {
public:
    VM(io::VFS& vfs, audio::AudioEngine& audio, Stage& stage, Dialogue& dialogue,
       VariableStore& vars, Backlog& backlog);

    void SetConfig(const VMConfig& config) { m_config = config; }
    // Applies a user-preference text speed (settings screen); overrides any
    // script-set speed for subsequent lines.
    void SetDefaultTextSpeed(int ms) {
        m_config.defaultTextSpeed = ms;
        m_textSpeed = ms;
    }
    // Session and Player built-ins, and extension commands without an
    // executor, are handed to this hook (the RuntimeSession). It returns
    // whether it handled the command.
    void SetCommandHook(std::function<bool(const Command&)> hook) { m_commandHook = std::move(hook); }
    // Where extension command descriptors (and their executors) are found.
    // The RuntimeSession passes its own registry; a VM on its own uses the
    // process-wide CommandRegistry::Global().
    void SetCommandRegistry(const CommandRegistry* registry) {
        m_registry = registry ? registry : &CommandRegistry::Global();
        m_extensionDescriptors.clear();
    }
    [[nodiscard]] const CommandRegistry& Commands() const { return *m_registry; }
    // Passed to extension executors.
    void SetCommandExecutionContext(CommandExecutionContext context) {
        m_executionContext = context;
    }
    void SetExecutionSafetyHook(
        std::function<ExecutionVerdict(const Command&, bool seeking)> hook) {
        m_executionSafetyHook = std::move(hook);
    }
    void SetDiagnosticSourceResolver(
        std::function<void(diag::Diagnostic&, const Command&)> resolver) {
        m_diagnosticSourceResolver = std::move(resolver);
    }
    // Localization: maps source text to the active language. Applied to dialogue
    // lines and choice labels after variable substitution.
    void SetTextFilter(std::function<std::string(const std::string&, const std::string&)> filter) {
        m_textFilter = std::move(filter);
    }
    // A locale string by key (a music title's bgm.<name>), else the fallback.
    [[nodiscard]] std::string LocaleText(const std::string& key, const std::string& fallback) const {
        return FilterText(fallback, key);
    }
    // A line's recording by its ID: <voiceDir><locale>/<id>.<ext> for the
    // language's own voice set, else <voiceDir><id>.<ext>; empty when there
    // is none.
    [[nodiscard]] std::string LineVoice(const std::string& textId) const;
    void SetCharacterLocale(std::string locale) {
        m_characterLocale = std::move(locale);
    }
    // Read-text tracking: called with "script:line" for every dialogue line;
    // returns whether that line was already seen (既讀). Drives skip-read-only.
    void SetSeenHook(std::function<bool(const std::string& key)> hook) {
        m_seenHook = std::move(hook);
    }
    // Rewrites each Story line before the message shows it and the backlog
    // keeps it (extensions' line filters); empty for none.
    void SetLineFilter(LineFilter filter) { m_lineFilter = std::move(filter); }
    [[nodiscard]] const LineFilter& GetLineFilter() const noexcept { return m_lineFilter; }
    void SetChoiceSeenHook(std::function<void(const std::string& key)> hook) {
        m_choiceSeenHook = std::move(hook);
    }
    // Auto-voice convention: character id/display-name -> voice directory.
    // A say without an explicit voice tries "<dir><scriptStem>_<line>.{ogg,wav,mp3}".
    void SetVoiceDirs(std::unordered_map<std::string, std::string> dirs) {
        m_voiceDirs = std::move(dirs);
    }
    // Character ids and expression images are resolved centrally from the
    // typed GameCatalog. Explicit command file= still takes precedence.
    // Clamped variables ([var hp=50 min=0 max=100 clamp]) are kept inside
    // their range from here on.
    void SetGameCatalog(const GameCatalog& catalog);
    [[nodiscard]] bool CurrentLineSeen() const { return m_currentLineSeen; }
    // Video: [video file="op.mpg" skippable="true"] suspends the VM and hands the
    // resolved path to the host. The host plays it and calls NotifyVideoDone().
    void SetVideoHook(std::function<void(const std::string& path, bool skippable)> hook) {
        m_videoHook = std::move(hook);
    }
    void NotifyVideoDone();
    // While the host brings the story to a position at once (the Player
    // starting at a Story line): a [video] is passed without being played,
    // and a replay that meets an awaitable command asks `settleExternal` to
    // finish it (true when it did) instead of stopping there.
    void SetPassWaits(bool enabled, std::function<bool()> settleExternal = {}) {
        m_passWaits = enabled;
        m_settleExternal = std::move(settleExternal);
    }
    void WaitExternal() { m_state = VMState::WaitingExternal; }
    // Session commands (for example a screen transition) hold the script
    // for a time. Click and skip advance past it like an authored [wait].
    // `hold` keeps an elapsed wait going while it returns true (a screen
    // transition that fell behind wall-clock time); a click still skips it.
    void WaitFor(std::uint64_t milliseconds, std::function<bool()> hold = {}) {
        m_timerMs = milliseconds;
        m_timerStart = m_nowMs;
        m_timerHold = std::move(hold);
        m_state = VMState::WaitingTimer;
        m_waitRequested = true;
    }
    void NotifyExternalDone();
    void SetUnlockHook(std::function<void(const std::string& kind, const std::string& id)> hook) {
        m_unlockHook = std::move(hook);
    }

    bool LoadScript(const std::string& scriptPath);
    // The script a [call] across files or its [return] would load, compiled
    // the same way but not run; none when it cannot be read or has errors. A
    // save placed after an update finds its frames' [call]s in it
    // (progress::PlaceSaveInProgram).
    [[nodiscard]] std::shared_ptr<const Program> CompileScript(const std::string& scriptPath) const;
    bool LoadScenarioText(std::string_view text, const std::string& scriptPath);
    bool LoadCompiledProgram(Program program, const std::string& scriptPath);
    // Shares an immutable compiled program instead of copying it; a program
    // that is not linked yet is linked into a private copy.
    bool LoadCompiledProgram(std::shared_ptr<const Program> program,
                             const std::string& scriptPath);
    // Starts the already-loaded program directly at an authored label.  This
    // is the bounded runtime primitive used by scene replay and flowchart
    // jump UIs; presentation cleanup remains the host's responsibility.
    bool RestartAtLabel(std::string_view label);
    // Starts the loaded program at a code index; with `run` false it stays
    // Idle there, for a replay to run it (ReplayCompiledProgramAt).
    bool RestartAt(int codeIndex, bool run = true);
    ProgramSeekStatus LoadCompiledProgramAt(Program program,
                                            const std::string& scriptPath,
                                            int operationIndex);
    ProgramSeekStatus ReplayCompiledProgramAt(
        int operationIndex, std::span<const int> branchPath = {},
        std::size_t* choicesConsumed = nullptr);
    ProgramPatchStatus PatchCompiledProgram(Program program,
                                            const std::string& scriptPath);
    // As above with a shared, linked program (an unlinked one is linked into
    // a private copy). A refused program is left as it is, so the caller can
    // start it instead of building it again.
    ProgramPatchStatus PatchCompiledProgram(std::shared_ptr<const Program> program,
                                            const std::string& scriptPath);
    // `realDt`: the frame's real elapsed time (Stage::Update).
    void Update(std::uint64_t nowMs, float dt, float realDt);
    void Update(std::uint64_t nowMs, float dt) { Update(nowMs, dt, dt); }
    [[nodiscard]] VMRunResult RunSlice(std::size_t maxInstructions);
    void OnAdvance();
    // Present a script-authored line through the same seen/backlog/dialogue
    // path as Story say, without changing the hosting Story program counter.
    // The caller supplies stable source and operation identities and owns the
    // external await/advance checkpoint.
    [[nodiscard]] Status PresentScriptSay(const Command& command);
    // An extension command's Story flow (ctx.session.jump/call): does the
    // running program have `label` (a Story label name, with or without
    // its '@')? A `scene#label` target is checked when it is taken.
    [[nodiscard]] bool HasStoryLabel(std::string_view label) const;
    // The extension command `command` ended asking to jump to (call false)
    // or call `label`. While the VM waits on the command the Story moves at
    // once (a [call] returns to the line after the command); during the
    // command's own dispatch it moves when the dispatch returns.
    Status RedirectFromCommand(const Command& command, bool call, std::string label);
    // The command's `-> name` (its "$result" argument) gets `value`, checked
    // like a [call]'s result against the variable's type.
    Status AssignCommandResult(const Command& command, const Variant& value);
    void SelectChoice(int index);
    // At a choice (after a load, a rollback or a language switch): asks its
    // options again from the running program and the current variables, so
    // their text, conditions, reasons, targets and [set] lines are the
    // current Story's. A countdown keeps the time it had. When nothing can be
    // picked any more, the story goes on after the choice (Running).
    void RefreshPendingChoice();
    void Resume();

    // --- Debugger ---
    void ToggleBreakpoint(int line) {
        if (!m_breakpoints.erase(line)) m_breakpoints.insert(line);
    }
    void ClearBreakpoints() { m_breakpoints.clear(); }
    [[nodiscard]] const std::set<int>& Breakpoints() const { return m_breakpoints; }
    bool DebugPause();     // pause without discarding the current waiting/running state
    // Resumes past the current breakpoint. `skipCurrent` false: the command
    // at the program counter is asked about again (its line has not been
    // stopped on yet: a debugger stopped on the line before it, which ran).
    void DebugContinue(bool skipCurrent = true);
    void DebugStep();      // execute exactly one command, then pause again
    [[nodiscard]] bool ManuallyPaused() const { return m_debugResumeState.has_value(); }
    // The Story debugger (Engine/Session/StoryDebugger.h): asked before each
    // command runs, except while seeking to a position and for the command a
    // resume starts with; true pauses the story there, as a breakpoint does.
    // `gone` is called when this VM is destroyed with the hook still set: a
    // debugger outlives the VMs it debugs (its breakpoints survive a
    // development Player's reload, which makes a new session), so the VM
    // tells it to let go instead of the debugger touching a destroyed VM.
    // One debugger per VM: setting a hook replaces the last (and its `gone`).
    using DebugStopHook = std::function<bool(int pc)>;
    void SetDebugStopHook(DebugStopHook hook, std::function<void()> gone = {}) {
        m_debugStopHook = std::move(hook);
        m_debugGone = std::move(gone);
    }
    ~VM();
    VM(const VM&) = delete;
    VM& operator=(const VM&) = delete;
    // The running subroutine calls, outermost first: the [call] each came
    // from (its operation id; empty for a frame restored without it).
    [[nodiscard]] std::size_t CallDepth() const { return m_callStack.size(); }
    [[nodiscard]] const std::string& CallOperationIdAt(std::size_t index) const {
        return m_callStack[index].callOperationId;
    }

    [[nodiscard]] VMState State() const { return m_state; }
    [[nodiscard]] bool Blocking() const;
    [[nodiscard]] const VMConfig& Config() const { return m_config; }
    // A bare file name resolves under `dir`; a path is used as written.
    [[nodiscard]] std::string Resolve(const std::string& dir, const std::string& file) const;
    [[nodiscard]] const std::vector<Choice>& Choices() const { return m_choices; }
    // The countdown of a timed choice that is up; nullopt otherwise.
    [[nodiscard]] const std::optional<ChoiceTimeout>& ChoiceTimer() const { return m_choiceTimeout; }
    // Player setting: off, timed choices wait like any other (accessibility).
    void SetChoiceTimeoutsEnabled(bool enabled) { m_choiceTimeoutsEnabled = enabled; }
    [[nodiscard]] bool ChoiceTimeoutsEnabled() const { return m_choiceTimeoutsEnabled; }
    // Holds the countdown (an unfocused window, a backgrounded app). The
    // first frame after the hold ends, a load or a resume is not counted.
    void SetChoiceTimeoutHeld(bool held) {
        if (m_choiceTimeoutHeld && !held) m_skipChoiceFrame = true;
        m_choiceTimeoutHeld = held;
    }
    // Called when a timed choice runs out, before its default is taken (the
    // Preview records it in its branch path).
    void SetChoiceTimeoutHook(std::function<void()> hook) { m_choiceTimeoutHook = std::move(hook); }
    // Runs the waiting timed choice out now (a replayed kChoiceTimedOut);
    // false when no timed choice is up.
    bool TimeOutChoice();
    [[nodiscard]] const std::string& Chapter() const { return m_chapter; }
    [[nodiscard]] const std::string& CurrentBgm() const { return m_currentBgm; }
    // Rollback restores audio outside the VM; keep the bookkeeping in sync.
    void OverrideCurrentBgm(const std::string& path) { m_currentBgm = path; }
    [[nodiscard]] const std::string& CurrentScript() const { return m_scriptPath; }
    [[nodiscard]] const Program& CurrentProgram() const { return *m_program; }
    // The running program, for a caller that keeps it (save identities).
    [[nodiscard]] const std::shared_ptr<const Program>& SharedProgram() const {
        return m_program;
    }
    [[nodiscard]] int ProgramCounter() const { return m_pc; }
    [[nodiscard]] int CurrentSourceLine() const {
        if (m_program->code.empty()) return 0;
        int index = m_pc;
        if (m_state == VMState::WaitingClick && index > 0) --index;
        if (index < 0 || index >= static_cast<int>(m_program->code.size())) return 0;
        return m_program->code[static_cast<std::size_t>(index)].line;
    }
    // The operation the story stands at. Past the last one (the story has
    // ended and its last screen stays) it is the last one, so a save made on
    // that screen has a stable anchor and loads back to it.
    [[nodiscard]] int CurrentOperationIndex() const {
        if (m_program->code.empty()) return -1;
        int index = m_pc;
        if ((m_state == VMState::WaitingClick || m_state == VMState::WaitingTimer ||
             m_state == VMState::WaitingVideo || m_state == VMState::WaitingExternal) &&
            index > 0) --index;
        const int count = static_cast<int>(m_program->code.size());
        if (index >= count) index = count - 1;
        return index < 0 ? -1 : index;
    }
    [[nodiscard]] std::string CurrentSourceId() const {
        const int index = CurrentOperationIndex();
        return index < 0 ? std::string{} : m_program->code[static_cast<std::size_t>(index)].sourceId;
    }
    [[nodiscard]] std::string CurrentOperationId() const {
        const int index = CurrentOperationIndex();
        return index < 0 ? std::string{} : m_program->code[static_cast<std::size_t>(index)].operationId;
    }
    [[nodiscard]] const std::string& CurrentDocumentId() const {
        return m_program->documentId;
    }
    // pc to store in a save: while waiting for a click it backs up onto the say
    // command so loading the save re-displays the line being read.
    [[nodiscard]] int SavePoint() const {
        return (m_state == VMState::WaitingClick && m_pc > 0) ? m_pc - 1 : m_pc;
    }

    void SeekTo(const std::string& scriptPath, int pc);
    [[nodiscard]] VMRuntimeState CaptureState() const;
    bool RestoreState(const VMRuntimeState& state, std::uint64_t nowMs = 0);
    bool RestoreCompiledState(const VMRuntimeState& state, Program program,
                              std::uint64_t nowMs = 0);
    bool RestoreCompiledState(const VMRuntimeState& state,
                              std::shared_ptr<const Program> program,
                              std::uint64_t nowMs = 0);
    [[nodiscard]] bool SafetyRejected() const { return m_safetyRejected; }
    void ClearSafetyRejection() { m_safetyRejected = false; }
    [[nodiscard]] bool Seeking() const { return m_seeking; }
    // Skip mode: voices and sound effects are not started and Stage
    // transitions complete immediately. Backlog entries keep their voice.
    void SetFastForward(bool enabled);
    [[nodiscard]] bool FastForward() const { return m_fastForward; }
    [[nodiscard]] VMRunResult LastRunResult() const { return m_lastRunResult; }
    // The last time the Story stopped itself (PXRUNTIME7311, a loop that
    // never shows anything), for a development host to show the author.
    struct StoryStop {
        std::string code, message, details, path;
        int line = 0;
        std::uint64_t serial = 0;
    };
    [[nodiscard]] const std::optional<StoryStop>& LastStop() const { return m_lastStop; }
    // The Story's random generator. A new VM seeds it from the system; tests
    // and QA seed it for reproducible draws.
    void SeedRandom(std::uint64_t seed) {
        m_randomInitial = m_randomState = seed;
        m_randomUsed = false;
    }
    [[nodiscard]] std::uint64_t RandomState() const { return m_randomState; }

private:
    // What an executed instruction asks of the run loop.
    enum class Step : std::uint8_t {
        Next,      // advance the pc; stop if the command started a wait
        Continue,  // the command moved the pc itself
        Await,     // stop: the VM waits for input, a timer or the host
        Finish,    // stop: the story ended
    };

    bool LoadProgram(const std::string& scriptPath);
    // Makes `program` the running program, linking it first if needed.
    void InstallProgram(Program program);
    void InstallProgram(std::shared_ptr<const Program> program);
    // Why the program cannot be patched in where the story stands; none when it can.
    [[nodiscard]] std::optional<ProgramPatchStatus> PatchRefusal(
        const Program& program, const std::string& scriptPath) const;
    // After a patch: shows the active line or the choices again from the new program.
    void ResumePatchedProgram(int activeIndex);
    VMRunResult Run();
    Step Execute(const Command& cmd, const Operands& ops);
    Step Delegate(const Command& cmd);
    Step ExecuteExtension(const Command& cmd);
    Step StartTimer(std::uint64_t milliseconds);
    void ExecuteTextHeader(const Operands& ops);
    void ExecuteBackground(const Operands& ops);
    void ExecuteLayer(const Operands& ops);
    void ExecuteLayerClear(const Operands& ops);
    void ExecuteCharacter(const Command& cmd, const Operands& ops);
    void ExecuteCharacterFace(const Command& cmd, const Operands& ops);
    void ExecuteBgm(const Operands& ops);
    // [bgm.queue], [bgm.queue.clear], [bgm.next], [bgm.pause], [bgm.resume].
    void ExecuteBgmControl(const Operands& ops);
    // z, flip and the anchor of a [show]; `beforePlacing` applies only the
    // anchor (an offstage slot needs it), after placing the rest and the fade.
    void ApplyCharacterLook(const std::string& name, const Operands& ops, bool beforePlacing);
    void ExecuteSe(const Operands& ops);
    void ExecuteVar(const Command& cmd, const Operands& ops);
    // One assignment in the setVariable encoding (name, scope, type and
    // value, add or expression): what a chosen option's [set]/[add] does.
    void Assign(const VariantObject& assignment, const Command& cmd);
    // Story text as shown (StoryText.h, ShowStoryText): `text` is already in
    // the player's language; inline [if=N] and {name}/{=N} are filled in.
    [[nodiscard]] std::string ShowText(std::string_view text, const Command& cmd) const;
    // Shown text other than a line (a choice option, a reason, a caption, a
    // notice) through the extensions' line filters, named by kind.
    [[nodiscard]] std::string FilterShown(std::string text, std::string_view textId, std::string_view kind) const {
        return m_lineFilter && !text.empty() ? m_lineFilter({text, {}, textId, m_characterLocale, kind}) : text;
    }
    // Written text shown as a line is: its translation, inline [if]s, {…},
    // then the line filters as `kind`. Empty stays empty.
    [[nodiscard]] std::string ShownText(const std::string& written, const std::string& textId, const Command& cmd,
                                        std::string_view kind) const {
        return written.empty() ? written : FilterShown(ShowText(FilterText(written, textId), cmd), textId, kind);
    }
    Step ExecuteShake(const Command& cmd, const Operands& ops);
    Step ExecuteActorAction(const Command& cmd, const Operands& ops);
    Step ExecuteCredits(const Operands& ops);
    // VMCamera.cpp: [camera] (its moves and depth of field) and [depth].
    Step ExecuteCamera(const Command& cmd, const Operands& ops);
    Step ExecuteCameraMove(const Command& cmd, const Operands& ops);
    Step ExecuteDepth(const Command& cmd, const Operands& ops);
    Step ExecuteMove(const Command& cmd, const Operands& ops);
    Step ExecuteAnimate(const Command& cmd, const Operands& ops);
    Step ExecuteVideo(const Command& cmd, const Operands& ops);
    void HandleSay(const Command& cmd, const Operands& ops, bool recordPlayback = true);
    // A dialogue line ready for the Dialogue; a seek keeps only the last.
    struct PendingLine {
        std::string speaker;
        std::string text;
        int speed = 0;
        Color textColor;
        Color outlineColor;
        std::string voice;
        std::string effect;
        std::string character;
        std::string face;
        // Story [extend]: goes on in the message on screen.
        bool extend = false;
        // [extend] lines a seek passed after this one, in order.
        struct Part {
            std::string text;
            int speed = 0;
            std::string voice;
        };
        std::vector<Part> extensions{};
    };
    void PresentLine(const PendingLine& line);
    void PresentPendingLine();
    void CollectChoices();
    // Moves the pc past the consecutive choice block starting at it.
    void SkipChoiceBlock();
    bool EvaluateCondition(const Command& cmd, const Operands& ops) const;
    bool EvaluateCompiled(const Expression& expression, const Command& cmd) const;
    bool EvaluateExpression(const Variant& encoded, const Command& cmd) const;
    void ApplyDiagnosticSource(diag::Diagnostic& diagnostic,
                               const Command& command) const;
    // Jumps to a label in the current program or loads another script.
    // Returns false (leaving the pc untouched) when the target is empty or
    // cannot be resolved; callers decide how to advance.
    // Takes the target by value: loading another script replaces the program
    // the caller's argument may live in.
    bool JumpToTarget(std::string target);

    io::VFS& m_vfs;
    audio::AudioEngine& m_audio;
    Stage& m_stage;
    Dialogue& m_dialogue;
    VariableStore& m_vars;
    Backlog& m_backlog;

    VMConfig m_config;
    std::function<bool(const Command&)> m_commandHook;
    std::function<void(const std::string&, const std::string&)> m_unlockHook;
    std::function<std::string(const std::string&, const std::string&)> m_textFilter;
    std::function<bool(const std::string&)> m_seenHook;
    LineFilter m_lineFilter;
    std::function<void(const std::string&)> m_choiceSeenHook;
    std::function<void(const std::string&, bool)> m_videoHook;
    bool m_currentLineSeen = true;

    // The line's translation; a line without one (or with an empty one)
    // shows its own text, never an empty box.
    [[nodiscard]] std::string FilterText(const std::string& text,const std::string& textId={}) const {
        if (!m_textFilter) return text;
        std::string filtered = m_textFilter(textId, text);
        return filtered.empty() ? text : filtered;
    }

    // Never null; an empty program until one is loaded.
    std::shared_ptr<const Program> m_program;
    const CommandRegistry* m_registry = &CommandRegistry::Global();
    CommandExecutionContext m_executionContext{};
    // Extension descriptors resolved per instruction index, dropped when the
    // program or the registry generation changes.
    std::unordered_map<int, const CommandDescriptor*> m_extensionDescriptors;
    std::uint64_t m_extensionGeneration = 0;
    std::string m_scriptPath;
    int m_pc = 0;
    VMState m_state = VMState::Idle;

    struct CallFrame {
        std::string script;  // script the [call] lives in, so [return] crosses files
        int pc = 0;
        // Where a [return] value goes (empty: nowhere), its type and scope.
        std::string result{};
        std::string resultType{};
        std::string resultScope{};
        // The [call]'s stable identity, saved with the frame (VMCallFrameState):
        // known here even when the [call] is in another script than the one running.
        std::string callSourceId{};
        std::string callOperationId{};
    };
    // A [call] with arguments: they become the callee's locals; the label it
    // goes to supplies defaults for the parameters left out.
    void ApplyLabelParameters(const Command& label);
    // ctx.session.jump/call from an extension command (RedirectFromCommand).
    struct CommandRedirect {
        bool call = false;
        std::string label;
        std::string command;
        std::string sourceId;
        std::string operationId;
    };
    // Jumps or calls; a call returns to `returnPc`. False (nothing changed,
    // diagnostic emitted) when the label is not there.
    bool ApplyCommandRedirect(const CommandRedirect& redirect, int returnPc);
    std::optional<CommandRedirect> m_commandRedirect;

    std::vector<Choice> m_choices;
    std::optional<ChoiceTimeout> m_choiceTimeout;
    std::optional<std::uint64_t> m_choiceRandomState;
    bool m_choiceTimeoutsEnabled = true;
    bool m_choiceTimeoutHeld = false;
    bool m_skipChoiceFrame = false;
    std::function<void()> m_choiceTimeoutHook;
    // Takes a timed choice's default (item rules in ChoiceTimeout).
    void ExpireChoice();
    // Counts a timed choice down by the frame time; at zero takes its default.
    void UpdateChoiceTimeout(float dt);
    // Some offered option is not greyed out.
    [[nodiscard]] bool AnyChoiceSelectable() const;
    std::vector<CallFrame> m_callStack;
    std::set<int> m_breakpoints;
    DebugStopHook m_debugStopHook;
    std::function<void()> m_debugGone;
    bool m_skipBacklogOnce = false;  // set when a load re-executes the saved say
    bool m_skipBreakOnce = false;
    bool m_stepping = false;
    int m_stepBudget = 0;
    std::optional<VMState> m_debugResumeState;
    std::optional<int> m_seekTargetPc;
    std::optional<PendingLine> m_pendingLine;
    bool m_seeking = false;
    bool m_fastForward = false;
    bool m_passWaits = false;
    std::function<bool()> m_settleExternal;
    // Set by WaitFor from a command hook; the run loop yields once for it.
    bool m_waitRequested = false;
    std::function<bool()> m_timerHold;
    bool m_safetyRejected = false;
    // An extension command (its executor or the host hook) is running its
    // synchronous part: the state is still the wait the Story came from.
    bool m_inExtensionCommand = false;
    std::uint64_t m_instructionsWithoutObservableYield = 0;
    // Where the last jump back went since the story last waited; -1: none.
    int m_loopHead = -1;
    std::optional<StoryStop> m_lastStop;
    VMRunResult m_lastRunResult{};
    std::function<ExecutionVerdict(const Command&, bool)> m_executionSafetyHook;
    std::function<void(diag::Diagnostic&, const Command&)>
        m_diagnosticSourceResolver;

    std::string m_speaker;
    std::string m_characterLocale;
    std::string m_pendingVoice;  // set by a [text voice=...] header, consumed by the next say
    GameCatalog m_catalog;
    std::unordered_map<std::string, std::string> m_voiceDirs;
    Color m_textColor{ 245, 248, 255, 255 };
    Color m_outlineColor{ 0, 0, 0, 255 };
    int m_textSpeed = 28;
    std::string m_textEffect;
    std::string m_chapter;
    std::string m_currentBgm;

    // SplitMix64, like an extension's ctx.random; random() and chance() in
    // Story expressions draw from it through m_functions.
    std::uint64_t m_randomState = 0;
    std::uint64_t m_randomInitial = 0;
    bool m_randomUsed = false;
    ExpressionFunctions m_functions;
    std::uint64_t NextRandom();
    static std::uint64_t SystemSeed();
    [[nodiscard]] const ExpressionFunctions* ExpressionContext() const { return &m_functions; }

    std::uint64_t m_timerStart = 0;
    std::uint64_t m_timerMs = 0;
    std::uint64_t m_nowMs = 0;
    // The timer belongs to a Story [credits] roll; skippable=false ignores
    // clicks and skip until the roll ends.
    bool m_creditsWait = false;
    bool m_timerUnskippable = false;
    // Ends a timer wait (elapsed, clicked or seeked past) before running on.
    void EndTimerWait();
};

}
