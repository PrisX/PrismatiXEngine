// Text tags that move or fade glyphs (Engine/Text/GlyphEffects.h): the
// built-in [wave] and [shake] are definitions in the same form an
// extension's textTags are, markup reads them as styled runs, and an
// extension's own tag behaves the same way.
#include "Engine/Text/GlyphEffects.h"
#include "Engine/Text/Typography.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

using px::text::GlyphEffectDefinition;
using px::text::GlyphEffectRegistry;

bool Near(const float left, const double right) { return std::abs(left - right) < 1e-4; }

}  // namespace

int main() {
    px::test::Suite suite("GlyphEffects");

    suite.Run("the engine's own tags are definitions an extension could write", [&] {
        GlyphEffectRegistry registry;
        for (const auto& definition : GlyphEffectRegistry::BuiltinDefinitions())
            suite.Expect(definition.source.empty() && registry.Has(definition.name),
                         "a built-in tag registers through Register");
        // The same definition under an extension's id is accepted by a fresh
        // registry: no field is only open to the engine.
        GlyphEffectRegistry other;
        auto wave = GlyphEffectRegistry::BuiltinDefinitions().front();
        wave.name = "wave2";
        suite.Expect(static_cast<bool>(other.ReplaceSource("fx", {wave})) && other.Has("wave2"),
                     "an extension may declare a tag written exactly like [wave]");
        const auto still = registry.Evaluate("wave", {}, 0, 3, 0.0);
        const auto later = registry.Evaluate("wave", {{"amp", 10.0}}, 0, 3, 0.25);
        suite.Expect(still && Near(still->y, 0.0) && Near(still->x, 0.0) && Near(still->alpha, 1.0),
                     "[wave] starts at rest");
        suite.Expect(later && Near(later->y, -10.0), "[wave amp=10] peaks a quarter cycle in");
        const auto clamped = registry.Evaluate("wave", {{"amp", 1000.0}}, 0, 3, 0.25);
        suite.Expect(clamped && Near(clamped->y, -64.0), "an argument outside the range is clamped");
        const auto shaken = registry.Evaluate("shake", {}, 2, 5, 1.3);
        suite.Expect(shaken && std::abs(shaken->x) <= 2.0f && std::abs(shaken->y) <= 2.0f &&
                         shaken->x == registry.Evaluate("shake", {}, 2, 5, 1.3)->x,
                     "[shake] stays within amp and is the same for the same glyph and time");
        registry.SetReducedMotion(true);
        const auto reduced = registry.Evaluate("wave", {}, 0, 3, 0.25);
        suite.Expect(reduced && Near(reduced->y, 0.0), "reduced motion stands the glyphs still");
        suite.Expect(!registry.Evaluate("nope", {}, 0, 1, 0.0), "an unknown tag has no state");
    });

    suite.Run("an extension's tag is checked like a Story expression", [&] {
        GlyphEffectRegistry registry;
        GlyphEffectDefinition fade{.name = "fade-in", .source = "fx",
                                   .parameters = {{.name = "rate", .defaultValue = 2.0}},
                                   .x = {}, .y = {}, .alpha = "clamp(t * rate - i * 0.1, 0, 1)"};
        suite.Require(static_cast<bool>(registry.ReplaceSource("fx", {fade})), "fade-in registers");
        const auto first = registry.Evaluate("fade-in", {}, 0, 4, 0.25);
        const auto second = registry.Evaluate("fade-in", {{"rate", 4.0}}, 3, 4, 0.25);
        suite.Expect(first && Near(first->alpha, 0.5) && second && Near(second->alpha, 0.7),
                     "alpha follows the expression and the written argument");
        const auto refused = [&](GlyphEffectDefinition definition) {
            return !registry.Register(std::move(definition));
        };
        suite.Expect(refused({.name = "b", .source = "fx"}), "a Story tag name is refused");
        suite.Expect(refused({.name = "Bad Name", .source = "fx"}), "an invalid name is refused");
        suite.Expect(refused({.name = "wave", .source = "fx"}), "another source's name is refused");
        suite.Expect(refused({.name = "q", .source = "fx", .parameters = {}, .x = "q * 2"}),
                     "an unknown name in an expression is refused");
        suite.Expect(refused({.name = "q", .source = "fx", .parameters = {}, .x = "sin(1, 2)"}),
                     "a function with the wrong arguments is refused");
        suite.Expect(px::text::CheckGlyphExpression("-amp * sin(2 * pi * t)", {"amp"}) == std::nullopt &&
                         px::text::CheckGlyphExpression("amp +", {"amp"}).has_value(),
                     "CheckGlyphExpression reports what does not parse");
        registry.RemoveSource("fx");
        suite.Expect(!registry.Has("fade-in") && registry.Has("wave"),
                     "removing an extension removes only its tags");
    });

    suite.Run("markup reads a text tag as a styled run with its arguments", [&] {
        const auto rich = px::text::ParseRubyMarkup("A [wave amp=6]bc[/wave] d [nope]e[/nope]");
        suite.Expect(rich.plain == "A bc d e", "the tags are not shown", rich.plain);
        suite.Require(rich.runs.size() == 3, "plain, wave and plain runs");
        const auto& wave = rich.runs[1];
        suite.Expect(wave.byteStart == 2 && wave.byteLength == 2 && wave.style.effect == "wave" &&
                         wave.style.effectArguments ==
                             px::text::GlyphEffectArguments{{"amp", 6.0}},
                     "[wave amp=6] covers its text with its argument");
        suite.Expect(rich.runs[2].style.effect.empty(), "an unknown tag is hidden, not a run");
        suite.Expect(px::text::StyleTagLength("[shake]") == 7 && px::text::StyleTagLength("[/shake]") == 8 &&
                         px::text::StyleTagLength("[shake=2]") == 0,
                     "text tags count as style tags; a valued form is not one");
    });

    return suite.Finish();
}
