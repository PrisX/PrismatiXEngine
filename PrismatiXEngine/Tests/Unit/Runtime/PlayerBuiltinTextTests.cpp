#include "Applications/Player/PlayerBuiltinText.h"
#include "Applications/Player/PlayerLocaleText.h"
#include "Engine/UI/Binding.h"
#include "Engine/UI/BuiltinUiPackage.h"
#include "Engine/UI/StockText.h"
#include "Tests/TestSupport/TestHarness.h"

#include <algorithm>
#include <string>
#include <utility>
#include <string_view>

// The Player's own notices in the locale's language, so a Chinese or
// Japanese game does not show English system messages by default.

int main() {
    px::test::Suite suite("PlayerBuiltinText");
    using px::player::BuiltinPlayerText;

    suite.Run("NoticesFollowTheLocaleLanguage", [&] {
        const std::string_view keys[] = {"player.saveUpdated", "player.saveResumedEarlier",
                                         "player.saveRestoredPrevious", "player.profileRestoredPrevious"};
        for (const auto key : keys) {
            const auto english = BuiltinPlayerText(key, "en-US");
            const auto traditional = BuiltinPlayerText(key, "zh-TW");
            const auto simplified = BuiltinPlayerText(key, "zh-CN");
            const auto japanese = BuiltinPlayerText(key, "ja-JP");
            suite.Expect(!english.empty() && !traditional.empty() && !simplified.empty() && !japanese.empty(),
                         "every shipped language has the notice", std::string(key));
            suite.Expect(english != traditional && traditional != simplified && simplified != japanese,
                         "each language has its own wording", std::string(key));
        }
        suite.Expect(BuiltinPlayerText("player.saveRestoredPrevious", "zh-TW").find("存檔") != std::string_view::npos,
                     "Traditional Chinese wording", "zh-TW");
        suite.Expect(BuiltinPlayerText("player.saveRestoredPrevious", "zh-CN").find("存档") != std::string_view::npos,
                     "Simplified Chinese wording", "zh-CN");
    });

    suite.Run("ScriptWinsOverRegionAsCldrReadsChinese", [&] {
        using px::player::builtin_text::LanguageOf;
        using L = px::player::builtin_text::Language;
        const std::pair<std::string_view, L> table[] = {
            {"zh-TW", L::kTraditionalChinese}, {"zh-HK", L::kTraditionalChinese},
            {"zh-MO", L::kTraditionalChinese}, {"zh-Hant", L::kTraditionalChinese},
            {"zh-Hant-CN", L::kTraditionalChinese}, {"zh-Hant-TW", L::kTraditionalChinese},
            {"zh-CHT", L::kTraditionalChinese}, {"zh_tw", L::kTraditionalChinese},
            {"zh-Hans-TW", L::kSimplifiedChinese}, {"zh-Hans", L::kSimplifiedChinese},
            {"zh-CHS", L::kSimplifiedChinese}, {"zh-CN", L::kSimplifiedChinese},
            {"zh-SG", L::kSimplifiedChinese}, {"zh", L::kSimplifiedChinese},
            {"ja", L::kJapanese}, {"ja-JP", L::kJapanese}, {"en-US", L::kEnglish},
            {"ko-KR", L::kEnglish}, {"", L::kEnglish}, {"zho", L::kEnglish},
        };
        for (const auto& [tag, expected] : table)
            suite.Expect(LanguageOf(tag) == expected, "locale tag reads as its language", std::string(tag));
    });

    suite.Run("TheLanguageDecidesAndOthersReadEnglish", [&] {
        const auto key = "player.saveUpdated";
        suite.Expect(BuiltinPlayerText(key, "zh-Hant") == BuiltinPlayerText(key, "zh-TW"), "zh-Hant", "");
        suite.Expect(BuiltinPlayerText(key, "zh_HK") == BuiltinPlayerText(key, "zh-TW"), "zh_HK", "");
        suite.Expect(BuiltinPlayerText(key, "zh-Hans") == BuiltinPlayerText(key, "zh-CN"), "zh-Hans", "");
        suite.Expect(BuiltinPlayerText(key, "zh") == BuiltinPlayerText(key, "zh-CN"), "zh", "");
        suite.Expect(BuiltinPlayerText(key, "JA") == BuiltinPlayerText(key, "ja-JP"), "JA", "");
        suite.Expect(BuiltinPlayerText(key, "ko-KR") == BuiltinPlayerText(key, "en-US"), "ko falls back", "");
        suite.Expect(BuiltinPlayerText(key, "") == BuiltinPlayerText(key, "en"), "no locale", "");
        suite.Expect(BuiltinPlayerText("player.unknown", "ja").empty(), "an unknown key has none", "");
    });

    suite.Run("ALanguageSwitchShowsAGreyedOutReasonInTheNewLanguage", [&] {
        px::vn::Command command;
        command.type = "choice";
        command.sourceId = "confess";
        command.args = {{"text", "告白する"}, {"textId", "confess"}, {"reason", "{name}とまだ仲良くない"}};
        px::vn::VariableStore variables;
        variables.SetValue("name", px::vn::Value(std::string("湊")));
        px::vn::Choice choice{"Confess", "@confess", "confess", "confess", true, "Not close to Minato yet"};
        px::player::RelocalizeChoice(choice, command, {}, variables);
        suite.Expect(choice.text == "告白する" && choice.reason == "湊とまだ仲良くない",
                     "the text and the reason come from the new locale", "");
        px::vn::Choice open{"Walk", "@walk", "confess", "confess"};
        px::player::RelocalizeChoice(open, command, {{"confess", "散歩"}}, variables);
        suite.Expect(open.text == "散歩" && open.reason.empty(), "an open option has no reason", "");
    });

    // Wave 3 QA: the stock screens spoke Traditional Chinese in every language,
    // and the language list showed tags (zh-TW) instead of names.
    suite.Run("TheStockScreensSpeakEveryShippedLanguage", [&] {
        for (const auto& entry : px::ui::kStockTexts)
            for (const auto locale : {"en-US", "zh-TW", "zh-CN", "ja-JP"})
                suite.Expect(!BuiltinPlayerText("ui." + std::string(entry.key), locale).empty(),
                             "every stock word in every language", std::string(entry.key) + " " + locale);
        suite.Expect(BuiltinPlayerText("ui.settings.title", "ja-JP") == "コンフィグ", "Japanese settings title", "");
        suite.Expect(BuiltinPlayerText("ui.backlog.title", "zh-TW") == "對話紀錄", "Traditional Chinese backlog", "");
        suite.Expect(px::ui::StockText("save.title", "fr-FR") == "Save", "other languages read English", "");
    });

    suite.Run("ALanguageListShowsEachLanguageByItsOwnName", [&] {
        using px::player::LanguageDisplayName;
        suite.Expect(LanguageDisplayName("zh-TW") == "繁體中文", "zh-TW", "");
        suite.Expect(LanguageDisplayName("zh-Hans-TW") == "简体中文", "zh-Hans-TW", "");
        suite.Expect(LanguageDisplayName("ja-JP") == "日本語", "ja-JP", "");
        suite.Expect(LanguageDisplayName("en_US") == "English", "en_US", "");
        suite.Expect(LanguageDisplayName("ko-KR") == "한국어", "ko-KR", "");
        suite.Expect(LanguageDisplayName("tlh") == "tlh", "an unknown language keeps its tag", "");
    });

    // Wave 3 QA: Player notices (a refused web link, a save that resumes
    // earlier) were never seen, as the stock HUD had nowhere to show them.
    suite.Run("TheStockHudShowsPlayerNotices", [&] {
        for (const auto& entry : px::ui::CreateBuiltinUiPackage(1280, 720)) {
            if (entry.route != "hud") continue;
            for (const char* name : {"NoticePanel", "ChapterNotice", "MusicNotice"})
                suite.Expect(std::ranges::any_of(entry.document.nodes,
                                                 [&](const auto& node) { return node.name == name; }),
                             "the stock HUD has the notice control", name);
        }
    });

    // Legibility: a white sprite or sky behind the dialogue must not show
    // through at a brightness that competes with the white words. The window
    // body under the line keeps at most a fifth of the picture's brightness
    // (alpha 0xCC or more), and the line sits on it, not on the fade above.
    suite.Run("TheStockMessageWindowIsDeepUnderTheDialogue", [&] {
        for (const auto& entry : px::ui::CreateBuiltinUiPackage(1920, 1080)) {
            if (entry.route != "hud") continue;
            const auto named = [&](const std::string_view name) {
                const auto found = std::ranges::find_if(entry.document.nodes,
                                                        [&](const auto& node) { return node.name == name; });
                return found == entry.document.nodes.end() ? nullptr : &*found;
            };
            const auto* body = named("WindowBody");
            const auto* dialogue = named("Dialogue");
            suite.Expect(body && dialogue, "the stock HUD has its window body and dialogue", "");
            if (!body || !dialogue) return;
            const auto alpha = [](const std::string& hex) {
                return hex.size() == 9 ? std::stoi(hex.substr(7, 2), nullptr, 16) : 255;
            };
            suite.Expect(alpha(body->appearance.backgroundColor) >= 0xCC &&
                             (!body->appearance.gradientColor ||
                              alpha(*body->appearance.gradientColor) >= 0xCC),
                         "the window body darkens the picture to at most a fifth of its brightness",
                         body->appearance.backgroundColor);
            suite.Expect(dialogue->layout.y >= body->layout.y, "the dialogue sits on the window body", "");
            suite.Expect(dialogue->runtimeProperties.contains("textShadowColor"),
                         "the dialogue has a soft shadow", "");
        }
    });

    suite.Run("UiDataPathsTakeNamesInAnyLanguage", [&] {
        px::ui::ObservableViewModel model;
        suite.Expect(static_cast<bool>(model.Define("vars.所持品.items", px::Variant(px::VariantArray{}))),
                     "a Chinese or Japanese variable name is a UI data path", "");
        suite.Expect(static_cast<bool>(model.Define("strings.1st", px::Variant(std::string{}))),
                     "a name may start with a digit", "");
        suite.Expect(!static_cast<bool>(model.Define("vars..x", px::Variant(std::string{}))), "an empty segment is not", "");
        suite.Expect(!static_cast<bool>(model.Define("vars.a b", px::Variant(std::string{}))), "a space is not", "");
    });

    return suite.Finish();
}
