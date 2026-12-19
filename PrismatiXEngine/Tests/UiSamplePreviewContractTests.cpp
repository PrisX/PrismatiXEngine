// The Screens editor's preview contract: sample data for one UI screen
// (Engine/Preview/UiSampleData) and the engine version rule between a preview
// and a project (Engine/Preview/PreviewCompatibility), the latter against the
// cases the authoring SDK is tested with (Contracts/fixtures/
// preview-compatibility.json).
#include "Engine/Preview/HudStatePreview.h"
#include "Engine/Preview/PreviewCompatibility.h"
#include "Engine/Platform/Input.h"
#include "Engine/Preview/UiSampleData.h"
#include "Engine/SDK/UiJson.h"
#include "Engine/UI/Binding.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/UI/Widgets.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <cmath>
#include <functional>
#include <unordered_map>
#include <vector>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

namespace {

using Json = nlohmann::json;
int failures = 0;

void Check(const bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAILED: " << message << '\n';
    ++failures;
}

bool HasCode(const px::preview::UiSampleData& data, const std::string& code) {
    for (const auto& diagnostic : data.diagnostics)
        if (diagnostic.code == code) return true;
    return false;
}

px::preview::UiSampleContext Context(std::string locale) {
    px::preview::UiSampleContext context;
    context.locale = std::move(locale);
    context.pictures = {"Assets/Backgrounds/street.png", "Assets/Backgrounds/room.png"};
    context.exists = [](const std::string_view path) { return path.starts_with("Assets/Backgrounds/"); };
    return context;
}

void BuiltinSamples() {
    using namespace px::preview;
    const auto japanese = ReadUiSampleData({}, Context("ja-JP"));
    Check(japanese.diagnostics.empty(), "no sample data is the built-in samples, without diagnostics");
    Check(japanese.speaker == "白音" && japanese.text.find("終電") != std::string::npos,
          "the built-in dialogue is written in the UI language");
    Check(japanese.choices.size() == 3 && japanese.choices[2].disabled && !japanese.choices[2].reason.empty(),
          "the built-in choice menu has a greyed-out option with its reason");
    Check(japanese.choiceTimed, "the built-in choice menu is timed");

    const auto load = SampleSaveItems(japanese, false);
    const auto save = SampleSaveItems(japanese, true);
    Check(load.size() == 7 && load.front().argument == "-1", "the load screen starts with the auto save");
    Check(save.size() == 6, "the save screen has no auto save");
    Check(!load[1].title.empty() && !load[1].image.empty() && load[1].subtitle == "  04/03 21:14",
          "a built-in save has a chapter, a picture and the time as the Player writes it");
    Check(!load[2].comment.empty(), "a built-in save has a comment");
    Check(load.back().title.empty() && load.back().disabled, "an empty slot cannot be loaded");
    Check(!save.back().disabled, "an empty slot can be saved to");

    const auto entries = SampleBacklogEntries(japanese);
    Check(entries.size() == 6 && entries[1].voice && entries[4].choice && entries[4].speaker == "▶ 選択肢",
          "the built-in backlog has voiced lines and a choice in the Player's words");
    const auto stock = SampleBacklogItems(japanese);
    Check(stock[1].command == "backlog.voice" && stock[1].subtitle == "♪ ボイスを再生",
          "a voiced backlog line replays its voice");
    const auto gallery = SampleGalleryItems(japanese);
    Check(gallery.size() == 6 && !gallery[0].image.empty() && gallery[5].disabled && gallery[5].image.empty() &&
              gallery[5].title == "？？？",
          "the built-in gallery has pictures and locked entries");

    const auto english = ReadUiSampleData({}, Context("en"));
    Check(english.speaker == "Shirone" && english.saves[1].chapter == "Chapter 1  Spring Rain",
          "English samples for an English UI");
    Check(ReadUiSampleData({}, Context("zh-CN")).choices[0].text == "跑向车站", "Simplified Chinese samples");

    auto noPictures = Context("zh-TW");
    noPictures.pictures.clear();
    const auto plain = ReadUiSampleData({}, noPictures);
    Check(SampleSaveItems(plain, false)[1].image.empty(), "without project pictures a save has none");

    const auto view = SampleDialogue(japanese, true);
    Check(view.choices.size() == 3 && view.choiceDisabled[2] && view.choiceTimed &&
              view.choiceSecondsLeft == 7 && !view.waiting,
          "the choice preview is the line with its options on a timer");
    Check(SampleDialogue(japanese, false).waiting, "a line without choices waits for a click");
}

void StudioSamples() {
    using namespace px::preview;
    const Json document{
        {"format", "PrismatiXUiSampleData"},
        {"version", 1},
        {"locale", "en"},
        {"background", "Assets/Backgrounds/room.png"},
        {"saves", {{"page", 2}, {"pages", 4},
                   {"slots", Json::array({
                       {{"slot", 6}, {"chapter", "Epilogue"}, {"date", "2026-12-24T23:59:30+09:00"},
                        {"comment", "True ending"}, {"image", "Assets/Backgrounds/street.png"}},
                       {{"slot", 7}, {"empty", true}},
                       {{"slot", 8}, {"chapter", "Missing picture"}, {"image", "Assets/Nope.png"}},
                       {{"auto", true}, {"date", "2026-12-24T23:00"}}})}}},
        {"backlog", Json::array({{{"speaker", "Ayame Kurosawa-Fitzgerald"}, {"text", "A very long name."}, {"voice", true}},
                                 {{"text", "Narration"}}})},
        {"choices", {{"options", Json::array({"Yes", {{"text", "No"}, {"disabled", true}, {"reason", "Locked"}}})},
                     {"timed", false}}},
        {"dialogue", {{"speaker", "A"}, {"text", "Short."}}},
        {"settings", {{"bgm", 50}, {"textSpeed", 60}, {"reducedMotion", true}, {"languages", Json::array({"ja", "en"})},
                      {"language", "ja"}}},
        {"gallery", Json::array({{{"title", "First"}, {"image", "Assets/Backgrounds/room.png"}},
                                 {{"title", "Second"}, {"locked", true}}})}};
    const auto data = ReadUiSampleData(document.dump(), Context("ja"));
    Check(data.background == "Assets/Backgrounds/room.png", "the Studio's background is kept");
    Check(data.savePage == 2 && data.savePages == 4, "the save page is kept");
    const auto load = SampleSaveItems(data, false);
    Check(load.size() == 4 && load[0].title == "Epilogue" && load[0].subtitle == "  12/24 23:59" &&
              load[0].comment == "True ending" && !load[0].image.empty(),
          "a Studio save slot keeps its chapter, date, comment and picture");
    Check(load[1].title.empty() && load[1].disabled, "a Studio empty slot is empty");
    Check(load[2].image.empty() && HasCode(data, "PXPREVIEW-SAMPLE-004"),
          "a picture the project does not have is left out and reported");
    Check(load[3].argument == "-1" && load[3].title == "12/24 23:00",
          "an auto save without a chapter shows when it was made");
    Check(SampleSaveItems(data, true).size() == 3, "the auto save is not on the save screen");
    Check(data.backlog.size() == 2 && data.backlog[0].voice, "the Studio's backlog replaces the built-in one");
    Check(data.choices.size() == 2 && data.choices[0].text == "Yes" && data.choices[1].disabled && !data.choiceTimed,
          "options may be plain text or objects");
    Check(data.speaker == "A" && data.text == "Short.", "the Studio's line is shown");
    Check(data.settings.bgm == 64 && data.settings.textSpeedMs == 60 && data.settings.reducedMotion &&
              data.settings.languages.size() == 2 && data.settings.languageNames[0] == "日本語" &&
              data.settings.language == "ja",
          "settings are read in percent and keep their languages");
    Check(SampleGalleryItems(data).size() == 2 && SampleGalleryItems(data)[1].disabled, "the Studio's gallery");
    Check(data.locale == "en" && data.nvlLines.front().text == "It had been raining since morning.",
          "fields left out are the built-in samples in the sample data's locale");

    // Partial sample data: only the dialogue; the rest is built in.
    const auto partial = ReadUiSampleData(R"({"dialogue":{"speaker":"X"}})", Context("ja"));
    Check(partial.diagnostics.empty() && partial.speaker == "X" && partial.text.find("終電") != std::string::npos &&
              partial.saves.size() == 7,
          "missing fields fall back to the built-in samples");

    // Mistakes never stop the screen from drawing.
    const auto wrong = ReadUiSampleData(R"({"format":"Other"})", Context("ja"));
    Check(HasCode(wrong, "PXPREVIEW-SAMPLE-001") && wrong.saves.size() == 7, "another format is refused, samples stay");
    Check(HasCode(ReadUiSampleData("[1,2]", Context("ja")), "PXPREVIEW-SAMPLE-001"), "a list is not sample data");
    const auto newer = ReadUiSampleData(R"({"version":3,"dialogue":{"text":"T"},"future":{"x":1}})", Context("ja"));
    Check(HasCode(newer, "PXPREVIEW-SAMPLE-002") && newer.text == "T",
          "newer sample data is read as far as this preview knows it");
    const auto mistyped = ReadUiSampleData(
        R"({"saves":{"slots":"many"},"settings":{"bgm":"loud","textScale":9},"choices":{"options":[3]}})",
        Context("ja"));
    Check(HasCode(mistyped, "PXPREVIEW-SAMPLE-003") && mistyped.saves.size() == 7 &&
              mistyped.settings.textScale == 2.0f && mistyped.choices.empty(),
          "a mistyped field is reported and the rest is read");
    bool namesField = false;
    for (const auto& diagnostic : mistyped.diagnostics)
        namesField = namesField || diagnostic.source.property == "settings.bgm";
    Check(namesField, "a diagnostic names the field it is about");
}

// The samples on the engine's stock screens, as the preview shows them.
void StockScreens() {
    using namespace px::preview;
    const auto data = ReadUiSampleData({}, Context("zh-TW"));
    px::ui::GalgameUI ui;
    ui.SetStockTextLocale("zh-TW");
    Check(ui.ShowSaveLoad(false, SampleSaveItems(data, false)).IsOk(), "the stock load screen takes the samples");
    const auto slots = ui.ReadUiData("saveLoad.slots");
    const auto* list = slots ? slots.Value().AsArray() : nullptr;
    Check(list && list->size() == 7, "every sample slot is on the load screen");
    if (list && list->size() == 7) {
        const auto field = [&](const std::size_t index, const char* name) {
            const auto* object = (*list)[index].AsObject();
            if (!object) return px::Variant();
            const auto found = object->find(name);
            return found != object->end() ? found->second.Clone() : px::Variant();
        };
        const auto titleValue = field(1, "title");
        const auto imageValue = field(1, "image");
        const auto occupiedValue = field(6, "occupied");
        const auto* title = titleValue.TryGet<std::string>();
        const auto* image = imageValue.TryGet<std::string>();
        const auto* occupied = occupiedValue.TryGet<bool>();
        Check(title && *title == "第一章　春雨" && image && !image->empty(), "a sample save shows its chapter and picture");
        Check(occupied && !*occupied, "an empty sample slot is empty");
    }
    Check(ui.ShowBacklog(SampleBacklogEntries(data), SampleBacklogItems(data)).IsOk(),
          "the stock backlog takes the samples");
    const auto entries = ui.ReadUiData("backlog.entries");
    Check(entries && entries.Value().AsArray() && entries.Value().AsArray()->size() == 6,
          "the backlog publishes the sample lines");
    Check(ui.ShowGallery(SampleGalleryItems(data)).IsOk(), "the stock gallery takes the samples");
    Check(ui.ShowSettings(data.settings).IsOk(), "the stock settings screen takes the samples");
    Check(ui.ShowHUD(SampleDialogue(data, true)).IsOk(), "the stock HUD takes the sample choices");
    const auto timed = ui.ReadUiData("dialogue.choiceTimed");
    const auto* isTimed = timed ? timed.Value().TryGet<bool>() : nullptr;
    Check(isTimed && *isTimed, "the sample choice menu shows its timer");
    const auto speaker = ui.ReadUiData("dialogue.speaker");
    const auto* name = speaker ? speaker.Value().TryGet<std::string>() : nullptr;
    Check(name && *name == "白音", "the sample line has its speaker");
}

px::ui::Control* Named(px::ui::Control* root, const std::string_view name) {
    if (!root) return nullptr;
    if (root->Name() == name) return root;
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<px::ui::Control*>(child.get()))
            if (auto* found = Named(control, name)) return found;
    return nullptr;
}

bool Flag(const px::ui::GalgameUI& ui, const std::string& path) {
    const auto value = ui.ReadUiData(path);
    const auto* flag = value ? value.Value().TryGet<bool>() : nullptr;
    return flag && *flag;
}

// The HUD's passing states (uiScreen input, confirm, auto, skip, hidden).
void HudStatePreviews() {
    using namespace px::preview;
    Check(IsHudState("input") && IsHudState("hidden") && !IsHudState("hud") && HudStates().size() == 5,
          "five HUD states can be previewed");
    const auto japanese = ReadUiSampleData({}, Context("ja"));
    Check(japanese.inputPrompt == "名前を入力してください" && japanese.inputValue == "湊" &&
              japanese.confirmOperation == "exit",
          "the built-in [input] prompt and value are in the UI language; confirm asks before exit");
    const auto studio = ReadUiSampleData(
        R"({"format": "PrismatiXUiSampleData", "version": 1, "input": {"prompt": "Your name?", "value": "Aoi"},
            "confirm": {"operation": "returnToTitle"}})",
        Context("en"));
    Check(studio.diagnostics.empty() && studio.inputPrompt == "Your name?" && studio.inputValue == "Aoi" &&
              studio.confirmOperation == "returnToTitle",
          "the editor's input and confirm samples are read");
    const auto wrong = ReadUiSampleData(R"({"format": "PrismatiXUiSampleData", "input": {"prompt": 3}})", Context("en"));
    Check(HasCode(wrong, "PXPREVIEW-SAMPLE-003") && !wrong.inputPrompt.empty(),
          "a prompt that is not text is reported and the built-in one shown");

    const ConfirmKinds kinds = ReadConfirmKinds(
        R"({"player.confirmations": {"exit": {"kind": "leave"}, "returnToTitle": {}, "bad": 3}})");
    Check(kinds.size() == 3 && kinds.at("exit") == "leave" && kinds.at("returnToTitle") == "returnToTitle",
          "player.confirmations names each operation's dialog kind");

    const auto data = ReadUiSampleData({}, Context("en"));
    px::ui::GalgameUI ui;
    ResetHudStates(ui, kinds);
    auto input = PresentHudState(ui, "input", data, SampleDialogue(data, false), kinds);
    Check(input && !input.Value().hidden && input.Value().notes.empty(), "the stock HUD shows the [input] panel");
    Check(Flag(ui, "input.visible"), "the input panel is up");
    const auto prompt = ui.ReadUiData("input.prompt");
    Check(prompt && prompt.Value().TryGet<std::string>() && *prompt.Value().TryGet<std::string>() == data.inputPrompt,
          "the input panel shows the sample prompt");
    const auto* field = dynamic_cast<px::ui::LineEdit*>(Named(ui.Root(), "TextInput"));
    Check(field && field->Text() == data.inputValue, "the field holds the sample value");

    auto automatic = PresentHudState(ui, "auto", data, SampleDialogue(data, false), kinds);
    Check(automatic && Flag(ui, "hud.auto") && !Flag(ui, "hud.skip") && !Flag(ui, "input.visible"),
          "auto shows the auto mark and closes the input panel");
    auto skipping = PresentHudState(ui, "skip", data, SampleDialogue(data, false), kinds);
    Check(skipping && Flag(ui, "hud.skip") && !Flag(ui, "hud.auto"), "skip shows the skip mark");
    auto hidden = PresentHudState(ui, "hidden", data, SampleDialogue(data, false), kinds);
    Check(hidden && hidden.Value().hidden && !Flag(ui, "hud.skip"), "hidden draws the Stage alone");
    auto stockConfirm = PresentHudState(ui, "confirm", data, SampleDialogue(data, false), kinds);
    Check(stockConfirm && stockConfirm.Value().notes.size() == 1 &&
              stockConfirm.Value().notes.front().code == "PXPREVIEW-HUD-002",
          "a HUD with nothing to ask before exit says the Player quits at once");

    // A HUD of the project's with its own confirmation dialog.
    px::sdk::UiDocument scene;
    scene.id = "14000000-0000-4000-8000-000000000001";
    scene.rootId = "14000000-0000-4000-8000-000000000002";
    scene.name = "HUD";
    scene.width = 1280;
    scene.height = 720;
    const auto group = [&](const char* id, const char* name, const std::optional<std::string>& parent) {
        px::sdk::UiNode node;
        node.id = id;
        if (parent) node.parentId = *parent;
        node.kind = px::sdk::UiNodeKind::Group;
        node.runtimeType = "Control";
        node.name = name;
        node.layout.mode = px::sdk::UiLayoutMode::Free;
        node.layout.alignment = "start";
        node.layout.sizeRule = "fixed";
        node.layout.width = 200;
        node.layout.height = 100;
        return node;
    };
    scene.nodes.push_back(group("14000000-0000-4000-8000-000000000002", "Root", std::nullopt));
    auto dialog = group("14000000-0000-4000-8000-000000000003", "ConfirmDialog", scene.rootId);
    dialog.bindings.emplace("visible", px::sdk::UiPropertyBinding{"dialog.visible", {}});
    scene.nodes.push_back(dialog);
    auto leave = group("14000000-0000-4000-8000-000000000004", "LeaveText", std::string(dialog.id));
    leave.bindings.emplace("visible", px::sdk::UiPropertyBinding{"dialog.kind.leave", {}});
    scene.nodes.push_back(leave);
    const auto written = px::sdk::WriteUiSceneJson(scene);
    px::ui::GalgameUI authored;
    ResetHudStates(authored, kinds);
    Check(written && authored.RegisterTemplate(px::ui::GalgameUI::Screen::HUD, *written, "hud.pxui").IsOk(),
          "a HUD with a confirmation dialog registers");
    auto asked = PresentHudState(authored, "confirm", data, SampleDialogue(data, false), kinds);
    if (!asked)
        for (const auto& diagnostic : asked.Diagnostics()) std::cerr << diagnostic.code << ' ' << diagnostic.message << '\n';
    Check(asked && asked.Value().notes.empty() && Flag(authored, "dialog.visible") &&
              Flag(authored, "dialog.kind.leave"),
          "confirm opens the project's dialog with the kind it lists for exit");
    auto after = PresentHudState(authored, "skip", data, SampleDialogue(data, false), kinds);
    Check(after && !Flag(authored, "dialog.visible") && !Flag(authored, "dialog.kind.leave"),
          "another state closes the dialog");
}

void VersionRule() {
    using namespace px::preview;
    std::ifstream file(std::filesystem::path(PRISMATIX_REPOSITORY_DIR) / "Contracts" / "fixtures" /
                       "preview-compatibility.json");
    std::stringstream text;
    text << file.rdbuf();
    const Json fixture = Json::parse(text.str(), nullptr, false);
    Check(fixture.is_object() && fixture["cases"].is_array() && !fixture["cases"].empty(), "the shared cases load");
    if (!fixture.is_object()) return;
    for (const auto& item : fixture["cases"]) {
        const std::string preview = item["preview"];
        const std::string project = item["project"];
        const auto result = CheckPreviewCompatibility(preview, project);
        const std::string name = preview + " / " + project;
        Check(result.compatible == item["compatible"].get<bool>(), name + ": compatible");
        Check(result.code == item["code"].get<std::string>(), name + ": code " + result.code);
        Check(std::string(OlderSideName(result.older)) == item["older"].get<std::string>(), name + ": older side");
        if (!result.code.empty())
            Check(!result.message.empty() && !result.fix.empty(), name + ": says what is wrong and what to do");
    }
    const auto older = CheckPreviewCompatibility("0.1.0", "0.2.1");
    Check(older.message.find("older than this project") != std::string::npos &&
              older.fix.find("0.2") != std::string::npos,
          "an older preview says to update the Studio to the project's line");
    const auto oldProject = CheckPreviewCompatibility("0.2.0", "0.1.0-rc.2");
    Check(oldProject.fix.find("0.2.x") != std::string::npos && oldProject.fix.find("0.1") != std::string::npos,
          "an older project says to update its packages or use a matching Studio");
}

}  // namespace

// Sample save slots carry what the Player's do (date, line, speaker,
// group), the quick and auto tags come as booleans and a localized label,
// and a Preview publishes the page data that page tabs bind.
void SlotFieldsAndPages() {
    using namespace px::preview;
    const auto data = ReadUiSampleData(R"({"version":1,"saves":{"page":2,"pages":3,"slots":[
        {"slot":0,"chapter":"第一章","date":"2026-04-03T21:14","line":"雨還在下。","speaker":"白音","group":"quick"},
        {"auto":true,"chapter":"第二章","date":"2026-04-02T08:05"},
        {"slot":1,"group":"weekly"}]}})", Context("zh-TW"));
    Check(HasCode(data, "PXPREVIEW-SAMPLE-003"), "an unknown group is reported");
    px::ui::GalgameUI ui;
    ui.SetStockTextLocale("zh-TW");
    Check(ui.ShowSaveLoad(false, SampleSaveItems(data, false)).IsOk(), "the load screen takes the slots");
    const auto slots = ui.ReadUiData("saveLoad.slots");
    const auto* list = slots ? slots.Value().AsArray() : nullptr;
    const auto field = [&](const std::size_t index, const char* name) {
        const auto* object = list && index < list->size() ? (*list)[index].AsObject() : nullptr;
        if (!object) return px::Variant();
        const auto found = object->find(name);
        return found != object->end() ? found->second.Clone() : px::Variant();
    };
    const auto text = [&](const std::size_t index, const char* name) {
        const auto value = field(index, name);
        const auto* string = value.TryGet<std::string>();
        return string ? *string : std::string("<none>");
    };
    const auto flag = [&](const std::size_t index, const char* name) {
        const auto value = field(index, name);
        const auto* boolean = value.TryGet<bool>();
        return boolean && *boolean;
    };
    Check(text(0, "date") == "2026/04/03 21:14" && text(0, "line") == "雨還在下。" && text(0, "speaker") == "白音",
          "a sample slot keeps its full date, line and speaker");
    Check(text(0, "group") == "quick" && flag(0, "isQuick") && !flag(0, "isAuto") && text(0, "groupLabel") == "快速",
          "the quick tag: group, isQuick and the label in the player's language");
    Check(text(1, "group") == "auto" && flag(1, "isAuto") && text(1, "groupLabel") == "自動",
          "the auto save is the auto group");
    Check(text(2, "groupLabel").empty() && !flag(2, "isQuick"), "an ordinary slot has no tag");
    Check(ui.PublishSavePages(data.savePages, data.savePage).IsOk(), "page data is published");
    const auto second = ui.ReadUiData("saveLoad.page2");
    const auto third = ui.ReadUiData("saveLoad.page3");
    const auto pageText = ui.ReadUiData("saveLoad.pageText");
    Check(second && second.Value().TryGet<bool>() && *second.Value().TryGet<bool>() && third &&
              pageText && pageText.Value().TryGet<std::string>() && *pageText.Value().TryGet<std::string>() == "2 / 3",
          "saveLoad.page<N> and pageText for page tabs");
    Check(ui.PublishSavePages(10, 1).IsOk() && ui.HasUiData("saveLoad.page10"), "publishing again defines more pages");
}

// A condition on a field of the wrong type (visible bound to the string
// item.group) leaves that one binding out with a warning; the screen shows
// and the game goes on (it used to stop the Player with PXUISTUDIO2146/2147).
void MistypedItemConditionKeepsRunning() {
    px::ui::GalgameUI ui;
    const auto registered = ui.RegisterTemplate(px::ui::GalgameUI::Screen::Load, R"json({"format":"PrismatiXUIScene","schemaRevision":1,"id":"cccccccc-cccc-4ccc-8ccc-cccccccccccc","revision":1,"name":"Tagged save","width":600,"height":400,"rootId":"c1c1c1c1-c1c1-41c1-81c1-c1c1c1c1c1c1","nodes":[{"id":"c1c1c1c1-c1c1-41c1-81c1-c1c1c1c1c1c1","parentId":null,"order":0,"kind":"group","runtimeType":"Control","name":"Root","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":600,"height":400,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"runtimeProperties":{},"bindings":{}},{"id":"c2c2c2c2-c2c2-42c2-82c2-c2c2c2c2c2c2","parentId":"c1c1c1c1-c1c1-41c1-81c1-c1c1c1c1c1c1","order":0,"kind":"grid","runtimeType":"GridView","name":"Slots","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":600,"height":400,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"itemSource":{"path":"saveLoad.slots","key":"key"},"runtimeProperties":{"columns":4,"itemExtent":{"type":"vec2","x":100,"y":70},"gap":{"type":"vec2","x":10,"y":10}},"bindings":{}},{"id":"c3c3c3c3-c3c3-43c3-83c3-c3c3c3c3c3c3","parentId":"c2c2c2c2-c2c2-42c2-82c2-c2c2c2c2c2c2","order":0,"kind":"group","runtimeType":"Control","name":"SlotTemplate","visible":true,"locked":false,"layout":{"mode":"container","x":0,"y":0,"width":100,"height":70,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"runtimeProperties":{},"bindings":{}},{"id":"c4c4c4c4-c4c4-44c4-84c4-c4c4c4c4c4c4","parentId":"c3c3c3c3-c3c3-43c3-83c3-c3c3c3c3c3c3","order":0,"kind":"label","runtimeType":"Label","name":"Tag","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":100,"height":20,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"text":"","runtimeProperties":{},"bindings":{"text":{"path":"item.groupLabel"},"visible":{"path":"item.group"}}}],"theme":[],"behaviorGraph":{"nodes":[],"links":[],"groups":[]},"behaviorTriggers":[],"visualStateGroups":[]})json", "tagged.pxui");
    Check(registered.IsOk(), "the tagged load screen registers");
    px::ui::GalgameItem quick;
    quick.key = "slot-0"; quick.title = "第一章"; quick.command = "load.slot"; quick.argument = "0"; quick.group = "quick";
    px::ui::GalgameItem plain = quick;
    plain.key = "slot-1"; plain.argument = "1"; plain.group.clear();
    const auto shown = ui.ShowSaveLoad(false, {quick, plain});
    Check(shown.IsOk(), "a mistyped condition does not stop the screen (nor the Player)");
    Check(ui.ShowSaveLoad(false, {plain, quick}).IsOk(), "and again on the next refresh");
}

// The same outside item templates: a control's condition on a value of
// another type (visible bound to a string) leaves that binding out with a
// warning, and the screen shows (it used to fail with PXUI2119).
void MistypedConditionKeepsRunning() {
    px::ui::GalgameUI ui;
    Check(ui.DefineUiData("test.word", px::Variant(std::string("quick"))).IsOk(), "a string to bind to");
    const auto registered = ui.RegisterRouteTemplate("notes", R"json({"format":"PrismatiXUIScene","schemaRevision":1,"id":"dddddddd-dddd-4ddd-8ddd-dddddddddddd","revision":1,"name":"Mistyped","width":600,"height":400,"rootId":"d1d1d1d1-d1d1-41d1-81d1-d1d1d1d1d1d1","nodes":[{"id":"d1d1d1d1-d1d1-41d1-81d1-d1d1d1d1d1d1","parentId":null,"order":0,"kind":"group","runtimeType":"Control","name":"Root","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":600,"height":400,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"runtimeProperties":{},"bindings":{}},{"id":"d2d2d2d2-d2d2-42d2-82d2-d2d2d2d2d2d2","parentId":"d1d1d1d1-d1d1-41d1-81d1-d1d1d1d1d1d1","order":0,"kind":"label","runtimeType":"Label","name":"Tag","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":100,"height":20,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"text":"","runtimeProperties":{},"bindings":{"text":{"path":"test.word"},"visible":{"path":"test.word"}}}],"theme":[],"behaviorGraph":{"nodes":[],"links":[],"groups":[]},"behaviorTriggers":[],"visualStateGroups":[]})json", "mistyped.pxui");
    Check(registered.IsOk(), "the screen registers");
    Check(ui.ShowRoute("notes").IsOk(), "a mistyped condition outside an item template does not stop the screen");
}

// A condition on a number (compare): a screen's control follows both
// numbers, and a list item compares its own fields.
void ComparedConditions() {
    px::ui::GalgameUI ui;
    const auto row = [](const char* key, const std::int64_t n) {
        px::VariantObject object;
        object.emplace("key", px::Variant(std::string(key)));
        object.emplace("n", px::Variant(n));
        return px::Variant(std::move(object));
    };
    Check(ui.DefineUiData("test.coins", px::Variant(3.0)).IsOk() && ui.DefineUiData("test.price", px::Variant(5.0)).IsOk() &&
              ui.DefineUiData("test.rows", px::Variant(px::VariantArray{row("a", 1), row("b", 5)})).IsOk(),
          "numbers and a list to bind to");
    const std::string scene =
        R"json({"format":"PrismatiXUIScene","schemaRevision":1,"id":"eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee","revision":1,"name":"Compared","width":600,"heig)json"
        R"json(ht":400,"rootId":"e1e1e1e1-e1e1-41e1-81e1-e1e1e1e1e1e1","nodes":[{"id":"e1e1e1e1-e1e1-41e1-81e1-e1e1e1e1e1e1","parentId":null,"order":0,"kin)json"
        R"json(d":"group","runtimeType":"Control","name":"Root","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":600,"height":400,)json"
        R"json("anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"runtimePr)json"
        R"json(operties":{},"bindings":{}},{"id":"e5e5e5e5-e5e5-45e5-85e5-e5e5e5e5e5e5","parentId":"e1e1e1e1-e1e1-41e1-81e1-e1e1e1e1e1e1","order":1,"kind":)json"
        R"json("label","runtimeType":"Label","name":"Rich","visible":true,"locked":false,"layout":{"mode":"free","x":0,"y":0,"width":100,"height":20,"ancho)json"
        R"json(rX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"text":"","runti)json"
        R"json(meProperties":{},"bindings":{"visible":{"path":"test.coins","compare":{"op":">=","path":"test.price"}}}},{"id":"e2e2e2e2-e2e2-42e2-82e2-e2e2)json"
        R"json(e2e2e2e2","parentId":"e1e1e1e1-e1e1-41e1-81e1-e1e1e1e1e1e1","order":0,"kind":"grid","runtimeType":"GridView","name":"Rows","visible":true,"l)json"
        R"json(ocked":false,"layout":{"mode":"free","x":0,"y":0,"width":600,"height":400,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":)json"
        R"json(0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"itemSource":{"path":"test.rows","key":"key"},"runtimeProperties":{"columns")json"
        R"json(:4,"itemExtent":{"type":"vec2","x":100,"y":70},"gap":{"type":"vec2","x":10,"y":10}},"bindings":{}},{"id":"e3e3e3e3-e3e3-43e3-83e3-e3e3e3e3e3)json"
        R"json(e3","parentId":"e2e2e2e2-e2e2-42e2-82e2-e2e2e2e2e2e2","order":0,"kind":"group","runtimeType":"Control","name":"RowTemplate","visible":true,")json"
        R"json(locked":false,"layout":{"mode":"container","x":0,"y":0,"width":100,"height":70,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"piv)json"
        R"json(otX":0,"pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"runtimeProperties":{},"bindings":{}},{"id":"e4e4e4e4-e4e4-44e4-84e4-e4)json"
        R"json(e4e4e4e4e4","parentId":"e3e3e3e3-e3e3-43e3-83e3-e3e3e3e3e3e3","order":0,"kind":"label","runtimeType":"Label","name":"Big","visible":true,"lo)json"
        R"json(cked":false,"layout":{"mode":"free","x":0,"y":0,"width":100,"height":20,"anchorX":0,"anchorY":0,"anchorRight":0,"anchorBottom":0,"pivotX":0,)json"
        R"json("pivotY":0,"margin":0,"alignment":"start","sizeRule":"fixed"},"text":"","runtimeProperties":{},"bindings":{"visible":{"path":"item.n","compa)json"
        R"json(re":{"op":">","value":2}}}}],"theme":[],"behaviorGraph":{"nodes":[],"links":[],"groups":[]},"behaviorTriggers":[],"visualStateGroups":[]})json";
    Check(ui.RegisterRouteTemplate("compared", scene, "compared.pxui").IsOk() && ui.ShowRoute("compared").IsOk(),
          "a screen with comparisons shows");
    px::Input input;
    const auto visible = [&](const std::string_view name) {
        (void)ui.Update(input, 600, 400);
        std::string seen;
        std::function<void(px::scene::Node&)> visit = [&](px::scene::Node& node) {
            if (auto* control = dynamic_cast<px::ui::Control*>(&node); control && control->Name() == name)
                seen += control->GetVisibility() == px::ui::Visibility::Visible ? "1" : "0";
            for (const auto& child : node.Children()) visit(*child);
        };
        visit(*ui.Root());
        return seen;
    };
    Check(visible("Rich") == "0", "3 >= 5 is false");
    Check(ui.UpdateUiData("test.coins", px::Variant(7.0)).IsOk() && visible("Rich") == "1", "it follows the left side");
    Check(ui.UpdateUiData("test.price", px::Variant(9.0)).IsOk() && visible("Rich") == "0", "and the right side");
    Check(visible("Big") == "01", "each list item compares its own field (1 > 2, 5 > 2)");
}

// A screen previewed before the Story has run shows the sample's Story
// variables (over the declared defaults) and extension data where no
// extension published it; an extension's own value wins.
void SampleVariablesAndExtensionData() {
    using namespace px::preview;
    const auto data = ReadUiSampleData(R"({"version":1,"variables":{"日期":"4月1日","hp":72.6,"背包":["key"],
        "ghost":1,"name":3},"data":{"ext.tips.unread":3,"ext.tips.title":"TIPS","vars.hp":1,"ext.bad":null}})",
                                       Context("zh-TW"));
    Check(data.variables.size() == 5 && data.data.size() == 2, "variables and ext. data are read");
    Check(HasCode(data, "PXPREVIEW-SAMPLE-003"), "a data path outside ext. and an empty value are reported");
    std::vector<px::vn::CatalogVariable> declared(4);
    declared[0].name = "日期"; declared[0].typedDefault = px::Variant(std::string("1月1日"));
    declared[1].name = "hp"; declared[1].typedDefault = px::Variant(std::int64_t{100});
    declared[1].minimum = 0.0; declared[1].maximum = 100.0;
    declared[2].name = "背包"; declared[2].typedDefault = px::Variant(px::VariantArray{});
    declared[3].name = "name"; declared[3].typedDefault = px::Variant(std::string("Aoi"));
    px::vn::VariableStore store;
    std::vector<px::diag::Diagnostic> problems;
    FillSampleVariables(data, declared, store, &problems);
    const auto has = [&problems](const std::string& code, const std::string& property) {
        for (const auto& problem : problems)
            if (problem.code == code && problem.source.property == property) return true;
        return false;
    };
    Check(has("PXPREVIEW-SAMPLE-005", "variables.ghost"), "a variable the game does not declare is named");
    Check(has("PXPREVIEW-SAMPLE-003", "variables.name"), "a number for a text variable is named");
    const auto* hp = store.GetValue("hp");
    Check(hp && hp->TryGet<std::int64_t>() && *hp->TryGet<std::int64_t>() == 73,
          "a whole-number variable takes the sample rounded");
    px::ui::GalgameUI ui;
    px::ui::StoryVariableData published;
    published.Publish(ui, declared, &store, "zh-TW", true, true);
    const auto text = [&ui](const char* path) {
        const auto value = ui.ReadUiData(path);
        const auto* string = value ? value.Value().TryGet<std::string>() : nullptr;
        return string ? *string : std::string("<none>");
    };
    const auto number = [&ui](const char* path) {
        const auto value = ui.ReadUiData(path);
        const auto* real = value ? value.Value().TryGet<double>() : nullptr;
        return real ? *real : -1.0;
    };
    Check(text("vars.日期.text") == "4月1日" && number("vars.hp") == 73.0 &&
              std::abs(number("vars.hp.percent") - 0.73) < 1e-9 && text("vars.name.text") == "Aoi",
          "the screen shows the sample's values, a declared default for the rest");
    // After the Story has played lines: the sample still wins for what it
    // names, the Story's values fill the rest.
    px::vn::VariableStore story;
    story.SetValue("hp", px::Variant(std::int64_t{20}));
    story.SetValue("name", px::Variant(std::string("Hina")));
    px::vn::VariableStore merged;
    FillSampleVariables(data, declared, merged, nullptr, &story);
    const auto* mergedHp = merged.GetValue("hp");
    const auto* mergedName = merged.GetValue("name");
    Check(mergedHp && *mergedHp->TryGet<std::int64_t>() == 73 && mergedName &&
              *mergedName->TryGet<std::string>() == "Hina",
          "once lines have played, the sample's values still show and the Story's fill the rest");
    // An extension already published ext.tips.title: its value stays.
    Check(ui.DefineUiData("ext.tips.title", px::Variant(std::string("Glossary"))).IsOk(), "an extension's data");
    std::unordered_map<std::string, px::Variant> owned;
    PublishSampleExtensionData(data, ui, owned);
    const auto unread = ui.ReadUiData("ext.tips.unread");
    Check(unread && unread.Value().TryGet<std::int64_t>() && *unread.Value().TryGet<std::int64_t>() == 3 &&
              text("ext.tips.title") == "Glossary" && owned.size() == 1,
          "sample extension data fills only what no extension published");
    Check(ui.UpdateUiData("ext.tips.unread", px::Variant(std::int64_t{9})).IsOk(), "the extension writes it later");
    PublishSampleExtensionData(data, ui, owned);
    const auto written = ui.ReadUiData("ext.tips.unread");
    Check(written && *written.Value().TryGet<std::int64_t>() == 9 && owned.empty(),
          "a path an extension wrote since is left to it");
    // The native one-screen preview's own view model gets the same.
    px::ui::ObservableViewModel model;
    px::ui::StoryVariableData own;
    own.Publish(model, declared, &store, "zh-TW", true);
    CopyExtensionData(ui, model, &data);
    const auto read = [&model](const char* path) { return model.Read(path); };
    Check(read("vars.日期.text") && read("vars.hp.percent") && read("vars.背包.items"), "Story variables in a view model");
    const auto copied = read("ext.tips.title");
    const auto* title = copied ? copied.Value().TryGet<std::string>() : nullptr;
    Check(title && *title == "Glossary" && read("ext.tips.unread"), "extension data, published or sampled, in a view model");
}

int main() {
    SampleVariablesAndExtensionData();
    MistypedItemConditionKeepsRunning();
    MistypedConditionKeepsRunning();
    ComparedConditions();
    SlotFieldsAndPages();
    BuiltinSamples();
    StudioSamples();
    StockScreens();
    HudStatePreviews();
    VersionRule();
    if (failures == 0) std::cout << "UI sample data and preview version rule passed\n";
    return failures == 0 ? 0 : 1;
}
