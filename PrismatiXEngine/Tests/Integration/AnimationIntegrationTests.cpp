#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "Engine/Animation/Timeline.h"
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Core/TypeRegistry.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/Archive.h"
#include "Engine/IO/VFS.h"
#include "Engine/Platform/Input.h"
#include "Engine/Progression/Persist.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Support/Easing.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/Actions/ActionCatalog.h"
#include "Engine/UI/Animation.h"
#include "Engine/UI/Behavior/BehaviorGraph.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/Styles/StyleResolver.h"
#include "Engine/UI/Styles/StyleSerialization.h"
#include "Engine/UI/UIRouter.h"
#include "Engine/UI/Actions/TriggerBinding.h"
#include "Engine/UI/Animation.h"
#include "Engine/UI/Behavior/BehaviorGraph.h"
#include "Engine/UI/Binding.h"
#include "Engine/UI/Control.h"
#include "Engine/UI/Theme.h"
#include "Engine/UI/UITypeRegistry.h"
#include "Engine/UI/Widgets.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Scenario/ScenarioDocument.h"
#include "Engine/VN/Scenario/StoryMap.h"
#include "Tests/TestSupport/TestHarness.h"

namespace {

int g_failures = 0;
std::string_view g_currentTest = "runtime integration setup";

void Check(bool condition, const char* message) {
    if (condition) return;
    ++g_failures;
    std::cerr << "FAIL [" << g_currentTest << "]\n"
              << "  Expected: " << message << '\n'
              << "  Actual: predicate evaluated false\n";
}
void Check(const px::Status& status, const char* message) { Check(static_cast<bool>(status), message); }

void Run(const std::string_view name, void (*test)()) {
    g_currentTest = name;
    try {
        test();
    } catch (const std::exception& error) {
        ++g_failures;
        std::cerr << "UNCAUGHT [" << name << "]: " << error.what() << '\n';
    } catch (...) {
        ++g_failures;
        std::cerr << "UNCAUGHT [" << name << "]: unknown exception\n";
    }
}


void TestUnifiedTimelineAndPresets() {
    px::animation::AnimationClip clip;
    clip.id = px::Uuid::FromName("timeline-test");
    clip.name = "Test";
    clip.duration = 1.0f;
    clip.tracks.push_back({{px::animation::TargetKind::Camera, "main", "zoom"},
                           {{0.0f, 1.0, px::animation::Curve::Linear}, {1.0f, 2.0, px::animation::Curve::EaseInOut}}});
    clip.markers.push_back({ 0.5f, "half", {} });
    px::animation::TimelinePlayer player;
    double applied = 0.0;
    int markers = 0;
    int completed = 0;
    player.SetApply([&](const px::animation::TrackBinding&, const px::Variant& value) {
        if (const auto* number = value.TryGet<double>()) applied = *number;
        return px::Status::Ok();
    });
    player.SetEvent([&](const px::animation::Marker&) { ++markers; });
    player.SetCompletion([&](px::animation::PlaybackHandle, bool cancelled) {
        if (!cancelled) ++completed;
    });
    Check(static_cast<bool>(player.Register(clip)), "valid unified animation clip should register");
    const auto handle = player.Play(clip.id, true);
    player.Update(0.6f);
    Check(handle != 0 && applied > 1.0 && applied < 2.0 && markers == 1, "timeline should sample curves and emit markers while playing");
    const auto state = player.CaptureState();
    player.Update(0.5f);
    Check(!player.Playing(handle) && completed == 1, "awaitable timeline playback should complete without blocking the thread");
    Check(player.RestoreState(state) && player.Playing(handle), "timeline playback should restore its exact mid-animation state");
    const std::string encoded = px::animation::WriteAnimationClip(clip);
    auto decoded = px::animation::ParseAnimationClip(encoded, "memory.pxanim");
    Check(decoded && decoded.Value().id == clip.id && decoded.Value().tracks.size() == 1 &&
              encoded.find("\"schemaRevision\": 1") != std::string::npos &&
              encoded.find("easeInOut") != std::string::npos,
          ".pxanim schema 2 version 4 should round-trip canonical typed keyframes exactly");
    auto unknownAnimation = nlohmann::json::parse(encoded);
    unknownAnimation["legacy"] = true;
    Check(!px::animation::ParseAnimationClip(unknownAnimation.dump(), "unknown-field.pxanim"),
          ".pxanim parsing must reject unknown fields instead of silently dropping them");
    // schemaRevision is the version: a .pxanim may leave out version 4.
    auto unversioned = nlohmann::json::parse(encoded);
    unversioned.erase("version");
    Check(static_cast<bool>(px::animation::ParseAnimationClip(unversioned.dump(), "unversioned.pxanim")),
          ".pxanim without version parses");
    unversioned["version"] = 3;
    Check(!px::animation::ParseAnimationClip(unversioned.dump(), "version-3.pxanim"), ".pxanim with another version is refused");
    px::animation::AnimationClip child;
    child.id = px::Uuid::FromName("timeline-child");
    child.name = "Child";
    child.duration = 1.0f;
    child.tracks.push_back({{px::animation::TargetKind::UI, "panel", "alpha"},
                            {{0.0f, 0.0, px::animation::Curve::Linear}, {1.0f, 1.0, px::animation::Curve::Linear}}});
    px::animation::AnimationClip parent;
    parent.id = px::Uuid::FromName("timeline-parent");
    parent.name = "Parent";
    parent.duration = 2.0f;
    parent.nested.push_back({ 0.5f, child.id, 2.0f });
    Check(player.Register(child) && player.Register(parent), "nested clips should register as ordinary reusable animation assets");
    const auto nestedHandle = player.Play(parent.id);
    player.Update(0.75f);
    Check(nestedHandle != 0 && applied > 0.4 && applied < 0.6, "nested clips should be sampled with start offset and speed");
    Check(px::animation::OfficialPresets().size() >= 35, "official preset library should cover text, actor, screen, and UI effects");
}

void TestTimelinePlaybackContract() {
    px::animation::AnimationClip child;
    child.id = px::Uuid::FromName("timeline-contract-child");
    child.name = "Looping child";
    child.duration = 0.5f;
    child.loop = true;
    child.markers.push_back({0.25f, "child-quarter", {}, "child-quarter"});

    px::animation::AnimationClip root;
    root.id = px::Uuid::FromName("timeline-contract-root");
    root.name = "Looping root";
    root.duration = 1.0f;
    root.loop = true;
    root.markers.push_back({0.75f, "root-three-quarter", {}, "root-marker"});
    root.nested.push_back({0.25f, child.id, 2.0f});

    px::animation::TimelinePlayer player;
    int rootMarkers = 0;
    int childMarkers = 0;
    std::vector<px::animation::MarkerEvent> events;
    player.SetDetailedEvent([&](const px::animation::MarkerEvent& event) {
        events.push_back(event);
        if (event.clip == root.id) ++rootMarkers;
        if (event.clip == child.id) ++childMarkers;
    });
    Check(player.Register(child) && player.Register(root),
          "nested looping Timeline contract clips should register");
    auto played = player.PlayChecked(root.id, true);
    Check(static_cast<bool>(played),
          "checked Timeline playback should report initial apply errors");
    if (!played) return;
    const auto handle = played.Value();

    Check(player.Update(2.6f) && rootMarkers == 2 && childMarkers == 7 &&
              events.size() == 9,
          "root, nested, loop, and multi-wrap markers must each fire once");
    Check(std::ranges::is_sorted(events, std::ranges::less{},
                                 [&](const auto& event) {
              return static_cast<double>(event.playbackLoopIteration) +
                     (event.clip == root.id ? event.marker.time
                                            : 0.25 +
                                                  (event.loopIteration * 0.5 +
                                                   event.marker.time) /
                                                      2.0);
          }),
          "nested marker callbacks must retain chronological crossing order");
    Check(events.front().handle == handle &&
              events.front().playbackClip == root.id &&
              events.front().clip == child.id &&
              events.front().clipName == child.name,
          "detailed marker payload must identify playback and nested source clips");

    const auto checkpoint = player.CaptureState();
    const auto markersAtCheckpoint = events.size();
    Check(checkpoint.size() == 1 && checkpoint.front().loopIteration == 2 &&
              player.RestoreState(checkpoint) &&
              events.size() == markersAtCheckpoint && player.Update(0.0f) &&
              events.size() == markersAtCheckpoint,
          "capture/restore and zero-delta updates must not replay marker crossings");
    Check(player.Pause(handle) && player.Paused(handle) &&
              player.Active(handle),
          "active Timeline playback should pause with an explicit status");
    const auto paused = player.CaptureState();
    Check(player.Update(1.0f) && player.CaptureState().front().position ==
                                     paused.front().position &&
              player.Resume(handle) && player.Playing(handle),
          "paused playback must remain stationary and resume deterministically");
    const auto beforeSeekMarkers = events.size();
    Check(player.Seek(handle, 0.9f) && events.size() == beforeSeekMarkers,
          "seek must apply a sample without synthesizing marker crossings");
    Check(player.Finish(handle) &&
              player.GetStatus(handle) ==
                  px::animation::PlaybackStatus::Completed &&
              !player.Active(handle),
          "finish must apply the terminal pose and retain bounded status");
    const auto terminalCheckpoint = player.CaptureState();
    const auto beforeTerminalRestore = events.size();
    Check(player.RestoreState(terminalCheckpoint) &&
              player.GetStatus(handle) ==
                  px::animation::PlaybackStatus::Completed &&
              events.size() == beforeTerminalRestore,
          "terminal status must survive restore without marker replay");

    px::animation::AnimationClip failing;
    failing.id = px::Uuid::FromName("timeline-contract-failing");
    failing.name = "Failing binding";
    failing.duration = 1.0f;
    failing.tracks.push_back(
        {{px::animation::TargetKind::UI, "panel", "opacity"},
         {{0.0f, 0.0, px::animation::Curve::Linear},
          {1.0f, 1.0, px::animation::Curve::Linear}}});
    Check(player.Register(failing), "failing Timeline test clip should register");
    player.SetApply([](const px::animation::TrackBinding&,
                       const px::Variant& value) {
        const auto* number = value.TryGet<double>();
        if (!number || *number <= 0.5) return px::Status::Ok();
        px::diag::Diagnostic diagnostic;
        diagnostic.severity = px::diag::Severity::Error;
        diagnostic.code = "PXTEST_TIMELINE_APPLY";
        diagnostic.category = "Test.Animation";
        diagnostic.message = "intentional Timeline apply failure";
        return px::Status::Fail(std::move(diagnostic));
    });
    auto failingPlayback = player.PlayChecked(failing.id);
    Check(static_cast<bool>(failingPlayback),
          "initial Timeline sample should start when apply succeeds");
    if (failingPlayback) {
        const auto failingHandle = failingPlayback.Value();
        Check(!player.Update(0.75f) &&
                  player.GetStatus(failingHandle) ==
                      px::animation::PlaybackStatus::Failed &&
                  player.GetError(failingHandle) &&
                  !player.GetError(failingHandle)->empty(),
              "Update must surface ApplyAt errors and preserve failure diagnostics");
    }

    player.SetApply({});
    px::animation::AnimationClip shortClip;
    shortClip.id = px::Uuid::FromName("timeline-contract-terminal-bound");
    shortClip.name = "Terminal history bound";
    shortClip.duration = 0.01f;
    Check(player.Register(shortClip), "terminal history test clip should register");
    px::animation::PlaybackHandle newest = 0;
    for (std::size_t index = 0;
         index < px::animation::TimelinePlayer::TerminalHistoryLimit + 32;
         ++index) {
        newest = player.Play(shortClip.id);
        Check(newest != 0 && player.Update(0.02f),
              "short Timeline playback should complete for pruning coverage");
    }
    Check(player.TerminalHistorySize() ==
              px::animation::TimelinePlayer::TerminalHistoryLimit &&
              player.GetStatus(newest) ==
                  px::animation::PlaybackStatus::Completed,
          "terminal handle history must remain bounded while retaining recent status");
}

void TestStageMotionStoryPlaybackAndRestore() {
    px::test::TempDirectory temp("stage-motion-story");
    constexpr auto motion = R"({
      "format":"PrismatiXMotion","schemaRevision":1,"id":"stage-intro",
      "canvas":{"width":320,"height":120},"duration":1,"loop":false,
      "layers":[{"id":"root","kind":"group"}],"tracks":[],
      "markers":[{"id":"chime","time":0.5,"audio":"chime.ogg","bus":"se"}]})";
    Check(px::sdk::ParseMotion(motion).Valid(),
          "minimal grouped Stage motion is a valid reusable composition");
    {
        std::ofstream out(temp.path / "intro.pxmotion", std::ios::binary);
        out << motion;
    }
    {
        std::ofstream out(temp.path / "chime.ogg", std::ios::binary);
        out << "fixture";
    }
    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());
    px::audio::AudioEngine audio(vfs);
    px::graphics::AssetCache assets(nullptr, vfs);
    px::graphics::Renderer2D renderer(nullptr, assets);
    px::vn::Stage stage(renderer, assets);
    int markers = 0;
    int finishes = 0;
    stage.SetMotionCallbacks([&](const px::sdk::MotionAudioMarker&) { ++markers; },
                             [&] { ++finishes; });
    Check(stage.PlayMotion("intro.pxmotion", 1.0, true),
          "Stage accepts a valid awaited motion resource");
    stage.Update(0.4f);
    const auto checkpoint = stage.CaptureState();
    Check(checkpoint.motion && checkpoint.motion->awaiting &&
              checkpoint.motion->position > 0.39 && markers == 0,
          "Stage captures the active motion position before its audio marker");
    Check(stage.RestoreState(checkpoint),
          "Stage restores the motion descriptor and sampled position");
    stage.Update(0.2f);
    Check(markers == 1 && stage.MotionPlaying(),
          "restored motion emits the crossed marker once");
    stage.Update(0.5f);
    Check(finishes == 1 && !stage.MotionPlaying(),
          "awaited motion completes and releases its waiter once");
    Check(!stage.PlayMotion("missing.pxmotion") &&
              !stage.PlayMotion("intro.pxmotion", 0.0),
          "Stage rejects missing descriptors and invalid speed");

    px::RuntimeSession runtime({vfs, audio, renderer, assets});
    const nlohmann::json ir{
        {"format", "PrismatiXRuntimeIR"}, {"schemaRevision", 1},
        {"documentId", "motion-story"}, {"committedRevision", 0},
        {"operations", nlohmann::json::array({
            {{"operationId", "motion"}, {"sourceId", "motion"},
             {"kind", "timeline"}, {"text", ""},
             {"arguments", {{"mode", "stage-motion"},
                            {"timeline", "intro.pxmotion"},
                            {"await", "true"}}}},
            {{"operationId", "end"}, {"sourceId", "end"},
             {"kind", "endStory"}, {"text", ""},
             {"arguments", nlohmann::json::object()}}
        })}};
    Check(runtime.StartRuntimeIrText(ir.dump(), "motion-story.pxir"),
          "Runtime IR starts a Story motion command");
    Check(runtime.CaptureState().vm.state == px::vn::VMState::WaitingExternal,
          "Story await suspends VM until Stage motion completes");
    runtime.Update(400, 0.4f);
    const auto active = runtime.CaptureState();
    Check(active.stage.motion && active.stage.motion->awaiting &&
              active.stage.motion->position > 0.39,
          "Runtime checkpoint keeps awaited Stage motion position");
    Check(runtime.RestoreState(active, 400),
          "Runtime restores an awaited Stage motion transactionally");
    runtime.Update(1100, 0.7f);
    Check(runtime.CaptureState().vm.state == px::vn::VMState::Finished &&
              !runtime.Stage().MotionPlaying(),
          "restored motion completion resumes and finishes Story");

    px::RuntimeSession cameraRuntime({vfs, audio, renderer, assets});
    const nlohmann::json cameraIr{
        {"format", "PrismatiXRuntimeIR"}, {"schemaRevision", 1},
        {"documentId", "camera-story"}, {"committedRevision", 0},
        {"operations", nlohmann::json::array({
            {{"operationId", "pan"}, {"sourceId", "pan"},
             {"kind", "camera"}, {"text", ""},
             {"arguments", {{"x", "120"}, {"y", "-30"}, {"zoom", "1.2"},
                            {"duration", "1s"}, {"ease", "linear"}}}},
            {{"operationId", "end"}, {"sourceId", "end"},
             {"kind", "endStory"}, {"text", ""},
             {"arguments", nlohmann::json::object()}}
        })}};
    Check(cameraRuntime.StartRuntimeIrText(cameraIr.dump(), "camera-story.pxir"),
          "Runtime IR starts an inline Story camera command");
    cameraRuntime.Update(500, 0.5f);
    const auto halfway = cameraRuntime.CaptureState();
    Check(std::abs(halfway.stage.cameraX - 60.0f) < .01f &&
              halfway.vm.state == px::vn::VMState::WaitingTimer,
          "inline camera pans while Story waits by default");
    cameraRuntime.Update(1000, 0.5f);
    const auto completed = cameraRuntime.CaptureState();
    Check(std::abs(completed.stage.cameraX - 120.0f) < .01f &&
              std::abs(completed.stage.cameraY + 30.0f) < .01f &&
              std::abs(completed.stage.cameraZoom - 1.2f) < .01f &&
              completed.vm.state == px::vn::VMState::Finished,
          "inline camera reaches its target and releases Story");

    px::RuntimeSession framingRuntime({vfs, audio, renderer, assets});
    const auto op = [](const char* id, const char* kind, nlohmann::json arguments) {
        return nlohmann::json{{"operationId", id}, {"sourceId", id}, {"kind", kind},
                              {"text", ""}, {"arguments", std::move(arguments)}};
    };
    const nlohmann::json framingIr{
        {"format", "PrismatiXRuntimeIR"}, {"schemaRevision", 1},
        {"documentId", "framing-story"}, {"committedRevision", 0},
        {"operations", nlohmann::json::array({
            op("frame", "background", {{"asset", "wide.png"}, {"transition", "false"},
                                       {"x", "-800"}, {"y", "-473"}, {"zoom", "0.9"},
                                       {"anchor", "1920,1126"}}),
            op("pan", "background", {{"asset", "wide.png"}, {"x", "-600"},
                                     {"duration", "1s"}, {"ease", "linear"}}),
            op("cg", "image", {{"name", "cg1"}, {"asset", "event.png"}, {"x", "10"},
                               {"zoom", "0.5"}, {"anchor", "100,50"}, {"alpha", "255"},
                               {"z", "9"}, {"duration", "1s"}, {"ease", "linear"}}),
            op("trans", "transition", {{"duration", "500ms"}}),
            op("clear", "hideImage", {{"name", "*"}, {"duration", "1s"}}),
            op("end", "endStory", nlohmann::json::object())})}};
    Check(framingRuntime.StartRuntimeIrText(framingIr.dump(), "framing-story.pxir"),
          "Runtime IR starts framed images and a screen transition");
    const auto framed = framingRuntime.CaptureState();
    const auto layer = std::ranges::find_if(framed.stage.layers, [](const auto& saved) {
        return saved.name == "cg1";
    });
    Check(framed.stage.backgroundPlacement &&
              framed.stage.backgroundPlacement->anchored &&
              std::abs(framed.stage.backgroundPlacement->anchorX - 1920.0f) < .01f &&
              std::abs(framed.stage.backgroundPlacement->x + 800.0f) < .01f &&
              std::abs(framed.stage.backgroundPlacement->zoom - 0.9f) < .01f,
          "a framed background keeps its anchor and eases from its previous framing");
    Check(layer != framed.stage.layers.end() && layer->anchored &&
              std::abs(layer->anchorX - 100.0f) < .01f && layer->alpha == 0 &&
              layer->z == 9,
          "a new image layer with a duration fades in from transparent");
    Check(framed.vm.state == px::vn::VMState::WaitingTimer,
          "a screen transition holds the Story for its duration");
    framingRuntime.Update(500, 0.5f);
    const auto framingMidpoint = framingRuntime.CaptureState();
    const auto fading = std::ranges::find_if(framingMidpoint.stage.layers, [](const auto& saved) {
        return saved.name == "cg1";
    });
    Check(std::abs(framingMidpoint.stage.backgroundPlacement->x + 700.0f) < .5f,
          "the framed background pans with its authored ease");
    Check(fading != framingMidpoint.stage.layers.end(),
          "a hidden image stays while it fades out");
    Check(framingMidpoint.vm.state == px::vn::VMState::Finished,
          "the transition wait releases the Story");
    framingRuntime.Stage().ClearAll();
    Check(framingRuntime.Stage().RestoreState(framingMidpoint.stage),
          "framing, anchors, and a fading layer restore from a save");
    framingRuntime.Update(1500, 1.0f);
    const auto finished = framingRuntime.CaptureState();
    Check(std::abs(finished.stage.backgroundPlacement->x + 600.0f) < .01f &&
              finished.stage.layers.empty(),
          "the pan reaches its target and a hidden image is removed after fading");
}

void TestCanonicalTimelineRuntime() {
    px::test::TempDirectory temp("canonical-timeline");
    px::animation::AnimationClip child;
    child.id = px::Uuid::FromName("canonical-timeline-child");
    child.name = "Nested fade";
    child.duration = 1.0f;
    child.tracks.push_back({
        {px::animation::TargetKind::UI, "panel", "opacity"},
        {{0.0f, 0.0, px::animation::Curve::Linear},
         {1.0f, 1.0, px::animation::Curve::Linear}}});
    {
        std::ofstream output(temp.path / "child.pxanim", std::ios::binary);
        output << px::animation::WriteAnimationClip(child);
    }
    const nlohmann::json timeline{
        {"format", "PrismatiXTimeline"},
        {"schemaRevision", 1},
        {"id", "chapter01.intro"},
        {"name", "Chapter intro"},
        {"duration", 2.0},
        {"tracks", nlohmann::json::array()},
        {"markers", nlohmann::json::array({
            {{"id", "dialogue-in"}, {"time", 1.0},
             {"name", "dialogue"},
             {"payload", {{"route", "intro"},
                          {"flags", nlohmann::json::array({true, false})}}}}
        })},
        {"nestedClips", nlohmann::json::array({
            {{"start", 0.5}, {"clip", "child.pxanim"}, {"speed", 2.0}}
        })}}
    ;
    {
        std::ofstream output(temp.path / "intro.pxtimeline", std::ios::binary);
        output << timeline.dump(2);
    }

    auto parsed = px::animation::ParseTimeline(timeline.dump(), "intro.pxtimeline");
    Check(parsed && parsed.Value().id == "chapter01.intro" &&
              parsed.Value().clip.markers.size() == 1 &&
              parsed.Value().clip.markers.front().id == "dialogue-in" &&
              parsed.Value().nestedClips.size() == 1,
          "canonical .pxtimeline must adapt identities, markers, and nested resources into the unified model");
    // JSON writes 1 and 1.6 alike: a zoom keyed 1, 1.6, 1 is one number track.
    auto zoom = timeline;
    zoom["nestedClips"] = nlohmann::json::array();
    zoom["tracks"] = nlohmann::json::array({
        {{"id", "zoom"},
         {"binding", {{"kind", "camera"}, {"target", "main"}, {"property", "zoom"}}},
         {"keyframes", nlohmann::json::array({
             {{"time", 0.0}, {"value", 1}, {"easing", "easeInOut"}},
             {{"time", 1.0}, {"value", 1.6}, {"easing", "easeInOut"}},
             {{"time", 2.0}, {"value", 1}, {"easing", "linear"}}})}}});
    auto mixed = px::animation::ParseTimeline(zoom.dump(), "zoom.pxtimeline");
    Check(mixed && static_cast<bool>(mixed.Value().clip.Validate("zoom.pxtimeline")) &&
              mixed.Value().clip.tracks.front().keys.front().value.TryGet<double>() != nullptr,
          "a timeline track keyed with whole and fractional numbers must be one number track");
    auto looping = timeline;
    looping["loop"] = true;
    const auto looped = px::animation::ParseTimeline(looping.dump(), "loop.pxtimeline");
    Check(looped && looped.Value().clip.loop && parsed && !parsed.Value().clip.loop,
          ".pxtimeline loops when it says so (default false), as a .pxanim can");
    looping["loop"] = "yes";
    Check(!px::animation::ParseTimeline(looping.dump(), "loop.pxtimeline"), ".pxtimeline loop must be a boolean");
    auto unknown = timeline;
    unknown["legacyTimeline"] = true;
    Check(!px::animation::ParseTimeline(unknown.dump(), "unknown.pxtimeline"),
          "canonical Timeline parser must reject unknown fields");

    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());
    px::audio::AudioEngine audio(vfs);
    px::graphics::AssetCache assets(nullptr, vfs);
    px::graphics::Renderer2D renderer(nullptr, assets);
    px::RuntimeSession runtime({vfs, audio, renderer, assets});
    Check(!renderer.SupportsStagePostEffects() &&
              !runtime.Stage().ApplyAnimationProperty(
                  "$camera", "blur", px::Variant(0.5)) &&
              runtime.Stage().ApplyAnimationProperty(
                  "$camera", "fade", px::Variant(0.5)),
          "basic graphics tier must reject unsupported post effects instead of returning a visual no-op");
    Check(runtime.Stage().ApplyAnimationProperty(
              "$camera", "pan", px::Variant(0.5)),
          "camera pan preset must bind to the Stage");
    runtime.Stage().Update(0.016f);
    Check(renderer.CameraOffset().x != 0.0f,
          "camera pan must visibly affect Stage rendering coordinates");

    std::size_t actorPresetCount = 0;
    for (const auto& preset : px::animation::OfficialPresets()) {
        if (!preset.name.starts_with("Actor/")) continue;
        ++actorPresetCount;
        Check(preset.tracks.size() == 1,
              "each public actor preset must have one conformance track");
        if (preset.tracks.size() != 1) continue;
        runtime.Stage().ClearAll();
        runtime.Stage().SetCharacter("hero", "hero.png", 2, false, 13.0f, -7.0f,
                                     1.25f);
        const auto authored = runtime.Stage().CaptureState().actors.front();
        const std::string& property = preset.tracks.front().binding.property;
        Check(runtime.Stage().ApplyAnimationProperty(
                  "hero", property, px::Variant(0.43)),
              "every advertised actor effect must bind to the Stage runtime");
        const auto effected = runtime.Stage().CaptureState().actors.front();
        const bool visibleMutation =
            std::abs(effected.effectOffsetX - authored.effectOffsetX) > .001f ||
            std::abs(effected.effectOffsetY - authored.effectOffsetY) > .001f ||
            std::abs(effected.effectScale - authored.effectScale) > .001f ||
            std::abs(effected.effectAlpha - authored.effectAlpha) > .001f;
        Check(visibleMutation,
              "every advertised actor effect must produce a visible transient channel");
        Check(std::abs(effected.offsetX - 13.0f) < .001f &&
                  std::abs(effected.offsetY + 7.0f) < .001f &&
                  std::abs(effected.scale - 1.25f) < .001f,
              "actor effects must compose with rather than overwrite authored pose");
        const auto checkpoint = runtime.Stage().CaptureState();
        runtime.Stage().ClearAll();
        Check(runtime.Stage().RestoreState(checkpoint),
              "actor effect channels must restore from runtime state");
        const auto restoredEffect = runtime.Stage().CaptureState().actors.front();
        Check(std::abs(restoredEffect.effectOffsetX - effected.effectOffsetX) < .001f &&
                  std::abs(restoredEffect.effectOffsetY - effected.effectOffsetY) < .001f &&
                  std::abs(restoredEffect.effectScale - effected.effectScale) < .001f &&
                  std::abs(restoredEffect.effectAlpha - effected.effectAlpha) < .001f,
              "mid-effect actor save/rollback must reproduce the same transient pose");
    }
    Check(actorPresetCount == 11,
          "actor conformance must cover the complete published preset catalog");
    runtime.Stage().ClearAll();

    px::vn::Stage::TweenSpec cameraPan;
    cameraPan.hasX = true;
    cameraPan.x = 120.0f;
    cameraPan.hasY = true;
    cameraPan.y = -30.0f;
    cameraPan.hasScale = true;
    cameraPan.scale = 1.2f;
    cameraPan.durationMs = 1000;
    cameraPan.ease = "linear";
    Check(runtime.Stage().Animate("$camera", cameraPan),
          "camera pan and zoom should start without a motion resource");
    runtime.Stage().Update(0.5f);
    const auto cameraMidpoint = runtime.Stage().CaptureState();
    Check(std::abs(cameraMidpoint.cameraX - 60.0f) < .01f &&
              std::abs(cameraMidpoint.cameraY + 15.0f) < .01f &&
              std::abs(cameraMidpoint.cameraZoom - 1.1f) < .01f &&
              cameraMidpoint.tweens.size() == 1,
          "camera tween should interpolate all authored channels");
    runtime.Stage().ClearAll();
    Check(runtime.Stage().RestoreState(cameraMidpoint),
          "mid-pan camera and tween should restore together");
    runtime.Stage().Update(0.5f);
    const auto cameraEndpoint = runtime.Stage().CaptureState();
    Check(std::abs(cameraEndpoint.cameraX - 120.0f) < .01f &&
              std::abs(cameraEndpoint.cameraY + 30.0f) < .01f &&
              std::abs(cameraEndpoint.cameraZoom - 1.2f) < .01f &&
              cameraEndpoint.tweens.empty(),
          "restored camera pan should reach its original target");
    Check(!runtime.Stage().Animate("$camera", px::vn::Stage::TweenSpec{
              .hasScale = true, .scale = 0.0f}),
          "camera zoom must stay positive");
    runtime.Stage().ClearAll();

    double applied = -1.0;
    int markers = 0;
    runtime.SetAnimationTargetHandler(
        px::animation::TargetKind::UI,
        [&](const px::animation::TrackBinding& binding,
            const px::Variant& value) {
            const auto* number = value.TryGet<double>();
            if (binding.target == "panel" && binding.property == "opacity" &&
                number)
                applied = *number;
            return px::Status::Ok();
        });
    runtime.Timeline().SetEvent([&](const px::animation::Marker& marker) {
        if (marker.id == "dialogue-in") ++markers;
    });
    const auto played = runtime.PlayTimelineAsset("intro.pxtimeline");
    Check(played && runtime.Timeline().RegisteredClips().contains(child.id),
          "RuntimeSession must recursively load canonical Timeline nested .pxanim resources through VFS");
    if (!played) return;
    const auto handle = played.Value();
    const auto registeredCount = runtime.Timeline().RegisteredClips().size();
    for (int index = 0; index < 10'000; ++index) {
        const float position = static_cast<float>(index % 2000) / 1000.0f;
        Check(runtime.Timeline().Seek(handle, position),
              "high-frequency Timeline seek must remain valid");
    }
    Check(runtime.Timeline().RegisteredClips().size() == registeredCount &&
              runtime.Timeline().CaptureState().size() == 1,
          "high-frequency Timeline scrubbing must not reload assets or restart playback");
    Check(runtime.Timeline().Seek(handle, 0.75f) &&
              applied > 0.49 && applied < 0.51,
          "nested Timeline sampling must apply start offsets and speed deterministically");
    const auto checkpoint = runtime.Timeline().CaptureState();
    Check(runtime.Timeline().Seek(handle, 1.75f) && applied > 0.99 &&
              runtime.Timeline().RestoreState(checkpoint) &&
              applied > 0.49 && applied < 0.51,
          "canonical Timeline playback must capture and restore exact sampled state");
    Check(runtime.Timeline().Seek(handle, 0.0f) &&
              (runtime.Timeline().Update(1.1f), markers == 1),
          "canonical Timeline markers must fire exactly once when playback crosses them");

    runtime.Variables().SetValue("restoreGuard", px::Variant(std::int64_t{7}),
                                 px::vn::VariableScope::Session);
    const auto beforeFailedRestore = runtime.CaptureState();
    auto invalidRestore = beforeFailedRestore;
    invalidRestore.typedVariables["restoreGuard"] = px::Variant(std::int64_t{99});
    px::vn::Stage::SavedTween invalidTween;
    invalidTween.target = "broken";
    invalidTween.duration = 0.0f;
    invalidRestore.stage.tweens.push_back(std::move(invalidTween));
    Check(!runtime.RestoreState(invalidRestore),
          "late-stage invalid restore must be rejected");
    const auto* restoredGuard = runtime.Variables().GetValue("restoreGuard");
    const auto afterFailedRestoreTimeline = runtime.Timeline().CaptureState();
    Check(restoredGuard && restoredGuard->TryGet<std::int64_t>() &&
              *restoredGuard->TryGet<std::int64_t>() == 7 &&
              afterFailedRestoreTimeline.size() == beforeFailedRestore.timelines.size() &&
              !afterFailedRestoreTimeline.empty() &&
              afterFailedRestoreTimeline.front().handle ==
                  beforeFailedRestore.timelines.front().handle &&
              std::abs(afterFailedRestoreTimeline.front().position -
                       beforeFailedRestore.timelines.front().position) < .001f,
              "failed restore must roll variables and timeline back to the exact previous session");

    auto preparedState = beforeFailedRestore;
    preparedState.typedVariables["restoreGuard"] =
        px::Variant(std::int64_t{42});
    auto prepared = runtime.PrepareRestore(preparedState);
    const auto* guardBeforeCommit = runtime.Variables().GetValue("restoreGuard");
    Check(prepared && guardBeforeCommit &&
              guardBeforeCommit->TryGet<std::int64_t>() &&
              *guardBeforeCommit->TryGet<std::int64_t>() == 7,
          "PrepareRestore must validate a detached candidate without mutating the live session");
    Check(prepared && runtime.CommitRestore(prepared.TakeValue()),
          "a prepared restore must commit through the explicit frame-boundary API");
    const auto* guardAfterCommit = runtime.Variables().GetValue("restoreGuard");
    Check(guardAfterCommit && guardAfterCommit->TryGet<std::int64_t>() &&
              *guardAfterCommit->TryGet<std::int64_t>() == 42,
          "CommitRestore must publish the prepared candidate atomically");

    px::animation::AnimationClip ghostClip;
    ghostClip.id = px::Uuid::FromName("restore.ghost.clip");
    ghostClip.name = "Ghost";
    ghostClip.duration = 0.1f;
    ghostClip.tracks.push_back(
        {{px::animation::TargetKind::Stage, "$camera", "zoom"},
         {{0.0f, 1.0, px::animation::Curve::Linear},
          {0.1f, 1.0, px::animation::Curve::Linear}}});
    Check(runtime.Timeline().Register(std::move(ghostClip)) &&
              runtime.RestoreState(beforeFailedRestore) &&
              runtime.Timeline().Find(
                  px::Uuid::FromName("restore.ghost.clip")) == nullptr,
          "restore must replace the compiled Timeline library instead of retaining ghost clips");

    runtime.Variables().SetValue("chapter", px::Variant(std::int64_t{1}),
                                 px::vn::VariableScope::Session);
    runtime.Variables().SetValue("textSpeed", px::Variant(1.0),
                                 px::vn::VariableScope::Profile);
    const auto scopedCheckpoint = runtime.CaptureState();
    runtime.Variables().SetValue("chapter", px::Variant(std::int64_t{2}),
                                 px::vn::VariableScope::Session);
    runtime.Variables().SetValue("textSpeed", px::Variant(1.5),
                                 px::vn::VariableScope::Profile);
    Check(runtime.RestoreState(scopedCheckpoint),
          "a valid scoped-variable checkpoint restores");
    const auto* restoredSession = runtime.Variables().GetValue("chapter");
    const auto* retainedProfile = runtime.Variables().GetValue("textSpeed");
    Check(restoredSession && restoredSession->TryGet<std::int64_t>() &&
              *restoredSession->TryGet<std::int64_t>() == 1 &&
              retainedProfile && retainedProfile->TryGet<double>() &&
              *retainedProfile->TryGet<double>() == 1.5 &&
              !scopedCheckpoint.typedVariables.contains("textSpeed"),
          "save and rollback rewind session values without rewinding profile values");
}


void TestEmbeddedUIAnimationParity() {
    Check(px::ui::RegisterBuiltinUITypes(), "built-in UI types should register for animation playback");
    px::ui::Control control("Animated");
    px::ui::AnimationClip clip;
    clip.id = px::Uuid::Random();
    clip.name = "Default";
    clip.duration = 1.0f;
    clip.tracks.push_back({.node = control.Id(),
                           .property = "opacity",
                           .keys = {{0.0f, 1.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear},
                                    {1.0f, 0.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear}}});
    px::ui::UIAnimationLibrary library;
    const px::Uuid clipId = clip.id, stateId = px::Uuid::Random();
    library.clips.push_back(std::move(clip));
    library.machine.entry = stateId;
    library.machine.states.push_back({ stateId, "Default", clipId, { 80, 80 } });
    const auto parsed = px::ui::ParseUIAnimationLibrary(px::ui::WriteUIAnimationLibrary(library));
    Check(static_cast<bool>(parsed), "the Animation Library used by Preview and Player round-trips");
    if (parsed) {
        px::ui::AnimationPlayer player(control);
        const auto* loadedClip = parsed.Value().FindClip(clipId);
        Check(loadedClip && player.Play(*loadedClip), "embedded UI Clip should start");
        Check(player.Seek(.5f), "UI Clip should scrub to an arbitrary time");
        Check(std::abs(control.Opacity() - .5f) < .001f, "Editor scrub and runtime playback must use the same typed property interpolation");
        Check(player.Stop(true), "stopping UI animation should restore the authored value");
        Check(std::abs(control.Opacity() - 1.0f) < .001f, "animation preview must restore the design state");
    }
    Check(!px::ui::ParseUIAnimationLibrary(px::VariantObject{}), "malformed Animation Libraries must fail to parse");
}

void TestStepEaseReachesItsValue() {
    // steps(1, jump-end): hold the previous value, land on the key's own.
    Check(px::support::EaseStep(0.0f) == 0.0f && px::support::EaseStep(0.999f) == 0.0f &&
              px::support::EaseStep(1.0f) == 1.0f,
          "a step ease holds until the end of its segment and then reaches 1");
    Check(px::ui::RegisterBuiltinUITypes(), "built-in UI types register for animation playback");
    auto root = std::make_unique<px::ui::Control>("StepEase");
    px::ui::AnimationClip clip;
    clip.id = px::Uuid::Random();
    clip.name = "Step";
    clip.duration = 1.0f;
    clip.tracks.push_back({.node = root->Id(), .property = "opacity",
                           .keys = {{0.0f, 1.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear},
                                    {0.5f, 0.25, px::ui::Ease::Step, px::ui::KeyInterpolation::Linear},
                                    {1.0f, 0.0, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear}}});
    px::ui::AnimationPlayer player(*root);
    Check(player.Play(clip), "step clip starts");
    const auto opacityAt = [&](const float time) {
        return player.Seek(time) ? root->Opacity() : -1.0f;
    };
    Check(opacityAt(0.25f) == 1.0f && opacityAt(0.4999f) == 1.0f,
          "a step key keeps the previous value before its time");
    Check(opacityAt(0.5f) == 0.25f && std::abs(opacityAt(0.75f) - 0.125f) < 1e-6f,
          "a step key shows its own value from its time on");
}

void TestUIAnimationStateMachine() {
    auto root = std::make_unique<px::ui::Control>("AnimationMachine");
    const px::Uuid target = root->Id();
    px::ui::UIAnimationController controller(*root);
    const px::Uuid idleClipId = px::Uuid::Random(), hoverClipId = px::Uuid::Random(), pressedClipId = px::Uuid::Random();
    const auto makeClip = [&](const px::Uuid& id, std::string name, double opacity) {
        px::ui::AnimationClip clip;
        clip.id = id;
        clip.name = std::move(name);
        clip.duration = 1.0f;
        clip.tracks.push_back({.node = target,
                               .property = "opacity",
                               .keys = {{0.0f, opacity, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear},
                                        {1.0f, opacity, px::ui::Ease::Linear, px::ui::KeyInterpolation::Linear}}});
        return clip;
    };
    px::ui::UIAnimationLibrary library;
    library.clips.push_back(makeClip(idleClipId, "Idle", 1.0));
    library.clips.push_back(makeClip(hoverClipId, "Hover", 0.0));
    library.clips.push_back(makeClip(pressedClipId, "Pressed", .25));
    const px::Uuid idle = px::Uuid::Random(), hover = px::Uuid::Random(), pressed = px::Uuid::Random();
    library.machine.entry = idle;
    library.machine.states = {{idle, "Idle", idleClipId, {0, 0}},
                              {hover, "Hover", hoverClipId, {200, 0}},
                              {pressed, "Pressed", pressedClipId, {400, 0}}};
    library.machine.parameters = {{"go", px::ui::AnimationParameterType::Trigger, false},
                                  {"enabled", px::ui::AnimationParameterType::Bool, false},
                                  {"speed", px::ui::AnimationParameterType::Number, 0.0}};
    const px::Uuid toHover = px::Uuid::Random(), fallback = px::Uuid::Random(), anyPressed = px::Uuid::Random(), exitPressed = px::Uuid::Random();
    library.machine.transitions = {{toHover,
                                    idle,
                                    hover,
                                    {{"go", px::ui::AnimationConditionOperator::Triggered, false},
                                     {"speed", px::ui::AnimationConditionOperator::GreaterEqual, 2.0}},
                                    false,
                                    1,
                                    .2f,
                                    10},
                                   {fallback,
                                    idle,
                                    pressed,
                                    {{"go", px::ui::AnimationConditionOperator::Triggered, false},
                                     {"speed", px::ui::AnimationConditionOperator::GreaterEqual, 2.0}},
                                    false,
                                    1,
                                    0,
                                    1},
                                   {anyPressed,
                                    std::nullopt,
                                    pressed,
                                    {{"enabled", px::ui::AnimationConditionOperator::Equal, true}},
                                    false,
                                    1,
                                    0,
                                    -100},
                                   {exitPressed, pressed, idle, {}, true, .5f, 0, 0}};
    const px::Variant encoded = px::ui::WriteUIAnimationLibrary(library);
    auto decoded = px::ui::ParseUIAnimationLibrary(encoded, "animation-machine-test");
    Check(static_cast<bool>(decoded), "Animation Library must save and load all State Machine data");
    if (!decoded) return;
    px::Variant duplicateClip = encoded.Clone();
    auto* duplicateClips = (*duplicateClip.AsObject())["clips"].AsArray();
    (*duplicateClips->at(1).AsObject())["id"] = idleClipId;
    Check(!px::ui::ParseUIAnimationLibrary(duplicateClip, "duplicate-clip-test"), "Animation Library must reject duplicate Clip UUIDs");
    px::Variant missingClip = encoded.Clone();
    auto* missingStates = (*(*missingClip.AsObject())["machine"].AsObject())["states"].AsArray();
    (*missingStates->at(0).AsObject())["clip"] = px::Uuid::Random();
    Check(!px::ui::ParseUIAnimationLibrary(missingClip, "missing-clip-test"), "Animation Library must reject State references to missing Clips");
    px::Variant missingParameter = encoded.Clone();
    auto* missingTransitions = (*(*missingParameter.AsObject())["machine"].AsObject())["transitions"].AsArray();
    auto* conditions = (*missingTransitions->at(0).AsObject())["conditions"].AsArray();
    (*conditions->at(0).AsObject())["parameter"] = std::string("missing");
    Check(!px::ui::ParseUIAnimationLibrary(missingParameter, "missing-parameter-test"),
          "Animation Library must reject Transition references to missing Parameters");
    Check(controller.SetLibrary(decoded.TakeValue()), "Animation Controller must enter the required Entry state");
    Check(controller.SetTrigger("go"), "Trigger parameter should be set");
    Check(controller.Update(.01f), "unsatisfied Number condition should not transition");
    auto state = controller.CaptureState();
    Check(state.state == idle && state.parameters.at("go").TryGet<bool>() && *state.parameters.at("go").TryGet<bool>(),
          "Trigger must remain armed until a transition succeeds");
    Check(controller.SetNumber("speed", 2.0) && controller.Update(0), "Number >= condition should select the high-priority transition");
    state = controller.CaptureState();
    Check(state.state == hover && state.transition == toHover && state.parameters.at("go").TryGet<bool>() &&
              !*state.parameters.at("go").TryGet<bool>(),
          "successful transition must consume Trigger and preserve transition identity");
    Check(controller.Update(.1f) && std::abs(root->Opacity() - .5f) < .06f, "Number properties must cross-fade over Transition Duration");
    Check(controller.Pause(), "Animation Controller should pause the shared player");
    const auto blendCheckpoint = controller.CaptureState();
    Check(blendCheckpoint.paused && controller.Resume() && controller.Travel(pressed) &&
              controller.RestoreState(blendCheckpoint),
          "paused active transition checkpoints should restore");
    state = controller.CaptureState();
    Check(controller.Paused() && state.transition == toHover && std::abs(state.transitionProgress - .5f) < .01f &&
              std::abs(state.position - .1f) < .01f,
          "pause state, transition progress, and Clip position must survive capture/restore");
    Check(controller.Resume(), "restored Animation Controller should resume");
    Check(controller.Travel(idle) && controller.SetTrigger("go") && controller.SetBool("enabled", true) &&
              controller.Update(0),
          "Any State transition should run");
    state = controller.CaptureState();
    Check(state.state == pressed && state.transition == anyPressed && state.parameters.at("go").TryGet<bool>() &&
              *state.parameters.at("go").TryGet<bool>(),
          "Any State must win before current-state Priority and consume only its own Trigger conditions");
    Check(controller.SetBool("enabled", false) && controller.Update(.4f), "Exit Time update should run");
    Check(controller.CaptureState().state == pressed, "transition must wait until normalized Exit Time");
    Check(controller.Update(.2f) && controller.CaptureState().state == idle, "transition must fire after Exit Time");
    const auto checkpoint = controller.CaptureState();
    Check(controller.Travel("Hover") && controller.RestoreState(checkpoint) && controller.CaptureState().state == idle,
          "Animation Controller state and parameters must restore deterministically");
}

}  // namespace

int main() {
    Run("Timeline_PresetsAndCheckpoint", TestUnifiedTimelineAndPresets);
    Run("Timeline_PlaybackContract", TestTimelinePlaybackContract);
    Run("Timeline_CanonicalNestedRealtimeScrub", TestCanonicalTimelineRuntime);
    Run("StageMotion_StoryPlaybackAndRestore", TestStageMotionStoryPlaybackAndRestore);
    Run("Animation_EmbeddedPreviewRuntimeParity", TestEmbeddedUIAnimationParity);
    Run("Animation_StateMachineCheckpoint", TestUIAnimationStateMachine);
    Run("Animation_StepEaseReachesItsValue", TestStepEaseReachesItsValue);
    if (g_failures == 0) std::cout << "PASS: animation integration\n";
    return g_failures == 0 ? 0 : 1;
}
