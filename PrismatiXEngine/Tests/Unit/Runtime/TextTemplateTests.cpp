// Text templates and number formats on screens (Engine/UI/TextTemplate.h).
#include "Engine/UI/TextTemplate.h"
#include "Engine/SDK/UiJson.h"
#include "Engine/Core/Uuid.h"
#include "Engine/UI/Binding.h"
#include "Engine/UI/UIContext.h"
#include "Engine/UI/UiApplication.h"
#include "Engine/UI/Widgets.h"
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

    suite.Run("a screen's template binding is live, in the player's language", [&] {
        // A localised template at strings.<key> wins over the written one.
        const auto parsed = px::sdk::ParseUi(R"({"format":"PrismatiXUIScene","schemaRevision":1,
          "id":"11111111-1111-4111-8111-111111111111","revision":1,"name":"Hud","width":640,"height":360,
          "rootId":"22222222-2222-4222-8222-222222222222","theme":[],
          "behaviorGraph":{"nodes":[],"links":[],"groups":[]},"behaviorTriggers":[],"visualStateGroups":[],
          "nodes":[{"id":"22222222-2222-4222-8222-222222222222","parentId":null,"order":0,"kind":"control",
            "runtimeType":"Control","name":"Root","visible":true,"locked":false,"runtimeProperties":{},"bindings":{},
            "layout":{"mode":"free","x":0,"y":0,"width":640,"height":360,"anchorX":0,"anchorY":0,"anchorRight":0,
              "anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"}},
           {"id":"33333333-3333-4333-8333-333333333333","parentId":"22222222-2222-4222-8222-222222222222","order":0,
            "kind":"leaf","runtimeType":"Label","name":"Date","visible":true,"locked":false,"runtimeProperties":{},
            "bindings":{"text":{"template":"日期：{日期} / {gold:,.1} G","path":"strings.hud.date"}},
            "layout":{"mode":"free","x":0,"y":0,"width":300,"height":40,"anchorX":0,"anchorY":0,"anchorRight":0,
              "anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"}}]})");
        suite.Require(parsed.Valid(), "a template binding parses");
        px::ui::ObservableViewModel model;
        (void)model.Define("vars.日期.text", px::Variant(std::string("4/1")), true);
        (void)model.Define("vars.gold", px::Variant(1234567.0), true);
        (void)model.Define("ui.locale", px::Variant(std::string("en")), true);
        (void)model.Define("strings.hud.date", px::Variant(std::string{}), true);  // not translated yet
        px::ui::UIContext context;
        px::ui::UiApplication application(context);
        const auto applied = application.ApplyDocument(parsed.document,
            {.sourcePath = "Content/UI/Hud.pxui", .viewModel = &model});
        suite.Require(static_cast<bool>(applied), "the screen applies",
                      applied ? "" : applied.Diagnostics().front().message);
        const auto labelId = px::Uuid::Parse("33333333-3333-4333-8333-333333333333");
        const auto* label = labelId ? dynamic_cast<px::ui::Label*>(context.Root()->Find(*labelId)) : nullptr;
        const auto shown = [label] { return label ? label->Text() : std::string("(no label)"); };
        suite.Expect(shown() == "日期：4/1 / 1,234,567.0 G", "a template shows its values filled in", shown());
        (void)model.Write("vars.日期.text", px::Variant(std::string("4/2")));
        suite.Expect(shown() == "日期：4/2 / 1,234,567.0 G", "and follows a change", shown());
        (void)model.Write("ui.locale", px::Variant(std::string("de-DE")));
        suite.Expect(shown() == "日期：4/2 / 1.234.567,0 G", "numbers follow the player's language", shown());
        (void)model.Write("strings.hud.date", px::Variant(std::string("Date: {日期}")));
        suite.Expect(shown() == "Date: 4/2", "the localised template replaces the source one", shown());
    });
    return suite.Finish();
}
