#pragma once

#include "Engine/Core/Result.h"

#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace px::text {

// Text tags that move or fade each glyph of their run (`[wave]...[/wave]`):
// the built-in [wave] and [shake], and the ones extensions declare in their
// manifest (`textTags`). Both are the same thing, a definition of numeric
// expressions, so a built-in tag takes no path an extension's tag cannot.
//
// An expression sees `i` (the glyph's index in the run, from 0), `n` (the
// run's glyph count), `t` (seconds since the text appeared), `pi` and the
// tag's parameters by name, and calls sin, cos, tan, abs, min, max, floor,
// ceil, round, fract, sqrt, pow, clamp(x, low, high), mix(a, b, f) and
// noise(x) (a smooth deterministic value in -1..1). Operators: + - * / %
// and parentheses. The result is presentation only: never saved, the same
// on every Player.
struct GlyphEffectParameter {
    std::string name;
    double defaultValue = 0.0;
    std::optional<double> minimum;
    std::optional<double> maximum;
};

struct GlyphEffectDefinition {
    std::string name;
    // The extension id that declared it; empty for the engine's own.
    std::string source;
    std::vector<GlyphEffectParameter> parameters;
    // Logical pixels added to the glyph's position, and its opacity (0..1,
    // multiplied with the text's). Empty: 0, 0 and 1.
    std::string x;
    std::string y;
    std::string alpha;
};

// One glyph's offset and opacity for a frame.
struct GlyphState {
    float x = 0.0f;
    float y = 0.0f;
    float alpha = 1.0f;
};

// Arguments written on a tag (`[wave amp=6 speed=2]`), by name.
using GlyphEffectArguments = std::vector<std::pair<std::string, double>>;

class GlyphEffectRegistry {
public:
    GlyphEffectRegistry();
    ~GlyphEffectRegistry();
    GlyphEffectRegistry(const GlyphEffectRegistry&) = delete;
    GlyphEffectRegistry& operator=(const GlyphEffectRegistry&) = delete;

    // The registry markup is read against: the built-in tags, and those of
    // the extensions loaded in this process.
    [[nodiscard]] static GlyphEffectRegistry& Global();

    // Checks and compiles a definition: a tag name (lower case letters,
    // digits and '-', starting with a letter) that is not a Story text tag,
    // parameters with distinct names, expressions that parse and use only
    // known names. A name already declared by another source is refused.
    Status Register(GlyphEffectDefinition definition);
    // Replaces every tag `source` declared (an extension loaded again).
    Status ReplaceSource(std::string_view source, std::vector<GlyphEffectDefinition> definitions);
    void RemoveSource(std::string_view source);

    [[nodiscard]] bool Has(std::string_view name) const;
    [[nodiscard]] std::vector<GlyphEffectDefinition> Definitions() const;
    // The state of glyph `index` of `count` at `seconds`; none for an
    // unknown tag. An argument the tag does not declare is ignored; a value
    // outside a parameter's range is clamped to it.
    [[nodiscard]] std::optional<GlyphState> Evaluate(std::string_view name,
                                                     const GlyphEffectArguments& arguments,
                                                     int index, int count, double seconds) const;

    // Reduced motion (the player's accessibility setting): tags draw the
    // text plain, unmoved and fully opaque.
    void SetReducedMotion(bool reduced);
    [[nodiscard]] bool ReducedMotion() const;

    // Seconds of the presentation clock the tags animate by. Tests fix it.
    [[nodiscard]] double Now() const;
    void SetFixedClock(std::optional<double> seconds);

    // The engine's own tags, as definitions in the same form.
    [[nodiscard]] static std::vector<GlyphEffectDefinition> BuiltinDefinitions();

private:
    struct Compiled;
    mutable std::shared_mutex m_mutex;
    std::unordered_map<std::string, std::shared_ptr<const Compiled>> m_effects;
    bool m_reducedMotion = false;
    std::optional<double> m_fixedClock;
};

// Checks one expression against the names a definition offers (`i`, `n`,
// `t`, `pi` and `parameters`); the error message, or none.
[[nodiscard]] std::optional<std::string> CheckGlyphExpression(
    std::string_view expression, const std::vector<std::string>& parameters);

// Reads the arguments of a tag body after its name: `amp=6 speed=2`.
// None when a word is not name=number.
[[nodiscard]] std::optional<GlyphEffectArguments> ParseGlyphEffectArguments(std::string_view text);

}  // namespace px::text
