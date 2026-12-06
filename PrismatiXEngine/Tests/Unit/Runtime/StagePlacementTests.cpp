// Where characters stand: named positions as fractions of the stage, the even
// spreading of characters shown without one (and closing up when one leaves),
// timed moves with easing, z, facing and anchor, and that saves keep all of
// it exactly, a move in progress included.
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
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
};

bool Near(const float value, const float expected) { return std::abs(value - expected) < 0.75f; }

}  // namespace

int main() {
    px::test::Suite suite("StagePlacement");

    suite.Run("NamedPositionsAreFractionsOfTheStage", [&] {
        StageFixture f;
        const float expected[] = {0.0f, 320.0f, 640.0f, 960.0f, 160.0f, 480.0f, 800.0f, 1120.0f};
        for (int slot = 1; slot <= 7; ++slot) {
            const std::string name = "c" + std::to_string(slot);
            f.stage.SetCharacter(name, "Assets/" + name + ".png", slot, false);
            suite.Expect(Near(f.Actor(name).x, expected[slot]), "slot stands at its fraction", name);
        }
        // Offstage: the whole picture just outside the edge it names.
        f.stage.SetCharacter("left", "Assets/left.png", Stage::kSlotOffstageLeft, false);
        f.stage.SetCharacter("right", "Assets/right.png", Stage::kSlotOffstageRight, false);
        suite.Expect(f.Actor("left").x < 0.0f, "offstage-left is left of the screen");
        suite.Expect(f.Actor("right").x > 1280.0f, "offstage-right is right of the screen");
    });

    suite.Run("CharactersWithoutAPositionSpreadEvenlyAndCloseUp", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", Stage::kSlotArranged, false);
        suite.Expect(Near(f.Actor("a").targetX, 640.0f), "one stands in the middle");
        f.stage.SetCharacter("b", "Assets/b.png", Stage::kSlotArranged, false);
        f.stage.SetCharacter("c", "Assets/c.png", Stage::kSlotArranged, false);
        suite.Expect(Near(f.Actor("a").targetX, 320.0f) && Near(f.Actor("b").targetX, 640.0f) &&
                         Near(f.Actor("c").targetX, 960.0f),
                     "three stand left, centre and right, in the order they came");
        suite.Expect(f.Actor("a").moving, "the first makes room with a short move");
        f.stage.Update(1.0f);
        suite.Expect(Near(f.Actor("a").x, 320.0f) && !f.Actor("a").moving, "the move ends where it should");
        f.stage.ClearCharacter("b", true);
        suite.Expect(Near(f.Actor("a").targetX, 426.67f) && Near(f.Actor("c").targetX, 853.33f),
                     "the others close up when one leaves");
        f.stage.Update(1.0f);
        // An explicit position takes a character out of the arranged ones.
        f.stage.SetCharacter("a", "Assets/a.png", 7, false);
        suite.Expect(Near(f.Actor("c").targetX, 640.0f), "the last arranged one stands in the middle");
        // Arrangement off: a newcomer stands in the middle and nobody moves.
        f.stage.SetAutoArrange(false);
        f.stage.SetCharacter("d", "Assets/d.png", Stage::kSlotArranged, false);
        suite.Expect(Near(f.Actor("d").x, 640.0f) && Near(f.Actor("c").targetX, 640.0f),
                     "with arrange off nobody makes room");
        suite.Expect(!f.stage.CaptureState().autoArrange, "the switch is part of the Stage state");
    });

    suite.Run("MovesEaseOverTheirDurationAndSavesKeepThem", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 1, false);
        f.stage.MoveCharacter("a", 3, 1000, "linear");
        f.stage.Update(0.5f);
        suite.Expect(Near(f.Actor("a").x, 640.0f) && f.Actor("a").moving, "halfway after half the time");
        const Stage::RuntimeState saved = f.stage.CaptureState();
        StageFixture loaded;
        suite.Require(static_cast<bool>(loaded.stage.RestoreState(saved)), "the Stage restores");
        suite.Expect(Near(loaded.Actor("a").x, 640.0f) && loaded.Actor("a").moving,
                     "a save made mid-move restores mid-move");
        f.stage.Update(0.25f);
        loaded.stage.Update(0.25f);
        suite.Expect(Near(loaded.Actor("a").x, f.Actor("a").x), "and goes on exactly as it would have");
        loaded.stage.Update(1.0f);
        suite.Expect(Near(loaded.Actor("a").x, 960.0f) && !loaded.Actor("a").moving, "and ends at right");
        // Skipping finishes a move at once.
        f.stage.SetFastForward(true);
        f.stage.MoveCharacter("a", 1, 1000, "linear");
        suite.Expect(Near(f.Actor("a").x, 320.0f) && !f.Actor("a").moving, "skip completes moves instantly");
    });

    suite.Run("ZFacingAndAnchorStayUntilChanged", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 2, false);
        f.stage.SetCharacterLook("a", {.z = 3, .flip = true, .anchor = 0.4f});
        f.stage.SetCharacter("a", "Assets/a-smile.png", 2, true);
        suite.Expect(f.Actor("a").z == 3 && f.Actor("a").flip, "an expression change keeps z and facing");
        const auto saved = f.stage.CaptureState();
        StageFixture loaded;
        suite.Require(static_cast<bool>(loaded.stage.RestoreState(saved)), "the Stage restores");
        suite.Expect(loaded.Actor("a").z == 3 && loaded.Actor("a").flip, "saves keep z and facing");
        const auto again = loaded.stage.CaptureState();
        suite.Expect(again.actors.size() == 1 && again.actors[0].anchorX == 0.4f, "saves keep the anchor");
        suite.Expect(again.nodes.size() == 1 && again.nodes[0].z == 3, "z orders the drawing");
    });

    suite.Run("ALoadedSaveShowsTheEndOfItsFades", [&] {
        StageFixture f;
        f.stage.SetCharacter("a", "Assets/a.png", 2, true);
        f.stage.SetCharacterFade("a", 2000);
        f.stage.Update(0.5f);
        suite.Expect(f.Actor("a").alpha > 0.0f && f.Actor("a").alpha < 255.0f, "a 2s fade is under way");
        suite.Expect(std::abs(f.Actor("a").alpha - 255.0f * 0.25f) < 2.0f, "an authored fade time is linear");
        f.stage.FinishFades();
        suite.Expect(f.Actor("a").alpha == 255.0f, "finishing the fades shows the end state");
    });

    suite.Run("TheBackgroundDissolveFollowsRealTime", [&] {
        StageFixture f;
        // Stand-ins: nothing to decode, so the dissolve never waits.
        f.stage.SetBackground("PrismatiX-missing/hall.png", false);
        f.stage.SetBackground("PrismatiX-missing/room.png", true, 1000);
        // A long frame: the animation step is capped at 0.1 s, the real
        // time is 0.4 s. A whole-screen transition advances by the real time.
        f.stage.Update(0.1f, 0.4f);
        suite.Expect(std::abs(f.stage.CaptureState().backgroundFade - 0.4f) < 0.001f,
                     "a 1 s dissolve is 40% through after 0.4 s of real time");
        f.stage.Update(0.1f, 0.6f);
        const auto done = f.stage.CaptureState();
        suite.Expect(done.backgroundFade == 1.0f && done.previousBackground.empty(),
                     "and ends on time");
        f.stage.SetBackground("PrismatiX-missing/hall.png", true, 1000);
        f.stage.SetFastForward(true);
        f.stage.Update(0.0f, 0.0f);
        f.stage.SetFastForward(false);
        suite.Expect(f.stage.CaptureState().backgroundFade == 1.0f, "skipping ends it at once");
    });

    return suite.Finish();
}
