#include "Engine/Script/JavaScriptHostInternal.h"

// ctx.audio and ctx.video.

namespace px::script {

// ctx.audio: channels, sound effects, voice, BGM and ambience.
JSValue ScriptHost::Impl::AudioOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::int64_t integer = 0;
    if (!services.audio)
        return JS_ThrowInternalError(context, "AudioEngine is unavailable");
    const auto audioHandle = [](const std::int64_t value) {
        return audio::AudioEngine::AudioHandle{
            static_cast<std::uint64_t>(value)};
    };
    const auto audioStatusName = [](const audio::AudioEngine::PlaybackStatus status) {
        switch (status) {
            case audio::AudioEngine::PlaybackStatus::Playing: return "playing";
            case audio::AudioEngine::PlaybackStatus::Paused: return "paused";
            case audio::AudioEngine::PlaybackStatus::Completed: return "completed";
            case audio::AudioEngine::PlaybackStatus::Stopped: return "stopped";
            case audio::AudioEngine::PlaybackStatus::Failed: return "failed";
            case audio::AudioEngine::PlaybackStatus::Invalid: return "invalid";
        }
        return "invalid";
    };
    if (operation == "audio.voiceLevel")
        // The playing voice line's loudness, 0..1, for lip sync.
        return JS_NewFloat64(context, static_cast<double>(services.audio->VoiceLevel()));
    if (operation == "audio.playBytes") {
        // Sound the extension holds as bytes (made, or read from its own
        // files): a sound effect or a voice line, never saved.
        int kind = -1;
        std::size_t size = 0;
        const std::uint8_t* data = count >= 1 ? TypedArrayBytes(values[0], {JS_TYPED_ARRAY_UINT8}, size, kind) : nullptr;
        if (!data || size == 0)
            return JS_ThrowTypeError(context, "playBytes needs the bytes of a sound file as a Uint8Array");
        if (size > 64u * 1024u * 1024u)
            return JS_ThrowRangeError(context, "playBytes takes at most 64 MiB");
        std::string busName = "sound-effect";
        if (count >= 2 && !JS_IsUndefined(values[1]) && !StringArgument(count, values, 1, busName))
            return JS_ThrowTypeError(context, "playBytes bus must be a string");
        if (busName != "sound-effect" && busName != "se" && busName != "voice")
            return JS_ThrowRangeError(context, "playBytes plays on the sound-effect or voice bus");
        bool loop = false;
        if (count >= 3 && !JS_IsUndefined(values[2]) && !BoolArgument(count, values, 2, loop))
            return JS_ThrowTypeError(context, "playBytes loop must be boolean");
        const std::string name = services.audio->AddMemoryAudio(io::Bytes(data, data + size));
        const auto handle = services.audio->Play(
            {.bus = busName == "voice" ? audio::AudioEngine::Bus::Voice : audio::AudioEngine::Bus::SoundEffect,
             .path = name, .loop = loop});
        return JS_NewInt64(context, static_cast<std::int64_t>(handle.value));
    }
    if (operation == "audio.play") {
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(context,
                                     "PlayAudio requires a path");
        std::string busName = "sound-effect";
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            !StringArgument(count, values, 1, busName))
            return JS_ThrowTypeError(context,
                                     "PlayAudio bus must be a string");
        audio::AudioEngine::Bus bus;
        if (busName == "music") bus = audio::AudioEngine::Bus::Music;
        else if (busName == "sound-effect" || busName == "se")
            bus = audio::AudioEngine::Bus::SoundEffect;
        else if (busName == "voice") bus = audio::AudioEngine::Bus::Voice;
        else if (busName == "ambience")
            bus = audio::AudioEngine::Bus::Ambience;
        else return JS_ThrowRangeError(context, "unknown audio bus");
        bool loop = false;
        std::int64_t fade = 0;
        std::string loopPath;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !BoolArgument(count, values, 2, loop))
            return JS_ThrowTypeError(context,
                                     "PlayAudio loop must be boolean");
        if (count >= 4 && !JS_IsUndefined(values[3]) &&
            (!IntegerArgument(count, values, 3, fade) || fade < 0 ||
             fade > (std::numeric_limits<int>::max)()))
            return JS_ThrowRangeError(
                context, "PlayAudio fade must be non-negative milliseconds");
        if (count >= 5 && !JS_IsUndefined(values[4]) &&
            !StringArgument(count, values, 4, loopPath))
            return JS_ThrowTypeError(context,
                                     "PlayAudio loopPath must be a string");
        const auto handle = services.audio->Play(
            {.bus = bus, .path = first, .loop = loop,
             .fadeMs = static_cast<int>(fade),
             .loopPath = std::move(loopPath)});
        return JS_NewInt64(context,
                           static_cast<std::int64_t>(handle.value));
    }
    if (operation == "audio.pause" || operation == "audio.resume" ||
        operation == "audio.stop" || operation == "audio.seek" ||
        operation == "audio.status" || operation == "audio.state") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(context,
                                     "audio control requires a valid handle");
        const auto handle = audioHandle(integer);
        if (operation == "audio.pause")
            return JS_NewBool(context, services.audio->Pause(handle));
        if (operation == "audio.resume")
            return JS_NewBool(context, services.audio->Resume(handle));
        if (operation == "audio.stop") {
            std::int64_t fade = 0;
            if (count >= 2 && !JS_IsUndefined(values[1]) &&
                (!IntegerArgument(count, values, 1, fade) || fade < 0 ||
                 fade > (std::numeric_limits<int>::max)()))
                return JS_ThrowRangeError(
                    context, "StopAudio fade must be non-negative milliseconds");
            return JS_NewBool(
                context, services.audio->Stop(handle,
                                               static_cast<int>(fade)));
        }
        if (operation == "audio.seek") {
            std::int64_t frame = 0;
            if (!IntegerArgument(count, values, 1, frame) || frame < 0)
                return JS_ThrowRangeError(
                    context, "SeekAudio requires a non-negative frame");
            return JS_NewBool(context,
                              services.audio->Seek(handle, frame));
        }
        if (operation == "audio.status")
            return JS_NewString(
                context,
                audioStatusName(services.audio->Status(handle)));
        const auto state = services.audio->Playback(handle);
        if (!state) return JS_NULL;
        JSValue result = JS_NewObject(context);
        const char* bus = "sound-effect";
        if (state->bus == audio::AudioEngine::Bus::Music) bus = "music";
        else if (state->bus == audio::AudioEngine::Bus::Voice) bus = "voice";
        else if (state->bus == audio::AudioEngine::Bus::Ambience) bus = "ambience";
        const char* phase = "single";
        if (state->phase == audio::AudioEngine::PlaybackPhase::Intro)
            phase = "intro";
        else if (state->phase == audio::AudioEngine::PlaybackPhase::Loop)
            phase = "loop";
        JS_SetPropertyStr(context, result, "id",
                          JS_NewInt64(context, integer));
        JS_SetPropertyStr(context, result, "bus",
                          JS_NewString(context, bus));
        JS_SetPropertyStr(context, result, "status",
                          JS_NewString(context,
                              audioStatusName(state->status)));
        JS_SetPropertyStr(context, result, "phase",
                          JS_NewString(context, phase));
        JS_SetPropertyStr(context, result, "path",
                          JS_NewString(context, state->path.c_str()));
        JS_SetPropertyStr(context, result, "introPath",
                          JS_NewString(context, state->introPath.c_str()));
        JS_SetPropertyStr(context, result, "loopPath",
                          JS_NewString(context, state->loopPath.c_str()));
        JS_SetPropertyStr(context, result, "playbackFrame",
                          JS_NewInt64(context, state->playbackFrame));
        JS_SetPropertyStr(context, result, "loop",
                          JS_NewBool(context, state->loop));
        return result;
    }
    if (operation == "audio.playSE") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "PlaySE requires a path");
        services.audio->PlaySE(first);
        return JS_UNDEFINED;
    }
    if (operation == "audio.playVoice") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context,
                                     "PlayVoice requires a path");
        services.audio->PlayVoice(first);
        return JS_UNDEFINED;
    }
    if (operation == "audio.stopVoice") {
        services.audio->StopVoice();
        return JS_UNDEFINED;
    }
    if (operation == "audio.playBGM" || operation == "audio.playAmbience") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "audio play requires a path");
        bool loop = true;
        std::int64_t fade = 0;
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            !BoolArgument(count, values, 1, loop))
            return JS_ThrowTypeError(context, "audio loop must be boolean");
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !IntegerArgument(count, values, 2, fade))
            return JS_ThrowTypeError(context, "audio fade must be integer milliseconds");
        if (operation == "audio.playBGM")
            services.audio->PlayBGM(first, loop, static_cast<int>(fade));
        else services.audio->PlayAmbience(first, loop, static_cast<int>(fade));
        return JS_UNDEFINED;
    }
    if (operation == "audio.stopBGM" || operation == "audio.stopAmbience") {
        std::int64_t fade = 0;
        if (count >= 1 && !JS_IsUndefined(values[0]) &&
            !IntegerArgument(count, values, 0, fade))
            return JS_ThrowTypeError(context, "audio fade must be integer milliseconds");
        if (operation == "audio.stopBGM") services.audio->StopBGM(static_cast<int>(fade));
        else services.audio->StopAmbience(static_cast<int>(fade));
        return JS_UNDEFINED;
    }
    if (!IntegerArgument(count, values, 0, integer))
        return JS_ThrowTypeError(context, "audio volume requires an integer");
    if (operation == "audio.bgmVolume") services.audio->SetBGMVolume(static_cast<int>(integer));
    else if (operation == "audio.seVolume") services.audio->SetSEVolume(static_cast<int>(integer));
    else if (operation == "audio.voiceVolume") services.audio->SetVoiceVolume(static_cast<int>(integer));
    else if (operation == "audio.ambienceVolume") services.audio->SetAmbienceVolume(static_cast<int>(integer));
    else return JS_ThrowRangeError(context, "unknown audio operation");
    return JS_UNDEFINED;
}

// ctx.video: movie playback.
JSValue ScriptHost::Impl::VideoOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::int64_t integer = 0;
    if (operation == "video.play") {
        if (!services.playVideo ||
            !StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context,
                                     "PlayVideo requires a path");
        double volume = 1.0;
        bool skippable = true;
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            (!NumberArgument(count, values, 1, volume) || volume < 0.0 ||
             volume > 1.0))
            return JS_ThrowRangeError(
                context, "video volume must be between 0 and 1");
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !BoolArgument(count, values, 2, skippable))
            return JS_ThrowTypeError(context,
                                     "video skippable must be boolean");
        const auto handle = services.playVideo(
            first, static_cast<float>(volume), skippable);
        if (handle == 0)
            return JS_ThrowInternalError(context,
                                         "video could not be opened");
        return JS_NewInt64(context,
                           static_cast<std::int64_t>(handle));
    }
    if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
        return JS_ThrowRangeError(context,
                                  "video handle is invalid");
    const auto handle = static_cast<std::uint64_t>(integer);
    if (operation == "video.pause")
        return JS_NewBool(
            context, services.pauseVideo && services.pauseVideo(handle));
    if (operation == "video.resume")
        return JS_NewBool(
            context, services.resumeVideo && services.resumeVideo(handle));
    if (operation == "video.stop")
        return JS_NewBool(context,
                          services.stopVideo && services.stopVideo(handle));
    if (operation == "video.skip")
        return JS_NewBool(context,
                          services.skipVideo && services.skipVideo(handle));
    if (operation == "video.status")
        return JS_NewString(
            context,
            services.videoStatus
                ? services.videoStatus(handle).c_str()
                : "unavailable");
    if (operation == "video.error")
        return JS_NewString(
            context,
            services.videoError ? services.videoError(handle).c_str()
                                : "video service is unavailable");
    return JS_ThrowRangeError(context, "unknown video operation");
}

}  // namespace px::script
