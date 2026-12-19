// Story variables as screen data (Engine/UI/StoryVariableData.h): every
// declared variable is bindable by path on any screen, and
// player.variableNotices shows a notice when the Story changes one; controls
// bound to a variable follow every change, a load and a rollback.
#include "Engine/Platform/Input.h"
#include "Engine/SDK/UiJson.h"
#include "Engine/UI/BuiltinUiPackage.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/UI/Widgets.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <string_view>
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

px::ui::Control* Named(px::ui::Control* root, const std::string_view name) {
    if (!root) return nullptr;
    if (root->Name() == name) return root;
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<px::ui::Control*>(child.get()))
            if (auto* found = Named(control, name)) return found;
    return nullptr;
}

// A screen binding one number and one flag every way a screen can: the
// value, its text, a meter, a formatted number, a template and a condition.
std::string BoundScreen() {
    px::sdk::UiDocument document;
    for (auto& entry : px::ui::CreateBuiltinUiPackage())
        if (entry.route == "title") document = std::move(entry.document);
    const auto root = *std::ranges::find_if(document.nodes, [&](const auto& node) { return node.id == document.rootId; });
    const auto label = *std::ranges::find_if(document.nodes, [](const auto& node) {
        return node.kind == px::sdk::UiNodeKind::Label && node.runtimeType == "Label";
    });
    document.nodes = {root};
    int serial = 0;
    const auto add = [&](std::string name, std::string property, px::sdk::UiPropertyBinding binding) -> px::sdk::UiNode& {
        auto node = label;
        node.id = "51000000-0000-4000-8000-00000000000" + std::to_string(++serial);
        node.parentId = document.rootId;
        node.order = static_cast<std::uint32_t>(serial);
        node.name = std::move(name);
        node.text.clear();
        node.bindings.clear();
        node.bindings.emplace(std::move(property), std::move(binding));
        return document.nodes.emplace_back(std::move(node));
    };
    add("Value", "text", {.path = "vars.學力.text"});
    add("Formatted", "text", {.path = "vars.學力", .format = px::sdk::UiNumberFormat{.decimals = 1, .suffix = " pt"}});
    add("Template", "text", {.templateText = "學力 {學力:.0} ({vars.學力.percent:.0%})"});
    add("Met", "visible", {.path = "vars.met"});
    // Conditions on numbers: against a number, and against another variable.
    add("Passed", "visible", {.path = "vars.學力", .compare = px::sdk::UiCompare{.op = ">=", .value = 5.0, .path = {}}});
    add("Afford", "visible", {.path = "vars.學力", .compare = px::sdk::UiCompare{.op = ">", .value = {}, .path = "vars.price"}});
    auto& meter = add("Meter", "value", {.path = "vars.學力"});
    meter.runtimeType = "ProgressBar";
    meter.kind = px::sdk::UiNodeKind::Control;
    meter.runtimeProperties.clear();
    auto& share = add("Share", "value", {.path = "vars.學力.percent"});
    share.runtimeType = "ProgressBar";
    share.kind = px::sdk::UiNodeKind::Control;
    share.runtimeProperties.clear();
    return px::sdk::WriteUiSceneJson(document).value_or("");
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

    suite.Run("controls bound to a variable follow a change, a load and a rollback", [&] {
        auto study = Declared("學力", px::Variant(std::int64_t{3}));
        study.minimum = 0.0;
        study.maximum = 10.0;
        const std::vector<px::vn::CatalogVariable> declared{study, Declared("met", px::Variant(false)),
                                                            Declared("price", px::Variant(std::int64_t{5}))};
        px::ui::GalgameUI ui;
        px::ui::StoryVariableData data;
        px::vn::VariableStore store;
        data.Publish(ui, declared, &store, "en", true, true);
        const std::string screen = BoundScreen();
        suite.Require(!screen.empty() && ui.RegisterRouteTemplate("bound", screen, "bound.pxui").IsOk() &&
                          ui.ShowRoute("bound").IsOk(),
                      "a screen bound to the variables shows", "");
        px::Input input;
        const auto read = [&] {
            (void)ui.Update(input, 1280, 720);
            const auto text = [&](const char* name) {
                const auto* label = dynamic_cast<px::ui::Label*>(Named(ui.Root(), name));
                return label ? label->Text() : std::string("<missing>");
            };
            const auto bar = [&](const char* name) {
                const auto* meter = dynamic_cast<px::ui::ProgressBar*>(Named(ui.Root(), name));
                return meter ? meter->Value() : -1.0;
            };
            const auto* met = Named(ui.Root(), "Met");
            const auto shown = [&](const char* name, const char* yes, const char* no) {
                const auto* control = Named(ui.Root(), name);
                return std::string(control && control->GetVisibility() == px::ui::Visibility::Visible ? yes : no);
            };
            return shown("Passed", "pass|", "fail|") + shown("Afford", "afford|", "short|") + text("Value") + "|" +
                   text("Formatted") + "|" + text("Template") + "|" +
                   std::to_string(static_cast<int>(bar("Meter"))) + "|" +
                   std::to_string(static_cast<int>(bar("Share") * 100.0 + 0.5)) + "|" +
                   (met && met->GetVisibility() == px::ui::Visibility::Visible ? "met" : "not met");
        };
        suite.Expect(read() == "fail|short|3|3.0 pt|學力 3 (30%)|3|30|not met", "the first values", read());
        // The Story changes them mid-run: every control follows, not only .text.
        store.SetValue("學力", px::Variant(std::int64_t{8}));
        store.SetValue("met", px::Variant(true));
        data.Publish(ui, declared, &store, "en", false, false);
        suite.Expect(read() == "pass|afford|8|8.0 pt|學力 8 (80%)|8|80|met", "a change reaches every bound control", read());
        px::vn::VariableStore at8;  // what a rollback point holds
        at8.SetValue("學力", px::Variant(std::int64_t{8}));
        at8.SetValue("met", px::Variant(true));
        store.SetValue("學力", px::Variant(std::int64_t{9}));
        data.Publish(ui, declared, &store, "en", false, false);
        suite.Expect(read() == "pass|afford|9|9.0 pt|學力 9 (90%)|9|90|met", "and the next one", read());
        // The other side of a comparison changes: it follows that too.
        store.SetValue("price", px::Variant(std::int64_t{9}));
        data.Publish(ui, declared, &store, "en", false, false);
        suite.Expect(read() == "pass|short|9|9.0 pt|學力 9 (90%)|9|90|met", "a comparison follows both sides", read());
        // A load brings other values (published quietly).
        px::vn::VariableStore loaded;
        loaded.SetValue("學力", px::Variant(std::int64_t{1}));
        data.Publish(ui, declared, &loaded, "en", false, true);
        suite.Expect(read() == "fail|short|1|1.0 pt|學力 1 (10%)|1|10|not met", "a load", read());
        // A rollback returns to earlier ones.
        data.Publish(ui, declared, &at8, "en", false, true);
        suite.Expect(read() == "pass|afford|8|8.0 pt|學力 8 (80%)|8|80|met", "a rollback", read());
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

    suite.Run("a number with a range is a meter's share of it, and clamp keeps it inside", [&] {
        auto hp = Declared("hp", px::Variant(std::int64_t{50}));
        hp.minimum = 0.0;
        hp.maximum = 200.0;
        hp.clamp = true;
        const std::vector<px::vn::CatalogVariable> ranged{hp, Declared("plain", px::Variant(3.0))};
        px::ui::GalgameUI ui;
        px::ui::StoryVariableData data;
        px::vn::VariableStore store;
        store.SetClampRanges({{"hp", {hp.minimum, hp.maximum}}});
        data.Publish(ui, ranged, &store, "en", true, true);
        const auto number = [&](const std::string& path) {
            const auto value = ui.ReadUiData(path);
            const auto* read = value ? value.Value().TryGet<double>() : nullptr;
            return read ? *read : -1.0;
        };
        suite.Expect(number("vars.hp.percent") == 0.25 && number("vars.hp.minimum") == 0.0 &&
                         number("vars.hp.maximum") == 200.0,
                     "percent is 0 to 1 across the declared range, with its ends", std::to_string(number("vars.hp.percent")));
        suite.Expect(!ui.HasUiData("vars.plain.percent"), "a number without a range has no percent", "");
        store.SetValue("hp", px::Variant(std::int64_t{260}));
        const auto* kept = store.GetValue("hp");
        suite.Expect(kept && kept->TryGet<std::int64_t>() && *kept->TryGet<std::int64_t>() == 200,
                     "clamp keeps a whole number whole and inside", "");
        data.Publish(ui, ranged, &store, "en", false, true);
        suite.Expect(number("vars.hp.percent") == 1.0, "the share follows the value", "");
        store.SetValue("hp", px::Variant(-7.5));
        suite.Expect(store.GetValue("hp")->TryGet<double>() && *store.GetValue("hp")->TryGet<double>() == 0.0,
                     "clamp keeps a number above the minimum", "");
        store.Add("hp", -10);
        suite.Expect(store.Get("hp") == 0, "[add] is clamped too", std::to_string(store.Get("hp")));
        store.Reset(false);
        store.SetValue("hp", px::Variant(std::int64_t{999}));
        suite.Expect(store.Get("hp") == 200, "the range outlives a new game (Reset)", "");
        store.SetValue("plain", px::Variant(1e9));
        suite.Expect(*store.GetValue("plain")->TryGet<double>() == 1e9, "a variable without clamp is untouched", "");
    });

    suite.Run("a list of a catalogue's ids carries each item's record, in the player's language", [&] {
        const auto loaded = px::sdk::LoadCanonicalGameCatalogResources(R"j({"format":"PrismatiXGame","schemaRevision":1,
            "variables":[{"name":"bag","type":"list","default":["herb","ghost"],"scope":"session","catalog":"items"},
                         {"name":"count","type":"table","default":{"herb":3},"scope":"session","catalog":"items"}],
            "catalogs":{"items":{"records":[{"id":"herb","name":{"en":"Herb","ja":"薬草"},
                "description":{"en":"Heals a little."},"picture":"Assets/Items/herb.png",
                "fields":{"price":12,"rare":false,"kind":{"en":"Plant","ja":"植物"}}}]}},
            "gallery":[],"unlockables":[]})j");
        suite.Require(loaded.Valid(), "a game catalog with a catalogue loads",
                      loaded.diagnostics.empty() ? "" : loaded.diagnostics.front().message);
        px::vn::GameCatalog catalog;
        suite.Require(static_cast<bool>(catalog.LoadCanonical(R"j({"format":"PrismatiXGame","schemaRevision":1,
            "variables":[{"name":"bag","type":"list","default":["herb","ghost"],"scope":"session","catalog":"items"},
                         {"name":"count","type":"table","default":{"herb":3},"scope":"session","catalog":"items"}],
            "catalogs":{"items":{"records":[{"id":"herb","name":{"en":"Herb","ja":"薬草"},
                "description":{"en":"Heals a little."},"picture":"Assets/Items/herb.png",
                "fields":{"price":12,"rare":false,"kind":{"en":"Plant","ja":"植物"}}}]}},
            "gallery":[],"unlockables":[]})j", "{}", [](std::string_view) { return true; })),
                      "the runtime catalog loads it", "");
        px::ui::GalgameUI ui;
        px::ui::StoryVariableData data;
        data.Publish(ui, catalog.Variables(), nullptr, "ja-JP", true, true);
        const auto field = [&](const std::string& path) { return Text(ui, path); };
        suite.Expect(field("vars.bag.items[0].name") == "薬草" && field("vars.bag.items[0].text") == "薬草" &&
                         field("vars.bag.items[0].picture") == "Assets/Items/herb.png" &&
                         field("vars.bag.items[0].description") == "Heals a little." &&
                         field("vars.bag.items[0].fields.kind") == "植物",
                     "name, description, picture and free fields, in the language", field("vars.bag.items[0].name"));
        suite.Expect(field("vars.bag.items[1].name") == "ghost", "an id the catalogue lacks shows as itself", "");
        suite.Expect(field("vars.bag.text") == "薬草、ghost" && field("vars.count.text") == "薬草: 3",
                     "the list as text names its items", field("vars.bag.text"));
        data.Publish(ui, catalog.Variables(), nullptr, "en", false, true);
        suite.Expect(field("vars.bag.items[0].name") == "Herb" && field("vars.count.items[0].name") == "Herb",
                     "a language switch names them anew", field("vars.bag.items[0].name"));
        suite.Expect(!px::sdk::LoadCanonicalGameCatalogResources(R"j({"format":"PrismatiXGame","schemaRevision":1,
            "variables":[{"name":"bag","type":"list","default":[],"scope":"session","catalog":"nope"}],
            "gallery":[],"unlockables":[]})j").Valid(), "a variable naming no catalogue is refused", "");
    });

    suite.Run("a ProgressBar spans its minimum and maximum, set in either order", [&] {
        px::ui::ProgressBar bar;
        bar.SetValue(500.0);
        bar.SetMaximum(1000.0);
        suite.Expect(bar.Value() == 500.0, "a value bound before its maximum is not lost", std::to_string(bar.Value()));
        bar.SetMinimum(600.0);
        suite.Expect(bar.Value() == 600.0 && bar.Minimum() == 600.0, "the value shows inside the range", "");
        bar.SetMinimum(0.0);
        suite.Expect(bar.Value() == 500.0, "and returns to what was given when the range widens", "");
        bar.SetMaximum(-5.0);
        suite.Expect(bar.Minimum() == -5.0 && bar.Maximum() == -5.0, "a maximum below the minimum moves both", "");
    });
    return suite.Finish();
}
