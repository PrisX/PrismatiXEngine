#pragma once

#include "Engine/Core/JobSystem.h"
#include "Engine/IO/VFS.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct MIX_Mixer;
struct MIX_Track;
struct MIX_Audio;

namespace px::audio {

class AudioEngine {
public:
    enum class Bus : std::uint8_t {
        Music,
        SoundEffect,
        Voice,
        Ambience,
        BGM = Music,
        SE = SoundEffect,
    };
    using AudioBus = Bus;

    enum class PlaybackStatus : std::uint8_t {
        Invalid,
        Playing,
        Paused,
        Completed,
        Stopped,
        Failed,
    };

    enum class PlaybackPhase : std::uint8_t {
        Single,
        Intro,
        Loop,
    };

    enum class RestorePolicy : std::uint8_t {
        Persistent,
        Transient,
    };

    struct AudioHandle {
        std::uint64_t value = 0;
        [[nodiscard]] explicit operator bool() const { return value != 0; }
        friend bool operator==(AudioHandle, AudioHandle) = default;
    };
    using PlaybackHandle = AudioHandle;

    // One track of the music. Loop points are as authored: "12.5s", "800ms"
    // or a whole number of samples of the file; empty, the file's own
    // LOOPSTART with LOOPEND or LOOPLENGTH (Ogg Vorbis, Opus, FLAC comments)
    // or WAV smpl loop, else the whole file.
    struct MusicCue {
        std::string path;
        bool loop = true;  // the last cue of a list loops unless false
        std::string loopStart;
        std::string loopEnd;
        friend bool operator==(const MusicCue&, const MusicCue&) = default;
    };

    struct PlaybackRequest {
        Bus bus = Bus::SoundEffect;
        std::string path;
        bool loop = false;
        int fadeMs = 0;
        // When non-empty, path is a one-shot intro and loopPath becomes the
        // indefinitely looping body without changing the handle identity
        // (a music list of two, handed over gaplessly).
        std::string loopPath;
        // Level of this cue alone, 0..1, multiplied with its bus volume.
        float gain = 1.0f;
        // Music: the loop points of `path` and the tracks that follow it,
        // each once; the last loops unless its `loop` is false.
        std::string loopStart;
        std::string loopEnd;
        std::vector<MusicCue> then;
        // Where `path` starts, in its own sample frames.
        std::int64_t startFrame = 0;
    };

    struct PlaybackState {
        AudioHandle handle;
        Bus bus = Bus::SoundEffect;
        PlaybackStatus status = PlaybackStatus::Invalid;
        PlaybackPhase phase = PlaybackPhase::Single;
        std::string path;
        std::string introPath;
        std::string loopPath;
        std::int64_t playbackFrame = 0;
        bool loop = false;
        [[nodiscard]] bool Terminal() const {
            return status == PlaybackStatus::Completed ||
                   status == PlaybackStatus::Stopped ||
                   status == PlaybackStatus::Failed;
        }
    };

    static constexpr std::size_t TerminalHistoryLimit = 64;
    static constexpr std::size_t kTerminalHistoryCapacity = TerminalHistoryLimit;
    using Completion = std::function<void(AudioHandle)>;

    struct TrackState {
        std::string path;
        bool loop = false;
        bool playing = false;
        std::int64_t playbackFrame = 0;
        bool paused = false;
        // Persistent buses carry their live identity through checkpoint
        // restore so an outstanding wait token continues observing the same
        // playback rather than a replacement handle.
        std::uint64_t handle = 0;
        // Cue level restored with the track; see PlaybackRequest::gain.
        float gain = 1.0f;
    };
    // A looping sound effect on a numbered channel, kept by saves.
    struct SeChannelState {
        int channel = 0;
        TrackState track;
    };
    struct RuntimeState {
        TrackState music;
        TrackState voice;
        TrackState ambience;
        // The playing music track's loop points and the tracks queued after
        // it; the ambience's loop points.
        MusicCue musicCue;
        std::vector<MusicCue> musicQueue;
        MusicCue ambienceCue;
        int mainVolume = 128;
        int musicVolume = 96;
        int voiceVolume = 128;
        int sfxVolume = 110;
        int ambienceVolume = 96;
        // Channels playing a loop, by channel. One-shot cues are transient.
        std::vector<SeChannelState> seChannels;
    };
    // Sound effect channels 1..kMaxSeChannel; 0 is the shared one-shot pool.
    static constexpr int kMaxSeChannel = 64;
    explicit AudioEngine(io::VFS& vfs);
    ~AudioEngine();

    // Where mixed audio goes. Device: an audio device, whose driver pulls
    // and so advances playback on its own clock. FrameClock: no device; the
    // mixer advances by AdvanceFrameClock, so nothing runs between frames
    // (the WASM preview's memory surface, which has no audio output and
    // whose host stops ticking while it is idle or paused).
    enum class Output : std::uint8_t { Device, FrameClock };

    // `device`: a mixer an earlier engine let go of (DetachDevice), so a new
    // game in the same window keeps the audio device open.
    bool Init(MIX_Mixer* device = nullptr, Output output = Output::Device);
    void Shutdown();
    // Shuts the engine down like Shutdown but leaves the audio device open
    // and returns it for the next engine's Init; nullptr when not running.
    [[nodiscard]] MIX_Mixer* DetachDevice();

    // Native handle API. A valid handle is returned even when startup fails;
    // its status is Failed, allowing callers to distinguish a rejected play
    // from an absent/stale handle (Invalid).
    [[nodiscard]] AudioHandle Play(PlaybackRequest request);
    [[nodiscard]] AudioHandle PlayIntroLoop(Bus bus,
                                            const std::string& introPath,
                                            const std::string& loopPath,
                                            int fadeMs = 0, float gain = 1.0f);
    [[nodiscard]] std::optional<PlaybackState> Playback(AudioHandle handle) const;
    [[nodiscard]] PlaybackStatus Status(AudioHandle handle) const;
    [[nodiscard]] std::optional<PlaybackStatus> GetStatus(
        AudioHandle handle) const;
    [[nodiscard]] bool IsComplete(AudioHandle handle) const;
    [[nodiscard]] bool Active(AudioHandle handle) const;
    [[nodiscard]] bool Playing(AudioHandle handle) const;
    [[nodiscard]] bool Paused(AudioHandle handle) const;
    bool Pause(AudioHandle handle);
    bool Resume(AudioHandle handle);
    bool Stop(AudioHandle handle, int fadeMs = 0);
    bool Seek(AudioHandle handle, std::int64_t playbackFrame);
    // Natural completions are delivered once. Terminal Playback() state stays
    // queryable until the bounded history evicts the oldest terminal handle.
    [[nodiscard]] std::vector<AudioHandle> TakeCompletions();
    void SetCompletion(Completion completion) {
        m_completion = std::move(completion);
    }
    [[nodiscard]] std::size_t TerminalHistorySize() const {
        return m_terminalHistory.size();
    }
    [[nodiscard]] static constexpr RestorePolicy RestorePolicyFor(Bus bus) {
        // Music/voice/ambience are durable buses captured by RuntimeState.
        // Sound effects are overlapping transient cues and intentionally do
        // not replay during checkpoint restore.
        return bus == Bus::SoundEffect ? RestorePolicy::Transient
                                       : RestorePolicy::Persistent;
    }

    // With fadeMs > 0 while another BGM is playing this crossfades: the old
    // track fades out while the new one fades in on a second track.
    AudioHandle PlayBGM(const std::string& path, bool loop = true, int fadeMs = 0,
                        float gain = 1.0f);
    // Plays the cues in order: each once, the last looping (unless its loop
    // is false). Each hands over to the next on the same track in the mixer,
    // without a gap; loops go back to the loop start sample-accurately.
    AudioHandle PlayMusic(std::vector<MusicCue> cues, int fadeMs = 0, float gain = 1.0f);
    // Adds cues after the playing track; a looping one ends its pass (at its
    // loop end) and goes on to them. Without music they simply play.
    void QueueMusic(std::vector<MusicCue> cues);
    // Forgets the queued cues; the playing track then loops.
    void ClearMusicQueue();
    // Goes on to the next queued cue now, cross-fading over fadeMs.
    bool NextMusic(int fadeMs = 0);
    // What the music bus plays now, for saves, QA and the music room.
    struct MusicView {
        MusicCue cue;
        std::vector<MusicCue> queue;
        bool playing = false;
        bool paused = false;
        std::int64_t frame = 0;
        std::int64_t loopStartFrame = 0;
        std::int64_t loopEndFrame = -1;  // -1: the end of the file
        int sampleRate = 0;
        // Single: one track; Intro: a track of a list before its last;
        // Loop: the last track of a list (PlaybackState::phase).
        PlaybackPhase phase = PlaybackPhase::Single;
    };
    [[nodiscard]] MusicView Music() const;
    [[nodiscard]] const std::string& CurrentMusicPath() const { return m_bgmPath; }
    void StopBGM(int fadeMs = 0);
    // Per-frame upkeep (intro -> loop handoff). Cheap.
    void Update();
    // FrameClock output only: mixes `seconds` of audio while a track plays,
    // advancing positions, completions and the voice meter as a device
    // would. Nothing is mixed while every track is stopped or paused.
    void AdvanceFrameClock(double seconds);
    // Whether any track is playing (not stopped or paused).
    [[nodiscard]] bool AnyTrackPlaying() const;
    // Milliseconds until the next playback Update would notice ending (a
    // voice line, a sound awaited by handle, a music intro handing over to
    // its loop); nothing when only loops or nothing play. A Player that
    // sleeps while the screen is still wakes for it.
    [[nodiscard]] std::optional<std::uint64_t> NextEventDelayMs() const;

    void PlaySE(const std::string& path, float gain = 1.0f);
    // Plays on a numbered channel (Artemis `se id=`): the channel's current
    // cue stops first, a loop repeats until stopped and is saved, and the
    // cue's gain applies to this channel only. Channel 0 is PlaySE.
    void PlaySEChannel(int channel, const std::string& path, float gain = 1.0f,
                       bool loop = false, int fadeMs = 0);
    // Stops every playing sound effect, or only `channel` when it is >= 0
    // (0 is the one-shot pool), optionally fading out.
    void StopSE(int fadeMs = 0, int channel = -1);
    [[nodiscard]] bool SEChannelPlaying(int channel) const;
    void PlayVoice(const std::string& path);
    void StopVoice();
    // Loudness of the playing voice line, 0..1 (RMS of the decoded samples
    // before volume and ducking), for portrait lip sync. 0 when no voice is
    // audible, including while it is paused.
    [[nodiscard]] float VoiceLevel() const;
    // Sound an extension made or downloaded (ctx.audio.playBytes): the bytes
    // of a WAV, Ogg, Opus or MP3 file, kept under a name Play reads like a
    // packaged path ("memory:audio/<n>"). The last kMemoryAudioFiles stay;
    // an older one is dropped (a playing sound keeps its decoded copy).
    static constexpr std::size_t kMemoryAudioFiles = 32;
    [[nodiscard]] std::string AddMemoryAudio(io::Bytes bytes);
    // Reads a voice or sound effect on a worker thread so the line that
    // plays it does not wait for the disk. Holds the last few requests.
    void Prefetch(const std::string& path);
    // App lifecycle (Android/iOS background). Suspending pauses every track
    // that is audible now; unsuspending resumes exactly those, so tracks the
    // game paused itself stay paused. Handles and saved state are unchanged.
    void SetSuspended(bool suspended);
    [[nodiscard]] bool Suspended() const { return m_suspended; }
    // Low-memory response: frees decoded audio no track references and
    // prefetched reads that have finished. Returns the entries released.
    std::size_t TrimReclaimable();
    void PlayAmbience(const std::string& path,bool loop=true,int fadeMs=0,
                      float gain=1.0f, std::string loopStart = {}, std::string loopEnd = {});
    void StopAmbience(int fadeMs=0);

    void SetBGMVolume(int volume);
    void SetSEVolume(int volume);
    void SetVoiceVolume(int volume);
    void SetVoiceProfileVolume(std::string profile, int volume);
    // Voices whose folder is not a profile use the first profile whose file
    // name prefix matches, e.g. {"man_", "man"}.
    void SetVoiceProfileFallbacks(std::vector<std::pair<std::string, std::string>> prefixes);
    void SetVoiceDuckingEnabled(bool enabled);
    void SetAmbienceVolume(int volume);
    void SetMainVolume(int volume);
    [[nodiscard]] int BGMVolume() const { return m_bgmVolume; }
    [[nodiscard]] int SEVolume() const { return m_seVolume; }
    [[nodiscard]] int VoiceVolume() const { return m_voiceVolume; }
    [[nodiscard]] int AmbienceVolume() const { return m_ambienceVolume; }
    [[nodiscard]] int MainVolume() const { return m_mainVolume; }
    [[nodiscard]] int SampleRate() const { return m_sampleRate; }
    [[nodiscard]] RuntimeState CaptureState() const;
    [[nodiscard]] bool ValidateState(const RuntimeState& state,
                                     bool requireResources = true) const;
    // Decodes every referenced track and checks seek bounds without stopping
    // or replacing currently audible tracks.  Restore coordinators call this
    // during PrepareRestore so malformed media cannot fail after live state
    // mutation has started.
    bool PrepareRestoreState(const RuntimeState& state);
    // How restored music starts. Exact: at the saved sample. Load (a save
    // file): a track saved before its loop start plays from its start, one
    // saved in its loop from the loop start, fading in briefly. Either way
    // `keepMatchingMusic` (rollback, a language switch) leaves music that is
    // already the saved track, loop points and queue playing on untouched.
    enum class MusicRestore : std::uint8_t { Exact, Load };
    bool RestoreState(const RuntimeState& state, bool keepMatchingMusic = false,
                      MusicRestore music = MusicRestore::Exact);
    bool RestoreMusicTrack(const TrackState& state, int volume);
    bool RestoreVoiceTrack(const TrackState& state, int volume);
    bool RestoreAmbienceTrack(const TrackState& state, int volume);
    bool SetMusicPaused(bool paused);
    bool SetVoicePaused(bool paused);
    bool SetAmbiencePaused(bool paused);

private:
    // Loop points in the audio's own sample frames; end -1 is the file end.
    struct LoopFrames {
        std::int64_t start = 0;
        std::int64_t end = -1;
    };
    struct AudioEntry {
        MIX_Audio* audio = nullptr;
        std::shared_ptr<io::Bytes> bytes;
        std::uint64_t lastUse = 0;
        // A WAV file's first forward smpl loop (the decoder is told to ignore it).
        std::optional<LoopFrames> wavLoop;
    };
    // A music cue whose audio is decoded and loop points resolved, ready for
    // the mixer thread to start at a handover.
    struct PreparedCue {
        MusicCue cue;
        MIX_Audio* audio = nullptr;
        LoopFrames frames;
    };
    [[nodiscard]] LoopFrames ResolveLoop(const MusicCue& cue, MIX_Audio* audio) const;
    [[nodiscard]] std::optional<PreparedCue> PrepareCue(const MusicCue& cue);
    // Starts `cue` on `track`; `last` loops it unless its cue says not to.
    static bool PlayPrepared(MIX_Track* track, const PreparedCue& cue, bool last, int fadeMs,
                             std::int64_t startFrame);
    // The mixer thread's handover from a finished track to its next cue.
    friend struct MusicCallbacks;
    void HandOffMusic(MIX_Track* track);
    void InstallMusicCallbacks();
    bool StartMusicCues(std::vector<MusicCue> cues, int fadeMs, float gain, std::int64_t startFrame);
    void SyncMusicHandoff();
    void DisarmMusic();

    struct PlaybackRecord {
        PlaybackState state;
        MIX_Track* track = nullptr;
    };

    MIX_Audio* AcquireAudio(const std::string& path, bool predecode);
    // Takes prefetched bytes when present, otherwise reads synchronously.
    std::optional<io::Bytes> ReadAudioFile(const std::string& path);
    // Returns the track and records the audio about to play on it.
    MIX_Track* AcquireSeTrack(MIX_Audio* audio);
    // Caps decoded-audio memory; long sessions otherwise grow without bound.
    void EvictAudio(std::size_t limit);
    void ApplyMixGains();
    static bool SetTrackPaused(MIX_Track* track, bool paused);
    MIX_Track* StartSoundEffect(const std::string& path, float gain);
    bool StartVoice(const std::string& path);
    bool StartAmbience(const std::string& path, bool loop, int fadeMs, float gain);
    void StopMusicTracks(int fadeMs);
    void StopVoiceTrack();
    void StopAmbienceTrack(int fadeMs);
    void StopTransientSoundEffects();
    struct SeChannel {
        MIX_Track* track = nullptr;
        MIX_Audio* audio = nullptr;
        std::string path;
        bool loop = false;
        float gain = 1.0f;
    };
    bool StartSeChannel(int channel, const std::string& path, float gain, bool loop,
                        int fadeMs, std::int64_t seekFrame = 0);
    void StopSeChannel(SeChannel& channel, int fadeMs);
    [[nodiscard]] AudioHandle NextHandle();
    [[nodiscard]] AudioHandle PlayWithHandle(PlaybackRequest request,
                                             AudioHandle restoredHandle);
    void ForgetTerminalHandle(AudioHandle handle);
    void Finish(AudioHandle handle, PlaybackStatus status);
    void FinishTrackPlayback(MIX_Track* track, PlaybackStatus status);
    [[nodiscard]] PlaybackRecord* Find(AudioHandle handle);
    [[nodiscard]] const PlaybackRecord* Find(AudioHandle handle) const;
    void TrimTerminalHistory();
    // Shutdown's part before the mixer: playbacks, tracks and loaded audio.
    void ReleaseTracks();

    io::VFS& m_vfs;
    bool m_initialized = false;
    int m_sampleRate = 48000;

    MIX_Mixer* m_mixer = nullptr;
    Output m_output = Output::Device;
    double m_pendingFrames = 0.0;   // FrameClock: fraction not yet mixed
    std::vector<float> m_frameClockBuffer;
    std::array<MIX_Track*, 2> m_bgmTracks{ nullptr, nullptr };
    std::array<MIX_Audio*, 2> m_bgmAudio{ nullptr, nullptr };
    int m_bgmActive = 0;
    MIX_Track* m_voiceTrack = nullptr;
    MIX_Track* m_ambienceTrack = nullptr;
    MIX_Audio* m_ambienceAudio = nullptr;
    std::vector<MIX_Track*> m_seTracks;
    std::vector<MIX_Audio*> m_seTrackAudio;  // parallel to m_seTracks
    std::vector<float> m_seTrackGain;        // parallel to m_seTracks
    std::map<int, SeChannel> m_seChannels;
    std::array<float, 2> m_bgmCueGain{1.0f, 1.0f};
    float m_ambienceCueGain = 1.0f;
    std::unordered_map<std::string, AudioEntry> m_audio;
    // Music cues: what plays and what follows. The mixer thread reads and
    // changes them at a handover, so the main thread holds the mixer lock.
    PreparedCue m_playingCue;
    std::deque<PreparedCue> m_musicQueue;
    std::array<bool, 2> m_bgmArmed{false, false};
    std::atomic<std::uint64_t> m_musicHandoffs{0};
    std::uint64_t m_seenMusicHandoffs = 0;
    MusicCue m_ambienceCue;
    std::string m_bgmPath;
    bool m_bgmLoop = false;
    std::string m_voicePath;
    std::string m_ambiencePath;
    bool m_ambienceLoop = false;
    std::uint64_t m_useCounter = 0;
    std::unordered_map<std::string, jobs::Job<std::optional<io::Bytes>>> m_prefetched;
    std::unordered_map<std::string, io::Bytes> m_memoryAudio;
    std::deque<std::string> m_memoryAudioOrder;
    std::uint64_t m_nextMemoryAudio = 1;
    std::deque<std::string> m_prefetchOrder;
    // Evicted reads that were already running when evicted; dropping one
    // would block until it ends. Queued reads are cancelled instead, so this
    // holds at most one entry per worker thread.
    std::vector<jobs::Job<std::optional<io::Bytes>>> m_retiredPrefetches;
    AudioEntry m_voiceAudio;  // current voice line only (not cached)
    // Written by the mixer thread's raw callback on the voice track.
    struct VoiceMeter {
        std::atomic<float> level{0.0f};
        std::atomic<std::uint64_t> ticks{0};
    } m_voiceMeter;
    bool m_suspended = false;
    std::vector<MIX_Track*> m_suspendedTracks;

    int m_bgmVolume = 96;
    int m_seVolume = 110;
    int m_voiceVolume = 128;
    std::unordered_map<std::string, int> m_voiceProfileVolumes;
    std::vector<std::pair<std::string, std::string>> m_voiceProfileFallbacks;
    bool m_voiceDuckingEnabled = true;
    int m_ambienceVolume = 96;
    int m_mainVolume = 128;
    bool m_voiceDucking = false;

    std::uint64_t m_nextHandle = 1;
    std::unordered_map<std::uint64_t,PlaybackRecord> m_playbacks;
    std::unordered_map<MIX_Track*,AudioHandle> m_trackPlaybacks;
    std::deque<AudioHandle> m_terminalHistory;
    std::vector<AudioHandle> m_completions;
    AudioHandle m_musicHandle;
    AudioHandle m_voiceHandle;
    AudioHandle m_ambienceHandle;
    Completion m_completion;
};

using AudioBus = AudioEngine::Bus;
using AudioHandle = AudioEngine::AudioHandle;
using PlaybackHandle = AudioEngine::PlaybackHandle;
using PlaybackStatus = AudioEngine::PlaybackStatus;
using PlaybackPhase = AudioEngine::PlaybackPhase;
using PlaybackRequest = AudioEngine::PlaybackRequest;
using PlaybackState = AudioEngine::PlaybackState;
using AudioRestorePolicy = AudioEngine::RestorePolicy;

}
