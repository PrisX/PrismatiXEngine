// Story variables as screen data (Engine/UI/StoryVariableData.h): every
// declared variable is bindable by path on any screen, and
// player.variableNotices shows a notice when the Story changes one.
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace {

px::vn::CatalogVariable Declared(std::string name, px::Variant value) {
    px::vn::CatalogVariable variable;
    variable.name = std::move(name);
    variable.typedDefault = std::move(value);
    return variable;
}

std::string Text(px::ui::GalgameUI& ui, const std::string& path) {
    const auto value = ui.ReadUiData(path);
    const auto* text = value ? value.Value().TryGet<std::string>() : nullptr;
    return text ? *text : std::string("<missing>");
}

}  // namespace

int main() {
    px::test::Suite suite("StoryVariableData");
    const std::vector<px::vn::CatalogVariable> variables{
        Declared("gold", px::Variant(std::int64_t{0})), Declared("hero", px::Variant(std::string("Aoi"))),
        Declared("met", px::Variant(false)), Declared("trust", px::Variant(0.5)),
        Declared("bag", px::Variant(px::VariantArray{px::Variant(std::string("key"))}))};

    suite.Run("every variable is a path a screen binds, in the shape its control takes", [&] {
        px::ui::GalgameUI ui;
        px::ui::StoryVariableData data;
        px::vn::VariableStore store;
        data.Publish(ui, variables, nullptr, "en", true, true);
        const auto gold = ui.ReadUiData("vars.gold");
        suite.Expect(gold && gold.Value().Type() == px::VariantType::Number,
                     "a whole number is a Number (a ProgressBar's value)", "");
        suite.Expect(Text(ui, "vars.gold.text") == "0" && Text(ui, "vars.hero") == "Aoi" &&
                         Text(ui, "vars.hero.text") == "Aoi",
                     "numbers and text have a text form for a label", Text(ui, "vars.gold.text"));
        const auto met = ui.ReadUiData("vars.met");
        suite.Expect(met && met.Value().TryGet<bool>() && !*met.Value().TryGet<bool>(),
                     "a flag is a Bool (visibleWhen)", "");
        const auto items = ui.ReadUiData("vars.bag.items");
        const auto count = ui.ReadUiData("vars.bag.count");
        const auto empty = ui.ReadUiData("vars.bag.empty");
        const auto heroEmpty = ui.ReadUiData("vars.hero.empty");
        suite.Expect(empty && empty.Value().TryGet<bool>() && !*empty.Value().TryGet<bool>() && heroEmpty &&
                         heroEmpty.Value().TryGet<bool>() && !*heroEmpty.Value().TryGet<bool>(),
                     "a list and a text say whether they are empty", "");
        suite.Expect(items && items.Value().AsArray() && items.Value().AsArray()->size() == 1 && count &&
                         count.Value().TryGet<std::int64_t>() && *count.Value().TryGet<std::int64_t>() == 1,
                     "a list is items (key, text, value) and a count", "");
        store.SetValue("gold", px::Variant(std::int64_t{12}));
        store.SetValue("bag", px::Variant(px::VariantArray{px::Variant(std::string("key")),
                                                           px::Variant(std::string("map"))}));
        data.Publish(ui, variables, &store, "en", false, false);
        suite.Expect(Text(ui, "vars.gold.text") == "12" && Text(ui, "vars.bag.text") == "key, map",
                     "a change reaches the screen", Text(ui, "vars.bag.text"));
    });

    suite.Run("player.variableNotices shows a notice for a change the Story made", [&] {
        px::ui::GalgameUI ui;
        px::ui::StoryVariableData data;
        px::vn::VariableStore store;
        std::string error;
        suite.Require(data.ConfigureNotices(nlohmann::json::parse(R"j({"player.variableNotices": {
            "gold": {"text": {"en": "Gold {change} ({value})", "ja": "ゴールド{change}"}, "when": "increase"},
            "met": "You met {hero}"}})j"), error),
                      "the setting reads", error);
        data.Publish(ui, variables, &store, "en", true, true);
        store.SetValue("gold", px::Variant(std::int64_t{5}));
        data.Publish(ui, variables, &store, "en-US", false, false);
        suite.Expect(Text(ui, "notice.text") == "Gold +5 (5)", "an increase shows its text, filled in",
                     Text(ui, "notice.text"));
        store.SetValue("gold", px::Variant(std::int64_t{2}));
        data.Publish(ui, variables, &store, "en", false, false);
        suite.Expect(Text(ui, "notice.text") == "Gold +5 (5)", "a decrease does not, when only increases are asked", "");
        store.SetValue("gold", px::Variant(std::int64_t{9}));
        data.Publish(ui, variables, &store, "ja-JP", false, false);
        suite.Expect(Text(ui, "notice.text") == "ゴールド+7", "the text in the player's language", Text(ui, "notice.text"));
        store.SetValue("met", px::Variant(true));
        data.Publish(ui, variables, &store, "ja", false, true);
        suite.Expect(Text(ui, "notice.text") == "ゴールド+7", "a load or rollback (quiet) shows none", "");
        store.SetValue("hero", px::Variant(std::string("Aoi")));
        store.SetValue("met", px::Variant(false));
        data.Publish(ui, variables, &store, "en", false, false);
        suite.Expect(Text(ui, "notice.text") == "You met Aoi", "a plain text shows on any change, {name} filled in",
                     Text(ui, "notice.text"));
        suite.Expect(!data.ConfigureNotices(nlohmann::json::parse(R"({"player.variableNotices": {"gold": 3}})"), error),
                     "a notice without text is refused", "");
    });
    return suite.Finish();
}
