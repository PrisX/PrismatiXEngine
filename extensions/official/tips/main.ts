// TIPS and character profiles: a glossary the Story unlocks as it goes, and
// profile pages that grow as it reveals more.
//
// Everything is described in Content/Tips/tips.json (format PrismatiXTips):
// categories, entries (a title, a text, an optional picture) and profiles
// (a name, a portrait, facts). [tips.unlock entry=…] and
// [profile.reveal character=… fact=…] unlock them for the player: the
// unlocks are player-global (ctx.state.defineGlobal), kept across saves,
// loads, rollback and new games like the gallery's, and each new one is
// announced in the HUD (ctx.ui.notify). The `tips` screen lists the
// categories, the entries (locked ones as ？？？, unread ones marked NEW) and
// the selected entry or profile; [link=tips:<id>] in a line opens it there.
import {createPrismatiXContext, defineAction, defineCommand} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

type Localized = string | Readonly<Record<string, string>>;

interface TipsCategory {
  readonly id: string;
  readonly name: Localized;
}

interface TipsEntry {
  readonly id: string;
  readonly category: string;
  readonly title: Localized;
  readonly text: Localized;
  /** A picture beside the text, beside tips.json or a project path (Assets/…). */
  readonly picture?: string;
}

interface ProfileFact {
  readonly id: string;
  readonly label: Localized;
  readonly text: Localized;
  /** Known as soon as the profile is: shown from the first [profile.reveal]. */
  readonly open?: boolean;
}

interface Profile {
  readonly id: string;
  readonly name: Localized;
  /** The category the profile is listed in (default "people"). */
  readonly category?: string;
  /** A tall picture of the character: beside tips.json, or a sprite's path (Assets/…). */
  readonly portrait?: string;
  /** One line under the name: "2-A, the class representative". */
  readonly caption?: Localized;
  readonly facts: readonly ProfileFact[];
}

interface TipsDocument {
  readonly format: "PrismatiXTips";
  readonly categories: readonly TipsCategory[];
  readonly entries?: readonly TipsEntry[];
  readonly profiles?: readonly Profile[];
}

const glossaryPath = "Content/Tips/tips.json";

/** A picture named in tips.json: beside it, or a project path (Assets/…). */
function resolvePicture(path: string): string {
  return /^(?:Assets|Content|Characters)\//u.test(path) ? path : `Content/Tips/${path}`;
}

interface Words {
  readonly heading: string; readonly newEntry: string; readonly newProfile: string; readonly profileUpdated: string;
  readonly locked: string; readonly unknown: string; readonly close: string;
  readonly empty: string; readonly emptyCategory: string; readonly page: string;
}

/** The words the screen and notices show, in the player's language. */
const words: Readonly<Record<string, Words>> = {
  "zh-TW": {heading: "TIPS", newEntry: "TIPS 解鎖：", newProfile: "新的人物檔案：", profileUpdated: "人物檔案更新：",
    locked: "？？？", unknown: "尚未得知", close: "返回", empty: "選擇左側的項目來閱讀。",
    emptyCategory: "這個分類還沒有解鎖的項目。", page: "頁"},
  "zh-CN": {heading: "TIPS", newEntry: "TIPS 解锁：", newProfile: "新的人物档案：", profileUpdated: "人物档案更新：",
    locked: "？？？", unknown: "尚未得知", close: "返回", empty: "选择左侧的项目来阅读。",
    emptyCategory: "这个分类还没有解锁的项目。", page: "页"},
  ja: {heading: "TIPS", newEntry: "TIPS 解放：", newProfile: "人物紹介 追加：", profileUpdated: "人物紹介 更新：",
    locked: "？？？", unknown: "まだ分からない", close: "戻る", empty: "左の項目を選ぶと読めます。",
    emptyCategory: "この分類で解放された項目はまだありません。", page: "ページ"},
  en: {heading: "TIPS", newEntry: "New TIPS: ", newProfile: "New profile: ", profileUpdated: "Profile updated: ",
    locked: "???", unknown: "Not known yet", close: "Back", empty: "Pick an entry on the left to read it.",
    emptyCategory: "Nothing in this category is unlocked yet.", page: "page"},
};

// Player-global: every save and new game shares them, like gallery unlocks.
const unlocked = ctx.state.defineGlobal<string[]>("unlocked", {initial: []});
const read = ctx.state.defineGlobal<string[]>("read", {initial: []});
/** Profile id -> the facts revealed so far (present once the page is open). */
const profiles = ctx.state.defineGlobal<Record<string, string[]>>("profiles", {initial: {}});
/** Profile id -> how many facts the player has read (more is unread). */
const profilesRead = ctx.state.defineGlobal<Record<string, number>>("profilesRead", {initial: {}});

let language = ctx.settings.get().language;
let documentCache: TipsDocument | null | undefined;
// What the screen shows: not saved (a browsing position, not story state).
let category = "";
let selected = "";
let page = 0;

const pageSize = 11;

function wordsFor(): Words {
  if (words[language]) return words[language]!;
  if (language.startsWith("zh")) return /hans|cn|sg/iu.test(language) ? words["zh-CN"]! : words["zh-TW"]!;
  return words[language.split("-")[0] ?? ""] ?? words["en"]!;
}

function pick(value: Localized | undefined, fallback = ""): string {
  if (value === undefined) return fallback;
  if (typeof value === "string") return value;
  const base = language.split("-")[0] ?? language;
  const chinese = language.startsWith("zh") ? (/hans|cn|sg/iu.test(language) ? "zh-CN" : "zh-TW") : "";
  return value[language] ?? value[chinese] ?? value[base] ?? value["en"] ?? Object.values(value)[0] ?? fallback;
}

function glossary(): TipsDocument | null {
  if (documentCache !== undefined) return documentCache;
  if (!ctx.assets.exists(glossaryPath)) {
    ctx.log.error(`${glossaryPath} is missing: write it and add "resourceIncludes": ["Content/Tips"] to prismatix.json`);
    documentCache = null;
    return null;
  }
  const value = JSON.parse(ctx.assets.readText(glossaryPath)) as TipsDocument;
  if (value?.format !== "PrismatiXTips" || !Array.isArray(value.categories))
    throw new TypeError(`${glossaryPath} is not a PrismatiXTips document (format, categories, entries, profiles)`);
  documentCache = value;
  return value;
}

const entryOf = (id: string) => glossary()?.entries?.find((entry) => entry.id === id);
const profileOf = (id: string) => glossary()?.profiles?.find((profile) => profile.id === id);

/** Every item of a category in the file's order: entries, then profiles. */
function itemsOf(categoryId: string): {readonly id: string; readonly profile: boolean}[] {
  const document = glossary();
  if (!document) return [];
  return [
    ...(document.profiles ?? []).filter((profile) => (profile.category ?? "people") === categoryId)
      .map((profile) => ({id: profile.id, profile: true})),
    ...(document.entries ?? []).filter((entry) => entry.category === categoryId)
      .map((entry) => ({id: entry.id, profile: false})),
  ];
}

const isOpen = (item: {readonly id: string; readonly profile: boolean}) =>
  item.profile ? profiles.get()[item.id] !== undefined : unlocked.get().includes(item.id);

function isUnread(item: {readonly id: string; readonly profile: boolean}): boolean {
  if (!isOpen(item)) return false;
  if (!item.profile) return !read.get().includes(item.id);
  return knownFacts(profileOf(item.id)).length > (profilesRead.get()[item.id] ?? 0);
}

function knownFacts(profile: Profile | undefined): ProfileFact[] {
  if (!profile) return [];
  const revealed = profiles.get()[profile.id];
  if (revealed === undefined) return [];
  return profile.facts.filter((fact) => fact.open === true || revealed.includes(fact.id));
}

function markRead(id: string): void {
  if (profileOf(id)) {
    const known = knownFacts(profileOf(id)).length;
    if ((profilesRead.get()[id] ?? 0) < known) profilesRead.update((current) => ({...current, [id]: known}));
  } else if (entryOf(id) && !read.get().includes(id)) {
    read.update((current) => [...current, id]);
  }
}

/** Rough text width in layout pixels, for laying out the facts' rows. */
function estimateWidth(text: string, size: number): number {
  let width = 0;
  for (const char of text) width += /[ᄀ-ᅟ⺀-꓏가-힣豈-﫿︰-﹏＀-｠￠-￦]/u.test(char)
    ? size : size * 0.56;
  return width;
}

function linesFor(text: string, size: number, width: number): number {
  return text.split("\n").reduce((total, line) => total + Math.max(1, Math.ceil(estimateWidth(line, size) / width)), 0);
}

/**
 * A rectangle of the screen's 1920 x 1080 design in the game's pixels: the
 * build scales the screen to the game's resolution, and these with it.
 */
function rect(x: number, y: number, width: number, height: number) {
  const screen = ctx.renderer.logicalSize();
  const sx = screen.w / 1920;
  const sy = screen.h / 1080;
  return {x: Math.round(x * sx), y: Math.round(y * sy), width: Math.round(width * sx), height: Math.round(height * sy)};
}

/** Publishes everything the screen shows from the unlocks and the selection. */
function publish(): void {
  const document = glossary();
  const text = wordsFor();
  ctx.ui.setData("ext.tips.heading", text.heading);
  ctx.ui.setData("ext.tips.closeText", text.close);
  if (!document) return;
  if (!document.categories.some((item) => item.id === category)) category = document.categories[0]?.id ?? "";

  // Category tabs, a column on the left.
  ctx.ui.setData("ext.tips.categories", document.categories.map((item, index) => {
    const items = itemsOf(item.id);
    const open = items.filter(isOpen).length;
    return {key: item.id, text: pick(item.name, item.id), count: `${open} / ${items.length}`,
      unread: items.some(isUnread), selected: item.id === category,
      rect: rect(0, index * 76, 330, 64)};
  }));

  // The category's entries, a page at a time; locked ones keep their place.
  const items = itemsOf(category);
  const pages = Math.max(1, Math.ceil(items.length / pageSize));
  page = Math.min(Math.max(0, page), pages - 1);
  ctx.ui.setData("ext.tips.entries", items.slice(page * pageSize, (page + 1) * pageSize).map((item, index) => {
    const open = isOpen(item);
    const title = item.profile ? pick(profileOf(item.id)?.name, item.id) : pick(entryOf(item.id)?.title, item.id);
    return {key: item.id, text: open ? title : text.locked, enabled: open, unread: isUnread(item),
      selected: item.id === selected, rect: rect(0, index * 66, 420, 58)};
  }));
  ctx.ui.setData("ext.tips.hasPages", pages > 1);
  ctx.ui.setData("ext.tips.pageText", `${page + 1} / ${pages}`);
  ctx.ui.setData("ext.tips.emptyCategory", items.some(isOpen) ? "" : text.emptyCategory);

  // The selected entry or profile.
  const entry = entryOf(selected);
  const profile = profileOf(selected);
  const shown = (entry && unlocked.get().includes(entry.id)) || (profile && profiles.get()[profile.id] !== undefined);
  ctx.ui.setData("ext.tips.hasSelection", Boolean(shown));
  ctx.ui.setData("ext.tips.emptyText", shown ? "" : text.empty);
  ctx.ui.setData("ext.tips.isProfile", Boolean(shown && profile));
  ctx.ui.setData("ext.tips.isEntry", Boolean(shown && entry));
  const categoryName = pick(document.categories.find((item) => item.id === (profile?.category ?? entry?.category ??
    (profile ? "people" : "")))?.name, "");
  ctx.ui.setData("ext.tips.categoryName", shown ? categoryName : "");
  if (shown && entry) {
    ctx.ui.setData("ext.tips.title", pick(entry.title, entry.id));
    ctx.ui.setData("ext.tips.body", pick(entry.text));
    ctx.ui.setData("ext.tips.picture", entry.picture ? resolvePicture(entry.picture) : "");
    ctx.ui.setData("ext.tips.hasPicture", entry.picture !== undefined);
    ctx.ui.setData("ext.tips.noPicture", entry.picture === undefined);
  } else {
    ctx.ui.setData("ext.tips.hasPicture", false);
    ctx.ui.setData("ext.tips.noPicture", false);
    ctx.ui.setData("ext.tips.body", "");
    ctx.ui.setData("ext.tips.picture", "");
  }
  if (shown && profile) {
    ctx.ui.setData("ext.tips.title", pick(profile.name, profile.id));
    ctx.ui.setData("ext.tips.caption", pick(profile.caption));
    ctx.ui.setData("ext.tips.portrait", profile.portrait ? resolvePicture(profile.portrait) : "");
    ctx.ui.setData("ext.tips.hasPortrait", profile.portrait !== undefined);
    // Each fact a row: its label in a column, its text wrapped beside it;
    // facts not revealed yet keep their row, unreadable.
    const known = new Set(knownFacts(profile).map((fact) => fact.id));
    let y = 0;
    ctx.ui.setData("ext.tips.facts", profile.facts.map((fact) => {
      const open = known.has(fact.id);
      const value = open ? pick(fact.text) : text.unknown;
      const lines = Math.max(1, linesFor(value, 26, 470));
      const row = {key: fact.id, label: open ? pick(fact.label, fact.id) : text.locked, text: value, known: open,
        unknown: !open, rect: rect(0, y, 480, 36 + lines * 38)};
      y += 36 + lines * 38 + 22;
      return row;
    }));
  } else {
    ctx.ui.setData("ext.tips.caption", "");
    ctx.ui.setData("ext.tips.portrait", "");
    ctx.ui.setData("ext.tips.hasPortrait", false);
    ctx.ui.setData("ext.tips.facts", []);
  }
  if (!shown && !entry && !profile) ctx.ui.setData("ext.tips.title", "");
}

function show(id: string): void {
  const document = glossary();
  if (!document) return;
  const entry = entryOf(id);
  const profile = profileOf(id);
  if (entry && unlocked.get().includes(id)) category = entry.category;
  else if (profile && profiles.get()[id] !== undefined) category = profile.category ?? "people";
  else return;
  selected = id;
  page = Math.floor(Math.max(0, itemsOf(category).findIndex((item) => item.id === id)) / pageSize);
  markRead(id);
}

function open(entry?: string): void {
  // What the screen shows when it opens has been read.
  if (entry) show(entry);
  else if (selected !== "") markRead(selected);
  publish();
  ctx.ui.showModal("tips", {preset: "fade", durationSeconds: 0.25});
}

// Unlocks in a row (three [tips.unlock] before the next line) share one
// notice, sent once the Story has gone on: "TIPS 解鎖：蒼月、星見坂".
const pendingNotices: {prefix: string; names: string[]}[] = [];
function announce(prefix: string, name: string): void {
  const last = pendingNotices.at(-1);
  if (last?.prefix === prefix) {
    if (!last.names.includes(name)) last.names.push(name);
  } else pendingNotices.push({prefix, names: [name]});
}
ctx.frame.onUpdate(() => {
  if (pendingNotices.length === 0) return;
  const separator = language.startsWith("zh") || language.startsWith("ja") ? "、" : ", ";
  ctx.ui.notify(pendingNotices.map((notice) => `${notice.prefix}${notice.names.join(separator)}`).join("　"),
    {seconds: 3.5});
  pendingNotices.length = 0;
});

defineCommand("tips.unlock", ({entry, notify}) => {
  const found = entryOf(entry);
  if (!found) throw new RangeError(`${glossaryPath} has no entry "${entry}"`);
  if (unlocked.get().includes(entry)) return;
  unlocked.update((current) => [...current, entry]);
  if (notify) announce(wordsFor().newEntry, pick(found.title, entry));
  publish();
});

defineCommand("profile.reveal", ({character, fact, notify}) => {
  const profile = profileOf(character);
  if (!profile) throw new RangeError(`${glossaryPath} has no profile "${character}"`);
  if (fact !== undefined && !profile.facts.some((item) => item.id === fact))
    throw new RangeError(`the profile "${character}" has no fact "${fact}"`);
  const current = profiles.get()[character];
  const isNew = current === undefined;
  if (!isNew && (fact === undefined || current.includes(fact))) return;
  profiles.update((all) => ({...all, [character]: [...(all[character] ?? []), ...(fact === undefined ? [] : [fact])]}));
  if (notify) {
    const text = wordsFor();
    announce(isNew ? text.newProfile : text.profileUpdated, pick(profile.name, character));
  }
  publish();
});

defineCommand("tips.open", ({entry}) => open(entry));
defineAction("tips.browse", () => open());

defineAction("tips.category", ({id}) => {
  if (category === id) return;
  category = id;
  page = 0;
  publish();
});

defineAction("tips.select", ({id}) => {
  show(id);
  publish();
});

defineAction("tips.page", ({delta}) => {
  page += delta;
  publish();
});

// [link=tips:蒼月] in a line: the Player opens the `tips` screen; show the entry.
ctx.events.on("text.link", ({kind, value}) => {
  if (kind !== "tips") return;
  show(value);
  publish();
});

ctx.settings.observe((settings) => {
  if (settings.language === language) return;
  language = settings.language;
  publish();
});

ctx.events.on("engine.ready", () => publish());
ctx.events.on("state.restored", () => publish());
