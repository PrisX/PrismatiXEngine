// AudioEngine: music that behaves like a soundtrack. A list of cues plays
// each once and loops the last; the mixer thread hands one finished track to
// the next without a gap (MIX_SetTrackStoppedCallback); loop points come from
// the Story, else the file's LOOPSTART/LOOPEND/LOOPLENGTH comments or WAV smpl
// loop, and loop sample-accurately on the mixer's own seek.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Audio/AudioLoopTags.h"

#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace px::audio {

namespace {

// Holds the mixer lock: the mixer thread starts queued cues under it.
class MixerLock {
public:
    explicit MixerLock(MIX_Mixer* mixer) : m_mixer(mixer) { if (m_mixer) MIX_LockMixer(m_mixer); }
    ~MixerLock() { if (m_mixer) MIX_UnlockMixer(m_mixer); }
    MixerLock(const MixerLock&) = delete;
    MixerLock& operator=(const MixerLock&) = delete;

private:
    MIX_Mixer* m_mixer;
};

std::uint32_t ReadU32(const std::span<const std::uint8_t> bytes, const std::size_t at) {
    return static_cast<std::uint32_t>(bytes[at]) | (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16) | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
}

std::optional<std::int64_t> WholeNumber(const std::string_view text) {
    std::int64_t value = 0;
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < 0) return std::nullopt;
    return value;
}

}  // namespace

struct MusicCallbacks {
    static void SDLCALL Stopped(void* userdata, MIX_Track* track) {
        static_cast<AudioEngine*>(userdata)->HandOffMusic(track);
    }
};

std::optional<std::pair<std::int64_t, std::int64_t>> WavSampleLoop(const std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 12 || std::string_view(reinterpret_cast<const char*>(bytes.data()), 4) != "RIFF" ||
        std::string_view(reinterpret_cast<const char*>(bytes.data()) + 8, 4) != "WAVE")
        return std::nullopt;
    std::size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const std::string_view id(reinterpret_cast<const char*>(bytes.data()) + at, 4);
        const std::uint32_t length = ReadU32(bytes, at + 4);
        const std::size_t body = at + 8;
        if (length > bytes.size() - body) return std::nullopt;
        // smpl: 36 bytes of header, the loop count at 28, then 24-byte loops
        // (id, type, start, end inclusive, fraction, play count).
        if (id == "smpl" && length >= 36) {
            const std::uint32_t loops = ReadU32(bytes, body + 28);
            for (std::uint32_t index = 0; index < loops; ++index) {
                const std::size_t loop = body + 36 + static_cast<std::size_t>(index) * 24;
                if (loop + 24 > body + length) break;
                if (ReadU32(bytes, loop + 4) != 0) continue;  // forward loops only
                const std::int64_t start = ReadU32(bytes, loop + 8);
                const std::int64_t end = static_cast<std::int64_t>(ReadU32(bytes, loop + 12)) + 1;
                if (end > start) return std::make_pair(start, end);
            }
            return std::nullopt;
        }
        at = body + length + (length & 1u);
    }
    return std::nullopt;
}

std::optional<std::int64_t> ParseLoopTag(const std::string_view value, const int sampleRate) {
    if (value.empty()) return std::nullopt;
    if (value.find(':') == std::string_view::npos && value.find('.') == std::string_view::npos)
        return WholeNumber(value);
    // HH:MM:SS.sss, any leading part left out.
    double seconds = 0.0;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t colon = value.find(':', start);
        const std::string part(value.substr(start, colon == std::string_view::npos ? std::string_view::npos : colon - start));
        char* end = nullptr;
        const double number = std::strtod(part.c_str(), &end);
        if (part.empty() || end != part.c_str() + part.size() || number < 0.0) return std::nullopt;
        seconds = seconds * 60.0 + number;
        if (colon == std::string_view::npos) break;
        start = colon + 1;
    }
    if (sampleRate <= 0) return std::nullopt;
    return static_cast<std::int64_t>(std::llround(seconds * sampleRate));
}

std::optional<AuthoredLoopPoint> ParseAuthoredLoopPoint(const std::string_view text) {
    if (text.empty()) return std::nullopt;
    const bool ms = text.ends_with("ms");
    const bool s = !ms && text.ends_with("s");
    const std::string number(text.substr(0, text.size() - (ms ? 2 : s ? 1 : 0)));
    if (!ms && !s) {
        const auto samples = WholeNumber(number);
        return samples ? std::optional(AuthoredLoopPoint{false, static_cast<double>(*samples)}) : std::nullopt;
    }
    char* end = nullptr;
    const double value = std::strtod(number.c_str(), &end);
    if (number.empty() || end != number.c_str() + number.size() || !std::isfinite(value) || value < 0.0)
        return std::nullopt;
    return AuthoredLoopPoint{true, ms ? value : value * 1000.0};
}

void AudioEngine::InstallMusicCallbacks() {
    for (MIX_Track* track : m_bgmTracks)
        if (track) MIX_SetTrackStoppedCallback(track, MusicCallbacks::Stopped, this);
}

AudioEngine::LoopFrames AudioEngine::ResolveLoop(const MusicCue& cue, MIX_Audio* audio) const {
    LoopFrames frames;
    if (!audio) return frames;
    SDL_AudioSpec spec{};
    const int rate = MIX_GetAudioFormat(audio, &spec) ? spec.freq : 0;
    const auto authored = [audio](const std::string& text) -> std::optional<std::int64_t> {
        const auto point = ParseAuthoredLoopPoint(text);
        if (!point) return std::nullopt;
        if (!point->milliseconds) return static_cast<std::int64_t>(point->value);
        return MIX_AudioMSToFrames(audio, static_cast<Sint64>(std::llround(point->value)));
    };
    // The file's own comments (Vorbis, Opus and FLAC keep them as properties).
    const SDL_PropertiesID props = MIX_GetAudioProperties(audio);
    const auto tag = [props, rate](const char* name) -> std::optional<std::int64_t> {
        const char* value = props ? SDL_GetStringProperty(props, name, nullptr) : nullptr;
        return value ? ParseLoopTag(value, rate) : std::nullopt;
    };
    const auto tagStart = tag("SDL_mixer.metadata.ogg.loopstart");
    std::optional<std::int64_t> tagEnd = tag("SDL_mixer.metadata.ogg.loopend");
    if (!tagEnd && tagStart)
        if (const auto length = tag("SDL_mixer.metadata.ogg.looplength"); length && *length > 0)
            tagEnd = *tagStart + *length;
    std::optional<LoopFrames> wav;
    if (const auto entry = m_audio.find(cue.path); entry != m_audio.end()) wav = entry->second.wavLoop;
    frames.start = authored(cue.loopStart).value_or(tagStart.value_or(wav ? wav->start : 0));
    frames.end = authored(cue.loopEnd).value_or(tagEnd.value_or(wav ? wav->end : -1));
    const Sint64 duration = MIX_GetAudioDuration(audio);
    if (duration > 0) {
        if (frames.start >= duration) frames.start = 0;
        if (frames.end > duration) frames.end = -1;
    }
    if (frames.end >= 0 && frames.end <= frames.start) frames.end = -1;
    return frames;
}

std::optional<AudioEngine::PreparedCue> AudioEngine::PrepareCue(const MusicCue& cue) {
    MIX_Audio* audio = AcquireAudio(cue.path, /*predecode=*/false);
    if (!audio) return std::nullopt;
    return PreparedCue{cue, audio, ResolveLoop(cue, audio)};
}

bool AudioEngine::PlayPrepared(MIX_Track* track, const PreparedCue& cue, const bool last, const int fadeMs,
                               const std::int64_t startFrame) {
    if (!track || !cue.audio || !MIX_SetTrackAudio(track, cue.audio)) return false;
    const bool loops = last && cue.cue.loop;
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, MIX_PROP_PLAY_LOOPS_NUMBER, loops ? -1 : 0);
    if (cue.frames.start > 0) SDL_SetNumberProperty(props, MIX_PROP_PLAY_LOOP_START_FRAME_NUMBER, cue.frames.start);
    // The loop end is where a looping pass goes back (a played-once cue runs to its end).
    if (loops && cue.frames.end > 0) SDL_SetNumberProperty(props, MIX_PROP_PLAY_MAX_FRAME_NUMBER, cue.frames.end);
    if (fadeMs > 0) SDL_SetNumberProperty(props, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, fadeMs);
    if (startFrame > 0) SDL_SetNumberProperty(props, MIX_PROP_PLAY_START_FRAME_NUMBER, startFrame);
    const bool started = MIX_PlayTrack(track, props);
    SDL_DestroyProperties(props);
    return started;
}

void AudioEngine::HandOffMusic(MIX_Track* track) {
    // On the mixer thread, with the mixer locked.
    const int index = track == m_bgmTracks[0] ? 0 : track == m_bgmTracks[1] ? 1 : -1;
    if (index < 0 || !m_bgmArmed[static_cast<std::size_t>(index)] || m_musicQueue.empty()) return;
    PreparedCue next = std::move(m_musicQueue.front());
    m_musicQueue.pop_front();
    if (!PlayPrepared(track, next, m_musicQueue.empty(), 0, 0)) {
        m_bgmArmed[static_cast<std::size_t>(index)] = false;
        return;
    }
    m_playingCue = std::move(next);
    m_musicHandoffs.fetch_add(1, std::memory_order_release);
}

void AudioEngine::DisarmMusic() {
    MixerLock lock(m_mixer);
    m_bgmArmed = {false, false};
    m_musicQueue.clear();
    m_playingCue = {};
}

void AudioEngine::SyncMusicHandoff() {
    const std::uint64_t handoffs = m_musicHandoffs.load(std::memory_order_acquire);
    if (handoffs == m_seenMusicHandoffs) return;
    PreparedCue playing;
    bool last = true;
    {
        MixerLock lock(m_mixer);
        m_seenMusicHandoffs = handoffs;
        playing = m_playingCue;
        last = m_musicQueue.empty();
    }
    m_bgmPath = playing.cue.path;
    m_bgmAudio[static_cast<std::size_t>(m_bgmActive)] = playing.audio;
    m_bgmLoop = last && playing.cue.loop;
    if (PlaybackRecord* record = Find(m_musicHandle)) {
        record->state.path = m_bgmPath;
        record->state.playbackFrame = 0;
        record->state.loop = m_bgmLoop;
        if (record->state.phase != PlaybackPhase::Single)
            record->state.phase = last ? PlaybackPhase::Loop : PlaybackPhase::Intro;
    }
    PX_LOG_INFO("AudioEngine music went on to '{}'", m_bgmPath);
}

bool AudioEngine::StartMusicCues(std::vector<MusicCue> cues, const int fadeMs, const float gain,
                                 const std::int64_t startFrame) {
    if (!m_initialized || cues.empty()) return false;
    std::vector<PreparedCue> prepared;
    for (const MusicCue& cue : cues) {
        if (auto ready = PrepareCue(cue)) prepared.push_back(std::move(*ready));
        else if (prepared.empty()) return false;
        else PX_LOG_WARN("AudioEngine: queued music '{}' could not be loaded; it is left out", cue.path);
    }
    MIX_Track* current = m_bgmTracks[static_cast<std::size_t>(m_bgmActive)];
    const bool crossfade = fadeMs > 0 && current && MIX_TrackPlaying(current);
    const int next = crossfade ? 1 - m_bgmActive : m_bgmActive;
    MIX_Track* track = m_bgmTracks[static_cast<std::size_t>(next)];
    if (!track) return false;
    // Nothing follows the track being replaced, also when its fade-out ends.
    DisarmMusic();
    MIX_StopTrack(track, 0);
    m_bgmAudio[static_cast<std::size_t>(next)] = prepared.front().audio;
    m_bgmCueGain[static_cast<std::size_t>(next)] = std::clamp(gain, 0.0f, 1.0f);
    ApplyMixGains();
    const bool last = prepared.size() == 1;
    {
        MixerLock lock(m_mixer);
        m_playingCue = prepared.front();
        m_musicQueue.assign(std::make_move_iterator(prepared.begin() + 1), std::make_move_iterator(prepared.end()));
        m_bgmArmed[static_cast<std::size_t>(next)] = true;
        m_seenMusicHandoffs = m_musicHandoffs.load(std::memory_order_acquire);
    }
    if (!PlayPrepared(track, prepared.front(), last, fadeMs, startFrame)) {
        DisarmMusic();
        return false;
    }
    m_bgmPath = prepared.front().cue.path;
    m_bgmLoop = last && prepared.front().cue.loop;
    if (crossfade) {
        MIX_StopTrack(current, MIX_MSToFrames(m_sampleRate, fadeMs));
        m_bgmActive = next;
    }
    return true;
}

AudioEngine::AudioHandle AudioEngine::PlayMusic(std::vector<MusicCue> cues, const int fadeMs, const float gain) {
    if (cues.empty()) return {};
    MusicCue first = cues.front();
    std::vector<MusicCue> then(std::make_move_iterator(cues.begin() + 1), std::make_move_iterator(cues.end()));
    return Play({.bus = Bus::Music,
                 .path = first.path,
                 .loop = first.loop,
                 .fadeMs = fadeMs,
                 .gain = gain,
                 .loopStart = first.loopStart,
                 .loopEnd = first.loopEnd,
                 .then = std::move(then)});
}

void AudioEngine::QueueMusic(std::vector<MusicCue> cues) {
    if (!m_initialized || cues.empty()) return;
    MIX_Track* track = m_bgmTracks[static_cast<std::size_t>(m_bgmActive)];
    if (m_bgmPath.empty() || !track || (!MIX_TrackPlaying(track) && !MIX_TrackPaused(track))) {
        (void)PlayMusic(std::move(cues));
        return;
    }
    std::vector<PreparedCue> prepared;
    for (const MusicCue& cue : cues)
        if (auto ready = PrepareCue(cue)) prepared.push_back(std::move(*ready));
    if (prepared.empty()) return;
    {
        MixerLock lock(m_mixer);
        for (auto& cue : prepared) m_musicQueue.push_back(std::move(cue));
        m_bgmArmed[static_cast<std::size_t>(m_bgmActive)] = true;
    }
    // A looping track ends its pass (at its loop end) and hands over.
    (void)MIX_SetTrackLoops(track, 0);
    m_bgmLoop = false;
    if (PlaybackRecord* record = Find(m_musicHandle)) {
        record->state.phase = PlaybackPhase::Intro;
        record->state.loop = false;
    }
}

void AudioEngine::ClearMusicQueue() {
    if (!m_initialized) return;
    bool loops = false;
    {
        MixerLock lock(m_mixer);
        m_musicQueue.clear();
        loops = m_playingCue.cue.loop && !m_bgmPath.empty();
    }
    MIX_Track* track = m_bgmTracks[static_cast<std::size_t>(m_bgmActive)];
    if (loops && track) (void)MIX_SetTrackLoops(track, -1);
    m_bgmLoop = loops;
    if (PlaybackRecord* record = Find(m_musicHandle); record && record->state.phase != PlaybackPhase::Single)
        record->state.phase = PlaybackPhase::Loop;
}

bool AudioEngine::NextMusic(const int fadeMs) {
    if (!m_initialized) return false;
    std::vector<MusicCue> cues;
    {
        MixerLock lock(m_mixer);
        for (const PreparedCue& cue : m_musicQueue) cues.push_back(cue.cue);
    }
    if (cues.empty()) return false;
    PlaybackRecord* record = Find(m_musicHandle);
    const float gain = m_bgmCueGain[static_cast<std::size_t>(m_bgmActive)];
    if (!StartMusicCues(cues, std::max(0, fadeMs), gain, 0)) return false;
    if (record) {
        // The same playback goes on, perhaps on the other music track.
        m_trackPlaybacks.erase(record->track);
        record->track = m_bgmTracks[static_cast<std::size_t>(m_bgmActive)];
        m_trackPlaybacks[record->track] = m_musicHandle;
        record->state.path = m_bgmPath;
        record->state.loop = m_bgmLoop;
        if (record->state.phase != PlaybackPhase::Single)
            record->state.phase = cues.size() == 1 ? PlaybackPhase::Loop : PlaybackPhase::Intro;
    }
    return true;
}

AudioEngine::MusicView AudioEngine::Music() const {
    MusicView view;
    if (!m_initialized) return view;
    LoopFrames frames;
    MIX_Audio* audio = nullptr;
    {
        MixerLock lock(m_mixer);
        view.cue = m_playingCue.cue;
        frames = m_playingCue.frames;
        audio = m_playingCue.audio;
        for (const PreparedCue& cue : m_musicQueue) view.queue.push_back(cue.cue);
    }
    MIX_Track* track = m_bgmTracks[static_cast<std::size_t>(m_bgmActive)];
    view.paused = track && MIX_TrackPaused(track);
    view.playing = !view.cue.path.empty() && !m_bgmPath.empty() && track && (view.paused || MIX_TrackPlaying(track));
    if (!view.playing) return MusicView{};
    view.frame = std::max<Sint64>(0, MIX_GetTrackPlaybackPosition(track));
    view.loopStartFrame = frames.start;
    view.loopEndFrame = frames.end;
    if (const PlaybackRecord* record = Find(m_musicHandle)) view.phase = record->state.phase;
    SDL_AudioSpec spec{};
    if (audio && MIX_GetAudioFormat(audio, &spec)) view.sampleRate = spec.freq;
    return view;
}

}  // namespace px::audio
