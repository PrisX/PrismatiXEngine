import {writeFile, mkdir, readFile} from "node:fs/promises";
import {dirname, join} from "node:path";

import type {StoryAssetCategory} from "@prisx/prismatix-authoring-sdk";

import {assignmentLine, convertLiteral, ExpressionError, ExpressionWriter, literalText, parseForeignAssignment, parseForeignExpression,
  safeIdentifier, scopedName, storyNameOf, writtenName, type ExpressionNode, type NameMapper, type VariableTable}
  from "../foreign/expression.js";
import {lastStoryLine, leaves, RegionReader} from "../foreign/flow.js";
import {escapeText, textLine, token as quote, type Speaker} from "../foreign/prose.js";
import {labelName} from "../foreign/project.js";
import type {ImportReport} from "../foreign/report.js";
import type {RenpyImportConfig} from "./config.js";
import type {RenpyFlow} from "./flow.js";
import {collapseSay, lastLine, nodeSource, pythonLiteral, readString, splitArguments, callExpression, type RpyNode} from "./parser.js";
import {keyword, layeredSelection, type LayeredImage, type RenpyCharacter, type RenpyImage, type RenpyMedia} from "./project.js";
import {renpyText} from "./text.js";
import type {LabelParameter, RenpyFacts} from "./labels.js";

/**
 * Translates Ren'Py statements into Story lines. `show`/`scene`/`hide`
 * stage their change without a fade and a `with` reveals everything staged
 * with `[transition]`, as Ren'Py's `with` does. A menu becomes a
 * `[choice]` block whose options hold their blocks indented under them;
 * `while` becomes `[while]`. Python, screens, ATL and anything else without
 * a Story equivalent stay as marked comments.
 */

export interface RenpyFile {
  /** Path below game/, with `/`. */
  readonly path: string;
  readonly scene: string;
  readonly nodes: readonly RpyNode[];
}

/** A Story character the import writes. */
export interface StoryCharacter {
  readonly alias: string;
  displayName: string;
  nameColor?: string;
  readonly aliases: Set<string>;
  /** Expression alias -> project asset path (image or .pxportrait). */
  readonly expressions: Map<string, {name: string; path: string}>;
}

export interface RenpyTranslation {
  readonly locale: string;
  /** `script.rpy:12` -> the translated statements. */
  readonly byLocation: ReadonlyMap<string, readonly RpyNode[]>;
  /** A normalized original line (`e "Hello"`) -> the translated statements. */
  readonly byOriginal: ReadonlyMap<string, readonly RpyNode[]>;
  readonly strings: ReadonlyMap<string, string>;
  readonly used: Set<string>;
}

export interface RenpyContext {
  readonly config: RenpyImportConfig;
  readonly report: ImportReport;
  readonly table: VariableTable;
  readonly media: RenpyMedia;
  readonly project: string;
  readonly characters: ReadonlyMap<string, RenpyCharacter>;
  readonly images: ReadonlyMap<string, readonly RenpyImage[]>;
  readonly layered: ReadonlyMap<string, LayeredImage>;
  readonly audio: ReadonlyMap<string, string>;
  readonly transitions: ReadonlyMap<string, string>;
  /** label -> scene. */
  readonly labels: ReadonlyMap<string, string>;
  /** label -> where it is first defined (jumps go there). */
  readonly firstAt: ReadonlyMap<string, string>;
  /** Where a label (or `menu name:`) is defined -> its unique Story label (storyLabelNames). */
  readonly labelAt: ReadonlyMap<string, string>;
  /** What the learning pass found out about labels; settled before the passes that write. */
  readonly facts: RenpyFacts;
  /** The first reading pass, which only learns facts and names. */
  readonly learning?: boolean;
  /** Story variable -> each Ren'Py spelling read as it, with where it was first met. */
  readonly spellings: Map<string, Map<string, string>>;
  /** Which labels run as Story subroutines, and their parameters (renpyFlow). */
  readonly flow: RenpyFlow;
  /** Game variables the scripts declare (`default`/`define`): a label parameter may not share a name with one. */
  readonly globals: ReadonlySet<string>;
  /** Tags `scene` shows: backgrounds. */
  readonly backgrounds: ReadonlySet<string>;
  readonly storyCharacters: Map<string, StoryCharacter>;
  readonly collecting: boolean;
  readonly translation?: RenpyTranslation;
  /** Where translation findings go while a locale pass discards the rest of its report. */
  readonly translationReport?: ImportReport;
}

/** A Ren'Py name: letters, digits and `_` of any script. */
const pyName = "[\\p{ID_Start}_][\\p{ID_Continue}]*";
const labelWord = "[\\p{ID_Continue}.]+";

const statementKeywords = new Set(["label", "menu", "if", "elif", "else", "while", "jump", "call", "return", "pass",
  "define", "default", "python", "init", "image", "layeredimage", "scene", "show", "hide", "with", "play", "queue",
  "stop", "voice", "pause", "window", "nvl", "screen", "transform", "style", "translate", "extend", "camera",
  "testcase", "rpy", "early", "$", "for", "try", "renpy"]);

const positions: Readonly<Record<string, string>> = {
  left: "left", right: "right", center: "center", truecenter: "center", topleft: "left", topright: "right",
  offscreenleft: "offstage-left", offscreenright: "offstage-right",
};

interface Say {
  readonly who?: {readonly variable: string} | {readonly literal: string};
  readonly attributes: readonly string[];
  readonly what: string;
  readonly rest: string;
}

/** Parses a say statement: `[who] [attributes] "what" [with T] [(args)] [id x] [nointeract]`. */
export function parseSay(text: string): Say | undefined {
  const first = readString(text, 0);
  const rest = (end: number) => text.slice(end).trim();
  if (first !== undefined) {
    const after = text.slice(first.end).trimStart();
    const second = readString(after, 0);
    if (second !== undefined) return {who: {literal: first.value}, attributes: [], what: second.value, rest: rest(text.length - after.length + second.end)};
    return {attributes: [], what: first.value, rest: rest(first.end)};
  }
  const who = /^([\p{ID_Start}_][\p{ID_Continue}.]*)((?:\s+[-@]?[\p{ID_Continue}]+)*)\s+/u.exec(text);
  if (who === null || statementKeywords.has(who[1]!)) return undefined;
  const body = readString(text, who[0].length);
  if (body === undefined) return undefined;
  return {who: {variable: who[1]!}, attributes: who[2]!.trim().split(/\s+/u).filter(Boolean), what: body.value, rest: rest(body.end)};
}

const normalize = (text: string) => text.replace(/\s+/gu, " ").trim();

function seconds(text: string | undefined): number | undefined {
  if (text === undefined) return undefined;
  const value = Number(text);
  return Number.isFinite(value) && value >= 0 ? value : undefined;
}

const ms = (value: number) => `${Math.round(value * 1000)}ms`;

export class RenpyConverter {
  private readonly writer: ExpressionWriter;
  private file!: RenpyFile;
  private out: string[] = [];
  private nvl = false;
  private voice: string | undefined;
  private menuSerial = 0;
  private loopSerial = 0;
  private globalLabel = "";
  /**
   * The label whose lines are being converted, and the parameters its lines
   * see (Ren'Py name in NFKC -> Story name scoped to its subroutine): its
   * own, or those of the subroutine whose lines it is inside.
   */
  private currentLabel: string | undefined;
  private parameters = new Map<string, string>();
  /** The last top-level label (the one the next may be run into from), and the parameters its lines saw. */
  private lastTop: string | undefined;
  private lastTopParameters = new Map<string, string>();
  /** The label called last on the way to this line: `_return` holds what it gave back (undefined: not known). */
  private lastCall: string | undefined;
  /** Where the statement being converted is (for the report). */
  private location = "";
  /** The file's lines (menus collect option bodies elsewhere while they convert them). */
  private main: string[] = [];
  /** The subroutine whose lines are being written (RenpyFlow.regions), where its label is in `main`, and its parameters. */
  private region: string | undefined;
  private regionStart = -1;
  private regionParameters = new Map<string, string>();
  /** How far storyRegion has read `main` from regionStart. */
  private regionReader = new RegionReader();
  /** Shown characters: tag -> attributes. */
  private shown = new Map<string, string[]>();
  private layers = new Set<string>();
  private lastSay: {index: number; speaker: Speaker | undefined; text: string} | undefined;
  readonly used = new Set<string>();
  /** Every game variable any converted file used (for label parameters' names after the first pass). */
  readonly everUsed = new Set<string>();

  constructor(private readonly context: RenpyContext) {
    this.writer = new ExpressionWriter(context.table);
  }

  private get report(): ImportReport { return this.context.report; }
  private where(node: RpyNode): string { return `${node.file}:${node.line}`; }

  async convert(file: RenpyFile): Promise<string[]> {
    this.file = file;
    this.out = [`; Imported from game/${file.path} by prismatix import renpy; untranslated parts stay in comments.`];
    this.nvl = false; this.voice = undefined; this.menuSerial = 0; this.loopSerial = 0; this.globalLabel = "";
    this.currentLabel = undefined; this.parameters = new Map(); this.lastTop = undefined; this.lastCall = undefined;
    this.main = this.out; this.region = undefined; this.regionStart = -1; this.regionParameters = new Map();
    this.regionReader = new RegionReader();
    this.shown = new Map(); this.layers = new Set(); this.lastSay = undefined; this.used.clear();
    await this.block(file.nodes, true);
    const last = lastStoryLine(this.out);
    if (last === undefined || !/^\[(?:jump|end)\b/u.test(last)) this.out.push("[return]", "[end]");
    return this.out;
  }

  private untranslated(kind: string, node: RpyNode, why: string, lines = nodeSource(node)): void {
    this.report.untranslate(kind, this.where(node), lines, why);
    this.out.push(`; RENPY UNTRANSLATED ${kind} (game/${node.file}:${node.line}-${lastLine(node)}) — ${why}; never run:`);
    for (const line of lines) this.out.push(`; | ${line.replace(/\s+$/u, "")}`);
  }

  private async block(nodes: readonly RpyNode[], top = false): Promise<void> {
    for (let index = 0; index < nodes.length; index += 1) {
      const node = nodes[index]!;
      this.location = this.where(node);
      if (/^if\b/u.test(node.text)) {
        const chain = [node];
        while (/^(?:elif\b|else\s*:)/u.test(nodes[index + 1]?.text ?? "")) chain.push(nodes[++index]!);
        await this.conditional(chain);
        continue;
      }
      await this.statement(node, top);
    }
  }

  // ---- names and expressions ---------------------------------------------

  private readonly names: NameMapper = (name) => {
    const persistent = new RegExp(`^persistent\\.(${pyName})$`, "u").exec(name);
    if (persistent !== null) {
      const variable = `persistent_${storyNameOf(persistent[1]!)}`;
      this.context.table.declare(variable, "profile");
      this.used.add(variable);
      return {name: variable};
    }
    const plain = new RegExp(`^(?:store\\.)?(${pyName})$`, "u").exec(name);
    if (plain === null) return {error: `${name} is Ren'Py or Python state, which Story cannot read`};
    // A parameter of the label being converted is the subroutine's own (Python reads names in NFKC).
    const source = plain[1]!.normalize("NFKC");
    const parameter = name.startsWith("store.") ? undefined : this.parameters.get(source);
    if (parameter !== undefined) return {name: parameter};
    if (source === "_return") return {name: this.variable(this.returnRead())};
    const variable = this.variable(storyNameOf(plain[1]!));
    if (this.context.learning) {
      this.context.facts.read(this.currentLabel, source);
      let spellings = this.context.spellings.get(variable);
      if (spellings === undefined) this.context.spellings.set(variable, spellings = new Map());
      if (!spellings.has(plain[1]!)) spellings.set(plain[1]!, this.location);
    }
    return {name: variable};
  };

  /** A game variable this file uses. */
  private variable(name: string): string {
    this.context.table.declare(name, "session");
    this.used.add(name);
    this.everUsed.add(name);
    return name;
  }

  /**
   * The variable `_return` is read from here: the one the label called last
   * leaves its value in (labels.ts RenpyFacts), reported when that cannot be told.
   */
  private returnRead(): string {
    const facts = this.context.facts;
    const kinds = "Story keeps each kind of returned value in its own variable (_return, _return_text, _return_number, _return_flag) " +
      "and this line reads _return: check it reads the one it needs";
    if (this.lastCall !== undefined) {
      const results = facts.results(this.lastCall);
      if (results.size === 1) return [...results][0]!;
      if (results.size > 1) this.report.approximate("return.mixed", `the label called before this line returns values of different kinds; ${kinds}`, this.location);
    } else if (facts.mixedReturns)
      this.report.approximate("return.unknown", `this line reads _return where it cannot be told which label gave it; ${kinds}`, this.location);
    return "_return";
  }

  private expression(source: string): ExpressionNode {
    const node = parseForeignExpression(source, "python", this.names);
    this.context.table.noteExpression(node);
    return node;
  }

  private condition(source: string, node: RpyNode): string {
    try { return this.writer.condition(this.expression(source)); }
    catch (error) {
      if (!(error instanceof ExpressionError)) throw error;
      this.untranslated("condition", node, `the condition ${error.message}; written as false`, [source]);
      return "false";
    }
  }


  /** `x = None`: Story has no None; the variable gets the empty value of its type (reported). */
  private noteNone(value: ExpressionNode, node: RpyNode): void {
    if (value.kind === "literal" && value.value === null) reportNone(this.report, this.where(node));
  }

  private python(code: string, node: RpyNode): void {
    const pause = /^renpy\.pause\(\s*([\d.]*)\s*(?:,.*)?\)$/u.exec(code.trim());
    if (pause !== null && pause[1] !== "") { this.out.push(`[wait ${ms(Number(pause[1]))}]`); this.report.convert("wait"); return; }
    const lines: string[] = [];
    try {
      for (const statement of code.split(";").map((part) => part.trim()).filter(Boolean)) {
        const assignment = parseForeignAssignment(statement, "python", this.names);
        this.noteNone(assignment.value, node);
        lines.push(assignmentLine(this.context.table, this.writer, assignment));
      }
    } catch (error) {
      if (!(error instanceof ExpressionError)) throw error;
      this.untranslated("python", node, `Python ${error.message}`);
      return;
    }
    this.out.push(...lines);
    this.report.convert("variable", lines.length);
  }

  // ---- statements ---------------------------------------------------------

  private async statement(node: RpyNode, top: boolean): Promise<void> {
    const text = node.text;
    const word = /^(\$|[A-Za-z_]\w*)/u.exec(text)?.[1] ?? "";
    switch (word) {
      case "label": return this.label(node, top);
      case "menu": return this.menu(node);
      case "while": return this.loop(node);
      case "jump": case "call": return this.transfer(node, word);
      case "return": this.returnStatement(node); return;
      case "pass": return;
      case "$": this.python(text.slice(1).trim(), node); return;
      case "define": case "default": {
        // Characters, audio names, transitions, settings and literal values were read before translation.
        const define = /^(?:define|default)\s+(?:-?\d+\s+)?([\p{ID_Continue}.]+)\s*=\s*(.+)$/su.exec(text);
        if (define === null) { this.untranslated(word, node, "a declaration Story cannot read"); return; }
        const [, name, value] = define as unknown as [string, string, string];
        const call = callExpression(value)?.name ?? "";
        if (pythonLiteral(value) !== undefined || /^(?:config|gui|build|style|preferences|_?renpy|define|audio)\./u.test(name) ||
            /^(?:Character|DynamicCharacter|NVLCharacter|ADVCharacter|Dissolve|Fade|ImageDissolve|MoveTransition|Pixellate|CropMove|PushMove|AlphaDissolve|ComposeTransition|MultipleTransition)$/u.test(call) ||
            this.context.transitions.has(name)) return;
        this.untranslated(word, node, "a Python value that is not a literal");
        return;
      }
      case "image": case "layeredimage": return;
      case "init":
        if (/^init(?:\s+-?\d+)?\s*:$/u.test(text)) { await this.block(node.children, top); return; }
        if (/^init\s+offset\b/u.test(text)) return;
        this.untranslated("python", node, "init python code"); return;
      case "python": this.untranslated("python", node, "a Python block"); return;
      case "screen": this.untranslated("screen", node, "a screen in screen language; rebuild it as a TSX screen"); return;
      case "transform": this.untranslated("transform", node, "an ATL transform"); return;
      case "style": this.untranslated("style", node, "a style; restyle the HUD or screens instead"); return;
      case "translate": this.untranslated("translate", node, "a translation outside tl/"); return;
      case "testcase": case "camera": case "rpy": this.untranslated(word, node, `a ${word} statement`); return;
      case "scene": return this.scene(node);
      case "show": return this.show(node);
      case "hide": return this.hide(node);
      case "with": this.transition(text.slice(4).trim(), node); return;
      case "play": case "queue": return this.play(node, word);
      case "stop": return this.stopAudio(node);
      case "voice": return this.voiceStatement(node);
      case "pause": {
        const time = seconds(text.slice(5).trim() || undefined);
        if (time !== undefined) { this.out.push(`[wait ${ms(time)}]`); this.report.convert("wait"); return; }
        // A bare pause waits for a click.
        this.out.push("[wait]");
        this.report.convert("wait");
        return;
      }
      case "window": {
        const mode = /^window\s+(show|hide|auto)/u.exec(text)?.[1];
        if (mode === "show" || mode === "hide") { this.out.push(`[hud ${mode === "show"}]`); this.report.convert("window"); }
        else { this.report.ignored(`window ${mode ?? ""}`.trim(), this.where(node)); this.out.push(`; RENPY ${text}`); }
        return;
      }
      case "nvl": {
        if (/^nvl\s+clear$/u.test(text)) { this.out.push("[nvl.clear]"); this.report.convert("nvl"); return; }
        this.report.ignored(text, this.where(node));
        this.out.push(`; RENPY ${text}`);
        return;
      }
      case "extend": return this.extend(node);
      case "if": return this.conditional([node]);
    }
    const say = parseSay(text);
    if (say !== undefined) { await this.say(say, node); return; }
    if (/^for\b|^try\b|^\w+\s*\(/u.test(text) || text.endsWith(":")) {
      this.untranslated("statement", node, "a statement with no Story equivalent");
      return;
    }
    this.report.unsupported(word || "statement", this.where(node));
    this.untranslated("statement", node, "a statement with no Story equivalent");
  }

  /** The Story label of a label as jumps name it (its first definition). */
  private storyLabel(name: string): string {
    const at = this.context.firstAt.get(name);
    return (at === undefined ? undefined : this.context.labelAt.get(at)) ?? labelName(name);
  }

  /** A label parameter's Story name: its own, or with `_` added while a game variable has that name. */
  private parameterName(name: string): string {
    let story = storyNameOf(name);
    while (this.context.globals.has(story)) story = `${story}_`;
    return story;
  }

  /** A jump to, or running into, a label Story runs as a subroutine: it is called, then returns from here (renpyFlow). */
  private tailCall(target: string, scene: string | undefined, node: RpyNode | undefined): void {
    const at = node === undefined ? this.file.path : this.where(node);
    const passed = this.callArguments(undefined, target);
    if ("error" in passed) this.report.approximate("jump.parameters", "a jump to (or running into) a label whose parameter's default " +
      "Story cannot work out: the parameter starts empty (0, \"\" or false); set it by hand", at);
    this.dynamicParameters(target, at);
    if (this.context.learning) this.context.facts.jump(this.currentLabel ?? this.lastTop, target);
    this.out.push(`[call ${this.storyLabel(target)}${scene === undefined ? "" : ` scene=${scene}`}${
      "error" in passed ? "" : passed.arguments.map((argument) => ` ${argument}`).join("")}]`, "[return]", "[end]");
    this.report.approximate("jump.subroutine", "a jump to (or into) a label that is also called, or that is jumped to from a called label, " +
      "calls it and then returns, as Ren'Py's return does; a chain of more than 256 such jumps without a return stops the story (PXVM7604)", at);
  }

  /**
   * Ren'Py keeps a called label's parameters while its call lasts, so a
   * label it jumps to or calls may read them; in Story that label reads the
   * game variable of that name instead. Reported where it goes there.
   */
  private dynamicParameters(target: string, at: string): void {
    if (this.parameters.size === 0 || this.context.learning) return;
    const names = this.context.facts.readsOf(target, new Set(this.parameters.keys()));
    if (names.length === 0) return;
    this.report.approximate("label.dynamicParameter", "a label this line goes to (or one it goes on to) reads a parameter of the " +
      "label being run; Ren'Py keeps a label's parameters while its call lasts, but Story reads the game variable of that name there: " +
      "pass the value on by hand (for example set a game variable before this line)", at);
  }

  /**
   * The subroutine whose lines the next line is in, as Story reads them:
   * none once a [return] outside an [if], loop or choice has ended them.
   */
  private storyRegion(): string | undefined {
    if (this.region === undefined) return undefined;
    return this.regionReader.ended(this.main, this.regionStart) ? undefined : this.region;
  }

  /** The subroutine a label's lines belong to (RenpyFlow.regions), or undefined at the top level. */
  private regionOf(label: string): string | undefined {
    const flow = this.context.flow;
    if (flow.subroutines.has(label)) return label;
    const region = flow.regions.get(flow.inner.get(label) ?? label);
    // A label defined twice is laid out where it was first defined.
    return region !== undefined && this.context.labels.get(region) === this.file.scene ? region : undefined;
  }

  private async label(node: RpyNode, top = false): Promise<void> {
    const match = new RegExp(`^label\\s+(${labelWord})\\s*(\\(.*\\))?\\s*(?:hide\\s*)?:$`, "su").exec(node.text);
    if (match === null) { this.untranslated("label", node, "a label Story cannot read"); return; }
    let name = match[1]!;
    if (name.startsWith(".")) name = `${this.globalLabel}${name}`;
    else if (!name.includes(".")) this.globalLabel = name;
    const at = this.where(node);
    const story = this.context.labelAt.get(at) ?? labelName(name);
    // A second definition is reached only by running into it (jumps go to the first).
    const duplicate = this.context.firstAt.get(name) !== at;
    const last = lastStoryLine(this.out);
    const from = top ? this.lastTop : this.currentLabel;
    if (this.context.learning && !leaves(last) && from !== undefined) this.context.facts.jump(from, name);
    const subroutine = !duplicate && this.context.flow.subroutines.has(name);
    // Running into a subroutine from the line above: call it, as a jump
    // would. Nothing above it in its file: nothing runs into it.
    if (subroutine && !leaves(last)) {
      if (top && last === undefined) this.out.push("[end]");
      else {
        // Running on from a label's lines keeps the parameters they saw.
        const saved = this.parameters;
        if (top) this.parameters = this.lastTopParameters;
        this.tailCall(name, undefined, node);
        this.parameters = saved;
      }
    }
    // The lines above never run on into a label outside their subroutine
    // (RenpyFlow): a [return] there ends the subroutine's lines for Story.
    const open = top ? this.storyRegion() : undefined;
    const region = top ? duplicate ? open : this.regionOf(name) : undefined;
    if (open !== undefined && region !== open) this.out.push("[return]");
    const own = match[2] === undefined || !subroutine ? [] : this.context.flow.parameters.get(name) ?? [];
    const scoped = own.filter((parameter) => !parameter.star)
      .map((parameter) => ({parameter, slot: scopedName(this.parameterName(parameter.name), name)}));
    for (const {parameter, slot} of scoped) {
      if (parameter.literal !== undefined) this.context.table.setDefault(slot, parameter.literal);
      if (parameter.literal === null) reportNone(this.report, at);
    }
    // label shop(item, count=1): a Story subroutine `*shop item="" count=1`,
    // each parameter typed on its own and starting as its default (or empty).
    this.out.push(`*${story}${scoped.map(({parameter, slot}) => ` ${writtenName(slot)}=${this.parameterDefault(slot, parameter)}`).join("")}`);
    if (top) {
      this.lastTop = name;
      if (region === name) { this.region = name; this.regionStart = this.out.length - 1; }
      // A label inside a subroutine whose lines Story has already ended is at the top level.
      else this.region = region === open ? region : undefined;
    }
    this.report.convert("label");
    if (own.some((parameter) => parameter.star))
      this.report.approximate("label.parameters", "*args and **kwargs parameters are left out: the values passed to them are lost", at);
    if (scoped.length > 0) this.report.convert("label.parameters");
    const outerLabel = this.currentLabel;
    const outerParameters = this.parameters;
    this.currentLabel = name;
    this.lastCall = undefined;
    // Its own parameters; a label inside a subroutine's lines (or nested in
    // a label) sees those of the call it runs in, as in Ren'Py.
    if (match[2] !== undefined && subroutine) this.parameters = new Map(scoped.map(({parameter, slot}) => [parameter.name, slot]));
    else if (top) this.parameters = this.region !== undefined && this.region !== name ? this.regionParameters : new Map();
    if (top && this.region === name) this.regionParameters = this.parameters;
    await this.block(node.children);
    if (top) this.lastTopParameters = this.parameters;
    this.currentLabel = outerLabel;
    this.parameters = outerParameters;
  }

  /** A parameter's default in its label line: its literal, or the empty value of its type, typed as the subroutine uses it. */
  private parameterDefault(slot: string, parameter: LabelParameter): string {
    const type = this.context.table.type(slot);
    const value = convertLiteral(parameter.literal ?? null, type);
    return type === "number" && typeof value === "number" && Number.isInteger(value) ? `${value}.0` : literalText(value);
  }

  /** `return` and `return value`: the value goes to `_return` (labels.ts RenpyFacts), which Ren'Py sets and the caller reads. */
  private returnStatement(node: RpyNode): void {
    const value = node.text.slice("return".length).trim();
    if (value !== "") {
      try {
        const returned = this.expression(value);
        this.noteNone(returned, node);
        if (this.context.learning) this.context.facts.returned(this.currentLabel, this.where(node), returned);
        const target = this.variable(this.context.learning ? "_return" : this.context.facts.returnVariable(this.where(node)));
        this.out.push(assignmentLine(this.context.table, this.writer, {name: target, op: "=", value: returned}));
        this.report.convert("return.value");
      } catch (error) {
        if (!(error instanceof ExpressionError)) throw error;
        this.untranslated("return", node, `the returned value ${error.message}; _return is not set`, [value]);
      }
    }
    this.out.push("[return]", "[end]");
    this.report.convert("return");
  }

  private resolveLabel(target: string): {label: string; scene: string | undefined} | undefined {
    const name = target.startsWith(".") ? `${this.globalLabel}${target}` : target;
    const scene = this.context.labels.get(name);
    if (scene === undefined) return undefined;
    return {label: this.storyLabel(name), scene: scene === this.file.scene ? undefined : scene};
  }

  private transfer(node: RpyNode, kind: "jump" | "call"): void {
    const match = new RegExp(`^(?:jump|call)\\s+(expression\\s+.+|screen\\s+.+|${labelWord})\\s*(\\(.*\\))?(?:\\s+from\\s+\\w+)?$`, "su").exec(node.text);
    if (match === null || /^(?:expression|screen)\s/u.test(match[1]!)) {
      this.untranslated(kind, node, `a ${kind} to a computed label or a screen`);
      return;
    }
    const resolved = this.resolveLabel(match[1]!);
    if (resolved === undefined) {
      this.report.unsupported(`${kind}.unknownLabel`, this.where(node), "the label is not in the imported scripts; kept as a comment");
      this.out.push(`; RENPY ${node.text} — no label ${match[1]} in the imported scripts (game/${this.where(node)})`);
      return;
    }
    const full = match[1]!.startsWith(".") ? `${this.globalLabel}${match[1]}` : match[1]!;
    // A jump stays a [jump] within one subroutine's lines (or between top-level
    // labels); to a subroutine elsewhere it calls it and returns (RenpyFlow).
    const here = this.storyRegion();
    const there = resolved.scene === undefined ? this.regionOf(full) : this.context.flow.subroutines.has(full) ? full
      : this.context.flow.regions.get(this.context.flow.inner.get(full) ?? full);
    if (kind === "jump" && there !== here) {
      if (this.context.flow.subroutines.has(full)) {
        if (match[2] !== undefined) { this.untranslated(kind, node, "a jump with arguments"); return; }
        this.tailCall(full, resolved.scene, node);
        this.report.convert(kind);
        return;
      }
      this.untranslated(kind, node, there === undefined
        ? `a jump from inside the subroutine *${here} to ${full}; Story leaves a subroutine only by [return]`
        : `a jump to ${full}, inside the subroutine *${there}, which Story enters only by [call] at its start`);
      return;
    }
    if (this.context.learning) {
      if (kind === "call") this.context.facts.call(this.currentLabel, full);
      else this.context.facts.jump(this.currentLabel, full);
    }
    // call shop("axe", count=2): arguments by the label's parameter names.
    let callArguments: string[] = [];
    if (kind === "call") {
      const passed = this.callArguments(match[2]?.slice(1, -1), full, node);
      if ("error" in passed) { this.untranslated(kind, node, passed.error); return; }
      callArguments = passed.arguments;
      if (callArguments.length > 0) this.report.convert("call.arguments");
      this.dynamicParameters(full, this.where(node));
    } else if (match[2] !== undefined) { this.untranslated(kind, node, "a jump with arguments"); return; }
    this.out.push(`[${kind} ${resolved.label}${resolved.scene === undefined ? "" : ` scene=${resolved.scene}`}${
      callArguments.map((argument) => ` ${argument}`).join("")}]`);
    if (kind === "call") this.lastCall = full;
    this.report.convert(kind);
  }

  /**
   * `"axe", count=n + 1` as Story `name=value` arguments, positional ones
   * by the label's parameters. A parameter left out whose default is not a
   * literal gets it here, as Ren'Py works it out when the label is entered.
   */
  private callArguments(source: string | undefined, label: string, node?: RpyNode): {arguments: string[]} | {error: string} {
    const parameters = this.context.flow.parameters.get(label) ?? [];
    const plain = parameters.filter((parameter) => !parameter.star);
    const star = parameters.findIndex((parameter) => parameter.star);
    const positional = star < 0 ? plain : parameters.slice(0, star);
    const result: string[] = [];
    const given = new Set<string>();
    const pass = (parameter: LabelParameter, text: string, what: string): string | undefined => {
      const slot = scopedName(this.parameterName(parameter.name), label);
      try {
        const value = this.expression(text);
        if (node !== undefined) this.noteNone(value, node);
        // Checked as a [set] of the parameter would be (and typing it in the first pass).
        assignmentLine(this.context.table, this.writer, {name: slot, op: "=", value});
        result.push(`${writtenName(slot)}=${this.writer.value(value, 0, this.context.table.type(slot))}`);
        return undefined;
      } catch (error) {
        if (!(error instanceof ExpressionError)) throw error;
        return `${what} ${error.message}`;
      }
    };
    for (const [position, part] of (source === undefined ? [] : splitArguments(source)).entries()) {
      const named = new RegExp(`^(${pyName})\\s*=(?!=)\\s*(.+)$`, "su").exec(part.trim());
      const parameter = named === null ? positional[position] : plain.find((item) => item.name === named[1]!.normalize("NFKC"));
      if (parameter === undefined) return {error: named === null ? `the call passes more values than the label ${label} takes`
        : `the call passes ${named[1]}, which the label ${label} does not take`};
      if (given.has(parameter.name)) return {error: `the call gives ${parameter.name} twice`};
      given.add(parameter.name);
      const failed = pass(parameter, named?.[2] ?? part, `the value for ${parameter.name}`);
      if (failed !== undefined) return {error: failed};
    }
    for (const parameter of plain) {
      if (given.has(parameter.name)) continue;
      if (parameter.expression !== undefined) {
        const failed = pass(parameter, parameter.expression, `the call leaves out ${parameter.name}, whose default (${parameter.expression})`);
        if (failed !== undefined) return {error: `${failed}; pass ${parameter.name} in the call`};
      } else if (parameter.literal === undefined && node !== undefined)
        this.report.approximate("call.missingValue", "a call that leaves out a parameter without a default (Ren'Py stops with an " +
          "error there): the parameter starts empty (0, \"\" or false)", this.where(node));
    }
    return {arguments: result};
  }

  /** Runs `body` for each branch: `_return` still tells which label gave it after them only when no branch called one. */
  private async branches(blocks: readonly (() => Promise<void>)[]): Promise<void> {
    const before = this.lastCall;
    let changed = false;
    for (const block of blocks) {
      this.lastCall = before;
      await block();
      if (this.lastCall !== before) changed = true;
    }
    this.lastCall = changed ? undefined : before;
  }

  private async conditional(chain: readonly RpyNode[]): Promise<void> {
    await this.branches(chain.map((node, position) => async () => {
      const match = /^(if|elif)\s+(.+):$/su.exec(node.text);
      if (match !== null) this.out.push(`[${position === 0 ? "if" : "elseif"} ${this.condition(match[2]!, node)}]`);
      else this.out.push("[else]");
      await this.block(node.children);
    }));
    this.out.push("[endif]");
    this.report.convert("condition");
  }

  private async loop(node: RpyNode): Promise<void> {
    const match = /^while\s+(.+):$/su.exec(node.text);
    if (match === null) { this.untranslated("while", node, "a loop Story cannot read"); return; }
    await this.branches([async () => {
      this.out.push(`[while ${this.condition(match[1]!, node)}]`);
      await this.block(node.children);
    }]);
    this.out.push("[endwhile]");
    this.report.convert("while");
  }

  private translatedString(value: string): string {
    const translated = this.context.translation?.strings.get(value);
    if (translated !== undefined) this.context.translation!.used.add(`string:${value}`);
    return translated ?? value;
  }

  private async menu(node: RpyNode): Promise<void> {
    const match = new RegExp(`^menu\\s*((?:${labelWord})?)\\s*(\\(.*\\))?\\s*:$`, "su").exec(node.text);
    if (match === null) { this.untranslated("menu", node, "a menu Story cannot read"); return; }
    if (match[1] !== "") {
      const name = match[1]!.startsWith(".") ? `${this.globalLabel}${match[1]}` : match[1]!;
      this.out.push(`*${this.context.labelAt.get(this.where(node)) ?? this.storyLabel(name)}`);
      this.lastCall = undefined;
    }
    const serial = ++this.menuSerial;
    const options: {text: string; condition?: string; node: RpyNode}[] = [];
    for (const child of node.children) {
      if (/^set\s/u.test(child.text)) {
        this.report.approximate("menu.set", "a menu set (options chosen once) shows every option each time", this.where(child));
        continue;
      }
      const choice = readString(child.text, 0);
      const rest = choice === undefined ? "" : child.text.slice(choice.end).trim();
      if (choice !== undefined && rest.endsWith(":")) {
        const conditionText = /^(?:\(.*\)\s*)?if\s+(.+):$/su.exec(rest)?.[1];
        options.push({text: choice.value, ...(conditionText === undefined ? {} : {condition: this.condition(conditionText, child)}), node: child});
        continue;
      }
      const say = parseSay(child.text);
      if (say !== undefined) { await this.say(say, child); continue; }
      this.untranslated("menu", child, "a menu item Story cannot read");
    }
    // Ren'Py goes on past a menu with no choice to show; a Story choice needs one.
    if (options.length === 0) {
      this.report.approximate("menu.empty", "a menu with no choices goes on past it, as Ren'Py does; its caption waits for a click", this.where(node));
      return;
    }
    const prefix = `menu${serial}`;
    // Each option's block is its body, the lines after it; a closing jump is
    // its `-> label`. Only a block holding a label (nothing may jump into an
    // option's body) keeps a label of its own after the choice.
    const bodies: {lines: string[]; labelled: boolean}[] = [];
    await this.branches(options.map((option) => async () => {
      const saved = this.out;
      this.out = [];
      await this.block(option.node.children);
      const lines = this.out;
      this.out = saved;
      bodies.push({lines, labelled: lines.some((line) => /^\s*\*/u.test(line))});
    }));
    const labelled = bodies.some((body) => body.labelled);
    this.out.push("[choice]");
    for (const [position, option] of options.entries()) {
      const rendered = renpyText(this.translatedString(option.text), {variable: (expression) => this.textVariable(expression), textSize: this.context.config.textSize});
      const text = rendered.segments.join(" ").trim() || "…";
      const shown = text.includes("->") || text.startsWith("\"") ? JSON.stringify(text) : text;
      const body = bodies[position]!;
      const condition = option.condition === undefined ? "" : ` if ${option.condition}`;
      let lines = body.lines;
      let target = "";
      if (body.labelled) {
        target = ` ${prefix}-${position + 1}`;
        lines = [];
        this.report.approximate("menu.label", "an option's block that holds a label stays a label of its own after the choice", this.where(option.node));
      } else {
        const jump = /^\[jump ([^\]]+)\]$/u.exec(lines.at(-1) ?? "");
        if (jump !== null) { target = ` ${jump[1]}`; lines = lines.slice(0, -1); }
        if (lines.length > 0) this.report.convert("menu.body");
      }
      // Indented as formatStory writes a body (indentation is only for reading).
      this.out.push(target === "" && condition === "" ? `- ${shown}` : `- ${shown} ->${target}${condition}`,
        ...lines.map((line) => line.trim() === "" ? "" : `  ${line}`));
      this.report.convert("choice");
    }
    this.out.push("[endchoice]");
    if (!labelled) return;
    // The labelled blocks come after the choice; the others go on past them.
    this.out.push(`[jump ${prefix}-end]`);
    for (const [position, body] of bodies.entries()) {
      if (!body.labelled) continue;
      this.out.push(`*${prefix}-${position + 1}`, ...body.lines, `[jump ${prefix}-end]`);
    }
    this.out.push(`*${prefix}-end`);
  }

  // ---- text ---------------------------------------------------------------

  private textVariable(expression: string): string | undefined {
    try {
      const node = this.expression(expression);
      return node.kind === "variable" ? writtenName(node.name) : undefined;
    } catch { return undefined; }
  }

  private speaker(say: Say, node: RpyNode): {speaker: Speaker | undefined; character?: RenpyCharacter} {
    if (say.who === undefined) {
      const narrator = this.context.characters.get("narrator");
      return {speaker: undefined, ...(narrator === undefined ? {} : {character: narrator})};
    }
    if ("literal" in say.who) return {speaker: {label: this.translatedString(say.who.literal)}};
    const character = this.context.characters.get(say.who.variable);
    if (character === undefined) {
      this.report.approximate("say.unknownSpeaker", "a speaker that is not a Character is shown by its variable name", this.where(node));
      return {speaker: {label: say.who.variable}};
    }
    if (character.name === null) return {speaker: undefined, character};
    if (character.dynamic)
      this.report.approximate("character.dynamic", "a DynamicCharacter shows a fixed name", character.at);
    const story = this.characterFor(character);
    return {speaker: {alias: story.alias, name: story.displayName}, character};
  }

  /** The Story character a Ren'Py Character speaks as. */
  characterFor(character: RenpyCharacter): StoryCharacter {
    const tag = character.image ?? (this.context.images.has(character.variable) || this.context.layered.has(character.variable)
      ? character.variable : undefined);
    const alias = storyNameOf(tag ?? character.variable);
    let story = this.context.storyCharacters.get(alias);
    if (story === undefined) {
      story = {alias, displayName: alias, aliases: new Set(), expressions: new Map()};
      this.context.storyCharacters.set(alias, story);
    }
    if (character.name !== null && character.name !== undefined) story.displayName = character.name;
    if (character.color !== undefined) story.nameColor = character.color;
    if (character.variable !== alias && /^[A-Za-z0-9][A-Za-z0-9._-]*$/u.test(character.variable)) story.aliases.add(character.variable);
    return story;
  }

  /** The translated statements for a source say, when the locale has a matching single say. */
  private translatedSay(node: RpyNode, source: Say): Say | undefined {
    const translation = this.context.translation;
    if (translation === undefined) return undefined;
    const key = `${node.file}:${node.line}`;
    let block = translation.byLocation.get(key);
    if (block === undefined) block = translation.byOriginal.get(normalize(node.text));
    if (block === undefined) {
      (this.context.translationReport ?? this.report).approximate(`translation.${translation.locale}.missing`, "a line with no translation keeps the source text", this.where(node));
      return undefined;
    }
    translation.used.add(key);
    const says = block.map((item) => parseSay(item.text));
    if (says.length !== 1 || says[0] === undefined) {
      (this.context.translationReport ?? this.report).approximate(`translation.${translation.locale}.structure`,
        "a translation that is not one line of dialogue keeps the source text", this.where(node));
      return undefined;
    }
    return {...source, what: says[0].what};
  }

  private async say(source: Say, node: RpyNode): Promise<void> {
    const {speaker, character} = this.speaker(source, node);
    const translated = this.translatedSay(node, source);
    const nvl = character?.nvl === true;
    if (nvl !== this.nvl) { this.out.push(nvl ? "[nvl]" : "[adv]"); this.nvl = nvl; this.report.convert(nvl ? "nvl" : "adv"); }
    if (source.who !== undefined && "variable" in source.who && source.attributes.length > 0) {
      const tag = character?.image ?? source.who.variable;
      if (this.shown.has(tag)) await this.showCharacter(tag, source.attributes, undefined, node, true);
      else this.report.approximate("say.attributes", "say attributes of a character not on screen (a side image) are left out", this.where(node));
    }
    const render = (what: string, report: boolean): string[] => {
      const triple = /^[^"']*(?:"""|''')/u.test(node.text);
      const paragraphs = triple && what.includes("\n\n") ? what.split(/\n\s*\n/u) : [what];
      const segments: string[] = [];
      for (const paragraph of paragraphs) {
        const rendered = renpyText(`${character?.prefix ?? ""}${collapseSay(paragraph)}${character?.suffix ?? ""}`,
          {variable: (expression) => this.textVariable(expression), textSize: this.context.config.textSize});
        if (report) for (const [key, note] of rendered.notes) this.report.approximate(key, note, this.where(node));
        segments.push(...rendered.segments);
      }
      return segments;
    };
    let segments = render(source.what, this.context.translation === undefined);
    if (translated !== undefined) {
      const localized = render(translated.what, false);
      if (localized.length === segments.length) segments = localized;
      else (this.context.translationReport ?? this.report).approximate(`translation.${this.context.translation!.locale}.structure`,
        "a translation with a different number of click waits keeps the source text", this.where(node));
    }
    if (character?.prefix !== undefined || character?.suffix !== undefined) this.report.convert("text.prefixSuffix");
    if (this.voice !== undefined) { this.out.push(this.voice); this.voice = undefined; }
    for (const segment of segments) {
      const text = segment.trim() === "" ? "…" : segment;
      this.lastSay = {index: this.out.length, speaker, text};
      this.out.push(textLine(speaker, text));
      this.report.convert(speaker === undefined ? "narration" : "dialogue");
    }
    const transition = /^with\s+(.+)$/u.exec(source.rest)?.[1];
    if (transition !== undefined) this.transition(transition, node);
  }

  /** The translated text of an `extend` line, when the locale has one. */
  private translatedExtend(node: RpyNode): string | undefined {
    const translation = this.context.translation;
    if (translation === undefined) return undefined;
    const key = `${node.file}:${node.line}`;
    const block = translation.byLocation.get(key) ?? translation.byOriginal.get(normalize(node.text));
    const report = this.context.translationReport ?? this.report;
    if (block === undefined) {
      report.approximate(`translation.${translation.locale}.missing`, "a line with no translation keeps the source text", this.where(node));
      return undefined;
    }
    translation.used.add(key);
    const item = block.length === 1 && /^extend\s/u.test(block[0]!.text) ? block[0]! : undefined;
    const value = item === undefined ? undefined : readString(item.text, item.text.indexOf(" ") + 1)?.value;
    if (value === undefined) report.approximate(`translation.${translation.locale}.structure`,
      "a translation that is not one extend line keeps the source text", this.where(node));
    return value;
  }

  private extend(node: RpyNode): void {
    const value = readString(node.text, node.text.indexOf(" ") + 1);
    if (value === undefined || this.lastSay === undefined) { this.untranslated("extend", node, "extend without a line before it"); return; }
    const source = this.translatedExtend(node) ?? value.value;
    const rendered = renpyText(collapseSay(source), {variable: (expression) => this.textVariable(expression), textSize: this.context.config.textSize});
    if (this.context.translation === undefined) for (const [key, note] of rendered.notes) this.report.approximate(key, note, this.where(node));
    // Story [extend]: the text goes on in the message on screen after a click.
    const text = rendered.segments.join("");
    if (this.voice !== undefined) { this.out.push(this.voice); this.voice = undefined; }
    this.out.push(textLine(undefined, `[extend]${text}`));
    this.lastSay = {...this.lastSay, text: `${this.lastSay.text}${text}`};
    this.report.convert("extend");
  }

  // ---- stage --------------------------------------------------------------

  private imageFor(tag: string, attributes: readonly string[]): RenpyImage | undefined {
    const images = this.context.images.get(tag) ?? [];
    const key = [...attributes].sort().join(" ");
    const exact = images.find((image) => [...image.attributes].sort().join(" ") === key);
    if (exact !== undefined) return exact;
    const containing = images.filter((image) => attributes.every((name) => image.attributes.includes(name)))
      .sort((left, right) => left.attributes.length - right.attributes.length);
    return containing[0];
  }

  /** Splits `show eileen happy at left with dissolve` into its parts. */
  private parseShow(text: string): {words: string[]; at?: string; as?: string; with?: string; behind?: string; zorder?: string; onlayer?: string} {
    const parts = text.split(/\s+(?=(?:at|as|with|behind|zorder|onlayer)\s)/u);
    const words = parts[0]!.trim().split(/\s+/u).slice(1);
    const result: {words: string[]; [key: string]: string | string[] | undefined} = {words};
    for (const part of parts.slice(1)) {
      const [key, ...rest] = part.trim().split(/\s+/u);
      result[key!] = rest.join(" ");
    }
    return result as never;
  }

  private stageImage(tag: string, attributes: readonly string[], node: RpyNode): {category: StoryAssetCategory; name: string} | undefined {
    const image = this.imageFor(tag, attributes);
    if (image === undefined) {
      this.report.missingAsset([tag, ...attributes].join(" "), this.where(node));
      return undefined;
    }
    if (image.unsupported !== undefined && image.file === undefined) {
      this.report.unsupported("image.definition", image.at, `${image.unsupported}; shows of it are kept as comments`);
      return undefined;
    }
    if (image.unsupported !== undefined)
      this.report.approximate("image.atl", `${image.unsupported}`, image.at);
    if (image.solid !== undefined) {
      const path = this.context.media.solid(image.solid);
      return {category: "bg", name: this.context.collecting ? path : this.context.media.generatedName("bg", path)};
    }
    if (!this.context.media.readable("bg", image.file!)) {
      this.report.unreadableAsset(image.file!);
      return undefined;
    }
    this.context.media.use("bg", image.file!);
    return {category: "bg", name: this.context.collecting ? image.file! : this.context.media.name("bg", image.file!)};
  }

  private scene(node: RpyNode): void {
    const parsed = this.parseShow(node.text);
    if (parsed.onlayer !== undefined && parsed.onlayer !== "master") { this.untranslated("scene", node, `a scene on layer ${parsed.onlayer}`); return; }
    this.out.push("[hide all transition=none]");
    if (this.layers.size > 0) { this.out.push("[image.hide all]"); this.layers.clear(); }
    this.shown.clear();
    let name: string | undefined;
    if (parsed.words.length === 0 || parsed.words[0] === "black") {
      const path = this.context.media.solid("#000000");
      name = this.context.collecting ? path : this.context.media.generatedName("bg", path);
    } else {
      const found = this.stageImage(parsed.words[0]!, parsed.words.slice(1), node);
      if (found === undefined) { this.out.push(`; RENPY ${node.text} — the image cannot be shown (game/${this.where(node)})`); }
      name = found?.name;
    }
    if (name !== undefined) { this.out.push(`[bg ${quote(name)} transition=none]`); this.report.convert("scene"); }
    if (parsed.at !== undefined) this.report.approximate("scene.at", "a transform on a background is left out", this.where(node));
    if (node.children.length > 0) this.untranslated("atl", node, "an ATL block", node.children.flatMap(nodeSource));
    if (parsed.with !== undefined) this.transition(parsed.with, node);
  }

  private async show(node: RpyNode): Promise<void> {
    if (/^show\s+(?:screen|layer)\b/u.test(node.text)) { this.untranslated("screen", node, "a screen or layer statement"); return; }
    const parsed = this.parseShow(node.text);
    const [tag, ...attributes] = parsed.words;
    if (tag === undefined) return;
    const position = parsed.at === undefined ? undefined : positions[parsed.at.split(/[\s,]+/u)[0]!];
    if (parsed.at !== undefined && position === undefined)
      this.report.approximate("show.at", "a transform Story has no slot for keeps the character where it was", this.where(node));
    for (const [key, value] of [["behind", parsed.behind], ["zorder", parsed.zorder], ["as", parsed.as]] as const)
      if (value !== undefined) this.report.approximate(`show.${key}`, `show ... ${key} is left out`, this.where(node));
    if (this.context.backgrounds.has(tag) && !this.context.config.imageLayers.has(tag)) {
      const found = this.stageImage(tag, attributes, node);
      if (found !== undefined) { this.out.push(`[bg ${quote(found.name)} transition=none]`); this.report.convert("show"); }
      else this.out.push(`; RENPY ${node.text} — the image cannot be shown (game/${this.where(node)})`);
    } else if (this.context.config.imageLayers.has(tag)) {
      const found = this.stageImage(tag, attributes, node);
      if (found !== undefined) {
        this.out.push(`[image ${safeIdentifier(tag)} ${quote(found.name)}]`);
        this.layers.add(tag);
        this.report.convert("image");
      } else this.out.push(`; RENPY ${node.text} — the image cannot be shown (game/${this.where(node)})`);
    } else await this.showCharacter(tag, attributes, position, node, true);
    if (node.children.length > 0) this.untranslated("atl", node, "an ATL block", node.children.flatMap(nodeSource));
    if (parsed.with !== undefined) this.transition(parsed.with, node);
  }

  /** Characters: one Story expression per attribute set, layered images as .pxportrait. */
  private async showCharacter(tag: string, given: readonly string[], position: string | undefined, node: RpyNode, staged: boolean): Promise<void> {
    const current = this.shown.get(tag) ?? [];
    let attributes = [...given];
    const layered = this.context.layered.get(tag);
    let expression: {alias: string; name: string; path: string} | undefined;
    const story = this.storyCharacter(tag);
    if (layered !== undefined) {
      // Attributes of the same group replace each other; others are kept.
      const groupOf = (name: string) => layered.attributes.find((item) => item.name === name)?.group;
      const kept = current.filter((name) => !given.some((other) => groupOf(other) !== undefined && groupOf(other) === groupOf(name)) && !given.includes(name));
      attributes = [...kept, ...given];
      const selection = layeredSelection(layered, attributes);
      if (selection === undefined) {
        this.report.missingAsset(`${tag} ${attributes.join(" ")}`, this.where(node));
        this.out.push(`; RENPY ${node.text} — ${tag} has no such layered attributes (game/${this.where(node)})`);
        return;
      }
      attributes = selection.attributes;
      const alias = attributes.join("_").replace(/[^A-Za-z0-9._-]/gu, "_") || "default";
      const path = `${this.context.config.assets}/_portraits/${tag}/${alias}.pxportrait`;
      await this.portrait(path, [...layered.always.map((file) => ({file, role: "base" as const})),
        ...selection.files.map((file) => ({file, role: "expression" as const}))]);
      expression = {alias, name: attributes.join(" ") || tag, path};
    } else {
      if (attributes.length === 0) attributes = current;
      let image = this.imageFor(tag, attributes);
      if (image === undefined && given.length > 0) {
        // Ren'Py keeps attributes the new ones do not replace.
        image = this.imageFor(tag, [...current.filter((name) => !given.includes(name)), ...given]);
      }
      if (image === undefined || image.file === undefined) {
        if (image?.unsupported !== undefined) this.report.unsupported("image.definition", image.at, `${image.unsupported}; shows of it are kept as comments`);
        else this.report.missingAsset([tag, ...attributes].join(" "), this.where(node));
        this.out.push(`; RENPY ${node.text} — the image cannot be shown (game/${this.where(node)})`);
        return;
      }
      if (!this.context.media.readable("sprite", image.file)) {
        this.report.unreadableAsset(image.file);
        this.out.push(`; RENPY ${node.text} — ${image.file} needs converting (game/${this.where(node)})`);
        return;
      }
      attributes = [...image.attributes];
      this.context.media.use("sprite", image.file);
      const alias = attributes.join("_").replace(/[^A-Za-z0-9._-]/gu, "_") || "default";
      expression = {alias: /^[A-Za-z0-9]/u.test(alias) ? alias : `e${alias}`, name: attributes.join(" ") || tag,
        path: this.context.media.projectPath(image.file)};
    }
    story.expressions.set(expression.alias, {name: expression.name, path: expression.path});
    // Ren'Py puts a character shown without `at` in the centre; Story would
    // arrange it with the others.
    const placed = position ?? (this.shown.has(tag) ? undefined : "center");
    this.shown.set(tag, attributes);
    this.out.push(`[show ${story.alias} ${expression.alias}${placed === undefined ? "" : ` ${placed}`}${staged ? " transition=none" : ""}]`);
    this.report.convert("show");
  }

  private storyCharacter(tag: string): StoryCharacter {
    const linked = [...this.context.characters.values()].find((character) => character.image === tag) ??
      this.context.characters.get(tag);
    if (linked !== undefined && linked.name !== null) return this.characterFor(linked);
    const alias = storyNameOf(tag);
    let story = this.context.storyCharacters.get(alias);
    if (story === undefined) {
      story = {alias, displayName: tag, aliases: new Set(), expressions: new Map()};
      this.context.storyCharacters.set(alias, story);
    }
    return story;
  }

  private async portrait(path: string, layers: readonly {file: string; role: "base" | "expression"}[]): Promise<void> {
    const sized = [];
    for (const layer of layers) {
      this.context.media.use("sprite", layer.file);
      const size = await this.context.media.loadSize(layer.file);
      if (size !== undefined) sized.push({path: this.context.media.projectPath(layer.file), x: 0, y: 0, width: size[0], height: size[1], role: layer.role});
    }
    if (this.context.collecting || sized.length === 0) return;
    const document = {format: "PrismatiXLayeredPortrait", schemaRevision: 1,
      width: Math.max(...sized.map((layer) => layer.width)), height: Math.max(...sized.map((layer) => layer.height)), layers: sized};
    const target = join(this.context.project, ...path.split("/"));
    const text = `${JSON.stringify(document)}\n`;
    const existing = await readFile(target, "utf8").catch(() => undefined);
    if (existing?.replace(/\r\n/gu, "\n") !== text) {
      await mkdir(dirname(target), {recursive: true});
      await writeFile(target, text, "utf8");
    }
    this.context.media.portraits.set(path, text);
  }

  private hide(node: RpyNode): void {
    if (/^hide\s+screen\b/u.test(node.text)) { this.untranslated("screen", node, "a screen statement"); return; }
    const parsed = this.parseShow(node.text);
    const tag = parsed.words[0];
    if (tag === undefined) return;
    if (this.layers.has(tag)) { this.out.push(`[image.hide ${safeIdentifier(tag)}]`); this.layers.delete(tag); }
    else if (this.context.backgrounds.has(tag)) this.report.approximate("hide.background", "hiding a background leaves it on screen", this.where(node));
    else {
      this.out.push(`[hide ${this.storyCharacter(tag).alias} transition=none]`);
      this.shown.delete(tag);
    }
    this.report.convert("hide");
    if (parsed.with !== undefined) this.transition(parsed.with, node);
  }

  /** `with <transition>`: reveal everything staged since the last one. */
  private transition(expression: string, node: RpyNode, depth = 0): void {
    const text = expression.trim();
    if (text === "None") return;
    const defined = this.context.transitions.get(text);
    if (defined !== undefined && depth < 8) { this.transition(defined, node, depth + 1); return; }
    const call = callExpression(text);
    const args = call === undefined ? [] : splitArguments(call.args);
    const approximate = (note: string) => this.report.approximate(`with.${call?.name ?? text}`, note, this.where(node));
    // Ren'Py's built-in transitions and our styles share their directions:
    // slideleft moves the new scene leftwards, wipeleft reveals it from the
    // right edge, irisout opens from the centre.
    const style = (chosen: string, time: number, extra = "") => this.out.push(`[transition ${chosen} ${ms(time)}${extra}]`);
    const positional = (index: number, argument: string) => keyword(args, argument) ?? (args[index]?.includes("=") ? undefined : args[index]);
    this.report.convert("transition");
    const name = call?.name ?? text;
    switch (name) {
      case "dissolve": style("dissolve", 0.5); return;
      case "Dissolve": style("dissolve", seconds(positional(0, "time")) ?? 0.5); return;
      case "fade": style("fade", 1); return;
      case "Fade": {
        const out = seconds(positional(0, "out_time")) ?? 0.5;
        const hold = seconds(positional(1, "hold_time")) ?? 0;
        const into = seconds(positional(2, "in_time")) ?? 0.5;
        const color = pythonLiteral(keyword(args, "color") ?? "");
        const hex = typeof color === "string" ? /^#?([0-9a-f]{6}|[0-9a-f]{3})$/iu.exec(color)?.[1] : undefined;
        const six = hex === undefined ? undefined : hex.length === 3 ? [...hex].map((digit) => digit + digit).join("") : hex;
        style("fade", out + hold + into, `${hold > 0 ? ` hold=${ms(hold)}` : ""}${six === undefined || /^0{6}$/u.test(six) ? "" : ` color=#${six.toUpperCase()}`}`);
        if (Math.abs(out - into) > 0.001) approximate("the fade out and the fade in take the same time");
        if (keyword(args, "color") !== undefined && six === undefined) approximate("a fade colour that is not #RRGGBB fades through black");
        return;
      }
      case "pixellate": style("pixellate", 1); return;
      case "Pixellate": style("pixellate", seconds(positional(0, "time")) ?? 1);
        if (positional(1, "steps") !== undefined) approximate("pixellate takes its own number of steps");
        return;
      case "wipeleft": case "wiperight": case "wipeup": case "wipedown":
        style(`wipe-${name.slice(4)}`, 1); return;
      case "slideleft": case "slideright": case "slideup": case "slidedown":
        style(`slide-${name.slice(5)}`, 1); return;
      case "pushleft": case "pushright": case "pushup": case "pushdown":
        style(`push-${name.slice(4)}`, 1); return;
      case "slideawayleft": case "slideawayright": case "slideawayup": case "slideawaydown":
        style(`push-${name.slice(9)}`, 1); approximate("sliding the old scene away is a push: the new scene moves in with it"); return;
      case "irisout": style("wipe", 1, " rule=iris"); return;
      case "irisin": style("wipe", 1, " rule=iris reverse=true"); return;
      case "ImageDissolve": {
        const image = pythonLiteral(positional(0, "image") ?? "");
        const file = typeof image === "string" ? this.context.media.find(image, ["images/"]) : undefined;
        const time = seconds(positional(1, "time")) ?? 1;
        if (file !== undefined && this.context.media.readable("rule", file)) {
          this.context.media.use("rule", file);
          // Ren'Py's ramp is the soft edge out of 256 levels (8 by default).
          const ramp = Number(positional(2, "ramp") ?? 8);
          const softness = Number.isFinite(ramp) ? Math.min(1, Math.max(0, ramp / 256)) : 8 / 256;
          const reverse = keyword(args, "reverse") === "True" ? " reverse=true" : "";
          style("wipe", time, ` rule=${quote(this.context.collecting ? file : this.context.media.name("rule", file))} softness=${Number(softness.toFixed(2))}${reverse}`);
          return;
        }
        style("dissolve", time);
        approximate("an image dissolve whose image is not a file is a dissolve");
        return;
      }
      case "vpunch": this.out.push("[shake 275ms 10 dir=v count=3]"); return;
      case "hpunch": this.out.push("[shake 275ms 10 dir=h count=3]"); return;
      case "flash": this.out.push("[flash 600ms]"); return;
      case "move": case "ease": case "moveinleft": case "moveinright": case "moveintop": case "moveinbottom":
      case "moveoutleft": case "moveoutright": case "moveouttop": case "moveoutbottom": case "easeinleft": case "easeinright":
      case "easeintop": case "easeinbottom": case "easeoutleft": case "easeoutright": case "easeouttop": case "easeoutbottom":
      case "MoveTransition":
        style("dissolve", 0.5); approximate("a moving transition is a dissolve; characters do not slide"); return;
      default:
        style("dissolve", seconds(args[0]) ?? 0.5);
        approximate("an unknown transition is a dissolve");
    }
  }

  // ---- audio --------------------------------------------------------------

  private audioFile(expression: string, node: RpyNode): string | undefined {
    let text = expression.trim();
    if (text.startsWith("[")) {
      const items = splitArguments(text.slice(1, -1));
      if (items.length > 1) this.report.approximate("audio.playlist", "a playlist plays its first file", this.where(node));
      text = items[0] ?? "";
    }
    const literal = pythonLiteral(text);
    const name = typeof literal === "string" ? literal : this.context.audio.get(text.replace(/^audio\./u, ""));
    if (name === undefined) {
      this.report.missingAsset(text, this.where(node));
      return undefined;
    }
    const found = this.context.media.find(name, ["audio/"]) ??
      (/\.\w+$/u.test(name) ? undefined : this.context.media.files.find((path) => /^audio\//iu.test(path) &&
        path.slice(path.lastIndexOf("/") + 1).replace(/\.[^.]+$/u, "").toLowerCase() === name.toLowerCase()));
    if (found === undefined) { this.report.missingAsset(name, this.where(node)); return undefined; }
    return found;
  }

  private play(node: RpyNode, word: "play" | "queue"): void {
    const match = /^(?:play|queue)\s+(\w+)\s+(\[.*?\]|"[^"]*"|'[^']*'|[\w.]+)(.*)$/su.exec(node.text);
    if (match === null) { this.untranslated("audio", node, "an audio statement Story cannot read"); return; }
    const channel = match[1]!;
    const options = match[3]!;
    const target = channel === "music" ? "bgm" : channel === "sound" ? "se1" : channel === "voice" ? "voice"
      : channel === "audio" ? "se" : this.context.config.channels.get(channel);
    const file = this.audioFile(match[2]!, node);
    if (file === undefined) { this.out.push(`; RENPY ${node.text} — the file is not in the game folder (game/${this.where(node)})`); return; }
    const category: StoryAssetCategory = target === "bgm" ? "bgm" : target === "voice" ? "voice" : target === "ambience" ? "ambience" : "se";
    if (!this.context.media.readable(category, file)) {
      this.report.unreadableAsset(file);
      this.out.push(`; RENPY ${node.text} — ${file} needs converting (game/${this.where(node)})`);
      return;
    }
    this.context.media.use(category, file);
    const name = quote(this.context.collecting ? file : this.context.media.name(category, file));
    const fade = seconds(/\bfadein\s+([\d.]+)/u.exec(options)?.[1]);
    const loop = /\bnoloop\b/u.test(options) ? false : /\bloop\b/u.test(options) ? true : undefined;
    if (word === "queue") this.report.approximate("queue", "a queued track plays at once instead of after the current one", this.where(node));
    if (target === undefined) this.report.approximate(`channel.${channel}`, "an unknown audio channel plays as a sound effect", this.where(node));
    switch (target) {
      case "bgm": this.out.push(`[bgm ${name}${fade === undefined ? "" : ` fade=${ms(fade)}`}${loop === false ? " loop=false" : ""}]`); break;
      case "ambience": this.out.push(`[ambience ${name}${fade === undefined ? "" : ` fade=${ms(fade)}`}${loop === false ? " loop=false" : ""}]`); break;
      case "voice": this.out.push(`[voice ${name}]`); break;
      case "se1": this.out.push(`[se ${name} channel=1${loop === true ? " loop=true" : ""}${fade === undefined ? "" : ` fade=${ms(fade)}`}]`); break;
      default: this.out.push(`[se ${name}]`);
    }
    this.report.convert(category);
  }

  private stopAudio(node: RpyNode): void {
    const match = /^stop\s+(\w+)(.*)$/u.exec(node.text);
    const channel = match?.[1];
    const fade = seconds(/\bfadeout\s+([\d.]+)/u.exec(match?.[2] ?? "")?.[1]);
    const fadeText = fade === undefined ? "" : ` ${ms(fade)}`;
    const target = channel === "music" ? "bgm" : channel === "sound" ? "se1" : channel === "voice" ? "voice"
      : channel === "audio" ? "se" : channel === undefined ? undefined : this.context.config.channels.get(channel) ?? "se";
    switch (target) {
      case "bgm": this.out.push(`[bgm.stop${fadeText}]`); break;
      case "ambience": this.out.push(`[ambience.stop${fadeText}]`); break;
      case "voice": this.out.push("[voice.stop]"); break;
      case "se1": this.out.push(`[se.stop${fadeText} channel=1]`); break;
      case "se": this.out.push(`[se.stop${fadeText}]`); break;
      default: this.untranslated("audio", node, "a stop Story cannot read"); return;
    }
    this.report.convert("audio.stop");
  }

  private voiceStatement(node: RpyNode): void {
    const rest = node.text.slice(5).trim();
    if (rest === "sustain") { this.report.approximate("voice.sustain", "voice sustain is left out; the voice stops at the next line", this.where(node)); return; }
    const file = this.audioFile(rest, node);
    if (file === undefined) { this.out.push(`; RENPY ${node.text} — the file is not in the game folder (game/${this.where(node)})`); return; }
    this.context.media.use("voice", file);
    this.voice = `[voice ${quote(this.context.collecting ? file : this.context.media.name("voice", file))}]`;
    this.report.convert("voice");
  }
}

export {escapeText};

/** A variable set to (or starting as) Python's None, which Story has no value for. */
export function reportNone(report: ImportReport, at: string): void {
  report.approximate("value.none", "None has no Story equivalent: the variable holds the empty value of its type " +
    "(0, \"\" or false), which tests false as None does; a comparison with None is left untranslated", at);
}
