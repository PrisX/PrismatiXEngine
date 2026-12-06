import {createHash} from "node:crypto";

import {isStoryName, type StoryAssetCategory} from "@prisx/prismatix-authoring-sdk";

import {assignmentLine, ExpressionError, ExpressionWriter, parseForeignAssignment, parseForeignExpression, storyNameSpelling,
  type ExpressionNode, type ForeignAssignment, type NameMapper, type VariableTable} from "../foreign/expression.js";
import {escapeText, storyColor, textLine, token as quote, type Speaker} from "../foreign/prose.js";
import {lastStoryLine, leaves, RegionReader} from "../foreign/flow.js";
import {labelName} from "../foreign/project.js";
import type {ImportReport} from "../foreign/report.js";
import type {KagImportConfig} from "./config.js";
import {flowKey, type KagFile, type KagFlow} from "./flow.js";
import type {KagMedia, KagMediaKind} from "./media.js";
import {attribute, textAttribute, where, type KagAttribute, type KagLocation, type KagMacro, type KagToken} from "./parser.js";

/**
 * Translates KAG3 tokens into Story lines.
 *
 * KAG draws on a front and a back page of layers: scripts prepare the back
 * page (`[backlay]`, `[image page=back]`) and reveal it with `[trans]`. Story
 * stages changes without their own fades and reveals them with
 * `[transition]`, so back-page changes are held until the `[trans]` that
 * shows them and then written with `transition=none` before it. Front-page
 * changes show at once, as in KAG.
 *
 * Text collects until a click wait (`[l]`, `[p]`) and becomes one Story
 * line; commands met inside the text run just before that line. Macros are
 * expanded where they are called. Script blocks, unknown tags and
 * expressions with no Story equivalent stay in the Story as comments and are
 * counted in the report.
 */

export interface KagSpeakers {
  /** Display name -> alias, for characters the import writes. */
  readonly aliases: Map<string, string>;
  /** alias -> display name. */
  readonly names: Map<string, string>;
  /** alias -> expression -> data-folder image path. */
  readonly expressions: Map<string, Map<string, string>>;
}

export interface KagContext {
  readonly config: KagImportConfig;
  readonly report: ImportReport;
  readonly table: VariableTable;
  readonly media: KagMedia;
  /** Lowercased file name (and path) -> file. */
  readonly files: ReadonlyMap<string, KagFile>;
  /** scene -> KAG label -> Story label. */
  readonly labels: ReadonlyMap<string, ReadonlyMap<string, string>>;
  readonly macros: ReadonlyMap<string, KagMacro>;
  readonly screen: readonly [number, number];
  readonly speakers: KagSpeakers;
  /** The first pass only learns variable types and media; its lines are discarded. */
  readonly collecting: boolean;
  /**
   * Story variable -> each KAG name read as it (`f.ＨＰ` and `f.HP` are both
   * `f_HP`: Story reads names in NFKC), with where it was first used.
   */
  readonly spellings: Map<string, Map<string, string>>;
  /** KAG names renamed because another KAG name reads as the same Story variable (kagVariableRenames). */
  readonly renames: ReadonlyMap<string, string>;
  /** Which labels Story runs as subroutines (kag/flow.ts). */
  readonly flow: KagFlow;
}

interface FontState { size?: number; color?: string; bold?: boolean; italic?: boolean }

interface ChoiceOption {
  readonly text: string;
  readonly target?: string;
  readonly storage?: string;
  readonly exp?: string;
  readonly cond?: string;
  /** The open [if] branches the link was in, as one Story condition. */
  readonly context?: string;
  readonly at: KagLocation;
}

/** An open [if] (or [ignore], or a macro call with cond=): its branch's condition and those of the branches before it. */
interface OpenCondition {
  current: string | undefined;
  readonly previous: string[];
}

/** A condition as one operand of &&: bracketed when it holds || (which binds looser). */
function conjunct(condition: string): string {
  return condition.includes("||") ? `(${condition})` : condition;
}

/** A condition negated: `!name`, or `!(...)`. */
function negate(condition: string): string {
  return /^[\p{L}\p{N}_.]+$/u.test(condition) ? `!${condition}` : `!(${condition})`;
}

interface LayerState {
  storage?: string;
  path?: string;
  visible?: boolean;
  x?: number;
  y?: number;
  opacity?: number;
  /** A sprite rule turned the layer into this character. */
  sprite?: {alias: string; expression: string};
  /** The character this layer last put on stage (KAG layers keep their place). */
  placed?: string;
}

/** Tags that only shape text; `cond=` on them is not honoured. */
const inlineTags = new Set(["r", "l", "p", "ruby", "font", "resetfont", "emb", "ch", "hch", "nowait", "endnowait",
  "graph", "endlink", "deffont", "style", "defstyle", "locate", "indent", "endindent", "delay"]);

/** Tags with nothing a Story needs to reproduce; kept as comments. */
const ignoredTags = new Set(["title", "history", "hr", "showhistory", "rclick", "clickskip", "cancelskip",
  "cancelautomode", "autowc", "laycount", "current", "defstyle", "style", "locate", "indent", "endindent",
  "nextskip", "startanchor", "record", "locksnapshot", "unlocksnapshot", "mappfont", "loadplugin", "locklink",
  "unlocklink", "disablestore", "store", "erasebookmark", "checkbox", "deffont", "wc", "ct", "resetwait",
  "inlinescript", "stopmove", "stopquake", "stoptrans", "stopse", "openvideo", "preparevideo", "video",
  "cancelvideoevent", "cancelvideosegloop", "wl", "wf", "wb", "ws", "wv", "wm", "wa", "unlocksnapshot"]);

const positions: Readonly<Record<string, number>> = {
  l: 0.2, left: 0.2, lc: 0.3, left_center: 0.3, c: 0.5, center: 0.5, rc: 0.7, right_center: 0.7, r: 0.8, right: 0.8,
};
const storyPositions: Readonly<Record<string, string>> = {
  l: "left", left: "left", lc: "center-left", left_center: "center-left", c: "center", center: "center",
  rc: "center-right", right_center: "center-right", r: "right", right: "right",
};

function number(value: string | undefined): number | undefined {
  if (value === undefined || value.trim() === "") return undefined;
  const parsed = Number(value);
  return Number.isFinite(parsed) ? parsed : undefined;
}

function ms(value: number): string { return `${Math.max(0, Math.round(value))}ms`; }

export function kagSpeakerAlias(name: string, config: KagImportConfig): string {
  const configured = config.speakers.get(name);
  if (configured !== undefined) return configured;
  if (/^[A-Za-z][A-Za-z0-9_]*$/u.test(name)) return name.toLowerCase();
  // Aliases are names in any language: `湊` stays `湊`.
  const spelled = name.normalize("NFC");
  if (isStoryName(spelled) && !/[.-]/u.test(spelled)) return spelled;
  return `chara-${createHash("sha1").update(name, "utf8").digest("hex").slice(0, 8)}`;
}

/** How the message on screen stands: whether the next text goes on in it after an [l]. */
interface MessageState {
  readonly continuing: boolean;
  readonly pageHasLine: boolean;
  readonly lineSpeaker: string | undefined;
  readonly pageSpeaker: Speaker | undefined;
}

export class KagConverter {
  private readonly writer: ExpressionWriter;
  private file!: KagFile;
  private out: string[] = [];
  private segment = "";
  private closers: string[] = [];
  private held: string[] = [];
  private voice: string | undefined;
  private font: FontState = {};
  private ruby: string | undefined;
  private pageSpeaker: Speaker | undefined;
  private pageHasLine = false;
  /** An [l] ended the last line of the page: the next text goes on in its message. */
  private continuing = false;
  /** Who spoke the page's last line (an alias, or undefined for narration). */
  private lineSpeaker: string | undefined;
  private link: {text: string; token: KagToken & {kind: "tag"}} | undefined;
  private options: ChoiceOption[] = [];
  private back: string[] = [];
  private transitionIndex: number | undefined;
  private layers = new Map<number, LayerState>();
  private nvl = false;
  private noWait = false;
  private guard: string | undefined;
  private lastQuake = 0;
  private depth = 0;
  /** The tokens of the file and where the converter is in them (to look at what follows an [l]). */
  private tokens: readonly KagToken[] = [];
  private tokenIndex = 0;
  /**
   * Open [if]s: how the message stood when each opened, and how each branch
   * so far left it. Each branch starts from where the [if] did; after
   * [endif] the text goes on in the message only when every branch says so.
   */
  private branches: {readonly start: MessageState; readonly ends: MessageState[]}[] = [];
  /** Open conditions around the current token: a link inside them is shown only while they hold. */
  private conditions: OpenCondition[] = [];
  /** Where the current token is (for the report). */
  private location = "";
  /** The speaker a TyranoScript `#name` line set: it speaks until the next `#` line. */
  private lineSpeakerName: Speaker | undefined;
  /** The subroutine whose lines are being written (kag/flow.ts), where its label is, and how far its lines are read. */
  private region: string | undefined;
  private regionStart = -1;
  private regionReader = new RegionReader();
  /** Story variables the current file uses (its [var] declarations). */
  readonly used = new Set<string>();

  constructor(private readonly context: KagContext) {
    this.writer = new ExpressionWriter(context.table);
  }

  private get config(): KagImportConfig { return this.context.config; }
  private get report(): ImportReport { return this.context.report; }

  /** Story lines for one scenario file (without the identity marker). */
  async convert(file: KagFile): Promise<string[]> {
    this.file = file;
    this.out = [`; Imported from ${file.path} by prismatix import kag; untranslated parts stay in comments.`];
    this.segment = ""; this.closers = []; this.held = []; this.voice = undefined; this.font = {};
    this.ruby = undefined; this.pageSpeaker = undefined; this.pageHasLine = false; this.link = undefined;
    this.continuing = false; this.lineSpeaker = undefined;
    this.options = []; this.back = []; this.transitionIndex = undefined; this.layers = new Map();
    this.nvl = this.config.nvl === true; this.noWait = false; this.guard = undefined; this.branches = []; this.conditions = [];
    this.lineSpeakerName = undefined; this.region = undefined; this.regionStart = -1; this.regionReader = new RegionReader();
    this.used.clear();
    if (this.nvl) this.out.push("[nvl]");
    this.tokens = file.tokens;
    for (this.tokenIndex = 0; this.tokenIndex < file.tokens.length; this.tokenIndex += 1) await this.token(file.tokens[this.tokenIndex]!);
    this.flushText();
    this.flushBack();
    if (this.options.length > 0) this.emitChoices();
    const last = [...this.out].reverse().find((line) => !line.startsWith(";"));
    if (last === undefined || !/^\[(?:jump|return|end)\b/u.test(last)) this.out.push("[end]");
    return this.out;
  }

  // ---- output -------------------------------------------------------------

  private at(token: {readonly at: KagLocation}): string { return where(token.at); }

  /** A command line: before the pending text when text is open, else in place. */
  private command(line: string, kind?: string): void {
    if (kind !== undefined) this.report.convert(kind);
    const lines = this.guard === undefined ? [line] : [`[if ${this.guard}]`, line, "[endif]"];
    if (this.segment !== "" || this.link !== undefined) this.held.push(...lines);
    else this.out.push(...lines);
  }

  /** A stage change on the given page: the back page waits for [trans]. */
  private stage(line: string, page: string | undefined, kind: string): void {
    this.report.convert(kind);
    const lines = this.guard === undefined ? [line] : [`[if ${this.guard}]`, line, "[endif]"];
    if (page === "back") this.back.push(...lines);
    else if (this.segment !== "") this.held.push(...lines);
    else this.out.push(...lines);
  }

  /** Lines a tag's cond= guards: `[if cond]` ... `[endif]` around them. */
  private guarded(...lines: string[]): string[] {
    return this.guard === undefined ? lines : [`[if ${this.guard}]`, ...lines, "[endif]"];
  }

  /** Flow lines (labels, jumps, conditions) end the text and the held back page first. */
  private flow(...lines: string[]): void {
    this.flushText();
    this.flushBack();
    this.transitionIndex = undefined;
    this.out.push(...lines);
  }

  private flushBack(): void {
    if (this.back.length === 0) return;
    this.out.push(...this.back);
    this.back = [];
  }

  private comment(token: KagToken & {kind: "tag"}, why: string): void {
    const source = token.source.replace(/[\r\n]+/gu, " ");
    this.command(`; KAG ${source}${token.macro === undefined ? "" : ` (in macro ${token.macro})`} — ${why} (${this.at(token)})`);
  }

  private untranslated(kind: string, at: KagLocation, lines: readonly string[], why: string): void {
    this.report.untranslate(kind, where(at), lines, why);
    this.flushText();
    this.out.push(`; KAG UNTRANSLATED ${kind} (${where(at)}) — ${why}; never run:`);
    for (const line of lines) this.out.push(`; | ${line.replace(/[\r\n]+/gu, " ")}`);
  }

  // ---- text ---------------------------------------------------------------

  private styleTags(): [string, string[]] {
    const open: string[] = [];
    const close: string[] = [];
    if (this.font.size !== undefined) { open.push(`[size=${Math.min(400, Math.max(1, Math.round(this.font.size)))}]`); close.push("[/size]"); }
    if (this.font.color !== undefined) { open.push(`[color=${this.font.color}]`); close.push("[/color]"); }
    if (this.font.bold === true) { open.push("[b]"); close.push("[/b]"); }
    if (this.font.italic === true) { open.push("[i]"); close.push("[/i]"); }
    return [open.join(""), close.reverse()];
  }

  private append(markup: string): void {
    if (this.link !== undefined) { this.link.text += markup; return; }
    if (this.segment === "" || this.closers.length === 0) {
      const [open, close] = this.styleTags();
      if (this.segment === "" && open !== "") { this.segment = open; this.closers = close; }
    }
    this.segment += markup;
  }

  private restyle(): void {
    if (this.link !== undefined || this.segment === "") return;
    this.segment += this.closers.join("");
    const [open, close] = this.styleTags();
    this.segment += open;
    this.closers = close;
  }

  private text(raw: string): void {
    let text = raw;
    if (this.ruby !== undefined && text.length > 0) {
      const first = Array.from(text)[0]!;
      this.append(`[ruby=${escapeText(this.ruby)}]${escapeText(first)}[/ruby]`);
      text = text.slice(first.length);
      this.ruby = undefined;
      this.report.convert("text.ruby");
    }
    if (text !== "") this.append(escapeText(text));
  }

  private speaker(name: string): Speaker | undefined {
    const trimmed = name.trim();
    if (trimmed === "" || this.config.narrators.has(trimmed)) return undefined;
    let alias = this.context.speakers.aliases.get(trimmed);
    if (alias === undefined) {
      alias = kagSpeakerAlias(trimmed, this.config);
      this.context.speakers.aliases.set(trimmed, alias);
      if (!this.context.speakers.names.has(alias)) this.context.speakers.names.set(alias, trimmed);
    }
    return {alias, name: this.context.speakers.names.get(alias) ?? trimmed};
  }

  /** Writes the collected text as one line. `wait` is the click wait that ends it. */
  private flushText(wait?: KagToken): void {
    if (this.segment === "" && this.held.length === 0) return;
    let text = this.segment + this.closers.join("");
    this.segment = "";
    this.closers = [];
    if (this.noWait) text += "[/nowait]";
    this.out.push(...this.held);
    this.held = [];
    // An empty segment (only style tags or breaks) shows nothing.
    const plain = text.replace(/\[(?:\/?(?:b|i|size|color|font|nowait)(?:=[^\]]*)?|br)\]/gu, "");
    if (plain.trim() === "") return;
    // After an [l] the text goes on in the same message (Story [extend]),
    // keeping a line break it starts with; a new speaker starts a new one.
    const extend = this.continuing && this.pageHasLine &&
      speakerKey(this.pageSpeaker) === this.lineSpeaker;
    this.continuing = false;
    text = (extend ? text : text.replace(/^(?:\[br\])+/u, "")).replace(/(?:\[br\])+$/u, "");
    if (!extend && this.config.namePattern !== undefined) {
      const match = this.config.namePattern.exec(text);
      if (match !== null && match[1] !== undefined) {
        this.pageSpeaker = this.speaker(match[1]);
        text = text.slice(match.index + match[0].length).replace(/^(?:\[br\])+/u, "");
        if (this.pageSpeaker === undefined) this.report.convert("text.narratorName");
      }
    }
    if (this.voice !== undefined) { this.out.push(this.voice); this.voice = undefined; }
    if (extend) {
      this.out.push(textLine(undefined, `[extend]${text}`));
      this.report.convert("text.clickWaitInPage");
    } else {
      this.out.push(textLine(this.pageSpeaker, text));
      this.report.convert(this.pageSpeaker === undefined ? "narration" : "dialogue");
      this.lineSpeaker = speakerKey(this.pageSpeaker);
    }
    this.pageHasLine = true;
    // [l] waits for a click and the page goes on; [p] and the rest end it.
    this.continuing = wait?.kind === "tag" && wait.name === "l";
    if (this.noWait) this.segment = "", this.append("[nowait]");
  }

  private messageState(): MessageState {
    return {continuing: this.continuing, pageHasLine: this.pageHasLine, lineSpeaker: this.lineSpeaker, pageSpeaker: this.pageSpeaker};
  }

  private restoreMessage(state: MessageState): void {
    this.continuing = state.continuing;
    this.pageHasLine = state.pageHasLine;
    this.lineSpeaker = state.lineSpeaker;
    this.pageSpeaker = state.pageSpeaker;
  }

  /** [if]/[elsif]/[else]/[endif]: each branch goes on from the message as it stood at the [if] (finding 25). */
  private branch(name: "if" | "elsif" | "else" | "endif", at: KagLocation): void {
    if (name === "if") { this.branches.push({start: this.messageState(), ends: []}); return; }
    const open = this.branches.at(-1);
    if (open === undefined) return;
    open.ends.push(this.messageState());
    if (name !== "endif") { this.restoreMessage(open.start); return; }
    this.branches.pop();
    // Without [else] the condition may be false, leaving the message as it stood.
    const ends = this.sawElse.has(open) ? open.ends : [...open.ends, open.start];
    const same = ends.every((end) => end.continuing === ends[0]!.continuing && end.pageHasLine === ends[0]!.pageHasLine &&
      end.lineSpeaker === ends[0]!.lineSpeaker);
    if (same) { this.restoreMessage(ends[0]!); return; }
    // The branches leave the message differently: the next text starts a new one.
    this.restoreMessage({...ends[0]!, continuing: false});
    if (ends.some((end) => end.continuing))
      this.report.approximate("l.branches", "text after [endif] goes on after an [l] in some branches only; it starts a new message", where(at));
  }

  private readonly sawElse = new WeakSet<object>();

  private endPage(): void {
    this.pageSpeaker = this.lineSpeakerName;
    this.pageHasLine = false;
    this.continuing = false;
    this.lineSpeaker = undefined;
  }

  // ---- variables and expressions -------------------------------------------

  private readonly names: NameMapper = (name) => {
    const match = /^(f|sf|tf)\.([\p{L}\p{N}_$]+)$/u.exec(name);
    if (match === null) return {error: name.includes(".")
      ? `${name} is engine or script state, which Story cannot read` : `${name} is a script variable, which Story cannot read`};
    const source = `${match[1]}.${match[2]}`;
    const spelled = `${match[1]}_${storyNameSpelling(match[2]!)}`;
    const variable = this.context.renames.get(source) ?? spelled;
    let spellings = this.context.spellings.get(spelled);
    if (spellings === undefined) this.context.spellings.set(spelled, spellings = new Map());
    if (!spellings.has(source)) spellings.set(source, this.location);
    this.used.add(variable);
    if (match[1] === "sf") this.context.table.declare(variable, "profile");
    else if (match[1] === "tf") {
      this.context.table.declare(variable, "session", "tf.");
    } else this.context.table.declare(variable, "session");
    return {name: variable};
  };

  private expression(source: string): ExpressionNode {
    const node = parseForeignExpression(source.replace(/^&/u, ""), "tjs", this.names);
    this.context.table.noteExpression(node);
    this.noteVoid(node);
    return node;
  }

  /** TJS void/null: Story has no such value; they read as the empty value of the type, as KAG's == treats them. */
  private noteVoid(node: ExpressionNode): void {
    const empty = (item: ExpressionNode): boolean => item.kind === "literal" ? item.value === null
      : item.kind === "unary" ? empty(item.operand) : item.kind === "binary" ? empty(item.left) || empty(item.right) : false;
    if (empty(node)) this.report.approximate("value.void", "void and null have no Story value: they read as the empty value of the " +
      "variable's type (0, \"\" or false), as KAG's == compares them; a test with === void is left untranslated", this.location);
  }

  /** A Story condition, or undefined (reported) when the TJS has no equivalent. */
  private condition(source: string, at: KagLocation, kind: string): string | undefined {
    try { return this.writer.condition(this.expression(source)); }
    catch (error) {
      if (!(error instanceof ExpressionError)) throw error;
      this.untranslated(kind, at, [source], `the condition ${error.message}; written as false`);
      return undefined;
    }
  }


  /** `[eval exp=...]`: one or more simple assignments separated by `;` or `,`. */
  private evaluate(source: string, at: KagLocation): void {
    const statements = source.split(/[;,](?=(?:[^"']|"[^"]*"|'[^']*')*$)/u).map((part) => part.trim()).filter(Boolean);
    const lines: string[] = [];
    try {
      for (const statement of statements) {
        const assignment = parseForeignAssignment(statement, "tjs", this.names);
        this.noteVoid(assignment.value);
        lines.push(assignmentLine(this.context.table, this.writer, assignment));
      }
    } catch (error) {
      if (!(error instanceof ExpressionError)) throw error;
      this.untranslated("eval", at, [source], `the expression ${error.message}`);
      return;
    }
    for (const line of lines) this.command(line, "variable");
    // A link's [if] is tested where KAG met the link; Story tests it when the choice shows.
    if (lines.length > 0 && this.options.some((option) => option.context !== undefined))
      this.report.approximate("link.ifThenEval", "a link inside [if] shows by its condition as it stands at [s], after this [eval]", where(at));
    for (const statement of statements) if (/^\s*tf\./u.test(statement))
      this.report.approximate("variable.tf", "tf. variables are temporary in KAG; Story keeps them in saves like f.", where(at));
  }

  // ---- tokens -------------------------------------------------------------

  private async token(token: KagToken): Promise<void> {
    this.location = where(token.at);
    switch (token.kind) {
      case "text": this.text(token.text); return;
      case "eol":
        if (this.config.lineBreaks === "newline" && this.segment !== "") this.append("[br]");
        return;
      case "comment":
        if (this.segment === "" && token.text.trim() !== "") this.out.push(`; ${token.text.trim()}`);
        return;
      case "script":
        this.untranslated("iscript", token.at, token.lines, "TJS script");
        return;
      case "speaker": {
        // TyranoScript `#name`: the name shows until the next `#` line; `#` alone is narration.
        this.flushText();
        this.lineSpeakerName = token.name === "" ? undefined : this.speaker(token.name);
        this.pageSpeaker = this.lineSpeakerName;
        if (token.face !== undefined) this.report.approximate("speaker.face", "#name:face shows the name; the face change is left out: " +
          "add a [show] with the expression by hand", where(token.at));
        this.report.convert("speakerTag");
        return;
      }
      case "label": {
        this.label(token);
        this.endPage();
        this.report.convert("label");
        if (token.title !== undefined) {
          this.out.push(`[chapter ${/^[^\s"\[\]=]+(?: [^\s"\[\]=]+)*$/u.test(token.title) ? token.title
            : `title=${JSON.stringify(token.title)}`}]`);
          this.report.convert("chapter");
        }
        return;
      }
      case "tag": await this.tag(token); return;
    }
  }

  private dynamic(token: KagToken & {kind: "tag"}): string | undefined {
    for (const item of token.attributes)
      if (typeof item.value === "string" && item.value.startsWith("&") && !["exp", "cond"].includes(item.name)) return item.name;
    return undefined;
  }

  private async tag(token: KagToken & {kind: "tag"}): Promise<void> {
    const name = token.name;
    if (name === "iscript" || name === "endscript") return;
    const speakerAttribute = this.config.nameTags.get(name);
    if (speakerAttribute !== undefined && textAttribute(token, speakerAttribute) !== undefined) {
      this.flushText();
      this.pageSpeaker = this.speaker(textAttribute(token, speakerAttribute)!);
      this.report.convert("speakerTag");
      return;
    }
    const fixedSpeaker = this.config.speakerTags.get(name);
    if (fixedSpeaker !== undefined) {
      this.flushText();
      this.pageSpeaker = this.speaker(fixedSpeaker);
      this.report.convert("speakerTag");
      return;
    }
    const voiceAttribute = this.config.voiceTags.get(name);
    if (voiceAttribute !== undefined && textAttribute(token, voiceAttribute) !== undefined) {
      this.playVoice(textAttribute(token, voiceAttribute)!, token);
      return;
    }
    const macro = this.context.macros.get(name);
    // A game may redefine a stock tag as a macro; the macro wins, as in KAG.
    if (macro !== undefined) { await this.expand(macro, token); return; }
    const cond = textAttribute(token, "cond");
    if (cond !== undefined && !inlineTags.has(name) && name !== "link" && name !== "button" && name !== "glink") {
      const condition = this.condition(cond, token.at, "condition");
      const previous = this.guard;
      this.guard = condition === undefined ? "false" : previous === undefined ? condition : `(${previous}) && (${condition})`;
      try { await this.run(token); } finally { this.guard = previous; }
      return;
    }
    // Text a condition shows only while it holds: Story [if x]...[/if].
    if (cond !== undefined && (name === "ch" || name === "emb" || name === "hch")) {
      const condition = this.condition(cond, token.at, "condition");
      this.append(`[if ${condition ?? "false"}]`);
      await this.run(token);
      this.append("[/if]");
      this.report.convert("text.condition");
      return;
    }
    if (cond !== undefined && inlineTags.has(name))
      this.report.approximate("cond.inline", "cond= on a text tag is not honoured; the tag always applies", this.at(token));
    await this.run(token);
  }

  private async expand(macro: KagMacro, call: KagToken & {kind: "tag"}): Promise<void> {
    if (this.depth > 32) { this.comment(call, "macro calls nest more than 32 deep"); return; }
    const values = new Map<string, string | true>();
    for (const item of call.attributes) if (item.name !== "*" && item.name !== "cond") values.set(item.name, item.value);
    const substitute = (attributes: readonly KagAttribute[]): KagAttribute[] => {
      const result: KagAttribute[] = [];
      for (const item of attributes) {
        if (item.name === "*") { for (const [key, value] of values) result.push({name: key, value}); continue; }
        if (typeof item.value === "string" && item.value.startsWith("%")) {
          const [key, fallback] = item.value.slice(1).split("|", 2) as [string, string | undefined];
          const given = values.get(key.toLowerCase());
          if (given !== undefined) result.push({name: item.name, value: given});
          else if (fallback !== undefined) result.push({name: item.name, value: fallback});
          continue;
        }
        result.push(item);
      }
      return result;
    };
    const cond = textAttribute(call, "cond");
    const condition = cond === undefined ? undefined : this.condition(cond, call.at, "condition");
    if (cond !== undefined) {
      this.flow(`[if ${condition ?? "false"}]`);
      this.conditions.push({current: condition ?? "false", previous: []});
    }
    this.report.convert("macroCall");
    this.depth += 1;
    try {
      for (const item of macro.body) {
        if (item.kind === "tag") {
          const attributes = substitute(item.attributes);
          const source = `[${item.name}${attributes.map((entry) => entry.value === true ? ` ${entry.name}`
            : ` ${entry.name}=${/\s/u.test(entry.value) ? JSON.stringify(entry.value) : entry.value}`).join("")}]`;
          await this.token({...item, attributes, at: call.at, source, macro: macro.name});
        } else if (item.kind === "comment") continue;
        else await this.token({...item, at: call.at} as KagToken);
      }
    } finally { this.depth -= 1; }
    if (cond !== undefined) {
      this.flow("[endif]");
      this.conditions.pop();
    }
  }

  /** The open conditions a link here is shown under, as one Story condition (undefined: none). */
  private openCondition(): string | undefined {
    const parts: string[] = [];
    for (const level of this.conditions) {
      for (const earlier of level.previous) parts.push(negate(earlier));
      if (level.current !== undefined) parts.push(conjunct(level.current));
    }
    return parts.length === 0 ? undefined : parts.join(" && ");
  }

  private async run(token: KagToken & {kind: "tag"}): Promise<void> {
    const name = token.name;
    const value = (key: string) => textAttribute(token, key);
    const dynamicAttribute = this.dynamic(token);
    if (dynamicAttribute !== undefined && !["emb", "eval", "if", "elsif", "ignore"].includes(name)) {
      if (name === "jump") {
        // Story cannot follow it; running on past it would play lines KAG never reaches from here.
        this.untranslated("jump", token.at, [token.source], `the jump goes to a label the game works out while it runs (${dynamicAttribute}=); ` +
          "the story stops here: replace it with [jump label] by hand");
        this.flow(...this.guarded("[end]"));
        return;
      }
      this.report.unsupported(`dynamic.${name}`, this.at(token), "an &expression attribute is only known while the game runs");
      this.comment(token, `${dynamicAttribute}= is an &expression, known only while the game runs`);
      return;
    }
    switch (name) {
      // Text control.
      case "r": if (this.link === undefined) this.append("[br]"); return;
      case "l": {
        // Text right after the [l] (past line breaks) goes on in the same
        // line after a click: Story's [w]. Anything else between ends the line.
        let next = this.tokenIndex + 1;
        while (next < this.tokens.length && (this.tokens[next]!.kind === "eol" ||
          (this.tokens[next]!.kind === "tag" && (this.tokens[next] as {name: string}).name === "r"))) next += 1;
        const following = this.tokens[next];
        if (this.depth === 0 && this.link === undefined && this.segment !== "" && following?.kind === "text" && following.text.trim() !== "") {
          this.append("[w]");
          this.report.convert("text.clickWait");
          return;
        }
        this.flushText(token);
        return;
      }
      case "p":
        this.flushText(token);
        if (this.nvl && this.pageHasLine) this.out.push("[nvl.clear]");
        this.endPage();
        return;
      case "cm": case "er": case "ct":
        this.flushText(token);
        if (this.nvl && this.pageHasLine) this.out.push("[nvl.clear]");
        this.endPage();
        if (name === "ct" || name === "cm") this.font = {};
        // The links shown so far are erased with the message: the next [s] does not offer them.
        if (this.options.length > 0 || this.link !== undefined) {
          if (this.guard !== undefined || this.conditions.some((level) => level.current !== undefined || level.previous.length > 0))
            this.report.approximate("cm.links", `[${name}] inside [if] (or with cond=) erases the links before it whether or not the ` +
              "condition holds", this.at(token));
          this.options = [];
          this.link = undefined;
          this.report.convert("link.cleared");
        }
        return;
      case "ruby": {
        const text = value("text");
        if (text !== undefined) this.ruby = text;
        return;
      }
      case "font": {
        const size = number(value("size"));
        const color = value("color");
        const next: FontState = {...this.font};
        if (value("size") === "default") delete next.size; else if (size !== undefined) next.size = size;
        if (color === "default") delete next.color;
        else if (color !== undefined) {
          const converted = storyColor(color);
          if (converted !== undefined) next.color = converted;
          else this.report.approximate("font.color", "a font colour Story cannot read was left out", this.at(token));
        }
        for (const key of ["bold", "italic"] as const) {
          const flag = value(key);
          if (flag === "default" || flag === "false") delete next[key];
          else if (flag === "true") next[key] = true;
        }
        if (value("face") !== undefined || value("shadow") !== undefined || value("edge") !== undefined)
          this.report.approximate("font.face", "font face, shadow and edge stay the message window's own", this.at(token));
        this.font = next;
        this.restyle();
        this.report.convert("text.font");
        return;
      }
      case "resetfont": this.font = {}; this.restyle(); return;
      case "nowait": this.append("[nowait]"); this.noWait = true; return;
      case "endnowait": if (this.noWait) { this.append("[/nowait]"); this.noWait = false; } return;
      case "ch": case "hch": { const text = value("text"); if (text !== undefined) this.text(text); return; }
      case "emb": {
        const exp = value("exp") ?? "";
        try {
          const node = this.expression(exp);
          if (node.kind !== "variable") throw new ExpressionError("is not a single variable");
          this.append(`{${node.name}}`);
          this.report.convert("text.embed");
        } catch (error) {
          if (!(error instanceof ExpressionError)) throw error;
          this.report.untranslate("emb", this.at(token), [exp], `the embedded value ${error.message}; it is left out of the text`);
          this.report.approximate("emb", "an embedded expression that is not one variable was left out of the text", this.at(token));
        }
        return;
      }
      case "graph":
        this.report.unsupported("graph", this.at(token), "an inline picture in text; left out");
        return;
      case "delay": {
        const speed = value("speed");
        if (speed === "nowait") { this.append("[nowait]"); this.noWait = true; }
        else if (speed === "user" && this.noWait) { this.append("[/nowait]"); this.noWait = false; }
        else this.report.approximate("delay", "a fixed text speed keeps the player's speed", this.at(token));
        return;
      }
      case "wait": {
        const time = number(value("time"));
        if (time === undefined) { this.comment(token, "no time"); return; }
        if (this.segment !== "" && time <= 60000) { this.append(`[w ${ms(time)}]`); this.report.convert("text.wait"); }
        else this.command(`[wait ${ms(time)}]`, "wait");
        return;
      }
      case "s": this.stop(token); return;
      case "link": {
        if (this.segment !== "") this.flushText(token);
        this.link = {text: "", token};
        return;
      }
      case "endlink": {
        if (this.link === undefined) return;
        const source = this.link.token;
        this.options.push({text: this.link.text.replace(/\[br\]/gu, "").trim(),
          ...(textAttribute(source, "target") === undefined ? {} : {target: textAttribute(source, "target")!}),
          ...(textAttribute(source, "storage") === undefined ? {} : {storage: textAttribute(source, "storage")!}),
          ...(textAttribute(source, "exp") === undefined ? {} : {exp: textAttribute(source, "exp")!}),
          ...(textAttribute(source, "cond") === undefined ? {} : {cond: textAttribute(source, "cond")!}),
          ...this.linkContext(), at: source.at});
        this.link = undefined;
        return;
      }
      case "button": {
        const graphic = value("graphic");
        const label = value("hint") ?? (graphic === undefined ? "…" : graphic.replace(/\.[^.]+$/u, ""));
        this.options.push({text: escapeText(label),
          ...(value("target") === undefined ? {} : {target: value("target")!}),
          ...(value("storage") === undefined ? {} : {storage: value("storage")!}),
          ...(value("exp") === undefined ? {} : {exp: value("exp")!}),
          ...(value("cond") === undefined ? {} : {cond: value("cond")!}),
          ...this.linkContext(), at: token.at});
        this.report.approximate("button", "a picture button became a text choice (its hint or file name)", this.at(token));
        return;
      }
      case "glink": {
        // TyranoScript's graphic link: a choice option like [link], shown at the next [s].
        this.options.push({text: escapeText(value("text") ?? "…"),
          ...(value("target") === undefined ? {} : {target: value("target")!}),
          ...(value("storage") === undefined ? {} : {storage: value("storage")!}),
          ...(value("exp") === undefined ? {} : {exp: value("exp")!}),
          ...(value("cond") === undefined ? {} : {cond: value("cond")!}),
          ...this.linkContext(), at: token.at});
        this.report.approximate("glink", "a [glink] button became a text choice; its look (colour, size, place) is the choice's own", this.at(token));
        return;
      }
      // Flow.
      // cond= on a jump, call, return or [s]: it runs only while the condition holds.
      case "jump": case "call": {
        const target = this.transfer(token);
        // KAG stops at a jump it cannot make; Story must not run on past it.
        if (target === undefined) { if (name === "jump") this.flow(...this.guarded("[end]")); return; }
        this.flow(...this.guarded(...name === "jump" ? this.jumpLines(target, token) : [`[call${target.text}]`]));
        this.report.convert(name);
        return;
      }
      case "return": this.flow(...this.guarded("[return]")); this.report.convert("return"); return;
      case "if": case "elsif": case "ignore": {
        const exp = value("exp") ?? "";
        const condition = this.condition(exp, token.at, "condition") ?? "false";
        const line = name === "ignore" ? `[if !(${condition})]` : `[${name === "elsif" ? "elseif" : "if"} ${condition}]`;
        this.flow(line);
        this.branch(name === "elsif" ? "elsif" : "if", token.at);
        const open = this.conditions.at(-1);
        if (name === "elsif" && open !== undefined) {
          if (open.current !== undefined) open.previous.push(open.current);
          open.current = condition;
        } else if (name !== "elsif") this.conditions.push({current: name === "ignore" ? negate(condition) : condition, previous: []});
        this.report.convert("condition");
        return;
      }
      case "else": {
        this.flow("[else]");
        if (this.branches.length > 0) this.sawElse.add(this.branches.at(-1)!);
        this.branch("else", token.at);
        const open = this.conditions.at(-1);
        if (open?.current !== undefined) { open.previous.push(open.current); open.current = undefined; }
        return;
      }
      case "endif": case "endignore": this.flow("[endif]"); this.branch("endif", token.at); this.conditions.pop(); return;
      case "eval": this.evaluate(value("exp") ?? "", token.at); return;
      // Stage.
      case "backlay": this.report.convert("backlay"); return;
      case "image": await this.image(token); return;
      case "freeimage": this.freeImage(token); return;
      case "layopt": this.layerOptions(token); return;
      case "trans": this.transition(token); return;
      case "wt": this.waitTransition(); return;
      case "move": await this.move(token); return;
      case "quake": {
        const time = number(value("time")) ?? 500;
        const amplitude = Math.round(Math.max(number(value("hmax")) ?? 10, number(value("vmax")) ?? 10));
        if (value("timemode") === "delay")
          this.report.approximate("quake.timemode", "a quake timed in text-delay units uses milliseconds", this.at(token));
        this.lastQuake = time;
        this.command(`[shake ${ms(time)} ${amplitude}]`, "quake");
        return;
      }
      case "wq": if (this.lastQuake > 0) this.command(`[wait ${ms(this.lastQuake)}]`, "wait"); return;
      case "position": this.position(token); return;
      // Sound.
      case "playbgm": case "fadeinbgm": case "xchgbgm": {
        const storage = value("storage");
        const asset = storage === undefined ? undefined : this.asset(storage, "audio", "bgm", token);
        if (asset === undefined) return;
        const time = number(value("time"));
        const loop = value("loop") === "false" ? " loop=false" : "";
        if (name === "xchgbgm") this.report.approximate("xchgbgm", "a BGM crossfade fades the new track in instead", this.at(token));
        this.command(`[bgm ${quote(asset)}${name !== "playbgm" && time !== undefined ? ` fade=${ms(time)}` : ""}${loop}]`, "bgm");
        return;
      }
      case "stopbgm": this.command("[bgm.stop]", "bgm"); return;
      case "fadeoutbgm": {
        const time = number(value("time"));
        this.command(time === undefined ? "[bgm.stop]" : `[bgm.stop ${ms(time)}]`, "bgm");
        return;
      }
      case "playse": case "fadeinse": {
        const storage = value("storage");
        const buffer = number(value("buf")) ?? 0;
        if (storage === undefined) { this.comment(token, "no storage"); return; }
        if (this.config.voiceBuffers.has(buffer)) { this.playVoice(storage, token); return; }
        const asset = this.asset(storage, "audio", "se", token);
        if (asset === undefined) return;
        const time = number(value("time"));
        this.command(`[se ${quote(asset)} channel=${Math.min(64, buffer + 1)}${value("loop") === "true" ? " loop=true" : ""}${
          name === "fadeinse" && time !== undefined ? ` fade=${ms(time)}` : ""}]`, "se");
        return;
      }
      case "fadeoutse": {
        const time = number(value("time"));
        const buffer = number(value("buf")) ?? 0;
        if (this.config.voiceBuffers.has(buffer)) { this.command("[voice.stop]", "voice"); return; }
        this.command(`[se.stop${time === undefined ? "" : ` ${ms(time)}`} channel=${Math.min(64, buffer + 1)}]`, "se");
        return;
      }
      case "playvideo": {
        const storage = value("storage");
        if (storage === undefined) { this.comment(token, "plays the video [openvideo] opened; name it with storage="); return; }
        const asset = this.asset(storage, "video", "video", token);
        if (asset !== undefined) this.command(`[video ${quote(asset)}]`, "video");
        return;
      }
      case "waitclick": this.command("[wait]", "waitclick"); return;
      case "macro": case "endmacro": case "erasemacro": return;
    }
    if (name === "stopse") {
      const buffer = number(value("buf"));
      if (buffer !== undefined && this.config.voiceBuffers.has(buffer)) this.command("[voice.stop]", "voice");
      else this.command(buffer === undefined ? "[se.stop]" : `[se.stop channel=${Math.min(64, buffer + 1)}]`, "se");
      return;
    }
    if (ignoredTags.has(name) || this.config.ignoredTags.has(name)) {
      this.report.ignored(name, this.at(token));
      if (this.segment === "") this.comment(token, "ignored");
      return;
    }
    this.report.unsupported(name, this.at(token));
    this.comment(token, "no Story equivalent");
  }

  private playVoice(storage: string, token: KagToken & {kind: "tag"}): void {
    const asset = this.asset(storage, "audio", "voice", token);
    if (asset === undefined) return;
    this.voice = `[voice ${quote(asset)}]`;
    this.report.convert("voice");
  }

  /** The Story name of a media file, or undefined after reporting why it cannot be used. */
  private asset(storage: string, kind: KagMediaKind, category: StoryAssetCategory, token: KagToken & {kind: "tag"}): string | undefined {
    const found = this.context.media.resolve(storage, kind, category);
    if (found.kind === "missing") {
      this.report.missingAsset(storage, this.at(token));
      this.comment(token, `${storage} is not in the data folder`);
      return undefined;
    }
    if (found.kind === "unreadable") {
      this.report.unreadableAsset(found.path);
      this.comment(token, `${found.path} needs converting to a format the Player reads`);
      return undefined;
    }
    this.context.media.use(category, found.path);
    return this.context.collecting ? storage : this.context.media.name(category, found.path);
  }

  /** ` target scene=...` for jump/call/link and where it goes in the flow (kag/flow.ts), or undefined (reported). */
  private transfer(token: {readonly at: KagLocation; readonly attributes: readonly KagAttribute[]} & Partial<{source: string}>,
    target = textAttribute(token, "target"), storage = textAttribute(token, "storage")): {text: string; key: string | undefined} | undefined {
    const text = this.transferText(token, target, storage);
    return text === undefined ? undefined : {text, key: this.context.flow.resolve(this.file, target, storage)};
  }

  private transferText(token: {readonly at: KagLocation; readonly attributes: readonly KagAttribute[]} & Partial<{source: string}>,
    target: string | undefined, storage: string | undefined): string | undefined {
    let scene: string | undefined;
    let file = this.file;
    if (storage !== undefined && storage !== "") {
      const found = this.context.files.get(storage.toLowerCase()) ?? this.context.files.get(`${storage.toLowerCase()}.ks`);
      if (found === undefined) {
        this.report.missingAsset(storage, where(token.at));
        this.out.push(`; KAG ${token.source ?? "jump"} — ${storage} is not among the imported scenarios (${where(token.at)})`);
        return undefined;
      }
      file = found;
      if (found.scene !== this.file.scene) scene = found.scene;
    }
    let label: string | undefined;
    if (target !== undefined && target !== "") {
      const name = target.replace(/^\*/u, "");
      label = this.context.labels.get(file.scene)?.get(name);
      if (label === undefined) {
        this.report.unsupported("jump.unknownLabel", where(token.at), "the label does not exist; kept as a comment (a jump to it ends the story there)");
        this.out.push(`; KAG ${token.source ?? "jump"} — *${name} is not a label of ${file.path} (${where(token.at)})`);
        return undefined;
      }
    }
    if (label === undefined && scene === undefined) {
      // A jump to the start of the same file.
      const first = this.context.labels.get(file.scene)?.get("\u0000start");
      if (first !== undefined) return ` ${first}`;
      return ` scene=${file.scene}`;
    }
    return `${label === undefined ? "" : ` ${label}`}${scene === undefined ? "" : ` scene=${scene}`}`;
  }

  /** A link or button inside [if] branches is shown only while they hold (finding 18). */
  private linkContext(): {context?: string} {
    const context = this.openCondition();
    return context === undefined ? {} : {context};
  }

  // ---- flow (kag/flow.ts) --------------------------------------------------

  /** The subroutine whose lines the next line is in, as Story reads them: none once a [return] outside an [if] ended them. */
  private storyRegion(): string | undefined {
    if (this.region === undefined) return undefined;
    return this.regionReader.ended(this.out, this.regionStart) ? undefined : this.region;
  }

  /** The subroutine a label's lines belong to, or undefined at the top level. */
  private regionOf(key: string | undefined): string | undefined {
    if (key === undefined) return undefined;
    return this.context.flow.subroutines.has(key) ? key : this.context.flow.regions.get(key);
  }

  /**
   * A label. Running into a called label from the line above calls it and
   * returns, as KAG's [return] then does; a [return] before a label outside
   * the subroutine above ends that subroutine's lines for Story.
   */
  private label(token: KagToken & {kind: "label"}): void {
    this.flushText();
    this.flushBack();
    this.transitionIndex = undefined;
    const labels = this.context.labels.get(this.file.scene);
    // A label defined twice: the later one has a name of its own and is only run into.
    const again = labels?.get(`\u0001${token.at.line}`);
    const story = again ?? labels?.get(token.name) ?? labelName(token.name);
    const key = flowKey(this.file.scene, token.name);
    const subroutine = again === undefined && this.context.flow.subroutines.has(key);
    const last = lastStoryLine(this.out.filter((line) => !/^\[(?:nvl|adv)\]$/u.test(line)));
    // An [s] choice's options all jump away: nothing runs on past [endchoice].
    if (subroutine && !leaves(last) && last !== "[endchoice]") {
      if (last === undefined) this.out.push("[end]");
      else {
        this.out.push(`[call ${story}]`, "[return]", "[end]");
        this.report.approximate("jump.subroutine", subroutineJump, where(token.at));
      }
    }
    const open = this.storyRegion();
    const region = again !== undefined ? open : this.regionOf(key);
    if (open !== undefined && region !== open) this.out.push("[return]");
    this.out.push(`*${story}`);
    if (region === key) { this.region = key; this.regionStart = this.out.length - 1; }
    else this.region = region === open ? region : undefined;
  }

  /** A [jump]: within one subroutine's lines (or between top-level labels) a [jump]; to a subroutine elsewhere, a call and a return. */
  private jumpLines(target: {text: string; key: string | undefined}, token: KagToken & {kind: "tag"}): string[] {
    const here = this.storyRegion();
    const there = this.regionOf(target.key);
    if (there === here) return [`[jump${target.text}]`];
    if (target.key !== undefined && this.context.flow.subroutines.has(target.key)) {
      this.report.approximate("jump.subroutine", subroutineJump, this.at(token));
      return [`[call${target.text}]`, "[return]", "[end]"];
    }
    this.untranslated("jump", token.at, [token.source], here === undefined
      ? "the jump goes into the middle of a label that runs as a called subroutine, which Story enters only at its start; " +
        "the story stops here: jump to that subroutine's first label, or [call] it, by hand"
      : "the jump leaves a called label for a place no call runs in; the story stops here: end the called label with [return] by hand");
    return ["[end]"];
  }

  /** `[s]`: the links and buttons so far become a choice; without them the story stops. */
  private stop(token: KagToken & {kind: "tag"}): void {
    if (this.link !== undefined) this.link = undefined;
    if (this.options.length === 0) {
      this.flow(...this.guarded("[end]"));
      this.report.approximate("s.withoutChoice", "[s] without links or buttons waits for an event; the Story ends there", this.at(token));
      return;
    }
    if (this.guard === undefined) {
      this.emitChoices();
      this.endPage();
      return;
    }
    // [s cond=...]: the choice shows only while the condition holds; when it
    // does not, KAG goes on and the links wait for the next [s].
    const guard = this.guard;
    const options = this.options;
    this.flow(`[if ${guard}]`);
    this.guard = undefined;
    try { this.emitChoices(); } finally { this.guard = guard; }
    this.out.push("[endif]");
    this.options = options;
  }

  private emitChoices(): void {
    this.flushText();
    this.flushBack();
    const options = this.options;
    this.options = [];
    const lines = ["[choice]"];
    const here = this.storyRegion();
    let shown = 0;
    for (const option of options) {
      const target = this.transfer({at: option.at, attributes: [], source: "[link]"}, option.target, option.storage);
      if (target === undefined) { lines.push(`; KAG choice "${option.text}" has no reachable target`); continue; }
      // Into another subroutine (kag/flow.ts): the option calls it and returns, as a jump does.
      const there = this.regionOf(target.key);
      const calls = there !== here && target.key !== undefined && this.context.flow.subroutines.has(target.key);
      if (there !== here && !calls) {
        this.untranslated("link", option.at, [option.text], "the link goes into the middle of a label that runs as a called subroutine, " +
          "which Story enters only at its start; the option is left out: point it at that subroutine's first label by hand");
        continue;
      }
      shown += 1;
      let sets: string[] = [];
      if (option.exp !== undefined) {
        // The link's expression runs when it is picked, then the jump: the
        // option's body (indented as formatStory writes it), then its `-> label`.
        const saved = this.out;
        this.out = [];
        this.evaluate(option.exp, option.at);
        sets = this.out;
        this.out = saved;
        this.report.convert("choice.exp");
      }
      // Shown while the [if] branches around the link and its own cond= hold.
      const conditions = option.context === undefined ? [] : [option.context];
      if (option.cond !== undefined) conditions.push(this.condition(option.cond, option.at, "condition") ?? "false");
      const condition = conditions.length === 0 ? "" : ` if ${conditions.length === 1 ? conditions[0]! : conditions.map(conjunct).join(" && ")}`;
      const text = option.text === "" ? "…" : option.text;
      const quoted = text.includes("->") || text.startsWith("\"") ? JSON.stringify(text) : text;
      if (calls) {
        this.report.approximate("jump.subroutine", subroutineJump, where(option.at));
        sets.push(`[call${target.text}]`, "[return]", "[end]");
      }
      lines.push(calls ? `- ${quoted}${condition === "" ? "" : ` ->${condition}`}` : `- ${quoted} ->${target.text}${condition}`,
        ...sets.map((line) => line.trim() === "" ? "" : `  ${line}`));
      this.report.convert("choice");
    }
    lines.push("[endchoice]");
    // KAG waits at an [s] whose links all go nowhere; a Story choice needs an option.
    if (shown === 0) {
      this.report.approximate("s.noOptions", "every link before this [s] goes to a label that does not exist (or cannot be reached); " +
        "the story ends here, where KAG would wait for good. Point the links at existing labels", where(options[0]!.at));
      this.out.push(...lines.filter((line) => line.startsWith(";")), "[end]");
      return;
    }
    this.out.push(...lines);
    // KAG's [s] never goes on: with every link hidden by its cond= it waits
    // for good, where a Story choice with no option shown goes on after it.
    if (options.some((option) => option.cond !== undefined || option.context !== undefined)) {
      this.out.push("[end]");
      this.report.approximate("s.allHidden", "a choice whose every link is hidden by cond= ends the story, where KAG waits for good",
        where(options[0]!.at));
    }
  }

  // ---- layers -------------------------------------------------------------

  private layer(token: KagToken & {kind: "tag"}): "base" | number | "message" | undefined {
    const value = (textAttribute(token, "layer") ?? "").toLowerCase();
    if (value === "base") return "base";
    if (/^message\d*$/u.test(value)) return "message";
    if (/^\d+$/u.test(value)) return Number(value);
    return undefined;
  }

  private layerState(index: number): LayerState {
    let state = this.layers.get(index);
    if (state === undefined) this.layers.set(index, state = {});
    return state;
  }

  private sprite(storage: string): {alias: string; expression: string} | undefined {
    const stem = storage.replace(/\.[^.]+$/u, "");
    for (const rule of this.config.sprites) {
      const match = rule.match.exec(stem);
      if (match === null) continue;
      const expand = (template: string) => template.replace(/\$(\d)/gu, (_text, group: string) => match[Number(group)] ?? "");
      const alias = expand(rule.character);
      const expression = expand(rule.expression).replace(/[^A-Za-z0-9._-]/gu, "_");
      if (!/^[A-Za-z0-9][A-Za-z0-9._-]*$/u.test(alias) || !/^[A-Za-z0-9]/u.test(expression)) continue;
      return {alias, expression};
    }
    return undefined;
  }

  private async image(token: KagToken & {kind: "tag"}): Promise<void> {
    const layer = this.layer(token);
    const page = textAttribute(token, "page") ?? "fore";
    const storage = textAttribute(token, "storage");
    if (layer === undefined || layer === "message" || storage === undefined) {
      this.report.unsupported("image.layer", this.at(token), "an image on a message layer or without storage; kept as a comment");
      this.comment(token, "only base and numbered layers are converted");
      return;
    }
    const staged = " transition=none";
    if (layer === "base") {
      const asset = this.asset(storage, "image", "bg", token);
      if (asset === undefined) return;
      this.stage(`[bg ${quote(asset)}${staged}]`, page, "bg");
      return;
    }
    const state = this.layerState(layer);
    const sprite = this.sprite(storage);
    const category: StoryAssetCategory = sprite === undefined ? "bg" : "sprite";
    const found = this.context.media.resolve(storage, "image", category);
    const asset = this.asset(storage, "image", category, token);
    if (asset === undefined || found.kind !== "found") return;
    await this.context.media.loadSize(found.path);
    const visible = textAttribute(token, "visible");
    if (visible === "false") state.visible = false;
    else if (visible === "true") state.visible = true;
    state.storage = storage;
    state.path = found.path;
    const opacity = number(textAttribute(token, "opacity"));
    if (opacity !== undefined) state.opacity = opacity;
    this.place(token, state, found.path);
    if (sprite !== undefined) {
      let expressions = this.context.speakers.expressions.get(sprite.alias);
      if (expressions === undefined) this.context.speakers.expressions.set(sprite.alias, expressions = new Map());
      expressions.set(sprite.expression, found.path);
      if (!this.context.speakers.names.has(sprite.alias)) this.context.speakers.names.set(sprite.alias, sprite.alias);
      if (state.sprite !== undefined && state.sprite.alias !== sprite.alias)
        this.stage(`[hide ${state.sprite.alias} transition=none]`, page, "hide");
      state.sprite = sprite;
    } else if (state.sprite !== undefined) {
      this.stage(`[hide ${state.sprite.alias} transition=none]`, page, "hide");
      delete state.sprite;
    }
    if (state.visible === false) return;
    this.showLayer(layer, state, page, token);
  }

  /** KAG `pos=`/`left=`/`top=`: top-left pixels of the layer. */
  private place(token: KagToken & {kind: "tag"}, state: LayerState, path: string): void {
    const [screenWidth, screenHeight] = this.context.screen;
    const size = this.context.media.size(path);
    const pos = textAttribute(token, "pos")?.toLowerCase();
    const left = number(textAttribute(token, "left")), top = number(textAttribute(token, "top"));
    if (pos !== undefined && positions[pos] !== undefined) {
      if (size === undefined) {
        this.report.approximate("image.size", "the image size could not be read; the layer is placed at the left edge", this.at(token));
        state.x = 0; state.y = 0;
      } else {
        state.x = Math.round(screenWidth * positions[pos]! - size[0] / 2);
        state.y = screenHeight - size[1];
      }
    }
    if (left !== undefined) state.x = left;
    if (top !== undefined) state.y = top;
  }

  private showLayer(layer: number, state: LayerState, page: string, token: KagToken & {kind: "tag"}): void {
    if (state.path === undefined) return;
    if (state.sprite !== undefined) {
      const pos = textAttribute(token, "pos")?.toLowerCase();
      // A character new on stage without pos= goes to the centre, as the
      // layer would, rather than being arranged with the others.
      const position = pos === undefined ? (state.placed === state.sprite.alias ? undefined : "center") : storyPositions[pos];
      state.placed = state.sprite.alias;
      if (textAttribute(token, "left") !== undefined || textAttribute(token, "top") !== undefined)
        this.report.approximate("image.offset", "a character placed by pixels uses its slot; set x= if needed", this.at(token));
      this.stage(`[show ${state.sprite.alias} ${state.sprite.expression}${position === undefined ? "" : ` ${position}`} transition=none]`,
        page, "show");
      return;
    }
    const name = this.context.collecting ? state.storage! : this.context.media.name("bg", state.path);
    const parts = [`[image layer${layer} ${quote(name)}`];
    if (state.x !== undefined) parts.push(`x=${state.x}`);
    if (state.y !== undefined) parts.push(`y=${state.y}`);
    if (state.opacity !== undefined && state.opacity < 255) parts.push(`alpha=${Number((state.opacity / 255).toFixed(3))}`);
    parts.push(`z=${layer}`);
    this.stage(`${parts.join(" ")}]`, page, "image");
  }

  private freeImage(token: KagToken & {kind: "tag"}): void {
    const layer = this.layer(token);
    const page = textAttribute(token, "page") ?? "fore";
    if (layer === "base") {
      this.report.approximate("freeimage.base", "a freed base layer shows black", this.at(token));
      this.stage(`[bg ${quote(this.context.media.blackName(this.context.collecting))} transition=none]`, page, "bg");
      return;
    }
    if (typeof layer !== "number") { this.comment(token, "only base and numbered layers are converted"); return; }
    const state = this.layerState(layer);
    if (state.sprite !== undefined) this.stage(`[hide ${state.sprite.alias} transition=none]`, page, "hide");
    else if (state.path !== undefined) this.stage(`[image.hide layer${layer}]`, page, "image");
    this.layers.delete(layer);
  }

  private layerOptions(token: KagToken & {kind: "tag"}): void {
    const layer = this.layer(token);
    const page = textAttribute(token, "page") ?? "fore";
    const visible = textAttribute(token, "visible");
    if (layer === "message") {
      if (visible === "false" || visible === "true") this.stage(`[hud ${visible}]`, page, "hud");
      return;
    }
    if (typeof layer !== "number") { this.comment(token, "only numbered and message layers are converted"); return; }
    const state = this.layerState(layer);
    const opacity = number(textAttribute(token, "opacity"));
    if (opacity !== undefined) state.opacity = opacity;
    const left = number(textAttribute(token, "left")), top = number(textAttribute(token, "top"));
    if (left !== undefined) state.x = left;
    if (top !== undefined) state.y = top;
    if (visible === "false") {
      state.visible = false;
      delete state.placed;
      if (state.sprite !== undefined) this.stage(`[hide ${state.sprite.alias} transition=none]`, page, "hide");
      else if (state.path !== undefined) this.stage(`[image.hide layer${layer}]`, page, "image");
      return;
    }
    if (visible === "true" || opacity !== undefined || left !== undefined || top !== undefined) {
      if (visible === "true") state.visible = true;
      if (state.visible !== false) this.showLayer(layer, state, page, token);
    }
  }

  private transition(token: KagToken & {kind: "tag"}): void {
    this.flushBack();
    const method = (textAttribute(token, "method") ?? "crossfade").toLowerCase();
    const time = number(textAttribute(token, "time")) ?? 0;
    let style = "dissolve";
    const options: string[] = [];
    if (method === "universal") {
      const rule = textAttribute(token, "rule");
      const asset = rule === undefined ? undefined : this.asset(rule, "image", "rule", token);
      if (asset !== undefined) {
        style = "wipe";
        options.push(`rule=${quote(asset)}`);
        // vague is the soft edge in rule levels (64 by default, our default too).
        const vague = number(textAttribute(token, "vague"));
        if (vague !== undefined) options.push(`softness=${Number((Math.min(255, Math.max(0, vague)) / 255).toFixed(2))}`);
      }
    } else if (method === "scroll") {
      // from= is the side the new picture comes in from; stay= which one keeps still.
      const from = (textAttribute(token, "from") ?? "right").toLowerCase();
      const direction = from === "left" ? "right" : from === "top" ? "down" : from === "bottom" ? "up" : "left";
      const stay = (textAttribute(token, "stay") ?? "nostay").toLowerCase();
      style = `${stay === "stayfore" ? "slide" : "push"}-${direction}`;
      if (stay === "stayback")
        this.report.approximate("trans.scroll", "scrolling the old picture away over a still new one is a push", this.at(token));
    } else if (method !== "crossfade") {
      this.report.approximate(`trans.${method}`, "an unknown transition method is a dissolve", this.at(token));
    }
    const line = `[transition ${style} ${ms(time)}${options.map((option) => ` ${option}`).join("")} wait=false]`;
    this.flushText();
    this.out.push(...(this.guard === undefined ? [line] : [`[if ${this.guard}]`, line, "[endif]"]));
    this.transitionIndex = this.guard === undefined ? this.out.length - 1 : undefined;
    this.report.convert("transition");
  }

  private waitTransition(): void {
    if (this.transitionIndex === undefined) return;
    this.out[this.transitionIndex] = this.out[this.transitionIndex]!.replace(/ wait=false\]$/u, "]");
    this.transitionIndex = undefined;
  }

  private async move(token: KagToken & {kind: "tag"}): Promise<void> {
    const layer = this.layer(token);
    const path = textAttribute(token, "path") ?? "";
    const points = [...path.matchAll(/\(\s*(-?[\d.]+)\s*,\s*(-?[\d.]+)\s*,\s*(-?[\d.]+)\s*\)/gu)]
      .map((match) => [Number(match[1]), Number(match[2]), Number(match[3])] as const);
    const time = number(textAttribute(token, "time")) ?? 0;
    if (typeof layer !== "number" || points.length === 0) { this.comment(token, "only moves of numbered layers along a path are converted"); return; }
    if (points.length > 1)
      this.report.approximate("move.path", "a move along several points goes straight to the last one", this.at(token));
    const [x, y, opacity] = points.at(-1)!;
    const state = this.layerState(layer);
    state.x = x; state.y = y; state.opacity = opacity;
    if (state.sprite !== undefined) {
      const [screenWidth] = this.context.screen;
      const size = state.path === undefined ? undefined : this.context.media.size(state.path);
      const offset = Math.round(x + (size?.[0] ?? 0) / 2 - screenWidth / 2);
      this.report.approximate("move.character", "a character move becomes an offset from the centre slot", this.at(token));
      this.command(`[move ${state.sprite.alias} center x=${offset} duration=${ms(time)} wait=false]`, "move");
      return;
    }
    if (state.path === undefined) { this.comment(token, "the layer shows no image"); return; }
    const name = this.context.collecting ? state.storage! : this.context.media.name("bg", state.path);
    const ease = textAttribute(token, "accel");
    const easing = ease === undefined || Number(ease) === 0 ? "" : Number(ease) > 0 ? " ease=inQuad" : " ease=outQuad";
    this.command(`[image layer${layer} ${quote(name)} x=${x} y=${y}${opacity < 255 ? ` alpha=${Number((opacity / 255).toFixed(3))}` : ""} z=${layer} duration=${ms(time)}${easing}]`, "move");
  }

  /** A message layer covering most of the screen is a novel-style (NVL) page. */
  private position(token: KagToken & {kind: "tag"}): void {
    if (this.config.nvl !== "auto") return;
    const width = number(textAttribute(token, "width")), height = number(textAttribute(token, "height"));
    if (width === undefined || height === undefined) return;
    const [screenWidth, screenHeight] = this.context.screen;
    const full = width >= screenWidth * 0.8 && height >= screenHeight * 0.6;
    if (full === this.nvl) return;
    this.flushText();
    this.nvl = full;
    this.out.push(full ? "[nvl]" : "[adv]");
    this.report.convert(full ? "nvl" : "adv");
  }
}

/**
 * KAG names that would share a Story variable with another (`f.ＨＰ` and
 * `f.HP` are both `f_HP`, since Story reads names in NFKC; `f.a$` and
 * `f.a_u0024` spell alike) -> a Story variable of their own. The name
 * written as Story spells it keeps the variable; each other one gets
 * `_` and six hex digits of its own hash, so the choice does not depend on
 * which file uses it first. Reported under `renamed`, with where each was
 * first used.
 */
export function kagVariableRenames(spellings: ReadonlyMap<string, ReadonlyMap<string, string>>, report: ImportReport): Map<string, string> {
  const renames = new Map<string, string>();
  for (const [variable, names] of spellings) {
    if (names.size < 2) continue;
    for (const name of [...names.keys()].sort()) {
      const dot = name.indexOf(".");
      if (`${name.slice(0, dot)}_${name.slice(dot + 1)}` === variable) continue;
      const renamed = `${variable}_${createHash("sha1").update(name, "utf8").digest("hex").slice(0, 6)}`;
      renames.set(name, renamed);
      report.renamed.set(name, renamed);
      report.approximate("variable.sameStoryName", "KAG variables whose names differ only in width or form read as one Story name; " +
        "each but the one written as Story spells it gets a variable of its own (see renamed)", names.get(name)!);
    }
  }
  return renames;
}

export type {KagAttribute, KagFile};

const subroutineJump = "a jump to a label that is also called (or that a called label jumps to) calls it and then returns, " +
  "as KAG's [return] there returns from the first call; a chain of more than 256 such jumps without a return stops the story (PXVM7604)";

/** Who a line is said by, for telling whether the next line may go on in its message. */
function speakerKey(speaker: Speaker | undefined): string | undefined {
  return speaker === undefined ? undefined : "alias" in speaker ? speaker.alias : `"${speaker.label}`;
}
