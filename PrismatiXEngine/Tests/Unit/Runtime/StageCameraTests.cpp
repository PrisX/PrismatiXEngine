// The 2.5D camera: depth 0 draws exactly as the Stage always did, depth
// gives parallax, the named moves land where they say, reduced motion and
// skipping land at once, and the camera and depths survive capture, restore
// and the save file, while a game that never uses them saves what it did.
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
#include <string>

namespace {

using px::vn::Stage;
using Channel = Stage::CameraChannel;

struct StageFixture {
    px::io::VFS vfs;
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
    Stage stage{renderer, assets};
    explicit StageFixture(const int width = 1920, const int height = 1080) {
        renderer.SetLogicalSize(width, height, false);
    }
    void Play(const float seconds) {
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) stage.Update(1.0f / 60.0f);
    }
};

bool Near(const float left, const float right, const float tolerance = 1e-4f) {
    return std::abs(left - right) <= tolerance;
}

std::string Json(const Stage::RuntimeState& state) {
    return px::progress::save_json::StageToJson(state).dump();
}

}  // namespace

int main() {
    px::test::Suite suite("StageCamera");

    suite.Run("DepthZeroIsTheCameraTheStageAlwaysHad", [&] {
        for (const float zoom : {0.5f, 1.0f, 1.25f, 3.0f}) {
            const auto projection = Stage::ProjectDepth(0.0f, zoom);
            suite.Expect(projection.scale == zoom && projection.pan == 1.0f && projection.opacity == 1.0f,
                         "depth 0 scales by the zoom and pans one to one", std::to_string(zoom));
        }
        // At rest any depth draws as authored.
        for (const float depth : {-0.5f, 1.0f, 3.0f, 20.0f}) {
            const auto projection = Stage::ProjectDepth(depth, 1.0f);
            suite.Expect(Near(projection.scale, 1.0f) && projection.opacity == 1.0f,
                         "at rest a target at any depth is its authored size", std::to_string(depth));
        }
    });

    suite.Run("FartherMovesLessNearerMovesMore", [&] {
        const auto far = Stage::ProjectDepth(3.0f, 1.5f);
        const auto stage = Stage::ProjectDepth(0.0f, 1.5f);
        const auto near = Stage::ProjectDepth(-0.3f, 1.5f);
        suite.Expect(far.scale < stage.scale && stage.scale < near.scale, "a zoom grows near targets fastest");
        suite.Expect(far.pan < stage.pan && stage.pan < near.pan, "a pan moves far targets least");
        suite.Expect(Near(Stage::ProjectDepth(1.0f, 1.0f).pan, 0.5f), "depth 1 follows half the pan at rest");
        // The camera passing a near target: it fades, then is gone.
        suite.Expect(Stage::ProjectDepth(-0.5f, 1.7f).opacity < 1.0f, "a target the camera reaches fades");
        suite.Expect(Stage::ProjectDepth(-0.9f, 1.2f).opacity == 0.0f, "a target behind the camera is gone");
    });

    suite.Run("ChannelsEaseAndLand", [&] {
        StageFixture fixture;
        suite.Expect(fixture.stage.MoveCamera(Channel::Rotate, -4.0f, 500), "roll eases");
        suite.Expect(fixture.stage.MoveCamera(Channel::Blur, 0.6f, 500), "depth of field eases");
        suite.Expect(fixture.stage.SetDepth("$bg", 3.0f, 500), "a depth eases");
        fixture.Play(0.25f);
        const auto middle = fixture.stage.Camera();
        suite.Expect(middle.moving && middle.rotation < 0.0f && middle.rotation > -4.0f, "halfway is between");
        fixture.Play(0.4f);
        const auto end = fixture.stage.Camera();
        suite.Expect(!end.moving && Near(end.rotation, -4.0f) && Near(end.blur, 0.6f), "the channels land");
        suite.Expect(Near(fixture.stage.DepthOf("$bg"), 3.0f), "the depth lands");
        suite.Expect(!fixture.stage.MoveCamera(Channel::Blur, 1.5f, 0), "blur past 1 is refused");
        suite.Expect(!fixture.stage.SetDepth("$bg", -1.0f, 0), "a depth at or behind the camera is refused");
        suite.Expect(fixture.stage.SetDepth("$particles", 2.0f, 0) &&
                         fixture.stage.DepthOf("$particles.back") == 2.0f &&
                         fixture.stage.DepthOf("$particles.front") == 2.0f,
                     "particles sets both weather layers");
    });

    suite.Run("NamedMovesLandWhereTheySay", [&] {
        StageFixture fixture;
        suite.Expect(fixture.stage.PlayCameraMove("push-in", "", 1.0f, 0, ""), "push-in");
        fixture.Play(0.05f);
        suite.Expect(Near(fixture.stage.Camera().zoom, 1.25f) && fixture.stage.Camera().x == 0.0f,
                     "push-in comes a quarter closer");
        suite.Expect(fixture.stage.PlayCameraMove("pan-left", "", 1.0f, 0, ""), "pan-left");
        fixture.Play(0.05f);
        const auto panned = fixture.stage.Camera();
        // The picture never shows past its edges: the slack at this zoom.
        suite.Expect(panned.x > 0.0f && panned.x <= (panned.zoom - 1.0f) * 1920.0f * 0.5f + 0.01f,
                     "a pan stays inside the picture");
        suite.Expect(fixture.stage.PlayCameraMove("rack-focus", "$bg", 1.0f, 0, ""), "rack-focus");
        fixture.stage.SetDepth("$bg", 3.0f, 0);
        suite.Expect(fixture.stage.PlayCameraMove("rack-focus", "$bg", 1.0f, 0, ""), "rack-focus again");
        fixture.Play(0.05f);
        suite.Expect(Near(fixture.stage.Camera().focus, 3.0f) && fixture.stage.Camera().blur > 0.0f,
                     "rack-focus focuses on the target's depth with depth of field on");
        suite.Expect(fixture.stage.DepthBlurRadius(3.0f) < 0.75f && fixture.stage.DepthBlurRadius(0.0f) > 4.0f,
                     "the focus plane is sharp and the characters blur");
        fixture.stage.PlayCameraMove("sway", "", 1.0f, 0, "");
        fixture.Play(0.05f);
        suite.Expect(Near(fixture.stage.Camera().sway, 0.5f), "sway");
        fixture.stage.PlayCameraMove("reset", "", 1.0f, 0, "");
        fixture.Play(0.05f);
        const auto reset = fixture.stage.Camera();
        suite.Expect(reset.zoom == 1.0f && reset.x == 0.0f && reset.blur == 0.0f && reset.sway == 0.0f &&
                         reset.focus == 0.0f && reset.rotation == 0.0f,
                     "reset brings every channel to rest");
        suite.Expect(!fixture.stage.PlayCameraMove("dolly-zoom", "", 1.0f, 0, ""), "an unknown move is refused");
    });

    suite.Run("ReducedMotionAndSkippingLandAtOnce", [&] {
        StageFixture fixture;
        fixture.stage.SetReducedMotion(true);
        fixture.stage.PlayCameraMove("push-in", "", 1.0f, 1200, "");
        fixture.stage.MoveCamera(Channel::Rotate, 3.0f, 800);
        fixture.stage.MoveCamera(Channel::Focus, 1.0f, 800);
        fixture.stage.Update(0.0f);
        const auto view = fixture.stage.Camera();
        suite.Expect(Near(view.zoom, 1.25f) && view.rotation == 3.0f, "the camera lands at once");
        suite.Expect(view.moving && view.focus < 1.0f, "a focus pull still eases");

        StageFixture skipping;
        skipping.stage.SetFastForward(true);
        skipping.stage.MoveCamera(Channel::Blur, 1.0f, 2000);
        skipping.stage.SetDepth("kei", -0.3f, 2000);
        suite.Expect(skipping.stage.Camera().blur == 1.0f && skipping.stage.DepthOf("kei") == -0.3f,
                     "skipping lands at once");
        StageFixture settled;
        settled.stage.MoveCamera(Channel::Sway, 0.4f, 2000);
        settled.stage.SettleTransitions();
        suite.Expect(settled.stage.Camera().sway == 0.4f && !settled.stage.Camera().moving,
                     "settling finishes a move");
    });

    suite.Run("CaptureRestoreAndSaveKeepTheCamera", [&] {
        StageFixture fixture;
        const std::string untouched = Json(fixture.stage.CaptureState());
        suite.Expect(untouched.find("depths") == std::string::npos && untouched.find("rotation") == std::string::npos,
                     "a game that never uses the camera saves what it always did");
        fixture.stage.SetDepth("$bg", 3.0f, 0);
        fixture.stage.MoveCamera(Channel::Rotate, -2.0f, 0);
        fixture.stage.MoveCamera(Channel::Sway, 0.5f, 0);
        fixture.stage.MoveCamera(Channel::Blur, 0.8f, 1000);
        fixture.Play(0.3f);
        const auto state = fixture.stage.CaptureState();
        const auto json = px::progress::save_json::StageToJson(state);
        const auto loaded = px::progress::save_json::StageFromJson(json);

        StageFixture restored;
        suite.Expect(static_cast<bool>(restored.stage.RestoreState(loaded)), "the saved camera restores");
        suite.Expect(Json(restored.stage.CaptureState()) == Json(state), "restore reproduces the camera");
        restored.Play(1.0f);
        fixture.Play(1.0f);
        suite.Expect(Near(restored.stage.Camera().blur, 0.8f) && Near(fixture.stage.Camera().blur, 0.8f),
                     "the move in progress finishes after a load");

        auto bad = state;
        bad.depths.emplace_back("kei", -5.0f);
        StageFixture refused;
        suite.Expect(!refused.stage.RestoreState(bad), "a save with a depth behind the camera is refused");
    });

    return suite.Finish();
}
