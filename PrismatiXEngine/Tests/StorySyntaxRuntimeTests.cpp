// Runtime support for Story syntax added in the 2026-09-30 release review:
// conditional choices and [elseif] lowering.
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

std::string Greater(const std::string& name, const int value) {
    return R"({"kind":"binary","op":"greater","left":{"kind":"variable","name":")" + name +
           R"("},"right":{"kind":"literal","value":)" + std::to_string(value) + "}}";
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

px::sdk::RuntimeIrOperation SetAffection(const int value) {
    return Operation("set", "setVariable", {{"name", "affection"},
        {"value", std::to_string(value)}, {"scope", "session"}, {"type", "integer"}});
}

// Encoded expressions, as the SDK writes them.
std::string Var(const std::string& name) { return R"({"kind":"variable","name":")" + name + R"("})"; }
std::string Lit(const long long value) { return R"({"kind":"literal","value":)" + std::to_string(value) + "}"; }
std::string Text(const std::string& value) { return R"({"kind":"literal","value":")" + value + R"("})"; }
std::string Bin(const std::string& op, const std::string& left, const std::string& right) {
    return R"({"kind":"binary","op":")" + op + R"(","left":)" + left + R"(,"right":)" + right + "}";
}
std::string Fn(const std::string& name, const std::string& arguments) {
    return R"({"kind":"call","name":")" + name + R"(","arguments":[)" + arguments + "]}";
}
// A JSON string holding `json` (for an argument such as `set`).
std::string Quoted(const std::string& json) {
    std::string out = "\"";
    for (const char c : json) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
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
    constexpr const char* path = "memory://story-syntax.pxir";

    // A conditional option is hidden while false; the rest keep their order.
    const auto choices = [](const int affection) {
        return Compile({
            SetAffection(affection),
            Operation("confess", "choiceOption", {{"text", "告白する"}, {"target", "confess"},
                {"condition", Greater("affection", 3)}}),
            Operation("walk", "choiceOption", {{"text", "散歩する"}, {"target", "walk"}}),
            Operation("confess-label", "label", {{"target", "confess"}}),
            Operation("confess-line", "narration", {{"text", "好きです。"}}),
            Operation("end", "endStory"),
            Operation("walk-label", "label", {{"target", "walk"}}),
            Operation("walk-line", "narration", {{"text", "歩こう。"}}),
        });
    };
    assert(vm.LoadCompiledProgram(choices(1), path));
    assert(vm.State() == px::vn::VMState::WaitingChoice);
    assert(vm.Choices().size() == 1 && vm.Choices()[0].text == "散歩する");
    vm.SelectChoice(0);
    assert(dialogue.State().fullText == "歩こう。");

    assert(vm.LoadCompiledProgram(choices(5), path));
    assert(vm.Choices().size() == 2 && vm.Choices()[0].text == "告白する");
    vm.SelectChoice(0);
    assert(dialogue.State().fullText == "好きです。");

    // Every option hidden: the block is skipped instead of waiting forever.
    assert(vm.LoadCompiledProgram(Compile({
        SetAffection(0),
        Operation("only", "choiceOption", {{"text", "告白する"}, {"target", "after"},
            {"condition", Greater("affection", 3)}}),
        Operation("after-label", "label", {{"target", "after"}}),
        Operation("after-line", "narration", {{"text", "何も言えなかった。"}}),
    }), path));
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(dialogue.State().fullText == "何も言えなかった。");

    // A hidden first option does not split the block at the next label.
    auto labelled = Compile({
        SetAffection(0),
        Operation("hidden", "choiceOption", {{"text", "A"}, {"target", "a"},
            {"condition", Greater("affection", 3)}}),
        Operation("visible", "choiceOption", {{"text", "B"}, {"target", "b"}}),
        Operation("a", "label", {{"target", "a"}}),
        Operation("b", "label", {{"target", "b"}}),
        Operation("line", "narration", {{"text", "B"}}),
    });
    assert(vm.LoadCompiledProgram(std::move(labelled), path));
    assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 1);

    // An invalid condition fails at load like an invalid [if].
    px::sdk::RuntimeIrDocument invalid;
    invalid.documentId = "invalid";
    invalid.operations = {Operation("bad", "choiceOption",
        {{"text", "A"}, {"target", "a"}, {"condition", "{not json"}})};
    assert(!px::CompileRuntimeIr(invalid).errors.empty());

    // [elseif] lowers to else + a nested condition closed by the one [endif].
    const auto chain = [](const int affection) {
        return Compile({
            SetAffection(affection),
            Operation("if", "condition", {{"expression", Greater("affection", 5)}}),
            Operation("high", "narration", {{"text", "high"}}),
            Operation("elseif", "else"),
            Operation("elseif/elseif", "condition", {{"expression", Greater("affection", 2)}}),
            Operation("middle", "narration", {{"text", "middle"}}),
            Operation("else", "else"),
            Operation("low", "narration", {{"text", "low"}}),
            Operation("endif", "endCondition"),
            Operation("endif/elseif1", "endCondition"),
            Operation("after", "narration", {{"text", "after"}}),
        });
    };
    for (const auto& [affection, expected] : std::vector<std::pair<int, std::string>>{
             {9, "high"}, {3, "middle"}, {0, "low"}}) {
        assert(vm.LoadCompiledProgram(chain(affection), path));
        assert(dialogue.State().fullText == expected);
        dialogue.ShowAll();
        vm.OnAdvance();
        assert(dialogue.State().fullText == "after");
    }

    // Reveal tags: [w] pauses, [speed N%] rescales and [nowait] is instant.
    // The tags never reach the visible text or the backlog.
    {
        px::vn::Dialogue reveal;
        reveal.SetText("", "あ[w 500ms]い[speed 50%]う[/speed][nowait]えお[/nowait]か[w 1s]",
                       30, {}, {});
        assert(reveal.State().fullText == "あいうえおか");
        assert(reveal.State().totalChars == 6);
        const auto at = [&reveal](const std::uint64_t now) {
            reveal.Update(now);
            return reveal.State().displayText;
        };
        assert(at(1000).empty());
        assert(at(1029).empty());
        assert(at(1030) == "あ");
        assert(at(1559) == "あ");
        assert(at(1560) == "あい");
        assert(at(1619) == "あい");
        assert(at(1620) == "あいうえお");
        assert(at(1650) == "あいうえおか" && reveal.Finished());

        px::vn::Dialogue fast;
        fast.SetText("", "[speed 200%]ab[/speed]", 30, {}, {});
        fast.Update(5000);
        fast.Update(5014);
        assert(fast.State().displayText.empty());
        fast.Update(5015);
        assert(fast.State().displayText == "a");
        // Malformed tags stay text for the markup renderer, as before.
        px::vn::Dialogue malformed;
        malformed.SetText("", "[w soon]x[speed 5%]y", 0, {}, {});
        assert(malformed.State().fullText == "[w soon]x[speed 5%]y");

        assert(vm.LoadCompiledProgram(Compile({
            Operation("tagged", "narration", {{"text", "待って[w 300ms]ね[nowait]！[/nowait]"}}),
        }), path));
        assert(dialogue.State().fullText == "待ってね！");
        assert(!backlog.Entries().empty() && backlog.Entries().back().text == "待ってね！");
    }

    // [face]: the entry whose base layers match the body on stage wins, and
    // the placement is kept.
    {
        const auto root = std::filesystem::temp_directory_path() /
                          ("prismatix-story-face-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(root / "P");
        const auto portrait = [&](const std::string& name, const std::string& body,
                                  const std::string& face) {
            std::ofstream(root / "P" / name, std::ios::binary)
                << R"({"format":"PrismatiXLayeredPortrait","schemaRevision":1,"width":16,"height":16,"layers":[)"
                << R"({"path":")" << body << R"(","width":16,"height":16,"role":"base"},)"
                << R"({"path":")" << face << R"(","width":8,"height":8,"role":"expression"}]})";
        };
        portrait("z1_e1.pxportrait", "L/body1.png", "L/e1.png");
        portrait("z1_e2.pxportrait", "L/body1.png", "L/e2.png");
        portrait("z2_e1.pxportrait", "L/body2.png", "L/e1.png");
        portrait("z2_e2.pxportrait", "L/body2.png", "L/e2.png");
        px::io::VFS faceVfs;
        faceVfs.MountDirectory(root.string());
        px::graphics::AssetCache faceAssets(nullptr, faceVfs);
        px::graphics::Renderer2D faceRenderer(nullptr, faceAssets);
        px::vn::Stage faceStage(faceRenderer, faceAssets);
        px::vn::Dialogue faceDialogue;
        px::vn::VariableStore faceVariables;
        px::vn::Backlog faceBacklog;
        px::vn::VM faceVm(faceVfs, audio, faceStage, faceDialogue, faceVariables, faceBacklog);
        const std::string table =
            R"([{"base":"L/body1.png","sprite":"P/z1_e2.pxportrait","expression":"e2"},)"
            R"({"base":"L/body2.png","sprite":"P/z2_e2.pxportrait","expression":"e2b"}])";
        for (const std::string body : {"z1", "z2"}) {
            assert(faceVm.LoadCompiledProgram(Compile({
                Operation("show", "showCharacter", {{"character", "hero"},
                    {"sprite", "P/" + body + "_e1.pxportrait"}, {"position", "1"}, {"x", "12"}}),
                Operation("face", "showCharacter", {{"character", "hero"}, {"faces", table}}),
                Operation("line", "narration", {{"text", "ok"}}),
            }), path));
            assert(faceStage.CharacterImage("hero") == "P/" + body + "_e2.pxportrait");
            const auto placement = faceStage.FindCharacterPlacement("hero");
            assert(placement && placement->slot == 1 && placement->offsetX == 12.0f);
        }
        // A body the table does not know keeps the current image.
        assert(faceVm.LoadCompiledProgram(Compile({
            Operation("show", "showCharacter", {{"character", "hero"}, {"sprite", "P/z1_e1.pxportrait"}}),
            Operation("face", "showCharacter", {{"character", "hero"}, {"faces",
                R"([{"base":"L/other.png","sprite":"P/z2_e2.pxportrait"}])"}}),
            Operation("line", "narration", {{"text", "ok"}}),
        }), path));
        assert(faceStage.CharacterImage("hero") == "P/z1_e1.pxportrait");
        px::sdk::RuntimeIrDocument badFaces;
        badFaces.documentId = "bad-faces";
        badFaces.operations = {Operation("face", "showCharacter", {{"character", "hero"}, {"faces", "{}"}})};
        assert(!px::CompileRuntimeIr(badFaces).errors.empty());
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    // [credits]: the roll runs for its duration on the Stage; a click ends it
    // unless skippable=false, and a save made during it resumes after it.
    {
        const auto credits = [](const std::string& skippable) {
            return Compile({
                Operation("roll", "timeline", {{"mode", "credits"}, {"duration", "2s"},
                    {"skippable", skippable}, {"items",
                    R"([{"text":"Staff","heading":true},{"text":""},{"text":"Owen"},{"image":"Assets/logo.png"}])"}}),
                Operation("after", "narration", {{"text", "fin"}}),
            });
        };
        auto program = credits("true");
        const auto* items = program.code.front().FindTyped("items");
        assert(program.code.front().type == "credits" && items && items->AsArray() &&
               items->AsArray()->size() == 4 && program.code.front().Get("ms") == "2000");
        assert(vm.LoadCompiledProgram(std::move(program), path));
        assert(vm.State() == px::vn::VMState::WaitingTimer && stage.CreditsActive());
        vm.OnAdvance();
        assert(!stage.CreditsActive() && dialogue.State().fullText == "fin");

        vm.Update(10'000, 0.0f);
        assert(vm.LoadCompiledProgram(credits("false"), path));
        vm.OnAdvance();
        assert(vm.State() == px::vn::VMState::WaitingTimer && stage.CreditsActive());
        const auto saved = vm.CaptureState();
        vm.Update(11'000, 1.0f);
        assert(vm.State() == px::vn::VMState::WaitingTimer && stage.CreditsActive());
        vm.Update(12'000, 1.0f);
        assert(!stage.CreditsActive() && dialogue.State().fullText == "fin");

        assert(vm.RestoreCompiledState(saved, credits("false"), 20'000));
        assert(vm.State() == px::vn::VMState::WaitingTimer);
        vm.Update(20'000, 0.0f);
        assert(dialogue.State().fullText == "fin");

        px::sdk::RuntimeIrDocument badCredits;
        badCredits.documentId = "bad-credits";
        badCredits.operations = {Operation("roll", "timeline", {{"mode", "credits"}, {"items", "[1]"}})};
        assert(!px::CompileRuntimeIr(badCredits).errors.empty());
    }

    // [set x = expression]: evaluated when it runs; the variable's type
    // decides what it may hold, and a failure leaves it unchanged.
    {
        const auto setTo = [](const std::string& name, const std::string& type,
                              const std::string& expression) {
            std::unordered_map<std::string, std::string> arguments{
                {"name", name}, {"expression", expression}, {"scope", "session"}};
            if (!type.empty()) arguments["type"] = type;
            return Operation("set-" + name, "setVariable", std::move(arguments));
        };
        const std::string goldPlusTwice =
            R"({"kind":"binary","op":"add","left":{"kind":"variable","name":"gold"},)"
            R"("right":{"kind":"binary","op":"multiply","left":{"kind":"variable","name":"bonus"},)"
            R"("right":{"kind":"literal","value":2}}})";
        const auto run = [&](std::vector<px::sdk::RuntimeIrOperation> operations) {
            operations.push_back(Operation("line", "narration", {{"text", "ok"}}));
            assert(vm.LoadCompiledProgram(Compile(std::move(operations)), path));
        };
        variables.SetValue("gold", px::vn::Value(std::int64_t{10}));
        variables.SetValue("bonus", px::vn::Value(std::int64_t{3}));
        run({setTo("gold", "integer", goldPlusTwice)});
        assert(variables.GetValue("gold")->TryGet<std::int64_t>() &&
               *variables.GetValue("gold")->TryGet<std::int64_t>() == 16);
        // An integer variable takes 4.0 as 4, refuses 16 / 3, and a division
        // by zero leaves the value as it was.
        const auto divide = [](const int by) {
            return R"({"kind":"binary","op":"divide","left":{"kind":"variable","name":"gold"},)"
                   R"("right":{"kind":"literal","value":)" + std::to_string(by) + "}}";
        };
        run({setTo("gold", "integer", divide(4))});
        assert(*variables.GetValue("gold")->TryGet<std::int64_t>() == 4);
        run({setTo("gold", "integer", divide(3))});
        assert(*variables.GetValue("gold")->TryGet<std::int64_t>() == 4);
        run({setTo("gold", "integer", divide(0))});
        assert(*variables.GetValue("gold")->TryGet<std::int64_t>() == 4);
        // A number variable takes an integer result as a number; strings join.
        run({setTo("ratio", "number", R"({"kind":"variable","name":"gold"})")});
        assert(variables.GetValue("ratio")->TryGet<double>() &&
               *variables.GetValue("ratio")->TryGet<double>() == 4.0);
        variables.SetValue("first", px::vn::Value(std::string("湊")));
        run({setTo("title", "string",
                   R"({"kind":"binary","op":"add","left":{"kind":"variable","name":"first"},)"
                   R"("right":{"kind":"literal","value":"さん"}})")});
        assert(*variables.GetValue("title")->TryGet<std::string>() == "湊さん");
        // floor/ceil/round/abs/min/max.
        run({setTo("gold", "integer",
                   R"({"kind":"call","name":"round","arguments":[{"kind":"literal","value":2.5}]})")});
        assert(*variables.GetValue("gold")->TryGet<std::int64_t>() == 3);
        run({setTo("gold", "integer",
                   R"({"kind":"call","name":"max","arguments":[{"kind":"literal","value":-4},)"
                   R"({"kind":"call","name":"abs","arguments":[{"kind":"literal","value":-7}]},)"
                   R"({"kind":"call","name":"floor","arguments":[{"kind":"literal","value":6.9}]}]})")});
        assert(*variables.GetValue("gold")->TryGet<std::int64_t>() == 7);
        // A Player compiles an unknown function or kind as an error.
        px::sdk::RuntimeIrDocument badSet;
        badSet.documentId = "bad-set";
        badSet.operations = {setTo("gold", "integer",
            R"({"kind":"call","name":"dice","arguments":[]})")};
        assert(!px::CompileRuntimeIr(badSet).errors.empty());
    }

    // random() and chance() draw from the VM's generator: the same state
    // gives the same values, so a load or rollback repeats the draw.
    {
        const std::string roll =
            R"({"kind":"call","name":"random","arguments":[{"kind":"literal","value":1},{"kind":"literal","value":6}]})";
        const auto dice = [&] {
            return Compile({
                Operation("roll", "setVariable", {{"name", "dice"}, {"expression", roll},
                    {"scope", "session"}, {"type", "integer"}}),
                Operation("first", "narration", {{"text", "{dice}"}}),
                Operation("roll-again", "setVariable", {{"name", "dice"}, {"expression", roll},
                    {"scope", "session"}, {"type", "integer"}}),
                Operation("lucky", "setVariable", {{"name", "lucky"}, {"expression",
                    R"({"kind":"call","name":"chance","arguments":[{"kind":"literal","value":50}]})"},
                    {"scope", "session"}, {"type", "boolean"}}),
                Operation("second", "narration", {{"text", "{dice}"}}),
            });
        };
        vm.SeedRandom(42);
        assert(vm.LoadCompiledProgram(dice(), path));
        const auto first = *variables.GetValue("dice")->TryGet<std::int64_t>();
        assert(first >= 1 && first <= 6 && dialogue.State().fullText == std::to_string(first));
        // A checkpoint at the first line (what rollback keeps).
        const auto checkpoint = vm.CaptureState();
        assert(checkpoint.randomState.has_value());
        dialogue.ShowAll();
        vm.OnAdvance();
        const auto second = *variables.GetValue("dice")->TryGet<std::int64_t>();
        const bool lucky = *variables.GetValue("lucky")->TryGet<bool>();
        assert(dialogue.State().fullText == std::to_string(second));
        // Roll back to the first line and advance again: the same values.
        for (int attempt = 0; attempt < 3; ++attempt) {
            variables.SetValue("dice", px::vn::Value(std::int64_t{first}));
            assert(vm.RestoreCompiledState(checkpoint, dice(), 0));
            assert(vm.State() == px::vn::VMState::WaitingClick);
            dialogue.ShowAll();
            vm.OnAdvance();
            assert(*variables.GetValue("dice")->TryGet<std::int64_t>() == second);
            assert(*variables.GetValue("lucky")->TryGet<bool>() == lucky);
        }
        // A checkpoint from before the first draw restores the generator
        // there, so the draw repeats too.
        vm.SeedRandom(7);
        assert(vm.LoadCompiledProgram(Compile({
            Operation("before", "narration", {{"text", "before"}}),
            Operation("roll", "setVariable", {{"name", "dice"}, {"expression", roll},
                {"scope", "session"}, {"type", "integer"}}),
            Operation("after", "narration", {{"text", "{dice}"}}),
        }), path));
        // A Story that can draw keeps the generator in every checkpoint,
        // before its first draw too.
        const auto untouched = vm.CaptureState();
        assert(untouched.randomState && *untouched.randomState == 7);
        dialogue.ShowAll();
        vm.OnAdvance();
        const std::string drawn = dialogue.State().fullText;
        assert(vm.RestoreCompiledState(untouched, Compile({
            Operation("before", "narration", {{"text", "before"}}),
            Operation("roll", "setVariable", {{"name", "dice"}, {"expression", roll},
                {"scope", "session"}, {"type", "integer"}}),
            Operation("after", "narration", {{"text", "{dice}"}}),
        }), 0));
        dialogue.ShowAll();
        vm.OnAdvance();
        assert(dialogue.State().fullText == drawn);
        // Many rolls stay in range and reach every face.
        std::set<std::int64_t> faces;
        for (int index = 0; index < 200; ++index) {
            assert(vm.LoadCompiledProgram(dice(), path));
            const auto value = *variables.GetValue("dice")->TryGet<std::int64_t>();
            assert(value >= 1 && value <= 6);
            faces.insert(value);
        }
        assert(faces.size() == 6);
        // random(5, 1) fails at run time; the variable keeps its value.
        variables.SetValue("dice", px::vn::Value(std::int64_t{9}));
        assert(vm.LoadCompiledProgram(Compile({
            Operation("bad", "setVariable", {{"name", "dice"}, {"type", "integer"}, {"expression",
                R"({"kind":"call","name":"random","arguments":[{"kind":"literal","value":5},{"kind":"literal","value":1}]})"}}),
            Operation("line", "narration", {{"text", "ok"}}),
        }), path));
        assert(*variables.GetValue("dice")->TryGet<std::int64_t>() == 9);
    }

    // Timed choices: the countdown runs on the frame time the host passes,
    // takes the default when it runs out, and is saved with the choice.
    {
        const auto timed = [](const std::string& option) {
            std::unordered_map<std::string, std::string> first{{"text", "A"}, {"target", "a"},
                {"timeout", "2s"}, {"timeoutTarget", "late"}};
            if (!option.empty()) first["timeoutOption"] = option;
            return Compile({
                Operation("pick-a", "choiceOption", std::move(first)),
                Operation("pick-b", "choiceOption", {{"text", "B"}, {"target", "b"}}),
                Operation("a", "label", {{"target", "a"}}),
                Operation("a-line", "narration", {{"text", "chose A"}}),
                Operation("end-a", "endStory"),
                Operation("b", "label", {{"target", "b"}}),
                Operation("b-line", "narration", {{"text", "chose B"}}),
                Operation("end-b", "endStory"),
                Operation("late", "label", {{"target", "late"}}),
                Operation("late-line", "narration", {{"text", "too late"}}),
            });
        };
        assert(vm.LoadCompiledProgram(timed("2"), path));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer());
        assert(vm.ChoiceTimer()->totalMs == 2000 && vm.ChoiceTimer()->choice == 1);
        vm.Update(0, 1.0f);
        assert(vm.ChoiceTimer()->remainingMs == 1750);  // one frame counts at most 250 ms
        for (int frame = 0; frame < 6; ++frame) vm.Update(0, 0.25f);
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer()->remainingMs == 250);
        // A save while the choice is up keeps the time it has left.
        const auto saved = vm.CaptureState();
        assert(saved.choiceTimeout && saved.choiceTimeout->remainingMs == 250);
        vm.Update(0, 0.25f);
        assert(dialogue.State().fullText == "chose B" && !vm.ChoiceTimer());
        assert(backlog.Entries().back().text == "chose B" && backlog.Entries().end()[-2].isChoice);
        // Loaded, it has at least kChoiceTimeoutAfterLoadMs left.
        assert(vm.RestoreCompiledState(saved, timed("2"), 0));
        assert(vm.State() == px::vn::VMState::WaitingChoice &&
               vm.ChoiceTimer()->remainingMs == px::vn::kChoiceTimeoutAfterLoadMs);
        // Turned off (player setting), the choice waits; a pick still works.
        vm.SetChoiceTimeoutsEnabled(false);
        for (int frame = 0; frame < 20; ++frame) vm.Update(0, 0.25f);
        assert(vm.State() == px::vn::VMState::WaitingChoice);
        vm.SetChoiceTimeoutsEnabled(true);
        vm.SelectChoice(0);
        assert(dialogue.State().fullText == "chose A");
        // default= a label: running out goes there without choosing.
        assert(vm.LoadCompiledProgram(timed(""), path));
        const auto choicesBefore = backlog.Entries().size();
        for (int frame = 0; frame < 8; ++frame) vm.Update(0, 0.25f);
        assert(dialogue.State().fullText == "too late");
        assert(backlog.Entries().size() == choicesBefore + 1 && !backlog.Entries().back().isChoice);
        // An adapter refuses a timeout without a target.
        px::sdk::RuntimeIrDocument badTimeout;
        badTimeout.documentId = "bad-timeout";
        badTimeout.operations = {Operation("pick", "choiceOption",
            {{"text", "A"}, {"target", "a"}, {"timeout", "2s"}})};
        assert(!px::CompileRuntimeIr(badTimeout).errors.empty());
    }

    // else=disabled: a false option is shown greyed out with its reason and
    // cannot be picked; when nothing can be picked the story goes on.
    {
        const auto greyed = [](const int affection) {
            return Compile({
                SetAffection(affection),
                Operation("confess", "choiceOption", {{"text", "告白する"}, {"target", "confess"},
                    {"condition", Greater("affection", 3)}, {"else", "disabled"}, {"reason", "まだ早い"}}),
                Operation("walk", "choiceOption", {{"text", "散歩する"}, {"target", "walk"},
                    {"condition", Greater("affection", -1)}, {"else", "disabled"}}),
                Operation("after", "narration", {{"text", "after"}}),
                Operation("confess-label", "label", {{"target", "confess"}}),
                Operation("confess-line", "narration", {{"text", "好きです。"}}),
                Operation("end", "endStory"),
                Operation("walk-label", "label", {{"target", "walk"}}),
                Operation("walk-line", "narration", {{"text", "歩こう。"}}),
            });
        };
        assert(vm.LoadCompiledProgram(greyed(1), path));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.Choices().size() == 2);
        assert(vm.Choices()[0].disabled && vm.Choices()[0].reason == "まだ早い");
        assert(!vm.Choices()[1].disabled);
        // Saved and loaded as they are.
        const auto saved = vm.CaptureState();
        assert(saved.choices[0].disabled && saved.choices[0].reason == "まだ早い");
        vm.SelectChoice(0);
        assert(vm.State() == px::vn::VMState::WaitingChoice);
        vm.SelectChoice(1);
        assert(dialogue.State().fullText == "歩こう。");
        // Every option greyed out: the story goes on after the choice.
        assert(vm.LoadCompiledProgram(greyed(-5), path));
        assert(vm.State() == px::vn::VMState::WaitingClick && dialogue.State().fullText == "after");
    }

    // [while]: the SDK's lowering (label, condition, jump back) runs on the
    // existing operations; an endless one is stopped and named by its line.
    {
        const auto loop = [](const std::string& condition, const bool body) {
            std::vector<px::sdk::RuntimeIrOperation> operations{
                Operation("w/while", "label", {{"target", "loop.top"}}),
                Operation("w", "condition", {{"expression", condition}}),
                Operation("add", "setVariable", {{"name", "affection"}, {"add", "1"}, {"scope", "session"}}),
            };
            operations.front().sourceLine = 7;
            if (body) operations.push_back(Operation("line", "narration", {{"text", "{affection}"}}));
            operations.push_back(Operation("e", "jump", {{"target", "loop.top"}}));
            operations.push_back(Operation("e/endwhile", "endCondition"));
            operations.push_back(Operation("e/break", "label", {{"target", "loop.end"}}));
            operations.push_back(Operation("after", "narration", {{"text", "after"}}));
            return Compile(std::move(operations));
        };
        variables.SetValue("affection", px::vn::Value(std::int64_t{0}));
        assert(vm.LoadCompiledProgram(loop(R"({"kind":"binary","op":"less","left":{"kind":"variable","name":"affection"},"right":{"kind":"literal","value":3}})", true), path));
        std::vector<std::string> shown{dialogue.State().fullText};
        for (int step = 0; step < 4; ++step) {
            dialogue.ShowAll();
            vm.OnAdvance();
            shown.push_back(dialogue.State().fullText);
        }
        assert((shown == std::vector<std::string>{"1", "2", "3", "after", "after"}));

        px::vn::VMConfig small = vm.Config();
        small.maxInstructionsPerTick = 100;
        small.maxInstructionsWithoutYield = 2'000;
        vm.SetConfig(small);
        std::vector<px::diag::Diagnostic> reported;
        px::diag::Global().SetListener([&reported](const px::diag::Diagnostic& diagnostic) {
            reported.push_back(diagnostic);
        });
        (void)vm.LoadCompiledProgram(loop(R"({"kind":"literal","value":true})", false), path);
        for (int frame = 0; frame < 100 && vm.State() != px::vn::VMState::Finished; ++frame)
            vm.Update(0, 0.016f);
        px::diag::Global().SetListener({});
        assert(vm.State() == px::vn::VMState::Finished);
        const auto stopped = std::ranges::find_if(reported, [](const auto& diagnostic) {
            return diagnostic.code == "PXRUNTIME7311";
        });
        assert(stopped != reported.end() && stopped->source.line == 7 &&
               stopped->message.find("loop starting at line 7") != std::string::npos);
        small.maxInstructionsPerTick = 10'000;
        small.maxInstructionsWithoutYield = 1'000'000;
        vm.SetConfig(small);
    }

    // Review fixes: timed choice rules, holds, loads, labels, replay, random.
    {
        const std::string false_ = R"({"kind":"literal","value":false})";
        // `options`: (text, condition or "", greyed) per option; the first
        // carries the timeout with default option 1 or a label.
        const auto timedChoice = [&](const bool firstLocked, const bool secondLocked, const std::string& option,
                                     const bool labelBetween = false) {
            std::unordered_map<std::string, std::string> first{{"text", "A"}, {"target", "a"},
                {"timeout", "2s"}, {"timeoutTarget", option.empty() ? "late" : "a"}};
            if (!option.empty()) first["timeoutOption"] = option;
            if (firstLocked) { first["condition"] = false_; first["else"] = "disabled"; first["reason"] = "locked"; }
            std::unordered_map<std::string, std::string> second{{"text", "B"}, {"target", "b"}};
            if (secondLocked) { second["condition"] = false_; second["else"] = "disabled"; }
            std::vector<px::sdk::RuntimeIrOperation> operations{Operation("pick-a", "choiceOption", std::move(first))};
            if (labelBetween) {
                operations.push_back(Operation("between", "label", {{"target", "between"}}));
                operations.push_back(Operation("pick-c", "choiceOption", {{"text", "C"}, {"target", "b"},
                    {"timeout", "9s"}, {"timeoutTarget", "late"}}));
            }
            operations.push_back(Operation("pick-b", "choiceOption", std::move(second)));
            for (auto&& operation : std::vector<px::sdk::RuntimeIrOperation>{
                     Operation("after", "narration", {{"text", "after"}}),
                     Operation("end-after", "endStory"),
                     Operation("a", "label", {{"target", "a"}}), Operation("a-line", "narration", {{"text", "chose A"}}),
                     Operation("end-a", "endStory"),
                     Operation("b", "label", {{"target", "b"}}), Operation("b-line", "narration", {{"text", "chose B"}}),
                     Operation("end-b", "endStory"),
                     Operation("late", "label", {{"target", "late"}}),
                     Operation("late-line", "narration", {{"text", "too late"}})})
                operations.push_back(std::move(operation));
            return Compile(std::move(operations));
        };
        const auto runOut = [&] {
            for (int frame = 0; frame < 12 && vm.State() == px::vn::VMState::WaitingChoice; ++frame)
                vm.Update(0, 0.25f);
        };
        // A locked default option is not taken: the story goes on after the choice.
        assert(vm.LoadCompiledProgram(timedChoice(true, false, "1"), path));
        assert(vm.Choices()[0].disabled && vm.ChoiceTimer()->option && vm.ChoiceTimer()->choice == -1);
        runOut();
        assert(dialogue.State().fullText == "after");
        // Every option greyed out: a timed choice stays up, then applies its rule.
        assert(vm.LoadCompiledProgram(timedChoice(true, true, "1"), path));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer());
        runOut();
        assert(dialogue.State().fullText == "after");
        assert(vm.LoadCompiledProgram(timedChoice(true, true, ""), path));
        runOut();
        assert(dialogue.State().fullText == "too late");
        // ...unless timed choices are off: then it is passed by, as untimed.
        vm.SetChoiceTimeoutsEnabled(false);
        assert(vm.LoadCompiledProgram(timedChoice(true, true, "1"), path));
        assert(dialogue.State().fullText == "after");
        vm.SetChoiceTimeoutsEnabled(true);

        // Held (unfocused, backgrounded): nothing counts; the first frame
        // after the hold is not counted either.
        assert(vm.LoadCompiledProgram(timedChoice(false, false, "2"), path));
        vm.SetChoiceTimeoutHeld(true);
        for (int frame = 0; frame < 40; ++frame) vm.Update(0, 0.25f);
        assert(vm.ChoiceTimer()->remainingMs == 2000);
        vm.SetChoiceTimeoutHeld(false);
        vm.Update(0, 0.25f);
        assert(vm.ChoiceTimer()->remainingMs == 2000);
        vm.Update(0, 0.25f);
        assert(vm.ChoiceTimer()->remainingMs == 1750);

        // A load with little time left gives at least 1.5 s, and its first
        // frame does not count.
        auto saved = vm.CaptureState();
        saved.choiceTimeout->remainingMs = 100;
        assert(vm.RestoreCompiledState(saved, timedChoice(false, false, "2"), 0));
        assert(vm.ChoiceTimer()->remainingMs == px::vn::kChoiceTimeoutAfterLoadMs);
        vm.Update(0, 0.25f);
        assert(vm.ChoiceTimer()->remainingMs == px::vn::kChoiceTimeoutAfterLoadMs);

        // A Story label between two choice blocks keeps them apart, and the
        // second block keeps its own timeout.
        assert(vm.LoadCompiledProgram(timedChoice(false, false, "2", true), path));
        assert(vm.Choices().size() == 1 && vm.Choices()[0].text == "A");
        assert(vm.RestartAtLabel("@between"));
        assert(vm.Choices().size() == 2 && vm.ChoiceTimer() && vm.ChoiceTimer()->totalMs == 9000);

        // The timeout hook, and a replayed path: -1 is a timed choice that
        // ran out; a greyed-out index is refused.
        int timeouts = 0;
        vm.SetChoiceTimeoutHook([&timeouts] { ++timeouts; });
        assert(vm.LoadCompiledProgram(timedChoice(false, false, ""), path));
        runOut();
        assert(timeouts == 1 && dialogue.State().fullText == "too late");
        vm.SetChoiceTimeoutHook({});
        const auto program = timedChoice(true, false, "");
        const int lateLine = static_cast<int>(std::ranges::find_if(program.code, [](const auto& command) {
            return command.sourceId == "late-line";
        }) - program.code.begin());
        assert(vm.LoadCompiledProgramAt(program, path, lateLine) == px::vn::ProgramSeekStatus::ChoicePathRequired);
        const std::vector<int> timedOut{px::vn::kChoiceTimedOut};
        assert(vm.LoadCompiledProgramAt(timedChoice(true, false, ""), path, lateLine) ==
               px::vn::ProgramSeekStatus::ChoicePathRequired);
        assert(vm.RestartAt(0, false));
        assert(vm.ReplayCompiledProgramAt(lateLine, timedOut) == px::vn::ProgramSeekStatus::Applied);
        const int aLine = static_cast<int>(std::ranges::find_if(program.code, [](const auto& command) {
            return command.sourceId == "a-line";
        }) - program.code.begin());
        const std::vector<int> locked{0};
        assert(vm.RestartAt(0, false));
        assert(vm.ReplayCompiledProgramAt(aLine, locked) == px::vn::ProgramSeekStatus::ChoicePathRequired);

        // A Story that can draw saves its generator from the start, and a
        // patch that shows the choices again draws nothing.
        const std::string coin = R"({"kind":"call","name":"chance","arguments":[{"kind":"literal","value":50}]})";
        const auto coinChoice = [&] {
            return Compile({
                Operation("line", "narration", {{"text", "toss"}}),
                Operation("heads", "choiceOption", {{"text", "H"}, {"target", "h"}, {"condition", coin}}),
                Operation("tails", "choiceOption", {{"text", "T"}, {"target", "h"}}),
                Operation("h", "label", {{"target", "h"}}),
            });
        };
        auto drawing = coinChoice();
        px::vn::LinkProgram(drawing);
        auto plain = Compile({Operation("x", "narration", {{"text", "x"}})});
        px::vn::LinkProgram(plain);
        assert(drawing.usesRandom && !plain.usesRandom);
        vm.SeedRandom(5);
        assert(vm.LoadCompiledProgram(std::move(drawing), path));
        const auto beforeDraw = vm.CaptureState();
        assert(beforeDraw.randomState && *beforeDraw.randomState == 5);
        dialogue.ShowAll();
        vm.OnAdvance();
        assert(vm.State() == px::vn::VMState::WaitingChoice);
        const auto drawn = vm.RandomState();
        assert(vm.PatchCompiledProgram(coinChoice(), path) == px::vn::ProgramPatchStatus::Applied);
        assert(vm.RandomState() == drawn);
    }

    // Checked arithmetic: overflow is the expression error, x % -1 is 0, and
    // min()/max() compare whole numbers exactly.
    {
        const auto evaluate = [&](const std::string& encoded) {
            const auto program = Compile({Operation("c", "condition", {{"expression", encoded}}),
                                          Operation("e", "endCondition")});
            const auto parsed = px::vn::ExpressionFromValue(*program.code.front().FindTyped("expression"));
            assert(parsed);
            px::vn::VariableStore none;
            return none.Evaluate(parsed.Value());
        };
        const auto literal = [](const std::string& value) { return R"({"kind":"literal","value":)" + value + "}"; };
        const auto binary = [&](const std::string& op, const std::string& left, const std::string& right) {
            return R"({"kind":"binary","op":")" + op + R"(","left":)" + literal(left) + R"(,"right":)" + literal(right) + "}";
        };
        const auto overflow = evaluate(binary("add", "9223372036854775807", "1"));
        assert(!overflow && overflow.Diagnostics().front().code == "PXEXPR7207");
        assert(!evaluate(binary("multiply", "4611686018427387904", "2")));
        assert(!evaluate(binary("subtract", "-9223372036854775807", "2")));
        const auto modulo = evaluate(binary("modulo", "-9223372036854775808", "-1"));
        assert(modulo && *modulo.Value().TryGet<std::int64_t>() == 0);
        const auto biggest = evaluate(R"({"kind":"call","name":"max","arguments":[)" + literal("9007199254740993") +
                                      "," + literal("9007199254740992") + "]}");
        assert(biggest && *biggest.Value().TryGet<std::int64_t>() == 9007199254740993LL);
    }

    // After a game update, a saved countdown reads its default label again;
    // one whose label is gone (or whose choice lost its timeout) is dropped.
    {
        const auto version = [](const std::string& late) {
            std::unordered_map<std::string, std::string> first{{"text", "A"}, {"target", "a"}};
            if (!late.empty()) { first["timeout"] = "5s"; first["timeoutTarget"] = late; }
            return Compile({
                Operation("pick-a", "choiceOption", std::move(first)),
                Operation("pick-b", "choiceOption", {{"text", "B"}, {"target", "a"}}),
                Operation("a", "label", {{"target", "a"}}),
                Operation("a-line", "narration", {{"text", "A"}}),
                Operation("late-label", "label", {{"target", late.empty() ? "unused" : late}}),
                Operation("late-line", "narration", {{"text", "late"}}),
            });
        };
        const auto saveAt = [&](const std::string& oldLate) {
            px::progress::SaveSnapshot save;
            save.anchor.runtimeDocumentId = "story-syntax";
            save.anchor.sourceId = "pick-a";
            save.anchor.operationId = "pick-a";
            save.vm.state = px::vn::VMState::WaitingChoice;
            save.vm.choices = {{"A", "@a", "pick-a", "pick-a"}, {"B", "@a", "pick-b", "pick-b"}};
            save.vm.choiceTimeout = px::vn::ChoiceTimeout{5000, 3000, -1, "@" + oldLate, false};
            return save;
        };
        // Restored as the session restores it: the choice is asked again
        // from the program that runs now.
        const auto load = [&](px::progress::SaveSnapshot save, const px::vn::Program& program) {
            save.vm.scriptPath = path;
            (void)px::progress::PlaceSaveInProgram(program, save);
            assert(vm.RestoreCompiledState(save.vm, program, 0));
            vm.RefreshPendingChoice();
        };
        load(saveAt("late"), version("too_late"));
        assert(vm.State() == px::vn::VMState::WaitingChoice && vm.ChoiceTimer() &&
               vm.ChoiceTimer()->target == "@too_late" && vm.ChoiceTimer()->remainingMs == 3000);
        load(saveAt("late"), version(""));
        assert(vm.State() == px::vn::VMState::WaitingChoice && !vm.ChoiceTimer() && vm.Choices().size() == 2);
    }

    // A seek through a loop that shows a line a hundred times still arrives:
    // its budget is not tied to the program's length.
    {
        const auto counted = Compile({
            Operation("w/while", "label", {{"target", "seek.top"}}),
            Operation("w", "condition", {{"expression",
                R"({"kind":"binary","op":"less","left":{"kind":"variable","name":"laps"},"right":{"kind":"literal","value":100}})"}}),
            Operation("lap", "setVariable", {{"name", "laps"}, {"add", "1"}, {"scope", "session"}}),
            Operation("line", "narration", {{"text", "lap {laps}"}}),
            Operation("e", "jump", {{"target", "seek.top"}}),
            Operation("e/endwhile", "endCondition"),
            Operation("e/break", "label", {{"target", "seek.end"}}),
            Operation("after", "narration", {{"text", "done"}}),
        });
        const int target = static_cast<int>(std::ranges::find_if(counted.code, [](const auto& command) {
            return command.sourceId == "after";
        }) - counted.code.begin());
        variables.SetValue("laps", px::vn::Value(std::int64_t{0}));
        assert(vm.LoadCompiledProgramAt(counted, path, target) == px::vn::ProgramSeekStatus::Applied);
        assert(*variables.GetValue("laps")->TryGet<std::int64_t>() == 100);
    }

    // Names in any language: labels, variables and {name} in text work as
    // ASCII ones do, and a save keeps the variable by its name.
    {
        const auto unicode = Compile({
            Operation("set", "setVariable", {{"name", "好感度"}, {"value", "3"},
                {"scope", "session"}, {"type", "integer"}}),
            Operation("go", "jump", {{"target", "公園"}}),
            Operation("skipped", "narration", {{"text", "never"}}),
            Operation("park", "label", {{"target", "公園"}}),
            Operation("line", "narration", {{"text", "好感度は{好感度}。{笑}"}}),
            Operation("after", "narration", {{"text", "{nobody}fin"}}),
        });
        variables.Reset(false);
        assert(vm.LoadCompiledProgram(unicode, path));
        // A name in another script that no variable has stays text.
        assert(dialogue.State().fullText == "好感度は3。{笑}");
        assert(vm.RestartAtLabel("@公園"));
        const auto saved = vm.CaptureState();
        variables.SetValue("好感度", px::vn::Value(std::int64_t{7}));
        assert(vm.RestoreCompiledState(saved, unicode, 0));
        vm.OnAdvance();
        vm.OnAdvance();
        // A name no variable has is shown as written, in any script.
        assert(dialogue.State().fullText == "{nobody}fin");
        assert(variables.Substitute("{好感度}点") == "7点");
    }

    // [w] inside a line, [nw], [extend] and [wait] without a time.
    {
        // The typewriter rests at a [w]; a click goes on; a click while it
        // types shows the text up to the wait, never past it.
        px::vn::Dialogue local;
        local.SetText("", "AB[w]CD[w]EF", 10, {}, {});
        local.Update(1);
        local.Update(1000);
        assert(local.State().displayText == "AB" && local.Held() && local.Finished());
        assert(local.State().fullText == "ABCDEF");
        assert(local.Continue() && !local.Finished());
        local.ShowAll();
        assert(local.State().displayText == "ABCD" && local.Held());
        assert(local.Continue());
        local.Update(2000);
        local.Update(3000);
        assert(local.State().displayText == "ABCDEF" && local.Finished() && !local.Held());
        assert(!local.Continue());
        // Instant text speed shows up to each wait at once.
        local.SetText("", "[w]X[w]Y", 0, {}, {});
        assert(local.State().displayText.empty() && local.Held());
        assert(local.Continue() && local.State().displayText == "X" && local.Held());
        assert(local.Continue() && local.State().displayText == "XY" && !local.Held());
        // A [w] at the very end is the line's own end.
        local.SetText("", "Z[w]", 0, {}, {});
        assert(local.State().clickStops.empty() && !local.Held());

        const auto line = [](std::string id, std::string text, bool extend = false) {
            std::unordered_map<std::string, std::string> arguments{{"text", std::move(text)}};
            if (extend) arguments["extend"] = "true";
            return Operation(std::move(id), "narration", std::move(arguments));
        };
        const auto program = Compile({
            Operation("speaker", "dialogue", {{"speaker", "Aoi"}, {"text", "Wait[w] for it"}}),
            line("more", " and then[nw]", true),
            line("again", " more.", true),
            Operation("pause", "wait", {{"click", "true"}}),
            line("fresh", "New message."),
        });
        variables.Reset(false);
        backlog.Clear();
        vm.SetDefaultTextSpeed(0);
        assert(vm.LoadCompiledProgram(program, path));
        assert(vm.State() == px::vn::VMState::WaitingClick && dialogue.Held() &&
               dialogue.State().displayText == "Wait");
        const std::size_t entries = backlog.Entries().size();
        vm.OnAdvance();  // past the [w]: still the same line, no new backlog entry
        assert(vm.State() == px::vn::VMState::WaitingClick && !dialogue.Held() &&
               dialogue.State().displayText == "Wait for it" && backlog.Entries().size() == entries);
        vm.OnAdvance();  // [extend] goes on in the same message with [nw]
        assert(dialogue.State().speaker == "Aoi" && dialogue.State().fullText == "Wait for it and then");
        assert(backlog.Entries().back().continues && backlog.Entries().back().text == " and then" &&
               backlog.Entries().back().speaker == "Aoi");
        // [nw]: the shown line goes on by itself on the next update.
        vm.Update(5000, 0.0f);
        assert(dialogue.State().fullText == "Wait for it and then more." &&
               vm.State() == px::vn::VMState::WaitingClick);

        // A save at the [w] keeps where the reveal rests.
        assert(vm.LoadCompiledProgram(program, path));
        px::progress::SaveSnapshot save;
        save.gameId = "story-syntax";
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "v1";
        save.anchor = {vm.CurrentDocumentId(), vm.CurrentSourceId(), vm.CurrentOperationId()};
        save.scriptPath = path;
        save.vm = vm.CaptureState();
        save.pc = save.vm.pc;
        save.dialogue = dialogue.CaptureState();
        save.backlog = backlog.Entries();
        save.backlog.back().continues = true;
        const auto envelope = px::progress::SerializeSaveEnvelope(save);
        assert(envelope);
        const auto loaded = px::progress::ParseSaveEnvelope(*envelope);
        assert(loaded && loaded->dialogue.state.held && loaded->dialogue.state.clickStops == std::vector<int>{4} &&
               loaded->dialogue.state.stopsPassed == 0 && loaded->backlog.back().continues);
        dialogue.Clear();
        dialogue.RestoreState(loaded->dialogue);
        assert(vm.RestoreCompiledState(loaded->vm, program, 0));
        vm.OnAdvance();
        assert(dialogue.State().displayText == "Wait for it");
        // A line without [w] or [nw] writes the dialogue exactly as before.
        px::progress::SaveSnapshot plain = save;
        plain.dialogue = {};
        for (auto& entry : plain.backlog) entry.continues = false;
        assert(px::progress::SerializeSaveEnvelope(plain)->find("clickStops") == std::string::npos);
        assert(px::progress::SerializeSaveEnvelope(plain)->find("continues") == std::string::npos);

        // Rollback is a state like a save: back to the first part of the message.
        const auto beforeExtend = std::pair{vm.CaptureState(), dialogue.CaptureState()};
        vm.OnAdvance();
        assert(dialogue.State().fullText == "Wait for it and then");
        assert(vm.RestoreCompiledState(beforeExtend.first, program, 0));
        dialogue.RestoreState(beforeExtend.second);
        assert(dialogue.State().fullText == "Wait for it");

        // [wait] without a time waits for a click and keeps the message.
        assert(vm.RestartAt(static_cast<int>(std::ranges::find_if(program.code, [](const auto& command) {
            return command.sourceId == "pause";
        }) - program.code.begin())));
        assert(vm.State() == px::vn::VMState::WaitingClick);
        vm.OnAdvance();
        assert(dialogue.State().fullText == "New message.");
        vm.SetDefaultTextSpeed(28);
    }

    // Options with a body (the SDK's lowering: each option goes to its
    // body's hidden label, the body ends in a jump on): one that sets
    // something and goes to a label, and one that goes on after the block.
    {
        const std::string addOne =
            R"({"kind":"binary","op":"add","left":{"kind":"variable","name":"x"},"right":{"kind":"literal","value":1}})";
        const auto program = [&](const bool timed) {
            std::unordered_map<std::string, std::string> first{{"text", "Park"}, {"target", "pxchoice.a.body"}};
            std::unordered_map<std::string, std::string> second{{"text", "Stay"}, {"target", "pxchoice.b.body"}};
            if (timed) { first["timeout"] = "1s"; first["timeoutOption"] = "2"; }
            return Compile({
                Operation("a", "choiceOption", std::move(first)),
                Operation("b", "choiceOption", std::move(second)),
                Operation("a/choice-skip", "jump", {{"target", "pxchoice.a.end"}}),
                Operation("a/choice-body", "label", {{"target", "pxchoice.a.body"}}),
                Operation("a1", "setVariable", {{"name", "x"}, {"expression", addOne}, {"scope", "session"}, {"type", "integer"}}),
                Operation("a2", "setVariable", {{"name", "route"}, {"value", "park"}, {"scope", "session"}, {"type", "string"}}),
                Operation("a3", "setVariable", {{"name", "x"}, {"add", "10"}, {"scope", "session"}}),
                Operation("a/choice-body-end", "jump", {{"target", "park"}}),
                Operation("b/choice-body", "label", {{"target", "pxchoice.b.body"}}),
                Operation("b1", "setVariable", {{"name", "route"}, {"value", "home"}, {"scope", "session"}, {"type", "string"}}),
                Operation("b/choice-body-end", "jump", {{"target", "pxchoice.b.end"}}),
                Operation("a/choice-end", "label", {{"target", "pxchoice.a.end"}}),
                Operation("b/choice-end", "label", {{"target", "pxchoice.b.end"}}),
                Operation("after", "narration", {{"text", "after the choice"}}),
                Operation("park", "label", {{"target", "park"}}),
                Operation("there", "narration", {{"text", "at the park"}}),
            });
        };
        const auto untimed = program(false);
        variables.Reset(false);
        variables.SetValue("x", px::vn::Value(std::int64_t{1}));
        assert(vm.LoadCompiledProgram(untimed, path) && vm.State() == px::vn::VMState::WaitingChoice);
        const auto atChoice = vm.CaptureState();
        vm.SelectChoice(0);
        assert(*variables.GetValue("x")->TryGet<std::int64_t>() == 12 &&
               *variables.GetValue("route")->TryGet<std::string>() == "park" &&
               dialogue.State().fullText == "at the park");
        // A save at the choice: picking after loading sets the same.
        variables.SetValue("x", px::vn::Value(std::int64_t{1}));
        assert(vm.RestoreCompiledState(atChoice, untimed, 0) && vm.State() == px::vn::VMState::WaitingChoice);
        vm.SelectChoice(1);
        assert(*variables.GetValue("route")->TryGet<std::string>() == "home" &&
               *variables.GetValue("x")->TryGet<std::int64_t>() == 1 &&
               dialogue.State().fullText == "after the choice");
        // A timed default that names an option without a target takes it.
        assert(vm.LoadCompiledProgram(program(true), path) && vm.ChoiceTimer());
        variables.SetValue("route", px::vn::Value(std::string("")));
        vm.Update(0, 2.0f);
        vm.Update(0, 2.0f);
        vm.Update(0, 2.0f);
        vm.Update(0, 2.0f);
        vm.Update(0, 2.0f);
        assert(*variables.GetValue("route")->TryGet<std::string>() == "home" &&
               dialogue.State().fullText == "after the choice");
    }

    // [[, {{, [u], [s], [link] and [if x]...[/if] inside a line.
    {
        variables.Reset(false);
        variables.SetValue("affection", px::vn::Value(std::int64_t{5}));
        const auto conditional = Compile({
            Operation("line", "narration", {{"text", "a[if=0]B[else]C[/if]d[if=1]E[/if] [[x] {{y}"},
                {"conditions", R"([{"kind":"binary","op":"greater","left":{"kind":"variable","name":"affection"},"right":{"kind":"literal","value":3}},{"kind":"literal","value":false}])"}}),
        });
        vm.SetDefaultTextSpeed(0);
        assert(vm.LoadCompiledProgram(conditional, path));
        assert(dialogue.State().fullText == "aBd [[x] {y}");
        assert(backlog.Entries().back().text == "aBd [[x] {y}");
        assert(px::text::ParseRubyMarkup(dialogue.State().fullText).plain == "aBd [x] {y}");
        variables.SetValue("affection", px::vn::Value(std::int64_t{1}));
        assert(vm.LoadCompiledProgram(conditional, path));
        assert(dialogue.State().fullText == "aCd [[x] {y}");
        vm.SetDefaultTextSpeed(28);
        const auto styled = px::text::ParseRubyMarkup("[u]u[/u][s]s[/s][link=tips:apple]L[/link]");
        assert(styled.plain == "usL" && styled.runs.size() == 3 && styled.runs[0].style.underline &&
               styled.runs[1].style.strike && styled.runs[2].style.link == "tips:apple" &&
               styled.runs[2].style.underline);
        px::sdk::RuntimeIrDocument bad;
        bad.documentId = "bad-conditions";
        bad.operations = {Operation("x", "narration", {{"text", "[if=0]x[/if]"}, {"conditions", "{}"}})};
        assert(!px::CompileRuntimeIr(bad).errors.empty());
    }

    // Lists and tables: the commands' calculations, [for], text, saves.
    {
        const auto call = [](const std::string& name, const std::string& arguments) {
            return R"({"kind":"call","name":")" + name + R"(","arguments":[)" + arguments + "]}";
        };
        const std::string bag = R"({"kind":"variable","name":"bag"})";
        const std::string counts = R"({"kind":"variable","name":"counts"})";
        const auto set = [](std::string id, std::string name, std::string expression, std::string type) {
            return Operation(std::move(id), "setVariable", {{"name", std::move(name)},
                {"expression", std::move(expression)}, {"scope", "session"}, {"type", std::move(type)}});
        };
        const std::string index = R"({"kind":"variable","name":"pxfor.1"})";
        const auto program = Compile({
            set("a1", "bag", call("listAdd", bag + R"(,{"kind":"literal","value":"herb"})"), "list"),
            set("a2", "bag", call("listAdd", bag + R"(,{"kind":"literal","value":"key"})"), "list"),
            set("a3", "bag", call("listAdd", bag + R"(,{"kind":"literal","value":3})"), "list"),
            set("r1", "bag", call("listRemove", bag + R"(,{"kind":"literal","value":"key"})"), "list"),
            set("t1", "counts", call("tableAdd", counts + R"(,{"kind":"literal","value":"talk"},{"kind":"literal","value":1})"), "table"),
            set("t2", "counts", call("tableAdd", counts + R"(,{"kind":"literal","value":"talk"},{"kind":"literal","value":2})"), "table"),
            set("t3", "counts", call("tablePut", counts + R"(,{"kind":"literal","value":"route"},{"kind":"literal","value":"aoi"})"), "table"),
            // [for item in bag]: the SDK's lowering.
            Operation("f/for", "setVariable", {{"name", "pxfor.1"}, {"value", "0"}, {"scope", "session"}, {"type", "integer"}}),
            Operation("f/while", "label", {{"target", "for.top"}}),
            Operation("f", "condition", {{"expression", R"({"kind":"binary","op":"less","left":)" + index +
                R"(,"right":)" + call("count", bag) + "}"}}),
            set("f/next", "pxfor.1", R"({"kind":"binary","op":"add","left":)" + index + R"(,"right":{"kind":"literal","value":1}})", "integer"),
            Operation("f/item", "setVariable", {{"name", "item"}, {"expression", call("item", bag + "," + index)}, {"scope", "session"}}),
            Operation("line", "narration", {{"text", "{item}"}}),
            Operation("e", "jump", {{"target", "for.top"}}),
            Operation("e/endwhile", "endCondition"),
            Operation("e/break", "label", {{"target", "for.end"}}),
            // count(bag) in text is {=0}; {bag.count} is not a name.
            Operation("end", "narration", {{"text", "{bag} / {=0} / {counts} {bag.count}"},
                {"interpolations", "[" + call("count", bag) + "]"}}),
        });
        variables.Reset(false);
        variables.SetValue("bag", px::vn::Value(px::VariantArray{}));
        variables.SetValue("counts", px::vn::Value(px::VariantObject{}));
        vm.SetDefaultTextSpeed(0);
        assert(vm.LoadCompiledProgram(program, path));
        assert(dialogue.State().fullText == "herb");
        // A save in the middle of the loop resumes at the same item.
        const auto atFirst = vm.CaptureState();
        const auto bagThen = variables.GetValue("bag")->Clone();
        const auto indexThen = variables.GetValue("pxfor.1")->Clone();
        vm.OnAdvance();
        assert(dialogue.State().fullText == "3");
        vm.OnAdvance();
        assert(dialogue.State().fullText == "herb, 3 / 2 / route: aoi, talk: 3 {bag.count}");
        assert(vm.RestoreCompiledState(atFirst, program, 0));
        variables.SetValue("pxfor.1", indexThen.Clone());
        vm.OnAdvance();
        assert(dialogue.State().fullText == "3");
        // The list is saved as a list and read back the same.
        px::progress::SaveSnapshot save;
        save.gameId = "lists";
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "v1";
        save.anchor = {vm.CurrentDocumentId(), vm.CurrentSourceId(), vm.CurrentOperationId()};
        save.scriptPath = path;
        save.vm = vm.CaptureState();
        save.typedVariables.emplace("bag", bagThen.Clone());
        save.typedVariables.emplace("counts", variables.GetValue("counts")->Clone());
        const auto loaded = px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(save));
        assert(loaded && loaded->typedVariables.at("bag") == bagThen &&
               loaded->typedVariables.at("counts").AsObject()->at("talk") == px::Variant(std::int64_t{3}));
        // Limits and mistakes leave the variable as it was.
        px::VariantArray full(10'000, px::Variant(std::int64_t{1}));
        variables.SetValue("bag", px::vn::Value(std::move(full)));
        const auto tooMany = Compile({set("x", "bag", call("listAdd", bag + R"(,{"kind":"literal","value":1})"), "list")});
        assert(vm.LoadCompiledProgram(tooMany, path));
        assert(variables.GetValue("bag")->AsArray()->size() == 10'000);
        // [list.add bag pick(pool)] draws from the generator once, both when
        // the item is appended in place and when a full list sends it down
        // the general path (which evaluated the item a second time).
        {
            variables.SetValue("pool", px::vn::Value(px::VariantArray{px::Variant(std::string("a")),
                                                                      px::Variant(std::string("b"))}));
            const std::string picked = call("pick", R"({"kind":"variable","name":"pool"})");
            const auto addPicked = Compile({set("p", "bag", call("listAdd", bag + "," + picked), "list")});
            for (const bool fullList : {true, false}) {
                variables.SetValue("bag", fullList ? px::vn::Value(px::VariantArray(10'000, px::Variant(std::int64_t{1})))
                                                   : px::vn::Value(px::VariantArray{}));
                vm.SeedRandom(42);
                assert(vm.LoadCompiledProgram(addPicked, path));
                assert(vm.RandomState() == 42 + 0x9e3779b97f4a7c15ULL);
                assert(variables.GetValue("bag")->AsArray()->size() == (fullList ? 10'000u : 1u));
            }
        }
        // Building a list with [list.add] is linear: 10,000 adds in a [for]
        // loop's worth of operations took 2.3 s when each copied the list.
        {
            variables.SetValue("bag", px::vn::Value(px::VariantArray{}));
            std::vector<px::sdk::RuntimeIrOperation> adds;
            for (int addIndex = 0; addIndex < 10'000; ++addIndex)
                adds.push_back(set("add" + std::to_string(addIndex), "bag",
                                   call("listAdd", bag + R"(,{"kind":"literal","value":)" + std::to_string(addIndex) + "}"), "list"));
            const auto many = Compile(std::move(adds));
            const auto started = std::chrono::steady_clock::now();
            assert(vm.LoadCompiledProgram(many, path));
            const auto elapsed = std::chrono::steady_clock::now() - started;
            assert(variables.GetValue("bag")->AsArray()->size() == 10'000);
            assert(variables.GetValue("bag")->AsArray()->back() == px::Variant(std::int64_t{9'999}));
            // Generous: well under a second even in a Debug build.
            assert(elapsed < std::chrono::seconds(2));
        }
        assert(variables.Substitute("{笑}{{x}") == "{笑}{x}");
        vm.SetDefaultTextSpeed(28);
    }

    // Subroutines: [call price item="sword" -> cost], parameters, [local],
    // [return value], recursion, a save in the middle of a call.
    {
        const std::string count = R"({"kind":"variable","name":"count"})";
        const auto program = Compile({
            Operation("call", "callFragment", {{"target", "price"}, {"args", R"({"count":{"kind":"literal","value":3}})"},
                {"result", "cost"}, {"resultType", "integer"}, {"resultScope", "session"}}),
            Operation("shown", "narration", {{"text", "cost {cost}, count {count}"}}),
            Operation("end", "endStory"),
            Operation("price", "label", {{"target", "price"},
                {"params", R"([{"name":"count","value":"1","type":"integer"},{"name":"each","value":"50","type":"integer"}])"}}),
            Operation("local", "setVariable", {{"name", "total"}, {"value", "0"}, {"scope", "local"}, {"type", "integer"}}),
            Operation("sum", "setVariable", {{"name", "total"}, {"expression",
                R"({"kind":"binary","op":"multiply","left":)" + count + R"(,"right":{"kind":"variable","name":"each"}})"},
                {"scope", "local"}, {"type", "integer"}}),
            Operation("inside", "narration", {{"text", "total {total}"}}),
            Operation("back", "return", {{"expression", R"({"kind":"variable","name":"total"})"}}),
        });
        variables.Reset(false);
        variables.SetValue("cost", px::vn::Value(std::int64_t{0}));
        variables.SetValue("count", px::vn::Value(std::int64_t{99}));
        vm.SetDefaultTextSpeed(0);
        assert(vm.LoadCompiledProgram(program, path));
        assert(dialogue.State().fullText == "total 150");
        // A save inside the call keeps its locals and where the result goes.
        const auto inside = vm.CaptureState();
        assert(inside.callStack.size() == 1 && inside.callStack[0].result == "cost" &&
               inside.callStack[0].locals.at("total") == px::Variant(std::int64_t{150}));
        px::progress::SaveSnapshot save;
        save.gameId = "calls";
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "v1";
        save.anchor = {vm.CurrentDocumentId(), vm.CurrentSourceId(), vm.CurrentOperationId()};
        save.scriptPath = path;
        save.vm = inside;
        const auto loaded = px::progress::ParseSaveEnvelope(*px::progress::SerializeSaveEnvelope(save));
        assert(loaded && loaded->vm.callStack[0].locals.at("each") == px::Variant(std::int64_t{50}) &&
               loaded->vm.callStack[0].resultType == "integer");
        vm.OnAdvance();
        // The locals are gone; the caller's count is its own again.
        assert(dialogue.State().fullText == "cost 150, count 99" && !variables.GetValue("total"));
        variables.SetValue("cost", px::vn::Value(std::int64_t{0}));
        assert(vm.RestoreCompiledState(loaded->vm, program, 0));
        vm.OnAdvance();
        assert(dialogue.State().fullText == "cost 150, count 99");

        // A subroutine that never stops calling itself stops at the limit.
        const auto endless = Compile({
            Operation("go", "callFragment", {{"target", "again"}}),
            Operation("again", "label", {{"target", "again"}}),
            Operation("self", "callFragment", {{"target", "again"}}),
        });
        assert(vm.LoadCompiledProgram(endless, path));
        assert(vm.State() == px::vn::VMState::Finished && vm.CaptureState().callStack.size() == px::vn::kMaxCallDepth);
        vm.SetDefaultTextSpeed(28);
    }

    std::cout << "Story syntax runtime tests passed\n";
    return 0;
}
