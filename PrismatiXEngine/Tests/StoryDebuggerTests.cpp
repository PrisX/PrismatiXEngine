// The Story debugger (Engine/Session/StoryDebugger.h) against its contract,
// Contracts/fixtures/story-debug-protocol.json: every response and event the
// engine sends for a scripted session on story-debug.pxstory, exactly. The
// authoring SDK's story-debug-protocol tests read the same file. Then what a
// fixture cannot show: a save made inside an author-defined command loads
// back inside it (the debugger still sees the command's line), no debugger
// means the story runs exactly as without one, breakpoints sent before the
// story loads wait for it and stop on its first line, the same breakpoints
// bind again to a reloaded story (a new session, or a new program in the
// same one) without being sent again, and frames carry the labels the
// author wrote when a project build renamed them.
//
// To write the fixture's responses after a deliberate protocol change, run
// with PRISMATIX_RECORD_STORY_DEBUG=<path> and review the file it writes.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/StoryDebugger.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <SDL3/SDL_stdinc.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Json = nlohmann::json;
int failures = 0;

void Check(const bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAILED: " << message << '\n';
    ++failures;
}

std::string ReadFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

struct Game {
    px::io::VFS vfs;
    px::audio::AudioEngine audio{vfs};
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
    px::RuntimeSession session{{vfs, audio, renderer, assets}};
    std::uint64_t now = 0;

    // Loading runs the story to its first wait: a debugger that should see
    // the first line is attached to an unloaded game, then Load.
    explicit Game(const std::string& ir = ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH), const bool load = true) {
        session.VM().SetDefaultTextSpeed(0);
        if (load) Load(ir);
    }
    // Loads (again) a program: what a preview's apply does to its session.
    // The source map first, as the hosts give it: the first line's lines are known.
    void Load(const std::string& ir, const std::string& map = ReadFile(PRISMATIX_STORY_DEBUG_MAP_PATH)) {
        Check(static_cast<bool>(session.SetSourceMapText(map, "story-debug.pxmap")), "its source map reads");
        Check(session.StartRuntimeIrText(ir, "memory://story-debug.pxir"), "the debug story starts");
        session.Variables().SetValue("gold", px::Variant(std::int64_t{5}));
        session.Variables().SetValue("名字", px::Variant(std::string("湊")));
    }
    // Runs frames until the story waits for the player or the debugger.
    void Settle(px::debug::StoryDebugger* debugger = nullptr) {
        for (int frame = 0; frame < 120; ++frame) {
            now += 16;
            session.Update(now, 0.016f);
            if (debugger) debugger->Poll();
            const auto state = session.VM().State();
            if (state == px::vn::VMState::WaitingClick || state == px::vn::VMState::Paused ||
                state == px::vn::VMState::Finished)
                return;
        }
    }
    void Click(px::debug::StoryDebugger* debugger = nullptr) {
        session.Advance();
        Settle(debugger);
    }
};

void Contract() {
    Json fixture = Json::parse(ReadFile(PRISMATIX_STORY_DEBUG_PROTOCOL_PATH), nullptr, false);
    Check(fixture.is_object() && fixture["steps"].is_array(), "the protocol fixture reads");
    if (!fixture.is_object()) return;
    const char* record = SDL_getenv("PRISMATIX_RECORD_STORY_DEBUG");
    Game game;
    px::debug::StoryDebugger debugger(game.session);
    // The story starts on a frame of the host's; before that nothing runs.
    std::size_t index = 0;
    for (auto& step : fixture["steps"]) {
        const std::string where = "step " + std::to_string(index++);
        Json response;
        if (step.contains("request")) {
            response = debugger.Handle(step["request"]);
            debugger.Poll();
        } else if (step["host"] == "start") {
            game.Settle(&debugger);
        } else if (step["host"] == "advance") {
            game.Click(&debugger);
        }
        Json events = Json::array();
        for (auto& event : debugger.TakeEvents()) events.push_back(std::move(event));
        if (record) {
            if (step.contains("request")) step["response"] = response;
            step["events"] = events;
            continue;
        }
        if (step.contains("request")) {
            Check(response == step["response"], where + " response\n  got      " + response.dump() +
                                                    "\n  expected " + step["response"].dump());
        }
        const Json expected = step.value("events", Json::array());
        Check(events == expected,
              where + " events\n  got      " + events.dump() + "\n  expected " + expected.dump());
    }
    if (record) {
        std::ofstream out(record, std::ios::binary);
        out << fixture.dump(2) << '\n';
        std::cout << "Recorded " << record << '\n';
    }
}

// A save made on a line inside an author-defined command (two deep) loads
// back there: the same lines follow, and the debugger shows that line in the
// command. Rollback and skip restore the same state.
void SaveInsideCommand() {
    Game game;
    game.Settle();
    game.Click();  // the command's first line: 白音「我來了。」
    game.Click();  // the inner command's line: 白音「（揮手）」
    Check(game.session.Dialogue().State().fullText == "（揮手）", "the inner command's line is on screen");
    const auto saved = game.session.CaptureState();

    std::vector<std::string> after;
    for (int line = 0; line < 4 && game.session.VM().State() == px::vn::VMState::WaitingClick; ++line) {
        game.Click();
        after.push_back(game.session.Dialogue().State().fullText);
    }

    Game loaded;
    loaded.Settle();
    Check(loaded.session.RestoreState(saved, loaded.now).IsOk(), "the save inside the command loads");
    loaded.Settle();
    Check(loaded.session.Dialogue().State().fullText == "（揮手）", "it shows the line it was saved on");
    px::debug::StoryDebugger debugger(loaded.session);
    const Json pause = debugger.Handle({{"command", "pause"}});
    Check(pause["ok"] == true, "a loaded story pauses");
    const Json trace = debugger.Handle({{"command", "stackTrace"}});
    Check(trace["frames"].size() == 3 && trace["frames"][0]["name"] == "招手" && trace["frames"][0]["line"] == 12 &&
              trace["frames"][1]["name"] == "登場" && trace["frames"][1]["line"] == 8 &&
              trace["frames"][2]["kind"] == "scene" && trace["frames"][2]["line"] == 21,
          "the loaded story stands in both commands: " + trace.dump());
    Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "it goes on");
    std::vector<std::string> again;
    for (int line = 0; line < 4 && loaded.session.VM().State() == px::vn::VMState::WaitingClick; ++line) {
        loaded.Click(&debugger);
        again.push_back(loaded.session.Dialogue().State().fullText);
    }
    Check(again == after, "the same lines follow the loaded save");
}

// Breakpoints on a story nothing debugs cost nothing and change nothing:
// with a debugger attached and nothing set, the story reads the same.
void SameStoryWithDebugger() {
    const auto read = [](const bool attach) {
        Game game;
        std::optional<px::debug::StoryDebugger> debugger;
        if (attach) debugger.emplace(game.session);
        game.Settle();
        std::vector<std::string> lines;
        while (game.session.VM().State() == px::vn::VMState::WaitingClick && lines.size() < 16) {
            lines.push_back(game.session.Dialogue().State().fullText);
            game.Click();
        }
        return lines;
    };
    const auto plain = read(false);
    Check(plain.size() == 5 && read(true) == plain, "a debugger with nothing set changes nothing");
}

std::vector<Json> Events(px::debug::StoryDebugger& debugger) {
    std::vector<Json> events;
    for (auto& event : debugger.TakeEvents()) events.push_back(std::move(event));
    return events;
}

const Json* Stopped(const std::vector<Json>& events) {
    for (const auto& event : events)
        if (event.value("event", std::string{}) == "stopped") return &event;
    return nullptr;
}

// Breakpoints sent before there is a story wait for it ("pending"), bind when
// the debugger is attached to a session, and one on the story's first line
// (here on its *start label, which moves to the line after it) stops before
// that line shows.
void PendingBreakpoints() {
    px::debug::StoryDebugger debugger;
    const Json set = debugger.Handle(
        {{"command", "setBreakpoints"},
         {"breakpoints", {{{"file", "Story/main.pxstory"}, {"line", 18}}, {{"file", "Story/other.pxstory"}, {"line", 1}}}}});
    Check(set["ok"] == true && set["breakpoints"].size() == 2 && set["breakpoints"][0]["pending"] == true &&
              set["breakpoints"][0]["verified"] == false && set["breakpoints"][0]["line"] == 18 &&
              set["breakpoints"][1]["pending"] == true,
          "breakpoints before the story are pending: " + set.dump());
    Check(debugger.Handle({{"command", "continue"}})["error"]["code"] == "PXDEBUG1103",
          "the rest waits for the story");
    const Json waiting = debugger.Handle({{"command", "state"}});
    Check(waiting["vmState"] == "notLoaded" && waiting["breakpoints"] == set["breakpoints"],
          "state says the story is not loaded and lists the pending breakpoints: " + waiting.dump());

    Game game({}, false);
    debugger.Attach(&game.session);
    game.Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    auto events = Events(debugger);
    Check(events.size() == 2 && events[0]["event"] == "breakpoints" &&
              events[0]["breakpoints"][0] == Json{{"id", 1}, {"verified", true}, {"file", "Story/main.pxstory"},
                                                  {"line", 19}, {"requestedLine", 18}} &&
              events[0]["breakpoints"][1]["verified"] == false && !events[0]["breakpoints"][1].contains("pending"),
          "loading the story binds them and says so: " + Json(events).dump());
    // An editor that connects now reads the same from state, bound or with why not.
    const Json late = debugger.Handle({{"command", "state"}});
    Check(late["breakpoints"] == events[0]["breakpoints"] && late["breakpoints"][1].contains("message"),
          "state lists each breakpoint as bound: " + late.dump());
    // Loading runs the story to its first line, where it stops.
    const Json* stop = Stopped(events);
    Check(stop && (*stop)["reason"] == "breakpoint" && (*stop)["breakpoint"] == 1 && (*stop)["frames"][0]["line"] == 19 &&
              (*stop)["frames"][0]["name"] == "start",
          "a breakpoint on the first line stops there: " + Json(events).dump());
    Check(game.session.Dialogue().State().fullText.empty(), "before the first line shows");
    Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "it goes on");
    game.Settle(&debugger);
    Check(game.session.Dialogue().State().fullText == "旁白開始。", "and the first line shows");

    // A development Player's reload: a new game, the same debugger. Nothing
    // is sent again, and the breakpoint stops the new game on its first line.
    debugger.Attach(nullptr);
    Game reloaded({}, false);
    debugger.Attach(&reloaded.session);
    reloaded.Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    events = Events(debugger);
    Check(events.size() == 1, "bound the same as before, so no breakpoints event: " + Json(events).dump());
    stop = Stopped(events);
    Check(stop && (*stop)["breakpoint"] == 1 && (*stop)["frames"][0]["line"] == 19,
          "the reloaded game stops on its first line: " + Json(events).dump());

    // A preview's apply: a new program in the same session.
    Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "the reloaded game goes on");
    reloaded.Settle(&debugger);
    (void)Events(debugger);
    reloaded.Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    events = Events(debugger);
    stop = Stopped(events);
    Check(stop && (*stop)["breakpoint"] == 1 && (*stop)["frames"][0]["line"] == 19,
          "a new program in the same session stops on its first line: " + Json(events).dump());
}

// The Story as a project build compiles it: every label renamed
// (pxscene.label.<hash>, the authored spelling kept as its text), and the
// scene's start a label of its own (pxscene.entry.<hash>).
std::pair<std::string, std::string> ProjectBuild(const bool withStartLabel) {
    Json ir = Json::parse(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    Json map = Json::parse(ReadFile(PRISMATIX_STORY_DEBUG_MAP_PATH));
    std::string startOperation;
    Json operations = Json::array();
    operations.push_back({{"operationId", "op-scene-entry"},
                          {"sourceId", "story-scene-entry"},
                          {"sourceLine", 18},
                          {"kind", "label"},
                          {"text", "*pxscene.entry.0123456789abcdef"},
                          {"arguments", {{"target", "pxscene.entry.0123456789abcdef"}}}});
    for (auto operation : ir["operations"]) {
        auto& arguments = operation["arguments"];
        if (operation["kind"] == "label" && arguments["target"] == "start") {
            startOperation = operation["operationId"].get<std::string>();
            if (!withStartLabel) continue;
            arguments["target"] = "pxscene.label.1111111111111111";
        }
        if (arguments.value("target", std::string{}) == "價格") arguments["target"] = "pxscene.label.2222222222222222";
        operations.push_back(std::move(operation));
    }
    ir["operations"] = std::move(operations);
    Json mappings = Json::array();
    for (auto mapping : map["mappings"]) {
        if (mapping["operationId"] == startOperation) {
            Json entry = mapping;
            entry["operationId"] = "op-scene-entry";
            entry["sourceId"] = "story-scene-entry";
            mappings.push_back(std::move(entry));
            if (!withStartLabel) continue;
        }
        mappings.push_back(std::move(mapping));
    }
    map["mappings"] = std::move(mappings);
    return {ir.dump(), map.dump()};
}

// A story opened at a line (replayed there without the debugger, as the
// development Player's --at does): a breakpoint on that line stops it there,
// and it stays stopped until the editor goes on.
void OpenedAtABreakpoint() {
    Game game;
    game.Settle();
    Check(game.session.VM().State() == px::vn::VMState::WaitingClick, "the story shows its first line");
    px::debug::StoryDebugger debugger(game.session);
    (void)debugger.Handle({{"command", "setBreakpoints"}, {"breakpoints", {{{"file", "Story/main.pxstory"}, {"line", 19}}}}});
    Check(debugger.StopAtOpenedLine(), "the breakpoint on the line opened at stops it");
    game.Settle(&debugger);
    Check(debugger.Paused(), "it stays stopped while frames run");
    const auto events = Events(debugger);
    const Json* stop = Stopped(events);
    Check(stop && (*stop)["frames"][0]["line"] == 19, "stopped on that line: " + Json(events).dump());
    Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "it goes on");
    game.Settle(&debugger);
    Check(game.session.VM().State() == px::vn::VMState::WaitingClick, "waiting on the line again");
}

// A debugger outlives the sessions it debugs (a development Player's reload
// makes a new one, the Preview Host replaces one per project). Destroying the
// session first, on purpose and on the heap so a sanitizer sees any touch of
// it afterwards: the debugger lets go, keeps its breakpoints pending, binds
// them to the next session, and its own end touches nothing that is gone.
void SessionGoneFirst() {
    px::debug::StoryDebugger debugger;
    (void)debugger.Handle({{"command", "setBreakpoints"}, {"breakpoints", {{{"file", "Story/main.pxstory"}, {"line", 19}}}}});
    auto first = std::make_unique<Game>(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH), false);
    debugger.Attach(&first->session);
    first->Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    Check(debugger.Paused(), "it stops on the first line");
    first.reset();
    Check(!debugger.Attached(), "the session's end detaches the debugger");
    const Json state = debugger.Handle({{"command", "state"}});
    Check(state["vmState"] == "notLoaded" && state["breakpoints"].size() == 1 &&
              state["breakpoints"][0].value("pending", false) && state["breakpoints"][0]["line"] == 19 &&
              state["breakpoints"][0].contains("message"),
          "and it waits for the next story: " + state.dump());
    Check(debugger.Handle({{"command", "continue"}})["error"]["code"] == "PXDEBUG1103", "nothing to continue");
    (void)debugger.TakeEvents();
    auto second = std::make_unique<Game>(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH), false);
    debugger.Attach(&second->session);
    second->Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    Check(debugger.Paused(), "the breakpoint stops the next session's story");
    // A paused story whose session ends under the debugger, then the debugger.
    second.reset();
    Check(!debugger.Attached(), "detached again");
    {
        auto third = std::make_unique<Game>(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH), false);
        auto scoped = std::make_unique<px::debug::StoryDebugger>(third->session);
        third.reset();
        Check(!scoped->Attached(), "a debugger made for a session lets go when it ends");
    }
}

void AuthorLabels() {
    for (const bool withStartLabel : {true, false}) {
        const auto [ir, map] = ProjectBuild(withStartLabel);
        Game game(ir, false);
        px::debug::StoryDebugger debugger(game.session);
        game.Load(ir, map);
        game.Settle(&debugger);
        (void)debugger.Handle({{"command", "setBreakpoints"},
                               {"breakpoints",
                                {{{"file", "Story/main.pxstory"}, {"line", 27}},
                                 {{"file", "Story/main.pxstory"}, {"line", 23}}}}});
        const std::string scene = withStartLabel ? "start" : "main";
        for (int click = 0; click < 4 && !debugger.Paused(); ++click) game.Click(&debugger);
        auto events = Events(debugger);
        const Json* stop = Stopped(events);
        Check(stop && (*stop)["frames"].size() == 2 && (*stop)["frames"][0]["kind"] == "subroutine" &&
                  (*stop)["frames"][0]["name"] == "價格" && (*stop)["frames"][0]["line"] == 27 &&
                  (*stop)["frames"][1]["name"] == scene && (*stop)["frames"][1]["file"] == "Story/main.pxstory",
              "the subroutine frame is the author's label, not the build's: " + Json(events).dump());
        Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "out of the subroutine");
        for (int click = 0; click < 4 && !debugger.Paused(); ++click) game.Click(&debugger);
        events = Events(debugger);
        stop = Stopped(events);
        Check(stop && (*stop)["frames"][0]["kind"] == "scene" && (*stop)["frames"][0]["name"] == scene &&
                  (*stop)["frames"][0]["line"] == 23,
              "the scene frame is named " + scene + ": " + Json(events).dump());
    }
}

}  // namespace

// Opened at a line that does not wait ([local] here; [bg], [show] and [set]
// alike), as the development Player's --at replays it: the replay runs that
// line and stands paused before the next one. A breakpoint on the opened line
// still stops the story, on that line; going on stops on the next line when
// stepping, and runs it when continuing.
void OpenedAtALineThatDoesNotWait() {
    Game game({}, false);
    game.Load(ReadFile(PRISMATIX_STORY_DEBUG_IR_PATH));
    auto& vm = game.session.VM();
    const auto& code = vm.CurrentProgram().code;
    const auto lineOf = [&](const px::vn::Command& command) {
        const auto* mapping = game.session.SourceMapping(command.operationId);
        return mapping ? static_cast<int>(mapping->startLine) : 0;
    };
    int target = -1;
    for (std::size_t index = 0; index < code.size() && target < 0; ++index)
        if (code[index].type != "label" && lineOf(code[index]) == 27) target = static_cast<int>(index);
    Check(target >= 0, "line 27 ([local]) has an operation");
    px::debug::StoryDebugger debugger;
    (void)debugger.Handle({{"command", "setBreakpoints"}, {"breakpoints", {{{"file", "Story/main.pxstory"}, {"line", 27}}}}});
    (void)vm.RestartAt(0, /*run=*/false);
    Check(vm.ReplayCompiledProgramAt(target) == px::vn::ProgramSeekStatus::Applied, "the replay reaches line 27");
    Check(vm.State() == px::vn::VMState::Paused && vm.ProgramCounter() != target,
          "the replay ran line 27 and stands before the next operation");
    debugger.Attach(&game.session);
    (void)debugger.TakeEvents();
    Check(debugger.StopAtOpenedLine(target), "the breakpoint on the line opened at stops it");
    game.Settle(&debugger);
    Check(debugger.Paused(), "it stays stopped while frames run");
    auto events = Events(debugger);
    const Json* stop = Stopped(events);
    Check(stop && (*stop)["reason"] == "breakpoint" && (*stop)["frames"][0]["line"] == 27 &&
              (*stop)["frames"][0]["kind"] == "subroutine",
          "stopped on line 27 in the subroutine: " + Json(events).dump());
    // next: the line after it, before it runs (the say on line 28 is not shown yet).
    Check(debugger.Handle({{"command", "next"}})["ok"] == true, "next");
    game.Settle(&debugger);
    events = Events(debugger);
    stop = Stopped(events);
    Check(stop && (*stop)["frames"][0]["line"] == 28, "next stops on line 28: " + Json(events).dump());
    Check(game.session.Dialogue().State().fullText != "算一下。", "before line 28 shows");
    Check(debugger.Handle({{"command", "continue"}})["ok"] == true, "it goes on");
    game.Settle(&debugger);
    Check(vm.State() == px::vn::VMState::WaitingClick && game.session.Dialogue().State().fullText == "算一下。",
          "line 28 shows: " + game.session.Dialogue().State().fullText);
}

int main() {
    Contract();
    SaveInsideCommand();
    SameStoryWithDebugger();
    PendingBreakpoints();
    AuthorLabels();
    OpenedAtABreakpoint();
    OpenedAtALineThatDoesNotWait();
    SessionGoneFirst();
    if (failures == 0) std::cout << "Story debugger contract passed\n";
    return failures == 0 ? 0 : 1;
}
