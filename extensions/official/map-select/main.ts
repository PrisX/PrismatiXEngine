// Map select: the next choice is shown as places on a picture map.
//
// [map.open map=Content/Maps/town/town.map.json] arms the map; the choice
// after it is drawn on the map instead of as bars: each option whose jump
// target (`- 學校 -> school`) a spot of the map names becomes a hotspot at
// that spot, with the option's text as its name. The Story keeps deciding
// everything: an option hidden by its condition is not on the map, one
// written `else disabled` is a locked place with its reason, and picking a
// place is picking the option (saves, rollback and skip work as for any
// choice). Options no spot names are listed beside the map, so none is lost.
import {createPrismatiXContext, defineCommand, type ChoiceModel} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

type Localized = string | Readonly<Record<string, string>>;

interface MapSpot {
  readonly target: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  /** Shown instead of the option's text. */
  readonly name?: Localized;
}

interface MapDocument {
  readonly format: "PrismatiXMap";
  readonly picture: string;
  /** The picture's own size, which spot coordinates are in (1920 x 1080 when left out). */
  readonly width?: number;
  readonly height?: number;
  readonly title?: Localized;
  readonly spots: readonly MapSpot[];
}

/** The words the map screen shows, in the player's language. */
const words: Readonly<Record<string, {readonly hint: string; readonly locked: string; readonly other: string}>> = {
  "zh-TW": {hint: "選擇要去的地方", locked: "尚未開放", other: "其他"},
  "zh-CN": {hint: "选择要去的地方", locked: "尚未开放", other: "其他"},
  ja: {hint: "行き先を選んでください", locked: "まだ行けない", other: "その他"},
  en: {hint: "Choose where to go", locked: "Not yet", other: "Elsewhere"},
};

const armed = ctx.state.define<{readonly map: string} | null>("map.armed", {initial: null, version: 1});
let shown = false;
let language = ctx.settings.get().language;

function pick(value: Localized | undefined, fallback: string): string {
  if (value === undefined) return fallback;
  if (typeof value === "string") return value;
  const base = language.split("-")[0] ?? language;
  return value[language] ?? value[base] ?? value["en"] ?? Object.values(value)[0] ?? fallback;
}

function wordsFor(): {readonly hint: string; readonly locked: string; readonly other: string} {
  if (words[language]) return words[language]!;
  if (language.startsWith("zh")) return /hans|cn|sg/iu.test(language) ? words["zh-CN"]! : words["zh-TW"]!;
  return words[language.split("-")[0] ?? ""] ?? words["en"]!;
}

function folderOf(path: string): string {
  const slash = path.lastIndexOf("/");
  return slash < 0 ? "" : path.slice(0, slash + 1);
}

function readMap(path: string): MapDocument {
  const value = JSON.parse(ctx.assets.readText(path)) as MapDocument;
  if (value?.format !== "PrismatiXMap" || typeof value.picture !== "string" || !Array.isArray(value.spots))
    throw new TypeError(`${path} is not a PrismatiXMap document (format, picture and spots)`);
  return value;
}

/** A label as a choice names it: `scene:label`, `*label` or `label`. */
function labelOf(target: string): string {
  const bare = target.startsWith("*") ? target.slice(1) : target;
  const colon = bare.lastIndexOf(":");
  return colon < 0 ? bare : bare.slice(colon + 1);
}

function publish(choices: readonly ChoiceModel[]): void {
  const state = armed.get();
  if (state === null) return;
  const map = readMap(state.map);
  const text = wordsFor();
  const placed: Record<string, unknown>[] = [];
  const others: Record<string, unknown>[] = [];
  // The picture fills the screen; places scale with it.
  const screen = ctx.renderer.logicalSize();
  const sx = screen.w / (map.width ?? 1920);
  const sy = screen.h / (map.height ?? 1080);
  for (const choice of choices) {
    const spot = map.spots.find((item) => labelOf(item.target) === labelOf(choice.label ?? choice.target));
    const item = {
      key: choice.index,
      text: spot ? pick(spot.name, choice.text) : choice.text,
      enabled: !choice.disabled,
      disabled: choice.disabled,
      reason: choice.disabled ? (choice.reason || text.locked) : "",
    };
    if (spot) placed.push({...item, rect: {x: Math.round(spot.x * sx), y: Math.round(spot.y * sy),
      width: Math.round(spot.width * sx), height: Math.round(spot.height * sy)}});
    else others.push(item);
  }
  // Options without a place: a row centred along the bottom of the screen.
  const width = Math.min(360, Math.floor((screen.w - 96) / Math.max(1, others.length)) - 16);
  const rowWidth = others.length * (width + 16) - 16;
  const placedOthers = others.map((item, index) => ({...item, rect: {
    x: Math.round((screen.w - rowWidth) / 2 + index * (width + 16)), y: screen.h - 56 - 36, width, height: 56}}));
  ctx.ui.setData("ext.map.picture", `${folderOf(state.map)}${map.picture}`);
  ctx.ui.setData("ext.map.title", pick(map.title, ""));
  ctx.ui.setData("ext.map.hint", text.hint);
  ctx.ui.setData("ext.map.otherTitle", text.other);
  ctx.ui.setData("ext.map.spots", placed);
  ctx.ui.setData("ext.map.others", placedOthers);
  ctx.ui.setData("ext.map.hasOthers", others.length > 0);
}

function update(choices: readonly ChoiceModel[]): void {
  if (armed.get() === null) return;
  if (choices.length === 0) {
    // The choice was answered (or rolled back): the map goes with it.
    if (shown) ctx.ui.closeModal({preset: "fade", durationSeconds: 0.25});
    shown = false;
    armed.set(null);
    return;
  }
  publish(choices);
  if (!shown) shown = ctx.ui.showModal("map", {preset: "fade", durationSeconds: 0.35});
}

defineCommand("map.open", ({map}) => {
  readMap(map.path);
  armed.set({map: map.path});
  shown = false;
  const choices = ctx.session.choices();
  if (choices.length > 0) update(choices);
});

defineCommand("map.close", () => {
  if (shown) ctx.ui.closeModal();
  shown = false;
  armed.set(null);
});

ctx.session.observeChoices(update);
ctx.settings.observe((settings) => {
  if (settings.language === language) return;
  language = settings.language;
  if (armed.get() !== null) publish(ctx.session.choices());
});
