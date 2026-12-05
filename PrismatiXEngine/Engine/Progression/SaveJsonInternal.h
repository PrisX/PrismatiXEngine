// The parts of a save file's JSON that SaveSystem.cpp and SaveStageJson.cpp
// share; not part of the progression interface.
#pragma once

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Progression/Persist.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VM.h"

#include <cstddef>

namespace px::progress::save_json {

// The most items a save may hold in any one collection.
inline constexpr std::size_t kMaxSaveCollectionItems = 1'000'000;

// The stage (actors, layers, nodes, particle emitters, tweens) as the save's
// "stage" object, and back. StageFromJson throws std::invalid_argument or a
// JSON exception on a malformed object.
Json StageToJson(const vn::Stage::RuntimeState& state);
vn::Stage::RuntimeState StageFromJson(const Json& json);

// The music, voice, ambience, music queue and sound effect channels as the
// save's "audio" object, and back (AudioFromJson throws like StageFromJson).
Json AudioToJson(const audio::AudioEngine::RuntimeState& state);
audio::AudioEngine::RuntimeState AudioFromJson(const Json& json);

// Where a save inside an option's lines goes on (vm.optionBody), and back;
// OptionBodyFromJson throws std::invalid_argument on a malformed object.
Json OptionBodyToJson(const vn::OptionBodyResume& body);
vn::OptionBodyResume OptionBodyFromJson(const Json& json);

}  // namespace px::progress::save_json
