// The concrete syntax of a `.pxstory` file: the source as an ordered list of
// blocks, the way an editor shows it, that keeps every byte. Each block owns
// its source lines (indentation, comments and arguments as authored) and the
// lines' endings; the document keeps the byte order mark and whether the file
// ends with a line break. printStoryCst(parseStoryCst(text)) === text for any
// text, and parseStory (story.ts) reads its nodes from these blocks, so the
// compiler and every editor share one grammar.
//
// Browser-safe: no Node.js imports or globals, so an editor can run it in a
// webview (`@prisx/prismatix-authoring-sdk/story-syntax`).

export type StoryLineEnding = "\n" | "\r\n";

export interface StoryArg {
  /** `name=value` arguments have a name; positional ones do not. */
  name?: string;
  /** The value as written, quotes included. */
  raw: string;
}

interface StoryBlockBase {
  id: string;
  /** The block's source lines, without line endings. */
  lines: string[];
  /**
   * Each line's ending, present only when one of them differs from the
   * document's `eol` (a file with mixed line endings keeps every one).
   */
  eols?: StoryLineEnding[];
}

export interface StoryBlankBlock extends StoryBlockBase {
  kind: "blank";
}

export interface StoryCommentBlock extends StoryBlockBase {
  kind: "comment";
  text: string;
}

export interface StoryLabelBlock extends StoryBlockBase {
  kind: "label";
  name: string;
}

/**
 * `@alias` on its own line and the prose lines right under it. The speaker
 * goes on past this block, up to the next blank line, for prose after an
 * `[id]`, a command, a comment or a label (see storySpeakerScopes).
 */
export interface StorySpeakerBlock extends StoryBlockBase {
  kind: "speaker";
  /** The name as written, quotes included. */
  speaker: string;
  /** One entry per displayed line (a `\` continuation keeps its newline). */
  texts: string[];
}

/** `@alias[options] text`: one line spoken by one character. */
export interface StoryDialogueBlock extends StoryBlockBase {
  kind: "dialogue";
  speaker: string;
  options: StoryArg[] | null;
  text: string;
  /** The separator between the speaker part and the text (" " or ""). */
  gap: string;
}

/**
 * Prose. A line that starts with `@` but does not name a speaker is kept
 * here, as text, so it stays editable (parseStory reports it).
 */
export interface StoryNarrationBlock extends StoryBlockBase {
  kind: "narration";
  text: string;
}

export interface StoryCommandBlock extends StoryBlockBase {
  kind: "command";
  name: string;
  args: StoryArg[];
}

export interface StoryChoiceOption {
  text: string;
  /** Label, or the flow arguments after `->` (`scene=day2`, `label scene=x`). */
  target: string;
  condition: string | null;
  /** `else disabled`: shown greyed out while the condition is false, instead of hidden. */
  disabled?: boolean;
  /** `else disabled "reason"`: why, shown with the greyed option. */
  reason?: string | null;
}

/**
 * One line of a choice block: an option with the lines after it up to the
 * next option (its body, whatever their indentation), or a blank, comment or
 * misplaced line. An option's body is what runs when it is picked.
 */
export interface StoryChoiceItem {
  /** The line as written when it is not an option: blank, comment, or a line parseStory reports. */
  raw?: string;
  option?: StoryChoiceOption;
  /**
   * The lines after an option line up to the next option of this choice or
   * its `[endchoice]` (blank and comment lines at the end excepted), as
   * blocks; a nested `[choice] … [endchoice]` is a choice block among them.
   * Also set under an option line that does not read as one (`raw`), so its
   * lines are still read.
   */
  body?: StoryBlock[];
  /**
   * Where the item's own line is in the block's `lines` (0 is the `[choice]`
   * line); its body takes the lines after it. Set by the parser.
   */
  line?: number;
}

/** `[choice]`, `- text -> label` lines each with its body, and `[endchoice]`. */
export interface StoryChoiceBlock extends StoryBlockBase {
  kind: "choice";
  items: StoryChoiceItem[];
  /** The header's arguments: `[choice duration=5s default=2]`. */
  args?: StoryArg[];
  /** The block ends with its own `[endchoice]` line. */
  closed: boolean;
}

// Options ----------------------------------------------------------------------
//
// Indentation never means anything in a Story: inside `[choice] … [endchoice]`
// a line starting with `-` and a space (after any leading whitespace) begins
// an option, and every other line up to the next option of the same choice,
// or its `[endchoice]`, is that option's body. A nested `[choice] …
// [endchoice]` delimits itself. formatStory indents bodies for reading.

/**
 * Whether a trimmed line inside a choice block begins an option: `-`, then a
 * space, a tab, a full-width space or nothing (`-` alone, an option without
 * text), or `->` (an option missing its text, which parseStory reports).
 * `-- text` is text that starts with `- ` (isStoryOptionEscape); `-3度` and
 * `――` are text too.
 */
export function isStoryOptionLine(trimmed: string): boolean {
  return /^-(?:[ \t　>]|$)/u.test(trimmed);
}

/**
 * A text line written `-- text` or `-->text`: the escape for text that
 * starts with `- ` or `->` (which in a choice block would start an option),
 * shown with one hyphen fewer, as `[[` shows `[`; `--- text` shows `-- text`.
 * It means the same inside and outside a choice, on a first line and on a
 * `\` continuation line, so a line reads alike wherever it moves.
 */
export function isStoryOptionEscape(trimmed: string): boolean {
  return /^-{2,}(?:[ \t　>]|$)/u.test(trimmed);
}

/**
 * Text as a Story text line writes it so that it is never read as an option:
 * escapeStoryOptionText("- a") is "-- a" and ("->次へ") is "-->次へ". Each line
 * of a text with line breaks is escaped, as each `\` continuation line is read.
 */
export function escapeStoryOptionText(text: string): string {
  return text.split("\n").map((line) => /^-+(?:[ \t　>]|$)/u.test(line) ? `-${line}` : line).join("\n");
}

/** `[macro ...]` / `[credits ...]`: a header, a body of raw lines and a closer. */
export interface StoryBodyBlock extends StoryBlockBase {
  kind: "macro" | "credits";
  args: StoryArg[];
  body: string[];
  closed: boolean;
}

export type StoryBlock =
  | StoryBlankBlock
  | StoryCommentBlock
  | StoryLabelBlock
  | StorySpeakerBlock
  | StoryDialogueBlock
  | StoryNarrationBlock
  | StoryCommandBlock
  | StoryChoiceBlock
  | StoryBodyBlock;

export type StoryBlockKind = StoryBlock["kind"];

export interface StorySyntaxDocument {
  blocks: StoryBlock[];
  /** The line ending most lines use; new lines get it. */
  eol: StoryLineEnding;
  bom: boolean;
  /** The file ended with a line break. */
  finalNewline: boolean;
}

// Block identities -------------------------------------------------------------

// A prefix per module instance keeps identities unique when an editor
// reloads this module while blocks from the previous instance are alive.
const idPrefix = `b${Math.floor(Math.random() * 36 ** 4).toString(36)}`;
let idCounter = 0;

/** A new identity for a block (unique in this process). */
export function newStoryBlockId(): string {
  idCounter += 1;
  return `${idPrefix}${idCounter.toString(36)}`;
}

// Lexing -----------------------------------------------------------------------

export const storyIdentifierPattern = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;

export function isStoryIdentifier(value: string): boolean {
  return storyIdentifierPattern.test(value);
}

/** UTF-8 length of `value`; a lone surrogate counts as the 3 bytes of U+FFFD it is written as. */
export function utf8ByteLength(value: string): number {
  let bytes = 0;
  for (let index = 0; index < value.length; index += 1) {
    const code = value.charCodeAt(index);
    if (code < 0x80) bytes += 1;
    else if (code < 0x800) bytes += 2;
    else if (code >= 0xd800 && code <= 0xdbff && index + 1 < value.length &&
             (value.charCodeAt(index + 1) & 0xfc00) === 0xdc00) {
      bytes += 4;
      index += 1;
    } else bytes += 3;
  }
  return bytes;
}

export interface StoryToken {
  readonly raw: string;
  readonly start: number;
  readonly end: number;
}

const asciiSpace = (character: string): boolean =>
  character === " " || character === "\t" || character === "\r" || character === "\n";

/**
 * Splits command arguments by ASCII whitespace outside quotes, `[...]` and
 * `{...}`. On an error the tokens read so far are returned with it.
 */
export function tokenizeStoryCommand(value: string): {tokens: StoryToken[]; error?: string} {
  const tokens: StoryToken[] = [];
  let index = 0;
  while (index < value.length) {
    while (index < value.length && asciiSpace(value[index]!)) index += 1;
    if (index >= value.length) break;
    const start = index;
    let quote = "";
    let escaped = false;
    let squareDepth = 0;
    let objectDepth = 0;
    while (index < value.length) {
      const character = value[index]!;
      if (escaped) {
        escaped = false;
      } else if (character === "\\" && quote !== "") {
        escaped = true;
      } else if (quote !== "") {
        if (character === quote) quote = "";
      } else if (character === "\"" || character === "'") {
        quote = character;
      } else if (character === "[") {
        squareDepth += 1;
      } else if (character === "]") {
        squareDepth -= 1;
        if (squareDepth < 0) return {tokens, error: "Unbalanced structured command argument"};
      } else if (character === "{") {
        objectDepth += 1;
      } else if (character === "}") {
        objectDepth -= 1;
        if (objectDepth < 0) return {tokens, error: "Unbalanced structured command argument"};
      } else if (asciiSpace(character) && squareDepth === 0 && objectDepth === 0) {
        break;
      }
      index += 1;
    }
    if (quote !== "") return {tokens, error: "Unterminated quoted command argument"};
    if (squareDepth !== 0 || objectDepth !== 0) return {tokens, error: "Unbalanced structured command argument"};
    tokens.push({raw: value.slice(start, index), start, end: index});
  }
  return {tokens};
}

/** `name=value` and positional arguments as written; `if` expressions take no names. */
export function storyArgs(tokens: readonly {readonly raw: string}[], named = true): StoryArg[] {
  return tokens.map((token) => {
    const equals = named ? token.raw.indexOf("=") : -1;
    return equals > 0 ? {name: token.raw.slice(0, equals), raw: token.raw.slice(equals + 1)} : {raw: token.raw};
  });
}

/** Length of a bracketed `[...]` group starting at `start`, quote-aware. */
export function storyBracketLength(value: string, start: number): number | undefined {
  let depth = 0;
  let quote = "";
  let escaped = false;
  for (let index = start; index < value.length; index += 1) {
    const character = value[index]!;
    if (escaped) escaped = false;
    else if (character === "\\" && quote !== "") escaped = true;
    else if (quote !== "") { if (character === quote) quote = ""; }
    else if (character === "\"" || character === "'") quote = character;
    else if (character === "[") depth += 1;
    else if (character === "]" && --depth === 0) return index - start + 1;
  }
  return undefined;
}

/** Prose ending in one unescaped backslash (an odd run) continues on the next line. */
export function storyLineContinues(trimmed: string): boolean {
  let count = 0;
  for (let index = trimmed.length - 1; index >= 0 && trimmed.charCodeAt(index) === 0x5c; index -= 1) count += 1;
  return count % 2 === 1;
}

/** The built-in text tags (text-tags.ts) that are also commands' names. */
export const storyCommandTextTagNames: readonly string[] = ["shake"];

/** Inline dialogue text tags; no command or macro may take these names. */
export const storyInlineTextTagNames = ["b", "i", "u", "s", "br", "font", "size", "color", "ruby", "link",
  "w", "speed", "nowait", "nw", "extend", "wave"] as const;

// Inline text tags no command shares a name with: a line opening with one is
// prose (`[b]Loud[/b] she said.`, `[extend]and then...`), not a command.
// `[[` is a bracket shown as text. Any tag closed on the same line is text
// too: `[shake]Earthquake![/shake]` (the [shake] text tag shares its name
// with the screen-shake command), an extension's `[bounce]hop![/bounce]`,
// and `[if x]...[/if]`, text shown only while x is true. A command line
// never holds its own closing `[/name]`, so this is never a command.
const leadingTextTag = /^(?:\[\[|\[(?:\/?[bisu]|br|\/(?:font|size|color|ruby|link)|(?:font|size|color|ruby|link)=[^\]]*|w|w [^\]]*|speed [^\]]*|\/speed|\/?nowait|nw|extend|wave(?: [^\]]*)?|\/wave)\]|\[([a-z][a-z0-9-]*)(?:\s[^\]]*)?\].*\[\/\1\])/u;

/** A trimmed line that is not a comment, label or command (a speaker line counts). */
export function isStoryProseLine(trimmed: string): boolean {
  const first = trimmed[0];
  return first !== ";" && first !== "*" && (first !== "[" || leadingTextTag.test(trimmed));
}

/** A trimmed line that is displayed text: prose that does not start with `@`. */
export function isStoryTextLine(trimmed: string): boolean {
  return trimmed[0] !== "@" && isStoryProseLine(trimmed);
}

/** A trimmed line that is a command: `[...]` that does not open with an inline text tag. */
export function isStoryCommandLine(trimmed: string): boolean {
  return trimmed[0] === "[" && !leadingTextTag.test(trimmed);
}

export interface StoryProse {
  /** The displayed text: continued lines joined by newlines, without their backslashes. */
  readonly text: string;
  /** Index of the last line the prose takes. */
  readonly end: number;
}

/**
 * Prose starting on `lines[index]`, following `\` continuations onto the next
 * non-blank line, but not to `to` or past it.
 */
export function readStoryProse(lines: readonly string[], index: number, to = lines.length): StoryProse {
  const first = lines[index]!.trim();
  if (!storyLineContinues(first)) return {text: first, end: index};
  const parts = [first.slice(0, -1).trimEnd()];
  let end = index;
  while (storyLineContinues(lines[end]!.trim()) && end + 1 < to && lines[end + 1]!.trim().length > 0) {
    end += 1;
    const next = lines[end]!.trim();
    // A continuation line is written like a first line: `-- text` (and
    // `-->text`) shows one hyphen fewer, so in an option's body it can start
    // with `- ` or `->` without becoming an option.
    const shown = isStoryOptionEscape(next) ? next.slice(1) : next;
    parts.push(storyLineContinues(shown) ? shown.slice(0, -1).trimEnd() : shown);
  }
  return {text: parts.join("\n"), end};
}

export interface StorySyntaxError {
  readonly code: string;
  readonly message: string;
}

const speakerTerminators = new Set(["[", "「", "『", "（", "(", "“"]);

function validLiteralSpeaker(value: string): boolean {
  return value.trim().length > 0 && utf8ByteLength(value) <= 512 &&
    !/[\u0000-\u001f\u007f]/u.test(value);
}

export interface StorySpeakerHead {
  /** The name as written, quotes included. */
  readonly speaker: string;
  /** The name it means (quotes removed); undefined when it is not a valid speaker. */
  readonly name: string | undefined;
  /** Quoted or not an identifier: a display name rather than a character alias. */
  readonly literal: boolean;
  /** Written without quotes but not an identifier (`@湊`). */
  readonly display: boolean;
  /** Index of the options' `[` in the text after `@`. */
  readonly optionsAt: number | undefined;
  /** The options' tokens, offsets inside the brackets. */
  readonly optionTokens: readonly StoryToken[] | undefined;
  /** The spoken text, trimmed. */
  readonly rest: string;
  /** Whether whitespace separates the head from the text (" " or ""). */
  readonly gap: string;
  readonly error: StorySyntaxError | undefined;
}

/** Splits `@name[options] text` (prose, continuations joined) into its parts. */
export function readStorySpeakerHead(prose: string): StorySpeakerHead {
  const body = prose.slice(1);
  let cursor = body.length - body.trimStart().length;
  let name: string | undefined;
  let speaker: string;
  let literal = false;
  let display = false;
  if (body[cursor] === "\"") {
    let end = cursor + 1;
    while (end < body.length && body[end] !== "\"") end += body[end] === "\\" ? 2 : 1;
    speaker = body.slice(cursor, end + 1);
    let parsed: unknown;
    try { parsed = JSON.parse(speaker) as unknown; } catch { parsed = undefined; }
    if (typeof parsed === "string" && validLiteralSpeaker(parsed)) name = parsed;
    literal = true;
    cursor = end + 1;
  } else {
    const begin = cursor;
    while (cursor < body.length && !/\s/u.test(body[cursor]!) && !speakerTerminators.has(body[cursor]!)) cursor += 1;
    speaker = body.slice(begin, cursor);
    literal = !storyIdentifierPattern.test(speaker);
    display = literal;
    if (speaker.length > 0 && (!literal || validLiteralSpeaker(speaker))) name = speaker;
  }
  const head = {speaker, name, literal, display, optionsAt: undefined, optionTokens: undefined, rest: "", gap: ""};
  if (name === undefined) {
    return {...head, error: literal
      ? {code: "PXSTORY1015", message: "Literal speaker must be a non-empty name of at most 512 UTF-8 bytes"}
      : {code: "PXSTORY1011", message: "Speaker must be a character alias or display name"}};
  }
  let optionsAt: number | undefined;
  let optionTokens: StoryToken[] | undefined;
  if (body[cursor] === "[") {
    const length = storyBracketLength(body, cursor);
    const tokenized = length === undefined ? undefined : tokenizeStoryCommand(body.slice(cursor + 1, cursor + length - 1));
    if (length === undefined || tokenized === undefined || tokenized.error !== undefined) {
      return {...head, error: {code: "PXSTORY1013",
        message: tokenized?.error ?? "Speaker options are missing a closing bracket"}};
    }
    optionsAt = cursor;
    optionTokens = tokenized.tokens;
    cursor += length;
  }
  const after = body.slice(cursor);
  const rest = after.trim();
  const gap = after.length - after.trimStart().length > 0 ? " " : "";
  return {...head, optionsAt, optionTokens, rest, gap, error: undefined};
}

export interface StoryCommandHead {
  /** The command name (the first token), or "" when there is none. */
  readonly name: string;
  /** Every token, the name first; offsets in the text between the brackets, trimmed. */
  readonly tokens: readonly StoryToken[];
  /** Where that text starts in the trimmed line. */
  readonly textStart: number;
  /** PXSTORY1012 (no closing bracket) or PXSTORY1013 (no name, or arguments that do not tokenize). */
  readonly error: StorySyntaxError | undefined;
}

/** Reads a trimmed command line `[name args...]`; on an error, as much as it can. */
export function readStoryCommandHead(trimmed: string): StoryCommandHead {
  const closed = trimmed.endsWith("]");
  const inside = closed ? trimmed.slice(1, -1) : trimmed.slice(1);
  const leading = inside.length - inside.trimStart().length;
  const tokenized = tokenizeStoryCommand(inside.trim());
  const name = tokenized.tokens[0]?.raw ?? "";
  const error = !closed ? {code: "PXSTORY1012", message: "Command is missing a closing bracket"}
    : tokenized.error !== undefined || tokenized.tokens.length === 0
      ? {code: "PXSTORY1013", message: tokenized.error ?? "Command name is required"} : undefined;
  // `[shake]Earthquake!`: a built-in text tag that is also a command, opening
  // a line with text after it, says how to write the text tag there.
  const opened = /^\[([a-z][a-z0-9-]*)[\s\]]/u.exec(trimmed)?.[1];
  const shut = storyBracketLength(trimmed, 0);
  if (error !== undefined && opened !== undefined && storyCommandTextTagNames.includes(opened) &&
      shut !== undefined && shut < trimmed.length && trimmed[shut] !== "[")
    return {name, tokens: tokenized.tokens, textStart: 1 + leading, error: {code: error.code, message:
      `A line starting with [${opened}] is the ${opened} command, which holds nothing after its ]. ` +
      `To start the line with the [${opened}] text tag, close it on the same line ([${opened}]...[/${opened}])`}};
  return {name, tokens: tokenized.tokens, textStart: 1 + leading, error};
}

/** `if`, `elseif` and `while` take an expression, not `name=value` arguments. */
export function storyCommandTakesNames(name: string): boolean {
  return name !== "if" && name !== "elseif" && name !== "while" && name !== "for" && name !== "return";
}

export interface StoryChoiceOptionSyntax {
  /** The option's text (quotes removed). */
  readonly text: string;
  /** Where the text after `-` starts in the trimmed line. */
  readonly bodyStart: number;
  /** Index of `->` in the text after `-`. */
  readonly arrow: number;
  /** The flow arguments after `->`, before `if`. */
  readonly target: string;
  /** Where the text after `->` starts (whitespace skipped) in the trimmed line. */
  readonly restStart: number;
  /** The text after `->`, whitespace skipped. */
  readonly rest: string;
  readonly targetTokens: readonly StoryToken[];
  /** The expression after `if`, without an `else disabled` ending. */
  readonly condition: string | undefined;
  /** `if <expression> else disabled`: shown greyed out while false. */
  readonly disabled: boolean;
  /** `else disabled "reason"`. */
  readonly reason: string | undefined;
}

/**
 * Splits `affection > 3 else disabled "Not yet"` into the expression and its
 * `else` ending, found outside quotes; undefined when the ending is malformed.
 */
export function splitStoryChoiceCondition(source: string):
  {readonly condition: string; readonly otherwise?: string; readonly reason?: string} | undefined {
  let quote = "";
  let at = -1;
  for (let index = 0; index < source.length; index += 1) {
    const character = source[index]!;
    if (quote !== "") {
      if (character === "\\") index += 1;
      else if (character === quote) quote = "";
    } else if (character === "\"" || character === "'") quote = character;
    else if (/\s/u.test(character) && /^\selse(?![A-Za-z0-9_])/u.test(source.slice(index))) at = index;
  }
  if (at < 0) return {condition: source.trim()};
  const ending = /^\s+else\s+([A-Za-z]+)(?:\s+("(?:[^"\\]|\\.)*"))?\s*$/u.exec(source.slice(at));
  if (ending === null) return undefined;
  let reason: string | undefined;
  if (ending[2] !== undefined) {
    try { reason = JSON.parse(ending[2]) as string; } catch { return undefined; }
  }
  return {condition: source.slice(0, at).trim(), otherwise: ending[1]!,
    ...(reason === undefined ? {} : {reason})};
}

/**
 * One choice block option: `- text -> label`, optionally `scene=id`, and
 * `if <expression>` after the target. Quote the text (`- "a -> b" -> x`)
 * when it contains `->`.
 */
// Arrows that look like `->` but are not (`=>`, `→`, `- >`, full-width and
// long-vowel forms), before one word at the end of an option line.
// The word may be followed by the option's condition: `- 行く → shop if 星`.
const lookalikeArrow =
  /\s*(=>|⇒|→|➡|➔|- +>|ー\s*[＞>]|[－−‐–—]\s*[＞>]|[-－]\s*＞|＞)\s*([^\s"'=<>＞→⇒➡➔]+)(\s+if\s+\S.*)?\s*$/u;

export function readStoryChoiceOption(trimmed: string):
  StoryChoiceOptionSyntax | {readonly error: string; readonly hint?: string} {
  if (!trimmed.startsWith("-")) return {error: "A [choice] block holds `- text -> label` lines"};
  const body = trimmed.slice(1).trimStart();
  const bodyStart = trimmed.length - body.length;
  let text: string | undefined;
  let arrow: number;
  if (body.startsWith("\"")) {
    let end = 1;
    while (end < body.length && body[end] !== "\"") end += body[end] === "\\" ? 2 : 1;
    try { text = JSON.parse(body.slice(0, end + 1)) as string; } catch { text = undefined; }
    if (text !== undefined && text.length > 0 && body.slice(end + 1).trim() === "")
      return {text, bodyStart, arrow: end + 1, target: "", restStart: bodyStart + body.length, rest: "",
        targetTokens: [], condition: undefined, disabled: false, reason: undefined};
    if (text === undefined || !body.slice(end + 1).trimStart().startsWith("->"))
      return {error: "A quoted choice text must be followed by -> label"};
    arrow = body.indexOf("->", end + 1);
  } else {
    arrow = body.indexOf("->");
    // `- text` alone: picking it goes on after the choice block.
    if (arrow < 0) {
      // `-> label` is an arrow without text, not the text `> label`.
      if (trimmed.startsWith("->")) return {error: "A choice option needs text before ->"};
      text = body.trim();
      if (text.length === 0) return {error: "A choice option needs text: `- text -> label` or `- text`"};
      // `- Go => shop`: a typo for the arrow, not text that goes on after the block.
      const typo = lookalikeArrow.exec(text);
      if (typo !== null) {
        const shown = text.slice(0, typo.index).trim();
        return {error: `${typo[1]!.trim()} is not the arrow of a choice option; write -> (a hyphen and >)`,
          hint: `- ${shown || "text"} -> ${typo[2]!}${typo[3] === undefined ? "" : ` ${typo[3].trim()}`}` +
            `   (quote the text if ${typo[1]!.trim()} is part of it: - "${text}")`};
      }
      return {text, bodyStart, arrow: body.length, target: "", restStart: bodyStart + body.length, rest: "",
        targetTokens: [], condition: undefined, disabled: false, reason: undefined};
    }
    text = body.slice(0, arrow).trim();
  }
  if (text.length === 0) return {error: "A choice option needs text before ->"};
  const after = body.slice(arrow + 2);
  const rest = after.trimStart();
  if (rest.length === 0)
    return {error: "-> needs the label to go to after it",
      hint: `- ${text} -> label, or - ${text} (without ->) to go on after the choice`};
  const restStart = bodyStart + arrow + 2 + after.length - rest.length;
  // `if` starts the condition, which runs to the end of the line. A label
  // may be named if: in `-> if if <condition>` the first one is the label.
  const first = /(?:^|\s)if\s+(\S.*)$/u.exec(rest);
  const second = first?.index === 0 ? /\sif\s+(\S.*)$/u.exec(rest.slice(2)) : null;
  const condition = second === null ? first : Object.assign([second[0], second[1]!], {index: second.index + 2});
  const target = condition === null ? rest : rest.slice(0, condition.index).trimEnd();
  const tokenized = tokenizeStoryCommand(target);
  if (tokenized.error !== undefined) return {error: tokenized.error};
  // After `->`: the label and scene=, then if <condition>; any other word is
  // a mistake, never ignored (`- yes -> x else disabled` has no condition).
  const leftover = tokenized.tokens.filter((token) => !/^[A-Za-z_]+=/u.test(token.raw)).slice(1);
  if (leftover.length > 0) {
    const words = leftover.map((token) => token.raw).join(" ");
    const label = target.slice(0, leftover[0]!.start).trimEnd();
    return {error: `${words} after the label is not part of an option; after -> come the label and if <condition>`,
      hint: /^else(?![A-Za-z0-9_])/u.test(words) ? `- ${text} -> ${label} if <condition> ${words}`
        : `- ${text} -> ${label}${condition === null ? "" : ` if ${condition[1]!}`}`};
  }
  const split = condition === null ? undefined : splitStoryChoiceCondition(condition[1]!);
  if (condition !== null && split === undefined)
    return {error: "An option's condition ends with `else disabled` or `else disabled \"reason\"`"};
  if (split?.otherwise !== undefined && split.otherwise !== "disabled" && split.otherwise !== "hide")
    return {error: `else ${split.otherwise}: write else disabled (shown greyed out) or else hide`};
  return {text, bodyStart, arrow, target, restStart, rest, targetTokens: tokenized.tokens,
    condition: split?.condition, disabled: split?.otherwise === "disabled", reason: split?.reason};
}

/** Lines splits the source into, with the endings kept apart. */
export interface StoryLines {
  readonly bom: boolean;
  readonly lines: string[];
  /** Each line's ending; the last line's is "" unless the file ends with a line break. */
  readonly ends: ("" | StoryLineEnding)[];
  readonly finalNewline: boolean;
}

/**
 * Splits a source into lines at `\n` (a `\r` before it belongs to the
 * ending). A final line break ends the last line rather than starting an
 * empty one; an empty source is one empty line.
 */
export function splitStoryLines(source: string): StoryLines {
  const bom = source.charCodeAt(0) === 0xfeff;
  const lines: string[] = [];
  const ends: ("" | StoryLineEnding)[] = [];
  splitInto(source, bom ? 1 : 0, source.length, lines, ends, true);
  return {bom, lines, ends, finalNewline: ends[ends.length - 1] !== ""};
}

/** Splits `source[from, to)`; the empty piece after a last line break is dropped unless it is all there is. */
function splitInto(source: string, from: number, to: number, lines: string[], ends: ("" | StoryLineEnding)[],
  whole: boolean): void {
  let offset = from;
  for (;;) {
    const newline = source.indexOf("\n", offset);
    if (newline < 0 || newline >= to) {
      if (offset < to || (whole && lines.length === 0)) {
        lines.push(source.slice(offset, to));
        ends.push("");
      }
      return;
    }
    const crlf = newline > offset && source.charCodeAt(newline - 1) === 13;
    lines.push(source.slice(offset, crlf ? newline - 1 : newline));
    ends.push(crlf ? "\r\n" : "\n");
    offset = newline + 1;
  }
}

/** The ending most lines use; on a tie, the first line's. */
function dominantEnding(crlf: number, lf: number, first: "" | StoryLineEnding): StoryLineEnding {
  if (crlf !== lf) return crlf > lf ? "\r\n" : "\n";
  return first === "\r\n" ? "\r\n" : "\n";
}

// Blocks -----------------------------------------------------------------------

/**
 * A `[set]` or `[add]` line: one written under `[choice]` before the first
 * option still opens the block, so parseStory can say where it belongs.
 */
function isAssignmentLine(trimmed: string): boolean {
  return /^\[\s*(?:set|add)\s/u.test(trimmed);
}

/** `[choice]` with only a block's settings (`duration=`, `default=`): a block header when options follow. */
function isChoiceHeader(trimmed: string): boolean {
  if (!trimmed.startsWith("[") || leadingTextTag.test(trimmed)) return false;
  const command = readStoryCommandHead(trimmed);
  return command.error === undefined && command.name === "choice" &&
    command.tokens.slice(1).every((token) => /^[A-Za-z][A-Za-z0-9_-]*=/u.test(token.raw) &&
      !/^(?:text|goto|target|scene|if)=/u.test(token.raw));
}

/**
 * A bare `[choice]` opens a block when an option line follows (or a line
 * starting with `-` that was meant as one, which parseStory then reports),
 * or when an option comes before an `[endchoice]` closing it: then the lines
 * before the first option are mistakes parseStory reports in the block.
 */
function startsChoiceBlock(lines: readonly string[], from: number, to: number): boolean {
  const optionLike = (text: string): boolean => text.startsWith("-") && !isStoryOptionEscape(text);
  let index = from;
  for (; index < to; index += 1) {
    const text = lines[index]!.trim();
    if (text.length === 0 || text.startsWith(";") || isAssignmentLine(text)) continue;
    if (optionLike(text)) return true;
    break;
  }
  for (let seen = false; index < to; index += 1) {
    const text = lines[index]!.trim();
    if (text === "[endchoice]") return seen;
    if (isChoiceHeader(text)) return false;
    seen ||= isStoryOptionLine(text);
  }
  return false;
}

/** `[macro ...]` or `[credits ...]` opening a block of raw lines: its closer, else undefined. */
function rawBlockCloser(trimmed: string): string | undefined {
  if (!trimmed.startsWith("[") || leadingTextTag.test(trimmed)) return undefined;
  const command = readStoryCommandHead(trimmed);
  return command.error === undefined && (command.name === "macro" || command.name === "credits")
    ? `[end${command.name}]` : undefined;
}

/**
 * Where a nested block starting on line `index` (inside a choice) ends, when
 * it is one that delimits itself: a choice block, or a macro or credits
 * block, whose raw lines are never options. Undefined for any other line.
 */
function nestedBlockEnd(lines: readonly string[], index: number, to: number): number | undefined {
  const trimmed = lines[index]!.trim();
  if (isChoiceHeader(trimmed) && startsChoiceBlock(lines, index + 1, to)) return choiceExtent(lines, index, to).end;
  const closer = rawBlockCloser(trimmed);
  if (closer === undefined) return undefined;
  let end = index + 1;
  while (end < to && lines[end]!.trim() !== closer) end += 1;
  return end < to ? end + 1 : to;
}

/**
 * Where the choice block starting on line `start` ends: after its first
 * `[endchoice]` that no block nested in it takes, else (not closed) at `to`.
 */
function choiceExtent(lines: readonly string[], start: number, to: number): {readonly end: number; readonly closed: boolean} {
  for (let index = start + 1; index < to; index += 1) {
    const trimmed = lines[index]!.trim();
    if (trimmed === "[endchoice]") return {end: index + 1, closed: true};
    const nested = nestedBlockEnd(lines, index, to);
    if (nested !== undefined) index = nested - 1;
  }
  return {end: to, closed: false};
}

function choiceOption(trimmed: string): StoryChoiceItem | undefined {
  const option = readStoryChoiceOption(trimmed);
  return "error" in option ? undefined
    : {option: {text: option.text, target: option.target, condition: option.condition ?? null,
      ...(option.disabled ? {disabled: true, reason: option.reason ?? null} : {})}};
}

/**
 * The items of the choice block on `lines[start, last)` (`start` is the
 * `[choice]` line, `last` the `[endchoice]` line or the end). Each option
 * line of this choice starts an item; the lines after it up to the next one
 * are its body, except blank and comment lines at the body's end, which are
 * items of their own. Lines before the first option are items parseStory
 * reports. Indentation plays no part.
 */
function choiceItems(lines: readonly string[], ends: readonly ("" | StoryLineEnding)[], start: number, last: number,
  eol: StoryLineEnding, extentsOnly: boolean): StoryChoiceItem[] {
  const items: StoryChoiceItem[] = [];
  for (let index = start + 1; index < last;) {
    const line = lines[index]!;
    const trimmed = line.trim();
    if (trimmed.length === 0 || trimmed.startsWith(";")) {
      items.push({raw: line, line: index - start});
      index += 1;
      continue;
    }
    const isOption = isStoryOptionLine(trimmed);
    const item: StoryChoiceItem = (isOption ? choiceOption(trimmed) : undefined) ?? {raw: line};
    item.line = index - start;
    items.push(item);
    index += 1;
    if (!isOption) continue;
    let bodyEnd = index;
    for (let next = index; next < last; next += 1) {
      const text = lines[next]!.trim();
      if (text.length === 0 || text.startsWith(";")) continue;
      if (isStoryOptionLine(text)) break;
      const nested = nestedBlockEnd(lines, next, last);
      if (nested !== undefined) next = nested - 1;
      bodyEnd = next + 1;
    }
    if (bodyEnd > index) {
      item.body = buildBlocks(lines, ends, index, bodyEnd, eol, undefined, extentsOnly);
      index = bodyEnd;
    }
  }
  return items;
}

/**
 * The blocks of `lines[from, to)`, as if the text ended at `to`. Each block
 * is decided by its own lines and the ones after it, never the ones before.
 */
function buildBlocks(lines: readonly string[], ends: readonly ("" | StoryLineEnding)[], from: number, to: number,
  eol: StoryLineEnding, heads?: (StoryCommandHead | StorySpeakerHead | undefined)[],
  extentsOnly = heads !== undefined): StoryBlock[] {
  // Given `heads` (or `extentsOnly`, for an option's body), only what
  // parseStory reads is built, and the head each `@` or `[` block was
  // classified by is kept at the block's index.
  const blocks: StoryBlock[] = [];
  const add = <T extends StoryBlock>(block: Omit<T, "id" | "lines">, start: number, end: number): void => {
    const item = block as T;
    item.id = extentsOnly ? "" : newStoryBlockId();
    item.lines = lines.slice(start, end);
    if (extentsOnly) {
      blocks.push(item);
      return;
    }
    for (let at = start; at < end; at += 1) {
      const ending = ends[at]!;
      if (ending !== "" && ending !== eol) {
        item.eols = ends.slice(start, end).map((value) => (value === "" ? eol : value));
        break;
      }
    }
    blocks.push(item);
  };
  for (let index = from; index < to; index += 1) {
    const trimmed = lines[index]!.trim();
    if (trimmed.length === 0) {
      add<StoryBlankBlock>({kind: "blank"}, index, index + 1);
      continue;
    }
    const first = trimmed[0];
    if (first === ";") {
      add<StoryCommentBlock>({kind: "comment", text: trimmed.slice(1).trim()}, index, index + 1);
      continue;
    }
    if (first === "*") {
      // `name` is the text after `*`: a subroutine's `name x=1` keeps its parameters.
      add<StoryLabelBlock>({kind: "label", name: trimmed.slice(1).trim()}, index, index + 1);
      continue;
    }
    if (first === "@") {
      const prose = readStoryProse(lines, index, to);
      const head = readStorySpeakerHead(prose.text);
      if (heads) heads[blocks.length] = head;
      let end = prose.end;
      if (head.error !== undefined) {
        // Not a speaker: kept as text so nothing is lost; parseStory reports it.
        add<StoryNarrationBlock>({kind: "narration", text: prose.text}, index, prose.end + 1);
      } else if (head.rest.length === 0 && head.optionTokens === undefined) {
        const texts: string[] = [];
        while (end + 1 < to) {
          const next = lines[end + 1]!.trim();
          if (next.length === 0 || !isStoryTextLine(next)) break;
          const read = readStoryProse(lines, end + 1, to);
          texts.push(read.text);
          end = read.end;
        }
        add<StorySpeakerBlock>({kind: "speaker", speaker: head.speaker, texts}, index, end + 1);
      } else {
        add<StoryDialogueBlock>({kind: "dialogue", speaker: head.speaker,
          options: head.optionTokens === undefined || extentsOnly ? null : storyArgs(head.optionTokens),
          text: head.rest, gap: head.gap}, index, prose.end + 1);
      }
      index = end;
      continue;
    }
    if (first === "[" && !leadingTextTag.test(trimmed)) {
      const command = readStoryCommandHead(trimmed);
      if (heads) heads[blocks.length] = command;
      const rest = command.tokens.slice(1);
      // A block header takes only named settings ([choice duration=5s
      // default=2]); a line with text= is an option of its own.
      if (isChoiceHeader(trimmed) && startsChoiceBlock(lines, index + 1, to)) {
        const {end, closed} = choiceExtent(lines, index, to);
        const items = choiceItems(lines, ends, index, closed ? end - 1 : end, eol, extentsOnly);
        add<StoryChoiceBlock>({kind: "choice", items, closed,
          ...(rest.length === 0 || extentsOnly ? {} : {args: storyArgs(rest)})}, index, end);
        index = end - 1;
        continue;
      }
      if (command.error === undefined && (command.name === "macro" || command.name === "credits")) {
        const close = `[end${command.name}]`;
        let end = index + 1;
        while (end < to && lines[end]!.trim() !== close) end += 1;
        const closed = end < to;
        add<StoryBodyBlock>({kind: command.name, args: extentsOnly ? [] : storyArgs(rest),
          body: extentsOnly ? [] : lines.slice(index + 1, end), closed}, index, closed ? end + 1 : end);
        index = closed ? end : end - 1;
        continue;
      }
      add<StoryCommandBlock>({kind: "command", name: command.name,
        args: extentsOnly ? [] : storyArgs(rest, storyCommandTakesNames(command.name))}, index, index + 1);
      continue;
    }
    const prose = readStoryProse(lines, index, to);
    add<StoryNarrationBlock>({kind: "narration", text: prose.text}, index, prose.end + 1);
    index = prose.end;
  }
  return blocks;
}

/** What reparseStoryCst keeps about a parsed document: its lines and where its blocks start. */
interface Layout {
  readonly lines: string[];
  readonly ends: ("" | StoryLineEnding)[];
  /** Offset of each line in the source text (after a BOM). */
  readonly offsets: number[];
  /** First line of each block. */
  readonly starts: number[];
  readonly crlf: number;
  readonly lf: number;
}

const layouts = new WeakMap<StorySyntaxDocument, Layout>();

function lineOffsets(lines: readonly string[], ends: readonly string[], base: number): number[] {
  const offsets = new Array<number>(lines.length);
  let offset = base;
  for (let index = 0; index < lines.length; index += 1) {
    offsets[index] = offset;
    offset += lines[index]!.length + ends[index]!.length;
  }
  return offsets;
}

function blockStarts(blocks: readonly StoryBlock[]): number[] {
  const starts = new Array<number>(blocks.length);
  let line = 0;
  for (let index = 0; index < blocks.length; index += 1) {
    starts[index] = line;
    line += blocks[index]!.lines.length;
  }
  return starts;
}

function countEndings(ends: readonly string[], from = 0, to = ends.length): {crlf: number; lf: number} {
  let crlf = 0;
  let lf = 0;
  for (let index = from; index < to; index += 1) {
    if (ends[index] === "\r\n") crlf += 1;
    else if (ends[index] === "\n") lf += 1;
  }
  return {crlf, lf};
}

/** Parses a Story source into its blocks; nothing of the source is lost. */
export function parseStoryCst(source: string): StorySyntaxDocument {
  const {bom, lines, ends, finalNewline} = splitStoryLines(source);
  const {crlf, lf} = countEndings(ends);
  const eol = dominantEnding(crlf, lf, ends[0]!);
  const document: StorySyntaxDocument = {blocks: buildBlocks(lines, ends, 0, lines.length, eol), eol, bom, finalNewline};
  layouts.set(document, {lines, ends, offsets: lineOffsets(lines, ends, bom ? 1 : 0),
    starts: blockStarts(document.blocks), crlf, lf});
  return document;
}

/**
 * What parseStory needs of a source: its lines and each block's kind and
 * lines, classified exactly as parseStoryCst does. The blocks have no ids,
 * arguments, choice items, macro or credits bodies, or per-line endings, and
 * cannot be edited, printed or re-parsed; parseStory reads those from the
 * lines itself, and reuses the heads instead of reading each line twice.
 */
export function parseStoryBlockExtents(source: string): {
  readonly blocks: readonly StoryBlock[];
  /** The head an `@` block (speaker) or a `[` block (command) was read with, by block index. */
  readonly heads: readonly (StoryCommandHead | StorySpeakerHead | undefined)[];
  readonly lines: readonly string[];
  readonly ends: readonly ("" | StoryLineEnding)[];
  readonly finalNewline: boolean;
} {
  const {lines, ends, finalNewline} = splitStoryLines(source);
  const {crlf, lf} = countEndings(ends);
  const heads: (StoryCommandHead | StorySpeakerHead | undefined)[] = [];
  return {blocks: buildBlocks(lines, ends, 0, lines.length, dominantEnding(crlf, lf, ends[0]!), heads),
    heads, lines, ends, finalNewline};
}

/** The ending written after line `line` of `block`. */
function endingOf(document: StorySyntaxDocument, block: StoryBlock, line: number): StoryLineEnding {
  return block.eols?.[line] ?? document.eol;
}

/** Each source line of `document` with the ending written after it ("" for a last line without one). */
export function storyCstLines(document: StorySyntaxDocument):
  {readonly lines: readonly string[]; readonly ends: readonly ("" | StoryLineEnding)[]} {
  // A parsed document still has the lines it was built from.
  return layouts.get(document) ?? collectLines(document);
}

function collectLines(document: StorySyntaxDocument): {lines: string[]; ends: ("" | StoryLineEnding)[]} {
  const lines: string[] = [];
  const ends: ("" | StoryLineEnding)[] = [];
  for (const block of document.blocks) {
    for (let line = 0; line < block.lines.length; line += 1) {
      lines.push(block.lines[line]!);
      ends.push(endingOf(document, block, line));
    }
  }
  if (lines.length > 0 && !document.finalNewline) ends[ends.length - 1] = "";
  return {lines, ends};
}

/** Writes a document back as text: byte for byte the source it was parsed from. */
export function printStoryCst(document: StorySyntaxDocument): string {
  const parts: string[] = document.bom ? ["﻿"] : [];
  let last = -1;
  for (let index = document.blocks.length - 1; index >= 0; index -= 1) {
    if (document.blocks[index]!.lines.length > 0) {
      last = index;
      break;
    }
  }
  if (last < 0) return `${parts.join("")}${document.finalNewline ? document.eol : ""}`;
  for (let index = 0; index <= last; index += 1) {
    const block = document.blocks[index]!;
    for (let line = 0; line < block.lines.length; line += 1) {
      parts.push(block.lines[line]!);
      if (index < last || line < block.lines.length - 1 || document.finalNewline)
        parts.push(endingOf(document, block, line));
    }
  }
  return parts.join("");
}

/** The first line (1-based) of each block. */
export function storyBlockLines(document: StorySyntaxDocument): number[] {
  return blockStarts(document.blocks).map((start) => start + 1);
}

// Speakers ---------------------------------------------------------------------

/** A `@` line that names no speaker, kept as narration. */
export function isMalformedSpeakerLine(block: StoryBlock): boolean {
  return block.kind === "narration" && (block.lines[0] ?? "").trim().startsWith("@");
}

/**
 * The speaker in effect after `block`, given `active` before it: `@alias`
 * (with or without options, without text) opens a speaker scope that a blank
 * line, a line of dialogue, a malformed `@` line, a choice block or a macro
 * or credits block closes. Commands, `[id]` lines, comments and labels leave
 * it open, so the prose after them is still the speaker's.
 */
export function storySpeakerAfter(block: StoryBlock, active: string | null): string | null {
  switch (block.kind) {
    case "blank":
    case "choice":
    case "macro":
    case "credits":
      return null;
    case "speaker":
      return block.speaker;
    case "dialogue":
      return block.text === "" ? block.speaker : null;
    case "narration":
      return isMalformedSpeakerLine(block) ? null : active;
    default:
      return active;
  }
}

/**
 * The speaker (as written) in effect at the start of each block: for a
 * narration block, who says it (null: the narrator).
 */
export function storySpeakerScopes(blocks: readonly StoryBlock[]): (string | null)[] {
  const scopes = new Array<string | null>(blocks.length);
  let active: string | null = null;
  for (let index = 0; index < blocks.length; index += 1) {
    scopes[index] = active;
    active = storySpeakerAfter(blocks[index]!, active);
  }
  return scopes;
}

// Incremental parsing ------------------------------------------------------------

// reparseStoryCst parses only the lines around an edit, with the same block
// builder, and keeps every block before and after it as the same object. A
// typed character then costs a few lines of parsing instead of the whole
// scene, and an editor's memoised rows see unchanged blocks as unchanged.
//
// It rests on one property of buildBlocks: each block is decided by the
// lines from its first line on, never by the lines before it. So:
// - the blocks before the change stay, except the ones whose decision could
//   look at the changed lines (the one just before it peeks at its next line;
//   a bare `[choice]` looks ahead over blank and comment lines);
// - after the change, as soon as the new parse starts a block on a line that
//   was also a block start before and lies in the unchanged tail, every
//   block from there on is the old one.
// The window parsed is cut short of the end of the text; anything that could
// have looked past the cut (an unclosed choice or macro, a bare `[choice]`)
// makes it fall back to a full parse.

export interface StoryParsedText {
  readonly text: string;
  readonly document: StorySyntaxDocument;
}

function layoutOf(document: StorySyntaxDocument): Layout {
  let layout = layouts.get(document);
  if (layout === undefined) {
    const {lines, ends} = collectLines(document);
    const {crlf, lf} = countEndings(ends);
    layout = {lines, ends, offsets: lineOffsets(lines, ends, document.bom ? 1 : 0),
      starts: blockStarts(document.blocks), crlf, lf};
    layouts.set(document, layout);
  }
  return layout;
}

/** The last index in sorted `values` whose value is <= `target` (-1 if none). */
function floorIndex(values: readonly number[], target: number): number {
  let low = 0;
  let high = values.length - 1;
  let found = -1;
  while (low <= high) {
    const middle = (low + high) >> 1;
    if (values[middle]! <= target) {
      found = middle;
      low = middle + 1;
    } else high = middle - 1;
  }
  return found;
}

/** Length of the common prefix of `a` and `b`, compared in chunks. */
function commonPrefix(a: string, b: string): number {
  const max = Math.min(a.length, b.length);
  let at = 0;
  let size = 4096;
  while (at < max) {
    const length = Math.min(size, max - at);
    if (a.startsWith(b.slice(at, at + length), at)) {
      at += length;
    } else if (length > 32) {
      size = length >> 1;
    } else {
      while (at < max && a.charCodeAt(at) === b.charCodeAt(at)) at += 1;
      return at;
    }
  }
  return at;
}

/** Length of the common suffix of `a` and `b`, at most `max`. */
function commonSuffix(a: string, b: string, max: number): number {
  let at = 0;
  let size = 4096;
  while (at < max) {
    const length = Math.min(size, max - at);
    if (a.endsWith(b.slice(b.length - at - length, b.length - at), a.length - at)) {
      at += length;
    } else if (length > 32) {
      size = length >> 1;
    } else {
      while (at < max && a.charCodeAt(a.length - 1 - at) === b.charCodeAt(b.length - 1 - at)) at += 1;
      return at;
    }
  }
  return at;
}

/** Lines past the changed ones the window reads, so the parse can line up with the old blocks again. */
const slack = 48;

const bareChoice = (block: StoryBlock): boolean => block.kind === "command" && block.name === "choice" && block.args.length === 0;

function sameEndings(a: StoryBlock, b: StoryBlock): boolean {
  if (a.eols === undefined || b.eols === undefined) return a.eols === b.eols;
  return a.eols.length === b.eols.length && a.eols.every((value, at) => value === b.eols![at]);
}

/**
 * The document parseStoryCst(text) would return, reusing `previous`'s
 * blocks where the text did not change: blocks equal a full parse in kind,
 * fields, lines and endings, and unchanged ones keep their object (and id).
 */
export function reparseStoryCst(previous: StoryParsedText | undefined, text: string): StorySyntaxDocument {
  if (previous === undefined) return parseStoryCst(text);
  if (previous.text === text) return previous.document;
  const old = previous.document;
  const oldText = previous.text;
  const bom = text.charCodeAt(0) === 0xfeff;
  if (bom !== old.bom || text.endsWith("\n") !== old.finalNewline || old.blocks.length === 0 ||
      text.length === (bom ? 1 : 0)) return parseStoryCst(text);
  const layout = layoutOf(old);
  const {lines: oldLines, ends: oldEnds, offsets, starts} = layout;

  // The changed characters, then the changed lines: [firstChanged, firstTail) of the old ones.
  const prefix = commonPrefix(oldText, text);
  const suffix = commonSuffix(oldText, text, Math.min(oldText.length, text.length) - prefix);
  const firstChanged = Math.max(0, floorIndex(offsets, prefix));
  // A tail line is unchanged when the line break before it is too.
  const firstTail = floorIndex(offsets, oldText.length - suffix) + 1;
  const characterDelta = text.length - oldText.length;
  const middleStart = offsets[firstChanged]!;
  const middleEnd = firstTail < oldLines.length ? offsets[firstTail]! + characterDelta : text.length;
  const middleLines: string[] = [];
  const middleEnds: ("" | StoryLineEnding)[] = [];
  splitInto(text, middleStart, middleEnd, middleLines, middleEnds, false);
  if (firstChanged === 0 && firstTail >= oldLines.length && middleLines.length === 0) return parseStoryCst(text);
  const lines = oldLines.slice(0, firstChanged).concat(middleLines, oldLines.slice(firstTail));
  const ends = oldEnds.slice(0, firstChanged).concat(middleEnds, oldEnds.slice(firstTail));
  if (lines.length === 0) return parseStoryCst(text);

  const removed = countEndings(oldEnds, firstChanged, firstTail);
  const added = countEndings(middleEnds);
  const crlf = layout.crlf - removed.crlf + added.crlf;
  const lf = layout.lf - removed.lf + added.lf;
  if (dominantEnding(crlf, lf, ends[0]!) !== old.eol) return parseStoryCst(text);

  // The changed lines: [head, lines.length - tail) now, [head, oldLines.length - tail) before.
  const head = firstChanged;
  let tail = oldLines.length - firstTail;
  const shortest = Math.min(lines.length, oldLines.length);
  while (tail < shortest - head && lines[lines.length - 1 - tail] === oldLines[oldLines.length - 1 - tail] &&
         ends[ends.length - 1 - tail] === oldEnds[oldEnds.length - 1 - tail]) tail += 1;
  const delta = lines.length - oldLines.length;
  const oldChangedEnd = oldLines.length - tail;
  const changedEnd = lines.length - tail;

  // Start one block before the one holding the change, and before any blank
  // or comment lines a bare [choice] above could be looking across.
  let first = Math.max(0, floorIndex(starts, Math.min(head, oldLines.length - 1)));
  if (first > 0) first -= 1;
  while (first > 0 && (old.blocks[first]!.kind === "blank" || old.blocks[first]!.kind === "comment")) first -= 1;
  // A bare [choice] above may become a block once an option and [endchoice] follow it.
  for (let at = 0; at < first; at += 1) if (bareChoice(old.blocks[at]!)) return parseStoryCst(text);
  const from = starts[first]!;

  // Old block starts in the unchanged tail, where the new parse may line up.
  const candidates: number[] = [];
  for (let at = floorIndex(starts, oldChangedEnd - 1) + 1; at < starts.length && candidates.length < 3; at += 1)
    candidates.push(starts[at]! + delta);
  const until = Math.min(lines.length, Math.max(changedEnd, candidates.at(-1) ?? changedEnd) + slack);
  const window = from < until ? buildBlocks(lines, ends, from, until, old.eol) : [];
  const reachesEnd = until === lines.length;

  /** The old block that started on `oldStart` when it is this block again (a block is a function of its kind and lines). */
  const same = (block: StoryBlock, oldStart: number): StoryBlock => {
    if (oldStart < 0) return block;
    const index = floorIndex(starts, oldStart);
    const candidate = index >= 0 && starts[index] === oldStart ? old.blocks[index]! : undefined;
    return candidate && candidate.kind === block.kind && candidate.lines.length === block.lines.length &&
      candidate.lines.every((value, at) => value === block.lines[at]) && sameEndings(candidate, block) ? candidate : block;
  };
  const finish = (blocks: StoryBlock[]): StorySyntaxDocument => {
    const document: StorySyntaxDocument = {blocks, eol: old.eol, bom: old.bom, finalNewline: old.finalNewline};
    const shifted = offsets.slice(firstTail);
    for (let at = 0; at < shifted.length; at += 1) shifted[at]! += characterDelta;
    layouts.set(document, {lines, ends,
      offsets: offsets.slice(0, firstChanged).concat(lineOffsets(middleLines, middleEnds, middleStart), shifted),
      starts: blockStarts(blocks), crlf, lf});
    return document;
  };
  const blocks: StoryBlock[] = old.blocks.slice(0, first);
  let line = from;
  for (const block of window) {
    if (line >= changedEnd) {
      // A block starts here: was one starting on the same line of the old text?
      const oldStart = line - delta;
      if (oldStart >= oldChangedEnd) {
        const oldIndex = floorIndex(starts, oldStart);
        if (oldIndex >= 0 && starts[oldIndex] === oldStart && (reachesEnd || line + 2 <= until)) {
          for (let at = oldIndex; at < old.blocks.length; at += 1) blocks.push(old.blocks[at]!);
          return finish(blocks);
        }
      }
    }
    // Before the cut, a bare [choice] may have looked past it.
    if (!reachesEnd && bareChoice(block)) return parseStoryCst(text);
    blocks.push(same(block, line < head ? line : line >= changedEnd ? line - delta : -1));
    line += block.lines.length;
  }
  if (!reachesEnd) return parseStoryCst(text);
  return finish(blocks);
}
