#pragma once

#include "Engine/Core/Variant.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace px::vn {

struct Arg {
    std::string key;
    std::string value;
};

// Engine built-in commands. CommandRegistry owns the id <-> opcode table and
// each built-in's metadata; Program loading resolves a command's type to its
// opcode once, so execution switches on this instead of comparing strings.
// None is every command that is not an engine built-in (extensions, Actions).
enum class CommandOpcode : std::uint8_t {
    None,
    // Dialogue
    Say, Text, Name, Speaker, Speed, Nvl, Adv, Er, NvlClear,
    // Flow
    Chapter, Choice, Label, Jump, Call, Return, Wait, Credits,
    // Logic
    Branch, Var,
    // Stage
    Bg, Layer, LayerClear, Char, CharFace, CharClear, CharClearAll, CharMove, Move,
    ActorAction, Cg, ScreenTransition, StageMotion, StageMotionStop,
    // Animation
    Anim, Tween, Camera, Shake, Quake, Animation, ScreenEffect,
    // Audio
    Bgm, Ambience, Se, Voice, StopBgm, StopAmbience, StopSe, StopVoice,
    // Video
    Video, Movie,
    // UI
    Route, AutoMode, SkipControl, TextInput, HudVisibility,
    // Progression
    Unlock,
    Count,
};

struct Command {
    std::string type;
    std::vector<Arg> args;
    VariantObject typedArgs;
    int line = 0;
    std::string sourceId;
    std::string operationId;
    // Resolved from `type` when a Program is compiled or linked; None for a
    // command built by hand that has not been through either.
    CommandOpcode opcode = CommandOpcode::None;

    [[nodiscard]] const std::string* Find(std::string_view key) const {
        for (const auto& argument : args) if (argument.key == key) return &argument.value;
        return nullptr;
    }
    [[nodiscard]] std::string Get(std::string_view key, std::string fallback = {}) const {
        const auto* value = Find(key); return value ? *value : std::move(fallback);
    }
    [[nodiscard]] bool Has(std::string_view key) const {
        return Find(key) != nullptr || FindTyped(key) != nullptr;
    }
    [[nodiscard]] const Variant* FindTyped(std::string_view key) const {
        const auto found = typedArgs.find(std::string(key));
        return found == typedArgs.end() ? nullptr : &found->second;
    }
};

}  // namespace px::vn
