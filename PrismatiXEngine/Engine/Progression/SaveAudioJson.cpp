// The save's "audio" object: the music, voice and ambience tracks, the music's
// loop points and queue, the ambience's loop points and looping sound effect
// channels.
#include "Engine/Progression/SaveJsonInternal.h"

#include <stdexcept>

namespace px::progress::save_json {

namespace {

Json AudioTrackToJson(const audio::AudioEngine::TrackState& state) {
    Json json = {{"path", state.path}, {"loop", state.loop}, {"playing", state.playing},
                 {"playbackFrame", state.playbackFrame}, {"paused", state.paused},
                 {"handle", state.handle}};
    // Older saves never carry a cue level; leave the common case unchanged.
    if (state.gain != 1.0f) json["gain"] = state.gain;
    return json;
}

audio::AudioEngine::TrackState AudioTrackFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("audio track must be an object");
    return {.path = json.at("path").get<std::string>(),
            .loop = json.at("loop").get<bool>(),
            .playing = json.at("playing").get<bool>(),
            .playbackFrame = json.at("playbackFrame").get<std::int64_t>(),
            .paused = json.value("paused", false),
            .handle = json.value("handle", std::uint64_t{0}),
            .gain = json.value("gain", 1.0f)};
}

// Loop points as authored; a cue without any writes none.
void LoopPointsToJson(const audio::AudioEngine::MusicCue& cue, Json& json) {
    if (!cue.loopStart.empty()) json["loopStart"] = cue.loopStart;
    if (!cue.loopEnd.empty()) json["loopEnd"] = cue.loopEnd;
}

void LoopPointsFromJson(const Json& json, audio::AudioEngine::MusicCue& cue) {
    cue.loopStart = json.value("loopStart", std::string{});
    cue.loopEnd = json.value("loopEnd", std::string{});
}

}  // namespace

Json AudioToJson(const audio::AudioEngine::RuntimeState& state) {
    // "pendingMusicLoop" is retired (musicQueue holds what follows the music)
    // and always empty; this format revision writes it, and readers ignore it.
    Json json = {{"music", AudioTrackToJson(state.music)}, {"voice", AudioTrackToJson(state.voice)},
            {"ambience", AudioTrackToJson(state.ambience)}, {"pendingMusicLoop", ""},
            {"mainVolume", state.mainVolume},
            {"musicVolume", state.musicVolume}, {"voiceVolume", state.voiceVolume},
            {"sfxVolume", state.sfxVolume}, {"ambienceVolume", state.ambienceVolume}};
    LoopPointsToJson(state.musicCue, json["music"]);
    LoopPointsToJson(state.ambienceCue, json["ambience"]);
    // The tracks waiting after the music: each plays once, the last loops.
    if (!state.musicQueue.empty()) {
        Json queue = Json::array();
        for (const auto& cue : state.musicQueue) {
            Json entry = {{"path", cue.path}, {"loop", cue.loop}};
            LoopPointsToJson(cue, entry);
            queue.push_back(std::move(entry));
        }
        json["musicQueue"] = std::move(queue);
    }
    // Looping sound effect channels; absent in saves without any.
    if (!state.seChannels.empty()) {
        Json channels = Json::array();
        for (const auto& channel : state.seChannels)
            channels.push_back({{"channel", channel.channel},
                                {"track", AudioTrackToJson(channel.track)}});
        json["seChannels"] = std::move(channels);
    }
    return json;
}

audio::AudioEngine::RuntimeState AudioFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("audio must be an object");
    audio::AudioEngine::RuntimeState state;
    state.music = AudioTrackFromJson(json.at("music"));
    state.voice = AudioTrackFromJson(json.at("voice"));
    state.ambience = AudioTrackFromJson(json.at("ambience"));
    LoopPointsFromJson(json.at("music"), state.musicCue);
    state.musicCue.path = state.music.path;
    state.musicCue.loop = state.music.loop;
    LoopPointsFromJson(json.at("ambience"), state.ambienceCue);
    state.ambienceCue.path = state.ambience.path;
    state.ambienceCue.loop = state.ambience.loop;
    state.mainVolume = json.at("mainVolume").get<int>();
    state.musicVolume = json.at("musicVolume").get<int>();
    state.voiceVolume = json.at("voiceVolume").get<int>();
    state.sfxVolume = json.at("sfxVolume").get<int>();
    state.ambienceVolume = json.at("ambienceVolume").get<int>();
    if (const auto queue = json.find("musicQueue"); queue != json.end()) {
        if (!queue->is_array() || queue->size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("musicQueue must be a bounded array");
        for (const auto& entry : *queue) {
            if (!entry.is_object()) throw std::invalid_argument("musicQueue entry must be an object");
            audio::AudioEngine::MusicCue cue{.path = entry.at("path").get<std::string>(),
                                             .loop = entry.value("loop", true)};
            LoopPointsFromJson(entry, cue);
            state.musicQueue.push_back(std::move(cue));
        }
    }
    if (const auto channels = json.find("seChannels"); channels != json.end()) {
        if (!channels->is_array()) throw std::invalid_argument("seChannels must be an array");
        for (const auto& channel : *channels) {
            if (!channel.is_object()) throw std::invalid_argument("seChannels entry must be an object");
            state.seChannels.push_back({channel.at("channel").get<int>(),
                                        AudioTrackFromJson(channel.at("track"))});
        }
    }
    return state;
}

}  // namespace px::progress::save_json
