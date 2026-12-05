#pragma once

// The Player's own wording (notices, stock screen labels) in the languages it
// ships, chosen by the active locale's language. A project's locale `strings`
// with the same key replace it (PlayerApp::PlayerText).

#include "Engine/Text/LanguageTag.h"
#include "Engine/UI/StockText.h"

#include <array>
#include <string>
#include <string_view>

namespace px::player {

namespace builtin_text {

using Language = px::language::Language;
using px::language::kEnglish;
using px::language::kJapanese;
using px::language::kLanguages;
using px::language::kSimplifiedChinese;
using px::language::kTraditionalChinese;
using px::language::LanguageOf;
using px::language::Lower;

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
    {"player.save.untitled", {"Saved game", "存檔", "存档", "セーブデータ"}},
    {"player.backlog.choice", {"▶ Choice", "▶ 選擇", "▶ 选择", "▶ 選択肢"}},
    {"player.backlog.replayVoice",
     {"♪ Replay voice", "♪ 點擊重播語音", "♪ 点击重播语音", "♪ ボイスを再生"}},
    {"player.settings.preview",
     {"Text appears at this speed, and auto mode waits this long at the end of a line.",
      "文字以這個速度出現，自動模式會在句尾停留這麼久。",
      "文字以这个速度出现，自动模式会在句尾停留这么久。",
      "文字はこの速さで表示され、オートモードでは文末でこれだけ待ちます。"}},
    {"player.webLinkBlocked",
     {"This link opens a web page, which this game does not allow.",
      "這個連結會開啟網頁，但這款遊戲不允許開啟網頁。",
      "这个链接会打开网页，但这款游戏不允许打开网页。",
      "このリンクはウェブページを開きますが、このゲームでは開けません。"}},
    {"player.licenses.none",
     {"This copy has no Notices folder: the licence texts are added when the game is packed.",
      "這份遊戲沒有 Notices 資料夾：授權條款會在打包遊戲時加入。",
      "这份游戏没有 Notices 文件夹：许可条款会在打包游戏时加入。",
      "このゲームには Notices フォルダーがありません。ライセンス文はゲームのパッケージ時に追加されます。"}},
    {"player.webLinkOpened",
     {"Opened in your browser.", "已在瀏覽器中開啟。", "已在浏览器中打开。", "ブラウザで開きました。"}},
};

}  // namespace builtin_text

// The Player's own wording for `key` in the language of `locale` (zh-TW,
// zh-CN, ja, else English), the stock screens' words included (ui.<key>);
// empty for a key it has none for.
inline std::string_view BuiltinPlayerText(const std::string_view key, const std::string_view locale) {
    using namespace builtin_text;
    for (const auto& entry : kTexts)
        if (entry.key == key) return entry.text[LanguageOf(locale)];
    if (key.starts_with("ui.")) return ui::StockText(key.substr(3), locale);
    return {};
}

// What a language list shows for `locale`: 繁體中文, 简体中文, 日本語, English...
inline std::string LanguageDisplayName(const std::string_view locale) { return px::language::DisplayName(locale); }

}  // namespace px::player
