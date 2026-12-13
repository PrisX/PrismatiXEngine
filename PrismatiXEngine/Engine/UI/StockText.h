#pragma once

// The stock screens' words (BuiltinUiPackage kStockTextKeys) in the
// languages the engine ships: English, Traditional and Simplified Chinese
// and Japanese, chosen by the locale's language. The Player lets a project's
// locale string `ui.<key>` replace any of them.

#include "Engine/Text/LanguageTag.h"

#include <array>
#include <string_view>

namespace px::ui {

struct StockTextEntry {
    std::string_view key;
    // en, zh-TW, zh-CN, ja.
    std::array<std::string_view, language::kLanguages> text;
};

inline constexpr StockTextEntry kStockTexts[] = {
    {"title.start", {"New Game", "開始遊戲", "开始游戏", "はじめから"}},
    {"title.continue", {"Continue", "繼續遊戲", "继续游戏", "つづきから"}},
    {"title.load", {"Load", "讀取進度", "读取进度", "ロード"}},
    {"title.gallery", {"Gallery", "CG 鑑賞", "CG 鉴赏", "CGモード"}},
    {"title.settings", {"Settings", "設定", "设置", "コンフィグ"}},
    {"title.quit", {"Quit", "結束遊戲", "退出游戏", "終了"}},
    {"backlog.title", {"History", "對話紀錄", "对话记录", "バックログ"}},
    {"save.title", {"Save", "存檔", "存档", "セーブ"}},
    {"load.title", {"Load", "讀取", "读取", "ロード"}},
    {"gallery.title", {"Gallery", "CG 鑑賞", "CG 鉴赏", "CGモード"}},
    {"back", {"Back", "返回", "返回", "戻る"}},
    {"settings.title", {"Settings", "設定", "设置", "コンフィグ"}},
    {"settings.soundText", {"Sound and text", "聲音與文字", "声音与文字", "サウンドとテキスト"}},
    {"settings.bgm", {"Music", "音樂", "音乐", "BGM"}},
    {"settings.se", {"Sound effects", "音效", "音效", "効果音"}},
    {"settings.voice", {"Voice", "語音", "语音", "ボイス"}},
    {"settings.textSpeed", {"Text speed", "文字速度", "文字速度", "文字速度"}},
    {"settings.textScale", {"Text size", "文字大小", "文字大小", "文字サイズ"}},
    {"settings.display", {"Display and accessibility", "顯示與輔助", "显示与辅助", "表示とアクセシビリティ"}},
    {"settings.language", {"Language", "語言 / Language", "语言 / Language", "言語 / Language"}},
    {"settings.skipRead", {"Skip only text already read", "只跳過已讀文字", "只跳过已读文字", "既読のみスキップ"}},
    {"settings.fullscreen", {"Full screen", "全螢幕", "全屏", "フルスクリーン"}},
    {"settings.highContrast", {"High contrast", "高對比", "高对比度", "ハイコントラスト"}},
    {"settings.reducedMotion", {"Reduce motion", "減少動態效果", "减少动态效果", "動きを減らす"}},
    {"settings.selfVoicing", {"Read text aloud", "朗讀文字", "朗读文字", "テキストの読み上げ"}},
    {"settings.timedChoices", {"Time limits on choices", "限時選項", "限时选项", "選択肢の制限時間"}},
    {"settings.done", {"Done", "完成", "完成", "閉じる"}},
    {"input.cancel", {"Cancel", "取消", "取消", "キャンセル"}},
    {"input.ok", {"OK", "確定", "确定", "決定"}},
    {"hud.auto", {"Auto", "自動", "自动", "オート"}},
    {"hud.skip", {"Skip", "快進", "快进", "スキップ"}},
    {"hud.log", {"Log", "紀錄", "记录", "ログ"}},
    {"hud.quickSave", {"Q.Save", "快存", "快存", "Qセーブ"}},
    {"hud.quickLoad", {"Q.Load", "快讀", "快读", "Qロード"}},
    {"hud.save", {"Save", "存檔", "存档", "セーブ"}},
    {"hud.load", {"Load", "讀檔", "读档", "ロード"}},
    {"hud.config", {"Config", "設定", "设置", "設定"}},
    {"hud.hide", {"Hide", "隱藏", "隐藏", "非表示"}},
    // What a quick save or load says once it is done (GalgameUI::ShowSaveNotice).
    {"hud.quickSaved", {"Quick saved", "已快速存檔", "已快速存档", "クイックセーブしました"}},
    {"hud.quickLoaded", {"Quick loaded", "已讀取快速存檔", "已读取快速存档", "クイックロードしました"}},
    {"hud.noQuickSave", {"No quick save yet", "還沒有快速存檔", "还没有快速存档", "クイックセーブがありません"}},
    {"hud.saveFailed", {"Could not save", "無法存檔", "无法存档", "セーブできませんでした"}},
    {"hud.loadFailed", {"Could not load", "無法讀取存檔", "无法读取存档", "ロードできませんでした"}},
    {"save.empty", {"Empty", "空白", "空白", "NO DATA"}},
    // The stock Save and Load screens' slot tags, delete mode and questions.
    {"save.quick", {"QUICK", "快速", "快速", "QUICK"}},
    {"save.auto", {"AUTO", "自動", "自动", "AUTO"}},
    {"save.delete", {"Delete", "刪除", "删除", "削除"}},
    {"save.deleteHint", {"Choose a save to delete", "選擇要刪除的存檔", "选择要删除的存档",
                         "削除するデータを選んでください"}},
    {"save.overwriteAsk", {"Save over this save?", "要覆蓋這個存檔嗎？", "要覆盖这个存档吗？",
                           "このデータに上書きしますか？"}},
    {"save.overwrite", {"Save over", "覆蓋", "覆盖", "上書き"}},
    {"save.deleteAsk", {"Delete this save? This cannot be undone.", "要刪除這個存檔嗎？刪除後無法復原。",
                        "要删除这个存档吗？删除后无法恢复。", "このデータを削除しますか？元には戻せません。"}},
    {"licenses.title", {"Licenses", "授權資訊", "授权信息", "ライセンス"}},
    // Export logs (logs.export): the settings button, what it says once the
    // file is saved, and the offer after a crash on the title screen.
    {"logs.export", {"Export logs", "匯出記錄檔", "导出日志", "ログを書き出す"}},
    {"logs.saved", {"Saved a report you can send to the developer:", "已儲存可寄給開發者的報告：",
                    "已保存可发送给开发者的报告：", "開発者に送れるレポートを保存しました："}},
    {"logs.failed", {"The report could not be saved.", "無法儲存報告。", "无法保存报告。", "レポートを保存できませんでした。"}},
    {"crash.message", {"The game closed unexpectedly last time. You can save a report to send to the developer.",
                       "上次遊戲意外關閉。可以儲存一份報告寄給開發者。",
                       "上次游戏意外关闭。可以保存一份报告发送给开发者。",
                       "前回、ゲームが予期せず終了しました。開発者に送るレポートを保存できます。"}},
    {"crash.save", {"Save report", "儲存報告", "保存报告", "レポートを保存"}},
    {"crash.dismiss", {"Not now", "略過", "忽略", "閉じる"}},
};

// The stock screens' word `key` in the language of `locale`; empty for an unknown key.
inline std::string_view StockText(const std::string_view key, const std::string_view locale) {
    for (const auto& entry : kStockTexts)
        if (entry.key == key) return entry.text[language::LanguageOf(locale)];
    return {};
}

}  // namespace px::ui
