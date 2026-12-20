// Story flow and awaited UI through the public extension facade:
// ctx.ui.prompt/resolve, a command's result (`-> name`), ctx.session.jump and
// call, ctx.input.waitFor and the per-line "dialogue.line" event, each under
// save, load and rollback (the checkpoint a save keeps).
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Platform/Input.h"
#include "Engine/Script/ScriptFrameScheduler.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/UI/Actions/ActionDescriptor.h"
#include "Engine/UI/Control.h"
#include "Engine/UI/UIRouter.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string VariableText(const px::vn::VariableStore& variables, const std::string_view name) {
    const auto* value = variables.GetValue(name);
    if (!value) return {};
    if (const auto* text = value->TryGet<std::string>()) return *text;
    if (const auto* integer = value->TryGet<std::int64_t>()) return std::to_string(*integer);
    if (const auto* boolean = value->TryGet<bool>()) return *boolean ? "true" : "false";
    return "<value>";
}

// Story flow and awaited UI on the public facade: ctx.ui.prompt/resolve,
// command results (`-> name`), ctx.session.jump/call, ctx.input.waitFor and
// the per-line "dialogue.line" event, each under save, load and rollback.
void TestFlowAndAwaitedUi(px::test::Suite& suite) {
    px::vn::VariableStore variables;
    std::vector<px::script::ConsoleMessage> console;
    px::ui::UIRouter routes;
    px::Input input;
    const auto routeFactory = []() -> px::Result<std::unique_ptr<px::ui::Control>> {
        return px::Result<std::unique_ptr<px::ui::Control>>::Success(
            std::make_unique<px::ui::Control>());
    };
    suite.Require(static_cast<bool>(routes.Register("hud", routeFactory)) &&
                      static_cast<bool>(routes.Register("inventory", routeFactory)) &&
                      static_cast<bool>(routes.Navigate("hud")),
                  "prompt routes should register");
    auto registry = std::make_shared<px::vn::CommandRegistry>();
    for (const auto& [id, rollback] :
         std::initializer_list<std::pair<const char*, px::vn::RollbackPolicy>>{
             {"flow.go", px::vn::RollbackPolicy::Boundary},
             {"flow.later", px::vn::RollbackPolicy::Boundary},
             {"flow.loose", px::vn::RollbackPolicy::Reversible},
             {"inv.present", px::vn::RollbackPolicy::Boundary},
             {"pick.generator", px::vn::RollbackPolicy::Boundary},
             {"wait.press", px::vn::RollbackPolicy::Boundary}}) {
        px::vn::CommandDescriptor descriptor;
        descriptor.id = id;
        descriptor.sourceId = "flow-test";
        descriptor.rollbackPolicy = rollback;
        descriptor.allowAdditionalParameters = true;
        suite.Require(static_cast<bool>(registry->Register(std::move(descriptor))),
                      "flow fixture command should register");
    }
    struct Redirect { bool call = false; std::string label; std::string command; };
    std::vector<Redirect> redirects;
    std::vector<std::pair<std::string, std::string>> results;  // (variable, JSON-ish text)
    std::vector<px::Variant> backlog;
    px::script::ScriptServices services;
    services.variables = &variables;
    services.routes = &routes;
    services.input = &input;
    services.commands = registry;
    services.console = [&console](const px::script::ConsoleMessage& message) {
        console.push_back(message);
    };
    services.storyLabelExists = [](const std::string_view label) {
        return label == "ending" || label == "shop";
    };
    services.redirectStory = [&](const px::vn::Command& command, const bool call,
                                 const std::string& label) {
        redirects.push_back({call, label, command.type});
        return px::Status::Ok();
    };
    services.storeCommandResult = [&](const px::vn::Command& command, const px::Variant& value) {
        std::string shown = "<value>";
        if (const auto* text = value.TryGet<std::string>()) shown = *text;
        else if (const auto* integer = value.TryGet<std::int64_t>()) shown = std::to_string(*integer);
        else if (value.Type() == px::VariantType::Null) shown = "null";
        results.emplace_back(command.Get("$result"), shown);
        return px::Status::Ok();
    };
    services.queryBacklog = [&] { return px::Variant(backlog); };
    auto host = std::make_unique<px::script::ScriptHost>(services);
    const auto text = [&](const std::string_view name) { return VariableText(variables, name); };
    const auto errors = [&] {
        return std::ranges::count_if(console, [](const auto& message) {
            return message.level == px::script::ConsoleLevel::Error;
        });
    };
    const auto modalOpen = [&](const std::string_view route) {
        const auto state = routes.CaptureState();
        return std::ranges::find(state.modals, route) != state.modals.end();
    };

    suite.Require(host->RunString(R"js(
        const note = (name, value) => Engine.SetVariable(name, value, "session");
        Engine.RegisterCommand("inv.present", async (args) => {
            note("present.asked", true);
            const picked = await Engine.ShowPrompt("inventory");
            note("present.picked", picked === null ? "null" : picked);
            return picked;
        });
        Engine.RegisterCommand("pick.generator", function* () {
            const picked = yield Engine.AwaitPrompt("inventory");
            return `gen:${picked}`;
        });
        Engine.RegisterAction("inv.choose", (args) => {
            note("choose.resolved", Engine.ResolvePrompt(args.item));
        });
        Engine.RegisterCommand("flow.go", (args) => {
            try { Engine.CallStory("nowhere"); } catch (error) { note("flow.unknown", error.name); }
            if (args.call) Engine.CallStory(args.label); else Engine.JumpStory(args.label);
            try { Engine.JumpStory(args.label); } catch (error) { note("flow.twice", error.message); }
            return 7;
        });
        Engine.RegisterCommand("flow.later", async (args) => {
            Engine.JumpStory("ending");
            await Engine.WaitSeconds(args.seconds);
            note("later.done", true);
        });
        Engine.RegisterCommand("flow.loose", () => {
            try { Engine.JumpStory("ending"); } catch (error) { note("loose.error", error.message); }
            try { Engine.JumpStory("nowhere"); } catch (error) { note("loose.unknown", error.name); }
        });
        Engine.RegisterCommand("wait.press", async () => {
            const action = await Engine.WaitInput(["accept", "advance"]);
            note("press.action", action);
        });
        Engine.RegisterAction("outside.jump", () => {
            try { Engine.JumpStory("ending"); } catch (error) { note("outside.jump", error.name); }
        });
        globalThis.lines = [];
        Engine.on("dialogue.line", (line) => { lines.push(`${line.sequence}:${line.text}`); });
    )js", "flow-fixture"),
                  "flow fixture should register");

    const auto command = [](const char* type, std::initializer_list<std::pair<const char*, px::Variant>> typed,
                            std::initializer_list<std::pair<const char*, const char*>> args = {}) {
        px::vn::Command result;
        result.type = type;
        result.sourceId = "story";
        result.operationId = std::string("op-") + type;
        for (const auto& [name, value] : typed) result.typedArgs[name] = value.Clone();
        for (const auto& [name, value] : args) result.args.push_back({name, value});
        return result;
    };
    const auto resolve = [&](const char* item) {
        px::ui::ActionInvocation choose;
        choose.action = "inv.choose";
        choose.arguments["item"] = px::Variant(std::string(item));
        return host->StartAction(choose);
    };

    // A prompt holds the command; an Action resolves it and its value
    // becomes the command's result (`-> presented`).
    const auto present = command("inv.present", {}, {{"$result", "presented"}});
    suite.Require(host->InvokeCommand(present) && host->HasPendingCommand() &&
                      modalOpen("inventory") && text("present.asked") == "true",
                  "a prompt should open its route and hold the command");
    suite.Expect(!host->CancelPendingCommands(px::script::CancellationReason::Skip) &&
                     host->HasPendingCommand(),
                 "skip should stop at a prompt, as at a choice");
    // Saved before anything resolves: the load comes back to the same wait.
    const auto beforeResolve = host->CapturePending();
    suite.Expect(beforeResolve.size() == 1 && beforeResolve.front().waitKind == "prompt",
                 "a pending prompt should be saved as a prompt wait");
    host->Update(0.016f);
    suite.Expect(host->HasPendingCommand(), "an unresolved prompt keeps waiting");
    suite.Require(static_cast<bool>(resolve("knife").status) && text("choose.resolved") == "true" &&
                      !modalOpen("inventory"),
                  "ctx.ui.resolve should end the prompt and close its screen");
    // Saved between the resolve and the handler's next step: the value is
    // replayed from the journal, never asked again.
    const auto afterResolve = host->CapturePending();
    host->Update(0.016f);
    suite.Expect(!host->HasPendingCommand() && text("present.picked") == "knife" &&
                     results.size() == 1 && results.back() ==
                         std::pair<std::string, std::string>{"presented", "knife"},
                 "the resolved value should resume the handler and become its result");
    suite.Require(static_cast<bool>(host->RestoreCheckpoint(afterResolve, {})) &&
                      host->HasPendingCommand(),
                  "a save made after the resolve should restore");
    host->Update(0.016f);
    suite.Expect(!host->HasPendingCommand() && results.size() == 2 &&
                     results.back().second == "knife" && !modalOpen("inventory"),
                 "the restored handler should resume with the recorded value at once");
    suite.Require(static_cast<bool>(routes.ShowModal("inventory")) && static_cast<bool>(host->RestoreCheckpoint(beforeResolve, {})) &&
                      host->HasPendingCommand(),
                  "a save made mid-prompt should restore onto the open screen");
    suite.Require(static_cast<bool>(resolve("lamp").status), "the restored prompt should take a new answer");
    host->Update(0.016f);
    suite.Expect(results.size() == 3 && results.back().second == "lamp",
                 "the restored prompt should resolve with the new answer");
    // Closed some other way: null.
    suite.Require(host->InvokeCommand(present) && modalOpen("inventory"),
                  "second prompt should open");
    suite.Require(static_cast<bool>(routes.CloseModal()), "the screen should close");
    host->Update(0.016f);
    suite.Expect(!host->HasPendingCommand() && text("present.picked") == "null" &&
                     results.back().second == "null",
                 "a prompt closed without an answer should resolve null");
    // Generator form: the yield gives the value, the return is the result.
    suite.Require(host->InvokeCommand(command("pick.generator", {}, {{"$result", "picked"}})) &&
                      modalOpen("inventory"),
                  "the generator prompt should open");
    const auto generatorCheckpoint = host->CapturePending();
    suite.Require(static_cast<bool>(resolve("rope").status), "generator prompt should resolve");
    const auto generatorResolved = host->CapturePending();
    host->Update(0.016f);
    suite.Expect(results.back() == std::pair<std::string, std::string>{"picked", "gen:rope"},
                 "a generator command's return value should be its result");
    suite.Require(static_cast<bool>(host->RestoreCheckpoint(generatorResolved, {})),
                  "a resolved generator prompt should restore");
    host->Update(0.016f);
    suite.Expect(results.back() == std::pair<std::string, std::string>{"picked", "gen:rope"} &&
                     generatorCheckpoint.front().waitKind == "prompt",
                 "a restored generator should resume with the recorded value");

    // Jump and call: asked once, applied when the command ends.
    redirects.clear();
    suite.Require(host->InvokeCommand(command("flow.go", {{"label", px::Variant("ending")}},
                                              {{"$result", "count"}})),
                  "sync jump command should run");
    suite.Expect(redirects.size() == 1 && !redirects.front().call &&
                     redirects.front().label == "ending" &&
                     text("flow.twice") == "a command may jump or call once" &&
                     text("flow.unknown") == "RangeError" &&
                     results.back() == std::pair<std::string, std::string>{"count", "7"},
                 "a sync command should store its result, then jump");
    suite.Require(host->InvokeCommand(command("flow.go", {{"label", px::Variant("shop")},
                                                          {"call", px::Variant(true)}})),
                  "sync call command should run");
    suite.Expect(redirects.size() == 2 && redirects.back().call && redirects.back().label == "shop",
                 "ctx.session.call should ask for a call");
    suite.Require(host->InvokeCommand(command("flow.later", {{"seconds", px::Variant(1.0)}})) &&
                      host->HasPendingCommand() && redirects.size() == 2,
                  "an async command's jump waits for the command to end");
    const auto laterCheckpoint = host->CapturePending();
    suite.Require(static_cast<bool>(host->RestoreCheckpoint(laterCheckpoint, {},
                                                           px::script::CancellationReason::Load)),
                  "the jumping command should restore");
    host->Update(2.0f);
    suite.Expect(redirects.size() == 3 && redirects.back().label == "ending" &&
                     text("later.done") == "true",
                 "a replayed command should jump once when it ends");
    suite.Require(host->InvokeCommand(command("flow.later", {{"seconds", px::Variant(5.0)}})),
                  "skip fixture should start");
    suite.Expect(host->CancelPendingCommands(px::script::CancellationReason::Skip) &&
                     redirects.size() == 4 && redirects.back().label == "ending",
                 "skip should still take a jump the command already asked for");
    suite.Require(host->InvokeCommand(command("flow.loose", {})), "loose command should run");
    suite.Expect(text("loose.error").find("rollback") != std::string::npos &&
                     text("loose.unknown") == "TypeError" && redirects.size() == 4,
                 "only a boundary command may move the Story");
    px::ui::ActionInvocation outside;
    outside.action = "outside.jump";
    suite.Expect(static_cast<bool>(host->StartAction(outside).status) && text("outside.jump") == "TypeError",
                 "an Action may not move the Story");

    // Input: a one-frame press after the wait began resolves it.
    input.NewFrame();
    input.InjectAction(px::InputAction::Advance);
    suite.Require(host->InvokeCommand(command("wait.press", {})) && host->HasPendingCommand(),
                  "input wait should hold the command");
    host->Update(0.016f);
    suite.Expect(host->HasPendingCommand(), "a press in the frame the wait began does not count");
    input.NewFrame();
    host->Update(0.016f);
    suite.Expect(host->HasPendingCommand(), "no press keeps waiting");
    const auto inputCheckpoint = host->CapturePending();
    input.NewFrame();
    input.InjectAction(px::InputAction::Accept);
    host->Update(0.016f);
    input.NewFrame();
    suite.Expect(!host->HasPendingCommand() && text("press.action") == "accept",
                 "a one-frame press should resolve the wait with its action");
    suite.Require(static_cast<bool>(host->RestoreCheckpoint(inputCheckpoint, {})) &&
                      host->HasPendingCommand(),
                  "an input wait should restore");
    input.NewFrame();
    input.InjectAction(px::InputAction::Advance);
    host->Update(0.016f);
    suite.Expect(!host->HasPendingCommand() && text("press.action") == "advance",
                 "a restored input wait should take the next press");

    // dialogue.line: every line once, in order, none again after a restore.
    const auto line = [](const std::int64_t sequence, const char* words) {
        return px::Variant(px::VariantObject{
            {"sequence", px::Variant(sequence)}, {"speaker", px::Variant("")},
            {"text", px::Variant(std::string(words))}, {"voice", px::Variant("")},
            {"isChoice", px::Variant(false)}, {"sourceId", px::Variant("story")},
            {"operationId", px::Variant("line")}});
    };
    backlog = {line(1, "before")};
    host->DeliverDialogueLines();
    backlog.push_back(line(2, "a"));
    backlog.push_back(line(3, "b"));
    backlog.push_back(line(4, "c"));
    px::script::AdvanceScriptFrame(*host, 0.016f);
    host->DeliverDialogueLines();
    suite.Expect(host->RunString(R"js(
        if (lines.join("|") !== "2:a|3:b|4:c") throw new Error(lines.join("|"));
    )js", "dialogue-lines-check"),
                 "three lines added in one frame should arrive as three events in order");
    backlog = {line(1, "before"), line(2, "a"), line(3, "b"), line(4, "c"), line(5, "d"), line(6, "e")};
    suite.Require(static_cast<bool>(host->Emit("state.restored",
                                               px::VariantObject{{"reason", px::Variant("load")}})),
                  "state.restored should dispatch");
    host->DeliverDialogueLines();
    backlog.push_back(line(7, "f"));
    host->DeliverDialogueLines();
    suite.Expect(host->RunString(R"js(
        if (lines.join("|") !== "2:a|3:b|4:c|7:f") throw new Error(lines.join("|"));
    )js", "dialogue-lines-restored"),
                 "lines a load restores should not be delivered again");
    // A load: the running handlers end, the saved ctx.state comes back, then
    // the saved handlers replay reading it (not the state being left), and
    // the saved state is put back again over what the replay wrote.
    suite.Require(host->RunString(R"js(
        globalThis.saved = 3;
        globalThis.seenOnReplay = [];
        Engine.RegisterStateProvider("flow.saved", 1, {
            capture: () => saved, restore: (value) => { saved = value; } });
        Engine.RegisterCommand("flow.reads", async () => {
            seenOnReplay.push(saved);
            saved = saved + 100;
            await Engine.WaitSeconds(5);
        });
    )js", "state-order-fixture"),
                  "state order fixture should register");
    suite.Require(host->InvokeCommand(command("flow.reads", {})) && host->HasPendingCommand(),
                  "state reader should wait");
    const auto readerCheckpoint = host->CapturePending();
    const auto readerState = host->CaptureExtensionState();
    suite.Require(static_cast<bool>(readerState), "state should capture");
    suite.Require(host->RunString("saved = 50;", "state-change"), "state should change");
    suite.Require(static_cast<bool>(host->RestoreCheckpoint(readerCheckpoint, {},
                                                           px::script::CancellationReason::Load,
                                                           &readerState.Value())) &&
                      static_cast<bool>(host->RestoreExtensionState(readerState.Value())),
                  "the checkpoint and its state should restore");
    suite.Expect(host->RunString(R"js(
        if (seenOnReplay.join(",") !== "3,103" || saved !== 103)
            throw new Error(`seen ${seenOnReplay.join(",")} saved ${saved}`);
    )js", "state-order-check"),
                 "a replayed handler should read the saved state, and the replay's writes should not stay");
    host->CancelPending();
    suite.Expect(errors() == 0 && console.empty(), "flow fixture should run without script errors",
                 console.empty() ? std::string() : console.front().text);
    // A replay that makes a different engine call says which one (with its
    // arguments) and what a replayed handler must do (PXJS7515).
    suite.Require(host->RunString(R"js(
        Engine.RegisterCommand("flow.journaled", async () => { Engine.GetVariable("flow.unset"); await Engine.WaitSeconds(5); });
    )js", "journal-fixture") && host->InvokeCommand(command("flow.journaled", {})), "a journaled command should wait");
    auto diverged = host->CapturePending();
    host->CancelPending();
    suite.Require(diverged.size() == 1 && !diverged.front().journal.empty(), "the command journaled its engine calls");
    diverged.front().journal.front().arguments.push_back(px::Variant("recorded-only"));
    const std::size_t before = px::diag::Global().Snapshot().size();
    suite.Expect(!host->RestorePending(diverged), "a replay that calls differently fails");
    const auto emitted = px::diag::Global().Snapshot();
    suite.Expect(std::any_of(emitted.begin() + static_cast<std::ptrdiff_t>(before), emitted.end(), [](const auto& item) {
                     const std::string text = px::diag::Describe(item);
                     return text.find("engine call 1: the replay called ") != std::string::npos &&
                            text.find("where the handler first called ") != std::string::npos &&
                            text.find("\"recorded-only\"") != std::string::npos &&
                            text.find("must make the same engine calls") != std::string::npos;
                 }),
                 "the divergence names the call that differed and says the replay must repeat its calls");
    host->CancelPending();
}

}  // namespace

int main() {
    px::test::Suite suite("ScriptFlow");
    suite.Run("FlowAndAwaitedUi", [&] { TestFlowAndAwaitedUi(suite); });
    return suite.Finish();
}
