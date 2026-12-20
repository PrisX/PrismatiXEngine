// Line-ID-based translation: the units a translator works on (one per Story
// line, choice option and UI string, keyed by the line's stable ID), their
// text tags as protected inline codes, CSV and XLIFF (2.0 and 1.2) files out
// and back in, the checks an imported translation passes, its state
// (translated, stale, missing) and pseudo-localisation.
//
// A unit's `source` is the text as the Runtime reads it (`{=0}` for a
// calculation, `[if=0]` for an inline condition); translators see the
// authored form (`{gold * 2}`, `[if gold > 2]`), which compileTranslation
// maps back. A translation is stored as the Runtime reads it, under the
// line's ID, in Content/Localization/<locale>.json `strings`.
import {fnv1a64} from "./fnv1a64.js";
import type {RuntimeIrDocument, RuntimeSourceMap} from "./types.js";

// ---------------------------------------------------------------------------
// Text and inline codes

export type TranslationCodeRole = "open" | "close" | "standalone";

/** A text tag (`[b]`, `[w]`, `[/if]`) or placeholder (`{name}`, `{=0}`) a translator must not break. */
export interface TranslationCode {
  /** As the Runtime reads it (`{=0}`, `[if=0]`, `[b]`). */
  readonly raw: string;
  /** As the author wrote it and the translator sees it (`{gold * 2}`, `[if gold > 2]`). */
  readonly display: string;
  /** The tag's name (`b`, `ruby`, `if`, `else`, `w`); `{}` for a placeholder. */
  readonly name: string;
  readonly role: TranslationCodeRole;
  /** A `{...}` placeholder: a value the line shows. */
  readonly placeholder: boolean;
}

export type TranslationPiece = string | TranslationCode;

const pairedTags = new Set(["b", "i", "u", "s", "ruby", "font", "size", "color", "link", "speed", "nowait", "if"]);

/**
 * Splits Story text into plain text and codes. `[[` and `{{` are a plain `[`
 * and `{`; a `[` or `{` that is not closed is plain text.
 */
export function splitStoryText(text: string): TranslationPiece[] {
  const pieces: TranslationPiece[] = [];
  let plain = "";
  const flush = (): void => {
    if (plain !== "") pieces.push(plain);
    plain = "";
  };
  for (let index = 0; index < text.length;) {
    const character = text[index]!;
    if ((character === "[" || character === "{") && text[index + 1] === character) {
      plain += character;
      index += 2;
      continue;
    }
    if (character === "[" || character === "{") {
      const close = text.indexOf(character === "[" ? "]" : "}", index + 1);
      const inner = close < 0 ? "" : text.slice(index + 1, close);
      const nested = inner.includes(character);
      if (close < 0 || inner.trim() === "" || nested) {
        plain += character;
        index += 1;
        continue;
      }
      const raw = text.slice(index, close + 1);
      if (character === "{") {
        flush();
        pieces.push({raw, display: raw, name: "{}", role: "standalone", placeholder: true});
        index = close + 1;
        continue;
      }
      const match = /^(\/)?([A-Za-z_][A-Za-z0-9_.-]*)/u.exec(inner);
      if (match === null) {
        plain += character;
        index += 1;
        continue;
      }
      const name = match[2]!.toLowerCase();
      const role: TranslationCodeRole = match[1] !== undefined ? "close"
        : pairedTags.has(name) ? "open" : "standalone";
      flush();
      pieces.push({raw, display: raw, name, role, placeholder: false});
      index = close + 1;
      continue;
    }
    plain += character;
    index += 1;
  }
  flush();
  return pieces;
}

/** Plain text with `[` and `{` escaped, and each code as its `raw` or `display` form. */
export function joinStoryText(pieces: readonly TranslationPiece[], form: "raw" | "display" = "raw"): string {
  return pieces.map((piece) => typeof piece === "string"
    ? piece.replaceAll("[", "[[").replaceAll("{", "{{") : piece[form]).join("");
}

/** The text a reader sees: no codes (placeholders count as their display). */
export function visibleText(pieces: readonly TranslationPiece[]): string {
  return pieces.map((piece) => typeof piece === "string" ? piece
    : piece.placeholder ? piece.display : piece.name === "br" ? "\n" : piece.name === "else" ? "/" : "").join("");
}

const isIfOpen = (piece: TranslationPiece): piece is TranslationCode =>
  typeof piece !== "string" && piece.name === "if" && piece.role === "open";
const isBrace = (piece: TranslationPiece): piece is TranslationCode =>
  typeof piece !== "string" && piece.placeholder;

/**
 * The compiled text's pieces, each code shown as the author wrote it: the
 * n-th `{...}` and the n-th `[if ...]` of the compiled text are the n-th
 * ones of the authored text.
 */
export function unitPieces(compiled: string, authored?: string): TranslationPiece[] {
  const pieces = splitStoryText(compiled);
  if (authored === undefined || authored === compiled) return pieces;
  const written = splitStoryText(authored);
  for (const [select] of [[isBrace], [isIfOpen]] as const) {
    const from = written.filter(select);
    const to = pieces.filter(select);
    if (from.length !== to.length) continue;
    to.forEach((code, index) => {
      const at = pieces.indexOf(code);
      pieces[at] = {...code, display: from[index]!.display};
    });
  }
  return pieces;
}

// ---------------------------------------------------------------------------
// Units

/**
 * A Story line, a choice option, a caption or notice, a greyed-out option's
 * reason (`<option id>.reason`), a character's name (`character.<alias>`) or a
 * UI string.
 */
export type TranslationUnitKind = "dialogue" | "narration" | "choice" | "caption" | "notice" | "reason" | "name" | "string";

export interface TranslationUnit {
  /** The line's ID (its sourceId, `story-…`), `<option id>.reason`, `character.<alias>` or the UI string's key. */
  readonly id: string;
  readonly kind: TranslationUnitKind;
  /** The Story file (or locale document) and line. */
  readonly file: string;
  readonly line: number;
  /** Who says it, in the source language. */
  readonly speaker?: string;
  /** The choice menu an option belongs to (the first option's ID). */
  readonly group?: string;
  /** The source text as the Runtime reads it. */
  readonly source: string;
  readonly pieces: readonly TranslationPiece[];
  /** The lines before and after, as the reader sees them (speaker: text). */
  readonly before?: string;
  readonly after?: string;
  /** The most characters a translation may show (a screen's limit). */
  readonly maxCharacters?: number;
  /** fnv1a64 of `source`: a translation made for another hash is stale. */
  readonly sourceHash: string;
}

export interface TranslationUnitOptions {
  /** Character limits by unit kind (`choice`) or by unit ID. */
  readonly maxCharacters?: Readonly<Record<string, number>>;
}

export function translationSourceHash(source: string): string {
  return fnv1a64(source);
}

const unitKinds: Readonly<Record<string, TranslationUnitKind>> = {
  dialogue: "dialogue", narration: "narration", choiceOption: "choice"};

/** The unit an operation is: a line, an option, a caption ([caption]) or a notice ([notice]). */
function unitKindOf(operation: {readonly kind: string; readonly arguments: Readonly<Record<string, string>>}):
  TranslationUnitKind | undefined {
  const line = unitKinds[operation.kind];
  if (line !== undefined) return line;
  if (operation.kind === "timeline" && operation.arguments.mode === "caption") return "caption";
  if (operation.kind === "ui" && operation.arguments.operation === "notice") return "notice";
  return undefined;
}

/** The text an operation shows in a locale, by unit ID: its line, caption or notice, and an option's reason. */
export function operationTexts(operation: {readonly kind: string; readonly sourceId: string; readonly text: string;
  readonly arguments: Readonly<Record<string, string>>}): Record<string, string> {
  const kind = unitKindOf(operation);
  if (kind === undefined || operation.sourceId.includes("/")) return {};
  const texts: Record<string, string> = {};
  const text = kind === "caption" || kind === "notice" ? operation.arguments.text ?? "" : operation.arguments.text ?? operation.text;
  if (text !== "") texts[operation.sourceId] = text;
  const reason = kind === "choice" ? operation.arguments.reason ?? "" : "";
  if (reason !== "") texts[reasonTranslationKey(operation.sourceId)] = reason;
  return texts;
}

/** A greyed-out option's reason: the option's ID and `.reason`. */
export const reasonTranslationKey = (optionId: string): string => `${optionId}.reason`;
/**
 * A character's name in a language: `character.<alias>` in its locale
 * document's strings, by its first alias that is a plain name (letters,
 * digits, `.`, `_`, `-`), else by its id; undefined when it has neither.
 */
export function characterNameKey(character: {readonly id?: string; readonly aliases?: readonly string[]}): string | undefined {
  const plain = (value: string | undefined): value is string =>
    value !== undefined && /^[A-Za-z0-9][A-Za-z0-9._-]*$/u.test(value);
  const alias = character.aliases?.find(plain);
  return alias !== undefined ? `character.${alias}` : plain(character.id) ? `character.${character.id}` : undefined;
}

function limitFor(options: TranslationUnitOptions | undefined, id: string, kind: TranslationUnitKind): number | undefined {
  const limits = options?.maxCharacters;
  const value = limits?.[id] ?? limits?.[kind];
  return typeof value === "number" && Number.isInteger(value) && value > 0 ? value : undefined;
}

function contextLine(unit: TranslationUnit): string {
  const text = visibleText(unit.pieces);
  return unit.kind === "choice" ? `- ${text}` : unit.kind === "reason" ? `  (${text})`
    : unit.speaker === undefined ? text : `${unit.speaker}: ${text}`;
}

/**
 * One unit per Story line, choice option, narration, caption and notice of
 * a compiled program (the default locale's), and per greyed-out option's
 * reason, in program order, with the lines around it as context and choice
 * options (and their reasons) grouped by menu.
 */
export function storyTranslationUnits(program: {readonly runtimeIr: RuntimeIrDocument;
  readonly sourceMap: RuntimeSourceMap}, options?: TranslationUnitOptions): TranslationUnit[] {
  const where = new Map(program.sourceMap.mappings.map((mapping) => [mapping.operationId, mapping]));
  const units: TranslationUnit[] = [];
  const seen = new Set<string>();
  let group: string | undefined;
  for (const operation of program.runtimeIr.operations) {
    const kind = unitKindOf(operation);
    if (kind === undefined) {
      // A choice menu is its options in a row; the jumps and labels of
      // their bodies follow them.
      group = undefined;
      continue;
    }
    const args = operation.arguments;
    const source = kind === "caption" || kind === "notice" ? args.text ?? "" : args.text ?? operation.text;
    if (source === "" || seen.has(operation.sourceId) || operation.sourceId.includes("/")) continue;
    seen.add(operation.sourceId);
    if (kind === "choice") group ??= operation.sourceId;
    else group = undefined;
    const mapping = where.get(operation.operationId);
    // A line's operation text is what the author wrote; an option's also
    // holds its `-> label` and condition.
    const authored = kind === "dialogue" || kind === "narration" ? operation.text : undefined;
    units.push({
      id: operation.sourceId, kind,
      file: mapping?.sourceUri ?? "", line: mapping?.startLine ?? operation.sourceLine,
      ...(kind === "dialogue" && args.speaker !== undefined && args.speaker !== "" ? {speaker: args.speaker} : {}),
      ...(kind === "choice" && group !== undefined ? {group} : {}),
      source, pieces: unitPieces(source, authored),
      ...(limitFor(options, operation.sourceId, kind) === undefined ? {}
        : {maxCharacters: limitFor(options, operation.sourceId, kind)!}),
      sourceHash: translationSourceHash(source)});
    // The reason a greyed-out option gives, beside its option.
    const reason = kind === "choice" ? args.reason ?? "" : "";
    if (reason !== "") {
      const id = reasonTranslationKey(operation.sourceId);
      units.push({id, kind: "reason", file: mapping?.sourceUri ?? "", line: mapping?.startLine ?? operation.sourceLine,
        ...(group !== undefined ? {group} : {}), source: reason, pieces: unitPieces(reason, undefined),
        ...(limitFor(options, id, "reason") === undefined ? {} : {maxCharacters: limitFor(options, id, "reason")!}),
        sourceHash: translationSourceHash(reason)});
    }
  }
  // Context: the lines before and after in the file as written (a menu's
  // options come in a row in the program, their bodies after them).
  const written = [...units].sort((a, b) => a.file < b.file ? -1 : a.file > b.file ? 1 : a.line - b.line);
  const around = new Map(written.map((unit, index) => [unit.id, {previous: written[index - 1], next: written[index + 1]}]));
  return units.map((unit) => {
    const {previous, next} = around.get(unit.id)!;
    return {...unit,
      ...(previous !== undefined && previous.file === unit.file ? {before: contextLine(previous)} : {}),
      ...(next !== undefined && next.file === unit.file ? {after: contextLine(next)} : {})};
  });
}

/** Whether a locale string key is a Story line's ID or an option's reason (the Story's own translation table). */
export function isLineTranslationKey(key: string): boolean {
  return /^story-[0-9a-f]{16}(?:\.reason)?$/u.test(key);
}

/** A character as its file gives its names. */
export interface NamedCharacter {
  readonly id?: string;
  readonly aliases?: readonly string[];
  readonly displayName: string;
  readonly displayNames?: Readonly<Record<string, string>>;
}

/** One unit per character's name (`character.<alias>`): its name in the default locale, from its file. */
export function characterTranslationUnits(characters: readonly {readonly character: NamedCharacter; readonly file: string}[],
  defaultLocale: string, options?: TranslationUnitOptions): TranslationUnit[] {
  const units: TranslationUnit[] = [];
  for (const {character, file} of characters) {
    const source = character.displayNames?.[defaultLocale] ?? character.displayName;
    if (typeof source !== "string" || source === "") continue;
    const id = characterNameKey(character);
    if (id === undefined) continue;
    const limit = limitFor(options, id, "name");
    units.push({id, kind: "name", file, line: 0, source, pieces: splitStoryText(source),
      ...(limit === undefined ? {} : {maxCharacters: limit}), sourceHash: translationSourceHash(source)});
  }
  return units;
}

/** One unit per UI string of the source locale document (`strings`), Story line IDs left out. */
export function stringTranslationUnits(strings: Readonly<Record<string, unknown>>, file: string,
  options?: TranslationUnitOptions): TranslationUnit[] {
  const units: TranslationUnit[] = [];
  for (const [key, value] of Object.entries(strings)) {
    if (typeof value !== "string" || value === "" || isLineTranslationKey(key) || key.startsWith("character.")) continue;
    const limit = limitFor(options, key, "string");
    units.push({id: key, kind: "string", file, line: 0, source: value, pieces: splitStoryText(value),
      ...(limit === undefined ? {} : {maxCharacters: limit}), sourceHash: translationSourceHash(value)});
  }
  return units;
}

// ---------------------------------------------------------------------------
// State

/** What the project keeps per locale beside its strings (Content/Localization/<locale>.l10n.json). */
export interface TranslationRecord {
  readonly format: "PrismatiXTranslationRecord";
  readonly schemaRevision: 1;
  readonly locale: string;
  /** Per unit: the source a translation was made for, and the translation it replaced when it went stale. */
  readonly units: Readonly<Record<string, TranslationRecordEntry>>;
  /** The source hashes of the last export, for its "changed since last export" mark. */
  readonly lastExport?: {readonly at: string; readonly sources: Readonly<Record<string, string>>};
}

export interface TranslationRecordEntry {
  readonly sourceHash: string;
  /** The source text the translation was made for. */
  readonly source: string;
}

export function emptyTranslationRecord(locale: string): TranslationRecord {
  return {format: "PrismatiXTranslationRecord", schemaRevision: 1, locale, units: {}};
}

export function parseTranslationRecord(value: unknown, locale: string): TranslationRecord {
  const record = value !== null && typeof value === "object" ? value as Partial<TranslationRecord> : undefined;
  if (record?.format !== "PrismatiXTranslationRecord" || record.schemaRevision !== 1 ||
      record.units === null || typeof record.units !== "object")
    return emptyTranslationRecord(locale);
  const units: Record<string, TranslationRecordEntry> = {};
  for (const [id, entry] of Object.entries(record.units)) {
    if (entry !== null && typeof entry === "object" && typeof entry.sourceHash === "string" &&
        typeof entry.source === "string")
      units[id] = {sourceHash: entry.sourceHash, source: entry.source};
  }
  const last = record.lastExport;
  return {format: "PrismatiXTranslationRecord", schemaRevision: 1, locale, units,
    ...(last !== undefined && typeof last.at === "string" && last.sources !== null && typeof last.sources === "object"
      ? {lastExport: {at: last.at, sources: Object.fromEntries(Object.entries(last.sources)
        .filter((entry): entry is [string, string] => typeof entry[1] === "string"))}} : {})};
}

export type TranslationState = "translated" | "stale" | "missing";

/** A unit's translation and state in one locale. */
export interface LocaleUnit {
  readonly unit: TranslationUnit;
  readonly state: TranslationState;
  /** The translation as the Runtime reads it. */
  readonly translation?: string;
  /** For a stale one: the source it was made for. */
  readonly previousSource?: string;
  /** The source changed (or is new) since the last export. */
  readonly changedSinceExport: boolean;
  /** Found under another ID whose line moved (same source, ID changed). */
  readonly movedFrom?: string;
}

export interface LocaleTranslations {
  /** The locale document's strings. */
  readonly strings: Readonly<Record<string, unknown>>;
  /** Text a locale's own Story files give a line (whole translated files), by line ID. */
  readonly storyText?: Readonly<Record<string, string>>;
  readonly record: TranslationRecord;
}

/**
 * Every unit's state in a locale. A translation whose line got a new ID (a
 * line moved in a Story without stable IDs) is found by its recorded
 * source and reported as moved, not lost.
 */
export function localeUnits(units: readonly TranslationUnit[], locale: LocaleTranslations): LocaleUnit[] {
  const known = new Set(units.map((unit) => unit.id));
  // Orphans: a translation recorded for an ID no unit has any more.
  const orphans = new Map<string, string[]>();
  for (const [id, entry] of Object.entries(locale.record.units)) {
    if (known.has(id) || typeof locale.strings[id] !== "string") continue;
    orphans.set(entry.sourceHash, [...orphans.get(entry.sourceHash) ?? [], id]);
  }
  return units.map((unit): LocaleUnit => {
    const own = locale.strings[unit.id];
    const story = locale.storyText?.[unit.id];
    let translation = typeof own === "string" && own !== "" ? own
      : story !== undefined && story !== "" && story !== unit.source ? story : undefined;
    let movedFrom: string | undefined;
    let entry = locale.record.units[unit.id];
    if (translation === undefined) {
      const candidates = orphans.get(unit.sourceHash);
      if (candidates?.length === 1) {
        movedFrom = candidates[0]!;
        translation = locale.strings[movedFrom] as string;
        entry = locale.record.units[movedFrom];
      }
    }
    const exported = locale.record.lastExport?.sources[unit.id];
    const changedSinceExport = exported !== unit.sourceHash;
    if (translation === undefined) return {unit, state: "missing", changedSinceExport};
    const stale = entry !== undefined && entry.sourceHash !== unit.sourceHash;
    return {unit, state: stale ? "stale" : "translated", translation, changedSinceExport,
      ...(stale && entry !== undefined ? {previousSource: entry.source} : {}), ...(movedFrom === undefined ? {} : {movedFrom})};
  });
}

export interface TranslationCounts {
  readonly total: number;
  readonly translated: number;
  readonly stale: number;
  readonly missing: number;
}

export interface LocaleStatus extends TranslationCounts {
  readonly locale: string;
  /** Translations kept under an ID no line has any more (not counted above). */
  readonly orphaned: number;
  readonly files: readonly ({readonly file: string} & TranslationCounts)[];
}

export function localeStatus(locale: string, entries: readonly LocaleUnit[],
  strings: Readonly<Record<string, unknown>>, record: TranslationRecord): LocaleStatus {
  const count = (list: readonly LocaleUnit[]): TranslationCounts => ({total: list.length,
    translated: list.filter((entry) => entry.state === "translated").length,
    stale: list.filter((entry) => entry.state === "stale").length,
    missing: list.filter((entry) => entry.state === "missing").length});
  const files = new Map<string, LocaleUnit[]>();
  for (const entry of entries) files.set(entry.unit.file, [...files.get(entry.unit.file) ?? [], entry]);
  const ids = new Set(entries.map((entry) => entry.unit.id));
  const moved = new Set(entries.map((entry) => entry.movedFrom).filter((id) => id !== undefined));
  const orphaned = Object.keys(strings).filter((key) => isLineTranslationKey(key) && !ids.has(key) &&
    !moved.has(key)).length + Object.keys(record.units).filter((key) => !isLineTranslationKey(key) &&
    !ids.has(key) && typeof strings[key] === "string").length;
  return {locale, ...count(entries), orphaned,
    files: [...files].map(([file, list]) => ({file, ...count(list)}))};
}

// ---------------------------------------------------------------------------
// Checking a translation

export interface TranslationIssue {
  readonly severity: "error" | "warning";
  readonly code: string;
  /** What is wrong. */
  readonly message: string;
  /** What to do. */
  readonly hint: string;
}

/**
 * Checks a translation written in the display form (tags as the author
 * wrote them) against its unit and returns it as the Runtime reads it:
 * every placeholder and inline condition kept, no tag the source lacks,
 * paired tags closed in order, within the unit's character limit.
 */
export function compileTranslation(unit: TranslationUnit, display: string): {
  readonly text?: string; readonly issues: readonly TranslationIssue[]} {
  const issues: TranslationIssue[] = [];
  if (display.trim() === "") return {issues};
  const sourceCodes = unit.pieces.filter((piece): piece is TranslationCode => typeof piece !== "string");
  const used = new Set<number>();
  const pieces = splitStoryText(display);
  const output: TranslationPiece[] = [];
  for (const piece of pieces) {
    if (typeof piece === "string") {
      output.push(piece);
      continue;
    }
    let match = sourceCodes.findIndex((code, index) => !used.has(index) && code.display === piece.raw);
    if (match < 0) match = sourceCodes.findIndex((code, index) => !used.has(index) && code.raw === piece.raw);
    if (match < 0) {
      const repeated = sourceCodes.some((code) => code.display === piece.raw || code.raw === piece.raw);
      issues.push({severity: "error", code: "PXL10N1101",
        message: repeated ? `${piece.raw} appears more often than in the source line`
          : `${piece.raw} is not in the source line`,
        hint: sourceCodes.length === 0 ? "The source line has no tags or placeholders: write the text only"
          : `Use only the source line's tags and placeholders: ${[...new Set(sourceCodes.map((code) => code.display))].join(" ")}`});
      continue;
    }
    used.add(match);
    output.push(sourceCodes[match]!);
  }
  // Placeholders and inline conditions carry meaning: all of them stay.
  sourceCodes.forEach((code, index) => {
    if (used.has(index)) return;
    const essential = code.placeholder || code.name === "if" || code.name === "else";
    issues.push({severity: essential ? "error" : "warning", code: essential ? "PXL10N1102" : "PXL10N1103",
      message: essential ? `the translation lost ${code.display}` : `the translation leaves out ${code.display}`,
      hint: essential ? `Put ${code.display} back where its value belongs in the translated sentence`
        : `Keep ${code.display} if the effect should stay (it may move inside the sentence)`});
  });
  // Paired tags open and close in order.
  const open: TranslationCode[] = [];
  for (const piece of output) {
    if (typeof piece === "string") continue;
    if (piece.role === "open") open.push(piece);
    else if (piece.role === "close") {
      const top = open.at(-1);
      if (top === undefined || top.name !== piece.name) {
        issues.push({severity: "error", code: "PXL10N1104",
          message: top === undefined ? `${piece.display} closes nothing` : `${piece.display} closes ${top.display} out of order`,
          hint: "Keep each opening tag before its closing tag, and close inner tags first"});
        break;
      }
      open.pop();
    } else if (piece.name === "else" && open.at(-1)?.name !== "if") {
      issues.push({severity: "error", code: "PXL10N1104", message: `${piece.display} is outside its [if]`,
        hint: "Keep [else] between the [if ...] and [/if] it belongs to"});
    }
  }
  if (open.length > 0 && !issues.some((issue) => issue.code === "PXL10N1104"))
    issues.push({severity: "error", code: "PXL10N1104", message: `${open.at(-1)!.display} is never closed`,
      hint: `Close it as the source line does`});
  const shown = [...visibleText(output)].length;
  if (unit.maxCharacters !== undefined && shown > unit.maxCharacters)
    issues.push({severity: "warning", code: "PXL10N1105",
      message: `the translation shows ${shown} characters; its screen fits ${unit.maxCharacters}`,
      hint: "Shorten it, or raise localization.maxCharacters in prismatix.json if the screen was made wider"});
  if (issues.some((issue) => issue.severity === "error")) return {issues};
  return {text: joinStoryText(output), issues};
}

/** A stored translation (Runtime form) in the display form a translator sees. */
export function displayTranslation(unit: TranslationUnit, runtime: string): string {
  const codes = unit.pieces.filter((piece): piece is TranslationCode => typeof piece !== "string");
  const used = new Set<number>();
  return joinStoryText(splitStoryText(runtime).map((piece) => {
    if (typeof piece === "string") return piece;
    const index = codes.findIndex((code, at) => !used.has(at) && code.raw === piece.raw);
    if (index < 0) return piece;
    used.add(index);
    return codes[index]!;
  }), "display");
}

// ---------------------------------------------------------------------------
// Pseudo-localisation

// Only letters every font the Player and the CLI bundle can draw (Latin-1
// and the Vietnamese and pinyin letters the Noto CJK fonts carry), so a
// packaged pseudo-localised game passes the glyph check with the stock
// fonts. Letters without such a form stay as they are; the brackets and
// the padding still mark every line.
export const pseudoLocalizeLetters: Readonly<Record<string, string>> = {
  a: "á", c: "ç", d: "đ", e: "é", f: "ƒ", i: "í", m: "ḿ", n: "ñ", o: "ó", p: "þ", u: "ú", y: "ý",
  A: "Á", C: "Ç", D: "Đ", E: "É", I: "Í", M: "Ḿ", N: "Ñ", O: "Ó", P: "Þ", U: "Ú", Y: "Ý"};
const accents = pseudoLocalizeLetters;

/**
 * Pseudo-localised text: Latin letters accented, about 40% longer (a
 * German or French line's length) and bracketed, so a line that would not
 * fit, or text the Story does not translate, shows before a translator is
 * paid. Tags and placeholders are kept as they are.
 */
export function pseudoLocalize(text: string): string {
  const pieces = splitStoryText(text);
  const visible = [...visibleText(pieces)].length;
  if (visible === 0) return text;
  const padding = "·".repeat(Math.max(1, Math.ceil(visible * 0.4)));
  const output: TranslationPiece[] = ["［"];
  for (const piece of pieces) output.push(typeof piece === "string"
    ? [...piece].map((character) => accents[character] ?? character).join("") : piece);
  output.push(padding, "］");
  return joinStoryText(output);
}

// ---------------------------------------------------------------------------
// CSV

/** One row of an exported or imported file. */
export interface TranslationEntry {
  readonly id: string;
  /** The translation in display form ("" when there is none). */
  readonly target: string;
  /** The source as the file has it, display form. */
  readonly source?: string;
  /** The file's state for the row (`translated`, `final`, `needs-review` …). */
  readonly state?: string;
  readonly file?: string;
  readonly line?: number;
}

export interface TranslationExportOptions {
  readonly sourceLocale: string;
  readonly targetLocale: string;
  /** The tool name and version the file says made it. */
  readonly tool?: string;
}

export const translationCsvColumns = ["id", "file", "line", "kind", "group", "speaker", "before", "source", "target",
  "after", "state", "changed", "previous_source", "max_characters"] as const;

function csvField(value: string): string {
  return /[",\r\n]/u.test(value) || value !== value.trim() ? `"${value.replaceAll("\"", "\"\"")}"` : value;
}

/**
 * RFC 4180 CSV in UTF-8 with a byte order mark (spreadsheets read it as
 * UTF-8), CRLF line ends, one row per unit, tags in their written form.
 */
export function writeTranslationCsv(entries: readonly LocaleUnit[]): string {
  const rows = [translationCsvColumns.join(",")];
  for (const entry of entries) {
    const {unit} = entry;
    const values: Record<(typeof translationCsvColumns)[number], string> = {
      id: unit.id, file: unit.file, line: unit.line === 0 ? "" : String(unit.line), kind: unit.kind,
      group: unit.group ?? "", speaker: unit.speaker ?? "", before: unit.before ?? "",
      source: joinStoryText(unit.pieces, "display"),
      target: entry.translation === undefined ? "" : displayTranslation(unit, entry.translation),
      after: unit.after ?? "", state: entry.state, changed: entry.changedSinceExport ? "yes" : "",
      previous_source: entry.previousSource === undefined ? ""
        : joinStoryText(unitPieces(entry.previousSource), "display"),
      max_characters: unit.maxCharacters === undefined ? "" : String(unit.maxCharacters)};
    rows.push(translationCsvColumns.map((column) => csvField(values[column])).join(","));
  }
  return `﻿${rows.join("\r\n")}\r\n`;
}

/** Rows of a CSV file (RFC 4180; a BOM, LF or CRLF line ends). */
export function parseCsv(text: string): string[][] {
  const rows: string[][] = [];
  let row: string[] = [];
  let field = "";
  let quoted = false;
  let index = text.startsWith("﻿") ? 1 : 0;
  for (; index < text.length; index += 1) {
    const character = text[index]!;
    if (quoted) {
      if (character === "\"") {
        if (text[index + 1] === "\"") {
          field += "\"";
          index += 1;
        } else quoted = false;
      } else field += character;
      continue;
    }
    if (character === "\"" && field === "") quoted = true;
    else if (character === ",") {
      row.push(field);
      field = "";
    } else if (character === "\n" || character === "\r") {
      if (character === "\r" && text[index + 1] === "\n") index += 1;
      row.push(field);
      rows.push(row);
      row = [];
      field = "";
    } else field += character;
  }
  if (field !== "" || row.length > 0) {
    row.push(field);
    rows.push(row);
  }
  return rows.filter((cells) => cells.some((cell) => cell !== ""));
}

/** The rows of an exported CSV, by its header (id and target are required). */
export function readTranslationCsv(text: string): TranslationEntry[] {
  const [header, ...rows] = parseCsv(text);
  if (header === undefined) throw new Error("the CSV file is empty");
  const column = (name: string): number => header.findIndex((cell) => cell.trim().toLowerCase() === name);
  const id = column("id");
  const target = column("target");
  if (id < 0 || target < 0) throw new Error("the CSV file has no id and target columns (export one with prismatix l10n export)");
  const source = column("source");
  const state = column("state");
  const file = column("file");
  const line = column("line");
  return rows.map((cells) => ({id: (cells[id] ?? "").trim(), target: cells[target] ?? "",
    ...(source < 0 ? {} : {source: cells[source] ?? ""}),
    ...(state < 0 || (cells[state] ?? "") === "" ? {} : {state: cells[state]!}),
    ...(file < 0 || (cells[file] ?? "") === "" ? {} : {file: cells[file]!}),
    ...(line < 0 || !/^\d+$/u.test(cells[line] ?? "") ? {} : {line: Number(cells[line])})}));
}

// ---------------------------------------------------------------------------
// XML (XLIFF)

function xmlEscape(value: string, attribute = false): string {
  let escaped = value.replaceAll("&", "&amp;").replaceAll("<", "&lt;").replaceAll(">", "&gt;");
  if (attribute) escaped = escaped.replaceAll("\"", "&quot;").replaceAll("\n", "&#10;").replaceAll("\r", "&#13;")
    .replaceAll("\t", "&#9;");
  // Characters XML 1.0 cannot carry are left out.
  // eslint-disable-next-line no-control-regex
  return escaped.replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F]/gu, "");
}

export interface XmlElement {
  readonly name: string;
  readonly attributes: Readonly<Record<string, string>>;
  readonly children: readonly (XmlElement | string)[];
}

const localName = (name: string): string => name.slice(name.indexOf(":") + 1);

function decodeEntities(text: string): string {
  return text.replace(/&(#x[0-9a-fA-F]+|#[0-9]+|lt|gt|amp|quot|apos);/gu, (_match, entity: string) => {
    if (entity.startsWith("#x")) return String.fromCodePoint(Number.parseInt(entity.slice(2), 16));
    if (entity.startsWith("#")) return String.fromCodePoint(Number.parseInt(entity.slice(1), 10));
    return ({lt: "<", gt: ">", amp: "&", quot: "\"", apos: "'"} as Record<string, string>)[entity]!;
  });
}

/** A small XML reader for XLIFF: elements, attributes, text, CDATA; no DTDs. */
export function parseXml(text: string): XmlElement {
  let index = text.startsWith("﻿") ? 1 : 0;
  const stack: {name: string; attributes: Record<string, string>; children: (XmlElement | string)[]}[] = [
    {name: "#document", attributes: {}, children: []}];
  const fail = (message: string): never => {
    const line = text.slice(0, index).split("\n").length;
    throw new Error(`XML line ${line}: ${message}`);
  };
  while (index < text.length) {
    const open = text.indexOf("<", index);
    const top = stack.at(-1)!;
    if (open < 0) {
      if (text.slice(index).trim() !== "") top.children.push(decodeEntities(text.slice(index)));
      break;
    }
    if (open > index) top.children.push(decodeEntities(text.slice(index, open)));
    if (text.startsWith("<!--", open)) {
      const end = text.indexOf("-->", open + 4);
      if (end < 0) fail("unterminated comment");
      index = end + 3;
    } else if (text.startsWith("<![CDATA[", open)) {
      const end = text.indexOf("]]>", open + 9);
      if (end < 0) fail("unterminated CDATA");
      top.children.push(text.slice(open + 9, end));
      index = end + 3;
    } else if (text.startsWith("<?", open)) {
      const end = text.indexOf("?>", open + 2);
      if (end < 0) fail("unterminated declaration");
      index = end + 2;
    } else if (text.startsWith("<!", open)) {
      const end = text.indexOf(">", open + 2);
      if (end < 0) fail("unterminated declaration");
      index = end + 1;
    } else if (text.startsWith("</", open)) {
      const end = text.indexOf(">", open + 2);
      if (end < 0) fail("unterminated end tag");
      const name = text.slice(open + 2, end).trim();
      const element = stack.pop();
      if (element === undefined || element.name !== name || stack.length === 0)
        fail(`</${name}> does not close <${element?.name ?? ""}>`);
      stack.at(-1)!.children.push(element!);
      index = end + 1;
    } else {
      const tag = /^<([A-Za-z_][\w.:-]*)/u.exec(text.slice(open, open + 256));
      if (tag === null) fail("malformed tag");
      let at = open + tag![0].length;
      const attributes: Record<string, string> = {};
      for (;;) {
        while (/\s/u.test(text[at] ?? "")) at += 1;
        if (text.startsWith("/>", at) || text[at] === ">") break;
        const attribute = /^([A-Za-z_][\w.:-]*)\s*=\s*("([^"]*)"|'([^']*)')/u.exec(text.slice(at, at + 65536));
        if (attribute === null) fail(`malformed attribute in <${tag![1]}>`);
        attributes[attribute![1]!] = decodeEntities(attribute![3] ?? attribute![4] ?? "");
        at += attribute![0].length;
      }
      const element = {name: tag![1]!, attributes, children: [] as (XmlElement | string)[]};
      if (text.startsWith("/>", at)) {
        top.children.push(element);
        index = at + 2;
      } else {
        stack.push(element);
        index = at + 1;
      }
    }
  }
  if (stack.length !== 1) fail(`<${stack.at(-1)!.name}> is never closed`);
  const root = stack[0]!.children.find((child): child is XmlElement => typeof child !== "string");
  if (root === undefined) throw new Error("the file has no XML element");
  return root;
}

function elements(element: XmlElement, name: string): XmlElement[] {
  const found: XmlElement[] = [];
  const walk = (node: XmlElement): void => {
    for (const child of node.children) {
      if (typeof child === "string") continue;
      if (localName(child.name) === name) found.push(child);
      else walk(child);
    }
  };
  walk(element);
  return found;
}

const child = (element: XmlElement, name: string): XmlElement | undefined =>
  element.children.find((node): node is XmlElement => typeof node !== "string" && localName(node.name) === name);

function textOf(element: XmlElement): string {
  return element.children.map((node) => typeof node === "string" ? node : textOf(node)).join("");
}

/** Inline content of an XLIFF source or target in display form. */
function inlineDisplay(element: XmlElement, codes: ReadonlyMap<string, string>, data: ReadonlyMap<string, string>): string {
  let output = "";
  for (const node of element.children) {
    if (typeof node === "string") {
      output += node.replaceAll("[", "[[").replaceAll("{", "{{");
      continue;
    }
    const name = localName(node.name);
    const id = node.attributes.id ?? "";
    const known = (key: string, fallback: string): string => codes.get(key) ?? fallback;
    switch (name) {
      // XLIFF 2.0
      case "ph":
      case "sc":
      case "ec": {
        const reference = node.attributes.dataRef ?? "";
        const fromData = reference === "" ? undefined : data.get(reference);
        const value = fromData ?? node.attributes.disp ?? node.attributes.equiv;
        // XLIFF 1.2 ph/bpt/ept carry the code as their content.
        output += value ?? (node.children.length > 0 ? textOf(node) : known(`${name}:${id}`, known(id, "")));
        break;
      }
      case "pc": {
        const start = data.get(node.attributes.dataRefStart ?? "") ?? node.attributes.dispStart ??
          known(`start:${id}`, "");
        const end = data.get(node.attributes.dataRefEnd ?? "") ?? node.attributes.dispEnd ?? known(`end:${id}`, "");
        output += start + inlineDisplay(node, codes, data) + end;
        break;
      }
      // XLIFF 1.2
      case "bpt":
      case "ept":
      case "it":
        output += node.children.length > 0 ? textOf(node) : known(`${name}:${id}`, "");
        break;
      case "x":
      case "bx":
      case "ex":
        output += known(`${name === "ex" ? "ept" : name === "bx" ? "bpt" : "ph"}:${id}`, known(id, ""));
        break;
      case "g":
        output += known(`bpt:${id}`, "") + inlineDisplay(node, codes, data) + known(`ept:${id}`, "");
        break;
      case "mrk":
      default:
        output += inlineDisplay(node, codes, data);
    }
  }
  return output;
}

/** The codes of a source element by id (to resolve `x`/`g` references a tool wrote back). */
function sourceCodes(element: XmlElement | undefined): Map<string, string> {
  const codes = new Map<string, string>();
  if (element === undefined) return codes;
  const walk = (node: XmlElement): void => {
    for (const item of node.children) {
      if (typeof item === "string") continue;
      const name = localName(item.name);
      const id = item.attributes.id ?? "";
      if (["ph", "bpt", "ept", "it"].includes(name)) {
        codes.set(`${name}:${id}`, textOf(item));
        if (name === "ph") codes.set(id, textOf(item));
      }
      walk(item);
    }
  };
  walk(element);
  return codes;
}

// ---------------------------------------------------------------------------
// XLIFF writers

interface XliffCodeIds {
  next: number;
}

function xliff2Inline(pieces: readonly TranslationPiece[], ids: XliffCodeIds,
  data: Map<string, string>, plain: (code: TranslationCode) => string): string {
  // Paired tags become <pc> when their pair is in order; others <ph>.
  const pairOf = new Map<number, number>();
  const stack: number[] = [];
  pieces.forEach((piece, index) => {
    if (typeof piece === "string" || piece.name === "if" || piece.name === "else") return;
    if (piece.role === "open") stack.push(index);
    else if (piece.role === "close") {
      const top = stack.at(-1);
      if (top !== undefined && (pieces[top] as TranslationCode).name === piece.name) {
        stack.pop();
        pairOf.set(top, index);
      }
    }
  });
  const closing = new Set(pairOf.values());
  const dataId = (display: string): string => {
    for (const [key, value] of data) if (value === display) return key;
    const key = `d${data.size + 1}`;
    data.set(key, display);
    return key;
  };
  let output = "";
  const open: string[] = [];
  pieces.forEach((piece, index) => {
    if (typeof piece === "string") {
      output += xmlEscape(piece);
      return;
    }
    const display = plain(piece);
    if (pairOf.has(index)) {
      const end = pieces[pairOf.get(index)!] as TranslationCode;
      const id = String(ids.next++);
      output += `<pc id="${id}" dataRefStart="${dataId(display)}" dataRefEnd="${dataId(plain(end))}" ` +
        `dispStart="${xmlEscape(display, true)}" dispEnd="${xmlEscape(plain(end), true)}">`;
      open.push(id);
      return;
    }
    if (closing.has(index)) {
      output += "</pc>";
      open.pop();
      return;
    }
    output += `<ph id="${ids.next++}" dataRef="${dataId(display)}" disp="${xmlEscape(display, true)}"/>`;
  });
  return output;
}

function xliff12Inline(pieces: readonly TranslationPiece[], ids: XliffCodeIds,
  plain: (code: TranslationCode) => string): string {
  const pairOf = new Map<number, number>();
  const stack: number[] = [];
  pieces.forEach((piece, index) => {
    if (typeof piece === "string" || piece.name === "if" || piece.name === "else") return;
    if (piece.role === "open") stack.push(index);
    else if (piece.role === "close") {
      const top = stack.at(-1);
      if (top !== undefined && (pieces[top] as TranslationCode).name === piece.name) {
        stack.pop();
        pairOf.set(top, index);
      }
    }
  });
  const closeId = new Map<number, string>();
  let output = "";
  pieces.forEach((piece, index) => {
    if (typeof piece === "string") {
      output += xmlEscape(piece);
      return;
    }
    const display = xmlEscape(plain(piece));
    if (pairOf.has(index)) {
      const id = String(ids.next++);
      closeId.set(pairOf.get(index)!, id);
      output += `<bpt id="${id}">${display}</bpt>`;
    } else if (closeId.has(index)) output += `<ept id="${closeId.get(index)!}">${display}</ept>`;
    else output += `<ph id="${ids.next++}">${display}</ph>`;
  });
  return output;
}

const groupBy = <T>(items: readonly T[], key: (item: T) => string): Map<string, T[]> => {
  const groups = new Map<string, T[]>();
  for (const item of items) groups.set(key(item), [...groups.get(key(item)) ?? [], item]);
  return groups;
};

/** Each file's units, choice options in one group per menu. */
function fileBlocks(entries: readonly LocaleUnit[]): Map<string, (LocaleUnit | {group: string; options: LocaleUnit[]})[]> {
  const files = new Map<string, (LocaleUnit | {group: string; options: LocaleUnit[]})[]>();
  for (const [file, list] of groupBy(entries, (entry) => entry.unit.file)) {
    const blocks: (LocaleUnit | {group: string; options: LocaleUnit[]})[] = [];
    for (const entry of list) {
      const group = entry.unit.group;
      const last = blocks.at(-1);
      if (group !== undefined && last !== undefined && "group" in last && last.group === group) last.options.push(entry);
      else if (group !== undefined) blocks.push({group, options: [entry]});
      else blocks.push(entry);
    }
    files.set(file === "" ? "strings" : file, blocks);
  }
  return files;
}

function notes(entry: LocaleUnit): [string, string][] {
  const {unit} = entry;
  const list: [string, string][] = [];
  list.push(["location", unit.line === 0 ? unit.file : `${unit.file}:${unit.line}`]);
  if (unit.speaker !== undefined) list.push(["speaker", unit.speaker]);
  if (unit.before !== undefined) list.push(["context-before", unit.before]);
  if (unit.after !== undefined) list.push(["context-after", unit.after]);
  if (unit.maxCharacters !== undefined) list.push(["max-characters", String(unit.maxCharacters)]);
  if (entry.changedSinceExport) list.push(["changed", "new or changed since the last export"]);
  if (entry.state === "stale" && entry.previousSource !== undefined)
    list.push(["previous-source", `the source changed; the translation was made for: ${
      joinStoryText(unitPieces(entry.previousSource), "display")}`]);
  return list;
}

/** XLIFF 2.0 (OASIS, core with the size restriction module), one unit per line ID. */
export function writeXliff2(entries: readonly LocaleUnit[], options: TranslationExportOptions): string {
  const out: string[] = [`<?xml version="1.0" encoding="UTF-8"?>`,
    `<xliff xmlns="urn:oasis:names:tc:xliff:document:2.0" xmlns:slr="urn:oasis:names:tc:xliff:sizerestriction:2.0" ` +
    `version="2.0" srcLang="${xmlEscape(options.sourceLocale, true)}" trgLang="${xmlEscape(options.targetLocale, true)}">`];
  let fileIndex = 0;
  const unitXml = (entry: LocaleUnit, indent: string): string[] => {
    const {unit} = entry;
    const ids: XliffCodeIds = {next: 1};
    const data = new Map<string, string>();
    const source = xliff2Inline(unit.pieces, ids, data, (code) => code.display);
    const targetIds: XliffCodeIds = {next: 1};
    const target = entry.translation === undefined ? undefined
      : xliff2Inline(splitStoryText(displayTranslation(unit, entry.translation)), targetIds, data,
        (code) => code.raw);
    const state = entry.state === "translated" ? "translated" : "initial";
    const lines = [`${indent}<unit id="${xmlEscape(unit.id, true)}" name="${xmlEscape(unit.kind, true)}"${
      unit.maxCharacters === undefined ? "" : ` slr:sizeRestriction="${unit.maxCharacters}"`}>`];
    lines.push(`${indent}  <notes>`);
    for (const [category, text] of notes(entry))
      lines.push(`${indent}    <note category="${category}">${xmlEscape(text)}</note>`);
    lines.push(`${indent}  </notes>`);
    if (data.size > 0) {
      lines.push(`${indent}  <originalData>`);
      for (const [id, value] of data) lines.push(`${indent}    <data id="${id}">${xmlEscape(value)}</data>`);
      lines.push(`${indent}  </originalData>`);
    }
    lines.push(`${indent}  <segment state="${state}"${entry.state === "stale" ? ` subState="prismatix:stale"` : ""}>`);
    lines.push(`${indent}    <source xml:space="preserve">${source}</source>`);
    if (target !== undefined) lines.push(`${indent}    <target xml:space="preserve">${target}</target>`);
    lines.push(`${indent}  </segment>`, `${indent}</unit>`);
    return lines;
  };
  for (const [file, blocks] of fileBlocks(entries)) {
    out.push(`  <file id="f${++fileIndex}" original="${xmlEscape(file, true)}">`);
    if (blocks.some((block) => "group" in block ? block.options.some((entry) => entry.unit.maxCharacters !== undefined)
      : block.unit.maxCharacters !== undefined))
      out.push(`    <slr:profiles generalProfile="xliff:codepoints"/>`);
    for (const block of blocks) {
      if ("group" in block) {
        out.push(`    <group id="${xmlEscape(`choice-${block.group}`, true)}" name="choice">`);
        for (const entry of block.options) out.push(...unitXml(entry, "      "));
        out.push("    </group>");
      } else out.push(...unitXml(block, "    "));
    }
    out.push("  </file>");
  }
  out.push("</xliff>", "");
  return out.join("\n");
}

/** XLIFF 1.2 (the version every common CAT tool reads), one trans-unit per line ID. */
export function writeXliff12(entries: readonly LocaleUnit[], options: TranslationExportOptions): string {
  const out: string[] = [`<?xml version="1.0" encoding="UTF-8"?>`,
    `<xliff version="1.2" xmlns="urn:oasis:names:tc:xliff:document:1.2">`];
  const unitXml = (entry: LocaleUnit, indent: string): string[] => {
    const {unit} = entry;
    const source = xliff12Inline(unit.pieces, {next: 1}, (code) => code.display);
    const target = entry.translation === undefined ? undefined
      : xliff12Inline(splitStoryText(displayTranslation(unit, entry.translation)), {next: 1}, (code) => code.raw);
    const state = entry.state === "translated" ? "translated" : entry.state === "stale" ? "needs-review-translation"
      : "needs-translation";
    const lines = [`${indent}<trans-unit id="${xmlEscape(unit.id, true)}" resname="${xmlEscape(unit.id, true)}" ` +
      `restype="x-${unit.kind}" xml:space="preserve"${
      unit.maxCharacters === undefined ? "" : ` maxwidth="${unit.maxCharacters}" size-unit="char"`}>`];
    lines.push(`${indent}  <source>${source}</source>`);
    lines.push(`${indent}  <target state="${state}">${target ?? ""}</target>`);
    for (const [from, text] of notes(entry)) lines.push(`${indent}  <note from="${from}">${xmlEscape(text)}</note>`);
    lines.push(`${indent}</trans-unit>`);
    return lines;
  };
  for (const [file, blocks] of fileBlocks(entries)) {
    out.push(`  <file original="${xmlEscape(file, true)}" source-language="${xmlEscape(options.sourceLocale, true)}" ` +
      `target-language="${xmlEscape(options.targetLocale, true)}" datatype="plaintext">`);
    if (options.tool !== undefined)
      out.push(`    <header><tool tool-id="prismatix" tool-name="${xmlEscape(options.tool, true)}"/></header>`);
    out.push("    <body>");
    for (const block of blocks) {
      if ("group" in block) {
        out.push(`      <group id="${xmlEscape(`choice-${block.group}`, true)}" restype="x-choice">`);
        for (const entry of block.options) out.push(...unitXml(entry, "        "));
        out.push("      </group>");
      } else out.push(...unitXml(block, "      "));
    }
    out.push("    </body>", "  </file>");
  }
  out.push("</xliff>", "");
  return out.join("\n");
}

/** The entries of an XLIFF 2.x or 1.2 file, targets in display form. */
export function readXliff(text: string): {readonly version: "2" | "1.2"; readonly sourceLocale?: string;
  readonly targetLocale?: string; readonly entries: readonly TranslationEntry[]} {
  const root = parseXml(text);
  if (localName(root.name) !== "xliff") throw new Error("the file is not XLIFF (its root element is not <xliff>)");
  const version = root.attributes.version ?? "";
  if (version.startsWith("2")) {
    const entries: TranslationEntry[] = [];
    for (const file of elements(root, "file")) {
      for (const unit of elements(file, "unit")) {
        const data = new Map<string, string>();
        const original = child(unit, "originalData");
        if (original !== undefined)
          for (const item of elements(original, "data")) data.set(item.attributes.id ?? "", textOf(item));
        const segments = elements(unit, "segment");
        let target = "";
        let source = "";
        let state: string | undefined;
        for (const segment of segments) {
          const sourceElement = child(segment, "source");
          const targetElement = child(segment, "target");
          source += sourceElement === undefined ? "" : inlineDisplay(sourceElement, new Map(), data);
          target += targetElement === undefined ? "" : inlineDisplay(targetElement, new Map(), data);
          state ??= segment.attributes.state;
        }
        entries.push({id: unit.attributes.id ?? "", target, source, ...(state === undefined ? {} : {state}),
          ...(file.attributes.original === undefined ? {} : {file: file.attributes.original})});
      }
    }
    return {version: "2", ...(root.attributes.srcLang === undefined ? {} : {sourceLocale: root.attributes.srcLang}),
      ...(root.attributes.trgLang === undefined ? {} : {targetLocale: root.attributes.trgLang}), entries};
  }
  if (version !== "1.2" && version !== "1.1") throw new Error(`XLIFF version ${version || "(none)"} is not read; ` +
    "use XLIFF 2.x or 1.2");
  const entries: TranslationEntry[] = [];
  let sourceLocale: string | undefined;
  let targetLocale: string | undefined;
  for (const file of elements(root, "file")) {
    sourceLocale ??= file.attributes["source-language"];
    targetLocale ??= file.attributes["target-language"];
    for (const unit of elements(file, "trans-unit")) {
      const sourceElement = child(unit, "source");
      const codes = sourceCodes(sourceElement);
      const targetElement = child(unit, "target");
      entries.push({id: unit.attributes.resname ?? unit.attributes.id ?? "",
        target: targetElement === undefined ? "" : inlineDisplay(targetElement, codes, new Map()),
        source: sourceElement === undefined ? "" : inlineDisplay(sourceElement, codes, new Map()),
        ...(targetElement?.attributes.state === undefined ? {} : {state: targetElement.attributes.state}),
        ...(file.attributes.original === undefined ? {} : {file: file.attributes.original})});
    }
  }
  return {version: "1.2", ...(sourceLocale === undefined ? {} : {sourceLocale}),
    ...(targetLocale === undefined ? {} : {targetLocale}), entries};
}
