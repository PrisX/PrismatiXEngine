#include "Engine/Audio/AudioEngine.h"
#include "Engine/Audio/AudioLoopTags.h"

#include <utility>
#include "Engine/Diagnostics/FrameProfiler.h"

#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <limits>

namespace px::audio {

namespace {
constexpr std::size_t kMaxSeTracks = 12;
constexpr std::size_t kMaxAudioEntries = 24;
// Loaded or restored music comes in over this long rather than mid-phrase.
constexpr int kRestoreFadeMs = 250;

template <typename Meter>
void SDLCALL MeterVoice(void* userdata, MIX_Track*, const SDL_AudioSpec*,
                        float* pcm, const int samples) {
    if (samples <= 0) return;
    double sum = 0.0;
    for (int index = 0; index < samples; ++index)
        sum += static_cast<double>(pcm[index]) * pcm[index];
    auto* meter = static_cast<Meter*>(userdata);
    meter->level.store(static_cast<float>(std::sqrt(sum / samples)),
                       std::memory_order_relaxed);
    meter->ticks.store(SDL_GetTicks(), std::memory_order_relaxed);
}

float ToGain(int volume) {
    if (volume < 0) volume = 0;
    return static_cast<float>(volume) / 128.0f;
}
}

// Decoders loop on their own when a file carries loop tags; the engine reads
// the tags itself (AudioEngineMusic.cpp) and loops only music and ambience.
MIX_Audio* LoadAudioIgnoringLoops(MIX_Mixer* mixer, const io::Bytes& bytes, const bool predecode) {
    SDL_IOStream* io = SDL_IOFromConstMem(bytes.data(), bytes.size());
    if (!io) return nullptr;
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, io);
    SDL_SetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN, true);
    SDL_SetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_PREDECODE_BOOLEAN, predecode);
    if (mixer) SDL_SetPointerProperty(props, MIX_PROP_AUDIO_LOAD_PREFERRED_MIXER_POINTER, mixer);
    SDL_SetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_IGNORE_LOOPS_BOOLEAN, true);
    MIX_Audio* audio = MIX_LoadAudioWithProperties(props);
    SDL_DestroyProperties(props);
    return audio;
}

AudioEngine::AudioEngine(io::VFS& vfs) : m_vfs(vfs) {}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Init(MIX_Mixer* const device, const Output output) {
    if (m_initialized) {
        return true;
    }
    m_output = output;
    m_pendingFrames = 0.0;
    if (device) {
        // MIX_Init's reference stays with the device; Shutdown releases it.
        m_mixer = device;
    } else {
        if (!MIX_Init()) {
            PX_LOG_ERROR("MIX_Init failed: {}", SDL_GetError());
            return false;
        }
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = 2;
        spec.freq = 48000;
        // A memory mixer advances only when MIX_Generate() is called. Runtime
        // playback needs the device-backed mixer so positions, natural completion,
        // intro handoff, and voice-aware waits progress with the audio clock;
        // FrameClock output calls MIX_Generate from AdvanceFrameClock instead.
        m_mixer = output == Output::FrameClock
                      ? MIX_CreateMixer(&spec)
                      : MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        if (!m_mixer) {
            PX_LOG_ERROR("Audio mixer could not be created: {}", SDL_GetError());
            MIX_Quit();
            return false;
        }
    }
    SDL_AudioSpec actual{};
    if (MIX_GetMixerFormat(m_mixer, &actual)) {
        m_sampleRate = actual.freq;
    }
    for (MIX_Track*& track : m_bgmTracks) {
        track = MIX_CreateTrack(m_mixer);
    }
    InstallMusicCallbacks();
    m_voiceTrack = MIX_CreateTrack(m_mixer);
    if (m_voiceTrack)
        MIX_SetTrackRawCallback(m_voiceTrack, MeterVoice<VoiceMeter>, &m_voiceMeter);
    m_ambienceTrack=MIX_CreateTrack(m_mixer);
    m_initialized = true;
    PX_LOG_INFO("AudioEngine initialized ({} Hz).", m_sampleRate);
    return true;
}

void AudioEngine::Shutdown() {
    if (!m_initialized) {
        return;
    }
    ReleaseTracks();
    if (m_mixer) MIX_DestroyMixer(m_mixer), m_mixer = nullptr;
    MIX_Quit();
    m_initialized = false;
}

MIX_Mixer* AudioEngine::DetachDevice() {
    if (!m_initialized) return nullptr;
    ReleaseTracks();
    MIX_Mixer* const device = std::exchange(m_mixer, nullptr);
    m_initialized = false;
    return device;
}

void AudioEngine::ReleaseTracks() {
    std::vector<AudioHandle> active;
    active.reserve(m_playbacks.size());
    for (const auto& [id, record] : m_playbacks) {
        if (!record.state.Terminal()) active.push_back(AudioHandle{id});
    }
    for (const AudioHandle handle : active) Finish(handle, PlaybackStatus::Stopped);
    m_trackPlaybacks.clear();
    // Waits for reads still in flight; they reference the VFS.
    m_prefetched.clear();
    m_prefetchOrder.clear();
    m_retiredPrefetches.clear();
    for (MIX_Track*& track : m_bgmTracks) {
        if (track) MIX_DestroyTrack(track), track = nullptr;
    }
    m_bgmAudio = { nullptr, nullptr };
    if (m_voiceTrack) MIX_DestroyTrack(m_voiceTrack), m_voiceTrack = nullptr;
    if (m_ambienceTrack) {
        MIX_DestroyTrack(m_ambienceTrack);
        m_ambienceTrack = nullptr;
    }
    m_ambienceAudio = nullptr;
    if (m_voiceAudio.audio) {
        MIX_DestroyAudio(m_voiceAudio.audio);
        m_voiceAudio = {};
    }
    for (MIX_Track* t : m_seTracks) {
        MIX_DestroyTrack(t);
    }
    m_seTracks.clear();
    m_seTrackAudio.clear();
    m_seTrackGain.clear();
    for (auto& [id, channel] : m_seChannels)
        if (channel.track) MIX_DestroyTrack(channel.track);
    m_seChannels.clear();
    for (auto& [path, entry] : m_audio) {
        if (entry.audio) {
            MIX_DestroyAudio(entry.audio);
        }
    }
    m_audio.clear();
}

void AudioEngine::Prefetch(const std::string& path) {
    if (!m_initialized || path.empty() || path == m_voicePath ||
        m_prefetched.contains(path) || m_audio.contains(path))
        return;
    std::erase_if(m_retiredPrefetches, [](const auto& read) { return read.Ready(); });
    constexpr std::size_t kMaxPrefetched = 16;
    while (m_prefetchOrder.size() >= kMaxPrefetched) {
        const auto evicted = m_prefetched.find(m_prefetchOrder.front());
        // Skipping fast through voiced lines evicts reads that never
        // started; those are cancelled, and only running reads are kept.
        if (!evicted->second.Cancel() && !evicted->second.Ready())
            m_retiredPrefetches.push_back(std::move(evicted->second));
        m_prefetched.erase(evicted);
        m_prefetchOrder.pop_front();
    }
    try {
        m_prefetched.emplace(path, jobs::JobSystem::Shared().Submit(
                                       [vfs = &m_vfs, path] { return vfs->Read(path); }));
    } catch (const std::exception&) {
        return;  // ReadAudioFile falls back to a synchronous read.
    }
    m_prefetchOrder.push_back(path);
}

std::string AudioEngine::AddMemoryAudio(io::Bytes bytes) {
    std::string name = "memory:audio/" + std::to_string(m_nextMemoryAudio++);
    m_memoryAudio.insert_or_assign(name, std::move(bytes));
    m_memoryAudioOrder.push_back(name);
    while (m_memoryAudioOrder.size() > kMemoryAudioFiles) {
        m_memoryAudio.erase(m_memoryAudioOrder.front());
        m_memoryAudioOrder.pop_front();
    }
    return name;
}

std::optional<io::Bytes> AudioEngine::ReadAudioFile(const std::string& path) {
    if (const auto memory = m_memoryAudio.find(path); memory != m_memoryAudio.end()) return memory->second;
    const auto found = m_prefetched.find(path);
    if (found == m_prefetched.end()) {
        if (diag::FrameProfiler::Instance().Enabled())
            diag::FrameProfiler::Instance().Note("audio-read-sync:" + path);
        return m_vfs.Read(path);
    }
    const std::uint64_t started = SDL_GetTicksNS();
    std::optional<io::Bytes> bytes;
    try {
        bytes = found->second.get();
    } catch (const std::exception&) {
        bytes = m_vfs.Read(path);
    }
    if (const std::uint64_t ms = (SDL_GetTicksNS() - started) / 1'000'000;
        ms >= 2 && diag::FrameProfiler::Instance().Enabled())
        diag::FrameProfiler::Instance().Note("audio-read-wait:" + std::to_string(ms) + "ms");
    m_prefetched.erase(found);
    std::erase(m_prefetchOrder, path);
    return bytes;
}

MIX_Audio* AudioEngine::AcquireAudio(const std::string& path, bool predecode) {
    ++m_useCounter;
    if (auto it = m_audio.find(path); it != m_audio.end()) {
        it->second.lastUse = m_useCounter;
        return it->second.audio;
    }
    auto bytes = ReadAudioFile(path);
    if (!bytes) {
        PX_LOG_WARN("AudioEngine: audio not found '{}'", path);
        m_audio[path] = AudioEntry{ nullptr, nullptr, m_useCounter };
        return nullptr;
    }
    auto held = std::make_shared<io::Bytes>(std::move(*bytes));
    MIX_Audio* audio = LoadAudioIgnoringLoops(m_mixer, *held, predecode);
    if (!audio) {
        PX_LOG_WARN("AudioEngine: failed to load audio '{}': {}", path, SDL_GetError());
        m_audio[path] = AudioEntry{ nullptr, nullptr, m_useCounter };
        return nullptr;
    }
    AudioEntry entry{ audio, held, m_useCounter };
    if (const auto loop = WavSampleLoop(*held)) entry.wavLoop = LoopFrames{loop->first, loop->second};
    m_audio[path] = std::move(entry);
    EvictAudio(kMaxAudioEntries);
    return audio;
}

void AudioEngine::EvictAudio(const std::size_t limit) {
    if (m_audio.size() <= limit) {
        return;
    }
    std::vector<std::pair<std::uint64_t, std::string>> order;
    order.reserve(m_audio.size());
    for (const auto& [path, entry] : m_audio) {
        order.emplace_back(entry.lastUse, path);
    }
    std::sort(order.begin(), order.end());
    // The mixer thread may start a queued cue at any time.
    std::vector<MIX_Audio*> musicAudio;
    if (m_mixer) MIX_LockMixer(m_mixer);
    musicAudio.push_back(m_playingCue.audio);
    for (const PreparedCue& cue : m_musicQueue) musicAudio.push_back(cue.audio);
    if (m_mixer) MIX_UnlockMixer(m_mixer);

    for (const auto& [lastUse, path] : order) {
        if (m_audio.size() <= limit) {
            break;
        }
        auto it = m_audio.find(path);
        if (it == m_audio.end()) {
            continue;
        }
        MIX_Audio* audio = it->second.audio;
        if (audio && (audio == m_bgmAudio[0] || audio == m_bgmAudio[1] || audio==m_ambienceAudio ||
                      std::ranges::find(musicAudio, audio) != musicAudio.end())) {
            continue;  // a BGM track may still reference it, or a queued cue start with it
        }
        if (audio && std::ranges::any_of(m_seChannels, [audio](const auto& entry) {
                return entry.second.audio == audio; }))
            continue;  // a sound effect channel holds it
        bool busy = false;
        if (audio) {
            for (std::size_t i = 0; i < m_seTracks.size(); ++i) {
                if (m_seTrackAudio[i] != audio) {
                    continue;
                }
                // A paused cue (including one paused by a lifecycle
                // suspend) still needs its audio when it resumes.
                if (MIX_TrackPlaying(m_seTracks[i]) ||
                    MIX_TrackPaused(m_seTracks[i])) {
                    busy = true;
                    break;
                }
                MIX_SetTrackAudio(m_seTracks[i], nullptr);
                m_seTrackAudio[i] = nullptr;
            }
        }
        if (busy) {
            continue;
        }
        if (audio) {
            MIX_DestroyAudio(audio);
        }
        m_audio.erase(it);
    }
}

void AudioEngine::SetSuspended(const bool suspended) {
    if (!m_initialized || suspended == m_suspended) return;
    m_suspended = suspended;
    std::vector<MIX_Track*> live(m_bgmTracks.begin(), m_bgmTracks.end());
    live.push_back(m_voiceTrack);
    live.push_back(m_ambienceTrack);
    live.insert(live.end(), m_seTracks.begin(), m_seTracks.end());
    for (const auto& [id, channel] : m_seChannels) live.push_back(channel.track);
    if (suspended) {
        m_suspendedTracks.clear();
        for (MIX_Track* track : live)
            if (track && MIX_TrackPlaying(track) && MIX_PauseTrack(track))
                m_suspendedTracks.push_back(track);
        PX_LOG_INFO("AudioEngine suspended tracks={}", m_suspendedTracks.size());
        return;
    }
    std::size_t resumed = 0;
    for (MIX_Track* track : m_suspendedTracks)
        if (std::ranges::find(live, track) != live.end() &&
            MIX_TrackPaused(track) && MIX_ResumeTrack(track))
            ++resumed;
    m_suspendedTracks.clear();
    PX_LOG_INFO("AudioEngine resumed tracks={}", resumed);
}

std::size_t AudioEngine::TrimReclaimable() {
    const std::size_t before = m_audio.size();
    EvictAudio(0);
    std::size_t released = before - m_audio.size();
    for (auto it = m_prefetched.begin(); it != m_prefetched.end();) {
        if (it->second.Ready()) {
            std::erase(m_prefetchOrder, it->first);
            it = m_prefetched.erase(it);
            ++released;
        } else {
            ++it;
        }
    }
    released += std::erase_if(m_retiredPrefetches,
                              [](const auto& read) { return read.Ready(); });
    PX_LOG_INFO("AudioEngine trimmed reclaimable entries={}", released);
    return released;
}

MIX_Track* AudioEngine::AcquireSeTrack(MIX_Audio* audio) {
    for (std::size_t i = 0; i < m_seTracks.size(); ++i) {
        if (!MIX_TrackPlaying(m_seTracks[i])) {
            m_seTrackAudio[i] = audio;
            return m_seTracks[i];
        }
    }
    if (m_seTracks.size() < kMaxSeTracks) {
        MIX_Track* t = MIX_CreateTrack(m_mixer);
        if (t) {
            m_seTracks.push_back(t);
            m_seTrackAudio.push_back(audio);
            m_seTrackGain.push_back(1.0f);
        }
        return t;
    }
    m_seTrackAudio.front() = audio;
    return m_seTracks.front();
}

AudioEngine::AudioHandle AudioEngine::NextHandle() {
    if (m_nextHandle == 0) ++m_nextHandle;
    return AudioHandle{m_nextHandle++};
}

void AudioEngine::ForgetTerminalHandle(const AudioHandle handle) {
    const auto found = m_playbacks.find(handle.value);
    if (found != m_playbacks.end() && found->second.state.Terminal())
        m_playbacks.erase(found);
    std::erase(m_terminalHistory, handle);
    std::erase(m_completions, handle);
}

AudioEngine::PlaybackRecord* AudioEngine::Find(const AudioHandle handle) {
    const auto found = m_playbacks.find(handle.value);
    return found == m_playbacks.end() ? nullptr : &found->second;
}

const AudioEngine::PlaybackRecord* AudioEngine::Find(
    const AudioHandle handle) const {
    const auto found = m_playbacks.find(handle.value);
    return found == m_playbacks.end() ? nullptr : &found->second;
}

void AudioEngine::TrimTerminalHistory() {
    while (m_terminalHistory.size() > kTerminalHistoryCapacity) {
        const AudioHandle oldest = m_terminalHistory.front();
        m_terminalHistory.pop_front();
        const auto found = m_playbacks.find(oldest.value);
        if (found != m_playbacks.end() && found->second.state.Terminal())
            m_playbacks.erase(found);
    }
}

void AudioEngine::Finish(const AudioHandle handle,
                         const PlaybackStatus status) {
    PlaybackRecord* record = Find(handle);
    if (!record || record->state.Terminal()) return;
    record->state.status = status;
    if (record->track) {
        const auto track = m_trackPlaybacks.find(record->track);
        if (track != m_trackPlaybacks.end() && track->second == handle)
            m_trackPlaybacks.erase(track);
    }
    if (m_musicHandle == handle) {
        m_musicHandle = {};
        m_bgmPath.clear();
        DisarmMusic();
    }
    if (m_voiceHandle == handle) {
        m_voiceHandle = {};
        m_voicePath.clear();
    }
    if (m_ambienceHandle == handle) {
        m_ambienceHandle = {};
        m_ambiencePath.clear();
    }
    if (status == PlaybackStatus::Completed) {
        if (m_completions.size() == kTerminalHistoryCapacity)
            m_completions.erase(m_completions.begin());
        m_completions.push_back(handle);
        if (m_completion) m_completion(handle);
    }
    m_terminalHistory.push_back(handle);
    TrimTerminalHistory();
}

void AudioEngine::FinishTrackPlayback(MIX_Track* track,
                                      const PlaybackStatus status) {
    const auto found = m_trackPlaybacks.find(track);
    if (found != m_trackPlaybacks.end()) Finish(found->second, status);
}

MIX_Track* AudioEngine::StartSoundEffect(const std::string& path, const float gain) {
    if (!m_initialized) return nullptr;
    MIX_Audio* audio = AcquireAudio(path, /*predecode=*/true);
    if (!audio) return nullptr;
    MIX_Track* track = AcquireSeTrack(audio);
    if (!track) return nullptr;
    for (std::size_t i = 0; i < m_seTracks.size(); ++i)
        if (m_seTracks[i] == track) m_seTrackGain[i] = std::clamp(gain, 0.0f, 1.0f);
    const bool wasPlaying = MIX_TrackPlaying(track);
    FinishTrackPlayback(track, wasPlaying ? PlaybackStatus::Stopped
                                          : PlaybackStatus::Completed);
    MIX_StopTrack(track, 0);
    if (!MIX_SetTrackAudio(track, audio)) return nullptr;
    ApplyMixGains();
    return MIX_PlayTrack(track, 0) ? track : nullptr;
}

bool AudioEngine::StartVoice(const std::string& path) {
    if (!m_initialized || !m_voiceTrack) return false;
    const std::uint64_t started = SDL_GetTicksNS();
    // Voice lines are unique per dialogue line. Caching every line would grow
    // without bound, so each voice owns only the bytes used by the live track.
    auto bytes = ReadAudioFile(path);
    if (!bytes) {
        PX_LOG_WARN("AudioEngine: audio not found '{}'", path);
        return false;
    }
    MIX_StopTrack(m_voiceTrack, 0);
    if (m_voiceAudio.audio) {
        MIX_SetTrackAudio(m_voiceTrack, nullptr);
        MIX_DestroyAudio(m_voiceAudio.audio);
        m_voiceAudio = {};
    }
    // Decode while playing on the mixer thread. Predecoding a voice line
    // stalled the frame that advanced to it by 30-150 ms.
    auto held = std::make_shared<io::Bytes>(std::move(*bytes));
    MIX_Audio* audio = LoadAudioIgnoringLoops(m_mixer, *held, /*predecode=*/false);
    if (!audio) {
        PX_LOG_WARN("AudioEngine: failed to load voice '{}': {}", path,
                    SDL_GetError());
        return false;
    }
    m_voiceAudio = AudioEntry{audio, held, 0};
    if (diag::FrameProfiler::Instance().Enabled())
        diag::FrameProfiler::Instance().Note(
            "voice-load:" + std::to_string((SDL_GetTicksNS() - started) / 1'000'000) + "ms");
    if (!MIX_SetTrackAudio(m_voiceTrack, audio)) return false;
    m_voicePath = path;
    ApplyMixGains();
    if (!MIX_PlayTrack(m_voiceTrack, 0)) return false;
    return true;
}

bool AudioEngine::StartAmbience(const std::string& path, const bool loop,
                                const int fadeMs, const float gain) {
    if (!m_initialized || !m_ambienceTrack) return false;
    MIX_Audio* audio = AcquireAudio(path, false);
    if (!audio || !MIX_SetTrackAudio(m_ambienceTrack, audio)) return false;
    m_ambienceAudio = audio;
    m_ambienceCueGain = std::clamp(gain, 0.0f, 1.0f);
    ApplyMixGains();
    // Ambience loops between its loop points like music, from the start.
    PreparedCue cue{.cue = m_ambienceCue, .audio = audio, .frames = ResolveLoop(m_ambienceCue, audio)};
    cue.cue.path = path;
    cue.cue.loop = loop;
    if (!PlayPrepared(m_ambienceTrack, cue, /*last=*/true, fadeMs, 0)) return false;
    m_ambiencePath = path;
    m_ambienceLoop = loop;
    return true;
}

void AudioEngine::StopMusicTracks(const int fadeMs) {
    if (!m_initialized) return;
    // Nothing follows a stopped track, also when its fade-out ends.
    DisarmMusic();
    const Sint64 frames = fadeMs > 0 ? MIX_MSToFrames(m_sampleRate, fadeMs) : 0;
    for (MIX_Track* track : m_bgmTracks)
        if (track) MIX_StopTrack(track, frames);
    m_bgmPath.clear();
}

float AudioEngine::VoiceLevel() const {
    if (!m_initialized || !m_voiceTrack || m_voicePath.empty() || m_suspended ||
        !MIX_TrackPlaying(m_voiceTrack))
        return 0.0f;
    // The mixer stops calling back for a paused or finished track; a stale
    // reading must not hold a mouth open.
    if (SDL_GetTicks() - m_voiceMeter.ticks.load(std::memory_order_relaxed) > 150)
        return 0.0f;
    return std::clamp(m_voiceMeter.level.load(std::memory_order_relaxed), 0.0f, 1.0f);
}

void AudioEngine::StopVoiceTrack() {
    if (m_initialized && m_voiceTrack) MIX_StopTrack(m_voiceTrack, 0);
    m_voicePath.clear();
}

void AudioEngine::StopAmbienceTrack(const int fadeMs) {
    if (m_initialized && m_ambienceTrack)
        MIX_StopTrack(m_ambienceTrack,
                      fadeMs > 0 ? MIX_MSToFrames(m_sampleRate, fadeMs) : 0);
    m_ambiencePath.clear();
}

void AudioEngine::StopTransientSoundEffects() {
    for (MIX_Track* track : m_seTracks) {
        if (!track) continue;
        MIX_StopTrack(track, 0);
        FinishTrackPlayback(track, PlaybackStatus::Stopped);
    }
    for (auto& [id, channel] : m_seChannels) StopSeChannel(channel, 0);
}

AudioEngine::AudioHandle AudioEngine::Play(PlaybackRequest request) {
    if (!diag::FrameProfiler::Instance().Enabled()) return PlayWithHandle(std::move(request), {});
    const std::uint64_t started = SDL_GetTicksNS();
    const std::string path = request.path;
    const AudioHandle handle = PlayWithHandle(std::move(request), {});
    diag::FrameProfiler::Instance().Note("audio-start:" + path + ":" +
                                         std::to_string((SDL_GetTicksNS() - started) / 1'000'000) + "ms");
    return handle;
}

AudioEngine::AudioHandle AudioEngine::PlayWithHandle(
    PlaybackRequest request, const AudioHandle restoredHandle) {
    AudioHandle handle = restoredHandle;
    if (handle) {
        ForgetTerminalHandle(handle);
        // A restored handle must never make a later fresh handle go backward.
        if (handle.value >= m_nextHandle) m_nextHandle = handle.value + 1;
    } else {
        handle = NextHandle();
    }
    PlaybackRecord record;
    record.state.handle = handle;
    record.state.bus = request.bus;
    record.state.status = PlaybackStatus::Playing;
    record.state.path = request.path;
    record.state.loop = request.loop;
    if (!request.loopPath.empty()) {
        record.state.phase = PlaybackPhase::Intro;
        record.state.introPath = request.path;
        record.state.loopPath = request.loopPath;
        record.state.loop = false;
    }
    m_playbacks.emplace(handle.value, std::move(record));

    if (!m_initialized || request.path.empty() ||
        (!request.loopPath.empty() && request.bus != Bus::Music) ||
        (!request.loopPath.empty() && request.loopPath == request.path)) {
        Finish(handle, PlaybackStatus::Failed);
        return handle;
    }

    MIX_Track* track = nullptr;
    switch (request.bus) {
        case Bus::Music: {
            if (m_musicHandle) Finish(m_musicHandle, PlaybackStatus::Stopped);
            // The path, then `then` (or loopPath, an intro's body): one list.
            std::vector<MusicCue> cues{{request.path, request.loop, request.loopStart, request.loopEnd}};
            if (!request.loopPath.empty()) cues.push_back({request.loopPath, true, {}, {}});
            cues.insert(cues.end(), request.then.begin(), request.then.end());
            if (cues.size() > 1) cues.front().loop = false;
            if (StartMusicCues(std::move(cues), std::max(0, request.fadeMs), request.gain,
                               std::max<std::int64_t>(0, request.startFrame))) {
                track = m_bgmTracks[m_bgmActive];
                m_musicHandle = handle;
                if (PlaybackRecord* listed = Find(handle); listed && listed->state.phase == PlaybackPhase::Single &&
                    !request.then.empty()) {
                    listed->state.phase = PlaybackPhase::Intro;
                    listed->state.introPath = request.path;
                    listed->state.loopPath = request.then.back().path;
                    listed->state.loop = false;
                }
            }
            break;
        }
        case Bus::SoundEffect:
            track = StartSoundEffect(request.path, request.gain);
            break;
        case Bus::Voice:
            if (m_voiceHandle) Finish(m_voiceHandle, PlaybackStatus::Stopped);
            if (StartVoice(request.path)) {
                track = m_voiceTrack;
                m_voiceHandle = handle;
            }
            break;
        case Bus::Ambience:
            if (m_ambienceHandle)
                Finish(m_ambienceHandle, PlaybackStatus::Stopped);
            if (StartAmbience(request.path, request.loop,
                              std::max(0, request.fadeMs), request.gain)) {
                track = m_ambienceTrack;
                m_ambienceHandle = handle;
            }
            break;
    }
    if (!track) {
        if (request.bus == Bus::Music) StopMusicTracks(0);
        else if (request.bus == Bus::Voice) StopVoiceTrack();
        else if (request.bus == Bus::Ambience) StopAmbienceTrack(0);
        Finish(handle, PlaybackStatus::Failed);
        return handle;
    }
    PlaybackRecord* started = Find(handle);
    started->track = track;
    m_trackPlaybacks[track] = handle;
    return handle;
}

AudioEngine::AudioHandle AudioEngine::PlayIntroLoop(
    const Bus bus, const std::string& introPath, const std::string& loopPath,
    const int fadeMs, const float gain) {
    return Play({.bus=bus,
                 .path=introPath,
                 .loop=false,
                 .fadeMs=fadeMs,
                 .loopPath=loopPath,
                 .gain=gain});
}

std::optional<AudioEngine::PlaybackState> AudioEngine::Playback(
    const AudioHandle handle) const {
    const PlaybackRecord* record = Find(handle);
    if (!record) return std::nullopt;
    PlaybackState state = record->state;
    if (!state.Terminal() && record->track) {
        state.playbackFrame = std::max<Sint64>(
            0, MIX_GetTrackPlaybackPosition(record->track));
    }
    return state;
}

AudioEngine::PlaybackStatus AudioEngine::Status(
    const AudioHandle handle) const {
    const PlaybackRecord* record = Find(handle);
    return record ? record->state.status : PlaybackStatus::Invalid;
}

std::optional<AudioEngine::PlaybackStatus> AudioEngine::GetStatus(
    const AudioHandle handle) const {
    const PlaybackRecord* record = Find(handle);
    if (!record) return std::nullopt;
    return record->state.status;
}

bool AudioEngine::IsComplete(const AudioHandle handle) const {
    return Status(handle) == PlaybackStatus::Completed;
}

bool AudioEngine::Active(const AudioHandle handle) const {
    const PlaybackStatus status = Status(handle);
    return status == PlaybackStatus::Playing || status == PlaybackStatus::Paused;
}

bool AudioEngine::Playing(const AudioHandle handle) const {
    return Status(handle) == PlaybackStatus::Playing;
}

bool AudioEngine::Paused(const AudioHandle handle) const {
    return Status(handle) == PlaybackStatus::Paused;
}

bool AudioEngine::Pause(const AudioHandle handle) {
    PlaybackRecord* record = Find(handle);
    if (!record || record->state.status != PlaybackStatus::Playing ||
        !record->track)
        return false;
    if (!MIX_TrackPlaying(record->track) &&
        !MIX_TrackPaused(record->track)) {
        Finish(handle, PlaybackStatus::Completed);
        return false;
    }
    if (!SetTrackPaused(record->track, true)) return false;
    record->state.status = PlaybackStatus::Paused;
    return true;
}

bool AudioEngine::Resume(const AudioHandle handle) {
    PlaybackRecord* record = Find(handle);
    if (!record || record->state.status != PlaybackStatus::Paused ||
        !SetTrackPaused(record->track, false))
        return false;
    record->state.status = PlaybackStatus::Playing;
    return true;
}

bool AudioEngine::Stop(const AudioHandle handle, const int fadeMs) {
    PlaybackRecord* record = Find(handle);
    if (!record || record->state.Terminal()) return false;
    switch (record->state.bus) {
        case Bus::Music: StopMusicTracks(std::max(0, fadeMs)); break;
        case Bus::Voice: StopVoiceTrack(); break;
        case Bus::Ambience: StopAmbienceTrack(std::max(0, fadeMs)); break;
        case Bus::SoundEffect:
            if (record->track)
                MIX_StopTrack(record->track,
                              fadeMs > 0
                                  ? MIX_MSToFrames(m_sampleRate, fadeMs)
                                  : 0);
            break;
    }
    Finish(handle, PlaybackStatus::Stopped);
    return true;
}

bool AudioEngine::Seek(const AudioHandle handle,
                       const std::int64_t playbackFrame) {
    PlaybackRecord* record = Find(handle);
    if (!record || record->state.Terminal() || !record->track ||
        playbackFrame < 0 ||
        !MIX_SetTrackPlaybackPosition(record->track, playbackFrame))
        return false;
    record->state.playbackFrame = playbackFrame;
    return true;
}

std::vector<AudioEngine::AudioHandle> AudioEngine::TakeCompletions() {
    std::vector<AudioHandle> completed = std::move(m_completions);
    m_completions.clear();
    return completed;
}

AudioEngine::AudioHandle AudioEngine::PlayBGM(const std::string& path,
                                              const bool loop,
                                              const int fadeMs,
                                              const float gain) {
    return Play({.bus=Bus::Music,
                 .path=path,
                 .loop=loop,
                 .fadeMs=fadeMs,
                 .gain=gain});
}

void AudioEngine::PlaySE(const std::string& path, const float gain) {
    (void)Play({.bus=Bus::SoundEffect, .path=path, .gain=gain});
}

void AudioEngine::PlaySEChannel(const int channel, const std::string& path, const float gain,
                                const bool loop, const int fadeMs) {
    if (channel <= 0) {
        PlaySE(path, gain);
        return;
    }
    if (channel > kMaxSeChannel) return;
    (void)StartSeChannel(channel, path, gain, loop, fadeMs);
}

bool AudioEngine::StartSeChannel(const int channel, const std::string& path, const float gain,
                                 const bool loop, const int fadeMs,
                                 const std::int64_t seekFrame) {
    if (!m_initialized) return false;
    SeChannel& entry = m_seChannels[channel];
    if (!entry.track) entry.track = MIX_CreateTrack(m_mixer);
    if (!entry.track) return false;
    MIX_StopTrack(entry.track, 0);
    entry.path.clear();
    MIX_Audio* audio = AcquireAudio(path, /*predecode=*/!loop);
    if (!audio || !MIX_SetTrackAudio(entry.track, audio)) return false;
    entry.audio = audio;
    entry.gain = std::clamp(gain, 0.0f, 1.0f);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, MIX_PROP_PLAY_LOOPS_NUMBER, loop ? -1 : 0);
    if (fadeMs > 0)
        SDL_SetNumberProperty(props, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, fadeMs);
    if (seekFrame > 0)
        SDL_SetNumberProperty(props, MIX_PROP_PLAY_START_FRAME_NUMBER, seekFrame);
    ApplyMixGains();
    const bool started = MIX_PlayTrack(entry.track, props);
    SDL_DestroyProperties(props);
    if (!started) return false;
    entry.path = path;
    entry.loop = loop;
    return true;
}

void AudioEngine::StopSeChannel(SeChannel& channel, const int fadeMs) {
    if (m_initialized && channel.track)
        MIX_StopTrack(channel.track, fadeMs > 0 ? MIX_MSToFrames(m_sampleRate, fadeMs) : 0);
    channel.path.clear();
    channel.loop = false;
}

bool AudioEngine::SEChannelPlaying(const int channel) const {
    const auto found = m_seChannels.find(channel);
    return found != m_seChannels.end() && found->second.track && !found->second.path.empty() &&
           MIX_TrackPlaying(found->second.track);
}

void AudioEngine::StopSE(const int fadeMs, const int channel) {
    if (!m_initialized) return;
    if (channel > 0) {
        if (const auto found = m_seChannels.find(channel); found != m_seChannels.end())
            StopSeChannel(found->second, fadeMs);
        return;
    }
    const auto frames = fadeMs > 0 ? MIX_MSToFrames(m_sampleRate, fadeMs) : 0;
    for (MIX_Track* track : m_seTracks) {
        if (!track) continue;
        MIX_StopTrack(track, frames);
        FinishTrackPlayback(track, PlaybackStatus::Stopped);
    }
    if (channel < 0)
        for (auto& [id, entry] : m_seChannels) StopSeChannel(entry, fadeMs);
}

void AudioEngine::PlayVoice(const std::string& path) {
    (void)Play({.bus=Bus::Voice, .path=path});
}

void AudioEngine::PlayAmbience(const std::string& path, const bool loop,
                               const int fadeMs, const float gain,
                               std::string loopStart, std::string loopEnd) {
    m_ambienceCue = MusicCue{path, loop, std::move(loopStart), std::move(loopEnd)};
    (void)Play({.bus=Bus::Ambience,
                .path=path,
                .loop=loop,
                .fadeMs=fadeMs,
                .gain=gain});
}

void AudioEngine::StopBGM(const int fadeMs) {
    if (m_musicHandle) (void)Stop(m_musicHandle, fadeMs);
    else StopMusicTracks(fadeMs);
}

void AudioEngine::StopVoice() {
    if (m_voiceHandle) (void)Stop(m_voiceHandle);
    else StopVoiceTrack();
}

void AudioEngine::StopAmbience(const int fadeMs) {
    if (m_ambienceHandle) (void)Stop(m_ambienceHandle, fadeMs);
    else StopAmbienceTrack(fadeMs);
}

void AudioEngine::Update() {
    if (!m_initialized) return;
    const bool duck = m_voiceTrack && MIX_TrackPlaying(m_voiceTrack);
    if (duck != m_voiceDucking) {
        m_voiceDucking = duck;
        ApplyMixGains();
    }

    // The mixer thread hands a finished music track over to its next cue.
    SyncMusicHandoff();

    std::vector<AudioHandle> completed;
    completed.reserve(m_trackPlaybacks.size());
    for (const auto& [track, handle] : m_trackPlaybacks) {
        const PlaybackRecord* record = Find(handle);
        if (record && record->state.status == PlaybackStatus::Playing &&
            track && !MIX_TrackPlaying(track) && !MIX_TrackPaused(track))
            completed.push_back(handle);
    }
    for (const AudioHandle handle : completed)
        Finish(handle, PlaybackStatus::Completed);
}

bool AudioEngine::AnyTrackPlaying() const {
    if (!m_initialized) return false;
    const auto playing = [](MIX_Track* track) { return track && MIX_TrackPlaying(track); };
    return std::ranges::any_of(m_bgmTracks, playing) || playing(m_voiceTrack) ||
           playing(m_ambienceTrack) || std::ranges::any_of(m_seTracks, playing) ||
           std::ranges::any_of(m_seChannels, [&](const auto& entry) { return playing(entry.second.track); });
}

void AudioEngine::AdvanceFrameClock(const double seconds) {
    if (!m_initialized || m_output != Output::FrameClock || !(seconds > 0.0)) return;
    if (!AnyTrackPlaying()) {
        m_pendingFrames = 0.0;
        return;
    }
    // A stalled or resumed host does not mix minutes of audio in one frame.
    m_pendingFrames += std::min(seconds, 0.25) * static_cast<double>(m_sampleRate);
    const auto frames = static_cast<std::size_t>(m_pendingFrames);
    if (frames == 0) return;
    m_pendingFrames -= static_cast<double>(frames);
    SDL_AudioSpec spec{};
    if (!MIX_GetMixerFormat(m_mixer, &spec) || spec.channels <= 0) return;
    const std::size_t samples = frames * static_cast<std::size_t>(spec.channels);
    if (m_frameClockBuffer.size() < samples) m_frameClockBuffer.resize(samples);
    // The mixer's format is F32 (Init); the samples are discarded.
    (void)MIX_Generate(m_mixer, m_frameClockBuffer.data(),
                       static_cast<int>(samples * sizeof(float)));
}

std::optional<std::uint64_t> AudioEngine::NextEventDelayMs() const {
    if (!m_initialized) return std::nullopt;
    std::optional<std::uint64_t> soonest;
    const auto consider = [&soonest](MIX_Track* track) {
        if (!track || !MIX_TrackPlaying(track) || MIX_TrackPaused(track)) return;
        // Negative for a loop or a stream of unknown length: no end to wait for.
        const Sint64 frames = MIX_GetTrackRemaining(track);
        if (frames < 0) return;
        const Sint64 ms = MIX_TrackFramesToMS(track, frames);
        if (ms < 0) return;
        const auto delay = static_cast<std::uint64_t>(ms);
        soonest = soonest ? std::min(*soonest, delay) : delay;
    };
    for (const auto& [track, handle] : m_trackPlaybacks) consider(track);
    consider(m_voiceTrack);
    return soonest;
}

AudioEngine::RuntimeState AudioEngine::CaptureState() const {
    const auto trackState = [](MIX_Track* track, const std::string& path,
                               const bool loop, const AudioHandle handle,
                               const float gain) {
        TrackState state{.path=path,.loop=loop};
        state.gain = gain;
        if (track && !path.empty()) {
            state.paused = MIX_TrackPaused(track);
            state.playing = state.paused || MIX_TrackPlaying(track);
            state.playbackFrame = std::max<Sint64>(0, MIX_GetTrackPlaybackPosition(track));
            state.handle = handle.value;
        }
        return state;
    };
    RuntimeState state;
    state.music = trackState(m_bgmTracks[m_bgmActive], m_bgmPath, m_bgmLoop,
                             m_musicHandle,
                             m_bgmCueGain[static_cast<std::size_t>(m_bgmActive)]);
    state.voice = trackState(m_voiceTrack, m_voicePath, false, m_voiceHandle, 1.0f);
    state.ambience = trackState(m_ambienceTrack, m_ambiencePath,
                                m_ambienceLoop, m_ambienceHandle, m_ambienceCueGain);
    if (state.ambience.playing) state.ambienceCue = m_ambienceCue;
    if (state.music.playing) {
        // The cue the mixer plays now, also just after a handover.
        const MusicView music = Music();
        if (music.playing) {
            state.music.path = music.cue.path;
            state.musicCue = music.cue;
            state.musicQueue = music.queue;
            state.music.loop = music.cue.loop;
        }
    }
    state.mainVolume = m_mainVolume;
    state.musicVolume = m_bgmVolume;
    state.voiceVolume = m_voiceVolume;
    state.sfxVolume = m_seVolume;
    state.ambienceVolume = m_ambienceVolume;
    for (const auto& [channel, entry] : m_seChannels) {
        if (!entry.loop || entry.path.empty() || !entry.track) continue;
        TrackState track = trackState(entry.track, entry.path, true, {}, entry.gain);
        if (track.playing) state.seChannels.push_back({channel, std::move(track)});
    }
    return state;
}

bool AudioEngine::ValidateState(const RuntimeState& state,
                                const bool requireResources) const {
    if (state.mainVolume < 0 || state.mainVolume > 128 ||
        state.musicVolume < 0 || state.musicVolume > 128 ||
        state.voiceVolume < 0 || state.voiceVolume > 128 ||
        state.sfxVolume < 0 || state.sfxVolume > 128 ||
        state.ambienceVolume < 0 || state.ambienceVolume > 128 ||
        state.music.playbackFrame < 0 || state.voice.playbackFrame < 0 ||
        state.ambience.playbackFrame < 0 ||
        state.music.handle == (std::numeric_limits<std::uint64_t>::max)() ||
        state.voice.handle == (std::numeric_limits<std::uint64_t>::max)() ||
        state.ambience.handle == (std::numeric_limits<std::uint64_t>::max)() ||
        (state.music.paused && !state.music.playing) ||
        (state.voice.paused && !state.voice.playing) ||
        (state.ambience.paused && !state.ambience.playing) ||
        (state.music.handle != 0 &&
         (state.music.handle == state.voice.handle ||
          state.music.handle == state.ambience.handle)) ||
        (state.voice.handle != 0 &&
         state.voice.handle == state.ambience.handle)) return false;
    for (std::size_t index = 0; index < state.seChannels.size(); ++index) {
        const auto& channel = state.seChannels[index];
        if (channel.channel <= 0 || channel.channel > kMaxSeChannel ||
            channel.track.playbackFrame < 0 || !std::isfinite(channel.track.gain) ||
            channel.track.gain < 0.0f || channel.track.gain > 1.0f ||
            std::any_of(state.seChannels.begin(), state.seChannels.begin() +
                            static_cast<std::ptrdiff_t>(index),
                        [&](const SeChannelState& other) { return other.channel == channel.channel; }))
            return false;
    }
    if (!requireResources) return true;
    for (const auto* track : {&state.music, &state.voice, &state.ambience}) {
        if (track->playing &&
            (track->path.empty() || !m_vfs.Exists(track->path))) return false;
    }
    for (const auto& channel : state.seChannels)
        if (channel.track.playing &&
            (channel.track.path.empty() || !m_vfs.Exists(channel.track.path))) return false;
    for (const auto& cue : state.musicQueue)
        if (cue.path.empty() || !m_vfs.Exists(cue.path)) return false;
    return true;
}

bool AudioEngine::PrepareRestoreState(const RuntimeState& state) {
    if (!ValidateState(state)) return false;
    // Headless validation has no mixer with which to decode.  The native
    // Player always initializes AudioEngine before constructing a session.
    if (!m_initialized) return true;
    for (const auto* track : {&state.music, &state.voice, &state.ambience}) {
        if (!track->playing) continue;
        MIX_Audio* audio = AcquireAudio(track->path, /*predecode=*/true);
        if (!audio) return false;
        const Sint64 duration = MIX_GetAudioDuration(audio);
        if (duration >= 0 && track->playbackFrame > duration) return false;
    }
    for (const auto& cue : state.musicQueue)
        if (!AcquireAudio(cue.path, /*predecode=*/false)) return false;
    for (const auto& channel : state.seChannels)
        if (channel.track.playing && !AcquireAudio(channel.track.path, /*predecode=*/false))
            return false;
    return true;
}

bool AudioEngine::RestoreState(const RuntimeState& state, const bool keepMatchingMusic,
                               const MusicRestore musicRestore) {
    if (!PrepareRestoreState(state)) return false;
    if (!m_initialized &&
        (state.music.playing || state.voice.playing || state.ambience.playing))
        return false;
    SetMainVolume(state.mainVolume);
    SetBGMVolume(state.musicVolume);
    SetVoiceVolume(state.voiceVolume);
    SetSEVolume(state.sfxVolume);
    SetAmbienceVolume(state.ambienceVolume);
    // Rollback to a line under the same music keeps it playing on.
    const MusicView now = Music();
    MusicCue saved = state.musicCue;
    saved.path = state.music.path;
    const bool keepMusic = keepMatchingMusic && state.music.playing && now.playing &&
                           now.cue == saved && now.queue == state.musicQueue && now.paused == state.music.paused;
    if (!keepMusic) StopBGM(0);
    StopVoice(); StopAmbience(0);
    // SE is explicitly transient: restore silences in-flight cues and never
    // replays them from checkpoint data.
    StopTransientSoundEffects();
    if (state.music.playing && !state.music.path.empty() && !keepMusic) {
        // The load policy: from the track's start when saved before its loop
        // start, else from the loop start; a short fade-in either way. Other
        // restores go on at the saved sample.
        const bool load = musicRestore == MusicRestore::Load;
        std::int64_t from = load ? 0 : state.music.playbackFrame;
        if (MIX_Audio* audio = load ? AcquireAudio(state.music.path, /*predecode=*/false) : nullptr) {
            const LoopFrames frames = ResolveLoop(saved, audio);
            if (frames.start > 0 && state.music.playbackFrame >= frames.start) from = frames.start;
        }
        std::vector<MusicCue> then = state.musicQueue;
        const AudioHandle handle = PlayWithHandle(
            {.bus=Bus::Music,
             .path=state.music.path,
             .loop=then.empty() ? saved.loop : false,
             .fadeMs=load ? kRestoreFadeMs : 0,
             .gain=state.music.gain,
             .loopStart=saved.loopStart,
             .loopEnd=saved.loopEnd,
             .then=std::move(then),
             .startFrame=from},
            AudioHandle{state.music.handle});
        if (!Active(handle)) return false;
        if (state.music.paused && !SetMusicPaused(true)) return false;
    }
    if (state.voice.playing && !state.voice.path.empty()) {
        const AudioHandle handle = PlayWithHandle(
            {.bus=Bus::Voice,.path=state.voice.path},
            AudioHandle{state.voice.handle});
        if (!Active(handle) || !Seek(handle, state.voice.playbackFrame))
            return false;
        if (state.voice.paused && !SetVoicePaused(true)) return false;
    }
    if (state.ambience.playing && !state.ambience.path.empty()) {
        m_ambienceCue = state.ambienceCue;
        m_ambienceCue.path = state.ambience.path;
        m_ambienceCue.loop = state.ambience.loop;
        const AudioHandle handle = PlayWithHandle(
            {.bus=Bus::Ambience,
             .path=state.ambience.path,
             .loop=state.ambience.loop},
            AudioHandle{state.ambience.handle});
        if (!Active(handle) || !Seek(handle, state.ambience.playbackFrame))
            return false;
        if (state.ambience.paused && !SetAmbiencePaused(true)) return false;
    }
    // Looping channel effects resume where they were (Artemis sesys_resume).
    for (const auto& channel : state.seChannels) {
        if (!channel.track.playing || channel.track.path.empty()) continue;
        if (!StartSeChannel(channel.channel, channel.track.path, channel.track.gain, true, 0,
                            channel.track.playbackFrame))
            return false;
        auto& entry = m_seChannels[channel.channel];
        if (channel.track.paused && entry.track) (void)MIX_PauseTrack(entry.track);
    }
    return true;
}

bool AudioEngine::RestoreMusicTrack(const TrackState& state, const int volume) {
    if (volume < 0 || volume > 128 || state.playbackFrame < 0) return false;
    SetBGMVolume(volume);
    StopBGM(0);
    if (!state.playing || state.path.empty()) return true;
    if (!m_initialized) return false;
    const AudioHandle handle = PlayWithHandle(
        {.bus=Bus::Music,.path=state.path,.loop=state.loop,.gain=state.gain},
        AudioHandle{state.handle});
    if (!Active(handle) || !Seek(handle, state.playbackFrame)) return false;
    return !state.paused || SetMusicPaused(true);
}

bool AudioEngine::RestoreVoiceTrack(const TrackState& state, const int volume) {
    if (volume < 0 || volume > 128 || state.playbackFrame < 0) return false;
    SetVoiceVolume(volume);
    StopVoice();
    if (!state.playing || state.path.empty()) return true;
    if (!m_initialized) return false;
    const AudioHandle handle = PlayWithHandle(
        {.bus=Bus::Voice,.path=state.path}, AudioHandle{state.handle});
    if (!Active(handle) || !Seek(handle, state.playbackFrame)) return false;
    return !state.paused || SetVoicePaused(true);
}

bool AudioEngine::RestoreAmbienceTrack(const TrackState& state,
                                       const int volume) {
    if (volume < 0 || volume > 128 || state.playbackFrame < 0) return false;
    SetAmbienceVolume(volume);
    StopAmbience(0);
    if (!state.playing || state.path.empty()) return true;
    if (!m_initialized) return false;
    const AudioHandle handle = PlayWithHandle(
        {.bus=Bus::Ambience,.path=state.path,.loop=state.loop,.gain=state.gain},
        AudioHandle{state.handle});
    if (!Active(handle) || !Seek(handle, state.playbackFrame)) return false;
    return !state.paused || SetAmbiencePaused(true);
}

bool AudioEngine::SetTrackPaused(MIX_Track* track, const bool paused) {
    if (!track) return true;
    if (paused) {
        if (MIX_TrackPaused(track) || !MIX_TrackPlaying(track)) return true;
        return MIX_PauseTrack(track);
    }
    return !MIX_TrackPaused(track) || MIX_ResumeTrack(track);
}

bool AudioEngine::SetMusicPaused(const bool paused) {
    if (!m_musicHandle)
        return SetTrackPaused(m_bgmTracks[m_bgmActive], paused);
    return paused ? Pause(m_musicHandle) : Resume(m_musicHandle);
}

bool AudioEngine::SetVoicePaused(const bool paused) {
    if (!m_voiceHandle) return SetTrackPaused(m_voiceTrack, paused);
    return paused ? Pause(m_voiceHandle) : Resume(m_voiceHandle);
}

bool AudioEngine::SetAmbiencePaused(const bool paused) {
    if (!m_ambienceHandle) return SetTrackPaused(m_ambienceTrack, paused);
    return paused ? Pause(m_ambienceHandle) : Resume(m_ambienceHandle);
}

void AudioEngine::SetBGMVolume(int volume) {
    m_bgmVolume = std::clamp(volume,0,128);ApplyMixGains();
}

void AudioEngine::SetSEVolume(int volume) {
    m_seVolume = std::clamp(volume,0,128);ApplyMixGains();
}

void AudioEngine::SetVoiceVolume(int volume) {
    m_voiceVolume = std::clamp(volume,0,128);ApplyMixGains();
}

void AudioEngine::SetVoiceProfileVolume(std::string profile, int volume) {
    if (profile.empty() || profile.size() > 64) return;
    m_voiceProfileVolumes[std::move(profile)] = std::clamp(volume, 0, 128);
    ApplyMixGains();
}

void AudioEngine::SetVoiceProfileFallbacks(
    std::vector<std::pair<std::string, std::string>> prefixes) {
    m_voiceProfileFallbacks = std::move(prefixes);
    ApplyMixGains();
}

void AudioEngine::SetVoiceDuckingEnabled(bool enabled) {
    m_voiceDuckingEnabled = enabled;
    ApplyMixGains();
}

void AudioEngine::ApplyMixGains(){
    const float main=ToGain(m_mainVolume),duck=(m_voiceDuckingEnabled&&m_voiceDucking)?0.45f:1.0f;
    for(std::size_t i=0;i<m_bgmTracks.size();++i)if(m_bgmTracks[i])MIX_SetTrackGain(m_bgmTracks[i],ToGain(m_bgmVolume)*main*duck*m_bgmCueGain[i]);
    for(std::size_t i=0;i<m_seTracks.size();++i)if(m_seTracks[i])MIX_SetTrackGain(m_seTracks[i],ToGain(m_seVolume)*main*m_seTrackGain[i]);
    for(const auto& [id,channel]:m_seChannels)if(channel.track)MIX_SetTrackGain(channel.track,ToGain(m_seVolume)*main*channel.gain);
    int profileVolume = 128;
    if (!m_voicePath.empty()) {
        const auto slash = m_voicePath.find_last_of("/\\");
        const auto parent = slash == std::string::npos ? std::string_view{} :
            std::string_view(m_voicePath).substr(0, slash);
        const auto parentSlash = parent.find_last_of("/\\");
        const std::string code(parent.substr(parentSlash == std::string_view::npos ? 0 : parentSlash + 1));
        if (const auto exact = m_voiceProfileVolumes.find(code);
            exact != m_voiceProfileVolumes.end()) profileVolume = exact->second;
        else {
            const std::string_view filename = std::string_view(m_voicePath).substr(
                slash == std::string::npos ? 0 : slash + 1);
            for (const auto& [prefix, profile] : m_voiceProfileFallbacks) {
                if (!filename.starts_with(prefix)) continue;
                if (const auto fallback = m_voiceProfileVolumes.find(profile);
                    fallback != m_voiceProfileVolumes.end()) profileVolume = fallback->second;
                break;
            }
        }
    }
    if(m_voiceTrack)MIX_SetTrackGain(m_voiceTrack,ToGain(m_voiceVolume)*ToGain(profileVolume)*main);
    if(m_ambienceTrack)MIX_SetTrackGain(m_ambienceTrack,ToGain(m_ambienceVolume)*main*duck*m_ambienceCueGain);
}
void AudioEngine::SetAmbienceVolume(int volume){m_ambienceVolume=std::clamp(volume,0,128);ApplyMixGains();}
void AudioEngine::SetMainVolume(int volume){m_mainVolume=std::clamp(volume,0,128);ApplyMixGains();}

}
