// UI slots: named places on a screen where an extension (manifest `slots`)
// or the project (`uiSlots` in prismatix.json) adds controls of its own,
// each a screen whose root's controls go into the place
// (docs/ui-reference.md, UI slots). The Player finds a place by the node
// named `slot:<place>` on the screen; the stock screens have the places
// below, and a screen of the project's own may name any place.

/** A slot: "<screen route>.<place>", such as "hud.quick-menu". @experimental */
export const uiSlotPattern = /^[a-z][a-z0-9]*(?:[._-][a-z0-9]+)*\.[a-z][a-z0-9]*(?:-[a-z0-9]+)*$/u;

/** One slot of the stock screens, labelled in the editor languages. @experimental */
export interface StockUiSlot {
  /** "<route>.<place>" as a manifest's `slots` and `uiSlots` name it. */
  readonly id: string;
  readonly route: string;
  /** The name of the node the controls go into: "slot:<place>". */
  readonly container: string;
  /** "row" (controls side by side, growing towards the start) or "column". */
  readonly direction: "row" | "column";
  readonly labels: Readonly<Record<"zh-TW" | "zh-CN" | "ja" | "en", string>>;
  readonly descriptions: Readonly<Record<"zh-TW" | "zh-CN" | "ja" | "en", string>>;
}

/** The stock screens' slots (Engine/UI/BuiltinUiPackage.cpp). @experimental */
export const stockUiSlots: readonly StockUiSlot[] = [
  {id: "hud.quick-menu", route: "hud", container: "slot:quick-menu", direction: "row",
    labels: {"zh-TW": "快捷選單", "zh-CN": "快捷菜单", ja: "クイックメニュー", en: "Quick menu"},
    descriptions: {"zh-TW": "對話框的快捷選單列，接在「自動」左邊。", "zh-CN": "对话框的快捷菜单栏，接在“自动”左边。",
      ja: "メッセージ枠のクイックメニューの列、「オート」の左。", en: "The message window's quick menu row, left of Auto."}},
  {id: "hud.corner", route: "hud", container: "slot:corner", direction: "row",
    labels: {"zh-TW": "畫面右上角", "zh-CN": "画面右上角", ja: "画面右上", en: "Top right corner"},
    descriptions: {"zh-TW": "遊戲中一直顯示在右上角，例如手機或地圖按鈕。", "zh-CN": "游戏中一直显示在右上角，例如手机或地图按钮。",
      ja: "プレイ中ずっと右上に出るもの（スマホや地図のボタンなど）。", en: "Always on screen at the top right while playing, such as a phone or map button."}},
  {id: "title.menu", route: "title", container: "slot:menu", direction: "column",
    labels: {"zh-TW": "標題選單", "zh-CN": "标题菜单", ja: "タイトルメニュー", en: "Title menu"},
    descriptions: {"zh-TW": "標題畫面的選單，接在「結束」下面。", "zh-CN": "标题画面的菜单，接在“退出”下面。",
      ja: "タイトル画面のメニュー、「終了」の下。", en: "The title screen's menu, under Quit."}},
  {id: "settings.extra", route: "settings", container: "slot:extra", direction: "column",
    labels: {"zh-TW": "設定：其他", "zh-CN": "设置：其他", ja: "設定：その他", en: "Settings: more"},
    descriptions: {"zh-TW": "設定畫面左邊，滑桿下面的空間。", "zh-CN": "设置画面左边，滑块下面的空间。",
      ja: "設定画面の左、スライダーの下。", en: "On the settings screen, under the sliders on the left."}},
];
