#pragma once

#include "Engine/Core/Variant.h"

#include <cstdint>
#include <memory>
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
    // Stage: [arrange on|off]; Audio: [bgm.queue], [bgm.next], [bgm.pause]...
    Arrange, BgmControl,
    // Stage: [direction] (automatic direction)
    Direction,
    // Stage dressing: [particles], [letterbox], [curtain], [mask], [caption]
    Particles, Letterbox, Curtain, Mask, Caption,
    // UI: [notice] (a short HUD notice)
    Notice,
    // Stage: [camera push-in] and the other named camera moves; [depth]
    CameraMove, Depth,
    Count,
};

// A command's typed arguments, as a VariantObject. Most commands have none,
// and an empty std::map still allocates (MSVC's sentinel node), so the map
// is made on the first write: a 100k-line story's program holds over 100k
// commands.
class TypedArguments {
public:
    using iterator = VariantObject::iterator;
    using const_iterator = VariantObject::const_iterator;

    TypedArguments() = default;
    TypedArguments(VariantObject values) {  // NOLINT: converts like the map it replaces
        if (!values.empty()) m_values = std::make_unique<VariantObject>(std::move(values));
    }
    TypedArguments(const TypedArguments& other)
        : m_values(other.m_values ? std::make_unique<VariantObject>(*other.m_values) : nullptr) {}
    TypedArguments(TypedArguments&&) noexcept = default;
    TypedArguments& operator=(const TypedArguments& other) {
        if (this != &other)
            m_values = other.m_values ? std::make_unique<VariantObject>(*other.m_values) : nullptr;
        return *this;
    }
    TypedArguments& operator=(TypedArguments&&) noexcept = default;
    TypedArguments& operator=(VariantObject values) {
        m_values = values.empty() ? nullptr : std::make_unique<VariantObject>(std::move(values));
        return *this;
    }

    [[nodiscard]] bool empty() const { return !m_values || m_values->empty(); }
    [[nodiscard]] std::size_t size() const { return m_values ? m_values->size() : 0; }
    [[nodiscard]] const_iterator begin() const { return Read().begin(); }
    [[nodiscard]] const_iterator end() const { return Read().end(); }
    [[nodiscard]] iterator begin() { return m_values ? m_values->begin() : EmptyValues().begin(); }
    [[nodiscard]] iterator end() { return m_values ? m_values->end() : EmptyValues().end(); }
    [[nodiscard]] const_iterator find(const std::string& key) const { return Read().find(key); }
    [[nodiscard]] iterator find(const std::string& key) {
        return m_values ? m_values->find(key) : EmptyValues().end();
    }
    Variant& operator[](const std::string& key) { return Write()[key]; }
    Variant& operator[](std::string&& key) { return Write()[std::move(key)]; }
    template <typename... Values>
    auto emplace(Values&&... values) { return Write().emplace(std::forward<Values>(values)...); }
    void clear() { m_values.reset(); }
    // A copy as a plain object (for a Variant).
    [[nodiscard]] VariantObject Object() const { return m_values ? *m_values : VariantObject{}; }

private:
    // Never written: begin() == end() for a command without typed arguments.
    static VariantObject& EmptyValues() {
        static VariantObject empty;
        return empty;
    }
    [[nodiscard]] const VariantObject& Read() const { return m_values ? *m_values : EmptyValues(); }
    VariantObject& Write() {
        if (!m_values) m_values = std::make_unique<VariantObject>();
        return *m_values;
    }

    std::unique_ptr<VariantObject> m_values;
};

struct Command {
    std::string type;
    std::vector<Arg> args;
    TypedArguments typedArgs;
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
