#pragma once

#include "Applications/Player/LoopbackServer.h"
#include "Engine/Session/StoryDebugger.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The development session of `prismatix run --dev` (docs/cli.md, run): a
// loopback channel through which the CLI reloads the running game with what
// it has just rebuilt and opens it at a Story position, instead of starting
// a new Player. The window, graphics device, shaders and audio device stay;
// the package is read again and the game is set up anew around them.
//
// It is never on in a shipped game. It starts only when all of these hold:
// - the package is a development Play package (Package/manifest.json has
//   looseContent, which only `prismatix run --dev` packs: such a package
//   has no content of its own and cannot run without the CLI anyway);
// - PRISMATIX_DEV_SESSION names the file the Player writes its port to;
// - PRISMATIX_DEV_SESSION_TOKEN holds the session's secret (32 to 256
//   letters, digits, '-' or '_'; the CLI makes a random one per launch).
// The Player removes the token from its environment once read. It listens on
// 127.0.0.1 only, on a port the system picks, and every request must carry
// the token: a request without it, or with another, is refused and its
// connection closed, and a line that is not a JSON object (an HTTP request a
// web page sent to the port) closes the connection.
//
// PRISMATIX_DEV_SESSION_KEEP=1: closing the window hides the game instead
// of quitting, so the next Play shows it again at once. It still quits when
// the CLI that started it exits (PRISMATIX_EXIT_WITH_PROCESS).
//
// Requests are newline-delimited JSON objects, one response each, in order:
//   -> {"token": "...", "id": 1, "op": "hello"}
//   <- {"id": 1, "ok": true, "result": {"pid": 1234, "visible": true, ...}}
//   <- {"id": 1, "ok": false, "error": {"code": "PXPLAYER5043", "message": "..."}}
// Operations:
//   hello                 the Player's pid, game id, window state
//   reload [start] [show] read the package again and restart the game in
//                         this process; `start` is a Story start request
//                         like PRISMATIX_START_AT's ({operation, attempts});
//                         without it the game opens at its title. Answered
//                         once the first frame is on screen, with the start
//                         outcome and the reload's timeline. PXPLAYER5043
//                         when the change needs a new Player (graphics tier,
//                         resolution, effects, native extensions).
//   show | hide           show and raise the window, or hide it
//   debug {request}       the Story debugger (Engine/Session/StoryDebugger.h):
//                         {"response": ..., "events": [...]}, the events
//                         not yet delivered
//   debugEvents [timeoutMs]
//                         waits for the debugger's next events (the story
//                         stopped, ended, breakpoints bound to a reloaded
//                         story) and answers {"events": [...]} as soon as
//                         there are any, or {"events": [], "timedOut": true}
//                         after timeoutMs (default 25000, at most 60000). The
//                         one exception to "in order": requests sent while it
//                         waits are answered first, so match answers by id.
//                         A newer debugEvents answers the waiting one with no
//                         events. Each event is delivered once, in whichever
//                         answer (debug or debugEvents) goes out first.
//   quit                  answer, then exit
//
// The debugger belongs to the session, not to one game: breakpoints and
// watches stay through reloads and bind to the reloaded story by themselves.
// PRISMATIX_DEV_DEBUG names a JSON file holding an array of debug requests
// (setBreakpoints, setWatches) applied before the story's first line runs, so
// a breakpoint there stops; `reload` takes the same array as "debug" and
// answers their responses as "debug".
namespace px::player {

class DevSession {
public:
    struct Request {
        std::uint64_t connection = 0;
        nlohmann::json id;
        std::string op;
        nlohmann::json body;
    };

    ~DevSession();
    // The session the environment asks for, when the package allows one;
    // nullptr (with a log line saying why) otherwise.
    static std::unique_ptr<DevSession> StartFromEnvironment(bool developmentPackage);
    // For tests: a session on a free loopback port with this token.
    static std::unique_ptr<DevSession> Start(std::string token, std::string& error);

    [[nodiscard]] std::uint16_t Port() const;
    // Authenticated requests received since the last call. Refused ones were
    // already answered and their connections closed.
    [[nodiscard]] std::vector<Request> TakeRequests();
    void Reply(const Request& request, nlohmann::json result);
    void Fail(const Request& request, const std::string& code, const std::string& message);

    [[nodiscard]] bool KeepWarm() const { return m_keepWarm; }
    // Whether the window's close button was pressed since the last call
    // (only watched while KeepWarm).
    [[nodiscard]] bool TakeCloseRequest() { return m_closeRequested.exchange(false); }
    void NoteCloseRequest() { m_closeRequested = true; }

    // A reload being carried out: the old game has ended and the new one
    // answers it once its first frame is on screen.
    std::optional<Request> reload;
    // When the reload was asked for, in milliseconds since the process
    // started (the reload's timeline counts from it).
    double reloadRequestedMs = 0.0;
    // The reload asked for the window to be shown with the new game.
    bool showAfterReload = false;
    // The responses to the debug requests the reload came with.
    nlohmann::json reloadDebugResponses;

    // The Story debugger (op "debug"): made by the first debug request or
    // by PRISMATIX_DEV_DEBUG, attached to each game's session in turn.
    [[nodiscard]] debug::StoryDebugger& StoryDebugger();
    [[nodiscard]] debug::StoryDebugger* StoryDebuggerIfAny() { return m_storyDebugger.get(); }
    // Applies debug requests (an array) in order; their responses.
    nlohmann::json ApplyDebugRequests(const nlohmann::json& requests);
    // A debugEvents request: waits until `nowMs` passes `deadlineMs`.
    void WaitForDebugEvents(Request request, std::uint64_t nowMs);
    // Answers a waiting debugEvents when the debugger has events or its time
    // is up. Called once per frame.
    void ServeDebugWait(std::uint64_t nowMs);

private:
    DevSession() = default;
    void WatchWindowClose();

    std::unique_ptr<debug::StoryDebugger> m_storyDebugger;
    std::optional<Request> m_debugWait;
    std::uint64_t m_debugWaitDeadline = 0;
    std::unique_ptr<LoopbackLineServer> m_server;
    std::string m_token;
    bool m_keepWarm = false;
    bool m_watchingClose = false;
    std::atomic<bool> m_closeRequested{false};
};

// The token rule above: 32 to 256 of [A-Za-z0-9_-].
[[nodiscard]] bool DevSessionTokenValid(std::string_view token);
// Compares without stopping at the first difference.
[[nodiscard]] bool DevSessionTokenMatches(std::string_view expected, std::string_view given);

}  // namespace px::player
