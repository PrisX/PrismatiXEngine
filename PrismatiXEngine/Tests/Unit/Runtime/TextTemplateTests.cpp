// Text templates and number formats on screens (Engine/UI/TextTemplate.h).
#include "Engine/UI/TextTemplate.h"
#include "Tests/TestSupport/TestHarness.h"

#include <map>
#include <string>

int main() {
    px::test::Suite suite("TextTemplate");

    suite.Run("numbers use the separators of the player's language", [&] {
        const px::ui::NumberFormat grouped{.decimals = 2, .grouping = true};
        suite.Expect(px::ui::FormatNumber(1234567.891, grouped, "en-US") == "1,234,567.89", "English", "");
        suite.Expect(px::ui::FormatNumber(1234567.891, grouped, "de") == "1.234.567,89", "German", "");
        suite.Expect(px::ui::FormatNumber(1234567.891, grouped, "fr-FR") == "1\u202F234\u202F567,89", "French", "");
        suite.Expect(px::ui::FormatNumber(1234567.891, grouped, "ja-JP") == "1,234,567.89", "Japanese", "");
        suite.Expect(px::ui::FormatNumber(3.5, {}, "en") == "3.5" && px::ui::FormatNumber(3.0, {}, "en") == "3",
                     "without decimals, as many as the number needs", "");
        suite.Expect(px::ui::FormatNumber(-0.001, {.decimals = 0}, "en") == "0", "no minus zero", "");
        suite.Expect(px::ui::FormatNumber(-1500, {.grouping = true, .suffix = " G"}, "en") == "-1,500 G",
                     "a sign and a unit", "");
        suite.Expect(px::ui::FormatNumber(0.756, {.decimals = 0, .scale = 100, .suffix = "%"}, "en") == "76%",
                     "a share as a percent", "");
    });

    suite.Run("a template fills in variables and paths, and keeps what it cannot", [&] {
        const std::map<std::string, px::Variant> data{
            {"vars.日期.text", px::Variant(std::string("4/1"))}, {"vars.gold", px::Variant(12345.0)},
            {"vars.hp.percent", px::Variant(0.5)}, {"item.name", px::Variant(std::string("薬草"))}};
        const px::ui::TemplateValue read = [&data](const std::string_view path) -> std::optional<px::Variant> {
            const auto found = data.find(std::string(path));
            return found == data.end() ? std::nullopt : std::optional<px::Variant>(found->second.Clone());
        };
        const auto render = [&](const std::string& text) {
            return px::ui::RenderTextTemplate(px::ui::ParseTextTemplate(text), read, "en");
        };
        suite.Expect(render("日期：{日期}") == "日期：4/1", "a Story variable as a line shows it", render("日期：{日期}"));
        suite.Expect(render("{gold:,} G") == "12,345 G", "a variable's number, formatted", render("{gold:,} G"));
        suite.Expect(render("{vars.hp.percent:.0%}") == "50%", "a path with a percent", "");
        suite.Expect(render("{item.name}×2") == "薬草×2", "an item field", "");
        suite.Expect(render("{nobody} {{x}} {w=300} {gold:zz}") == "{nobody} {x} {w=300} {gold:zz}",
                     "unknown names, escaped braces and non-placeholders stay as written",
                     render("{nobody} {{x}} {w=300} {gold:zz}"));
        const auto paths = px::ui::TemplatePaths(px::ui::ParseTextTemplate("{a} {b:,} {c.d} {a}"));
        suite.Expect(paths == std::vector<std::string>{"vars.a.text", "vars.b", "c.d"}, "the paths it reads, once", "");
    });
    return suite.Finish();
}
