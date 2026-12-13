// Phone messages: a chat app on the player's phone, written as ordinary
// Story lines.
//
// [phone.open thread=shirone] shows the phone (a story overlay: the Story
// keeps running beneath it). Until [phone.close], every line becomes part
// of the thread: a contact's lines (by the speaker names in
// Content/Phone/phone.json) arrive after a typing indicator that lasts as
// long as the line's text takes to appear, the player's own lines and the
// options they pick are sent, and narration is shown beside the phone. A
// [choice] is offered as replies at the bottom of the phone; after
// [phone.reply var=返事] the picked reply's number goes into that variable.
// Messages are taken from the backlog by its sequence numbers and kept per
// thread in saved state (ctx.state), so saves, loads and rollback give back
// exactly the history the player had at that line, and lines keep their
// voice, skip, auto and backlog entries as usual.
import {createPrismatiXContext, defineAction, defineCommand, type BacklogEntryModel, type ChoiceModel,
  type DialogueModel} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

type Localized = string | Readonly<Record<string, string>>;

interface Contact {
  readonly id: string;
  readonly name: Localized;
  /** The speaker names whose lines are this contact's messages (the name in each language by default). */
  readonly speakers?: readonly string[];
  readonly status?: Localized;
}

interface Group {
  readonly id: string;
  readonly name: Localized;
  readonly members: readonly string[];
}

interface PhoneDocument {
  readonly format: "PrismatiXPhone";
  /** The player: whose lines are sent. */
  readonly me: {readonly speakers: readonly string[]};
  readonly contacts: readonly Contact[];
  readonly groups?: readonly Group[];
}

interface Message {
  readonly seq: number;
  readonly kind: "in" | "out";
  /** The contact who sent it ("" for the player). */
  readonly from: string;
  readonly text: string;
  readonly time: string;
}

interface PhoneState {
  /** The thread on screen, or null while the phone is put away. */
  readonly open: string | null;
  readonly clock: string;
  /** The last backlog sequence looked at. */
  readonly last: number;
  readonly threads: Readonly<Record<string, readonly Message[]>>;
  /** [phone.reply var=…]: the variable the next reply's number goes into. */
  readonly replyVar: string | null;
}

const phonePath = "Content/Phone/phone.json";
const historyLimit = 300;

interface Words {
  readonly read: string; readonly composer: string; readonly reply: string; readonly online: string;
  readonly members: (count: number) => string;
}
const words: Readonly<Record<string, Words>> = {
  "zh-TW": {read: "已讀", composer: "輸入訊息", reply: "選擇回覆", online: "線上", members: (n) => `${n} 位成員`},
  "zh-CN": {read: "已读", composer: "输入消息", reply: "选择回复", online: "在线", members: (n) => `${n} 位成员`},
  ja: {read: "既読", composer: "メッセージを入力", reply: "返信を選ぶ", online: "オンライン", members: (n) => `メンバー ${n} 人`},
  en: {read: "Read", composer: "Message", reply: "Choose a reply", online: "Online", members: (n) => `${n} members`},
};

const state = ctx.state.define<PhoneState>("phone", {
  initial: {open: null, clock: "", last: 0, threads: {}, replyVar: null},
});

let language = ctx.settings.get().language;
let documentCache: PhoneDocument | null | undefined;
let dialogue: DialogueModel = ctx.session.dialogue();
let choices: readonly ChoiceModel[] = ctx.session.choices();
let latestSequence = 0;
let shownTyping = false;
let dots = 0;
let dotSeconds = 0;

ctx.ui.defineOverlay("phone");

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

function phoneDocument(): PhoneDocument | null {
  if (documentCache !== undefined) return documentCache;
  if (!ctx.assets.exists(phonePath)) {
    ctx.log.error(`${phonePath} is missing: write it and add "resourceIncludes": ["Content/Phone"] to prismatix.json`);
    documentCache = null;
    return null;
  }
  const value = JSON.parse(ctx.assets.readText(phonePath)) as PhoneDocument;
  if (value?.format !== "PrismatiXPhone" || !Array.isArray(value.contacts) || !Array.isArray(value.me?.speakers))
    throw new TypeError(`${phonePath} is not a PrismatiXPhone document (format, me.speakers, contacts)`);
  documentCache = value;
  return value;
}

const contactOf = (id: string) => phoneDocument()?.contacts.find((contact) => contact.id === id);
const groupOf = (id: string) => phoneDocument()?.groups?.find((group) => group.id === id);

function speakersOf(contact: Contact): readonly string[] {
  if (contact.speakers !== undefined) return contact.speakers;
  return typeof contact.name === "string" ? [contact.name] : Object.values(contact.name);
}

/** The contacts whose lines are messages in a thread: the contact, or the group's members. */
function membersOf(thread: string): Contact[] {
  const group = groupOf(thread);
  const ids = group ? group.members : [thread];
  return ids.map(contactOf).filter((contact): contact is Contact => contact !== undefined);
}

/** Who a line's speaker is in the open thread: "me", a contact id, or null (not a message). */
function senderOf(thread: string, speaker: string): string | null {
  const document = phoneDocument();
  if (!document || speaker === "") return null;
  if (document.me.speakers.includes(speaker)) return "";
  return membersOf(thread).find((contact) => speakersOf(contact).includes(speaker))?.id ?? null;
}

// ---- Laying out the thread ------------------------------------------------

// The screen is designed at 1920 x 1080; the phone's screen starts at
// (714, 38) and is 492 x 1004. Rectangles are published in game pixels.
const screenWidth = 492;
const listTop = 146;
const fontSize = 25;
const lineHeight = 35;
const textWidth = 330;

function scale(): {readonly sx: number; readonly sy: number} {
  const size = ctx.renderer.logicalSize();
  return {sx: size.w / 1920, sy: size.h / 1080};
}

function rect(x: number, y: number, width: number, height: number) {
  const {sx, sy} = scale();
  return {x: Math.round(x * sx), y: Math.round(y * sy), width: Math.round(width * sx), height: Math.round(height * sy)};
}

const wide = /[ᄀ-ᅟ⺀-꓏가-힣豈-﫿︰-﹏＀-｠￠-￦]/u;

function charWidth(char: string): number {
  return wide.test(char) ? fontSize : char === " " ? fontSize * 0.3 : fontSize * 0.56;
}

/** The text broken into lines that fit a bubble: Chinese and Japanese by character, other scripts by word. */
function wrap(text: string): string[] {
  const lines: string[] = [];
  for (const paragraph of text.split("\n")) {
    const tokens = paragraph.match(/[ᄀ-ᅟ⺀-꓏가-힣豈-﫿︰-﹏＀-｠￠-￦]|\s+|[^\sᄀ-ᅟ⺀-꓏가-힣豈-﫿︰-﹏＀-｠￠-￦]+/gu) ?? [""];
    let line = "";
    let width = 0;
    for (const token of tokens) {
      const tokenWidth = [...token].reduce((total, char) => total + charWidth(char), 0);
      // A line never starts with closing punctuation (。、」！…): the
      // character before it goes down with it.
      if (width + tokenWidth > textWidth && noLineStart.test(token) && [...line].length > 1) {
        const chars = [...line];
        const carried = chars.pop()!;
        lines.push(chars.join("").trimEnd());
        line = carried + token;
        width = widthOf(line);
        continue;
      }
      if (width + tokenWidth > textWidth && line.trim() !== "" && !noLineStart.test(token)) {
        lines.push(line.trimEnd());
        line = /^\s+$/u.test(token) ? "" : token;
        width = /^\s+$/u.test(token) ? 0 : tokenWidth;
        continue;
      }
      line += token;
      width += tokenWidth;
    }
    lines.push(line.trimEnd());
  }
  return lines;
}

const noLineStart = /^[。、，．・：；？！）」』】〉》〕ー…‥〜!?,.:;)\]}]+$/u;

function widthOf(line: string): number {
  return [...line].reduce((total, char) => total + charWidth(char), 0);
}

interface Row {
  readonly key: string;
  readonly height: number;
  readonly item: (y: number) => Record<string, unknown>;
}

function rowsFor(thread: string, messages: readonly Message[], typing: boolean): Row[] {
  const group = groupOf(thread) !== undefined;
  const text = wordsFor();
  const rows: Row[] = [];
  let previous: Message | undefined;
  messages.forEach((message, index) => {
    const lines = wrap(message.text);
    const width = Math.min(textWidth, Math.max(...lines.map(widthOf), fontSize)) + 36;
    const height = lines.length * lineHeight + 22;
    const showSender = group && message.kind === "in" && (previous?.kind !== "in" || previous.from !== message.from);
    const gap = previous === undefined ? 0 : previous.kind === message.kind && previous.from === message.from ? 10 : 20;
    const top = gap + (showSender ? 30 : 0);
    const isLastTyping = typing && index === messages.length - 1 && message.kind === "in";
    const bubbleWidth = isLastTyping ? 100 : width;
    const bubbleHeight = isLastTyping ? 56 : height;
    previous = message;
    rows.push({
      key: `m${message.seq}`,
      height: top + bubbleHeight,
      item: (y) => ({
        key: `m${message.seq}`,
        incoming: message.kind === "in" && !isLastTyping,
        outgoing: message.kind === "out",
        typing: isLastTyping,
        text: lines.join("\n"),
        time: isLastTyping ? "" : message.time,
        readMark: message.kind === "out" ? text.read : "",
        sender: showSender ? pick(contactOf(message.from)?.name, message.from) : "",
        showSender,
        rect: rect(message.kind === "out" ? screenWidth - 18 - bubbleWidth : 18, y + top, bubbleWidth, bubbleHeight),
      }),
    });
  });
  return rows;
}

/** Everything the phone screen shows, from the saved state and the Story's line and choice. */
function publish(): void {
  const current = state.get();
  const text = wordsFor();
  ctx.ui.setData("ext.phone.composer", text.composer);
  const thread = current.open;
  if (thread === null) return;
  const group = groupOf(thread);
  const contact = contactOf(thread);
  const name = pick(group?.name ?? contact?.name, thread);
  ctx.ui.setData("ext.phone.name", name);
  ctx.ui.setData("ext.phone.initial", [...name][0] ?? "");
  ctx.ui.setData("ext.phone.status", group ? text.members(group.members.length) : pick(contact?.status, text.online));
  ctx.ui.setData("ext.phone.clock", current.clock);

  // Replies: the choice's options, stacked up from the bottom of the phone.
  const replies = choices.map((choice) => ({key: choice.index, text: choice.text, enabled: !choice.disabled,
    reason: choice.reason}));
  const repliesTop = 1004 - 30 - replies.length * 70 + 10;
  ctx.ui.setData("ext.phone.replies", replies.map((reply, index) => ({...reply,
    rect: rect(16, repliesTop + index * 70, screenWidth - 32, 60)})));
  ctx.ui.setData("ext.phone.hasReplies", replies.length > 0);
  ctx.ui.setData("ext.phone.noReplies", replies.length === 0);
  ctx.ui.setData("ext.phone.replyHeadingItems", replies.length === 0 ? [] :
    [{key: "heading", text: text.reply, rect: rect(16, repliesTop - 38, screenWidth - 32, 28)}]);

  // The thread: the newest messages that fit above the composer or replies.
  const bottom = replies.length > 0 ? repliesTop - 46 : 920;
  const messages = current.threads[thread] ?? [];
  const typing = isTyping(messages);
  shownTyping = typing;
  const rows = rowsFor(thread, messages, typing);
  const shown: Row[] = [];
  let used = 0;
  for (let index = rows.length - 1; index >= 0; index -= 1) {
    const row = rows[index]!;
    if (used + row.height > bottom - listTop - 8 && shown.length > 0) break;
    shown.unshift(row);
    used += row.height;
  }
  let y = bottom - 8 - used;
  const items = shown.map((row) => {
    const item = row.item(y);
    y += row.height;
    return item;
  });
  ctx.ui.setData("ext.phone.messages", items.filter((item) => item.typing !== true));
  typingItem = items.find((item) => item.typing === true) ?? null;
  publishCaption();
  publishDots();
}

/** A contact's line still appearing: its bubble is the typing indicator until it is complete. */
function isTyping(messages: readonly Message[]): boolean {
  const last = messages.at(-1);
  return last !== undefined && last.kind === "in" && last.seq === latestSequence && dialogue.active &&
    !dialogue.finished;
}

/** A line that is no message (narration, someone in the room) is shown beside the phone. */
function publishCaption(): void {
  const current = state.get();
  const thread = current.open;
  const caption = thread !== null && dialogue.active && senderOf(thread, dialogue.speaker) === null;
  ctx.ui.setData("ext.phone.hasCaption", caption);
  ctx.ui.setData("ext.phone.caption", caption ? dialogue.displayText : "");
  ctx.ui.setData("ext.phone.captionName", caption ? dialogue.speaker : "");
  ctx.ui.setData("ext.phone.hasCaptionName", caption && dialogue.speaker !== "");
  ctx.ui.setData("ext.phone.captionOnly", caption && dialogue.speaker === "");
}

let typingItem: Record<string, unknown> | null = null;

function publishDots(): void {
  ctx.ui.setData("ext.phone.typing", typingItem === null ? [] :
    [{...typingItem, key: "typing", dots: ["●  ·  ·", "·  ●  ·", "·  ·  ●"][dots % 3]!}]);
}

// ---- Following the Story --------------------------------------------------

/** Adds the lines after the last one looked at to the open thread. */
function take(entries: readonly BacklogEntryModel[]): void {
  const current = state.get();
  const newest = entries.at(-1)?.sequence ?? 0;
  latestSequence = newest;
  if (newest === current.last) return;
  if (newest < current.last) {
    // Never after a load or rollback (the state comes back with the
    // backlog); a backlog cleared some other way starts the count again.
    state.set({...current, last: newest});
    return;
  }
  const thread = current.open;
  const added: Message[] = [];
  if (thread !== null) {
    for (const entry of entries) {
      if (entry.sequence <= current.last) continue;
      const sender = entry.isChoice ? "" : senderOf(thread, entry.speaker);
      if (sender === null) continue;
      added.push({seq: entry.sequence, kind: sender === "" ? "out" : "in", from: sender, text: entry.text,
        time: current.clock});
    }
  }
  state.set({...current, last: newest, threads: added.length === 0 || thread === null ? current.threads : {
    ...current.threads, [thread]: [...current.threads[thread] ?? [], ...added].slice(-historyLimit)}});
}

/** Takes what the Story did in this same step (a reply and the lines after it) before the phone changes. */
const catchUp = () => take(ctx.backlog.entries());

ctx.backlog.observe((entries) => {
  take(entries);
  if (state.get().open !== null) publish();
});

ctx.session.observeDialogue((model) => {
  dialogue = model;
  if (state.get().open === null) return;
  if (isTyping(state.get().threads[state.get().open!] ?? []) !== shownTyping) publish();
  else publishCaption();
});

ctx.session.observeChoices((models) => {
  choices = models;
  if (state.get().open !== null) publish();
});

// The typing indicator's dots.
ctx.frame.onUpdate((delta) => {
  if (!shownTyping) return;
  dotSeconds += delta;
  if (dotSeconds < 0.3) return;
  dotSeconds = 0;
  dots += 1;
  publishDots();
});

defineCommand("phone.open", ({thread, time}) => {
  const document = phoneDocument();
  if (document && !contactOf(thread) && !groupOf(thread))
    throw new RangeError(`${phonePath} has no contact or group "${thread}"`);
  catchUp();
  const current = state.get();
  const wasOpen = current.open !== null;
  // Lines before the phone came out are not messages (catchUp looked at them).
  state.set({...current, open: thread, clock: time ?? current.clock});
  publish();
  if (!wasOpen) ctx.ui.showModal("phone", {preset: "fade", durationSeconds: 0.3});
});

defineCommand("phone.close", () => {
  catchUp();
  const current = state.get();
  if (current.open === null) return;
  state.set({...current, open: null, replyVar: null});
  ctx.ui.closeModal({preset: "fade", durationSeconds: 0.3});
});

defineCommand("phone.time", ({time}) => {
  catchUp();
  state.set({...state.get(), clock: time});
  if (state.get().open !== null) publish();
});

defineCommand("phone.reply", ({var: variable}) => {
  state.set({...state.get(), replyVar: variable});
});

defineAction("phone.answer", ({index}) => {
  const choice = choices.find((item) => item.index === index);
  if (!choice || choice.disabled) return;
  const current = state.get();
  if (current.replyVar !== null) ctx.variables.set(current.replyVar, choices.indexOf(choice) + 1);
  state.set({...current, replyVar: null});
  ctx.session.selectChoice(index);
  catchUp();
  if (state.get().open !== null) publish();
});

ctx.settings.observe((settings) => {
  if (settings.language === language) return;
  language = settings.language;
  if (state.get().open !== null) publish();
});

ctx.events.on("state.restored", () => {
  latestSequence = ctx.backlog.entries().at(-1)?.sequence ?? 0;
  dialogue = ctx.session.dialogue();
  choices = ctx.session.choices();
  publish();
});
ctx.events.on("engine.ready", () => publish());
