// Automatic direction: the speaker in focus and the others dimmed, entrances
// and exits by side, the background settling in and the camera leaning
// towards a first entrance; that explicit staging, reduced motion and skipping
// take the automatic part away; and that saves, rollback (a captured Stage
// restored) and a replay land in the same state.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/VN/Runtime/DirectionSettings.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using px::vn::Stage;

struct StageFixture {
    px::io::VFS vfs;
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
    Stage stage{renderer, assets};
    StageFixture() { renderer.SetLogicalSize(1280, 720, false); }
    [[nodiscard]] Stage::ActorView Actor(const std::string& name) const {
        for (const auto& view : stage.ActorViews())
            if (view.name == name) return view;
        return {};
    }
    [[nodiscard]] float Focus(const std::string& name) const { return stage.CharacterFocus(name).value_or(-1.0f); }
    // Frames of 1/60 s for `seconds`.
    void Play(const float seconds) {
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) stage.Update(1.0f / 60.0f);
    }
};

bool Near(const float value, const float expected, const float tolerance = 0.75f) {
    return std::abs(value - expected) < tolerance;
}

std::string Json(const Stage::RuntimeState& state) {
    return px::progress::save_json::StageToJson(state).dump();
}

// A Story as the compiler writes it: two characters on stage, then lines.
std::shared_ptr<const px::vn::Program> DirectedStory() {
    px::sdk::RuntimeIrDocument document;
    document.documentId = "direction";
    document.committedRevision = 1;
    int index = 0;
    const auto add = [&](std::string kind, std::unordered_map<std::string, std::string> arguments) {
        px::sdk::RuntimeIrOperation operation;
        operation.operationId = "op" + std::to_string(index);
        operation.sourceId = "line" + std::to_string(index);
        operation.sourceLine = static_cast<std::uint32_t>(++index);
        operation.kind = std::move(kind);
        operation.arguments = std::move(arguments);
        document.operations.push_back(std::move(operation));
    };
    add("showCharacter", {{"character", "aoi"}, {"sprite", "Assets/aoi.png"}, {"position", "1"}});
    add("showCharacter", {{"character", "kei"}, {"sprite", "Assets/kei.png"}, {"position", "3"}});
    add("dialogue", {{"speaker", "Aoi"}, {"character", "aoi"}, {"text", "One."}});
    add("dialogue", {{"speaker", "Kei"}, {"character", "kei"}, {"text", "Two."}});
    add("dialogue", {{"speaker", "Aoi"}, {"character", "aoi"}, {"text", "Aside."}, {"direction", "off"}});
    add("timeline", {{"mode", "direction"}, {"focus", "false"}});
    add("narration", {{"text", "Three."}});
    auto program = px::CompileRuntimeIr(document);
    return std::make_shared<const px::vn::Program>(std::move(program));
}

}  // namespace

int main() {
    px::test::Suite suite("StageDirection");

    suite.Run("TheSpeakerIsInFocusAndTheOthersDimmed", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 1, false);
        f.stage.SetCharacter("b", "Assets/b.png", 3, false);
        f.stage.SetSpeaker("a");
        f.Play(0.5f);
        suite.Expect(f.Focus("a") == 1.0f && f.Focus("b") == 0.0f, "the speaker is in focus, the other dimmed");
        // Someone on stage who was not the last speaker speaks.
        f.stage.SetSpeaker("b");
        f.stage.Update(0.1f);
        suite.Expect(f.Focus("a") > 0.0f && f.Focus("a") < 1.0f && f.Focus("b") > 0.0f && f.Focus("b") < 1.0f,
                     "the focus moves over a short time, not at once");
        f.Play(0.5f);
        suite.Expect(f.Focus("a") == 0.0f && f.Focus("b") == 1.0f, "and settles on the new speaker");
        // A line that keeps the focus where it is (@a[direction=off]).
        f.stage.SetSpeaker("a", true);
        f.Play(0.5f);
        suite.Expect(f.Focus("b") == 1.0f && f.stage.FocusedCharacter() == "b", "a held line leaves the focus");
        // Narration, and a voice from off stage, light everyone.
        f.stage.SetSpeaker("");
        f.Play(0.5f);
        suite.Expect(f.Focus("a") == 1.0f && f.Focus("b") == 1.0f, "narration takes the focus away");
        f.stage.SetSpeaker("offstage");
        f.Play(0.5f);
        suite.Expect(f.Focus("a") == 1.0f && f.Focus("b") == 1.0f, "a speaker who is not on stage dims nobody");
        // Alone on stage there is nobody to contrast with.
        f.stage.SetSpeaker("a");
        f.stage.ClearCharacter("b", false);
        f.Play(0.5f);
        suite.Expect(f.Focus("a") == 1.0f, "one character alone is never dimmed");
    });

    suite.Run("ANewcomerIsDrawnWithItsFocusFromTheStart", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 1, false);
        f.stage.SetSpeaker("a");
        f.stage.SetCharacter("b", "Assets/b.png", 3, true);
        suite.Expect(f.Focus("b") == 0.0f, "a newcomer who is not speaking comes in already dimmed");
    });

    suite.Run("EntrancesAndExitsGoBySide", [&] {
        StageFixture f;
        f.stage.SetCharacter("left", "Assets/l.png", 1, true);
        f.stage.SetCharacter("right", "Assets/r.png", 3, true);
        suite.Expect(f.Actor("left").x < f.Actor("left").targetX - 10.0f, "on the left it comes in from the left");
        suite.Expect(f.Actor("right").x > f.Actor("right").targetX + 10.0f, "on the right from the right");
        f.Play(0.6f);
        suite.Expect(Near(f.Actor("left").x, 320.0f) && Near(f.Actor("right").x, 960.0f), "and stands where it should");
        const Stage::RuntimeState before = f.stage.CaptureState();
        f.stage.ClearCharacter("left", true);
        f.stage.Update(0.25f);
        float leftX = 0.0f;
        for (const auto& actor : f.stage.CaptureState().actors)
            if (actor.name == "left") leftX = actor.x;
        suite.Expect(leftX < 320.0f - 2.0f, "a leaving character drifts towards the nearer edge");
        (void)before;
    });

    suite.Run("WithoutMotionOrWithReducedMotionCharactersOnlyFade", [&] {
        StageFixture f;
        f.stage.SetDirection({true, true, false});
        f.stage.SetCharacter("a", "Assets/a.png", 1, true);
        suite.Expect(Near(f.Actor("a").x, 320.0f) && !f.Actor("a").moving, "motion off: no slide");
        StageFixture r;
        r.stage.SetReducedMotion(true);
        r.stage.SetCharacter("a", "Assets/a.png", 1, true);
        suite.Expect(Near(r.Actor("a").x, 320.0f) && !r.Actor("a").moving, "reduced motion: no slide");
        r.stage.SetBackground("PrismatiX-missing/room.png", true);
        suite.Expect(r.stage.AutoCamera().backgroundZoom == 1.0f, "reduced motion: no camera");
        // transition=none is staging of its own: no automatic motion.
        StageFixture n;
        n.stage.SetCharacter("a", "Assets/a.png", 1, false);
        suite.Expect(Near(n.Actor("a").x, 320.0f) && !n.Actor("a").moving, "an instant show stands at once");
    });

    suite.Run("ANewBackgroundSettlesInAndTheCameraLeansTowardsSomeoneJoining", [&] {
        StageFixture f;
        f.stage.SetBackground("PrismatiX-missing/room.png", true);
        suite.Expect(f.stage.AutoCamera().backgroundZoom > 1.03f, "a new background starts slightly closer");
        f.stage.Update(1.0f);
        const float midway = f.stage.AutoCamera().backgroundZoom;
        suite.Expect(midway > 1.0f && midway < 1.035f, "and settles");
        // An entrance at the scene's opening is part of the settle: no lean.
        f.stage.SetCharacter("a", "Assets/a.png", 1, true);
        suite.Expect(f.stage.AutoCamera().zoom == 1.0f, "no lean while the scene settles in");
        f.Play(3.0f);
        suite.Expect(f.stage.AutoCamera().backgroundZoom == 1.0f, "the settle ends at rest");
        // Someone joining the scene under way: a gentle lean towards them.
        f.stage.SetCharacter("b", "Assets/b.png", 3, true);
        f.Play(1.3f);
        const auto lean = f.stage.AutoCamera();
        suite.Expect(lean.zoom > 1.01f && lean.zoom < 1.02f, "the camera leans in a little");
        suite.Expect(lean.panX < 0.0f, "towards the character on the right");
        f.Play(4.0f);
        suite.Expect(f.stage.AutoCamera().zoom == 1.0f && f.stage.AutoCamera().panX == 0.0f, "and returns to rest");
        // A character already seen in this scene does not get another lean.
        f.stage.ClearCharacter("b", false);
        f.stage.SetCharacter("b", "Assets/b.png", 3, true);
        f.Play(0.5f);
        suite.Expect(f.stage.AutoCamera().zoom == 1.0f, "only a first entrance in a scene");
    });

    suite.Run("TheAuthorsCameraWins", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 1, true);
        f.stage.SetCharacter("b", "Assets/b.png", 3, true);
        f.stage.Update(0.5f);
        suite.Expect(f.stage.AutoCamera().zoom > 1.0f, "a lean is under way");
        Stage::TweenSpec move;
        move.hasScale = true;
        move.scale = 1.2f;
        move.durationMs = 500;
        suite.Require(f.stage.Animate("$camera", move), "the author moves the camera");
        f.stage.Update(0.01f);
        suite.Expect(f.stage.AutoCamera().zoom == 1.0f && f.stage.AutoCamera().panX == 0.0f,
                     "the automatic lean steps out of the way");
        f.stage.SetCharacter("c", "Assets/c.png", 2, true);
        f.stage.Update(0.5f);
        suite.Expect(f.stage.AutoCamera().zoom == 1.0f, "and does not start while the author's camera is off rest");
    });

    suite.Run("DirectionCanBeTurnedOffInPartsAndReturnsToTheProjectsSettings", [&] {
        StageFixture f;
        f.stage.SetDirectionDefaults({true, false, true});
        suite.Expect(f.stage.Direction() == Stage::DirectionSettings{true, false, true},
                     "a game that never changed its direction follows the project's");
        f.stage.SetBackground("PrismatiX-missing/room.png", true);
        suite.Expect(f.stage.AutoCamera().backgroundZoom == 1.0f, "camera off in the project: no settle");
        f.stage.SetDirection({false, false, false});
        f.stage.SetCharacter("a", "Assets/a.png", 1, false);
        f.stage.SetCharacter("b", "Assets/b.png", 3, false);
        f.stage.SetSpeaker("a");
        f.Play(0.5f);
        suite.Expect(f.Focus("b") == 1.0f, "focus off: nobody is dimmed");
        f.stage.ClearAll();
        suite.Expect(f.stage.Direction() == Stage::DirectionSettings{true, false, true},
                     "a new game starts with the project's settings");
    });

    suite.Run("ProjectSettingsAreReadLikeThePlayerReadsThem", [&] {
        using nlohmann::json;
        suite.Expect(px::vn::ReadProjectDirection(json::object()) == Stage::DirectionSettings{},
                     "absent: all on");
        suite.Expect(px::vn::ReadProjectDirection(json{{"player.direction", false}}) ==
                         Stage::DirectionSettings{false, false, false},
                     "false: none of it");
        suite.Expect(px::vn::ReadProjectDirection(json{{"player.direction", {{"camera", false}}}}) ==
                         Stage::DirectionSettings{true, false, true},
                     "an object turns parts off");
        std::string error;
        suite.Expect(!px::vn::ReadProjectDirection(json{{"player.direction", {{"zoom", false}}}}, &error) &&
                         !error.empty(),
                     "an unknown part is refused with a reason");
    });

    suite.Run("SkippingFinishesEverythingAtOnce", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 1, false);
        f.stage.SetCharacter("b", "Assets/b.png", 3, false);
        f.stage.SetFastForward(true);
        f.stage.SetSpeaker("a");
        f.stage.SetCharacter("c", "Assets/c.png", 2, true);
        f.stage.SetBackground("PrismatiX-missing/room.png", true);
        f.stage.Update(1.0f / 60.0f);
        suite.Expect(f.Focus("b") == 0.0f && f.Focus("a") == 1.0f, "the focus is there at once");
        suite.Expect(!f.Actor("c").moving, "an entrance completes at once");
        const auto camera = f.stage.AutoCamera();
        suite.Expect(camera.zoom == 1.0f && camera.backgroundZoom == 1.0f, "no automatic camera while skipping");
    });

    suite.Run("SavesAndRollbackLandInTheSameState", [&] {
        StageFixture f;
        f.stage.SetDirection({true, false, true});
        f.stage.SetCharacter("a", "Assets/a.png", 1, true);
        f.stage.SetCharacter("b", "Assets/b.png", 3, true);
        f.stage.SetSpeaker("b");
        f.stage.Update(0.1f);  // mid-focus, mid-entrance
        const Stage::RuntimeState saved = f.stage.CaptureState();
        suite.Expect(saved.direction && saved.focus == std::string("b"), "the Stage keeps its direction and focus");
        // Through the save file's JSON.
        const auto json = px::progress::save_json::StageToJson(saved);
        suite.Expect(json.contains("direction") && json["focus"] == "b", "a save writes them");
        const Stage::RuntimeState read = px::progress::save_json::StageFromJson(json);
        StageFixture loaded;
        suite.Require(static_cast<bool>(loaded.stage.RestoreState(read)), "the Stage restores");
        suite.Expect(loaded.stage.Direction() == Stage::DirectionSettings{true, false, true}, "with its direction");
        suite.Expect(loaded.Focus("b") == 1.0f && loaded.Focus("a") == 0.0f, "and the focus shown settled");
        // Restoring the same state twice (rollback, then rollback again) and
        // playing on gives the same Stage, byte for byte.
        StageFixture again;
        suite.Require(static_cast<bool>(again.stage.RestoreState(read)), "the Stage restores again");
        loaded.Play(1.0f);
        again.Play(1.0f);
        suite.Expect(Json(loaded.stage.CaptureState()) == Json(again.stage.CaptureState()),
                     "two restores of one state play on identically");
        // The defaults are left out, so a save made before automatic
        // direction reads the same bytes.
        StageFixture plain;
        plain.stage.SetCharacter("a", "Assets/a.png", 1, false);
        auto state = plain.stage.CaptureState();
        state.focus.reset();
        const auto plainJson = px::progress::save_json::StageToJson(state);
        suite.Expect(!plainJson.contains("direction") && !plainJson.contains("focus"),
                     "default direction and a focus the dialogue names write nothing");
    });

    suite.Run("AReplayOfTheSameStoryLandsInTheSameState", [&] {
        const auto play = [] {
            StageFixture f;
            f.stage.SetBackground("PrismatiX-missing/room.png", true);
            f.stage.SetCharacter("a", "Assets/a.png", Stage::kSlotArranged, true);
            f.Play(0.4f);
            f.stage.SetSpeaker("a");
            f.stage.SetCharacter("b", "Assets/b.png", Stage::kSlotArranged, true);
            f.Play(0.7f);
            f.stage.SetSpeaker("b");
            f.Play(0.2f);
            const auto camera = f.stage.AutoCamera();
            return Json(f.stage.CaptureState()) + "|" + std::to_string(f.Focus("a")) + "|" +
                   std::to_string(f.Focus("b")) + "|" + std::to_string(camera.zoom) + "|" +
                   std::to_string(camera.backgroundZoom);
        };
        suite.Expect(play() == play(), "the same lines at the same times give the same Stage");
    });

    suite.Run("TheStorysLinesMoveTheFocusAndSavesAndRollbackKeepIt", [&] {
        // The pictures the Story shows (a restore checks they exist).
        const px::test::TempDirectory pictures("stage-direction");
        std::filesystem::create_directories(pictures.path / "Assets");
        for (const char* name : {"aoi.png", "kei.png"})
            std::ofstream(pictures.path / "Assets" / name, std::ios::binary) << "picture";
        StageFixture f;
        f.vfs.MountDirectory(pictures.path.string());
        px::audio::AudioEngine audio(f.vfs);
        px::RuntimeSession session({f.vfs, audio, f.renderer, f.assets});
        session.VM().SetDefaultTextSpeed(0);
        const auto program = DirectedStory();
        suite.Require(program->errors.empty(), "the Story compiles");
        suite.Require(session.StartPreparedRuntimeIr(program, "memory://direction.pxir", true), "the Story starts");
        std::uint64_t now = 1000;
        const auto frames = [&](const int count) {
            for (int frame = 0; frame < count; ++frame) session.Update(now += 16, 1.0f / 60.0f);
        };
        const auto focus = [&](const std::string& name) {
            return session.Stage().CharacterFocus(name).value_or(-1.0f);
        };
        frames(40);
        suite.Expect(focus("aoi") == 1.0f && focus("kei") == 0.0f, "the first line's speaker is in focus");
        const auto first = session.CaptureState(0, false);
        session.Advance();
        frames(40);
        suite.Expect(focus("aoi") == 0.0f && focus("kei") == 1.0f, "the next speaker comes into focus");
        session.Advance();
        frames(40);
        suite.Expect(focus("kei") == 1.0f && focus("aoi") == 0.0f, "a line with direction=off keeps it");
        // The held focus differs from the line's speaker: the save names it.
        const auto held = session.CaptureState(0, false);
        suite.Expect(held.stage.focus == std::string("kei"), "a held focus is kept with the Stage");
        // Rollback to the first line: the focus is back on its speaker.
        suite.Require(static_cast<bool>(session.RestoreState(first, now)), "rollback restores the first line");
        suite.Expect(focus("aoi") == 1.0f && focus("kei") == 0.0f, "rollback shows the first line's focus");
        suite.Expect(!first.stage.focus.has_value(), "the line's own speaker is not written twice");
        // Load the held line through its save file's JSON.
        const auto json = px::progress::save_json::StageToJson(held.stage);
        auto loaded = held;
        loaded.stage = px::progress::save_json::StageFromJson(json);
        loaded.loadedFromSave = true;
        suite.Require(static_cast<bool>(session.RestoreState(loaded, now)), "the save loads");
        suite.Expect(focus("kei") == 1.0f && focus("aoi") == 0.0f, "a loaded save shows the held focus");
        // [direction focus=off], then narration: nobody is dimmed, and skip
        // lands there at once.
        session.VM().SetFastForward(true);
        session.Advance();
        frames(2);
        suite.Expect(focus("aoi") == 1.0f && focus("kei") == 1.0f, "focus off: everyone in the light");
        suite.Expect(!session.Stage().Direction().focus, "the Story turned focus off");
        const auto off = session.CaptureState(0, false);
        suite.Expect(off.stage.direction.has_value() && !off.stage.direction->focus,
                     "and the change is saved");
    });

    return suite.Finish();
}
