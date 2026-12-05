// Saves loaded after a game update or a language switch, made where the
// reviewers found them lost: inside a [call] within a [for] (frames placed
// by their [call]'s stable identity), across a language switch (every frame
// in the new language's program), at a menu one of whose options the update
// removed, inside an option's lines whose saved line the update deleted (on
// without running an [add] twice), and a subroutine whose saved line is gone
// (it runs again from its outermost [call], never without its frame), and
// inside a subroutine of another scene file whose caller's lines moved.

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/SaveResume.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/StoryRelocalize.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Scenario/ScenarioDocument.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void Expect(const bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::cerr << "FAILED: " << what << '\n';
}

using Operations = std::vector<px::sdk::RuntimeIrOperation>;

px::sdk::RuntimeIrOperation Operation(std::string id, std::string kind,
                                      std::unordered_map<std::string, std::string> arguments = {}) {
    return {id, id, 1, std::move(kind), {}, std::move(arguments)};
}

px::sdk::RuntimeIrOperation Line(std::string id, std::string text) {
    return Operation(std::move(id), "narration", {{"text", std::move(text)}});
}

std::string Var(const std::string& name) { return R"({"kind":"variable","name":")" + name + R"("})"; }
std::string Lit(const long long value) { return R"({"kind":"literal","value":)" + std::to_string(value) + "}"; }
std::string Bin(const std::string& op, const std::string& left, const std::string& right) {
    return R"({"kind":"binary","op":")" + op + R"(","left":)" + left + R"(,"right":)" + right + "}";
}
std::string Fn(const std::string& name, const std::string& arguments) {
    return R"({"kind":"call","name":")" + name + R"(","arguments":[)" + arguments + "]}";
}

px::sdk::RuntimeIrOperation Assign(std::string id, std::string name, std::string expression, std::string scope,
                                   std::string type = {}) {
    std::unordered_map<std::string, std::string> arguments{{"name", std::move(name)},
        {"expression", std::move(expression)}, {"scope", std::move(scope)}};
    if (!type.empty()) arguments["type"] = std::move(type);
    return Operation(std::move(id), "setVariable", std::move(arguments));
}

// [for item in list] ... [endfor], lowered as the Story compiler lowers it.
Operations ForLoop(const std::string& id, const std::string& item, const std::string& list, Operations body) {
    const std::string counter = "pxfor." + id;
    const std::string top = "pxloop." + id + ".top";
    Operations operations{
        Operation(id + "/for", "setVariable", {{"name", counter}, {"value", "0"}, {"scope", "local"}, {"type", "integer"}}),
        Operation(id + "/top", "label", {{"target", top}}),
        Operation(id, "condition", {{"expression", Bin("less", Var(counter), Fn("count", Var(list)))}}),
        Assign(id + "/next", counter, Bin("add", Var(counter), Lit(1)), "local", "integer"),
        Assign(id + "/item", item, Fn("item", Var(list) + "," + Var(counter)), "local"),
    };
    for (auto& operation : body) operations.push_back(std::move(operation));
    operations.push_back(Operation(id + "/back", "jump", {{"target", top}}));
    operations.push_back(Operation(id + "/endfor", "endCondition"));
    operations.push_back(Operation(id + "/end", "label", {{"target", "pxloop." + id + ".end"}}));
    return operations;
}

std::shared_ptr<const px::vn::Program> Compile(Operations operations) {
    px::sdk::RuntimeIrDocument document;
    document.documentId = "save-resume";
    document.committedRevision = 1;
    document.operations = std::move(operations);
    auto program = px::CompileRuntimeIr(document);
    for (const auto& error : program.errors) std::cerr << error << '\n';
    if (!program.errors.empty()) std::exit(1);
    return std::make_shared<const px::vn::Program>(std::move(program));
}

void Append(Operations& to, Operations more) {
    for (auto& operation : more) to.push_back(std::move(operation));
}

// A menu, then *走訪 層=0: [for k in kids] [if 層 < 1] [call 走訪 層=層+1] [endif] {層}:{k} [endfor] [return].
// `updated` adds a line above the call and an option to the menu; `english`
// is the same Story in another language (the same identities); `rewritten`
// deletes the line the walk shows (a new one replaces it).
struct Walk {
    bool updated = false;
    bool english = false;
    bool rewritten = false;
};

std::shared_ptr<const px::vn::Program> WalkProgram(const Walk& walk) {
    const std::string prefix = walk.english ? "EN " : "";
    Operations operations;
    if (walk.updated) operations.push_back(Line("added", prefix + "a line added above"));
    operations.push_back(Operation("go", "choiceOption", {{"text", prefix + "go"}, {"target", "start"}}));
    if (walk.updated) operations.push_back(Operation("wait", "choiceOption", {{"text", prefix + "wait"}, {"target", "start"}}));
    operations.push_back(Operation("start", "label", {{"target", "start"}}));
    operations.push_back(Operation("call", "callFragment", {{"target", "walk"}, {"args", R"({"d":)" + Lit(0) + "}"}}));
    operations.push_back(Line("done", prefix + "done"));
    operations.push_back(Operation("end", "endStory"));
    operations.push_back(Operation("walk", "label", {{"target", "walk"},
        {"params", R"([{"name":"d","value":"0","type":"integer"}])"}}));
    Append(operations, ForLoop("w1", "k", "kids", {
        Operation("w1/if", "condition", {{"expression", Bin("less", Var("d"), Lit(1))}}),
        Operation("w1/call", "callFragment", {{"target", "walk"}, {"args", R"({"d":)" + Bin("add", Var("d"), Lit(1)) + "}"}}),
        Operation("w1/endif", "endCondition"),
        walk.rewritten ? Line("w1/line2", prefix + "{d}-{k}") : Line("w1/line", prefix + "{d}:{k}"),
    }));
    operations.push_back(Operation("walk-back", "return"));
    return Compile(std::move(operations));
}

// [var gold=100] [choice] - buy (lines: `before`, the saved line, `after`) - leave (left) [endchoice] After {gold}
std::shared_ptr<const px::vn::Program> ShopProgram(Operations before, const bool savedLine, Operations after) {
    Operations operations{
        Operation("gold", "setVariable", {{"name", "gold"}, {"value", "100"}, {"scope", "session"}, {"type", "integer"}}),
        Operation("buy", "choiceOption", {{"text", "buy"}, {"target", "pxchoice.buy.body"}}),
        Operation("leave", "choiceOption", {{"text", "leave"}, {"target", "pxchoice.leave.body"}}),
        Operation("buy/choice-skip", "jump", {{"target", "pxchoice.buy.end"}}),
        Operation("buy/choice-body", "label", {{"target", "pxchoice.buy.body"}}),
    };
    Append(operations, std::move(before));
    if (savedLine) operations.push_back(Line("buy-saved", "bought"));
    Append(operations, std::move(after));
    Append(operations, {
        Operation("buy/choice-body-end", "jump", {{"target", "pxchoice.buy.end"}}),
        Operation("leave/choice-body", "label", {{"target", "pxchoice.leave.body"}}),
        Line("leave-line", "left"),
        Operation("leave/choice-body-end", "jump", {{"target", "pxchoice.leave.end"}}),
        Operation("buy/choice-end", "label", {{"target", "pxchoice.buy.end"}}),
        Operation("leave/choice-end", "label", {{"target", "pxchoice.leave.end"}}),
        Line("after", "After {gold}"),
    });
    return Compile(std::move(operations));
}

px::sdk::RuntimeIrOperation AddGold() {
    return Operation("buy-add", "setVariable", {{"name", "gold"}, {"add", "50"}, {"scope", "session"}});
}

// Two scene files: scene A says `before`, [call]s a subroutine in scene B (two
// lines, then [return]) and says `after`. `moved` adds two lines above the
// [call] in scene A, so every line after them moves.
constexpr std::string_view kSceneA = "Content/Scenario/a.pxscenario";
constexpr std::string_view kSceneB = "Content/Scenario/b.pxscenario";

std::string SceneText(const std::string& name, const std::vector<px::vn::scenario::ScenarioNode>& nodes) {
    px::vn::scenario::ScenarioDocument document;
    document.id = px::Uuid::FromName("scene-" + name);
    document.name = name;
    document.entry = nodes.front().id;
    document.nodes = nodes;
    for (std::size_t index = 0; index + 1 < nodes.size(); ++index)
        document.edges.push_back({px::Uuid::FromName(name + "-edge-" + std::to_string(index)), nodes[index].id, "flow",
                                  nodes[index + 1].id, "in"});
    return px::vn::scenario::WriteScenario(document);
}

px::vn::scenario::ScenarioNode Say(const std::string& id, const std::string& text) {
    return {px::Uuid::FromName(id), "say", {{"textId", px::Variant(id)}, {"value", px::Variant(text)}}};
}

std::string SceneA(const bool moved) {
    std::vector<px::vn::scenario::ScenarioNode> nodes;
    if (moved) nodes = {Say("a-added-1", "added 1"), Say("a-added-2", "added 2")};
    nodes.push_back(Say("a-before", "before"));
    const std::string target = std::string(kSceneB) + "#@" + px::Uuid::FromName("b-sub-1").ToString();
    nodes.push_back({px::Uuid::FromName("a-call"), "call", {{"target", px::Variant(target)}}});
    nodes.push_back(Say("a-after", "after"));
    return SceneText("a", nodes);
}

std::string SceneB() {
    return SceneText("b", {Say("b-sub-1", "sub 1"), Say("b-sub-2", "sub 2"),
                           {px::Uuid::FromName("b-return"), "return", {}}});
}

void WriteFile(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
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
    vm.SetDefaultTextSpeed(0);
    const std::string jaPath = "memory://ja-JP/main.pxir";
    const std::string enPath = "memory://en/main.pxir";

    const auto readOn = [&](int limit = 64) {
        std::vector<std::string> lines;
        while (vm.State() == px::vn::VMState::WaitingClick && limit-- > 0) {
            lines.push_back(dialogue.State().fullText);
            vm.OnAdvance();
        }
        return lines;
    };
    // A save of the VM as it is, through the save file the Player writes.
    const auto save = [&] {
        px::progress::SaveSnapshot snapshot;
        snapshot.gameId = "save-resume";
        snapshot.packageFingerprint = std::string(64, 'c');
        snapshot.contentVersion = "v1";
        snapshot.anchor = {vm.CurrentDocumentId(), vm.CurrentSourceId(), vm.CurrentOperationId()};
        snapshot.scriptPath = jaPath;
        snapshot.vm = vm.CaptureState();
        snapshot.pc = snapshot.vm.pc;
        for (const auto& [name, entry] : variables.Values())
            if (entry.scope == px::vn::VariableScope::Session) snapshot.typedVariables.emplace(name, entry.value.Clone());
        const auto parsed = px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(snapshot));
        if (!parsed) std::exit(1);
        return *parsed;
    };
    // Loads `snapshot` into `program` the way the Player does (placed, then
    // restored with its variables), shown again at its line.
    const auto load = [&](px::progress::SaveSnapshot snapshot, const std::shared_ptr<const px::vn::Program>& program,
                          const std::string& at) {
        const auto resume = px::progress::PlaceSaveInProgram(*program, snapshot);
        variables.Reset(false);
        for (const auto& [name, value] : snapshot.typedVariables)
            variables.SetValue(name, value.Clone(), px::vn::VariableScope::Session);
        variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        if (!vm.RestoreCompiledState(snapshot.vm, program, 0)) std::exit(1);
        if (!at.empty()) dialogue.SetText("", at, 0, {}, {});
        if (vm.State() == px::vn::VMState::Running) vm.Update(0, 0.016f);
        return resume.kind;
    };
    const auto startWalk = [&](const std::shared_ptr<const px::vn::Program>& program) {
        variables.Reset(false);
        variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        if (!vm.LoadCompiledProgram(program, jaPath)) std::exit(1);
    };
    const std::vector<std::string> fromInside{"1:a", "1:b", "0:a", "1:a", "1:b", "0:b", "done"};

    // 1. A save two calls deep inside the [for], loaded after a line was added
    // above the call and an option to the menu before it: the frames find
    // their [call]s by identity and the walk goes on to its end.
    const auto original = WalkProgram({});
    startWalk(original);
    vm.SelectChoice(0);
    Expect(dialogue.State().fullText == "1:a" && vm.CaptureState().callStack.size() == 2, "the walk is two calls deep");
    const auto deep = save();
    Expect(!deep.vm.callStack.empty() && deep.vm.callStack.front().callSourceId == "call", "frames name their [call]");
    const auto updated = WalkProgram({.updated = true});
    Expect(load(deep, updated, "1:a") == px::progress::SaveResumeKind::Exact, "the save inside the call loads exactly");
    Expect(readOn() == fromInside, "the walk goes on and returns through both calls");
    Expect(vm.State() == px::vn::VMState::Finished && !variables.GetValue("pxfor.w1"), "the story ends with no loop state left");

    // 2. Switching language inside the call: every frame returns into the
    // new language's program (no [return] loads the old one).
    {
        auto loaded = deep;
        Expect(px::progress::PlaceSaveInProgram(*updated, loaded).kind == px::progress::SaveResumeKind::Exact, "placed");
        px::RuntimeSession::GameState state;
        state.vm = loaded.vm;
        state.vm.scriptPath = jaPath;
        state.typedVariables = loaded.typedVariables;
        state.runtimeProgram = updated;
        const auto english = WalkProgram({.updated = true, .english = true});
        Expect(px::RelocalizeRuntimeState(state, english, enPath, {}, variables, "en"), "the state is in English");
        Expect(state.vm.callStack.size() == 2 && state.vm.callStack[0].script == enPath &&
               state.vm.callStack[1].script == enPath, "every frame is in the English program");
        variables.Reset(false);
        variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a")), px::Variant(std::string("b"))}));
        Expect(vm.RestoreCompiledState(state.vm, english, 0), "restored in English");
        dialogue.SetText("", "EN 1:a", 0, {}, {});
        const auto shown = readOn();
        Expect(!shown.empty() && shown.back() == "EN done", "the English walk returns through both calls to its end");
    }

    // 3. A save at the menu, loaded after the update removed one of its
    // options: the option is dropped and the menu asked again.
    {
        const auto twoOptions = WalkProgram({.updated = true});
        startWalk(twoOptions);
        dialogue.SetText("", "a line added above", 0, {}, {});
        vm.OnAdvance();
        Expect(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2, "two options");
        auto atMenu = save();
        Expect(px::progress::PlaceSaveInProgram(*original, atMenu).kind == px::progress::SaveResumeKind::Exact, "menu placed");
        px::RuntimeSession::GameState state;
        state.vm = atMenu.vm;
        state.runtimeProgram = original;
        Expect(px::RelocalizeRuntimeState(state, original, jaPath, {}, variables, "ja-JP"),
               "a menu with a removed option still loads (was PXSAVE6114)");
        Expect(state.vm.choices.size() == 1 && state.vm.choices[0].operationId == "go", "the removed option is dropped");
        variables.SetValue("kids", px::vn::Value(px::VariantArray{px::Variant(std::string("a"))}));
        Expect(vm.RestoreCompiledState(state.vm, original, 0), "restored at the menu");
        vm.RefreshPendingChoice();
        Expect(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 1 && vm.Choices()[0].text == "go",
               "the menu offers today's options");
    }

    // 4. The saved line inside the subroutine was deleted: the walk runs again
    // from the outermost [call], with fresh locals, never inside the
    // subroutine without its frames.
    {
        const auto rewritten = WalkProgram({.updated = true, .rewritten = true});
        Expect(load(deep, rewritten, "") == px::progress::SaveResumeKind::CallStart, "resumes at the outermost call");
        Expect((readOn() == std::vector<std::string>{"1-a", "1-b", "0-a", "1-a", "1-b", "0-b", "done"}),
               "the walk runs whole from the call and ends");
    }

    // 5. A save inside an option's lines whose saved line an update deleted:
    // on without running what already ran.
    const auto buyAndSave = [&](const std::shared_ptr<const px::vn::Program>& program) {
        variables.Reset(false);
        if (!vm.LoadCompiledProgram(program, jaPath)) std::exit(1);
        Expect(vm.State() == px::vn::VMState::WaitingChoice, "the shop asks");
        vm.SelectChoice(0);
        Expect(dialogue.State().fullText == "bought", "the saved line shows");
        return save();
    };
    const auto gold = [&] {
        const auto value = variables.GetValue("gold");
        return value ? value->TryGet<std::int64_t>() ? *value->TryGet<std::int64_t>() : -1 : -1;
    };
    {
        // (a) The nearest following line of the option's lines that is still there.
        const auto inBody = buyAndSave(ShopProgram({AddGold()}, true, {Line("buy-next", "thanks")}));
        Expect(inBody.vm.optionBody && inBody.vm.optionBody->effectsBefore, "the save knows an [add] ran before it");
        Expect(load(inBody, ShopProgram({AddGold()}, false, {Line("buy-next", "thanks")}), "") ==
                   px::progress::SaveResumeKind::NextLine, "resumes at the next line");
        Expect((readOn() == std::vector<std::string>{"thanks", "After 150"}), "the [add] ran once (150, not 200)");
    }
    {
        // (b) Nothing before the saved line changed a variable: the menu again.
        const auto inBody = buyAndSave(ShopProgram({}, true, {AddGold(), Line("buy-next", "thanks")}));
        Expect(inBody.vm.optionBody && !inBody.vm.optionBody->effectsBefore, "nothing ran before the save");
        Expect(load(inBody, ShopProgram({}, false, {Line("buy-new", "a new line")}), "") ==
                   px::progress::SaveResumeKind::Menu, "resumes at the menu");
        Expect(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2 && gold() == 100,
               "the menu is asked again with the variables it was answered with");
    }
    {
        // (c) Something ran before and nothing after survives: after the choice.
        const auto inBody = buyAndSave(ShopProgram({AddGold()}, true, {Line("buy-next", "thanks")}));
        Expect(load(inBody, ShopProgram({AddGold()}, false, {Line("buy-new", "a new line")}), "") ==
                   px::progress::SaveResumeKind::AfterChoice, "resumes after the choice");
        Expect((readOn() == std::vector<std::string>{"After 150"}), "after the choice, the [add] counted once");
    }

    // 6. Rollback steps survive a quick-load only into the same program.
    Expect(px::progress::SameProgramLines(*original, *WalkProgram({})), "the same Story is the same program");
    Expect(!px::progress::SameProgramLines(*original, *updated), "an updated Story is another program");

    // 7. A save inside a subroutine of another scene file, loaded after lines
    // were added above the [call] in the caller's file: the frame finds its
    // [call] by identity in the caller's file as it is now, and the [return]
    // lands right after it.
    {
        const px::test::TempDirectory temp("save-resume-scenes");
        vfs.MountDirectory(temp.path.string());
        WriteFile(temp.path / kSceneA, SceneA(false));
        WriteFile(temp.path / kSceneB, SceneB());
        variables.Reset(false);
        Expect(vm.LoadScript(std::string(kSceneA)) && dialogue.State().fullText == "before", "scene A starts");
        vm.OnAdvance();
        Expect(dialogue.State().fullText == "sub 1" && vm.CaptureState().scriptPath == kSceneB, "in scene B's subroutine");
        auto inSub = save();
        const std::string callId = px::Uuid::FromName("a-call").ToString();
        Expect(inSub.vm.callStack.size() == 1 && inSub.vm.callStack[0].script == kSceneA &&
                   inSub.vm.callStack[0].callSourceId == callId, "the frame into scene A names its [call]");

        WriteFile(temp.path / kSceneA, SceneA(true));
        const auto sceneB = vm.CompileScript(std::string(kSceneB));
        const auto movedA = vm.CompileScript(std::string(kSceneA));
        Expect(sceneB && movedA, "both scenes compile");
        if (sceneB && movedA) {
            const auto resume = px::progress::PlaceSaveInProgram(
                *sceneB, inSub, [&vm](const std::string& script) { return vm.CompileScript(script); });
            Expect(resume.kind == px::progress::SaveResumeKind::Exact, "the save in scene B loads exactly");
            const int pc = inSub.vm.callStack.empty() ? 0 : inSub.vm.callStack[0].pc;
            Expect(pc > 0 && pc <= static_cast<int>(movedA->code.size()) &&
                       movedA->code[static_cast<std::size_t>(pc - 1)].opcode == px::vn::CommandOpcode::Call &&
                       movedA->code[static_cast<std::size_t>(pc - 1)].sourceId == callId,
                   "the frame returns after its [call] in scene A as it is now");
            variables.Reset(false);
            Expect(vm.RestoreCompiledState(inSub.vm, sceneB, 0), "restored in scene B");
            dialogue.SetText("", "sub 1", 0, {}, {});
            const auto shown = readOn();
            Expect(shown.size() >= 2 && shown[shown.size() - 2] == "sub 2" && shown.back() == "after" &&
                       vm.State() == px::vn::VMState::Finished,
                   "the [return] lands after the [call] in the moved scene A");
        }
    }

    if (failures > 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "save resume update tests passed\n";
    return 0;
}
