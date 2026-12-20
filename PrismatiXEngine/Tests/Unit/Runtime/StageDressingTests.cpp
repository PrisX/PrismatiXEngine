// Stage dressing: weather, tone, mask, letterbox, curtain and captions fade
// in and out, finish at once while skipping, stay within their caps, and are
// saved by their targets so saves, rollback and replays land in one picture.
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
#include <iostream>
#include <string>
#include <string_view>

namespace {

using px::vn::ParticlePreset;
using px::vn::Stage;

struct StageFixture {
    px::io::VFS vfs;
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
    Stage stage{renderer, assets};
    StageFixture() { renderer.SetLogicalSize(1920, 1080, false); }
    void Play(const float seconds) {
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) stage.Update(1.0f / 60.0f);
    }
    // Particles on screen, and how many are visible at all.
    [[nodiscard]] std::pair<std::size_t, std::size_t> Visible(const std::string& layer) const {
        const auto samples = stage.SampleParticles("$particles." + layer, 1920, 1080);
        std::size_t onScreen = 0;
        for (const auto& sample : samples)
            if (sample.color.a > 0 && sample.position.x + sample.extent.x >= 0.0f && sample.position.x <= 1920.0f &&
                sample.position.y + sample.extent.y >= 0.0f && sample.position.y <= 1080.0f)
                ++onScreen;
        return {samples.size(), onScreen};
    }
};

std::string Json(const Stage::RuntimeState& state) {
    return px::progress::save_json::StageToJson(state).dump();
}

}  // namespace

int main() {
    px::test::Suite suite("StageDressing");

    suite.Run("WeatherIsAFullFieldWithinItsCap", [&] {
        struct Expectation {
            ParticlePreset preset;
            const char* name;
            std::size_t cap;
            std::size_t least;
        };
        // The caps at amount=heavy (1.8): what the docs promise.
        for (const auto& [preset, name, cap, least] :
             {Expectation{ParticlePreset::Rain, "rain", 828, 200}, Expectation{ParticlePreset::Snow, "snow", 810, 120},
              Expectation{ParticlePreset::Sakura, "petals", 297, 40}, Expectation{ParticlePreset::Dust, "dust", 108, 25},
              Expectation{ParticlePreset::Embers, "embers", 198, 30}}) {
            StageFixture f;
            suite.Require(f.stage.SetWeather("front", preset, 1.0f, 0.0f, 0), "weather starts", name);
            f.Play(0.1f);
            const auto [all, onScreen] = f.Visible("front");
            std::cout << name << ": " << onScreen << " on screen of " << all << " sampled\n";
            suite.Expect(onScreen >= least, "the field is already full when it starts", name);
            StageFixture heavy;
            (void)heavy.stage.SetWeather("front", preset, 1.8f, 0.0f, 0);
            heavy.Play(5.0f);
            suite.Expect(heavy.Visible("front").first <= cap, "heavy stays within the documented cap", name);
        }
    });

    suite.Run("WeatherFadesInAndOutAndSkipFinishesIt", [&] {
        StageFixture f;
        (void)f.stage.SetWeather("back", ParticlePreset::Snow, 1.0f, 1.0f, 2000);
        f.Play(0.5f);
        const auto alphaOf = [&] {
            float total = 0.0f;
            for (const auto& sample : f.stage.SampleParticles("$particles.back", 1920, 1080)) total += sample.color.a;
            return total;
        };
        const float early = alphaOf();
        f.Play(2.0f);
        const float full = alphaOf();
        suite.Expect(early > 0.0f && early < full * 0.7f, "the field fades in over its duration");
        f.stage.ClearWeather("back", 1000);
        f.Play(0.5f);
        suite.Expect(alphaOf() < full * 0.8f, "and out when cleared");
        f.Play(1.0f);
        suite.Expect(f.stage.SampleParticles("$particles.back", 1920, 1080).empty(), "then it is gone");
        StageFixture skip;
        skip.stage.SetFastForward(true);
        (void)skip.stage.SetWeather("front", ParticlePreset::Rain, 1.0f, 0.0f, 2000);
        skip.stage.Update(1.0f / 60.0f);
        const auto [all, onScreen] = skip.Visible("front");
        suite.Expect(onScreen > 50 && all > 0, "skipping shows the field at once");
        skip.stage.ClearWeather("", 2000);
        suite.Expect(skip.stage.SampleParticles("$particles.front", 1920, 1080).empty(), "and clears it at once");
    });

    suite.Run("ToneMaskBarsCurtainAndCaptionsFadeAndSkipFinishesThem", [&] {
        StageFixture f;
        f.stage.SetTone("evening", {255, 255, 255, 255}, 1.0f, 800);
        f.stage.SetMask("vignette", "", 0.8f, 800);
        f.stage.SetLetterbox(true, 0.12f, {0, 0, 0, 255}, 800);
        f.stage.SetCurtain(true, {0, 0, 0, 255}, 1000);
        f.stage.ShowCaption("三年前 · 東京", "place", "", 4000);
        f.stage.Update(0.3f);
        auto view = f.stage.Dressing();
        suite.Expect(view.toneLevel > 0.0f && view.toneLevel < 1.0f, "the tone is coming in");
        suite.Expect(view.letterbox > 0.0f && view.letterbox < 0.12f, "the bars are coming in");
        suite.Expect(view.curtain > 0.0f && view.curtain < 1.0f, "the curtain is falling");
        suite.Expect(f.stage.DressingMoving(), "QA sees the dressing move");
        f.Play(1.2f);
        view = f.stage.Dressing();
        suite.Expect(view.tone == "evening" && view.toneLevel == 1.0f && std::abs(view.maskAmount - 0.8f) < 1e-4f &&
                         std::abs(view.letterbox - 0.12f) < 1e-4f && view.curtain == 1.0f && view.captionShown == 1.0f,
                     "everything is in after its time");
        suite.Expect(!f.stage.DressingMoving(), "and at rest");
        // The place card leaves by itself after its time.
        f.Play(5.0f);
        suite.Expect(f.stage.Dressing().caption.empty(), "a place card leaves after its time");
        f.stage.ShowCaption("歌詞", "subtitle", "bottom", 0);
        f.Play(30.0f);
        suite.Expect(f.stage.Dressing().caption == "歌詞", "a subtitle stays until the next caption");
        f.stage.SetFastForward(true);
        f.stage.SetTone("none", {}, 1.0f, 800);
        f.stage.SetMask("none", "", 1.0f, 800);
        f.stage.SetLetterbox(false, 0.0f, {}, 800);
        f.stage.SetCurtain(false, {}, 800);
        f.stage.ShowCaption("", "", "", 0);
        f.stage.Update(1.0f / 60.0f);
        view = f.stage.Dressing();
        suite.Expect(view.tone.empty() && view.mask.empty() && view.letterbox == 0.0f && view.curtain == 0.0f &&
                         view.caption.empty(),
                     "skipping lifts everything at once");
    });

    suite.Run("SavesAndRollbackLandOnTheTarget", [&] {
        StageFixture f;
        (void)f.stage.SetWeather("front", ParticlePreset::Sakura, 1.0f, 0.5f, 1000);
        f.stage.SetTone("tint", {255, 160, 96, 255}, 0.6f, 800);
        f.stage.SetMask("scope", "", 1.0f, 800);
        f.stage.SetLetterbox(true, 0.1f, {16, 16, 16, 255}, 800);
        f.stage.ShowCaption("一年後", "place", "center", 4000);
        f.Play(0.4f);  // everything mid-fade
        const auto saved = f.stage.CaptureState();
        const auto json = px::progress::save_json::StageToJson(saved);
        suite.Expect(json.contains("dressing") && json["dressing"]["tone"]["kind"] == "tint" &&
                         json["dressing"]["letterbox"]["color"] == "101010",
                     "a save keeps every dressing by its target");
        StageFixture loaded;
        suite.Require(static_cast<bool>(loaded.stage.RestoreState(px::progress::save_json::StageFromJson(json))),
                      "the Stage restores");
        const auto view = loaded.stage.Dressing();
        suite.Expect(view.tone == "tint" && view.toneLevel == 1.0f && view.mask == "scope" && view.maskAmount == 1.0f &&
                         std::abs(view.letterbox - 0.1f) < 1e-4f && view.caption == "一年後" && view.captionShown == 1.0f,
                     "a loaded save shows it settled");
        suite.Expect(loaded.stage.SampleParticles("$particles.front", 1920, 1080).size() ==
                         f.stage.SampleParticles("$particles.front", 1920, 1080).size(),
                     "the weather goes on from the same tick");
        StageFixture again;
        suite.Require(static_cast<bool>(again.stage.RestoreState(saved)), "a rollback restores");
        loaded.Play(2.0f);
        again.Play(2.0f);
        suite.Expect(Json(loaded.stage.CaptureState()) == Json(again.stage.CaptureState()),
                     "a save and a rollback of one state play on identically");
        StageFixture clean;
        suite.Expect(!px::progress::save_json::StageToJson(clean.stage.CaptureState()).contains("dressing"),
                     "a Stage without dressing writes nothing for it");
    });

    suite.Run("CaptionsKeepClearOfTheMessageWindow", [&] {
        // The stock window's top at 75% of a 1080-line screen; a subtitle
        // band's top at 88%; no HUD at all.
        const px::Vec2 size{420.0f, 40.0f};
        for (const float safeBottom : {810.0f, 950.0f, 0.0f}) {
            for (const char* at : {"top-left", "top", "top-right", "center", "bottom-left", "bottom", "bottom-right"}) {
                for (const bool subtitle : {false, true}) {
                    const auto placed = Stage::PlaceCaption(at, subtitle, size, 1920.0f, 1080.0f, 0.0f, safeBottom);
                    const float limit = safeBottom > 0.0f ? safeBottom : 1080.0f;
                    suite.Expect(placed.y >= 0.0f && placed.y + size.y <= limit - 1080.0f * 0.02f + 0.5f &&
                                     placed.x >= 0.0f && placed.x + size.x <= 1920.0f,
                                 "a caption stays on screen and off the message window", at);
                }
            }
        }
        // Off the HUD's notice: the stock plate at the top left (40, 28,
        // 560 x 40 on 1280 x 720, here at 1920 x 1080) and the Starter's band at
        // the top centre. Every top place clears it; a bottom one never moves.
        for (const px::Rect notice : {px::Rect{60.0f, 42.0f, 840.0f, 60.0f}, px::Rect{360.0f, 24.0f, 1200.0f, 54.0f}}) {
            for (const char* at : {"top-left", "top", "top-right", "bottom-left", "bottom"}) {
                for (const bool subtitle : {false, true}) {
                    const auto placed = Stage::PlaceCaption(at, subtitle, size, 1920.0f, 1080.0f, 0.0f, 810.0f, notice);
                    const bool overlaps = placed.x < notice.x + notice.w && placed.x + size.x > notice.x &&
                                          placed.y < notice.y + notice.h && placed.y + size.y > notice.y;
                    suite.Expect(!overlaps && placed.y + size.y <= 810.0f, "a caption keeps off the notice", at);
                    if (std::string_view(at).starts_with("bottom"))
                        suite.Expect(std::abs(placed.y - Stage::PlaceCaption(at, subtitle, size, 1920.0f, 1080.0f, 0.0f,
                                                                             810.0f).y) < 0.5f,
                                     "a bottom caption is not moved by a notice at the top", at);
                }
            }
        }
        // Without a HUD a bottom caption sits where it always did.
        const auto free = Stage::PlaceCaption("bottom", true, size, 1920.0f, 1080.0f, 0.0f, 0.0f);
        suite.Expect(std::abs(free.y - (1080.0f - 1080.0f * 0.075f - size.y)) < 0.5f,
                     "without a HUD a bottom subtitle keeps its place");
        // Above the window it keeps a little room.
        const auto above = Stage::PlaceCaption("bottom-left", false, size, 1920.0f, 1080.0f, 0.0f, 810.0f);
        suite.Expect(above.y + size.y <= 810.0f - 40.0f && above.y + size.y >= 810.0f - 60.0f,
                     "a bottom caption sits just above the window");
        StageFixture f;
        f.stage.SetLetterbox(true, 0.12f, px::Color{16, 32, 48, 255}, 0);
        const auto view = f.stage.Dressing();
        suite.Expect(view.letterboxColor.r == 16 && view.letterboxColor.b == 48 && std::abs(view.letterbox - 0.12f) < 1e-4f,
                     "the HUD learns the bars' height and colour");
    });

    return suite.Finish();
}
