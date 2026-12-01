#pragma once

// The Player's own wording (notices, stock screen labels) in the languages it
// ships, chosen by the active locale's language. A project's locale `strings`
// with the same key replace it (PlayerApp::PlayerText).

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace px::player {

namespace builtin_text {

enum Language : std::size_t { kEnglish, kTraditionalChinese, kSimplifiedChinese, kJapanese, kLanguages };

struct BuiltinText {
    std::string_view key;
    std::array<std::string_view, kLanguages> text;
};

// en, zh-TW, zh-CN, ja.
constexpr BuiltinText kTexts[] = {
    {"player.saveUpdated",
     {"The game was updated after this save. Parts of the scene may look different.",
      "遊戲在這份存檔之後更新過，部分畫面可能會不一樣。",
      "游戏在这份存档之后更新过，部分画面可能会不一样。",
      "このセーブの後にゲームが更新されました。場面の一部が変わっている場合があります。"}},
    {"player.saveResumedEarlier",
     {"The game was updated after this save. The story picks up a little earlier.",
      "遊戲在這份存檔之後更新過，故事將從稍早一點的地方繼續。",
      "游戏在这份存档之后更新过，故事将从稍早一点的地方继续。",
      "このセーブの後にゲームが更新されました。少し前の場面から再開します。"}},
    {"player.saveRestoredPrevious",
     {"This save was damaged, so its previous version was loaded.",
      "這份存檔已損毀，已改為讀取前一個版本。",
      "这份存档已损坏，已改为读取上一个版本。",
      "このセーブデータは壊れていたため、ひとつ前のデータを読み込みました。"}},
    {"player.profileRestoredPrevious",
     {"Your game progress was damaged, so its previous version was loaded.",
      "遊戲進度資料已損毀，已改為讀取前一個版本。",
      "游戏进度数据已损坏，已改为读取上一个版本。",
      "進行状況のデータが壊れていたため、ひとつ前のデータを読み込みました。"}},
    {"player.gallery.lockedTitle", {"???", "？？？", "？？？", "？？？"}},
    {"player.gallery.unlocked", {"Unlocked", "已解鎖", "已解锁", "解放済み"}},
    {"player.gallery.locked", {"Locked", "尚未解鎖", "尚未解锁", "未解放"}},
    {"player.save.untitled", {"Untitled", "未命名章節", "未命名章节", "無題"}},
    {"player.backlog.choice", {"▶ Choice", "▶ 選擇", "▶ 选择", "▶ 選択肢"}},
    {"player.backlog.replayVoice",
     {"♪ Replay voice", "♪ 點擊重播語音", "♪ 点击重播语音", "♪ ボイスを再生"}},
    {"player.settings.preview",
     {"Text appears at this speed, and auto mode waits this long at the end of a line.",
      "文字以這個速度出現，自動模式會在句尾停留這麼久。",
      "文字以这个速度出现，自动模式会在句尾停留这么久。",
      "文字はこの速さで表示され、オートモードでは文末でこれだけ待ちます。"}},
};

inline std::string Lower(std::string_view value) {
    std::string result(value);
    std::ranges::transform(result, result.begin(),
                           [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::ranges::replace(result, '_', '-');
    return result;
}

// The language of a BCP 47 tag, as CLDR reads Chinese: the script subtag
// wins (zh-Hant-*, Traditional; zh-Hans-*, Simplified, even zh-Hans-TW),
// then the region (TW, HK, MO Traditional; CN, SG and the rest Simplified),
// and the old Windows names zh-CHT and zh-CHS. Plain zh is Simplified, ja is
// Japanese, and anything else reads English.
inline Language LanguageOf(const std::string_view locale) {
    const std::string tag = Lower(locale);
    std::vector<std::string_view> parts;
    for (std::size_t start = 0; start <= tag.size();) {
        const std::size_t end = std::min(tag.find('-', start), tag.size());
        parts.emplace_back(std::string_view(tag).substr(start, end - start));
        start = end + 1;
    }
    if (parts.empty()) return kEnglish;
    if (parts.front() == "ja") return kJapanese;
    if (parts.front() != "zh") return kEnglish;
    for (std::size_t index = 1; index < parts.size(); ++index) {
        if (parts[index] == "hant" || parts[index] == "cht") return kTraditionalChinese;
        if (parts[index] == "hans" || parts[index] == "chs") return kSimplifiedChinese;
    }
    for (std::size_t index = 1; index < parts.size(); ++index)
        if (parts[index] == "tw" || parts[index] == "hk" || parts[index] == "mo") return kTraditionalChinese;
    return kSimplifiedChinese;
}

}  // namespace builtin_text

// The Player's own wording for `key` in the language of `locale` (zh-TW,
// zh-CN, ja, else English); empty for a key it has none for.
inline std::string_view BuiltinPlayerText(const std::string_view key, const std::string_view locale) {
    using namespace builtin_text;
    for (const auto& entry : kTexts)
        if (entry.key == key) return entry.text[LanguageOf(locale)];
    return {};
}

}  // namespace px::player
