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
struct Expression;
struct Program;
}  // namespace vn
}  // namespace px

namespace px::debug {

// The protocol revision; a request may name the one it speaks ("protocol").
inline constexpr int kStoryDebugProtocol = 1;

class StoryDebugger {
public:
    explicit StoryDebugger(RuntimeSession& session);
    ~StoryDebugger();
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
        std::string file;
        int line = 0;
        int requestedLine = 0;
        std::string sourceId;
        bool verified = false;
        std::string message;
        std::string conditionText;
        std::shared_ptr<const vn::Expression> condition;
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

    RuntimeSession& m_session;
    std::vector<Breakpoint> m_breakpoints;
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
