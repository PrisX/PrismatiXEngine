#pragma once

// The project's automatic direction (`player.direction` in the project's
// settings): true or absent for all of it, false for none of it, or an object
// turning parts off ({"camera": false}); a part left out stays on. Every host
// (the Player, the Preview Host, the Web Preview) reads it the same way.

#include "Engine/VN/Runtime/Stage.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace px::vn {

// nullopt, with `error` set, for a value of another shape.
[[nodiscard]] inline std::optional<Stage::DirectionSettings> ReadProjectDirection(
    const nlohmann::json& settings, std::string* error = nullptr) {
    Stage::DirectionSettings direction;
    if (!settings.is_object()) return direction;
    const auto found = settings.find("player.direction");
    if (found == settings.end() || (found->is_boolean() && found->get<bool>())) return direction;
    if (found->is_boolean()) return Stage::DirectionSettings{false, false, false};
    if (!found->is_object()) {
        if (error) *error = "player.direction must be true, false or an object";
        return std::nullopt;
    }
    for (auto item = found->begin(); item != found->end(); ++item) {
        if (!item.value().is_boolean() ||
            (item.key() != "focus" && item.key() != "camera" && item.key() != "motion")) {
            if (error) *error = "player.direction." + item.key() + " is not focus, camera or motion set to true or false";
            return std::nullopt;
        }
        const bool on = item.value().get<bool>();
        if (item.key() == "focus") direction.focus = on;
        else if (item.key() == "camera") direction.camera = on;
        else direction.motion = on;
    }
    return direction;
}

}  // namespace px::vn
