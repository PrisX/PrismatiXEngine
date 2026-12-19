// The Story language as the 2026-12 language review settled it, on the
// Player side: subroutine frames, choice assignments, timed choices through
// a real load, rollback over [nw], language switches, Play from a line,
// list display and the SDK's own golden IR run end to end.
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/RollbackHistory.h"
#include "Engine/Progression/SaveResume.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/StoryRelocalize.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

px::sdk::RuntimeIrOperation Operation(
    std::string id, std::string kind,
    std::unordered_map<std::string, std::string> arguments = {}) {
    return {id, id, 1, std::move(kind), {}, std::move(arguments)};
}

px::vn::Program Compile(std::vector<px::sdk::RuntimeIrOperation> operations) {
    px::sdk::RuntimeIrDocument document;
    document.documentId = "story-syntax";
    document.committedRevision = 1;
    document.operations = std::move(operations);
    px::vn::Program program = px::CompileRuntimeIr(document);
    for (const auto& error : program.errors) std::cerr << error << '\n';
    assert(program.errors.empty());
    return program;
}

// Encoded expressions, as the SDK writes them.
// The Player's rollback checkpoint of a session state (PlayerApp::MakeSnapshot)
// and the state a rollback restores from it (PlayerApp::ApplyRollback).
px::progress::SaveSnapshot Checkpoint(const px::RuntimeSession::GameState& state) {
    px::progress::SaveSnapshot snapshot;
    snapshot.vm = state.vm;
    snapshot.dialogue = state.dialogue;
    snapshot.typedVariables = state.typedVariables;
    snapshot.stage = state.stage;
    snapshot.audio = state.audio;
    snapshot.routes = state.routes;
    snapshot.timelines = state.timelines;
    snapshot.animationClips = state.animationClips;
    snapshot.ui = state.ui;
    snapshot.runtimeProgram = state.runtimeProgram;
    return snapshot;
}

// The state step `index` of the ring restores, with the backlog up to its line.
px::RuntimeSession::GameState Restored(const px::progress::RollbackHistory& ring, const std::size_t index,
                                       const std::vector<px::vn::BacklogEntry>& backlog) {
    const auto snapshot = ring.Snapshot(index);
    assert(snapshot);
    px::RuntimeSession::GameState state;
    state.vm = snapshot->vm;
    state.dialogue = snapshot->dialogue;
    state.typedVariables = snapshot->typedVariables;
    state.stage = snapshot->stage;
    state.audio = snapshot->audio;
    state.routes = snapshot->routes;
    state.timelines = snapshot->timelines;
    state.animationClips = snapshot->animationClips;
    state.ui = snapshot->ui;
    state.runtimeProgram = snapshot->runtimeProgram;
    for (const auto& entry : backlog)
        if (entry.sequence <= ring[index].backlogSequence) state.backlog.push_back(entry);
    return state;
}

std::string Var(const std::string& name) { return R"({"kind":"variable","name":")" + name + R"("})"; }
std::string Lit(const long long value) { return R"({"kind":"literal","value":)" + std::to_string(value) + "}"; }
std::string Bin(const std::string& op, const std::string& left, const std::string& right) {
    return R"({"kind":"binary","op":")" + op + R"(","left":)" + left + R"(,"right":)" + right + "}";
}
std::string Fn(const std::string& name, const std::string& arguments) {
    return R"({"kind":"call","name":")" + name + R"(","arguments":[)" + arguments + "]}";
}

px::sdk::RuntimeIrOperation Assign(std::string id, std::string name, std::string expression,
                                   std::string scope, std::string type = {}) {
    std::unordered_map<std::string, std::string> arguments{{"name", std::move(name)},
        {"expression", std::move(expression)}, {"scope", std::move(scope)}};
    if (!type.empty()) arguments["type"] = std::move(type);
    return Operation(std::move(id), "setVariable", std::move(arguments));
}

// The SDK's lowering of [for item in list] ... [endfor]: a hidden counter
// and the loop variable in `scope` ("local" inside a subroutine).
std::vector<px::sdk::RuntimeIrOperation> ForLoop(const std::string& id, const std::string& item,
                                                 const std::string& list, const std::string& scope,
                                                 std::vector<px::sdk::RuntimeIrOperation> body) {
    const std::string counter = "pxfor." + id;
    const std::string top = "pxloop." + id + ".top";
    std::vector<px::sdk::RuntimeIrOperation> operations{
        Operation(id + "/for", "setVariable", {{"name", counter}, {"value", "0"}, {"scope", scope}, {"type", "integer"}}),
        Operation(id + "/top", "label", {{"target", top}}),
        Operation(id, "condition", {{"expression", Bin("less", Var(counter), Fn("count", Var(list)))}}),
        Assign(id + "/next", counter, Bin("add", Var(counter), Lit(1)), scope, "integer"),
        Assign(id + "/item", item, Fn("item", Var(list) + "," + Var(counter)), scope),
    };
    for (auto& operation : body) operations.push_back(std::move(operation));
    operations.push_back(Operation(id + "/back", "jump", {{"target", top}}));
    operations.push_back(Operation(id + "/endfor", "endCondition"));
    operations.push_back(Operation(id + "/end", "label", {{"target", "pxloop." + id + ".end"}}));
    return operations;
}

// A Runtime IR fixture the authoring SDK wrote, linked as the Player links it.
std::shared_ptr<const px::vn::Program> LoadIrFixture(const char* fixturePath) {
    std::ifstream file(fixturePath, std::ios::binary);
    assert(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    const auto parsed = px::sdk::ParseRuntimeIr(text.str());
    for (const auto& diagnostic : parsed.diagnostics) std::cerr << diagnostic.code << ' ' << diagnostic.message << '\n';
    assert(parsed.Valid());
    px::vn::Program compiled = px::CompileRuntimeIr(parsed.document);
    for (const auto& error : compiled.errors) std::cerr << error << '\n';
    assert(compiled.errors.empty());
    return std::make_shared<const px::vn::Program>(std::move(compiled));
}

// The code index of the first command shown with `text`.
int IndexOfText(const px::vn::Program& program, const std::string& text) {
    for (std::size_t index = 0; index < program.code.size(); ++index)
        for (const auto& argument : program.code[index].args)
            if ((argument.key == "value" || argument.key == "text") && argument.value == text)
                return static_cast<int>(index);
    return -1;
}

std::vector<px::sdk::RuntimeIrOperation> Join(std::vector<std::vector<px::sdk::RuntimeIrOperation>> parts) {
    std::vector<px::sdk::RuntimeIrOperation> all;
    for (auto& part : parts)
        for (auto& operation : part) all.push_back(std::move(operation));
    return all;
}

}  // namespace

int main() {
    px::io::VFS vfs;
    px::audio::AudioEngine audio(vfs);
    px::graphics::AssetCache assets(nullptr, vfs);
    px::graphics::Renderer2D renderer(nullptr, assets);
    px::vn::Stage stage(renderer, assets);
    px::vn::Dialogue dialogue;
    px::vn::VariableStore variables;
    px::vn::Backlog backlog;
    px::vn::VM vm(vfs, audio, stage, dialogue, variables, backlog);
    constexpr const char* path = "memory://story-language.pxir";

    // ---- Review wave 3 (Player side) ----
    const auto line = [](std::string id, std::string text, const bool extend = false) {
        std::unordered_map<std::string, std::string> arguments{{"text", std::move(text)}};
        if (extend) arguments["extend"] = "true";
        return Operation(std::move(id), "narration", std::move(arguments));
    };
    const auto indexOf = [](const px::vn::Program& program, const std::string& sourceId) {
        return static_cast<int>(std::ranges::find_if(program.code, [&](const auto& command) {
            return command.sourceId == sourceId;
        }) - program.code.begin());
    };
    // The lines a story shows, clicking on (text speed 0).
    const auto readOn = [&](px::vn::VM& machine, px::vn::Dialogue& shown, int limit = 64) {
        std::vector<std::string> lines;
        while (machine.State() == px::vn::VMState::WaitingClick && limit-- > 0) {
            lines.push_back(shown.State().fullText);
            machine.OnAdvance();
        }
        return lines;
    };
    const auto snapshotOf = [&](const px::vn::VMRuntimeState& state) {
        px::progress::SaveSnapshot save;
        save.gameId = "wave3";
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "v1";
        save.anchor = {vm.CurrentDocumentId(), vm.CurrentSourceId(), vm.CurrentOperationId()};
        save.scriptPath = path;
        save.vm = state;
        save.pc = state.pc;
        for (const auto& [name, entry] : variables.Values())
            if (entry.scope == px::vn::VariableScope::Session) save.typedVariables.emplace(name, entry.value.Clone());
        const auto parsed = px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(save));
        assert(parsed);
        return *parsed;
    };
    vm.SetDefaultTextSpeed(0);

    // Finding 1: a [set] in an option's body on a subroutine's parameter
    // (scope local) lands in the call's frame; so does [call ... -> r] into
    // a local of the calling subroutine.
    {
        const auto program = Compile({
            Operation("go", "callFragment", {{"target", "shop"}, {"result", "cost"}, {"resultType", "integer"},
                {"resultScope", "session"}}),
            line("paid", "cost {cost}, qty {qty}"),
            Operation("end", "endStory"),
            Operation("shop", "label", {{"target", "shop"}, {"params", R"([{"name":"qty","value":"1","type":"integer"}])"}}),
            Operation("two", "choiceOption", {{"text", "Buy two"}, {"target", "pxchoice.two.body"}}),
            Operation("one", "choiceOption", {{"text", "Buy one ({qty})"}}),
            Operation("two/choice-skip", "jump", {{"target", "pxchoice.two.end"}}),
            Operation("two/choice-body", "label", {{"target", "pxchoice.two.body"}}),
            Operation("two-set", "setVariable", {{"name", "qty"}, {"value", "2"}, {"scope", "local"}, {"type", "integer"}}),
            Operation("two/choice-body-end", "jump", {{"target", "pxchoice.two.end"}}),
            Operation("two/choice-end", "label", {{"target", "pxchoice.two.end"}}),
            Operation("inner", "callFragment", {{"target", "double"}, {"args", R"({"n":)" + Var("qty") + "}"},
                {"result", "qty"}, {"resultType", "integer"}, {"resultScope", "local"}}),
            Operation("back", "return", {{"expression", Bin("multiply", Var("qty"), Lit(10))}}),
            Operation("double", "label", {{"target", "double"}, {"params", R"([{"name":"n","value":"0","type":"integer"}])"}}),
            Operation("twice", "return", {{"expression", Bin("multiply", Var("n"), Lit(2))}}),
        });
        variables.Reset(false);
        variables.SetValue("cost", px::vn::Value(std::int64_t{0}));
        assert(vm.LoadCompiledProgram(program, path) && vm.State() == px::vn::VMState::WaitingChoice);
        assert(vm.Choices()[1].text == "Buy one (1)");
        vm.SelectChoice(0);
        // qty 2 in the frame, doubled by the inner call into the same local: 40.
        assert(dialogue.State().fullText == "cost 40, qty {qty}");
        assert(!variables.GetValue("qty"));
    }

    // L5 / finding 13: every [call] starts a fresh frame; a plain [call]
    // neither sees nor changes the caller's locals; a missing target pops
    // the frame it pushed.
    {
        auto program = Compile({
            Operation("go", "callFragment", {{"target", "outer"}}),
            Operation("end", "endStory"),
            Operation("outer", "label", {{"target", "outer"}}),
            Operation("secret", "setVariable", {{"name", "secret"}, {"value", "1"}, {"scope", "local"}, {"type", "integer"}}),
            Operation("peek-call", "callFragment", {{"target", "peek"}}),
            line("outer-line", "outer {secret}"),
            Operation("lost", "callFragment", {{"target", "outer"}}),
            line("after-lost", "still {secret}"),
            Operation("outer-back", "return"),
            Operation("peek", "label", {{"target", "peek"}}),
            line("peek-line", "peek {secret}"),
            Operation("own", "setVariable", {{"name", "secret"}, {"value", "9"}, {"scope", "local"}, {"type", "integer"}}),
            Operation("peek-back", "return"),
        });
        // A cross-script target that has gone missing.
        const auto lost = static_cast<std::size_t>(indexOf(program, "lost"));
        for (auto& argument : program.code[lost].args)
            if (argument.key == "target") argument.value = "Content/Scenario/missing.pxscenario#gone";
        program.branch[lost] = -1;
        variables.Reset(false);
        assert(vm.LoadCompiledProgram(program, path));
        assert(dialogue.State().fullText == "peek {secret}" && vm.CaptureState().callStack.size() == 2);
        vm.OnAdvance();
        assert(dialogue.State().fullText == "outer 1");
        vm.OnAdvance();
        // The [call] to a label that does not exist went on, its frame gone.
        assert(dialogue.State().fullText == "still 1" && vm.CaptureState().callStack.size() == 1 &&
               variables.LocalFrames().size() == 1);
        // [local] outside any call is a session variable (saved).
        px::vn::VariableStore top;
        top.SetValue("x", px::vn::Value(std::int64_t{1}), px::vn::VariableScope::Local);
        assert(top.Values().at("x").scope == px::vn::VariableScope::Session);
    }

    // L5: a recursive subroutine with a [for] (its counter and item local)
    // visits every item at every depth; a save and a rollback inside the
    // recursion resume exactly.
    {
        // *walk d=0 / [for k in kids] / [if d < 1] [call walk d=d+1] [endif] / {d}:{k} / [endfor] / [return]
        const auto program = Compile(Join({
            {Operation("go", "callFragment", {{"target", "walk"}, {"args", R"({"d":)" + Lit(0) + "}"}}),
             line("done", "done"),
             Operation("end", "endStory"),
             Operation("walk", "label", {{"target", "walk"}, {"params", R"([{"name":"d","value":"0","type":"integer"}])"}})},
            ForLoop("w1", "k", "kids", "local", {
                Operation("w1/if", "condition", {{"expression", Bin("less", Var("d"), Lit(1))}}),
                Operation("w1/call", "callFragment", {{"target", "walk"}, {"args", R"({"d":)" + Bin("add", Var("d"), Lit(1)) + "}"}}),
                Operation("w1/endif", "endCondition"),
                line("w1/line", "{d}:{k}"),
            }),
            {Operation("walk-back", "return")},
        }));
        const auto start = [&] {
            variables.Reset(false);
            variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
            assert(vm.LoadCompiledProgram(program, path));
        };
        const std::vector<std::string> expected{"1:a", "1:b", "0:a", "1:a", "1:b", "0:b", "done"};
        start();
        assert(readOn(vm, dialogue) == expected);
        assert(!variables.GetValue("k") && !variables.GetValue("pxfor.w1"));
        // A save at the third line ("0:a", one call deep), through the save
        // file, and a checkpoint at the fifth ("1:b", two calls deep).
        start();
        vm.OnAdvance();
        vm.OnAdvance();
        assert(dialogue.State().fullText == "0:a");
        const auto saved = snapshotOf(vm.CaptureState());
        assert(saved.vm.callStack.size() == 1 && saved.vm.callStack[0].locals.at("k") == px::Variant(std::string("a")));
        vm.OnAdvance();
        vm.OnAdvance();
        assert(dialogue.State().fullText == "1:b" && vm.CaptureState().callStack.size() == 2);
        const auto checkpoint = vm.CaptureState();
        const std::vector<std::string> afterCheckpoint{"1:b", "0:b", "done"};
        assert(readOn(vm, dialogue) == afterCheckpoint);
        assert(vm.RestoreCompiledState(checkpoint, program, 0));
        dialogue.SetText("", "1:b", 0, {}, {});
        assert(readOn(vm, dialogue) == afterCheckpoint);
        auto loaded = saved;
        assert(px::progress::PlaceSaveInProgram(program, loaded).kind == px::progress::SaveResumeKind::Exact);
        assert(vm.RestoreCompiledState(loaded.vm, program, 0));
        dialogue.SetText("", "0:a", 0, {}, {});
        assert((readOn(vm, dialogue) == std::vector<std::string>{"0:a", "1:a", "1:b", "0:b", "done"}));
    }

    // Finding 2: a save at a timed choice whose default=<n> names an option
    // without a target, loaded the way the Player loads it (save file,
    // PlaceSaveInProgram, RuntimeSession restore): the countdown goes on and
    // takes option n.
    {
        const auto program = std::make_shared<const px::vn::Program>(Compile({
            Operation("mood", "setVariable", {{"name", "mood"}, {"value", "0"}, {"scope", "session"}, {"type", "integer"}}),
            Operation("smile", "choiceOption", {{"text", "Smile"}, {"timeout", "5s"}, {"timeoutOption", "2"},
                {"target", "pxchoice.smile.body"}}),
            Operation("quiet", "choiceOption", {{"text", "Stay quiet"}, {"target", "pxchoice.quiet.body"}}),
            Operation("smile/choice-skip", "jump", {{"target", "pxchoice.smile.end"}}),
            Operation("smile/choice-body", "label", {{"target", "pxchoice.smile.body"}}),
            Operation("smile-set", "setVariable", {{"name", "mood"}, {"value", "1"}, {"scope", "session"}, {"type", "integer"}}),
            Operation("smile/choice-body-end", "jump", {{"target", "pxchoice.smile.end"}}),
            Operation("quiet/choice-body", "label", {{"target", "pxchoice.quiet.body"}}),
            Operation("quiet-set", "setVariable", {{"name", "mood"}, {"add", "-1"}, {"scope", "session"}}),
            Operation("quiet/choice-body-end", "jump", {{"target", "pxchoice.quiet.end"}}),
            Operation("smile/choice-end", "label", {{"target", "pxchoice.smile.end"}}),
            Operation("quiet/choice-end", "label", {{"target", "pxchoice.quiet.end"}}),
            line("after", "After {mood}"),
        }));
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        assert(session.StartPreparedRuntimeIr(program, path));
        assert(session.VM().State() == px::vn::VMState::WaitingChoice && session.VM().ChoiceTimer());
        for (int frame = 0; frame < 4; ++frame) session.Update(0, 0.25f);
        assert(session.VM().ChoiceTimer()->remainingMs == 4000);
        auto captured = session.CaptureState();
        px::progress::SaveSnapshot save;
        save.gameId = "wave3";
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "v1";
        save.anchor = {session.VM().CurrentDocumentId(), session.VM().CurrentSourceId(), session.VM().CurrentOperationId()};
        save.scriptPath = path;
        save.vm = captured.vm;
        save.pc = captured.vm.pc;
        save.typedVariables = captured.typedVariables;
        save.dialogue = captured.dialogue;
        auto loaded = *px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(save));
        px::RuntimeSession other({vfs, audio, renderer, assets});
        other.VM().SetDefaultTextSpeed(0);
        assert(px::progress::PlaceSaveInProgram(*program, loaded).kind == px::progress::SaveResumeKind::Exact);
        px::RuntimeSession::GameState state;
        state.vm = loaded.vm;
        state.typedVariables = loaded.typedVariables;
        state.dialogue = loaded.dialogue;
        state.runtimeProgram = program;
        assert(other.RestoreState(state, 0));
        assert(other.VM().State() == px::vn::VMState::WaitingChoice && other.VM().ChoiceTimer() &&
               other.VM().ChoiceTimer()->option && other.VM().ChoiceTimer()->remainingMs == 4000);
        for (int frame = 0; frame < 40 && other.VM().State() == px::vn::VMState::WaitingChoice; ++frame)
            other.Update(0, 0.25f);
        assert(other.Dialogue().State().fullText == "After -1");
    }

    // L9: a save at a choice reads each option again from the current Story
    // by its stable ID: text, condition, target and [set] lines; an option
    // added before the saved first one is offered too.
    {
        const auto version = [&](const bool updated) {
            std::vector<px::sdk::RuntimeIrOperation> operations{
                Operation("gold", "setVariable", {{"name", "gold"}, {"value", "5"}, {"scope", "session"}, {"type", "integer"}})};
            if (updated) operations.push_back(Operation("new", "choiceOption", {{"text", "New"}, {"target", "a"}}));
            operations.push_back(Operation("a-option", "choiceOption", {{"text", updated ? "Leave [if=0]now[/if]" : "Go"},
                {"target", "a"}, {"conditions", "[" + Bin("greater", Var("gold"), Lit(3)) + "]"}}));
            operations.push_back(Operation("b-option", "choiceOption", {{"text", "Pay {=0}"}, {"target", "a"},
                {"interpolations", "[" + Bin("multiply", Var("gold"), Lit(2)) + "]"},
                {"condition", Bin(updated ? "greater" : "less", Var("gold"), Lit(3))}}));
            operations.push_back(Operation("a", "label", {{"target", "a"}}));
            operations.push_back(line("a-line", "chosen"));
            return std::make_shared<const px::vn::Program>(Compile(std::move(operations)));
        };
        px::RuntimeSession session({vfs, audio, renderer, assets});
        assert(session.StartPreparedRuntimeIr(version(false), path));
        assert(session.VM().Choices().size() == 1 && session.VM().Choices()[0].text == "Go");
        px::progress::SaveSnapshot save;
        save.anchor = {session.VM().CurrentDocumentId(), session.VM().CurrentSourceId(), session.VM().CurrentOperationId()};
        auto captured = session.CaptureState();
        save.vm = captured.vm;
        save.typedVariables = captured.typedVariables;
        const auto updated = version(true);
        assert(px::progress::PlaceSaveInProgram(*updated, save).kind == px::progress::SaveResumeKind::Exact);
        px::RuntimeSession::GameState state;
        state.vm = save.vm;
        state.typedVariables = save.typedVariables;
        state.runtimeProgram = updated;
        assert(session.RestoreState(state, 0));
        const auto& offered = session.VM().Choices();
        assert(offered.size() == 3 && offered[0].text == "New" && offered[1].text == "Leave now" &&
               offered[2].text == "Pay 10" && offered[2].operationId == "b-option");
    }

    // Finding 3 / L10: X[nw] and the [extend] line it flows into are one
    // rollback step, at normal text speed, through the Player's rollback
    // ring and session restore: rolling back from Y lands before X. A [w]
    // line rolls back to itself, held at its wait.
    {
        const auto program = std::make_shared<const px::vn::Program>(Compile({
            line("w", "Before."),
            line("x", "X goes[nw]"),
            line("y", " on.", true),
            line("z", "A[w]B"),
            line("after", "After."),
        }));
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(28);
        px::progress::RollbackHistory ring;
        std::uint64_t seen = 0;
        std::uint64_t now = 1000;
        // What PlayerFrame does after each frame.
        const auto record = [&] {
            const auto added = session.Backlog().EntriesAfter(seen);
            if (added.empty()) return;
            const auto checkpoint = Checkpoint(session.CaptureState(0, false));
            const bool flowsOn = checkpoint.dialogue.state.advanceAtEnd;
            const bool recorded = ring.Record(checkpoint, added.front().sequence, added.back().sequence, flowsOn,
                                              !added.front().isChoice);
            assert(recorded);
            (void)recorded;
            seen = session.Backlog().LastSequence();
        };
        const auto frames = [&](const int count) {
            for (int frame = 0; frame < count; ++frame) {
                now += 16;
                session.Update(now, 0.016f);
                record();
            }
        };
        // What PlayerApp::RollbackOneLine does.
        const auto rollback = [&] {
            const auto target = ring.StepBackTarget();
            assert(target);
            const auto state = Restored(ring, *target, session.Backlog().Entries());
            assert(session.RestoreState(state, now));
            ring.StepBack();
            seen = session.Backlog().LastSequence();
        };
        assert(session.StartPreparedRuntimeIr(program, path));
        record();
        frames(60);
        assert(session.Dialogue().State().fullText == "Before." && session.Dialogue().Finished());
        session.Advance();
        record();
        frames(120);  // X types, goes on by itself into Y, Y types
        assert(session.Dialogue().State().fullText == "X goes on." && session.Dialogue().Finished());
        assert(ring.size() == 2);
        rollback();
        frames(240);
        assert(session.Dialogue().State().fullText == "Before." && session.Dialogue().Finished() &&
               session.VM().State() == px::vn::VMState::WaitingClick);
        // On again to the [w] line, then the next; back lands at the [w]
        // line, which rests at its wait.
        session.Advance();
        record();
        frames(120);
        session.Advance();
        record();
        frames(60);
        assert(session.Dialogue().State().fullText == "AB" && session.Dialogue().Held());
        session.Advance();
        frames(60);
        session.Advance();
        record();
        frames(60);
        assert(session.Dialogue().State().fullText == "After.");
        rollback();
        frames(120);
        assert(session.Dialogue().State().fullText == "AB" && session.Dialogue().Held() &&
               session.Dialogue().State().displayText == "A");
        // Back again from the [w] line: before X, not X.
        rollback();
        frames(240);
        assert(session.Dialogue().State().fullText == "X goes on." && session.Dialogue().Finished());
        rollback();
        frames(240);
        assert(session.Dialogue().State().fullText == "Before.");
        // A backlog jump to X's entry finds the step X is part of.
        const auto ringOf = [](std::uint64_t first, std::uint64_t last, bool flows) {
            px::progress::RollbackHistory history;
            const px::progress::SaveSnapshot blank;
            const bool recorded = history.Record(blank, 1, 1, false, true) &&
                                  history.Record(blank, first, first, flows, true) &&
                                  history.Record(blank, last, last, false, true);
            assert(recorded);
            (void)recorded;
            return history;
        };
        const auto grouped = ringOf(2, 3, true);
        assert(grouped.size() == 2 && grouped.Find(2) == std::optional<std::size_t>(1));
        assert(ringOf(2, 3, false).size() == 3);
    }

    // Finding 11: Play from a line past `X[w] more[nw]` / `[extend]Y`: the
    // message is whole, holds at no [w] and does not go on by itself.
    {
        const auto program = Compile({
            line("x", "X[w] more[nw]"),
            line("y", "Y", true),
            Operation("pause", "wait", {{"click", "true"}}),
            line("z", "Z"),
        });
        for (const int speed : {0, 28}) {
            vm.SetDefaultTextSpeed(speed);
            assert(vm.LoadCompiledProgramAt(program, path, indexOf(program, "pause")) ==
                   px::vn::ProgramSeekStatus::Applied);
            for (int frame = 0; frame < 60; ++frame) vm.Update(5000 + frame * 16, 0.016f);
            assert(dialogue.State().fullText == "X moreY" && dialogue.State().displayText == "X moreY" &&
                   !dialogue.Held() && !dialogue.State().advanceAtEnd);
            assert(vm.State() == px::vn::VMState::WaitingClick && vm.CurrentSourceId() == "pause");
        }
        vm.SetDefaultTextSpeed(0);
    }

    // Finding 15, 16, L12: [[if=0] is text; unknown names and {=N} without
    // an entry stay as written; a list joins by the language.
    {
        variables.Reset(false);
        assert(vm.LoadCompiledProgram(Compile({line("l", "Show [[if=0] literally {=3} {missing}.")}), path));
        assert(dialogue.State().fullText == "Show [[if=0] literally {=3} {missing}.");
        px::vn::VariableStore listed;
        listed.SetValue("L", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        listed.SetValue("ring", px::vn::Value(px::VariantArray{px::Variant(std::string("Lily’s ring")), px::Variant(std::string("5€"))}));
        listed.SetTextLocale("en-US");
        assert(listed.Substitute("{L}") == "a, b" && listed.Substitute("{ring}") == "Lily’s ring, 5€");
        listed.SetTextLocale("ja-JP");
        assert(listed.Substitute("{L}") == "a、b");
        listed.SetTextLocale("zh_TW");
        assert(listed.Substitute("{L}") == "a、b");
        listed.SetTextLocale("ko-KR");
        assert(listed.Substitute("{L}") == "a, b");
        // The adapter takes conditions and interpolations on options too,
        // and refuses malformed ones.
        px::sdk::RuntimeIrDocument bad;
        bad.documentId = "bad-interpolations";
        bad.operations = {Operation("x", "choiceOption", {{"text", "{=0}"}, {"interpolations", "{}"}})};
        assert(!px::CompileRuntimeIr(bad).errors.empty());
    }

    // Finding 9 / L11 / L12: a language switch rebuilds the line on screen
    // with its inline [if]s and {=N}, an [extend]ed message from all its
    // parts, the backlog per part, choices with their [if]s, and lists with
    // the new language's separator.
    {
        const std::string countL = "[" + Fn("count", Var("L")) + "]";
        const std::string isBig = "[" + Bin("greater", Var("gold"), Lit(3)) + "]";
        const auto program = [&](const bool japanese) {
            return std::make_shared<const px::vn::Program>(Compile({
                Operation("first", "narration", {{"text", japanese ? "あ[if=0]はい[else]いいえ[/if] {L}[nw]"
                                                                   : "A [if=0]yes[else]no[/if] {L}[nw]"},
                    {"conditions", isBig}}),
                Operation("second", "narration", {{"text", japanese ? "+{=0}件" : " +{=0}"}, {"extend", "true"},
                    {"interpolations", countL}}),
                Operation("pick", "choiceOption", {{"text", japanese ? "[if=0]買う[/if]" : "[if=0]Buy[/if]"},
                    {"conditions", isBig}, {"target", "end"}}),
                Operation("end", "label", {{"target", "end"}}),
            }));
        };
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        session.Variables().SetTextLocale("en-US");
        session.Variables().SetValue("gold", px::vn::Value(std::int64_t{5}));
        session.Variables().SetValue("L", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        assert(session.StartPreparedRuntimeIr(program(false), path, false));
        session.Update(100, 0.016f);
        assert(session.Dialogue().State().fullText == "A yes a, b +2");
        session.Advance();
        assert(session.VM().State() == px::vn::VMState::WaitingChoice && session.VM().Choices()[0].text == "Buy");
        // The message as it was before the choice, rebuilt in Japanese.
        auto state = session.CaptureState();
        state.vm.state = px::vn::VMState::WaitingClick;
        state.vm.choices.clear();
        state.vm.pc = indexOf(*state.runtimeProgram, "second") + 1;
        assert(px::RelocalizeRuntimeState(state, program(true), path, {}, session.Variables(), "ja-JP"));
        assert(state.dialogue.state.fullText == "あはい a、b+2件" && state.dialogue.state.finished &&
               !state.dialogue.state.advanceAtEnd);
        assert(state.backlog.size() == 2 && state.backlog[0].text == "あはい a、b" &&
               state.backlog[1].text == "+2件" && state.backlog[1].continues);
        // The choice itself, through the session's restore, in Japanese.
        auto atChoice = session.CaptureState();
        assert(px::RelocalizeRuntimeState(atChoice, program(true), path, {}, session.Variables(), "ja-JP"));
        assert(atChoice.vm.choices[0].text == "買う");
        session.Variables().SetTextLocale("ja-JP");
        assert(session.RestoreState(atChoice, 200));
        assert(session.VM().Choices()[0].text == "買う");
        // A translation goes through the same pipeline as the source text.
        px::vn::Command translated;
        translated.type = "say";
        translated.sourceId = "t";
        translated.args = {{"value", "x"}, {"textId", "t"}};
        assert(px::LocalizedCommandText(translated, "value", {{"t", "{gold}枚 {{"}}, session.Variables()) == "5枚 {");
    }

    // A caption already on screen follows a language switch, through the
    // session's restore and through a save made meanwhile.
    {
        const auto program = [&](const bool japanese) {
            return std::make_shared<const px::vn::Program>(Compile({
                Operation("cap", "timeline", {{"mode", "caption"}, {"text", japanese ? "三年前・{city}" : "Three years ago, {city}"},
                    {"style", "subtitle"}}),
                Operation("line", "narration", {{"text", japanese ? "雨。" : "Rain."}}),
            }));
        };
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        session.Variables().SetValue("city", px::vn::Value(std::string("Tokyo")));
        assert(session.StartPreparedRuntimeIr(program(false), path, false));
        session.Update(100, 0.016f);
        assert(session.Stage().Dressing().caption == "Three years ago, Tokyo");
        auto state = session.CaptureState();
        assert(state.stage.dressing.caption == "Three years ago, Tokyo" &&
               state.stage.dressing.captionOperationId == "cap");
        assert(px::RelocalizeRuntimeState(state, program(true), path, {}, session.Variables(), "ja-JP"));
        assert(state.stage.dressing.caption == "三年前・Tokyo");
        assert(session.RestoreState(state, 200));
        assert(session.Stage().Dressing().caption == "三年前・Tokyo");
        // A translation by text id wins, as for a line.
        auto translated = session.CaptureState();
        const auto* command = &translated.runtimeProgram->code[indexOf(*translated.runtimeProgram, "cap")];
        const std::string textId = command->Get("textId", command->sourceId);
        assert(px::RelocalizeRuntimeState(translated, program(false), path, {{textId, "Il y a trois ans"}},
                                          session.Variables(), "fr"));
        assert(translated.stage.dressing.caption == "Il y a trois ans");
        // The caption's [caption] is in the save, so a save loaded in another
        // language shows it in that language too.
        const auto read = px::progress::save_json::StageFromJson(px::progress::save_json::StageToJson(state.stage));
        assert(read.dressing.captionOperationId == "cap" && read.dressing.caption == "三年前・Tokyo");
    }

    // [notice]: filled in as a line is ({name}, its translation by text id)
    // and handed to the host; a seek past it does not show it.
    {
        const auto program = std::make_shared<const px::vn::Program>(Compile({
            Operation("note", "ui", {{"operation", "notice"}, {"text", "Got {item}"}, {"duration", "3s"}}),
            Operation("line", "narration", {{"text", "Rain."}}),
        }));
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        session.Variables().SetValue("item", px::vn::Value(std::string("the key")));
        std::vector<std::pair<std::string, std::string>> shown;
        session.SetExtensionCommandHandler([&](const px::vn::Command& command) {
            if (command.type != "notice") return false;
            shown.emplace_back(command.Get("text"), command.Get("duration"));
            return true;
        });
        assert(session.StartPreparedRuntimeIr(program, path, false));
        session.Update(100, 0.016f);
        assert(shown.size() == 1 && shown[0].first == "Got the key" && shown[0].second == "3000");
        assert(px::ui::GalgameUI::StoryNoticeSeconds(shown[0].second) == 3.0f &&
               px::ui::GalgameUI::StoryNoticeSeconds("") == 2.5f &&
               px::ui::GalgameUI::StoryNoticeSeconds("90000") == 60.0f &&
               px::ui::GalgameUI::StoryNoticeSeconds("x") == 2.5f);
        // Translated by its text id, as a line is.
        session.VM().SetTextFilter([](const std::string& id, const std::string& text) {
            return id == "note" ? std::string("{item}を手に入れた") : text;
        });
        assert(session.StartPreparedRuntimeIr(program, path, false));
        session.Update(100, 0.016f);
        assert(shown.size() == 2 && shown[1].first == "the keyを手に入れた");
        // A seek to the line after it runs it without showing it.
        session.VM().SetTextFilter({});
        const std::size_t before = shown.size();
        assert(session.VM().LoadCompiledProgramAt(*program, path, indexOf(*program, "line")) ==
               px::vn::ProgramSeekStatus::Applied);
        assert(shown.size() == before);
    }

    // A [for] over 10,000 items runs to the end without copying the list on
    // every pass (finding 12): the time is printed for the record.
    {
        px::VariantArray numbers;
        for (int index = 1; index <= 10'000; ++index) numbers.push_back(px::Variant(std::int64_t{index}));
        variables.Reset(false);
        variables.SetValue("numbers", px::vn::Value(std::move(numbers)));
        variables.SetValue("total", px::vn::Value(std::int64_t{0}));
        auto operations = ForLoop("big", "n", "numbers", "session",
            {Assign("big/add", "total", Bin("add", Var("total"), Var("n")), "session", "integer")});
        operations.push_back(Operation("big/done", "narration", {{"text", "total {total}"}}));
        const auto program = Compile(std::move(operations));
        vm.SetDefaultTextSpeed(0);
        const auto started = std::chrono::steady_clock::now();
        (void)vm.LoadCompiledProgram(program, path);
        int frames = 1;
        for (; vm.State() == px::vn::VMState::Running && frames < 1000; ++frames) vm.Update(0, 0.016f);
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started);
        assert(dialogue.State().fullText == "total 50005000");
        std::cout << "10,000-item [for]: " << elapsed.count() << " ms over " << frames << " frame(s)\n";
        vm.SetDefaultTextSpeed(28);
    }

    // Finding 1 (end to end): the authoring SDK's own output for every new
    // construct (Contracts/fixtures/story-language-golden.pxir, which a
    // TypeScript test keeps equal to what compileStory writes) loads through
    // CompileRuntimeIr and plays: names in NFKC, [w]/[nw]/[extend]/[wait],
    // literal brackets, inline [if], lists and tables with {…} values and a
    // [for], a subroutine with a choice [set] on its parameter, a recursive
    // subroutine with a [for], choice text with markup and values, and a
    // timed choice whose default names an option without a target, saved
    // and loaded through PlaceSaveInProgram.
    {
        std::ifstream file(PRISMATIX_STORY_LANGUAGE_GOLDEN_IR_PATH, std::ios::binary);
        assert(file.good());
        std::ostringstream text;
        text << file.rdbuf();
        const auto parsed = px::sdk::ParseRuntimeIr(text.str());
        for (const auto& diagnostic : parsed.diagnostics) std::cerr << diagnostic.code << ' ' << diagnostic.message << '\n';
        assert(parsed.Valid());
        px::vn::Program compiled = px::CompileRuntimeIr(parsed.document);
        for (const auto& error : compiled.errors) std::cerr << error << '\n';
        assert(compiled.errors.empty());
        const auto program = std::make_shared<const px::vn::Program>(std::move(compiled));
        const auto text_ = [](const char* value) { return px::vn::Value(std::string(value)); };
        variables.Reset(false);
        variables.SetTextLocale("ja-JP");
        variables.SetValue("所持品", px::vn::Value(px::VariantArray{}));
        variables.SetValue("回数", px::vn::Value(px::VariantObject{}));
        variables.SetValue("名前", text_("湊"));
        variables.SetValue("好感度", px::vn::Value(std::int64_t{0}));
        variables.SetValue("値段", px::vn::Value(std::int64_t{0}));
        variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        variables.SetValue("HP", px::vn::Value(std::int64_t{3}));
        vm.SetDefaultTextSpeed(0);
        assert(vm.LoadCompiledProgram(program, path));
        std::vector<std::string> shown = readOn(vm, dialogue);
        const auto saw = [&shown](const std::string& wanted) {
            return std::ranges::any_of(shown, [&wanted](const std::string& line) {
                return line.find(wanted) != std::string::npos; });
        };
        assert(saw("こんにちは、湊。HPは3。"));
        assert(saw("待って……なんでもない。そう言って笑った。"));
        assert(saw("Press [[Enter]; {名前} is text."));
        assert(saw("ふつうです。"));
        assert(saw("持ち物は薬草、古い鍵、2個、最初は薬草。"));
        assert(saw("薬草を確かめた。"));
        assert(saw("古い鍵を確かめた。"));
        // In the subroutine: its choice sets its own parameter.
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 &&
               vm.Choices()[0].text == "まける");
        vm.SelectChoice(0);
        shown = readOn(vm, dialogue);
        assert(!shown.empty() && shown.front() == "値段は120。");
        const std::vector<std::string> walked{"1:a", "1:b", "0:a", "1:a", "1:b", "0:b"};
        assert(std::vector<std::string>(shown.begin() + 1, shown.end()) == walked);
        assert(!variables.GetValue("個数") && !variables.GetValue("単価") && !variables.GetValue("k"));
        // Option text with markup and a value, worked out when shown.
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2);
        assert(vm.Choices()[0].text == "[b]買う[/b]（240）");
        vm.SelectChoice(1);
        assert(readOn(vm, dialogue) == std::vector<std::string>{"どうする？"});
        // The timed choice, saved and loaded the way the Player does.
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer() && vm.ChoiceTimer()->option);
        auto loaded = snapshotOf(vm.CaptureState());
        assert(px::progress::PlaceSaveInProgram(*program, loaded).kind == px::progress::SaveResumeKind::Exact);
        assert(vm.RestoreCompiledState(loaded.vm, program, 0));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer() && vm.ChoiceTimer()->option);
        for (int frame = 0; frame < 80 && vm.State() == px::vn::VMState::WaitingChoice; ++frame) vm.Update(0, 0.25f);
        assert(dialogue.State().fullText == "後で-1、湊さん。");
        // Options with a body: the body runs (a choice nested in it with
        // bodies of its own), then the story goes on after the choice.
        vm.OnAdvance();
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 &&
               vm.Choices()[0].text == "傘に入る" && vm.Choices()[1].text == "走る");
        vm.SelectChoice(0);
        assert(dialogue.State().fullText == "一緒に入ろう。");
        const auto inBody = snapshotOf(vm.CaptureState());
        vm.OnAdvance();
        assert(dialogue.State().fullText == "傘の中は狭い。");
        vm.OnAdvance();
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 &&
               vm.Choices()[0].text == "近づく" && *variables.GetValue("好感度")->TryGet<std::int64_t>() == 0);
        vm.SelectChoice(0);
        assert(dialogue.State().fullText == "肩が触れた。少し照れた。" && dialogue.Held());
        shown = readOn(vm, dialogue);
        assert(saw("雨音だけが聞こえる。") && shown.back() == "雨はまだ降っている。0");
        // The save made in the body, loaded after an option was added above
        // that one (the identities `prismatix ids --sync --write` keeps):
        // it resumes on its line, and the rest of the body runs; the nested
        // option with a body and a label goes there after its body.
        const auto edited = LoadIrFixture(PRISMATIX_STORY_LANGUAGE_GOLDEN_EDITED_IR_PATH);
        auto resumed = inBody;
        assert(px::progress::PlaceSaveInProgram(*edited, resumed).kind == px::progress::SaveResumeKind::Exact);
        variables.SetValue("好感度", px::vn::Value(std::int64_t{-1}));
        assert(vm.RestoreCompiledState(resumed.vm, edited, 0));
        dialogue.SetText("", "一緒に入ろう。", 0, {}, {});
        assert(vm.State() == px::vn::VMState::WaitingClick && vm.CurrentSourceId() == inBody.anchor.sourceId);
        vm.OnAdvance();
        assert(dialogue.State().fullText == "傘の中は狭い。");
        vm.OnAdvance();
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 && vm.Choices()[1].text == "離れる");
        vm.SelectChoice(1);
        assert((readOn(vm, dialogue) == std::vector<std::string>{"距離を取った。", "離れたまま歩いた。0"}));
        // Play from a line inside the nested body: the replay takes the
        // options on the way (the timed choice runs out).
        variables.SetValue("所持品", px::vn::Value(px::VariantArray{}));
        variables.SetValue("回数", px::vn::Value(px::VariantObject{}));
        variables.SetValue("名前", text_("湊"));
        variables.SetValue("好感度", px::vn::Value(std::int64_t{0}));
        assert(vm.LoadCompiledProgram(program, path));
        assert(vm.RestartAt(0, /*run=*/false));
        const int nested = IndexOfText(*program, "肩が触れた。[w]少し照れた。");
        const std::vector<int> picks{0, 1, px::vn::kChoiceTimedOut, 0, 0};
        assert(nested > 0 && vm.ReplayCompiledProgramAt(nested, picks) == px::vn::ProgramSeekStatus::Applied);
        assert(dialogue.State().fullText == "肩が触れた。少し照れた。" && *variables.GetValue("好感度")->TryGet<std::int64_t>() == 0);
        // Two [choice] blocks with nothing between them are two menus, one
        // after the other (they were one menu of four).
        // (Story labels are "@name" in the linked program.)
        assert(vm.RestartAtLabel("@二つの問い"));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 &&
               vm.Choices()[0].text == "晴れ" && vm.Choices()[1].text == "雨");
        vm.SelectChoice(1);
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 &&
               vm.Choices()[0].text == "傘" && vm.Choices()[1].text == "帽子");
        vm.SelectChoice(0);
        assert(readOn(vm, dialogue) == std::vector<std::string>{"決めた。"});
        variables.SetTextLocale("");
        vm.SetDefaultTextSpeed(28);
    }

    // Option bodies through the Player's session, save file and rollback
    // ring: rolling back from a body's first line goes back past the
    // choice, which can then be picked otherwise; a save in a body loads
    // there, goes on through a nested choice, and rolls back past that
    // choice; a save at a [w] hold in a nested body loads held at it.
    {
        const auto program = LoadIrFixture(PRISMATIX_STORY_LANGUAGE_GOLDEN_IR_PATH);
        const auto setUp = [&](px::vn::VariableStore& store) {
            store.Reset(false);
            store.SetTextLocale("ja-JP");
            store.SetValue("所持品", px::vn::Value(px::VariantArray{}));
            store.SetValue("回数", px::vn::Value(px::VariantObject{}));
            store.SetValue("名前", px::vn::Value(std::string("湊")));
            store.SetValue("好感度", px::vn::Value(std::int64_t{0}));
            store.SetValue("値段", px::vn::Value(std::int64_t{0}));
            store.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
            store.SetValue("HP", px::vn::Value(std::int64_t{3}));
        };
        std::uint64_t now = 1000;
        const auto saveOf = [&](px::RuntimeSession& from) {
            auto captured = from.CaptureState();
            px::progress::SaveSnapshot save;
            save.gameId = "bodies";
            save.packageFingerprint = std::string(64, 'c');
            save.contentVersion = "v1";
            save.anchor = {from.VM().CurrentDocumentId(), from.VM().CurrentSourceId(), from.VM().CurrentOperationId()};
            save.scriptPath = path;
            save.vm = captured.vm;
            save.pc = captured.vm.pc;
            save.typedVariables = captured.typedVariables;
            save.dialogue = captured.dialogue;
            return *px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(save));
        };
        const auto loadInto = [&](px::RuntimeSession& into, px::progress::SaveSnapshot save,
                                  const std::shared_ptr<const px::vn::Program>& target) {
            assert(px::progress::PlaceSaveInProgram(*target, save).kind == px::progress::SaveResumeKind::Exact);
            px::RuntimeSession::GameState state;
            state.vm = save.vm;
            state.typedVariables = save.typedVariables;
            state.dialogue = save.dialogue;
            state.runtimeProgram = target;
            assert(into.RestoreState(state, now));
        };
        // A session with the Player's rollback ring (as in finding 3 above).
        struct Played {
            px::RuntimeSession session;
            px::progress::RollbackHistory ring{64};
            std::uint64_t seen = 0;
        };
        const auto record = [](Played& played) {
            const auto added = played.session.Backlog().EntriesAfter(played.seen);
            if (added.empty()) return;
            const auto checkpoint = Checkpoint(played.session.CaptureState(0, false));
            const bool flowsOn = checkpoint.dialogue.state.advanceAtEnd;
            const bool recorded = played.ring.Record(checkpoint, added.front().sequence, added.back().sequence,
                                                     flowsOn, !added.front().isChoice);
            assert(recorded);
            (void)recorded;
            played.seen = played.session.Backlog().LastSequence();
        };
        const auto step = [&](Played& played) {
            now += 250;
            played.session.Update(now, 0.25f);
            record(played);
        };
        const auto rollback = [&](Played& played) {
            const auto target = played.ring.StepBackTarget();
            assert(target);
            const auto state = Restored(played.ring, *target, played.session.Backlog().Entries());
            assert(played.session.RestoreState(state, now));
            played.ring.StepBack();
            played.seen = played.session.Backlog().LastSequence();
            step(played);
        };
        const auto text = [](Played& played) { return played.session.Dialogue().State().fullText; };
        const auto affection = [](Played& played) {
            return *played.session.Variables().GetValue("好感度")->TryGet<std::int64_t>();
        };
        // On through lines and the given picks (a timed choice runs out) until `done`.
        const auto playUntil = [&](Played& played, std::vector<int> picks, const auto& done) {
            for (int guard = 0; guard < 2000 && !done(); ++guard) {
                auto& machine = played.session.VM();
                if (machine.State() == px::vn::VMState::WaitingClick) played.session.Advance();
                else if (machine.State() == px::vn::VMState::WaitingChoice && !machine.ChoiceTimer() && !picks.empty()) {
                    played.session.SelectChoice(picks.front());
                    picks.erase(picks.begin());
                }
                step(played);
            }
            assert(done());
        };
        Played first{px::RuntimeSession({vfs, audio, renderer, assets})};
        first.session.VM().SetDefaultTextSpeed(0);
        setUp(first.session.Variables());
        assert(first.session.StartPreparedRuntimeIr(program, path, false));
        record(first);
        const auto atUmbrella = [&] {
            const auto& machine = first.session.VM();
            return machine.State() == px::vn::VMState::WaitingChoice && machine.Choices().size() == 2 &&
                   machine.Choices()[0].text == "傘に入る";
        };
        playUntil(first, {0, 1}, atUmbrella);
        assert(affection(first) == -1);
        first.session.SelectChoice(0);
        step(first);
        assert(text(first) == "一緒に入ろう。");
        const auto inBody = saveOf(first.session);
        // Back from the body's first line: past the choice, to the line before it.
        rollback(first);
        assert(text(first) == "後で-1、湊さん。" && affection(first) == -1);
        playUntil(first, {}, atUmbrella);
        first.session.SelectChoice(1);
        step(first);
        assert(text(first) == "走り出した。");
        playUntil(first, {}, [&] { return text(first) == "雨はまだ降っている。-1"; });

        // The save in the body, loaded: on through the nested choice into its
        // body, held at its [w]; a save there; back past the nested choice,
        // which is then picked otherwise (a body, then its label).
        Played second{px::RuntimeSession({vfs, audio, renderer, assets})};
        second.session.VM().SetDefaultTextSpeed(0);
        setUp(second.session.Variables());
        loadInto(second.session, inBody, program);
        record(second);
        assert(text(second) == "一緒に入ろう。" && affection(second) == -1);
        playUntil(second, {0}, [&] { return text(second) == "肩が触れた。少し照れた。"; });
        assert(second.session.Dialogue().Held() && affection(second) == 0);
        const auto atHold = saveOf(second.session);
        // Back past the nested choice, to the body line before it (the Player
        // rolls back to lines shown since the load).
        rollback(second);
        assert(text(second) == "傘の中は狭い。" && affection(second) == 0 &&
               second.session.VM().State() == px::vn::VMState::WaitingClick);
        playUntil(second, {1}, [&] { return text(second) == "距離を取った。"; });
        playUntil(second, {}, [&] { return text(second) == "離れたまま歩いた。0"; });

        // The save at the hold loads held there, and reads on.
        Played third{px::RuntimeSession({vfs, audio, renderer, assets})};
        third.session.VM().SetDefaultTextSpeed(0);
        setUp(third.session.Variables());
        loadInto(third.session, atHold, program);
        step(third);
        assert(text(third) == "肩が触れた。少し照れた。" && third.session.Dialogue().Held() &&
               third.session.Dialogue().State().displayText == "肩が触れた。");
        playUntil(third, {}, [&] { return text(third) == "雨はまだ降っている。0"; });
    }

    // Translation by line ID: a line whose translation is missing or empty
    // shows its own text; a recording named by the line's ID plays with
    // it, the language's own set first (Content/Audio/Voice/<locale>/).
    {
        const auto root = std::filesystem::temp_directory_path() /
            ("prismatix-line-voice-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto put = [&](const std::string& relative) {
            std::filesystem::create_directories((root / relative).parent_path());
            std::ofstream(root / relative, std::ios::binary) << "voice";
        };
        put("Content/Audio/Voice/story-aaaa000000000001.ogg");
        put("Content/Audio/Voice/story-aaaa000000000002.ogg");
        put("Content/Audio/Voice/ja/story-aaaa000000000002.wav");
        put("Content/Audio/Voice/ja/../escape.ogg");
        px::io::VFS files;
        files.MountDirectory(root.string());
        px::audio::AudioEngine sound(files);
        px::vn::Dialogue shown;
        px::vn::Backlog lines;
        px::vn::VM machine(files, sound, stage, shown, variables, lines);
        machine.SetDefaultTextSpeed(0);
        machine.SetCharacterLocale("ja");
        machine.SetTextFilter([](const std::string& id, const std::string& fallback) -> std::string {
            if (id == "story-aaaa000000000001") return "";             // an empty translation
            if (id == "story-aaaa000000000002") return "二行目。";
            if (id == "story-aaaa000000000004") return "[if=0]金持ちの[/if]{name}は{=0}枚持っている。";
            return fallback;                                           // none
        });
        const auto program = Compile({
            Operation("story-aaaa000000000001", "narration", {{"text", "First line."}}),
            Operation("story-aaaa000000000002", "dialogue", {{"text", "Second line."}, {"speaker", "Mika"}}),
            Operation("story-aaaa000000000003", "narration", {{"text", "Third line."}}),
            // A translation imported by prismatix l10n keeps the line's own
            // calculations ({=0}) and conditions ([if=0]).
            Operation("story-aaaa000000000004", "narration", {{"text", "[if=0]Rich [/if]{name} has {=0} coins."},
                {"interpolations", "[" + Bin("multiply", Var("gold"), Lit(2)) + "]"},
                {"conditions", "[" + Bin("greater", Var("gold"), Lit(2)) + "]"}}),
            Operation("end", "endStory"),
        });
        variables.Reset(false);
        variables.SetValue("gold", px::vn::Value(std::int64_t{3}));
        variables.SetValue("name", px::vn::Value(std::string("Aki")));
        assert(machine.LoadCompiledProgram(program, path));
        assert(shown.State().fullText == "First line.");
        assert(shown.State().voice == "Content/Audio/Voice/story-aaaa000000000001.ogg");
        machine.OnAdvance();
        assert(shown.State().fullText == "二行目。");
        assert(shown.State().voice == "Content/Audio/Voice/ja/story-aaaa000000000002.wav");
        machine.OnAdvance();
        assert(shown.State().fullText == "Third line." && shown.State().voice.empty());
        machine.OnAdvance();
        assert(shown.State().fullText == "金持ちのAkiは6枚持っている。");
        // Without the language's set the first set plays.
        machine.SetCharacterLocale("en");
        assert(machine.LineVoice("story-aaaa000000000002") == "Content/Audio/Voice/story-aaaa000000000002.ogg");
        // Only file-name-safe IDs are looked up.
        assert(machine.LineVoice("../escape").empty() && machine.LineVoice("a/b").empty() && machine.LineVoice("").empty());
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    // A line filter (extensions' Engine.FilterLines) rewrites each line once,
    // before the message and the backlog; a rollback or load restores what it
    // gave, and a language switch filters the new language's line once.
    {
        const auto program = [&](const bool japanese) {
            return std::make_shared<const px::vn::Program>(Compile({
                Operation("hello", "dialogue", {{"text", japanese ? "[wave]やあ[/wave]、{who}" : "[wave]Hi[/wave], {who}"},
                    {"speaker", "Mika"}, {"character", "mika"}}),
                Operation("bye", "narration", {{"text", japanese ? "またね" : "Bye"}}),
            }));
        };
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        session.Variables().SetValue("who", px::vn::Value(std::string("Aoi")));
        std::vector<std::string> seen;
        session.VM().SetCharacterLocale("en-US");
        session.VM().SetLineFilter([&seen](const px::vn::LineFilterInput& input) {
            seen.push_back(std::string(input.character) + "|" + std::string(input.textId) + "|" +
                           std::string(input.locale) + "|" + std::string(input.text));
            return std::string(input.text) + " ~";
        });
        assert(session.StartPreparedRuntimeIr(program(false), path, false));
        session.Update(100, 0.016f);
        // The filter sees the line filled in, its text tag kept; the message
        // and the backlog have its answer, the tag kept for the backlog.
        assert(seen.size() == 1 && seen[0] == "mika|hello|en-US|[wave]Hi[/wave], Aoi");
        assert(session.Dialogue().State().fullText == "[wave]Hi[/wave], Aoi ~");
        assert(session.Backlog().Entries().back().text == "[wave]Hi[/wave], Aoi ~");
        const auto atHello = session.CaptureState();
        session.Advance();
        session.Update(100, 0.016f);
        assert(seen.size() == 2 && seen[1] == "|bye|en-US|Bye" && session.Dialogue().State().fullText == "Bye ~");
        // Back to the first line (a rollback or a load): shown as it was,
        // not filtered again.
        assert(session.RestoreState(atHello, 200));
        assert(seen.size() == 2 && session.Dialogue().State().fullText == "[wave]Hi[/wave], Aoi ~");
        // A language switch rebuilds the line from the Japanese source, through
        // the filter once.
        auto state = session.CaptureState();
        assert(px::RelocalizeRuntimeState(state, program(true), path, {}, session.Variables(), "ja-JP", nullptr,
                                          session.VM().GetLineFilter()));
        assert(seen.size() >= 3 && seen.back() == "mika|hello|ja-JP|[wave]やあ[/wave]、Aoi");
        assert(state.dialogue.state.fullText == "[wave]やあ[/wave]、Aoi ~");
        assert(state.backlog.front().text == "[wave]やあ[/wave]、Aoi ~");
    }

    // The same filter sees choice options, a greyed-out option's reason,
    // captions and notices, each named by kind, and again on a language
    // switch.
    {
        const auto program = [&](const bool japanese) {
            return std::make_shared<const px::vn::Program>(Compile({
                Operation("cap", "timeline", {{"mode", "caption"}, {"text", japanese ? "三年前" : "Years ago"}}),
                Operation("note", "ui", {{"operation", "notice"}, {"text", "Got it"}}),
                Operation("pick", "choiceOption", {{"text", japanese ? "行く" : "Go"}, {"target", "end"}}),
                Operation("shut", "choiceOption", {{"text", "Shut"}, {"target", "end"},
                    {"condition", R"({"kind":"literal","value":false})"}, {"else", "disabled"},
                    {"reason", "Not yet"}}),
                Operation("end", "label", {{"target", "end"}}),
                Operation("bye", "endStory"),
            }));
        };
        px::RuntimeSession session({vfs, audio, renderer, assets});
        session.VM().SetDefaultTextSpeed(0);
        session.VM().SetCharacterLocale("en-US");
        std::vector<std::string> kinds;
        std::string notice;
        session.SetExtensionCommandHandler([&notice](const px::vn::Command& command) {
            if (command.type == "notice") notice = command.Get("text");
            return command.type == "notice";
        });
        session.VM().SetLineFilter([&kinds](const px::vn::LineFilterInput& input) {
            kinds.push_back(std::string(input.kind));
            return "<" + std::string(input.text) + ">";
        });
        assert(session.StartPreparedRuntimeIr(program(false), path, false));
        session.Update(100, 0.016f);
        assert(session.VM().State() == px::vn::VMState::WaitingChoice);
        assert(session.Stage().Dressing().caption == "<Years ago>" && notice == "<Got it>");
        const auto& choices = session.VM().Choices();
        assert(choices.size() == 2 && choices[0].text == "<Go>" && choices[1].text == "<Shut>" &&
               choices[1].disabled && choices[1].reason == "<Not yet>");
        assert(std::ranges::count(kinds, "caption") == 1 && std::ranges::count(kinds, "notice") == 1 &&
               std::ranges::count(kinds, "choice") == 2 && std::ranges::count(kinds, "reason") == 1);
        auto state = session.CaptureState();
        assert(px::RelocalizeRuntimeState(state, program(true), path, {}, session.Variables(), "ja-JP", nullptr,
                                          session.VM().GetLineFilter()));
        assert(state.vm.choices[0].text == "<行く>" && state.vm.choices[1].reason == "<Not yet>" &&
               state.stage.dressing.caption == "<三年前>");
    }

    std::cout << "Story language runtime tests passed\n";
    return 0;
}
