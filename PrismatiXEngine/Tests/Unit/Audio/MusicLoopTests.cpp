// Music that behaves like a soundtrack: loop points from the file (WAV smpl,
// Ogg comment values) or the Story, a list that plays each track once and
// loops the last with the handover made by the mixer itself (no gap), a queue,
// [bgm.next], pause, and how saves, loads and rollback bring the music back.
// Mixed on the frame clock (no audio device), so every check is exact.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Audio/AudioLoopTags.h"
#include "Engine/IO/VFS.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

constexpr std::uint32_t kRate = 8000;

// A mono 16-bit WAV of `frames` samples; with a loop, an smpl chunk whose
// forward loop runs from `loopStart` to `loopEnd` (inclusive, as WAV writes it).
std::vector<std::uint8_t> Wav(const std::uint32_t frames, const std::int64_t loopStart = -1,
                              const std::int64_t loopEnd = -1) {
    std::vector<std::uint8_t> bytes;
    const auto put = [&bytes](const std::uint32_t value, const int count) {
        for (int index = 0; index < count; ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    };
    const auto tag = [&bytes](const char* text) { bytes.insert(bytes.end(), text, text + 4); };
    const bool looped = loopStart >= 0;
    const std::uint32_t data = frames * 2;
    tag("RIFF");
    put(4 + 24 + 8 + data + (looped ? 8 + 60 : 0), 4);
    tag("WAVE");
    tag("fmt ");
    put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(kRate * 2, 4); put(2, 2); put(16, 2);
    if (looped) {
        tag("smpl");
        put(60, 4);
        for (int field = 0; field < 7; ++field) put(0, 4);
        put(1, 4);  // one loop
        put(0, 4);  // no sampler data
        put(0, 4); put(0, 4);  // id, forward
        put(static_cast<std::uint32_t>(loopStart), 4);
        put(static_cast<std::uint32_t>(loopEnd), 4);
        put(0, 4); put(0, 4);  // fraction, play count (forever)
    }
    tag("data");
    put(data, 4);
    for (std::uint32_t index = 0; index < frames; ++index) put(static_cast<std::uint32_t>(index % 64) * 100u, 2);
    return bytes;
}

void Write(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Mixes `seconds` in 10 ms frames, as a Player would, updating the engine.
void Play(px::audio::AudioEngine& audio, const double seconds) {
    for (double elapsed = 0.0; elapsed < seconds - 1e-9; elapsed += 0.01) {
        audio.AdvanceFrameClock(0.01);
        audio.Update();
    }
}

}  // namespace

int main() {
    px::test::Suite suite("MusicLoop");

    suite.Run("LoopTagsAndAuthoredLoopPointsRead", [&] {
        const auto loop = px::audio::WavSampleLoop(Wav(100, 10, 49));
        suite.Require(loop.has_value(), "a WAV smpl loop is found");
        suite.Expect(loop->first == 10 && loop->second == 50, "the smpl end is inclusive");
        suite.Expect(!px::audio::WavSampleLoop(Wav(100)).has_value(), "a WAV without smpl has none");
        suite.Expect(px::audio::ParseLoopTag("529200", 44100) == 529200, "LOOPSTART counts samples");
        suite.Expect(px::audio::ParseLoopTag("00:00:12.5", 44100) == 551250, "or is a time");
        suite.Expect(!px::audio::ParseLoopTag("soon", 44100), "anything else is no loop point");
        const auto seconds = px::audio::ParseAuthoredLoopPoint("12.5s");
        const auto samples = px::audio::ParseAuthoredLoopPoint("529200");
        suite.Expect(seconds && seconds->milliseconds && seconds->value == 12500.0, "12.5s is 12500 ms");
        suite.Expect(samples && !samples->milliseconds && samples->value == 529200.0, "a bare number is samples");
    });

    px::test::TempDirectory directory("music-loop");
    Write(directory.path / "intro.wav", Wav(kRate / 2));                      // 0.5 s, played once
    Write(directory.path / "theme.wav", Wav(kRate, kRate / 2, kRate - 1));    // 1 s, loops its second half
    Write(directory.path / "ending.wav", Wav(kRate));
    px::io::VFS vfs;
    vfs.MountDirectory(px::PathToUtf8(directory.path));
    px::audio::AudioEngine audio(vfs);
    suite.Require(audio.Init(nullptr, px::audio::AudioEngine::Output::FrameClock), "a frame-clock mixer");

    suite.Run("AnIntroHandsOverWithoutAGapAndTheThemeLoopsBetweenItsPoints", [&] {
        (void)audio.PlayMusic({{"intro.wav", false, {}, {}}, {"theme.wav", true, {}, {}}});
        auto music = audio.Music();
        suite.Expect(music.playing && music.cue.path == "intro.wav", "the intro plays first");
        suite.Expect(music.queue.size() == 1 && music.queue[0].path == "theme.wav", "the theme waits");
        Play(audio, 0.6);
        music = audio.Music();
        suite.Equal("theme.wav", audio.CurrentMusicPath(), "the theme follows the intro");
        // 0.6 s in, the theme has played 0.1 s: the mixer started it the
        // moment the intro ended, not at the next frame's check.
        suite.Expect(music.frame >= kRate / 10 - 20 && music.frame <= kRate / 10 + 20,
                     "no gap between intro and theme", std::to_string(music.frame));
        suite.Expect(music.loopStartFrame == kRate / 2 && music.loopEndFrame == kRate,
                     "the smpl loop is the theme's loop");
        Play(audio, 1.2);
        music = audio.Music();
        suite.Expect(music.playing && music.frame >= kRate / 2 && music.frame < kRate,
                     "the theme loops inside its loop", std::to_string(music.frame));
    });

    suite.Run("ThePhaseTellsASingleTrackFromAListsIntroAndLoop", [&] {
        using Phase = px::audio::AudioEngine::PlaybackPhase;
        (void)audio.PlayMusic({{"ending.wav", false, {}, {}}});
        suite.Expect(audio.Music().playing && audio.Music().phase == Phase::Single,
                     "a track played once is a single track");
        (void)audio.PlayMusic({{"theme.wav", true, {}, {}}});
        Play(audio, 0.7);
        suite.Expect(audio.Music().phase == Phase::Single,
                     "a looping track alone is single too, inside its loop or not");
        (void)audio.PlayMusic({{"intro.wav", false, {}, {}}, {"theme.wav", true, {}, {}}});
        suite.Expect(audio.Music().phase == Phase::Intro, "a list's first track is its intro");
        Play(audio, 0.6);
        suite.Expect(audio.Music().cue.path == "theme.wav" && audio.Music().phase == Phase::Loop,
                     "its last track is its loop");
    });

    suite.Run("StoryLoopPointsWinOverTheFile", [&] {
        (void)audio.PlayMusic({{"theme.wav", true, "250ms", "750ms"}});
        const auto music = audio.Music();
        suite.Expect(music.loopStartFrame == kRate / 4 && music.loopEndFrame == kRate * 3 / 4,
                     "loop-start and loop-end in ms become samples");
        Play(audio, 2.0);
        const auto later = audio.Music().frame;
        suite.Expect(later >= kRate / 4 && later < kRate * 3 / 4, "it loops between them", std::to_string(later));
    });

    suite.Run("AQueuedTrackFollowsTheLoopsPassAndNextGoesOnNow", [&] {
        (void)audio.PlayMusic({{"theme.wav", true, {}, {}}});
        audio.QueueMusic({{"ending.wav", true, {}, {}}});
        suite.Expect(audio.Music().queue.size() == 1, "the ending waits for the theme's pass");
        Play(audio, 1.1);
        suite.Equal("ending.wav", audio.CurrentMusicPath(), "the theme ends its pass and hands over");
        audio.QueueMusic({{"intro.wav", false, {}, {}}, {"theme.wav", true, {}, {}}});
        suite.Require(audio.NextMusic(0), "next goes on to the queued track");
        audio.Update();
        suite.Equal("intro.wav", audio.CurrentMusicPath(), "next plays the first queued track now");
        audio.ClearMusicQueue();
        suite.Expect(audio.Music().queue.empty(), "clearing the queue leaves the track playing alone");
        suite.Expect(!audio.NextMusic(0), "with nothing queued, next does nothing");
    });

    suite.Run("PauseAndResumeKeepThePlace", [&] {
        (void)audio.PlayMusic({{"theme.wav", true, {}, {}}});
        Play(audio, 0.2);
        suite.Require(audio.SetMusicPaused(true), "the music pauses");
        const auto paused = audio.Music().frame;
        Play(audio, 0.3);
        suite.Expect(audio.Music().paused && audio.Music().frame == paused, "a paused track stays where it is");
        suite.Require(audio.SetMusicPaused(false), "and resumes");
        Play(audio, 0.1);
        suite.Expect(audio.Music().frame > paused, "from there");
    });

    suite.Run("SavesKeepTheQueueAndLoadsFollowThePositionPolicy", [&] {
        (void)audio.PlayMusic({{"intro.wav", false, {}, {}}, {"theme.wav", true, {}, {}}});
        Play(audio, 0.2);
        const auto inIntro = audio.CaptureState();
        suite.Expect(inIntro.music.path == "intro.wav" && inIntro.musicQueue.size() == 1,
                     "a save in the intro keeps what follows");
        // 0.7 s into the theme: past its loop start (0.5 s).
        Play(audio, 1.0);
        const auto inLoop = audio.CaptureState();
        suite.Expect(inLoop.music.path == "theme.wav" && inLoop.musicQueue.empty() &&
                         inLoop.music.playbackFrame >= kRate / 2,
                     "a save in the theme's loop", std::to_string(inLoop.music.playbackFrame));
        (void)audio.PlayMusic({{"ending.wav", true, {}, {}}});
        // Loading a save made in the theme's loop starts at its loop start.
        suite.Require(audio.RestoreState(inLoop, false, px::audio::AudioEngine::MusicRestore::Load), "loads");
        suite.Expect(audio.CurrentMusicPath() == "theme.wav" && audio.Music().frame == kRate / 2,
                     "from the loop start", std::to_string(audio.Music().frame));
        // One made in the intro starts the intro over, with its queue.
        suite.Require(audio.RestoreState(inIntro, false, px::audio::AudioEngine::MusicRestore::Load), "loads");
        suite.Expect(audio.CurrentMusicPath() == "intro.wav" && audio.Music().frame == 0 &&
                         audio.Music().queue.size() == 1,
                     "from the start, the theme still queued");
        // Rollback to a line under the same music leaves it playing on.
        Play(audio, 0.1);
        const auto before = audio.Music().frame;
        suite.Require(audio.RestoreState(inIntro, true), "rolls back");
        suite.Expect(audio.Music().frame >= before, "the same music plays on", std::to_string(audio.Music().frame));
        // Exact restore (a language switch) goes on at the saved sample.
        (void)audio.PlayMusic({{"ending.wav", true, {}, {}}});
        suite.Require(audio.RestoreState(inLoop, false), "restores exactly");
        suite.Expect(audio.Music().frame == inLoop.music.playbackFrame, "at the saved sample");
    });

    audio.Shutdown();
    return suite.Finish();
}
