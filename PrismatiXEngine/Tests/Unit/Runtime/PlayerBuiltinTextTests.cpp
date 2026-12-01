#include "Applications/Player/PlayerBuiltinText.h"
#include "Applications/Player/PlayerLocaleText.h"
#include "Tests/TestSupport/TestHarness.h"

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

    return suite.Finish();
}
