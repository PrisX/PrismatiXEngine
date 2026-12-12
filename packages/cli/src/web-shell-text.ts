// The words of a Web export's page around the game (templates/web): the
// welcome screen before the game starts, the Web options panel and the
// page's own messages. The game's screens are the game's; these are the
// page's, in the game's language: English, Traditional or Simplified Chinese,
// or Japanese, else English.

export type WebShellText = Readonly<Record<WebShellTextKey, string>>;

export type WebShellTextKey =
  | "loading" | "startHint" | "start" | "download" | "resume" | "options" | "fullscreen" | "update"
  | "exportSaves" | "importSaves" | "importNote" | "licences" | "engineSource" | "fribidiSource" | "canvas"
  | "controls" | "aborted" | "manifestFailed" | "incompatible" | "noWebGpu" | "needsServiceWorker"
  | "noServiceWorker" | "persistFailed" | "ended" | "restart" | "endedCode" | "downloading" | "downloaded"
  | "downloadIncomplete" | "savesTooLarge" | "savesOtherGame" | "savePathInvalid" | "saveIdentity";

const english: WebShellText = {
  loading: "Loading the game…",
  startHint: "Press Play to turn the sound on. The game downloads as you play.",
  start: "Play",
  download: "Download the whole game to play offline",
  resume: "Click to continue",
  options: "Web options",
  fullscreen: "Full screen",
  update: "Update the game and reload",
  exportSaves: "Export saves",
  importSaves: "Import saves",
  importNote: "Importing reloads the game.",
  licences: "Open-source licences",
  engineSource: "Engine source",
  fribidiSource: "FriBidi source",
  canvas: "Game screen",
  controls: "Game controls",
  aborted: "The game stopped: {reason}",
  manifestFailed: "The game's information could not be loaded ({status})",
  incompatible: "This page cannot read this web build's format",
  noWebGpu: "This game's web version uses WebGPU, which this browser cannot use. Open it in a browser with WebGPU.",
  needsServiceWorker: "This browser needs a Service Worker to play this game's videos",
  noServiceWorker: "Offline play and updates are not available in this browser; the game plays as usual.",
  persistFailed: "Settings and progress could not be saved",
  ended: "The game has ended; start it again before using saves",
  restart: "Start again",
  endedCode: "The game ended with error code {code}",
  downloading: "Downloading {percent}%",
  downloaded: "The whole game is saved for offline play.",
  downloadIncomplete: "The offline download did not finish.",
  savesTooLarge: "The save file is larger than 128 MiB",
  savesOtherGame: "These saves belong to another game or another format",
  savePathInvalid: "A save in the file has a path that is not allowed",
  saveIdentity: "The saves' game identity does not match this game",
};

const traditionalChinese: WebShellText = {
  loading: "載入遊戲資訊…",
  startHint: "點擊開始啟用聲音。遊戲內容會隨遊玩下載。",
  start: "開始遊玩",
  download: "下載完整遊戲供離線遊玩",
  resume: "點擊繼續播放",
  options: "Web 選項",
  fullscreen: "全螢幕",
  update: "更新遊戲並重新載入",
  exportSaves: "匯出存檔",
  importSaves: "匯入存檔",
  importNote: "匯入後會重新載入遊戲。",
  licences: "開源授權",
  engineSource: "引擎原始碼",
  fribidiSource: "FriBidi 原始碼",
  canvas: "遊戲畫面",
  controls: "遊戲控制項",
  aborted: "遊戲執行中止：{reason}",
  manifestFailed: "無法載入遊戲資訊 ({status})",
  incompatible: "不相容的 Web 匯出格式",
  noWebGpu: "此遊戲的網頁版使用 WebGPU，但這個瀏覽器無法使用 WebGPU。請改用支援 WebGPU 的瀏覽器。",
  needsServiceWorker: "此瀏覽器需要 Service Worker 才能播放遊戲影片",
  noServiceWorker: "這個瀏覽器無法離線遊玩或更新；遊戲仍可照常遊玩。",
  persistFailed: "無法儲存目前的設定與進度",
  ended: "遊戲已結束，請重新開始後再操作存檔",
  restart: "重新開始",
  endedCode: "遊戲結束，錯誤代碼 {code}",
  downloading: "下載 {percent}%",
  downloaded: "完整遊戲已儲存，可離線遊玩。",
  downloadIncomplete: "離線下載尚未完成。",
  savesTooLarge: "存檔檔案超過 128 MiB",
  savesOtherGame: "存檔屬於不同遊戲或格式不相容",
  savePathInvalid: "存檔路徑不合法",
  saveIdentity: "存檔資料識別與此遊戲不符",
};

const simplifiedChinese: WebShellText = {
  loading: "正在载入游戏信息…",
  startHint: "点击开始以启用声音。游戏内容会随游玩下载。",
  start: "开始游戏",
  download: "下载完整游戏以离线游玩",
  resume: "点击继续播放",
  options: "网页选项",
  fullscreen: "全屏",
  update: "更新游戏并重新载入",
  exportSaves: "导出存档",
  importSaves: "导入存档",
  importNote: "导入后会重新载入游戏。",
  licences: "开源许可",
  engineSource: "引擎源代码",
  fribidiSource: "FriBidi 源代码",
  canvas: "游戏画面",
  controls: "游戏控件",
  aborted: "游戏已中止：{reason}",
  manifestFailed: "无法载入游戏信息 ({status})",
  incompatible: "不兼容的网页导出格式",
  noWebGpu: "此游戏的网页版使用 WebGPU，但这个浏览器无法使用 WebGPU。请改用支持 WebGPU 的浏览器。",
  needsServiceWorker: "此浏览器需要 Service Worker 才能播放游戏视频",
  noServiceWorker: "这个浏览器无法离线游玩或更新；游戏仍可正常游玩。",
  persistFailed: "无法保存当前的设置与进度",
  ended: "游戏已结束，请重新开始后再操作存档",
  restart: "重新开始",
  endedCode: "游戏结束，错误代码 {code}",
  downloading: "下载 {percent}%",
  downloaded: "完整游戏已保存，可离线游玩。",
  downloadIncomplete: "离线下载尚未完成。",
  savesTooLarge: "存档文件超过 128 MiB",
  savesOtherGame: "存档属于其他游戏或格式不兼容",
  savePathInvalid: "存档路径不合法",
  saveIdentity: "存档的游戏标识与此游戏不符",
};

const japanese: WebShellText = {
  loading: "ゲーム情報を読み込んでいます…",
  startHint: "「プレイ」を押すとサウンドが有効になります。ゲームは遊びながらダウンロードされます。",
  start: "プレイ",
  download: "オフライン用にゲーム全体をダウンロード",
  resume: "クリックして再開",
  options: "Web オプション",
  fullscreen: "全画面",
  update: "ゲームを更新して再読み込み",
  exportSaves: "セーブを書き出す",
  importSaves: "セーブを読み込む",
  importNote: "読み込むとゲームを再読み込みします。",
  licences: "オープンソースライセンス",
  engineSource: "エンジンのソース",
  fribidiSource: "FriBidi のソース",
  canvas: "ゲーム画面",
  controls: "ゲームの操作",
  aborted: "ゲームが停止しました：{reason}",
  manifestFailed: "ゲーム情報を読み込めませんでした ({status})",
  incompatible: "この Web 版の形式はこのページでは読めません",
  noWebGpu: "このゲームの Web 版は WebGPU を使いますが、このブラウザーでは使えません。WebGPU に対応したブラウザーで開いてください。",
  needsServiceWorker: "このゲームの動画を再生するには Service Worker が必要です",
  noServiceWorker: "このブラウザーではオフラインプレイと更新を使えません。ゲームは通常どおり遊べます。",
  persistFailed: "設定と進行状況を保存できませんでした",
  ended: "ゲームが終了しました。セーブを操作する前にもう一度始めてください",
  restart: "もう一度始める",
  endedCode: "ゲームがエラーコード {code} で終了しました",
  downloading: "ダウンロード中 {percent}%",
  downloaded: "ゲーム全体を保存しました。オフラインで遊べます。",
  downloadIncomplete: "オフライン用のダウンロードが完了していません。",
  savesTooLarge: "セーブファイルが 128 MiB を超えています",
  savesOtherGame: "このセーブは別のゲームのもの、または形式が異なります",
  savePathInvalid: "ファイル内のセーブのパスが不正です",
  saveIdentity: "セーブのゲーム識別子がこのゲームと一致しません",
};

/** The page's words for a game locale (BCP 47), and the language they are in. */
export function webShellText(locale: string | undefined): {readonly lang: string; readonly text: WebShellText} {
  const value = (locale ?? "").toLowerCase();
  if (/^zh-(?:hant|tw|hk|mo)\b/u.test(value)) return {lang: "zh-Hant", text: traditionalChinese};
  if (/^zh\b/u.test(value)) return {lang: "zh-Hans", text: simplifiedChinese};
  if (/^ja\b/u.test(value)) return {lang: "ja", text: japanese};
  return {lang: "en", text: english};
}

const escapeHtml = (value: string): string => value.replaceAll("&", "&amp;").replaceAll("<", "&lt;")
  .replaceAll(">", "&gt;").replaceAll("\"", "&quot;");

/**
 * The export's index.html from the template: `{{key}}` is a text of the
 * page, `{{title}}` the game's title, `{{lang}}` its language and `{{icon}}`
 * the icon link (empty without an icon).
 */
export function renderWebIndex(template: string, fields: {readonly title: string; readonly locale: string | undefined;
  readonly icon?: string}): string {
  const {text} = webShellText(fields.locale);
  return template.replace(/\{\{(\w+)\}\}/gu, (whole, key: string) => {
    if (key === "title") return escapeHtml(fields.title);
    if (key === "lang") return escapeHtml(fields.locale && fields.locale !== "und" ? fields.locale : webShellText(fields.locale).lang);
    if (key === "icon") return fields.icon === undefined ? "" : `<link rel="icon" href="./${escapeHtml(fields.icon)}">`;
    const value = (text as Record<string, string>)[key];
    if (value === undefined) throw new Error(`The Web page template names an unknown text: ${whole}`);
    return escapeHtml(value);
  });
}
