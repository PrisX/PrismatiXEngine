#pragma once

// The Story debugger: breakpoints by file and line or by a line's save
// identity, pause, continue, step to the next line, into and out of
// author-defined commands ([macro]) and subroutine calls ([call]), the call
// stack, every variable with its type and scope, setting a variable while
// paused, and watch expressions evaluated at every stop.
//
// One JSON protocol, the same in every host that carries it
// (docs/studio-preview.md#story-debugger): the WASM Preview
// (px_preview_control {"command": "debug", "request": {...}}), the native
// Preview Host (request "storyDebug") and the development Player of
// `prismatix run --dev` (DevSession op "debug"). A shipped game has none of
// those channels, so it is never debuggable.
//
// Requests are objects {"command": "...", ...}; each gets one response,
// {"ok": true, "command": "...", ...} or {"ok": false, "command": "...",
// "error": {"code": "PXDEBUG...", "message": "...", "fix": "..."}}. What
// happens later (the story stops, ends) is an event, {"event": "stopped",
// ...} or {"event": "ended"}, taken with TakeEvents.
//
// Breakpoints and watches belong to the debugger, not to one program: set
// before the story is loaded they wait ("pending"), and whenever the running
// program changes (a preview's apply, a development Player's reload, which
// attaches the same debugger to the new session) every breakpoint is bound
// again from what the editor sent, keeping its id. When that changes what a
// breakpoint is bound to, a {"event": "breakpoints", "breakpoints": [...]}
// event says so.

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace px {
class RuntimeSession;
namespace vn {
struct Command;
struct Expression;
struct Program;
}  // namespace vn
}  // namespace px

namespace px::debug {

// The protocol revision; a request may name the one it speaks ("protocol").
inline constexpr int kStoryDebugProtocol = 1;

class StoryDebugger {
public:
    // A debugger for no session yet: breakpoints and watches wait for Attach.
    StoryDebugger();
    explicit StoryDebugger(RuntimeSession& session);
    ~StoryDebugger();
    // Debugs `session` from now on (nullptr: none, the story is gone). The
    // previous session is left as it stands, without resuming it: it is
    // being replaced. Breakpoints, watches and undelivered events stay.
    // The debugger may outlive a session it is attached to: the session's VM
    // detaches it as it is destroyed (VM::SetDebugStopHook), so a host that
    // replaces or tears down a session never leaves the debugger pointing
    // at it, whatever order it does that in.
    void Attach(RuntimeSession* session);
    [[nodiscard]] bool Attached() const { return m_session != nullptr; }
    // The story was just opened at a line (replayed up to it, without asking
    // the debugger): stops it there when a breakpoint is on that line, as if
    // it had arrived there by playing. `openedAt` is the operation it was
    // opened at: a line that does not wait ([bg], [show], [set]) has run on
    // the way to the next one, where the story stands paused, and still
    // counts. True when it stopped.
    bool StopAtOpenedLine(int openedAt = -1);
    StoryDebugger(const StoryDebugger&) = delete;
    StoryDebugger& operator=(const StoryDebugger&) = delete;

    // One request; the response. Never throws.
    [[nodiscard]] nlohmann::json Handle(const nlohmann::json& request);
    // After the session ran (each frame): notices that the story ended.
    void Poll();
    // Events since the last call, oldest first.
    [[nodiscard]] std::vector<nlohmann::json> TakeEvents();
    // Stopped at a breakpoint, a step or a pause.
    [[nodiscard]] bool Paused() const;
    // A source map to read when the session has none, if the file exists
    // (a preview's compiled Runtime/main.pxmap).
    void SetSourceMapFile(std::string path);

    // One place in the Story as a frame of the call stack.
    struct Frame {
        // "scene" (the story outside any call), "subroutine" (a [call]) or
        // "command" (an author-defined command's lines).
        std::string kind;
        std::string name;
        std::string file;
        int line = 0;
        // Which call this is: stepping compares frames by it.
        std::string identity;
        // The operation the frame stands at; for a scene or subroutine with
        // a call running inside it, that [call].
        int operationIndex = -1;
        // Subroutine level (0 outside any call), for its locals.
        std::size_t level = 0;
    };

private:
    struct Breakpoint {
        int id = 0;
        // What the editor sent, bound again to each new program.
        nlohmann::json request;
        bool pending = false;
        std::string file;
        int line = 0;
        int requestedLine = 0;
        std::string sourceId;
        bool verified = false;
        std::string message;
        std::string conditionText;
        std::shared_ptr<const vn::Expression> condition;
        // Why the condition could not be read; the breakpoint never binds.
        std::string conditionError;
    };
    struct Watch {
        std::string expression;
        std::shared_ptr<const vn::Expression> compiled;
        std::string error;
    };
    enum class StepMode : std::uint8_t { None, In, Over, Out };
    struct Stop {
        std::string reason;
        int operationIndex = -1;
        std::vector<Frame> frames;  // outermost first
        std::size_t focus = 0;      // the frame the author is in
        int breakpoint = 0;
    };

    bool OnCommand(int pc);
    // The session's VM is being destroyed: forget it without touching it.
    void SessionGone();
    // Forgets everything that belongs to the attached session and program.
    void ResetSessionState();
    // The breakpoint that stops `command` with these frames (its id and the
    // frame it is in), once per arrival; remembers what matched.
    std::optional<std::pair<int, std::size_t>> MatchBreakpoints(const vn::Command& command,
                                                               const std::vector<Frame>& frames);
    [[nodiscard]] RuntimeSession& Session() const { return *m_session; }
    // The running program changed: binds every breakpoint to it.
    void BindIfProgramChanged();
    void Bind(Breakpoint& breakpoint);
    [[nodiscard]] nlohmann::json BreakpointJson(const Breakpoint& breakpoint) const;
    [[nodiscard]] nlohmann::json BreakpointsJson() const;
    [[nodiscard]] std::vector<Frame> Stack(int operationIndex);
    void Name(std::vector<Frame>& frames);
    [[nodiscard]] int IndexOf(const std::string& operationId);
    void EnsureSourceMap();
    void IndexLines();
    void StopAt(std::string reason, int operationIndex, std::vector<Frame> frames, std::size_t focus,
                int breakpoint = 0);
    [[nodiscard]] nlohmann::json StoppedEvent() const;
    [[nodiscard]] nlohmann::json FramesJson() const;
    [[nodiscard]] nlohmann::json VariablesJson() const;
    [[nodiscard]] nlohmann::json WatchesJson() const;
    [[nodiscard]] nlohmann::json Resume(StepMode mode, const std::string& command);

    nlohmann::json SetBreakpoints(const nlohmann::json& request);
    nlohmann::json SetVariable(const nlohmann::json& request);
    nlohmann::json SetWatches(const nlohmann::json& request);
    nlohmann::json Evaluate(const nlohmann::json& request);
    nlohmann::json Pause();
    nlohmann::json Initialize(const nlohmann::json& request);

    RuntimeSession* m_session = nullptr;
    std::vector<Breakpoint> m_breakpoints;
    // The program the breakpoints are bound to, and what the editor was last
    // told about them.
    std::shared_ptr<const vn::Program> m_bound;
    bool m_boundWithMap = false;
    nlohmann::json m_announced;
    int m_nextBreakpointId = 1;
    std::vector<Watch> m_watches;
    std::optional<Stop> m_stop;
    StepMode m_step = StepMode::None;
    std::vector<Frame> m_stepFrom;
    std::size_t m_stepFocus = 0;
    int m_stepIndex = -1;
    bool m_pauseRequested = false;
    // The breakpoints (and frames) the previous operation was on, so the
    // rest of a line's operations do not stop there again.
    std::set<std::string> m_lastHits;
    bool m_ended = false;
    std::string m_sourceMapFile;
    // The program the map read from m_sourceMapFile belongs to.
    std::shared_ptr<const vn::Program> m_mapProgram;
    bool m_mapFromFile = false;
    std::vector<nlohmann::json> m_events;
    // Per program: operation index by id, and the lines that have code.
    std::shared_ptr<const vn::Program> m_indexed;
    std::unordered_map<std::string, int> m_operationIndex;
    std::shared_ptr<const vn::Program> m_linesIndexed;
    std::unordered_map<std::string, std::vector<int>> m_codeLines;
};

}  // namespace px::debug
