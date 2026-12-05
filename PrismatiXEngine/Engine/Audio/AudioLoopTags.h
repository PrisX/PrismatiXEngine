// Loop points a music file carries, read by the engine itself so that every
// decoder plays files through and only music and ambience loop, where the
// Story says, sample-accurately. Internal to Engine/Audio.
#pragma once

#include "Engine/IO/VFS.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

struct MIX_Mixer;
struct MIX_Audio;

namespace px::audio {

// Loads audio from memory with the decoders' own looping turned off.
MIX_Audio* LoadAudioIgnoringLoops(MIX_Mixer* mixer, const io::Bytes& bytes, bool predecode);

// A WAV file's first forward loop of its smpl chunk, as [start, end) sample
// frames (the chunk's end is inclusive); nothing for other files.
[[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> WavSampleLoop(
    std::span<const std::uint8_t> bytes);

// A LOOPSTART/LOOPEND/LOOPLENGTH comment value: a whole number of samples, or
// a time HH:MM:SS.sss (any leading part may be left out) at `sampleRate`.
[[nodiscard]] std::optional<std::int64_t> ParseLoopTag(std::string_view value, int sampleRate);

// An authored loop point: "12.5s", "800ms" or a whole number of samples.
struct AuthoredLoopPoint {
    bool milliseconds = false;
    double value = 0.0;
};
[[nodiscard]] std::optional<AuthoredLoopPoint> ParseAuthoredLoopPoint(std::string_view text);

}  // namespace px::audio
