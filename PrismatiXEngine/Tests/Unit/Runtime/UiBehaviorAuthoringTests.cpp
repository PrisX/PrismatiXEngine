// Runs scenes compiled from the typed TSX animation API headless (no window,
// no renderer): the Starter splash before and after its rewrite must produce
// the same timeline, and a state machine with timers, triggers, onEnd steps
// and interaction states must move through its states on the Player's own
// UIContext. The .pxui fixtures are kept in step with their TSX by
// packages/cli/test/ui-behavior-fixtures.test.ts.
#include "Engine/Core/TypeRegistry.h"
#include "Engine/Platform/Input.h"
#include "Engine/SDK/Ui.h"
#include "Engine/UI/Animation.h"
#include "Engine/UI/Startup/SplashSequencePlayer.h"
#include "Engine/UI/UIContext.h"
#include "Engine/UI/UITypeRegistry.h"
#include "Engine/UI/UiApplication.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef PRISMATIX_UI_BEHAVIOR_FIXTURES
#error "PRISMATIX_UI_BEHAVIOR_FIXTURES must name Tests/Fixtures/UiBehavior"
#endif

namespace {

std::string ReadFixture(const std::string& name) {
    std::ifstream stream(std::filesystem::path(PRISMATIX_UI_BEHAVIOR_FIXTURES) / name,
                         std::ios::binary);
    std::ostringstream text;
    text << stream.rdbuf();
    return text.str();
}

px::ui::Control* FindNamed(px::scene::Node* node, const std::string_view name) {
    if (!node) return nullptr;
    if (auto* control = dynamic_cast<px::ui::Control*>(node); control && control->Name() == name)
        return control;
    for (const auto& child : node->Children())
        if (auto* found = FindNamed(child.get(), name)) return found;
    return nullptr;
}

std::unordered_map<std::string, std::string> StateNames(const px::sdk::UiDocument& document) {
    std::unordered_map<std::string, std::string> names;
    if (document.animations)
        for (const auto& state : document.animations->stateMachine.states)
            names.emplace(state.id, state.name);
    return names;
}

std::string StateOf(const px::ui::UIContext& context,
                    const std::unordered_map<std::string, std::string>& names) {
    const auto found = names.find(context.CaptureAnimationState().state.ToString());
    return found == names.end() ? std::string("-") : found->second;
}

/** The Player's splash host driving one compiled splash, sampled every frame. */
std::vector<std::string> SplashTimeline(px::test::Suite& suite, const std::string& fixture) {
    const auto parsed = px::sdk::ParseUi(ReadFixture(fixture));
    suite.Require(parsed.Valid(), fixture + " parses as a canonical UI scene");
    const auto names = StateNames(parsed.document);
    std::vector<px::diag::Diagnostic> diagnostics;
    px::ui::startup::SplashSequencePlayer player({
        .loadScene = [&](const px::ResourceRefValue&) {
            return px::Result<px::sdk::UiDocument>::Success(parsed.document);
        },
        .diagnostics = [&](const px::diag::Diagnostic& diagnostic) { diagnostics.push_back(diagnostic); },
    });
    px::ui::startup::SplashScreenEntry entry;
    entry.scene = {px::Uuid::FromName("PrismatiX.UiBehavior.Splash"), "Content/UI/Splash.tsx"};
    entry.minimumDuration = 2.8f;
    entry.skippable = true;
    entry.skipAllowedAfter = 0.4f;
    suite.Require(static_cast<bool>(player.Start({entry})), fixture + " starts as a splash");
    std::vector<std::string> timeline;
    for (int frame = 0; frame < 200 && !player.Completed(); ++frame) {
        const auto* logo = FindNamed(player.Context().Root(), "Logo");
        std::ostringstream sample;
        sample << frame << ' ' << static_cast<int>(player.CurrentPhase()) << ' '
               << StateOf(player.Context(), names) << ' ' << (logo ? logo->Opacity() : -1.0f);
        timeline.push_back(sample.str());
        player.Update(1.0f / 60.0f);
    }
    timeline.push_back(player.Completed() ? "completed" : "running");
    suite.Expect(diagnostics.empty(), fixture + " plays without diagnostics",
                 diagnostics.empty() ? "" : diagnostics.front().code + ": " + diagnostics.front().message);
    return timeline;
}

}  // namespace

int main() {
    px::test::Suite suite("UiBehaviorAuthoring");
    suite.Require(static_cast<bool>(px::ui::RegisterBuiltinUITypes()), "runtime UI types register");

    suite.Run("StateSignals_AreRuntimeMetadata", [&] {
        const auto& registry = px::TypeRegistry::Global();
        suite.Expect(registry.FindSignal("Control", "animationStateEntered") &&
                         registry.FindSignal("Control", "animationStateFinished") &&
                         registry.FindSignal("Button", "animationStateEntered"),
                     "state machine signals are registered on every Control");
    });

    suite.Run("Controller_ReportsEnteredAndFinishedOnce", [&] {
        px::ui::Control root("Root");
        px::ui::UIAnimationLibrary library;
        const auto clip = px::Uuid::FromName("UiBehavior.Clip"), empty = px::Uuid::FromName("UiBehavior.Empty");
        const auto a = px::Uuid::FromName("UiBehavior.A"), b = px::Uuid::FromName("UiBehavior.B");
        px::ui::AnimationClip fade;
        fade.id = clip;
        fade.name = "fade";
        fade.duration = 0.1f;
        fade.tracks.push_back({root.Id(), "opacity",
                               {{0.0f, 0.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear},
                                {0.1f, 1.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear}}});
        px::ui::AnimationClip none;
        none.id = empty;
        none.name = "none";
        library.clips.push_back(std::move(fade));
        library.clips.push_back(std::move(none));
        library.machine.entry = a;
        library.machine.states = {{a, "a", clip, {}}, {b, "b", empty, {}}};
        px::ui::UIAnimationController controller(root);
        suite.Require(static_cast<bool>(controller.SetLibrary(std::move(library), true)), "library installs");
        auto events = controller.TakeStateEvents();
        suite.Expect(events.size() == 1 && events[0].state == "a" &&
                         events[0].kind == px::ui::AnimationStateEventKind::Entered,
                     "autoplay reports entering the entry state");
        (void)controller.Update(0.05f);
        suite.Expect(controller.TakeStateEvents().empty(), "nothing is reported mid-clip");
        (void)controller.Update(0.1f);
        events = controller.TakeStateEvents();
        suite.Expect(events.size() == 1 && events[0].state == "a" &&
                         events[0].kind == px::ui::AnimationStateEventKind::Finished,
                     "the end of a one-shot clip is reported");
        (void)controller.Update(0.1f);
        suite.Expect(controller.TakeStateEvents().empty(), "the end is reported once per entry");
        const auto checkpoint = controller.CaptureState();
        suite.Require(static_cast<bool>(controller.Travel("b")), "travel to b");
        events = controller.TakeStateEvents();
        suite.Expect(events.size() == 1 && events[0].state == "b", "travel reports the new state");
        suite.Require(static_cast<bool>(controller.RestoreState(checkpoint)), "checkpoint restores");
        suite.Expect(controller.TakeStateEvents().empty(),
                     "restoring a checkpoint resumes a state without entering it again");
    });

    suite.Run("Splash_AuthoredAndRawPlayTheSameTimeline", [&] {
        const auto raw = SplashTimeline(suite, "Splash.raw.pxui");
        const auto authored = SplashTimeline(suite, "Splash.authored.pxui");
        suite.Expect(raw.size() > 150 && raw.back() == "completed",
                     "the hand-written splash enters, holds, exits and completes");
        suite.Expect(raw == authored, "the rewritten splash plays frame for frame like the original");
        for (std::size_t index = 0; index < std::min(raw.size(), authored.size()); ++index)
            if (raw[index] != authored[index]) {
                suite.Fail(raw[index], authored[index], "first differing splash frame");
                break;
            }
    });

    suite.Run("Machine_RunsTimersTriggersOnEndAndStatesHeadless", [&] {
        const std::string json = ReadFixture("Machine.pxui");
        const auto parsed = px::sdk::ParseUi(json);
        suite.Require(parsed.Valid(), "the compiled state machine scene parses",
                      parsed.diagnostics.empty() ? "" : parsed.diagnostics.front().code + ": " +
                                                            parsed.diagnostics.front().message);
        const auto names = StateNames(parsed.document);
        px::ui::UIContext context;
        px::ui::UiApplication application(context);
        const auto applied = application.ApplyText(json, {.sourcePath = "Machine.tsx"});
        suite.Require(static_cast<bool>(applied), "the Player installs the generated graph, triggers and states",
                      applied ? "" : applied.Diagnostics().front().code + ": " + applied.Diagnostics().front().message);
        suite.Expect(applied.Value().behaviorTriggerCount == 7 && applied.Value().visualStateGroupCount == 1,
                     "every generated trigger and the Start button's states are installed");
        px::Input input;
        float time = 0.0f;
        const auto step = [&](const float seconds) {
            for (float left = seconds; left > 1e-4f; left -= 0.05f) {
                (void)context.Update(input, 1280, 720, 0.05f);
                time += 0.05f;
            }
        };
        suite.Expect(StateOf(context, names) == "intro", "the initial state plays at once");
        step(0.4f);
        suite.Expect(StateOf(context, names) == "intro", "intro holds for its 500ms timer");
        step(0.3f);
        suite.Expect(StateOf(context, names) == "idle", "after 500ms in intro the machine is idle");

        auto* start = FindNamed(context.Root(), "Start");
        suite.Require(start != nullptr, "the Start button exists");
        start->EmitSignal("pointerEntered");
        suite.Expect(context.ActiveVisualState("Start.states") == std::optional<std::string_view>("hover"),
                     "pointer entering switches the button to hover");
        step(0.2f);
        suite.Expect(std::abs(start->Scale().x - 1.05f) < 1e-3f, "hover grows the button to 1.05",
                     std::to_string(start->Scale().x));
        start->EmitSignal("pointerDown");
        step(0.2f);
        suite.Expect(context.ActiveVisualState("Start.states") == std::optional<std::string_view>("pressed") &&
                         std::abs(start->Scale().x - 0.97f) < 1e-3f,
                     "pressing shrinks it to 0.97");
        start->EmitSignal("pointerUp");
        start->EmitSignal("pointerExited");
        suite.Expect(context.ActiveVisualState("Start.states") == std::optional<std::string_view>("idle"),
                     "leaving returns to idle");

        step(1.0f);
        suite.Expect(StateOf(context, names) == "idle", "the looping idle state waits for its trigger");
        start->EmitSignal("clicked");
        step(0.05f);
        suite.Expect(StateOf(context, names) == "outro", "clicking fires leave, which leaves idle for outro");
        step(0.4f);
        suite.Expect(StateOf(context, names) == "done", "outro's onEnd step goes to done");
    });

    return suite.Finish();
}
