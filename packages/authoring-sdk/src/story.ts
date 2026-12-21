import {canonicalJson} from "./canonical-json.js";
import {fnv1a64 as stableId} from "./fnv1a64.js";
import {closestName} from "./player-ui-contract.js";
import {assetIdFromToken, canonicalResourceReference} from "./resources.js";
import {expandStoryPerformances} from "./story-performances.js";
import {buildStoryMacroLibrary, expandStoryMacros, storyMacroDefinitions, type StoryMacroDefinition,
  type StoryMacroLibrary} from "./story-macros.js";
import type {StoryMacroArgumentChecker} from "./story-macro-types.js";
import {inspectTextMarkup} from "./story-text-markup.js";
import {textTagDeclarations} from "./text-tags.js";
import type {StoryAssetCategory} from "./story-assets.js";
import {parseStoryExpression, parseStoryValueExpression} from "./story-expression.js";
import {authorDiagnostics} from "./diagnostic-hints.js";
import {isStoryName, isStoryVariableName, normalizeStoryName, storyNameHint, storyNameInvisibleCharacter,
  visibleStoryName} from "./story-names.js";
import {isMalformedSpeakerLine, isStoryOptionEscape, isStoryOptionLine, isStoryProseLine, parseStoryBlockExtents,
  readStoryChoiceOption, readStoryCommandHead, readStoryProse, readStorySpeakerHead, storyBracketLength,
  storyCommandTakesNames,
  storyInlineTextTagNames, storyLineContinues, tokenizeStoryCommand, type StoryBlock,
  type StoryChoiceBlock, type StoryCommandHead, type StoryLineEnding, type StorySpeakerHead,
  type StoryToken} from "./story-syntax-parse.js";
import {choiceBodyBlocks, choiceBodyLabel, choiceBodySourceId, choiceEndLabel, choiceMenuLabel,
  layoutChoiceBodies} from "./story-choice-body.js";
import {calculationArgument, leftoverDiagnostic, splitTopLevelCommas} from "./story-collection-args.js";
import {isStoryTransitionProblem, readStoryTransition, storyBuiltinRules, storyCharacterPositions,
  storyDurationMs, storyPositionCode, storyPositionSuggestion, storyTransitionArguments,
  storyTransitionIr, type StoryTransitionEdit, storyToneLooks, storyParticleKinds, storyParticleSynonyms,
  storyParticleAmounts, storyMaskKinds, storyCaptionPlaces} from "./story-staging.js";
import {storyLineWith} from "./story-line-hint.js";
import {isStoryMusicProblem, storyLoopPointsProblem, storyMusicTracks} from "./story-music.js";
import {mergeStoryVariables, storyVariableDeclaration,
  type StoryVariableDeclaration} from "./story-variables.js";
import type {
  AuthoringDiagnostic,
  CharacterDocument,
  ExtensionCommand,
  ExtensionManifest,
  ExtensionParameter,
  GameVariable,
  JsonValue,
  RuntimeIrOperation,
  RuntimeSourceMap,
  SourceSpan,
  StoryArgument,
  StoryCompileContext,
  StoryCompileResult,
  StoryDocument,
  StoryNode,
} from "./types.js";

const maximumStoryBytes = 16 * 1024 * 1024;
const identifierPattern = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;
const audioDurationPattern = /^(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?(?:ms|s)?$/u;
const positiveNumberPattern = /^(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/u;
const signedNumberPattern = /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u;
const hexColorPattern = /^#?[0-9a-fA-F]{6}$/u;
/** A number from 0 to 1 (an amount). */
function unitNumber(value: string): boolean {
  return positiveNumberPattern.test(value) && Number(value) <= 1;
}
// Built-in command parameters are closed. `set` accepts a variable name as a
// key, `if` is an expression, and extension commands have their own contract.
const builtinNamedArguments: Readonly<Record<string, readonly string[]>> = {
  id: ["value"],
  "choice.wait": [],
  chapter: ["title"],
  say: ["speaker", "text", "character"],
  narrate: ["text"],
  bg: ["asset", "duration", "transition", ...storyTransitionArguments, "x", "y", "zoom", "rotate",
    "anchor", "ease", "from-x", "from-y", "from-zoom"],
  image: ["name", "asset", "x", "y", "zoom", "rotate", "anchor", "alpha", "z", "duration",
    "ease", "from-x", "from-y", "from-zoom", "from-alpha"],
  "image.hide": ["name", "duration"],
  transition: ["style", "duration", ...storyTransitionArguments, "wait", "effect"],
  "transition.default": ["style", "duration", ...storyTransitionArguments],
  arrange: ["mode"],
  direction: ["mode", "focus", "camera", "motion"],
  // [show kei smile left]: the character, expression and position go by place only.
  show: ["asset", "x", "y", "scale", "rotate", "z", "flip", "transition", "duration", ...storyTransitionArguments],
  move: ["character", "x", "y", "scale", "rotate", "duration", "ease", "wait"],
  // [hide yuki]: the character goes by place only.
  hide: ["transition", "image", "duration", ...storyTransitionArguments],
  face: ["character", "face", "transition", "duration", ...storyTransitionArguments],
  credits: ["duration", "skippable", "size", "color", "font"],
  choice: ["text", "goto", "scene", "if", "else", "reason", "duration", "default"],
  jump: ["target", "scene"],
  call: ["target", "scene"],
  return: [], end: [], wait: ["duration"],
  add: ["name", "amount"],
  voice: ["asset", "fade", "loop", "volume"],
  bgm: ["asset", "fade", "loop", "volume", "loop-start", "loop-end"],
  ambience: ["asset", "fade", "loop", "volume", "loop-start", "loop-end"],
  se: ["asset", "fade", "loop", "volume", "channel"],
  "bgm.queue": ["asset", "loop", "loop-start", "loop-end"], "bgm.queue.clear": [],
  "bgm.next": ["fade"], "bgm.pause": [], "bgm.resume": [],
  // duration= is every command's time (fade= starts music and sound).
  "bgm.stop": ["duration"], "ambience.stop": ["duration"],
  "se.stop": ["duration", "channel"], "voice.stop": [],
  act: ["character", "image", "preset", "size", "duration", "loop", "ease"],
  video: ["asset", "skippable"],
  timeline: ["timeline", "await", "speed"],
  motion: ["asset", "await", "speed"], "motion.stop": [],
  ui: ["route", "operation"],
  hud: ["visible", "duration"],
  notice: ["text", "duration"],
  nvl: [], adv: [], "nvl.clear": [],
  auto: ["mode", "speed", "wait", "lock"], "skip.stop": [], "skip.disable": [], "skip.enable": [],
  unlock: ["kind", "id"],
  effect: ["value", "duration"], shake: ["duration", "amplitude", "target", "dir", "count"],
  flash: ["color", "alpha", "duration", "loop"], tone: ["mode", "color", "amount", "duration"],
  // Stage dressing.
  particles: ["kind", "amount", "wind", "layer", "duration"],
  mask: ["kind", "image", "amount", "duration"],
  letterbox: ["mode", "size", "color", "duration"],
  curtain: ["mode", "color", "duration"],
  caption: ["text", "style", "at", "duration"],
  camera: ["move", "target", "amount", "value", "x", "y", "zoom", "rotate", "focus", "blur", "sway", "image", "duration",
    "ease", "wait"],
  depth: ["target", "value", "image", "duration", "ease", "wait"],
  else: [], endif: [], endwhile: [], break: [], continue: [],
  // Lists and tables ([list.add 所持品 "薬草"], [table.add 回数 会話 1], [for x in list]).
  "list.add": ["name", "value"], "list.remove": ["name", "value"], "list.clear": ["name"],
  "table.set": ["name", "key", "value"], "table.add": ["name", "key", "amount"],
  "table.remove": ["name", "key"], "table.clear": ["name"],
  for: [], endfor: [],

};

function durationMilliseconds(value: string): number | undefined {
  if (!audioDurationPattern.test(value)) return undefined;
  const seconds = value.endsWith("s") && !value.endsWith("ms");
  const milliseconds = Number(value.replace(/(?:ms|s)$/u, "")) * (seconds ? 1000 : 1);
  return Number.isFinite(milliseconds) && milliseconds >= 0 && milliseconds <= 2_147_483_647
    ? milliseconds : undefined;
}

/** Per-play gain in percent of the bus volume; 100 leaves the bus level unchanged. */
function validPlaybackVolume(value: string): boolean {
  if (!/^\d+(?:\.\d+)?$/u.test(value)) return false;
  const percent = Number(value);
  return Number.isFinite(percent) && percent >= 0 && percent <= 100;
}

function validSoundChannel(value: string): boolean {
  return /^[1-9][0-9]?$/u.test(value) && Number(value) <= 64;
}

function validAudioDuration(value: string): boolean {
  return durationMilliseconds(value) !== undefined;
}

/**
 * The reference a missing picture compiles to while writing (missingImages
 * "placeholder"): the Player draws a stand-in labelled with what follows.
 */
export const missingImagePrefix = "PrismatiX-missing/";

interface SourceLine {
  readonly text: string;
  readonly line: number;
  /** UTF-16 index of the line in the source. */
  readonly offset: number;
  /**
   * The offset generated operation identities use: the line's UTF-16 index
   * in the source with every line's leading whitespace left out, so that
   * indenting (formatStory) never changes an identity.
   */
  readonly identityOffset: number;
  readonly byteOffset: number;
  /** UTF-8 length of `text`: most spans start at its first column or end after its last. */
  readonly bytes: number;
}

/**
 * The lines of a parsed Story as parseStory numbers them: offsets after a
 * BOM, a `\r` that ends the file without a `\n` dropped, and an empty line
 * after a final line break.
 */
function sourceLines(syntax: {readonly lines: readonly string[]; readonly ends: readonly ("" | StoryLineEnding)[];
  readonly finalNewline: boolean}): SourceLine[] {
  const {lines, ends} = syntax;
  const result: SourceLine[] = [];
  let offset = 0;
  let identityOffset = 0;
  let byteOffset = 0;
  for (let index = 0; index < lines.length; index += 1) {
    const ending = ends[index]!;
    const text = lines[index]!;
    const bytes = Buffer.byteLength(text, "utf8");
    const shown = ending === "" ? text.replace(/\r$/u, "") : text;
    result.push({text: shown, line: index + 1, offset, identityOffset, byteOffset,
      bytes: shown === text ? bytes : Buffer.byteLength(shown, "utf8")});
    offset += text.length + ending.length;
    // Neither line endings (LF or CRLF) nor trailing spaces change an identity.
    identityOffset += text.trim().length + 1;
    byteOffset += bytes + ending.length;
  }
  if (syntax.finalNewline) result.push({text: "", line: lines.length + 1, offset, identityOffset, byteOffset, bytes: 0});
  return result;
}

function span(path: string, line: SourceLine, startColumn: number, endColumn: number): SourceSpan {
  const byteAt = (column: number) => line.byteOffset +
    (column === 1 ? 0 : column - 1 === line.text.length ? line.bytes
      : Buffer.byteLength(line.text.slice(0, column - 1), "utf8"));
  return {
    path,
    start: {line: line.line, column: startColumn, offset: byteAt(startColumn)},
    end: {line: line.line, column: endColumn, offset: byteAt(endColumn)},
  };
}

function error(code: string, message: string, sourceSpan?: SourceSpan, details?: string): AuthoringDiagnostic {
  return {
    severity: "error",
    code,
    message,
    ...(sourceSpan === undefined ? {} : {path: sourceSpan.path, span: sourceSpan}),
    ...(details === undefined ? {} : {details}),
  };
}

/**
 * The span of `length` UTF-16 units at `index` of a node's first source
 * line, so an editor can underline one word. Falls back to the node's span
 * when the text lies elsewhere or the node was not read from its own line
 * (macro expansions report at the call).
 */
function spanInNode(node: StoryNode, index: number, length: number): SourceSpan {
  const first = node.raw.split("\n", 1)[0]!.replace(/\r$/u, "");
  const trimmed = first.trim();
  if (node.macroOrigin !== undefined || index < 0 || index + length > first.length ||
      trimmed.length === 0 || first.indexOf(trimmed) + 1 !== node.span.start.column) return node.span;
  const lineStart = node.span.start.offset -
    Buffer.byteLength(first.slice(0, node.span.start.column - 1), "utf8");
  const at = (column: number) => ({line: node.span.start.line, column,
    offset: lineStart + Buffer.byteLength(first.slice(0, column - 1), "utf8")});
  return {path: node.span.path, start: at(index + 1), end: at(index + 1 + length)};
}

/** Where `name` is written as a whole word in a node's first line, from `from` on. */
function wordSpan(node: StoryNode, name: string, from: number, fallback: SourceSpan): SourceSpan {
  // `-` needs no escape outside a class (and may not have one with /u).
  const escaped = name.replace(/[.*+?^${}()|[\]\\]/gu, "\\$&");
  const pattern = new RegExp(`(?<![A-Za-z0-9_.$-])${escaped}(?![A-Za-z0-9_.-])`, "gu");
  pattern.lastIndex = from;
  const match = pattern.exec(node.raw.split("\n", 1)[0]!);
  return match === null ? fallback : spanInNode(node, match.index, name.length);
}

/** A command's variable argument: its name, after the command's own name. */
function variableArgumentSpan(node: StoryNode, name: string): SourceSpan {
  const first = node.raw.split("\n", 1)[0]!;
  const command = node.name === undefined ? -1 : first.indexOf(node.name);
  return wordSpan(node, name, command < 0 ? 0 : command + node.name!.length, node.span);
}

/**
 * Where an expression names an unknown variable: the name in the node's
 * first line, searched from where the expression is written (`from`), else
 * `fallback`.
 */
function unknownVariableSpan(node: StoryNode, message: string | undefined, from: SourceSpan | undefined,
  fallback: SourceSpan): SourceSpan {
  const unknown = /^Unknown game variable '([^']+)'$/u.exec(message ?? "");
  if (unknown === null) return fallback;
  return wordSpan(node, unknown[1]!,
    from !== undefined && from.start.line === node.span.start.line ? from.start.column - 1 : 0, fallback);
}

interface DecodedValue {
  readonly value: JsonValue;
  readonly error?: string;
}

function decodeValue(raw: string): DecodedValue {
  if (raw === "true") return {value: true};
  if (raw === "false") return {value: false};
  if (raw === "null") return {value: null};
  if (/^-?(?:0|[1-9]\d*)$/u.test(raw)) return {value: Number.parseInt(raw, 10)};
  if (/^-?(?:0|[1-9]\d*)\.\d+(?:[eE][+-]?\d+)?$/u.test(raw)) return {value: Number.parseFloat(raw)};
  if ((raw.startsWith("[") && raw.endsWith("]")) || (raw.startsWith("{") && raw.endsWith("}"))) {
    try {
      return {value: JSON.parse(raw) as JsonValue};
    } catch {
      return {value: raw, error: "Structured Story command arguments must use valid JSON"};
    }
  }
  if (raw.length >= 2 && raw.startsWith("\"") && raw.endsWith("\"")) {
    try {
      return {value: JSON.parse(raw) as string};
    } catch {
      return {value: raw.slice(1, -1)};
    }
  }
  if (raw.length >= 2 && raw.startsWith("'") && raw.endsWith("'")) {
    return {value: raw.slice(1, -1).replace(/\\'/gu, "'").replace(/\\\\/gu, "\\")};
  }
  return {value: raw};
}

function parseArguments(path: string, line: SourceLine, tokens: readonly StoryToken[],
  diagnostics: AuthoringDiagnostic[], argumentBaseColumn: number,
  namedArguments = true, uniqueNames = true): StoryArgument[] {
  const seenNames = new Set<string>();
  return tokens.map((token) => {
    // `if` is an expression, not a command's name=value argument list.
    // Preserve operators and quoted '=' characters for the expression parser.
    // A quoted word is a value however it reads (`"a = b"`): an `=` names an
    // argument only before any quote.
    const firstEquals = namedArguments ? token.raw.indexOf("=") : -1;
    const firstQuote = token.raw.search(/["']/u);
    const equals = firstEquals > 0 && (firstQuote < 0 || firstQuote > firstEquals) ? firstEquals : -1;
    const name = equals > 0 ? token.raw.slice(0, equals) : undefined;
    const raw = equals > 0 ? token.raw.slice(equals + 1) : token.raw;
    const start = argumentBaseColumn + token.start + (equals > 0 ? equals + 1 : 0);
    const argumentSpan = span(path, line, start, start + raw.length);
    // `[set ok = hp>=1 && hp>=0]` repeats `hp>`: words of an expression.
    if (name !== undefined && uniqueNames) {
      if (seenNames.has(name)) diagnostics.push(error("PXSTORY1016",
        `Duplicate command argument: ${name}`, argumentSpan));
      seenNames.add(name);
    }
    const decoded = decodeValue(raw);
    if (decoded.error !== undefined) diagnostics.push(error("PXSTORY1014", decoded.error, argumentSpan));
    return {
      ...(name === undefined ? {} : {name}),
      raw,
      value: decoded.value,
      span: argumentSpan,
    };
  });
}

/** Builds a `[choice]` node from one block option line, or reports why it is not one. */
function choiceOptionNode(path: string, line: SourceLine,
  diagnostics: AuthoringDiagnostic[]): StoryNode | undefined {
  const trimmed = line.text.trim();
  const column = line.text.indexOf(trimmed) + 1;
  const lineSpan = span(path, line, column, column + trimmed.length);
  const option = readStoryChoiceOption(trimmed);
  if ("error" in option) {
    diagnostics.push({...error("PXSTORY1240", option.error, lineSpan),
      ...(option.hint === undefined ? {} : {hint: option.hint})});
    return undefined;
  }
  const bodyColumn = column + option.bodyStart;
  const restColumn = column + option.restStart;
  const flowArguments = parseArguments(path, line, option.targetTokens, diagnostics, restColumn);
  const textSpan = span(path, line, bodyColumn, bodyColumn + Math.max(1, option.arrow));
  const expression = option.condition;
  const expressionColumn = expression === undefined ? 0
    : restColumn + option.rest.lastIndexOf(expression);
  return {
    id: `story-${stableId(`${path}:${line.identityOffset}:${trimmed}`)}`,
    kind: "command",
    span: lineSpan,
    raw: line.text,
    name: "choice",
    arguments: [
      {name: "text", raw: option.text, value: option.text, span: textSpan},
      ...flowArguments,
      ...(expression === undefined ? [] : [{name: "if", raw: expression, value: expression,
        span: span(path, line, expressionColumn, expressionColumn + expression.length)}]),
      // `else disabled "reason"`: the long form's else=disabled reason="...".
      ...(option.disabled ? [{name: "else", raw: "disabled", value: "disabled", span: lineSpan}] : []),
      ...(option.reason === undefined ? [] : [{name: "reason", raw: JSON.stringify(option.reason),
        value: option.reason, span: lineSpan}]),
    ],
  };
}

/**
 * A line an input method changed: `－ 雨` or `— 雨` (a dash that is not the
 * hyphen of an option, inside a choice) or `［endchoice］` / `［set x = 1］`
 * (full-width brackets around a command). Read as text, it would change the
 * story silently, so it is warned with the line as it was meant.
 */
function inputMethodSlip(trimmed: string, inChoice: boolean): {readonly message: string; readonly hint: string} | undefined {
  const dash = /^([－‐‑‒–—―−])[\s　]+(\S.*)$/u.exec(trimmed);
  if (inChoice && dash !== null)
    return {message: `This line starts with ${dash[1]}, not the hyphen of an option, so it is text in the option above`,
      hint: `- ${dash[2]}`};
  if (!trimmed.startsWith("［")) return undefined;
  const ascii = trimmed.replace(/［/gu, "[").replace(/］/gu, "]");
  const name = readStoryCommandHead(ascii).name.normalize("NFKC");
  if (!ascii.endsWith("]") || !(builtinStoryCommands as readonly string[]).includes(name)) return undefined;
  return {message: "This command is written with full-width brackets ［ ］, so it is shown as text",
    hint: ascii.replace(/^\[[^\s\]]+/u, `[${name}`)};
}

/** What to type for a command line that does not read (PXSTORY1012, PXSTORY1013). */
function commandSyntaxHint(message: string, trimmed: string): string {
  if (message === "Command is missing a closing bracket") {
    const length = storyBracketLength(trimmed, 0);
    if (length !== undefined && length < trimmed.length)
      return `A command line holds only the command; put the rest on the next line:\n${trimmed.slice(0, length)}\n${
        trimmed.slice(length).trim()}`;
    return trimmed.endsWith("］") ? `${trimmed.slice(0, -1)}]` : `${trimmed}]`;
  }
  if (message === "Unterminated quoted command argument") {
    const inside = trimmed.endsWith("]") ? trimmed.slice(0, -1) : trimmed;
    const quote = (inside.match(/"/gu) ?? []).length % 2 === 1 ? "\"" : "'";
    return `Close the quote: ${inside}${quote}]`;
  }
  if (message === "Command name is required") return "Write the command's name after [, such as [wait 1s], or delete the empty [ ]";
  return "Each [ inside the command needs its ], and each { its }; write [ as text with [[";
}

/** What to type for a speaker line that does not read (PXSTORY1011, PXSTORY1013, PXSTORY1015). */
function speakerSyntaxHint(code: string, trimmed: string): string {
  if (code === "PXSTORY1013") return "Close the speaker's options with ]: @yuki[voice=v01] text";
  const bracketed = /^@[「『【（(]([^」』】）)\s]+)[」』】）)]\s*(.*)$/u.exec(trimmed);
  if (bracketed !== null) return `Write the name without brackets: @${bracketed[1]}${bracketed[2] ? ` ${bracketed[2]}` : ""}`;
  if (code === "PXSTORY1015") return /^@\s/u.test(trimmed)
    ? `Write the name right after @, without a space: @${trimmed.slice(1).trim()}`
    : "Write the speaker's name after @ (at most 512 bytes): @湊 text, or @\"A B\" text for a name with spaces";
  return "Write a character's alias or a name right after @: @yuki text";
}

interface ActiveSpeaker {
  readonly name: string;
  readonly literal: boolean;
  readonly display: boolean;
}

function speakerFields(speaker: ActiveSpeaker) {
  return {name: speaker.name, ...(speaker.literal ? {literalSpeaker: true} : {}),
    ...(speaker.display ? {displaySpeaker: true} : {})};
}

/**
 * Reads a Story into nodes and diagnostics. The source is first parsed into
 * its syntax blocks (story-syntax-parse.ts), the ones editors show, so there
 * is one grammar; this reads each block's meaning.
 */
export function parseStory(text: string, path = "Story/untitled.pxstory"): StoryDocument {
  const diagnostics: AuthoringDiagnostic[] = [];
  const nodes: StoryNode[] = [];
  if (Buffer.byteLength(text, "utf8") > maximumStoryBytes) {
    diagnostics.push(error("PXSTORY1001", "Story exceeds the 16 MiB limit"));
    return {path, nodes, diagnostics};
  }
  // A UTF-8 BOM is read past: offsets and identities start after it (story-syntax-parse.ts).

  const syntax = parseStoryBlockExtents(text);
  const lines = sourceLines(syntax);
  const texts = lines.map((line) => line.text);
  let activeSpeaker: ActiveSpeaker | undefined;
  // While an option's body is read: that option's id (each line's
  // `choiceBody`) and the end of the body's lines, which a `\` continuation
  // does not cross.
  let body: string | undefined;
  let limit = texts.length;
  const add = (node: StoryNode): void => {
    nodes.push(body === undefined ? node : {...node, choiceBody: body});
  };

  /**
   * The line at `index`; prose ending in `\` takes the next non-blank lines
   * too, so one displayed line may span several source lines.
   */
  const logical = (index: number) => {
    const line = lines[index]!;
    let trimmed = line.text.trim();
    const startColumn = line.text.indexOf(trimmed) + 1;
    let lineSpan = span(path, line, startColumn, startColumn + trimmed.length);
    let raw = line.text;
    let prose = trimmed;
    let end = index;
    let identityText = trimmed;
    if (isStoryProseLine(trimmed) && storyLineContinues(trimmed)) {
      const read = readStoryProse(texts, index, limit);
      end = read.end;
      prose = read.text;
      raw = texts.slice(index, end + 1).join("\n");
      trimmed = raw.trim();
      identityText = texts.slice(index, end + 1).map((text) => text.trimStart()).join("\n").trim();
      const lastText = lines[end]!.text.trimEnd();
      lineSpan = {path, start: lineSpan.start,
        end: span(path, lines[end]!, lastText.length + 1, lastText.length + 1).end};
    }
    // Deterministic fallback for unannotated source. Published save/seen
    // identity can be pinned independently of path, offset, and prose with
    // an [id ...] directive immediately before an observable operation.
    const id = `story-${stableId(`${path}:${line.identityOffset}:${identityText}`)}`;
    return {line, trimmed, prose, raw, startColumn, lineSpan, id, end};
  };

  /** Prose: the active speaker's line, or narration. Returns the last line it took. */
  const proseNode = (index: number): number => {
    const at = logical(index);
    const slip = inputMethodSlip(at.trimmed, body !== undefined);
    if (slip !== undefined)
      diagnostics.push({...error("PXSTORY1294", slip.message, at.lineSpan), severity: "warning", hint: slip.hint});
    add({
      id: at.id,
      kind: activeSpeaker === undefined ? "narration" : "dialogue",
      span: at.lineSpan,
      raw: at.raw,
      // `-- text` is the text `- text` (in a choice, `- ` starts an option), everywhere alike.
      text: isStoryOptionEscape(at.prose) ? at.prose.slice(1) : at.prose,
      ...(activeSpeaker === undefined ? {} : speakerFields(activeSpeaker)),
    });
    return at.end;
  };

  /**
   * `@alias` starts a speaker block; `@alias text` speaks exactly one line.
   * Quoted and non-identifier names (`@"A B"`, `@湊`) are display names
   * rather than character aliases.
   */
  const speakerNode = (index: number, read?: StorySpeakerHead): void => {
    const at = logical(index);
    const head = read ?? readStorySpeakerHead(at.prose);
    if (head.error !== undefined || head.name === undefined) {
      if (head.error !== undefined) diagnostics.push({...error(head.error.code, head.error.message, at.lineSpan),
        hint: speakerSyntaxHint(head.error.code, at.trimmed)});
      activeSpeaker = undefined;
      return;
    }
    const options = head.optionTokens === undefined ? undefined
      : parseArguments(path, at.line, head.optionTokens, diagnostics, at.startColumn + head.optionsAt! + 2);
    const speaker = {name: head.name, literal: head.literal, display: head.display};
    if (head.rest.length === 0) {
      if (options !== undefined) diagnostics.push(error("PXSTORY1018",
        "Speaker options apply to one line; write its text after them", at.lineSpan));
      activeSpeaker = speaker;
      add({id: at.id, kind: "speaker", span: at.lineSpan, raw: at.raw, ...speakerFields(speaker)});
    } else {
      activeSpeaker = undefined;
      add({id: at.id, kind: "dialogue", span: at.lineSpan, raw: at.raw, text: head.rest,
        ...speakerFields(speaker), ...(options === undefined ? {} : {options})});
    }
  };

  /** A command line's name and arguments, or undefined after reporting why it is not one. */
  const commandHead = (index: number, read?: StoryCommandHead) => {
    const at = logical(index);
    const head = read ?? readStoryCommandHead(at.trimmed);
    if (head.error !== undefined) {
      diagnostics.push({...error(head.error.code, head.error.message, at.lineSpan),
        hint: commandSyntaxHint(head.error.message, at.trimmed)});
      return undefined;
    }
    const [command, ...argumentTokens] = head.tokens;
    const parsedArguments = parseArguments(path, at.line, argumentTokens, diagnostics,
      at.startColumn + head.textStart, storyCommandTakesNames(command!.raw), command!.raw !== "set");
    return {at, name: command!.raw, parsedArguments};
  };

  /** A trimmed line's span, for a diagnostic about the line as a whole. */
  const lineSpanAt = (index: number): SourceSpan => {
    const line = lines[index]!;
    const trimmed = line.text.trim();
    const column = line.text.indexOf(trimmed) + 1;
    return span(path, line, column, column + trimmed.length);
  };

  /** A `[choice]` block: its options, each with the body indented under it. */
  const readChoice = (block: StoryChoiceBlock, start: number, head: StoryCommandHead | undefined): void => {
    const command = commandHead(start, head)!;
    // [choice duration=5s default=2]: the header's settings travel on the
    // first option, as the long form writes them there.
    const settings = command.parsedArguments;
    for (const argument of settings)
      if (argument.name !== "duration" && argument.name !== "default")
        diagnostics.push({...error("PXSTORY1017", `Unknown choice block argument: ${argument.name ?? argument.raw}`,
          argument.span), hint: "A [choice] block line takes duration= and default="});
    let count = 0;
    for (const item of block.items) {
      const at = start + item.line!;
      const trimmed = texts[at]!.trim();
      if (trimmed.length === 0 || trimmed.startsWith(";")) continue;
      if (isStoryOptionLine(trimmed)) {
        // A line that does not read as an option is reported; its body is still read.
        const option = choiceOptionNode(path, lines[at]!, diagnostics);
        if (option !== undefined) {
          // Each option knows its block: the next [choice] block is the next menu.
          add(count === 0 ? {...option, choiceBlock: command.at.id, arguments: [...option.arguments!,
            ...settings.filter((argument) => argument.name === "duration" || argument.name === "default")]}
            : {...option, choiceBlock: command.at.id});
          count += 1;
        }
        if (item.body === undefined) continue;
        // Without [endchoice] the block runs to the end of the scene: the
        // missing [endchoice] is the one mistake reported, not its lines'.
        const reported = diagnostics.length;
        const outer = body;
        const outerLimit = limit;
        const from = nodes.length;
        // Under a line that does not read as an option (reported), its lines are read as they stand.
        body = option?.id ?? outer;
        limit = at + 1 + item.body.reduce((total, inner) => total + inner.lines.length, 0);
        activeSpeaker = undefined;
        readBlocks(item.body, undefined, at + 1);
        body = outer;
        limit = outerLimit;
        activeSpeaker = undefined;
        if (!block.closed) diagnostics.splice(reported);
        else if (option !== undefined) diagnostics.push(...choiceBodyBlocks(nodes.slice(from), option.id));
        continue;
      }
      // Before the first option: every line after one is in an option's body.
      const head = readStoryCommandHead(trimmed);
      diagnostics.push(trimmed.startsWith("[") && (head.name === "set" || head.name === "add")
        ? {...error("PXSTORY1240", `[${head.name}] in a [choice] block belongs to an option`, lineSpanAt(at)),
          hint: "Move it below the option it belongs to, on the lines after - text"}
        : trimmed.startsWith("-")
          ? {...error("PXSTORY1240", "An option starts with - and a space", lineSpanAt(at)),
            hint: `- ${trimmed.replace(/^-+\s*/u, "")}`}
        : inputMethodSlip(trimmed, true) !== undefined
          ? {...error("PXSTORY1240", inputMethodSlip(trimmed, true)!.message, lineSpanAt(at)),
            hint: inputMethodSlip(trimmed, true)!.hint}
          : {...error("PXSTORY1240", "A [choice] block holds `- text -> label` lines", lineSpanAt(at)),
            hint: "Start each option with - and a space: - text, or - text -> label"});
    }
    if (!block.closed) {
      // `［endchoice］` (full-width brackets) or `[endchoice] ; done` (more
      // after it) does not end the block: say so at that line.
      let slipped = -1;
      let trailing = false;
      for (let at = start + 1; at < texts.length && slipped < 0; at += 1) {
        const trimmed = texts[at]!.trim();
        if (inputMethodSlip(trimmed, true)?.hint === "[endchoice]") slipped = at;
        else if (/^\[\s*endchoice\s*\]./iu.test(trimmed.normalize("NFKC"))) { slipped = at; trailing = true; }
      }
      const rest = slipped < 0 ? "" : texts[slipped]!.trim().normalize("NFKC").replace(/^\[\s*endchoice\s*\]/iu, "").trim();
      diagnostics.push(slipped < 0 ? {...error("PXSTORY1241", "[choice] block is missing its [endchoice]", command.at.lineSpan),
        hint: "Add a line [endchoice] after the last option and its lines"}
        : trailing ? {...error("PXSTORY1241", `[choice] block is missing its [endchoice]; line ${slipped + 1} has more ` +
          "after [endchoice], which must be alone on its line", lineSpanAt(slipped)),
          hint: rest.startsWith(";") ? `[endchoice]   (put the comment on a line of its own: ${rest})` : "[endchoice]"}
        : {...error("PXSTORY1241", `[choice] block is missing its [endchoice]; line ${slipped + 1} writes it with ` +
          "full-width brackets ［ ］", lineSpanAt(slipped)), hint: "[endchoice]"});
    }
    else if (count === 0)
      diagnostics.push({...error("PXSTORY1242", "[choice] block has no options", command.at.lineSpan),
        hint: "Write each option under [choice] as - text -> label (or - text), then [endchoice]"});
    activeSpeaker = undefined;
  };

  /** Reads `blocks`, whose first line is `first`, into nodes. */
  const readBlocks = (blocks: readonly StoryBlock[],
    heads: readonly (StoryCommandHead | StorySpeakerHead | undefined)[] | undefined, first: number): void => {
    let index = first;
    for (let blockIndex = 0; blockIndex < blocks.length; blockIndex += 1) {
      const block = blocks[blockIndex]!;
      // The heads the blocks were classified by: the same text read the same way.
      const speakerHead = heads?.[blockIndex] as StorySpeakerHead | undefined;
      const head = heads?.[blockIndex] as StoryCommandHead | undefined;
      const start = index;
      index += block.lines.length;
      switch (block.kind) {
        case "blank":
          activeSpeaker = undefined;
          break;
        case "comment": {
          const at = logical(start);
          add({id: at.id, kind: "comment", span: at.lineSpan, raw: at.raw, text: at.trimmed.slice(1).trim()});
          break;
        }
        case "label": {
          const at = logical(start);
          // Labels are names in any language, read in NFC (story-names.ts).
          // `*name x=1 y=""` is a subroutine with parameters and defaults.
          const written = at.trimmed.slice(1).trim();
          const space = written.search(/[ \t]/u);
          const name = normalizeStoryName(space < 0 ? written : written.slice(0, space));
          if (!isStoryName(name)) {
            // KAG's `*start|Title` names a save point; Story names chapters with [chapter].
            const bar = name.indexOf("|");
            const invisible = storyNameInvisibleCharacter(name);
            diagnostics.push({...error("PXSTORY1010", invisible !== undefined
              ? `Label ${name} holds an invisible character (${invisible.codePoint}) after "${name.slice(0, invisible.index)}"`
              : `Label must be a name: letters and digits of any language, _, - and . (${name || "empty"})`, at.lineSpan),
              hint: bar > 0 && isStoryName(name.slice(0, bar))
                ? `Drop |${name.slice(bar + 1)}: write *${name.slice(0, bar)} (name a chapter with [chapter ${name.slice(bar + 1)}])`
                : storyNameHint(name)!});
          }
          // An option's body runs only when the option is picked: nothing may jump into it.
          if (body !== undefined)
            diagnostics.push({...error("PXSTORY1336", `*${name} is inside an option's body; a label cannot be`, at.lineSpan),
              hint: `Move *${name} out of the choice (below [endchoice]), and end the body with [jump ${name}]`});
          let parameters: StoryArgument[] | undefined;
          if (space >= 0) {
            const tokenized = tokenizeStoryCommand(written.slice(space));
            parameters = parseArguments(path, at.line, tokenized.tokens, diagnostics,
              at.startColumn + 1 + space);
          }
          add({id: at.id, kind: "label", span: at.lineSpan, raw: at.raw, name,
            ...(parameters === undefined ? {} : {arguments: parameters})});
          break;
        }
        case "narration": {
          if (isMalformedSpeakerLine(block)) speakerNode(start, speakerHead);
          else proseNode(start);
          break;
        }
        case "dialogue":
          speakerNode(start, speakerHead);
          break;
        case "speaker":
          speakerNode(start, speakerHead);
          // After the head's own lines: a `\` continuation may carry it onto the next.
          for (let line = logical(start).end + 1; line < index; line += 1) line = proseNode(line);
          break;
        case "command": {
          const command = commandHead(start, head);
          if (command === undefined) break;
          if (command.name === "endchoice") {
            // `[choice]` then `[endchoice]` with no option between: one empty block.
            let before = nodes.length - 1;
            while (before >= 0 && nodes[before]!.kind === "comment") before -= 1;
            const opener = nodes[before];
            if (opener?.kind === "command" && opener.name === "choice" && opener.choiceBlock === undefined &&
                (opener.arguments ?? []).every((argument) => argument.name === "duration" || argument.name === "default")) {
              nodes.splice(before, 1);
              diagnostics.push({...error("PXSTORY1242", "[choice] block has no options", opener.span),
                hint: "Write each option under [choice] as - text -> label (or - text), then [endchoice]"});
              break;
            }
            diagnostics.push({...error("PXSTORY1241", "[endchoice] closes no [choice] block", command.at.lineSpan),
              hint: "Delete this line, or open the block above it: [choice], then - text -> label lines"});
            break;
          }
          if (command.name === "endcredits") {
            diagnostics.push({...error("PXSTORY1270", "[endcredits] closes no [credits] block", command.at.lineSpan),
              hint: "Delete this line, or open the block above it with [credits]"});
            break;
          }
          add({id: command.at.id, kind: "command", span: command.at.lineSpan, raw: command.at.raw,
            name: command.name, arguments: command.parsedArguments});
          break;
        }
        case "choice":
          readChoice(block, start, head);
          break;
        case "macro":
        case "credits": {
          // A macro body stays source text; each call parses it after
          // substitution. A credits body is the roll, one item per line.
          const command = commandHead(start, head)!;
          const name = block.kind;
          const close = `[end${name}]`;
          const end = block.closed ? index - 1 : body === undefined ? lines.length : index;
          if (!block.closed)
            diagnostics.push({...error(name === "macro" ? "PXSTORY1190" : "PXSTORY1270",
              `${name} is missing its ${close}`, command.at.lineSpan),
              hint: `Close it with a line that is exactly ${close}, after the last line of the ${name}`});
          const text = texts.slice(start + 1, end).join("\n");
          const last = lines[Math.min(end, lines.length - 1)]!;
          add({id: command.at.id, kind: "command", raw: command.at.raw, name, arguments: command.parsedArguments,
            text, span: {path, start: command.at.lineSpan.start,
              end: span(path, last, last.text.length + 1, last.text.length + 1).end}});
          activeSpeaker = undefined;
          break;
        }
      }
    }
  };
  readBlocks(syntax.blocks, syntax.heads, 0);
  return {path, nodes, diagnostics: authorDiagnostics(diagnostics)};
}

/**
 * A value written as a command argument: quoted text, a number, true/false,
 * a variable or a calculation. Text is always quoted: a bare word that names
 * no variable is an error (`bare`), never text. Encoded as an expression with
 * its type, or the reason it is none.
 */
function storyValueOperand(argument: StoryArgument, variables: readonly GameVariable[] | undefined):
  {readonly value: unknown; readonly type: string} | {readonly error: string; readonly bare?: boolean} {
  const value = argument.value;
  if (typeof value === "number" || typeof value === "boolean" ||
      (typeof value === "string" && /^(?:"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*')$/u.test(argument.raw)))
    return {value: {kind: "literal", value}, type: typeof value === "number"
      ? Number.isInteger(value) ? "integer" : "number" : typeof value};
  const parsed = parseStoryValueExpression(argument.raw, variables);
  if (parsed.error === undefined && parsed.encoded !== undefined)
    return {value: JSON.parse(parsed.encoded) as unknown, type: parsed.valueType ?? "unknown"};
  const bare = /^Unknown game variable/u.test(parsed.error ?? "") && /^[^\s"'()+*\/%<>=!&|,-]+$/u.test(argument.raw);
  return bare ? {error: `${argument.raw} is not a variable; text is written in quotes`, bare: true}
    : {error: parsed.error ?? "invalid value"};
}

/** Whether a value of type `given` may go into a variable or parameter of type `wanted`. */
function typeFits(wanted: string, given: string): boolean {
  return given === "unknown" || wanted === "unknown" || wanted === given || (wanted === "number" && given === "integer");
}

/** Shown text and whether it opens with `[extend]` (goes on in the message on screen). */
function continuedText(text: string): {readonly text: string; readonly extend: boolean} {
  return text.startsWith("[extend]") ? {text: text.slice("[extend]".length), extend: true} : {text, extend: false};
}

/** Under a text markup mistake: what to write instead. */
const textMarkupHints: Readonly<Record<string, string>> = {
  PXSTORY1180: "Write [[ for a bracket shown as text, or use a text tag such as [b], [w] or [ruby=...]",
  PXSTORY1187: "[link=tips:apple]りんご[/link], [link=action:mode.auto]Auto[/link] or [link=https://example.com]site[/link]",
  PXSTORY1181: "[size=150%] or [size=40], [color=#RRGGBB]",
  PXSTORY1182: "Close it with its [/name] tag, or leave it open to the end of the line on purpose",
  PXSTORY1184: "Put the tag around [ruby=...]...[/ruby] instead of inside it",
  PXSTORY1185: "[w 500ms] pauses, [w] waits for a click, [speed 50%] slows the reveal",
  PXSTORY1186: "Start the line with [extend] to go on in the message; put [nw] at the very end",
  PXSTORY1189: "Close it on the same line: [s]crossed out[/s], [u]underlined[/u]; [end] stops the story",
  PXSTORY1179: "[wait]",
  PXSTORY1197: "An option's text takes [b] [i] [u] [s], [if x]...[/if] and {values}; put waits and links on the lines after the choice",
};

// Arguments other engines (KAG's time=, music's fade=) or a habit write that
// this language spells another way: the line as this language writes it.
function writtenElsewhere(node: StoryNode, name: string,
  args: ReadonlyMap<string, StoryArgument>): string | undefined {
  const command = node.name!;
  const value = args.get(name)?.raw;
  if (value === undefined) return undefined;
  if (name === "position" && command === "move")
    return storyLineWith(command, node.arguments, {drop: ["position"],
      append: [storyPositionSuggestion(stringValue(args.get(name)) ?? value) ?? value]});
  // [show kei smile left]: the character first, then the expression and the
  // position, all without their names.
  if (command === "show" && ["character", "expression", "position"].includes(name)) {
    const word = (key: string): string | undefined => args.has(key) ? stringValue(args.get(key)) ?? args.get(key)!.raw
      : undefined;
    const unnamed = [...args.keys()].filter((key) => key.startsWith("$"));
    const place = word("position");
    const named = [word("expression"), place === undefined ? undefined : storyPositionSuggestion(place) ?? place]
      .filter((text): text is string => text !== undefined);
    const character = word("character");
    return character === undefined
      ? storyLineWith(command, node.arguments, {drop: ["expression", "position"], append: named})
      : storyLineWith(command, node.arguments, {drop: ["character", "expression", "position", ...unnamed],
        append: [character, ...unnamed.map((key) => word(key)!), ...named]});
  }
  // [hide yuki 800ms]: the character first, without its name.
  if (command === "hide" && name === "character") {
    const unnamed = [...args.keys()].filter((key) => key.startsWith("$"));
    const word = (key: string): string => stringValue(args.get(key)) ?? args.get(key)!.raw;
    return storyLineWith(command, node.arguments, {drop: ["character", ...unnamed],
      append: [word("character"), ...unnamed.map(word)]});
  }
  // One spelling each: [choice text=... goto=...], [jump target=...], [show ... asset=...].
  const renamed: Readonly<Record<string, Readonly<Record<string, string>>>> = {
    choice: {target: "goto"}, jump: {goto: "target"}, call: {goto: "target"}, show: {sprite: "asset"}};
  const canonical = Object.hasOwn(renamed, command) && Object.hasOwn(renamed[command]!, name)
    ? renamed[command]![name] : undefined;
  if (canonical !== undefined)
    return args.has(canonical) ? storyLineWith(command, node.arguments, {drop: [name]})
      : storyLineWith(command, node.arguments, {rename: {[name]: canonical}});
  if ((name === "time" && (command === "act" || command === "hud")) ||
      (name === "fade" && ["bgm.stop", "ambience.stop", "se.stop"].includes(command)))
    return args.has("duration") ? storyLineWith(command, node.arguments, {drop: [name]})
      : storyLineWith(command, node.arguments, {rename: {[name]: "duration"}});
  if (name === "intro" && (command === "bgm" || command === "ambience") && args.has("$0"))
    return `${storyLineWith(command, node.arguments, {drop: ["intro"], replace: {$0: value},
      append: ["then", args.get("$0")!.raw]})}: the first track plays once, then the next one loops`;
  return undefined;
}

function argumentMap(node: StoryNode): Map<string, StoryArgument> {
  const result = new Map<string, StoryArgument>();
  let positional = 0;
  for (const argument of node.arguments ?? []) {
    const name = argument.name ?? `$${positional++}`;
    result.set(name, argument);
  }
  return result;
}

function stringValue(argument: StoryArgument | undefined): string | undefined {
  if (argument === undefined || argument.value === null || typeof argument.value === "object") return undefined;
  return String(argument.value);
}

/** A decoded argument value as stringValue gives it. */
function literalText(value: JsonValue): string | undefined {
  return value === null || typeof value === "object" ? undefined : String(value);
}


/** `text` when it is exactly one command argument token, else undefined. */
function singleStoryToken(text: string): string | undefined {
  const tokenized = tokenizeStoryCommand(text);
  return tokenized.error === undefined && tokenized.tokens.length === 1 ? tokenized.tokens[0]!.raw : undefined;
}

/**
 * `[set name=value]` / `[set name = a + b]`: the variable and the text after
 * the assignment `=` (not one of `==`, `!=`, `<=`, `>=`), outside quotes.
 */
function setAssignment(node: StoryNode): {readonly name: string; readonly value: string} | undefined {
  const text = (node.arguments ?? []).map((argument) =>
    argument.name === undefined ? argument.raw : `${argument.name}=${argument.raw}`).join(" ");
  let quote = "";
  for (let index = 0; index < text.length; index += 1) {
    const character = text[index]!;
    if (quote !== "") {
      if (character === "\\") index += 1;
      else if (character === quote) quote = "";
    } else if (character === "\"" || character === "'") quote = character;
    else if (character === "=" && !"!<>=".includes(text[index - 1] ?? "") && text[index + 1] !== "=")
      return {name: text.slice(0, index).trim(), value: text.slice(index + 1).trim()};
  }
  return undefined;
}

/**
 * A project effect uniform written in Story: `0.8`, `0.5,0.5` or a colour
 * `#RRGGBB`/`#RRGGBBAA` (four channels from 0 to 1).
 */
export function storyEffectParameterValue(value: string): number[] | undefined {
  const hex = /^#([0-9a-fA-F]{6})([0-9a-fA-F]{2})?$/u.exec(value);
  if (hex) {
    const digits = `${hex[1]}${hex[2] ?? "FF"}`;
    return [0, 2, 4, 6].map((at) => Math.round((parseInt(digits.slice(at, at + 2), 16) / 255) * 10000) / 10000);
  }
  const parts = value.split(",");
  if (parts.length < 1 || parts.length > 4 || !parts.every((part) => /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u.test(part.trim())))
    return undefined;
  const numbers = parts.map((part) => Number(part.trim()));
  return numbers.every((number) => Number.isFinite(number)) ? numbers : undefined;
}

/** Relative actions the native Stage plays on characters, images, and the background. */
export const storyActorActions = [
  "hop", "jump", "startle", "yawn", "bow", "nod", "nods", "tremble",
  "shake-head", "sway", "float", "wiggle", "dip", "lift", "nudge-right",
  "nudge-left", "bob", "waver", "stop",
] as const;

/** The named camera moves of [camera]: `[camera push-in hero]`, `[camera rack-focus bg]`. */
export const storyCameraMoves = [
  "push-in", "pull-back", "pan-left", "pan-right", "pan-up", "pan-down", "rack-focus", "sway", "still", "reset",
] as const;

/**
 * Depths by name ([depth bg far]): how many camera distances behind the
 * characters' plane (0); negative is nearer. Any number in `storyDepthRange`
 * is a depth too.
 */
export const storyDepthNames: Readonly<Record<string, number>> = {far: 3, back: 1, stage: 0, near: -0.3};
export const storyDepthRange = {min: -0.9, max: 50} as const;

/** The Runtime IR slot of a stage position (story-staging.ts), or undefined. */
function characterPosition(value: string | undefined): string | undefined {
  return storyPositionCode(value);
}

/** A map keyed by Story names: keys and lookups are read in NFC. */
class StoryNameMap<V> extends Map<string, V> {
  override get(key: string): V | undefined { return super.get(normalizeStoryName(key)); }
  override has(key: string): boolean { return super.has(normalizeStoryName(key)); }
  override set(key: string, value: V): this { return super.set(normalizeStoryName(key), value); }
}

function characterIndex(characters: readonly CharacterDocument[]): Map<string, CharacterDocument> {
  const result = new StoryNameMap<CharacterDocument>();
  for (const character of characters) {
    result.set(character.id, character);
    for (const alias of character.aliases) result.set(alias, character);
  }
  // Display names (`[show 湊 ...]`, `@湊`) resolve when exactly one
  // character uses them and they do not shadow an id or alias.
  const byDisplay = new StoryNameMap<CharacterDocument[]>();
  for (const character of characters)
    for (const name of new Set([character.displayName,
      ...Object.values(character.displayNames ?? {})]))
      byDisplay.set(name, [...byDisplay.get(name) ?? [], character]);
  for (const [name, owners] of byDisplay)
    if (owners.length === 1 && !result.has(name)) result.set(name, owners[0]!);
  return result;
}

function finiteNumbers(value: JsonValue, length: number): value is number[] {
  return Array.isArray(value) && value.length === length && value.every((item) => typeof item === "number" && Number.isFinite(item));
}

function typeMatches(value: JsonValue, parameter: ExtensionParameter): boolean {
  switch (parameter.type) {
    case "null": return value === null;
    case "boolean": return typeof value === "boolean";
    case "integer": return typeof value === "number" && Number.isInteger(value);
    case "number": return typeof value === "number" && Number.isFinite(value);
    case "string":
    case "token":
    case "uuid": return typeof value === "string";
    case "resource":
      return typeof value === "string" || (value !== null && !Array.isArray(value) && typeof value === "object" &&
        (typeof value.id === "string" || typeof value.uuid === "string" || typeof value.path === "string"));
    case "vec2":
      return finiteNumbers(value, 2) || (value !== null && !Array.isArray(value) && typeof value === "object" &&
        typeof value.x === "number" && Number.isFinite(value.x) && typeof value.y === "number" && Number.isFinite(value.y));
    case "rect": return finiteNumbers(value, 4);
    case "color": return finiteNumbers(value, 4) && value.every((channel) => Number.isInteger(channel) && channel >= 0 && channel <= 255);
    case "array": return Array.isArray(value);
    case "object": return value !== null && !Array.isArray(value) && typeof value === "object";
  }
}

function normalizeExtensionArguments(node: StoryNode, descriptor: ExtensionCommand, diagnostics: AuthoringDiagnostic[]): Record<string, JsonValue> | undefined {
  const authored = argumentMap(node);
  const normalized: Record<string, JsonValue> = {};
  const known = new Set(descriptor.parameters.map((parameter) => parameter.name));
  const initialErrors = diagnostics.filter((item) => item.severity === "error").length;
  for (const parameter of descriptor.parameters) {
    const argument = authored.get(parameter.name);
    const value = argument?.value ?? parameter.default;
    if (value === undefined) {
      if (parameter.required === true) diagnostics.push(error("PXSTORY1201", `Command ${descriptor.id} requires argument ${parameter.name}`, node.span));
      continue;
    }
    if (!typeMatches(value, parameter)) {
      diagnostics.push(error("PXSTORY1202", `Command ${descriptor.id} argument ${parameter.name} has the wrong type`, argument?.span ?? node.span));
      continue;
    }
    if (parameter.enum !== undefined && !parameter.enum.some((candidate) => canonicalJson(candidate, false) === canonicalJson(value, false))) {
      diagnostics.push(error("PXSTORY1203", `Command ${descriptor.id} argument ${parameter.name} is not an allowed value`, argument?.span ?? node.span));
    }
    if (typeof value === "number") {
      if (parameter.range?.minimum !== undefined && value < parameter.range.minimum) diagnostics.push(error("PXSTORY1204", `Command ${descriptor.id} argument ${parameter.name} is below its minimum`, argument?.span ?? node.span));
      if (parameter.range?.maximum !== undefined && value > parameter.range.maximum) diagnostics.push(error("PXSTORY1205", `Command ${descriptor.id} argument ${parameter.name} exceeds its maximum`, argument?.span ?? node.span));
    }
    normalized[parameter.name] = value;
  }
  for (const [name, argument] of authored) {
    if (name.startsWith("$") || known.has(name)) continue;
    if (descriptor.allowAdditionalParameters !== true) {
      diagnostics.push(error("PXSTORY1206", `Command ${descriptor.id} does not declare argument ${name}`, argument.span));
    } else {
      normalized[name] = argument.value;
    }
  }
  const finalErrors = diagnostics.filter((item) => item.severity === "error").length;
  return finalErrors === initialErrors ? normalized : undefined;
}

/** Command names a macro may not take. Inline text tags too: a line opening
 * with one is prose, not a call. */
function reservedMacroNames(extensions: readonly ExtensionManifest[] | undefined): Set<string> {
  return new Set([...builtinStoryCommands, ...Object.keys(builtinNamedArguments),
    ...storyInlineTextTagNames,
    ...(extensions ?? []).flatMap((extension) => (extension.commands ?? []).map((command) => command.id))]);
}

/**
 * Parses the project's `storyMacros` files into macros every Story can call
 * (pass the result as `storyMacros` in the compile context). Diagnostics
 * about the files themselves are returned here once, not per Story.
 */
export function createStoryMacroLibrary(
  files: readonly {readonly path: string; readonly source: string}[],
  extensions?: readonly ExtensionManifest[],
): {readonly library: StoryMacroLibrary; readonly diagnostics: readonly AuthoringDiagnostic[]} {
  return buildStoryMacroLibrary(files, {reserved: reservedMacroNames(extensions), parse: parseStory});
}

/**
 * The author-defined commands a Story can call: its own `[macro]`s, then the
 * project's shared ones. Pass the result to storyCommandSchema as `macros`.
 */
export function collectStoryMacros(document: StoryDocument, options: {
  readonly extensions?: readonly ExtensionManifest[];
  readonly storyMacros?: StoryMacroLibrary;
} = {}): readonly StoryMacroDefinition[] {
  const local = storyMacroDefinitions(document, {reserved: reservedMacroNames(options.extensions), parse: parseStory});
  return [...local, ...[...options.storyMacros?.macros.values() ?? []]
    .filter((shared) => !local.some((own) => own.name === shared.name))];
}

/**
 * Reads the `[var ...]` declarations of Story sources, in order, for merging
 * into the game catalog with `mergeStoryVariables`. Declarations inside
 * macro bodies are not read (compileStory reports them).
 */
export function collectStoryVariableDeclarations(
  files: readonly {readonly path: string; readonly source: string}[],
): {readonly declarations: readonly StoryVariableDeclaration[];
  readonly diagnostics: readonly AuthoringDiagnostic[]} {
  const declarations: StoryVariableDeclaration[] = [];
  const diagnostics: AuthoringDiagnostic[] = [];
  for (const file of files) {
    // Most scenes declare nothing; skip parsing them here.
    if (!/^[ \t]*\[\s*var\s/mu.test(file.source)) continue;
    for (const node of parseStory(file.source, file.path).nodes) {
      if (node.kind !== "command" || node.name !== "var") continue;
      const declaration = storyVariableDeclaration(node, diagnostics);
      if (declaration !== undefined) declarations.push(declaration);
    }
  }
  return {declarations, diagnostics};
}

/**
 * A variable as a line sees it: a game variable, or a subroutine's
 * parameter or [local] (scope "local"), or a [for] loop's variable (type
 * "unknown" for a list's items).
 */
type ScopedVariable = GameVariable & {
  readonly role?: "parameter" | "local" | "loop";
  /** The subroutine a parameter or [local] belongs to. */
  readonly owner?: string;
};

/** A label that runs as a subroutine: it has parameters, is [call]ed, or holds [local]s or [return value]. */
interface Subroutine {
  readonly label: StoryNode;
  readonly reason: "parameters" | "call" | "local" | "return";
  readonly locals: Map<string, ScopedVariable>;
  readonly parameters: {name: string; value: string; type: string}[];
  /** What its [return value] lines give ("unknown" when a name hides it). */
  readonly returnTypes: Set<string>;
}

/**
 * What a typed macro parameter checks at the call: characters the project
 * registers and asset names under its `storyAssets` roots. Without them
 * (a lone compileStory) any name passes and the expanded line reports.
 */
function macroArgumentChecker(context: StoryCompileContext): StoryMacroArgumentChecker {
  const characters = characterIndex(context.characters ?? []);
  const names = [...new Set((context.characters ?? []).flatMap((character) =>
    [...character.aliases, character.displayName]))];
  return {
    ...((context.characters?.length ?? 0) === 0 ? {} : {character: (value: string) => {
      if (characters.has(value)) return {known: true};
      // The closest name, else the first character: the hint shows a real one.
      const nearest = closestName(value, names, 3) ?? context.characters![0]!.aliases[0];
      return {known: false, ...(nearest === undefined ? {} : {nearest})};
    }}),
    ...(context.storyAssets === undefined ? {} : {asset: (category, value) => {
      // A path or catalogue token is checked where the expanded line uses it.
      if (value.includes("/") || value.includes(":") || /\.[A-Za-z0-9]+$/u.test(value)) return {known: true};
      // The rule images every Player carries.
      if (category === "rule" && (storyBuiltinRules as readonly string[]).includes(value)) return {known: true};
      // While writing, a picture not drawn yet is a warning on the expanded line.
      if (context.missingImages === "placeholder" && (category === "bg" || category === "sprite")) return {known: true};
      const found = context.storyAssets!.resolve(category, value);
      if (found === undefined || found.kind !== "missing") return {known: true};
      // Without roots for the kind the expanded line reports the name.
      if (found.roots.length === 0) return {known: true};
      return {known: false, ...(found.nearest === undefined ? {} : {nearest: found.nearest})};
    }}),
  };
}

export function compileStory(document: StoryDocument, context: StoryCompileContext): StoryCompileResult {
  const diagnostics = [...document.diagnostics];
  // A line's save identity lives in the .pxids.json sidecar. The only [id]
  // nodes compiled are the ones applyStoryIdentityMap makes from it (their
  // ids start with story-map-); `prismatix ids --write` moves written ones there.
  for (const node of document.nodes)
    if (node.kind === "command" && node.name === "id" && !node.id.startsWith("story-map-"))
      diagnostics.push({...error("PXSTORY1419",
        "[id] lines are not Story: a line's save identity is kept in the .pxids.json file beside it", node.span),
      hint: "Run prismatix ids <project> --write: it moves the [id] lines into the .pxids.json file"});
  const expansion = expandStoryMacros(document, {
    documentId: context.documentId,
    reserved: reservedMacroNames(context.extensions),
    parse: parseStory,
    ...(context.storyMacros === undefined ? {} : {shared: context.storyMacros}),
    checker: macroArgumentChecker(context),
  });
  diagnostics.push(...expansion.diagnostics);
  // [perform name …]: a performance's steps, each at its time (story-performances.ts).
  const performed = expandStoryPerformances(expansion.nodes, {parse: parseStory,
    ...(context.performances === undefined ? {} : {library: context.performances})});
  diagnostics.push(...performed.diagnostics);
  // Author-defined commands, for "did you mean" on a misspelt call.
  const macroNames = collectStoryMacros(document, {
    ...(context.extensions === undefined ? {} : {extensions: context.extensions}),
    ...(context.storyMacros === undefined ? {} : {storyMacros: context.storyMacros}),
  }).map((macro) => macro.name);
  // Option bodies run after their choice's options: laid out so, with the
  // hidden labels and jumps they compile to as marker nodes.
  const choiceLayout = layoutChoiceBodies(performed.nodes);
  const nodes = choiceLayout.nodes;
  // Expanded lines report at the call; name the macro definition as well.
  const macroOrigins = new Map<SourceSpan, string>();
  for (const node of nodes)
    if (node.macroOrigin !== undefined) macroOrigins.set(node.span, node.macroOrigin);
  const labels = new StoryNameMap<StoryNode>();
  for (const node of nodes) {
    if (node.kind !== "label" || node.name === undefined) continue;
    if (labels.has(node.name)) {
      // A project build renames labels: name it as written, never by its internal name.
      const written = node.raw.trim().slice(1).trim().split(/[ 	]/u, 1)[0]!.replace(/^[^:]*:/u, "") || node.name;
      const first = labels.get(node.name)!;
      diagnostics.push({...error("PXSTORY1101", `Duplicate label: ${written}`, node.span),
        hint: `*${written} is already on line ${first.span.start.line}; rename this one (for example *${written}_2) ` +
        "and point the [jump]s meant for it at the new name"});
    } else labels.set(node.name, node);
  }
  // Labels as written (`*name`): a project build renames labels, and the
  // Player also finds a label by the name written (an extension's label
  // parameter, ctx.session.jump).
  const labelAliases = new Set<string>();
  for (const node of nodes) {
    if (node.kind !== "label") continue;
    const written = node.raw.trim().slice(1).trim().split(/[ \t]/u, 1)[0];
    if (written) labelAliases.add(normalizeStoryName(written));
  }
  const characters = characterIndex(context.characters ?? []);
  // [var] declarations join the game catalog. A project build has already
  // merged them, so the same declaration is found again unchanged there.
  const declarations: StoryVariableDeclaration[] = [];
  for (const node of nodes) {
    if (node.kind !== "command" || node.name !== "var") continue;
    if (node.macroOrigin !== undefined) {
      diagnostics.push({...error("PXSTORY1252", "Declare variables outside macros", node.span),
        hint: `Move ${node.raw.trim().split(/\r?\n/u, 1)[0]} out of the macro, onto its own line in a scene; the macro may still [set] it`});
      continue;
    }
    const declaration = storyVariableDeclaration(node, diagnostics);
    if (declaration !== undefined) declarations.push(declaration);
  }
  let game = context.game;
  if (declarations.length > 0) {
    const merged = mergeStoryVariables(game ?? {format: "PrismatiXGame", schemaRevision: 1,
      variables: []}, declarations);
    diagnostics.push(...merged.diagnostics);
    game = merged.game;
  }
  // The game variables (the catalog with this Story's [var]s).
  const globals = new StoryNameMap<ScopedVariable>();
  for (const value of game?.variables ?? []) globals.set(value.name, value);
  // Each subroutine's parameters and [local]s (scope "local"), the
  // subroutine the line being compiled belongs to, and the variables of the
  // [for] loops open around it, innermost last.
  const subroutines = new StoryNameMap<Subroutine>();
  let currentOwner: string | undefined;
  const loopVariables: ScopedVariable[] = [];
  // What a name reads where the line is: a loop's variable, a parameter or
  // [local] of the line's own subroutine, else a game variable.
  const variables = {
    get(name: string): ScopedVariable | undefined {
      const wanted = normalizeStoryName(name);
      for (let index = loopVariables.length - 1; index >= 0; index -= 1)
        if (loopVariables[index]!.name === wanted) return loopVariables[index];
      return (currentOwner === undefined ? undefined : subroutines.get(currentOwner)?.locals.get(wanted)) ??
        globals.get(wanted);
    },
    has(name: string): boolean { return this.get(name) !== undefined; },
    values(): ScopedVariable[] {
      const seen = new Set<string>();
      const result: ScopedVariable[] = [];
      const local = currentOwner === undefined ? [] : [...subroutines.get(currentOwner)?.locals.values() ?? []];
      for (const variable of [...loopVariables].reverse().concat(local, [...globals.values()]))
        if (!seen.has(variable.name)) { seen.add(variable.name); result.push(variable); }
      return result;
    },
    keys(): string[] { return this.values().map((variable) => variable.name); },
  };
  // The variables expressions may read where the line is; rebuilt when the
  // subroutine or the open loops change.
  let known: readonly GameVariable[] | undefined;
  let knownScope = "";
  const knownVariables = (): readonly GameVariable[] | undefined => {
    if (game === undefined) return undefined;
    const scope = `${currentOwner ?? ""}|${loopVariables.map((variable) => variable.name).join("|")}`;
    if (known === undefined || scope !== knownScope) {
      known = variables.values();
      knownScope = scope;
    }
    return known;
  };
  // Short fixes for the mistakes beginners make most; shown under the error.
  const characterHint = (alias: string): string => {
    const suggestion = closestName(alias, characters.keys(), 2);
    if (suggestion !== undefined) return `Did you mean ${suggestion}?`;
    const known = [...new Set([...characters.values()].map((character) =>
      character.aliases[0] ?? character.id))];
    return known.length === 0 ? `Add it with prismatix add character ${alias}`
      : `Known characters: ${known.slice(0, 8).join(", ")}; add another with prismatix add character ${alias}`;
  };
  const expressionHint = (character: CharacterDocument, wanted: string): string => {
    const names = character.expressions.flatMap((value) => [value.id, ...value.aliases]);
    const suggestion = closestName(wanted, names, 2);
    return suggestion !== undefined ? `Did you mean ${suggestion}?`
      : `${character.aliases[0] ?? character.id} has ${character.expressions
        .map((value) => value.aliases[0] ?? value.id).slice(0, 8).join(", ") || "no expressions"}`;
  };
  const labelHint = (target: string): string => {
    // An invisible character makes two names that look alike different:
    // never suggest a name that still holds one.
    if (storyNameInvisibleCharacter(target) !== undefined) return storyNameHint(target)!;
    const suggestion = closestName(target, labels.keys(), 2);
    if (suggestion !== undefined && storyNameInvisibleCharacter(suggestion) !== undefined) {
      const label = labels.get(suggestion)!;
      return `The label on line ${label.span.start.line} holds an invisible character; retype that line as *${
        visibleStoryName(suggestion)}`;
    }
    return suggestion !== undefined ? `Did you mean ${suggestion}?`
      : `Add a label line *${target} where the story should continue`;
  };
  // Loop variables of [for] loops already closed: named after their [endfor].
  const endedLoopVariables = new Set<string>();
  const variableHint = (name: string): string => {
    if (endedLoopVariables.has(name) && !variables.has(name))
      return `${name} is the variable of a [for] loop and exists only between its [for] and [endfor]`;
    const suggestion = closestName(name, variables.keys(), 2);
    return suggestion !== undefined ? `Did you mean ${suggestion}?` : `Declare it with [var ${name}=0]`;
  };
  const withHint = (diagnostic: AuthoringDiagnostic, hint: string): AuthoringDiagnostic =>
    ({...diagnostic, hint});
  // Under an expression error: the likely fix for the commonest mistakes,
  // read from the message and, when given, the expression as written.
  const formulaHint = (message: string | undefined, source?: string): string => {
    const written = source?.trim() ?? "";
    const subscript = /([^\s()[\],+*\/%<>=!&|-]+)\s*\[\s*([^\]]+?)\s*\]/u.exec(written);
    if (subscript !== null && !/^\[/u.test(written)) return `A list's item is item(list, n): item(${subscript[1]}, ${subscript[2]})`;
    const member = /([^\s()[\],+*\/%<>=!&|.-]+)\s*\.\s*(count|length|size|len)\b/u.exec(written);
    if (member !== null) return `count(${member[1]}) gives how many items it holds`;
    const lengthCall = /\b(?:len|length|size)\s*\(\s*([^()]+?)\s*\)/u.exec(written);
    if (lengthCall !== null) return `count(${lengthCall[1]}) gives how many items it holds`;
    const membership = /^(.+?)\s+(?:in|not\s+in)\s+([^\s()]+)$/u.exec(written);
    if (membership !== null)
      return `has(${membership[2]}, ${membership[1]}) is true when the list holds it${/\bnot\s+in\b/u.test(written)
        ? `; !has(${membership[2]}, ${membership[1]}) when it does not` : ""}`;
    const unknown = /^Unknown game variable '([^']+)'$/u.exec(message ?? "")?.[1];
    if (unknown !== undefined) return localElsewhere(unknown) ?? variableHint(unknown);
    if (message === "Division by zero") return "Divide by a number other than 0";
    if (message?.startsWith("Unknown function"))
      return "random(1, 6), chance(30), min(a, b), max(a, b), abs(x), floor(x), ceil(x), round(x), " +
        "count(list), has(list, x), item(list, 1), get(table, key), keys(table), pick(list)";
    const collection = /^(count|has|item|get|keys|pick)\(\) needs a (list|table)/u.exec(message ?? "");
    if (collection !== null)
      return collection[1] === "count" ? "count(所持品) counts the items of a list or table ([var 所持品=[]]); a number is not counted"
        : `${collection[1]}() takes a ${collection[2]} first: ${collection[1] === "item" ? "item(所持品, 1)"
          : collection[1] === "get" ? "get(回数, \"会話\")" : collection[1] === "has" ? "has(所持品, \"薬草\")" : `${collection[1]}(所持品)`}`;
    if (message?.includes("requires a boolean") || message?.includes("must produce a boolean"))
      return "Compare with == != < <= > >=, and join conditions with && or ||";
    return "Use + - * / % ( ), comparisons and && || ! with numbers, variables and quoted text";
  };
  const extensions = new Map<string, ExtensionCommand>();
  for (const extension of context.extensions ?? []) for (const command of extension.commands ?? []) extensions.set(command.id, command);
  // Text tags that move glyphs: the engine's and the extensions'.
  const textTags = textTagDeclarations(context.extensions ?? []);
  const operations: RuntimeIrOperation[] = [];
  const mappings: RuntimeSourceMap["mappings"][number][] = [];
  const resourceDependencies = new Set<string>();
  const resourceLocations = new Map<string, StoryNode["span"]>();
  const rememberResource = (source: string, node: StoryNode,
    span = node.span): void => {
    resourceDependencies.add(source);
    if (!resourceLocations.has(source)) resourceLocations.set(source, span);
  };
  // A stage dressing's fade (or how long a caption stays): a time of at most a minute.
  const dressingDuration = (node: StoryNode, duration: string | undefined): boolean => {
    if (duration === undefined) return true;
    if (validAudioDuration(duration) && (durationMilliseconds(duration) ?? Infinity) <= 60_000) return true;
    // Written by name, or in place: the hint mends it where it is.
    const written = argumentMap(node);
    const place = written.has("duration") ? undefined
      : [...written.entries()].find(([key, argument]) => key.startsWith("$") && stringValue(argument) === duration)?.[0];
    diagnostics.push(withHint(error("PXSTORY1440", `[${node.name}] duration must be a time of at most 60s, not ${duration}`,
      written.get(place ?? "duration")?.span ?? node.span), storyLineWith(node.name!, node.arguments,
        place === undefined ? {set: {duration: "1s"}} : {replace: {[place]: "1s"}})));
    return false;
  };
  const authoredSourceIds = new Set<string>();
  let pendingAuthoredSourceId: string | undefined;

  const resolveResource = (node: StoryNode, authored: string,
    category?: StoryAssetCategory): string | undefined => {
    const argumentSpan = [...node.arguments ?? [], ...node.options ?? []]
      .find((argument) => argument.value === authored)?.span;
    let aliased = context.resources?.[authored];
    const lookup = aliased !== undefined || category === undefined ||
      assetIdFromToken(authored) !== undefined
      ? undefined : context.storyAssets?.resolve(category, authored);
    if (lookup?.kind === "resolved") aliased = lookup.path;
    else if (lookup?.kind === "ambiguous") {
      diagnostics.push(error("PXSTORY1161",
        `Story ${category} name ${authored} matches several files; write more of the path`,
        argumentSpan ?? node.span, lookup.candidates.join(", ")));
      return undefined;
    } else if (lookup?.kind === "missing" && !authored.includes("/") &&
               !/\.[A-Za-z0-9]+$/u.test(authored)) {
      // A bare name is only meaningful through storyAssets roots; do not
      // silently reinterpret a typo as a file at the project root. While
      // writing (missingImages "placeholder") a picture that is not there yet
      // is a warning, and the Player draws a stand-in labelled with the name.
      if (context.missingImages === "placeholder" && (category === "bg" || category === "sprite")) {
        diagnostics.push({...error("PXSTORY1160",
          `No ${category} picture named ${authored} under ${lookup.roots.join(", ")}; a labelled stand-in shows while you play`,
          argumentSpan ?? node.span), severity: "warning", hint: lookup.nearest !== undefined
          ? `Did you mean ${lookup.nearest}? build and pack refuse a missing picture`
          : `Put the file in ${lookup.roots.join(" or ")} before you build or pack`});
        return `${missingImagePrefix}${authored}`;
      }
      diagnostics.push({...error("PXSTORY1160",
        `No ${category} asset named ${authored} under ${lookup.roots.join(", ")}`,
        argumentSpan ?? node.span), hint: lookup.nearest !== undefined
        ? `Did you mean ${lookup.nearest}?`
        : `Put the file in ${lookup.roots.join(" or ")}, or write its path from the project folder`});
      return undefined;
    }
    aliased ??= authored;
    const resolved = canonicalResourceReference(aliased, context.resourceAssets ?? []);
    if (resolved === undefined) {
      diagnostics.push(error(
        "PXSTORY1111",
        `Resource must be a safe project-relative path or a cataloged asset identity: ${authored}`,
        argumentSpan ?? node.span,
      ));
      return undefined;
    }
    rememberResource(resolved.source, node, argumentSpan);
    return resolved.reference;
  };

  const collectStructuredResource = (node: StoryNode, value: JsonValue): JsonValue | undefined => {
    if (typeof value === "string") return resolveResource(node, value);
    if (value === null || Array.isArray(value) || typeof value !== "object") return value;
    const identity = typeof value.id === "string" ? value.id
      : typeof value.uuid === "string" ? value.uuid : undefined;
    const fallbackPath = typeof value.path === "string" ? value.path : undefined;
    if (identity !== undefined) {
      const resolved = canonicalResourceReference(identity, context.resourceAssets ?? []);
      if (resolved !== undefined) {
        rememberResource(resolved.source, node);
        return value;
      }
      if (fallbackPath === undefined) {
        diagnostics.push(error("PXSTORY1111",
          `Resource identity is missing from the project asset catalog: ${identity}`,
          node.span));
        return undefined;
      }
    }
    if (fallbackPath !== undefined) {
      const resolved = canonicalResourceReference(fallbackPath, context.resourceAssets ?? []);
      if (resolved === undefined) {
        diagnostics.push(error("PXSTORY1111",
          `Resource path is not a safe project-relative path: ${fallbackPath}`,
          node.span));
        return undefined;
      }
      rememberResource(resolved.source, node);
    }
    return value;
  };

  // One authored line may emit several operations (an inline expression or
  // action before dialogue). Runtime IR needs a unique source id per
  // operation, so the extra ones derive theirs from the line's id.
  const claimSourceId = (node: StoryNode): string => {
    const sourceId = pendingAuthoredSourceId === undefined
      ? node.externalSourceId ?? node.id
      : `story-${stableId(`${context.documentId}:${pendingAuthoredSourceId}`)}`;
    pendingAuthoredSourceId = undefined;
    return sourceId;
  };
  const emit = (node: StoryNode, kind: string, args: Record<string, string>,
    text = node.text ?? node.raw.trim(), sourceId = claimSourceId(node)): void => {
    const operationId = `op-${stableId(`${context.documentId}:${sourceId}:${kind}`)}`;
    operations.push({operationId, sourceId, sourceLine: node.span.start.line, kind, text, arguments: args});
    mappings.push({operationId, sourceId, sourceUri: document.path, startLine: node.span.start.line,
      startColumn: node.span.start.column, endLine: node.span.end.line, endColumn: node.span.end.column,
      ...(node.macroFrames === undefined ? {} : {macroFrames: node.macroFrames})});
  };

  // `{…}` in shown text: a variable's name (`{gold}`), kept as `{name}`, or
  // a calculation in the [set]/[if] language (`{count(所持品)}`, `{gold * 2}`),
  // compiled and written `{=N}`, N indexing the operation's `interpolations`
  // (a JSON array of encoded expressions) that the Player evaluates. Anything
  // else is shown as written (`{笑}`), so it is written `{{…}` for the Player;
  // a warning says when it looks like a name or a calculation gone wrong.
  const interpolate = (node: StoryNode, text: string, expressions: unknown[]): string => {
    if (!text.includes("{")) return text;
    const line = node.raw.split("\n", 1)[0]!;
    const warn = (written: string, message: string, hint: string): void => {
      const at = line.indexOf(written);
      diagnostics.push(withHint({...error("PXSTORY1253", message,
        at < 0 ? node.span : spanInNode(node, at, written.length)), severity: "warning"}, hint));
    };
    let out = "";
    for (let index = 0; index < text.length;) {
      if (text.startsWith("{{", index)) { out += "{{"; index += 2; continue; }
      const close = text[index] === "{" ? text.indexOf("}", index + 1) : -1;
      if (close < 0) { out += text[index]!; index += 1; continue; }
      const written = text.slice(index, close + 1);
      const content = text.slice(index + 1, close);
      index = close + 1;
      const name = normalizeStoryName(content.trim());
      if (/^w=/u.test(content)) {
        diagnostics.push(withHint(error("PXSTORY1185", `${written} is not a pause in Story text`, node.span),
          `[w ${content.slice(2)}ms] pauses there; [w] waits for a click`));
        out += written;
        continue;
      }
      if (isStoryVariableName(name) && (game === undefined || variables.has(name))) {
        out += `{${name}}`;
        continue;
      }
      const parsed = content.trim() === "" ? {error: "empty"} : parseStoryValueExpression(content, knownVariables());
      if (parsed.error === undefined && parsed.encoded !== undefined && parsed.encoded !== JSON.stringify({kind: "literal", value: null})) {
        const encoded = JSON.parse(parsed.encoded) as {kind: string; name?: string};
        if (encoded.kind === "variable") out += `{${encoded.name!}}`;
        else {
          expressions.push(encoded);
          out += `{=${expressions.length - 1}}`;
        }
        continue;
      }
      // Shown as written: `{{` and `[[` keep the Player from reading it.
      out += `{{${content.replace(/\[/gu, "[[")}}`;
      if (game === undefined) continue;
      const subscript = /^\s*([^\s[\].]+)\s*\[\s*(\d+)\s*\]\s*$/u.exec(content);
      const member = /^\s*([^\s[\].]+)\s*\.\s*(count|length|size|len)\s*$/u.exec(content);
      const lengthCall = /^\s*(?:len|length|size)\s*\(\s*([^()]+?)\s*\)\s*$/u.exec(content);
      const elsewhere = isStoryVariableName(name) ? localElsewhere(name) : undefined;
      if (subscript !== null && variables.has(subscript[1]!))
        warn(written, `${written} is shown as written: a list's item is item(list, n)`, `{item(${subscript[1]}, ${subscript[2]})}`);
      else if ((member !== null && variables.has(member[1]!)) || (lengthCall !== null && variables.has(lengthCall[1]!)))
        warn(written, `${written} is shown as written: count() gives how many items a list or table holds`,
          `{count(${(member ?? lengthCall)![1]})}`);
      else if (elsewhere !== undefined)
        warn(written, `${written} is shown as written here`, elsewhere);
      else if (isStoryVariableName(name)) {
        const near = closestName(name, variables.keys(), 1);
        if (near !== undefined)
          warn(written, `${written} is shown as written: no variable ${name} is declared`,
            `Did you mean {${near}}? Write {{ to show a brace as text`);
      } else if (/[()+*\/%<>=!&|,-]/u.test(content) || variables.keys().some((known) => content.includes(known)))
        warn(written, `${written} is shown as written: ${parsed.error}`,
          /[A-Za-z0-9_\p{L}]-[A-Za-z0-9_\p{L}]/u.test(content)
            ? `Put spaces around - to subtract ({${content.replace(/\s*-\s*/gu, " - ")}}), or write {{ to show a brace as text`
            : `${formulaHint(parsed.error, content)}; write {{ to show a brace as text`);
    }
    return out;
  };

  // `[if x]...[else]...[/if]` inside a line: each condition is compiled and
  // written as `[if=N]`, N indexing the operation's `conditions` (a JSON
  // array of encoded expressions); the Player keeps the part that applies.
  // Undefined after reporting a mistake.
  const conditionalText = (node: StoryNode, text: string):
    {readonly text: string; readonly args: Record<string, string>} | undefined => {
    if (!/\[if\s/u.test(text)) return {text, args: {}};
    const expressions: unknown[] = [];
    const open: boolean[] = [];
    let valid = true;
    const report = (message: string, hint: string) => {
      diagnostics.push(withHint(error("PXSTORY1188", message, node.span), hint));
      valid = false;
    };
    const written = text.replace(/\[\[|\[if\s([^\]]*)\]|\[else\]|\[\/if\]/gu, (whole, source: string | undefined) => {
      if (whole === "[[") return whole;
      if (whole === "[else]") {
        if (open.length === 0 || open.at(-1)) report("[else] in a line needs an [if] before it", "[if x > 1]shown when true[else]shown when false[/if]");
        else open[open.length - 1] = true;
        return whole;
      }
      if (whole === "[/if]") {
        if (open.pop() === undefined) report("[/if] closes no [if] in this line", "[if x > 1]shown when true[/if]");
        return whole;
      }
      open.push(false);
      const parsed = parseStoryExpression(source!, knownVariables());
      if (parsed.error !== undefined || parsed.encoded === undefined) {
        report(`Invalid condition in the line: ${parsed.error ?? "unknown error"}`, formulaHint(parsed.error, source));
        return whole;
      }
      expressions.push(JSON.parse(parsed.encoded) as unknown);
      return `[if=${expressions.length - 1}]`;
    });
    if (open.length > 0) report("[if] in a line is missing its [/if]", "Close the text with [/if] on the same line");
    return valid ? {text: written, args: {conditions: JSON.stringify(expressions)}} : undefined;
  };

  // Dialogue markup stays in the operation text; the Player reads it. The
  // `{…}` parts are values, not markup, and are checked by interpolate.
  const checkTextMarkup = (node: StoryNode, text: string, choice = false): void => {
    const report = inspectTextMarkup(text.replace(/\{\{|\{[^{}]*\}/gu, (whole) => whole === "{{" ? "{{" : "{}"),
      {choice, textTags});
    for (const issue of report.issues) {
      // `Bob: [extend] hi`: a line that names a speaker starts a new message.
      const speaker = issue.code === "PXSTORY1186" && /\[extend\]/u.test(text) &&
        (node.kind === "dialogue" || /^[^\s[]+[:：]\s*\[extend\]/u.test(text));
      diagnostics.push({...error(issue.code, speaker
        ? "[extend] goes on in the message on screen, which keeps its speaker; a line that names a speaker starts a new message"
        : issue.message, node.span), severity: issue.severity,
        ...(speaker ? {hint: `Write the line without its speaker: ${text.slice(text.indexOf("[extend]"))}`}
          : textMarkupHints[issue.code] === undefined ? {} : {hint: textMarkupHints[issue.code]})});
    }
    for (const font of report.fonts) {
      const resolved = canonicalResourceReference(font, []);
      if (resolved === undefined || resolved.source !== font)
        diagnostics.push(error("PXSTORY1183",
          `[font=${font}] must name a font file by its project-relative path`, node.span));
      else rememberResource(resolved.source, node);
    }
  };

  // Shown text as the Player gets it: markup checked, inline [if] written
  // [if=N] with its `conditions`, and `{…}` values written with their
  // `interpolations`. `also` are further texts of the same operation (a
  // greyed-out option's reason) sharing its interpolations. Undefined after
  // reporting a mistake.
  const shownText = (node: StoryNode, text: string, choice = false, also: readonly string[] = []):
    {readonly text: string; readonly also: readonly string[]; readonly args: Record<string, string>} | undefined => {
    checkTextMarkup(node, text, choice);
    const conditional = conditionalText(node, text);
    if (conditional === undefined) return undefined;
    const expressions: unknown[] = [];
    const written = interpolate(node, conditional.text, expressions);
    const others = also.map((other) => interpolate(node, other, expressions));
    return {text: written, also: others, args: {...conditional.args,
      ...(expressions.length === 0 ? {} : {interpolations: JSON.stringify(expressions)})}};
  };

  // Layers an [image] in this document shows; [act image=...] warns on others.
  const imageNames = new Set<string>();
  for (const node of nodes) {
    if (node.kind !== "command" || node.name !== "image") continue;
    const shown = argumentMap(node);
    const name = stringValue(shown.get("name") ?? shown.get("$0"));
    if (name !== undefined) imageNames.add(name);
  }

  // Shared by [act] and inline `@alias[act=nod]` dialogue. The target is a
  // character alias, or an image layer name ($bg for the background).
  // Who a camera move or [depth] is about, as the Stage names it: bg the
  // background, particles the weather (particles-front / particles-back one
  // layer), a character by alias, or image=<name> an [image] layer.
  // undefined when nothing is named; null when a diagnostic was reported.
  const stageTarget = (node: StoryNode, raw: string | undefined, image: string | undefined): string | undefined | null => {
    if (image !== undefined) {
      if (raw !== undefined) {
        diagnostics.push(withHint(error("PXSTORY1446", `[${node.name}] takes who it is about or image=, not both`, node.span),
          `Keep one: [${node.name} ... image=${image}]`));
        return null;
      }
      if (!identifierPattern.test(image)) {
        diagnostics.push(withHint(error("PXSTORY1174", `${image} is not an [image] name`, node.span),
          "Write the name the [image] line gave the picture: image=sign"));
        return null;
      }
      return image;
    }
    if (raw === undefined) return undefined;
    const named = {bg: "$bg", particles: "$particles", "particles-front": "$particles.front",
      "particles-back": "$particles.back"} as Readonly<Record<string, string>>;
    if (Object.hasOwn(named, raw)) return named[raw]!;
    const character = characters.get(raw);
    if (character !== undefined) return character.id;
    if ((context.characters?.length ?? 0) > 0) {
      diagnostics.push(withHint(error("PXSTORY1113", `Unknown character alias: ${raw}`, node.span),
        `${characterHint(raw)}; for an [image] layer write image=${identifierPattern.test(raw) ? raw : "<name>"}`));
      return null;
    }
    return raw;
  };
  const depthValue = (text: string): number | undefined => {
    if (Object.hasOwn(storyDepthNames, text)) return storyDepthNames[text]!;
    if (!/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u.test(text)) return undefined;
    const value = Number(text);
    return value >= storyDepthRange.min && value <= storyDepthRange.max ? value : undefined;
  };
  const actionArguments = (node: StoryNode,
    target: {readonly character: string} | {readonly image: string}, preset: string | undefined,
    options: {readonly size?: string; readonly time?: string; readonly loop?: string;
      readonly ease?: string}): Record<string, string> | undefined => {
    const alias = "character" in target ? target.character : undefined;
    // `window` addresses the message window instead of a character.
    const messageWindow = alias === "window";
    const character = alias === undefined || messageWindow ? undefined : characters.get(alias);
    if (alias !== undefined && !messageWindow && (context.characters?.length ?? 0) > 0 &&
        character === undefined) {
      diagnostics.push(withHint(error("PXSTORY1113", `Unknown character alias: ${alias}`, node.span),
        characterHint(alias)));
      return undefined;
    }
    if (preset === undefined || !(storyActorActions as readonly string[]).includes(preset)) {
      diagnostics.push(error("PXSTORY1170",
        `act requires a preset: ${storyActorActions.join(", ")}`, node.span));
      return undefined;
    }
    if (options.size !== undefined && (!/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u.test(options.size) ||
        Math.abs(Number(options.size)) > 4096)) {
      diagnostics.push(error("PXSTORY1171", "act size must be a number of at most 4096", node.span));
      return undefined;
    }
    if (options.time !== undefined && (durationMilliseconds(options.time) ?? Infinity) > 600_000) {
      diagnostics.push(error("PXSTORY1172", "act duration must be a duration of at most 600s", node.span));
      return undefined;
    }
    if (options.loop !== undefined && (!/^(?:-1|[1-9]\d{0,2}|1000)$/u.test(options.loop))) {
      diagnostics.push(error("PXSTORY1173", "act loop must be 1-1000, or -1 to repeat until [act ... stop]", node.span));
      return undefined;
    }
    return {
      ...("image" in target ? {image: target.image}
        : {character: messageWindow ? "$window" : character?.id ?? target.character}),
      preset,
      ...(options.size === undefined ? {} : {size: options.size}),
      ...(options.time === undefined ? {} : {time: options.time}),
      ...(options.loop === undefined ? {} : {loop: options.loop}),
      ...(options.ease === undefined ? {} : {ease: options.ease}),
    };
  };

  // Explicit framing shared by [bg] and [image]: position of the top-left
  // corner at zoom 1, zoom and rotation about an anchor in image pixels, and
  // from-* start values for an eased move.
  const framingArguments = (node: StoryNode, named: (name: string) => string | undefined):
    Record<string, string> | undefined => {
    const framed: Record<string, string> = {};
    const numbers: readonly (readonly [string, string, boolean])[] = [
      ["x", "x", false], ["y", "y", false], ["zoom", "zoom", true], ["rotate", "rotate", false],
      ["from-x", "fromX", false], ["from-y", "fromY", false], ["from-zoom", "fromZoom", true],
    ];
    for (const [authored, key, positive] of numbers) {
      const value = named(authored);
      if (value === undefined) continue;
      if (!signedNumberPattern.test(value) || !Number.isFinite(Number(value)) ||
          (positive && Number(value) <= 0)) {
        diagnostics.push(error("PXSTORY1230", `${node.name} ${authored} must be a ${
          positive ? "positive " : ""}number`, node.span));
        return undefined;
      }
      framed[key] = value;
    }
    const anchor = named("anchor");
    if (anchor !== undefined) {
      const parts = anchor.split(",");
      if (parts.length !== 2 || parts.some((part) => !signedNumberPattern.test(part.trim()))) {
        diagnostics.push(error("PXSTORY1231", `${node.name} anchor must be x,y in image pixels`, node.span));
        return undefined;
      }
      framed.anchor = parts.map((part) => part.trim()).join(",");
    }
    const ease = named("ease");
    if (ease !== undefined) framed.ease = ease;
    return framed;
  };

  // [face alias key]: for every body (the set of `base` layers) of a layered
  // character, the expression that shows the face `key`. The key is a face
  // image's file name without extension (e0023), several joined with +, or
  // an expression whose face to use. The Player picks the entry matching the
  // body on stage, so the pose, position and outfit stay.
  const faceTables = new Map<string, readonly {readonly expression: CharacterDocument["expressions"][number];
    readonly base: string; readonly face: string}[]>();
  const layeredExpressions = (character: CharacterDocument) => {
    let table = faceTables.get(character.id);
    if (table !== undefined) return table;
    const stem = (path: string) => path.slice(path.lastIndexOf("/") + 1).replace(/\.[^.]*$/u, "");
    table = character.expressions.flatMap((expression) => {
      const source = canonicalResourceReference(`asset:${expression.assetId}`,
        context.resourceAssets ?? [])?.source;
      const portrait = source === undefined || !source.endsWith(".pxportrait") ? undefined
        : context.portraits?.layers(source);
      if (portrait === undefined) return [];
      const base = portrait.layers.filter((layer) => layer.role === "base").map((layer) => layer.path);
      const face = portrait.layers.filter((layer) => layer.role === "expression")
        .map((layer) => stem(layer.path)).sort();
      return base.length === 0 || face.length === 0 ? []
        : [{expression, base: base.join("\n"), face: face.join("+")}];
    });
    faceTables.set(character.id, table);
    return table;
  };

  // A [show] line with the word `written` as `meant`, the rest as written;
  // for an inline `@alias[...]` option, the [show] it means.
  const showLine = (node: StoryNode, alias: string, written: string, meant: string): string => {
    if (node.kind !== "command" || node.name !== "show") return `[show ${alias} ${meant}]`;
    let positional = 0;
    for (const argument of node.arguments ?? []) {
      if (argument.name !== undefined) continue;
      if (stringValue(argument) === written) return storyLineWith("show", node.arguments, {replace: {[`$${positional}`]: meant}});
      positional += 1;
    }
    return storyLineWith("show", node.arguments, {append: [meant]});
  };
  // Shared by [show] and inline `@alias[expression position]` dialogue.
  const showArguments = (node: StoryNode, alias: string,
    authored: {readonly expression?: string; readonly position?: string;
      readonly asset?: string; readonly scale?: string; readonly y?: string}): Record<string, string> | undefined => {
    const character = characters.get(alias);
    if ((context.characters?.length ?? 0) > 0 && character === undefined) {
      diagnostics.push(withHint(error("PXSTORY1113", `Unknown character alias: ${alias}`, node.span),
        characterHint(alias)));
      return undefined;
    }
    const expression = authored.expression === undefined ? undefined
      : character?.expressions.find((value) => value.id === authored.expression ||
        value.aliases.includes(authored.expression!) || value.name === authored.expression);
    let valid = true;
    if (authored.expression !== undefined && character !== undefined && expression === undefined) {
      // `centre`, `1` or `middle` read as an expression; say the position meant.
      const meant = storyPositionSuggestion(authored.expression);
      diagnostics.push(withHint(error(meant === undefined ? "PXSTORY1114" : "PXSTORY1128", meant === undefined
        ? `Unknown expression ${authored.expression} for ${alias}`
        : `Unknown character position: ${authored.expression}`, node.span),
        meant === undefined ? expressionHint(character, authored.expression) : showLine(node, alias, authored.expression, meant)));
      valid = false;
    }
    const position = characterPosition(authored.position);
    if (authored.position !== undefined && position === undefined) {
      const meant = storyPositionSuggestion(authored.position);
      diagnostics.push(withHint(error("PXSTORY1128", `Unknown character position: ${authored.position}`, node.span),
        meant !== undefined ? showLine(node, alias, authored.position, meant)
          : `${showLine(node, alias, authored.position, "left")}: positions are ${storyCharacterPositions.join(", ")}`));
      valid = false;
    }
    const sprite = authored.asset === undefined
      ? (expression === undefined ? undefined : `asset:${expression.assetId}`)
      : resolveResource(node, authored.asset, "sprite");
    if (!valid || (authored.asset !== undefined && sprite === undefined)) return undefined;
    if (authored.asset === undefined && expression !== undefined && context.resourceAssets !== undefined)
      resolveResource(node, `asset:${expression.assetId}`);
    // The character's own size replaces 1 and 0 for a fresh placement; the
    // Player ignores these for a character already on stage.
    const stage = character?.stage;
    return {
      character: character?.id ?? alias,
      ...(expression === undefined ? {} : {expression: expression.id}),
      ...(sprite === undefined ? {} : {sprite}),
      ...(position === undefined ? {} : {position}),
      ...(stage?.scale === undefined || authored.scale !== undefined ? {} : {defaultScale: String(stage.scale)}),
      ...(stage?.y === undefined || authored.y !== undefined ? {} : {defaultY: String(stage.y)}),
      ...(stage?.anchor === undefined ? {} : {anchor: String(stage.anchor)}),
    };
  };

  // A transition written on a command or [transition.default]: the Runtime
  // IR arguments (`transition` holds the style), or null after a diagnostic.
  // `styleWord`: where an unnamed style is written ([transition wipe 1s]):
  // its `$n`, or null when the line writes none; undefined for transition=.
  const transitionArguments = (node: StoryNode, named: (name: string) => string | undefined,
    style: string | undefined, allowAuto = false, styleWord?: string | null): Record<string, string> | null => {
    const span = (argument: string | undefined) =>
      (argument === undefined ? undefined : argumentMap(node).get(argument)?.span) ?? node.span;
    // The line with a style named and arguments set, the rest as written.
    const line = (edit: StoryTransitionEdit): string => {
      const before = storyTransitionArguments.filter((name) => name !== "color" || edit.style !== "fade");
      if (edit.style === undefined) return storyLineWith(node.name!, node.arguments, {set: edit.set ?? {}});
      if (styleWord === undefined)
        return storyLineWith(node.name!, node.arguments, argumentMap(node).has("transition")
          ? {set: {transition: edit.style, ...edit.set}}
          : {insert: [{name: "transition", value: edit.style, before}], set: edit.set ?? {}});
      return storyLineWith(node.name!, node.arguments, styleWord === null
        ? {append: [edit.style], set: edit.set ?? {}}
        : {replace: {[styleWord]: edit.style}, set: edit.set ?? {}});
    };
    if (style === "auto") {
      if (!allowAuto) {
        diagnostics.push(withHint(error("PXSTORY1145", "transition=auto is for [show] and [face] only", span("transition")),
          line({style: "dissolve"})));
        return null;
      }
      const extra = ["duration", ...storyTransitionArguments].find((name) => named(name) !== undefined);
      if (extra !== undefined) {
        diagnostics.push(withHint(error("PXSTORY1286", `transition=auto picks its own fade; ${extra}= goes with a named transition`,
          span(extra)), line({style: "dissolve"})));
        return null;
      }
      return {transition: "auto"};
    }
    const spec = readStoryTransition(style, named, line);
    if (isStoryTransitionProblem(spec)) {
      diagnostics.push(withHint(error(spec.code, spec.message, span(spec.argument)), spec.hint));
      return null;
    }
    const builtin = spec.rule !== undefined && (storyBuiltinRules as readonly string[]).includes(spec.rule);
    const rule = spec.rule === undefined || builtin ? undefined : resolveResource(node, spec.rule, "rule");
    if (spec.rule !== undefined && !builtin && rule === undefined) return null;
    const {style: irStyle, ...rest} = storyTransitionIr(spec, rule);
    // A dissolve nobody named is the command's own default: the IR says nothing.
    return {...(style === undefined ? {} : {transition: irStyle ?? spec.style}),
      ...(spec.duration === undefined ? {} : {duration: spec.duration}), ...rest};
  };
  // [transition.default ...]: what a [bg] without transition= uses, from
  // that line to the end of the Story file.
  let defaultTransition: {readonly style: string; readonly arguments: Readonly<Record<string, string>>} | undefined;
  const writesTransition = (named: (name: string) => string | undefined): boolean =>
    ["transition", "duration", ...storyTransitionArguments].some((name) => named(name) !== undefined);

  // Subroutines. A label is one when it has parameters, when this Story
  // [call]s it, or (for labels another scene calls) when its lines hold a
  // [local] or a [return value]. Its body runs from its label to its first
  // [return] outside an [if] or loop; labels before that are inside it, and
  // a subroutine label always starts a new one. Labels the project build
  // adds (scene entries, stubs of other scenes' labels) are never one.
  const synthetic = (node: StoryNode): boolean => node.id.startsWith("story-project-");
  const flowTargetOf = (node: StoryNode): string | undefined => {
    const flowArgs = argumentMap(node);
    const written = stringValue(flowArgs.get("target")) ?? stringValue(flowArgs.get("$0"));
    return written === undefined ? undefined : normalizeStoryName(written);
  };
  const called = new Set<string>();
  for (const node of nodes)
    if (node.kind === "command" && node.name === "call" && !argumentMap(node).has("scene")) {
      const target = flowTargetOf(node);
      if (target !== undefined) called.add(target);
    }
  // The subroutine each line belongs to (undefined: top level), each
  // label's position, and the [for] lines open around each line.
  const ownerOf: (string | undefined)[] = new Array<string | undefined>(nodes.length);
  const forsOf: number[][] = new Array<number[]>(nodes.length);
  const labelIndex = new StoryNameMap<number>();
  {
    let owner: string | undefined;
    let ended = false;
    let depth = 0;
    const fors: number[] = [];
    for (const [index, node] of nodes.entries()) {
      if (node.kind === "label" && node.name !== undefined) {
        if (!labelIndex.has(node.name)) labelIndex.set(node.name, index);
        const inside = owner !== undefined && !ended;
        let reason: Subroutine["reason"] | undefined;
        if (!synthetic(node)) {
          if (node.arguments?.some((argument) => argument.name !== undefined) === true) reason = "parameters";
          else if (called.has(node.name)) reason = "call";
          else if (!inside)
            for (const later of nodes.slice(index + 1)) {
              if (later.kind === "label") break;
              if (later.kind !== "command") continue;
              if (later.name === "local") { reason = "local"; break; }
              if (later.name === "return" && (later.arguments ?? []).length > 0) { reason = "return"; break; }
            }
        }
        if (reason !== undefined && !subroutines.has(node.name)) {
          subroutines.set(node.name, {label: node, reason, locals: new StoryNameMap<ScopedVariable>(),
            parameters: [], returnTypes: new Set()});
          owner = node.name;
          ended = false;
          depth = 0;
        } else if (!inside) owner = undefined;
      }
      ownerOf[index] = owner;
      if (node.kind === "command" && node.name === "for") fors.push(index);
      forsOf[index] = [...fors];
      if (node.kind === "command" && node.name === "endfor") fors.pop();
      // A [return] in an option's body runs only when the option is picked.
      if (owner !== undefined && !ended && node.kind === "command" && node.choiceBody === undefined) {
        if (node.name === "if" || node.name === "while" || node.name === "for") depth += 1;
        else if (node.name === "endif" || node.name === "endwhile" || node.name === "endfor") depth = Math.max(0, depth - 1);
        else if (node.name === "return" && depth === 0) ended = true;
      }
    }
  }
  // A subroutine's name as written (a project build renames labels).
  const labelShown = (name: string): string => {
    const label = subroutines.get(name)?.label ?? nodes[labelIndex.get(name) ?? -1];
    const written = label?.raw.trim().slice(1).trim().split(/[ \t]/u, 1)[0];
    return written !== undefined && written.length > 0 && !written.includes(":") ? written : name;
  };
  // Each subroutine's parameters (name=default; the type follows the
  // default) and [local]s. A name a game variable has is refused, and one
  // subroutine may not give one name two types; two subroutines may.
  const declareLocal = (owner: string, declaration: StoryVariableDeclaration, at: StoryNode,
    role: "parameter" | "local"): boolean => {
    const subroutine = subroutines.get(owner)!;
    if (globals.has(declaration.name)) {
      diagnostics.push(withHint(error("PXSTORY1321", `${declaration.name} is a game variable; a parameter or [local] needs another name`,
        at.span), `Rename it, for example ${declaration.name}_`));
      return false;
    }
    const existing = subroutine.locals.get(declaration.name);
    if (existing !== undefined) {
      if (existing.type !== declaration.type || existing.role !== role || role === "parameter")
        diagnostics.push(withHint(error("PXSTORY1322", `${declaration.name} is already ${existing.role === "parameter"
          ? "a parameter" : "a [local]"} of *${labelShown(owner)} (${existing.type})`, at.span),
          `Use another name, for example ${declaration.name}2, or give both the same type`));
      return existing.role === role && existing.type === declaration.type && role === "local";
    }
    subroutine.locals.set(declaration.name, {name: declaration.name, type: declaration.type, default: declaration.default,
      scope: "local" as unknown as "session", role, owner});
    return true;
  };
  for (const [index, node] of nodes.entries()) {
    if (node.kind === "label" && node.name !== undefined && node.arguments !== undefined) {
      const subroutine = subroutines.get(node.name);
      // `*Chapter One` is a label name with a space, not a parameter.
      if (node.arguments.every((argument) => argument.name === undefined)) {
        const words = [labelShown(node.name), ...node.arguments.map((argument) => argument.raw)];
        diagnostics.push(withHint(error("PXSTORY1010", `A label name has no spaces (${words.join(" ")})`, node.span),
          `*${words.join("_")}   (a subroutine's parameters are name=default: *${words[0]} ${words[1]}=0)`));
        continue;
      }
      if (subroutine === undefined || subroutine.label !== node) continue;
      for (const argument of node.arguments) {
        const declaration = argument.name === undefined ? undefined
          : storyVariableDeclaration({...node, kind: "command", name: "var", arguments: [argument]}, diagnostics,
            {range: false});
        if (declaration === undefined || declaration.type === "list" || declaration.type === "table") {
          if (argument.name === undefined || declaration !== undefined)
            diagnostics.push(withHint(error("PXSTORY1321", argument.name === undefined
              ? `Label parameter ${argument.raw} needs a default` : `Label parameter ${argument.raw} is a list or table`,
              argument.span), argument.name === undefined
              ? `A subroutine's parameters are name=default: *${labelShown(node.name)} ${argument.raw}=0`
              : "A parameter holds a value; pass lists and tables as game variables ([var])"));
          continue;
        }
        if (declareLocal(node.name, declaration, node, "parameter"))
          subroutine.parameters.push({name: declaration.name, value: String(declaration.default), type: declaration.type});
      }
    } else if (node.kind === "command" && node.name === "local") {
      const owner = ownerOf[index];
      const declaration = storyVariableDeclaration(node, diagnostics);
      if (declaration === undefined) continue;
      if (owner === undefined) {
        diagnostics.push(withHint(error("PXSTORY1326", `[local] belongs in a subroutine; outside one, ${declaration.name} is a game variable`,
          node.span), `[var ${declaration.name}=${JSON.stringify(declaration.default)}]`));
        continue;
      }
      if (declaration.type === "list" || declaration.type === "table") continue;
      declareLocal(owner, declaration, node, "local");
    }
  }
  // What each subroutine's [return value] lines give, for its [call ... -> x].
  for (const [index, node] of nodes.entries()) {
    const owner = ownerOf[index];
    if (owner === undefined || node.kind !== "command" || node.name !== "return" || (node.arguments ?? []).length === 0)
      continue;
    const subroutine = subroutines.get(owner)!;
    const value = parseStoryValueExpression((node.arguments ?? []).map((argument) => argument.raw).join(" "),
      game === undefined ? undefined : [...globals.values(), ...subroutine.locals.values()]);
    subroutine.returnTypes.add(value.error === undefined ? value.valueType ?? "unknown" : "unknown");
  }
  // Where a parameter or [local] of another subroutine is named: why it is unknown here.
  const localElsewhere = (name: string): string | undefined => {
    const wanted = normalizeStoryName(name);
    for (const [owner, subroutine] of subroutines) {
      if (owner === currentOwner) continue;
      const local = subroutine.locals.get(wanted);
      if (local !== undefined) return `${wanted} is ${local.role === "parameter" ? "a parameter" : "a [local]"} of *${
        labelShown(owner)} and exists only inside it: pass it in as an argument ([call ${labelShown(owner)} ${
        wanted}=...]) or bring it out with [return ${wanted}] and [call ... -> variable]`;
    }
    return undefined;
  };
  // [jump], an option's target and a timed default may not enter a
  // subroutine (its parameters would not exist: [call] it), leave one (the
  // call stays open: [return]), or enter a [for] loop (its place in the list
  // would not be set). Reports why and returns false.
  const flowAllowed = (index: number, target: string, span: SourceSpan, what: string): boolean => {
    const at = labelIndex.get(target);
    if (at === undefined) return true;
    const from = ownerOf[index];
    const to = ownerOf[at];
    if (to !== undefined && to !== from) {
      const entry = to === target;
      diagnostics.push(withHint(error("PXSTORY1324", entry
        ? `${what} goes to *${labelShown(target)}, a subroutine; it runs only through [call]`
        : `${what} goes into *${labelShown(to)}, a subroutine, at *${labelShown(target)}; it runs only through [call]`, span),
        `[call ${labelShown(to)}${subroutines.get(to)!.parameters.length === 0 ? ""
          : ` ${subroutines.get(to)!.parameters.map((parameter) => `${parameter.name}=...`).join(" ")}`}]`));
      return false;
    }
    if (from !== undefined && to !== from) {
      diagnostics.push(withHint(error("PXSTORY1324",
        `${what} leaves the subroutine *${labelShown(from)}, whose call would stay open`, span),
        `Leave a subroutine with [return]; the story goes on after its [call]. Write the jump there`));
      return false;
    }
    const inside = forsOf[at] ?? [];
    const around = forsOf[index] ?? [];
    if (inside.some((loop, depth) => around[depth] !== loop)) {
      diagnostics.push(withHint(error("PXSTORY1324",
        `${what} goes into a [for] loop at *${labelShown(target)}; the loop would not know its place in the list`, span),
        "Go to a label before the [for] line, or use [break] and [continue] inside the loop"));
      return false;
    }
    return true;
  };

  // Open [if] chains: how many [elseif] each nested, and whether [else] came.
  const conditions: {elseifs: number; sawElse: boolean}[] = [];
  // A choice is one [choice] … [endchoice] block, or [choice] lines in a
  // row outside blocks; a timeout and its default belong to its first
  // option. A block ends at its [endchoice]: the next block, even right
  // after it, is the next menu.
  const choiceGroups = new Map<StoryNode, StoryNode[]>();
  {
    let group: StoryNode[] = [];
    for (const node of nodes) {
      if (node.kind === "comment" ||
          (node.kind === "command" && node.name === "id")) continue;
      if (node.kind === "command" && node.name === "choice") {
        if (group.length > 0 && group[0]!.choiceBlock !== node.choiceBlock) group = [];
        group.push(node);
        choiceGroups.set(node, group);
      } else group = [];
    }
  }
  const optionTarget = (option: StoryNode): string | undefined => {
    const optionArgs = argumentMap(option);
    const written = stringValue(optionArgs.get("goto")) ?? stringValue(optionArgs.get("$0"));
    return written === undefined ? undefined : normalizeStoryName(written);
  };
  // Open [while] loops, innermost last: their labels, where they start in
  // `nodes`, what their condition reads and how many [if]s were open.
  const loops: {readonly node: StoryNode; readonly top: string; readonly end: string; readonly at: number;
    readonly reads: readonly string[] | undefined; readonly ifDepth: number;
    readonly kind: "while" | "for";
    /** A [for] loop's variable, in scope until its [endfor]. */
    variable?: string}[] = [];
  const loopLabel = (sourceId: string, part: string): string => `pxloop.${stableId(sourceId)}.${part}`;
  // A choice whose every option may be greyed out: when all are, nothing can
  // be chosen and the story goes on after it (warned once per choice).
  const warnedChoices = new Set<StoryNode[]>();
  // Whether the story can run on from the line before `index` into it: not
  // after [jump], [return], [end] or a choice whose every option goes
  // somewhere; the start of the Story runs into its first line.
  const reachedFromAbove = (index: number): boolean => {
    for (let before = index - 1; before >= 0; before -= 1) {
      const previous = nodes[before]!;
      // [var] declares when the Story is built and runs nothing: it is read past.
      if (previous.kind === "comment" || previous.kind === "speaker" ||
          (previous.kind === "command" && (previous.name === "id" || previous.name === "var"))) continue;
      // After a choice with bodies: on, unless every option goes somewhere.
      const marker = choiceLayout.markers.get(previous);
      if (marker?.kind === "end")
        return !marker.options.every((option) => optionTarget(option) !== undefined && !argumentMap(option).has("if"));
      if (previous.kind !== "command") return true;
      if (previous.name === "jump" || previous.name === "return" || previous.name === "end") return false;
      if (previous.name === "choice") {
        const group = choiceGroups.get(previous) ?? [previous];
        return !group.every((option) => optionTarget(option) !== undefined && !argumentMap(option).has("if"));
      }
      return true;
    }
    return true;
  };
  // Where an option with a body goes on after it: its label, when valid.
  const bodyTargets = new Map<StoryNode, string>();
  // The source identity an option compiles with: an [id] line before it
  // (from the sidecar or written), else its own. Generated names come from it.
  const optionSourceIds = new Map<StoryNode, string>();
  for (const [index, node] of nodes.entries()) {
    if (node.kind !== "command" || node.name !== "choice") continue;
    const before = nodes[index - 1];
    const pinned = before?.kind === "command" && before.name === "id"
      ? stringValue(argumentMap(before).get("value") ?? argumentMap(before).get("$0")) : undefined;
    optionSourceIds.set(node, pinned !== undefined && identifierPattern.test(pinned)
      ? `story-${stableId(`${context.documentId}:${pinned}`)}` : node.externalSourceId ?? node.id);
  }
  const sourceOf = (option: StoryNode): string => optionSourceIds.get(option) ?? option.externalSourceId ?? option.id;
  // The target an option is compiled with: its body, else its label.
  const effectiveTarget = (option: StoryNode): string | undefined =>
    choiceLayout.bodied.has(option) ? choiceBodyLabel(sourceOf(option)) : optionTarget(option);
  for (const [nodeIndex, node] of nodes.entries()) {
    if (node.kind === "comment" || node.kind === "speaker") continue;
    currentOwner = ownerOf[nodeIndex];
    // The hidden labels and jumps of option bodies, named after the options' identities.
    const marker = choiceLayout.markers.get(node);
    if (marker !== undefined) {
      const text = node.raw.trim();
      if (marker.kind === "skip")
        emit(node, "jump", {target: choiceEndLabel(sourceOf(marker.first))}, text,
          choiceBodySourceId(sourceOf(marker.first), "skip"));
      else if (marker.kind === "body")
        emit(node, "label", {target: choiceBodyLabel(sourceOf(marker.option))}, text,
          choiceBodySourceId(sourceOf(marker.option), "body"));
      else if (marker.kind === "bodyEnd")
        emit(node, "jump", {target: bodyTargets.get(marker.option) ?? choiceEndLabel(sourceOf(marker.option))}, text,
          choiceBodySourceId(sourceOf(marker.option), "body-end"));
      else for (const option of marker.labels)
        emit(node, "label", {target: choiceEndLabel(sourceOf(option))}, text, choiceBodySourceId(sourceOf(option), "end"));
      continue;
    }
    if (node.kind === "label") {
      const subroutine = node.name === undefined ? undefined : subroutines.get(node.name);
      const parameters = subroutine?.label === node ? subroutine.parameters : undefined;
      // A subroutine runs only through [call]: the story may not run into it.
      if (subroutine?.label === node && reachedFromAbove(nodeIndex)) {
        const local = subroutine.reason === "local"
          ? nodes.slice(nodeIndex + 1).find((later) => later.kind === "command" && later.name === "local") : undefined;
        diagnostics.push(withHint(error(local === undefined ? "PXSTORY1324" : "PXSTORY1326", local === undefined
          ? `The story runs into *${labelShown(node.name!)}, a subroutine, from the line above; it runs only through [call]`
          : `[local] belongs in a subroutine, but the story runs into *${labelShown(node.name!)} from the line above`,
          local?.span ?? node.span), local === undefined
          ? `Put [end] (or [jump] somewhere) on the line before *${labelShown(node.name!)}, and [call ${labelShown(node.name!)}] it`
          : `Use [var ...] for a game variable, or put [end] before *${labelShown(node.name!)} and [call] it`));
      }
      if (node.name !== undefined) emit(node, "label", {target: node.name,
        ...(parameters === undefined || parameters.length === 0 ? {}
          : {params: JSON.stringify(parameters.map(({name, value, type}) => ({name, value, type})))})});
      continue;
    }
    if (node.kind === "dialogue") {
      const character = node.name === undefined ||
        (node.literalSpeaker && !node.displaySpeaker) ? undefined : characters.get(node.name);
      const literal = node.literalSpeaker === true && character === undefined;
      if (!node.literalSpeaker && (context.characters?.length ?? 0) > 0 &&
          character === undefined)
        diagnostics.push(withHint(error("PXSTORY1102", `Unknown character alias: ${node.name ?? ""}`, node.span),
          characterHint(node.name ?? "")));
      const localizedName = context.locale === undefined ? undefined :
        character?.displayNames?.[context.locale];
      // `@alias[smile left voice=line042] text`: positional options are an
      // expression or a stage position; `voice` plays with this line only.
      let expression: string | undefined;
      let position: string | undefined;
      let voice: string | undefined;
      let act: string | undefined;
      let face: string | undefined;
      let direction: string | undefined;
      let optionsValid = true;
      for (const option of node.options ?? []) {
        const value = stringValue(option);
        const slot = option.name ?? (characterPosition(value) === undefined ? "expression" : "position");
        if (slot === "direction") {
          // `@name[direction=off]`: this line leaves automatic direction as it is.
          // (Twice is the parser's PXSTORY1016.)
          if (value !== "off") {
            diagnostics.push(withHint(error("PXSTORY1433",
              `A line's direction= is off (the line leaves the focus where it is), not ${value ?? ""}`, option.span),
              "@name[direction=off] text, or [direction off] before the lines"));
            optionsValid = false;
          } else direction = value;
          continue;
        }
        if (value === undefined || !["expression", "position", "voice", "act", "face"].includes(slot)) {
          diagnostics.push(error("PXSTORY1017", `Unknown speaker option: ${option.name ?? option.raw}`, option.span));
          optionsValid = false;
        } else if ((slot === "expression" && expression !== undefined) ||
                   (slot === "position" && position !== undefined) ||
                   (slot === "voice" && voice !== undefined) ||
                   (slot === "act" && act !== undefined) ||
                   (slot === "face" && face !== undefined)) {
          diagnostics.push(error("PXSTORY1016", `Duplicate speaker option: ${slot}`, option.span));
          optionsValid = false;
        } else if (slot === "expression") expression = value;
        else if (slot === "position") position = value;
        else if (slot === "act") act = value;
        else if (slot === "face") face = value;
        else voice = value;
      }
      if (!optionsValid) continue;
      const sourceId = claimSourceId(node);
      if (expression !== undefined || position !== undefined || act !== undefined ||
          face !== undefined) {
        if (literal || node.name === undefined) {
          diagnostics.push(error("PXSTORY1162",
            "Speaker expression, position, act, and face options require a character alias", node.span));
          continue;
        }
      }
      if (expression !== undefined || position !== undefined) {
        if (node.name === undefined) continue;
        const shown = showArguments(node, node.name, {
          ...(expression === undefined ? {} : {expression}),
          ...(position === undefined ? {} : {position}),
        });
        if (shown === undefined) continue;
        emit(node, "showCharacter", shown, node.raw.trim(), `${sourceId}/showCharacter`);
      }
      if (act !== undefined && node.name !== undefined) {
        const action = actionArguments(node, {character: node.name}, act, {});
        if (action === undefined) continue;
        emit(node, "actorAction", action, node.raw.trim(), `${sourceId}/actorAction`);
      }
      const resolvedVoice = voice === undefined ? undefined : resolveResource(node, voice, "voice");
      if (voice !== undefined && resolvedVoice === undefined) continue;
      // `face=` shows another expression's face for this line only; `none`
      // hides the face. Without it the face follows the Stage expression.
      let faceArgument: string | undefined;
      if (face !== undefined) {
        const faceExpression = face === "none" ? undefined
          : character?.expressions.find((value) => value.id === face || value.aliases.includes(face) ||
            value.name === face);
        if (face !== "none" && character !== undefined && faceExpression === undefined) {
          diagnostics.push(withHint(error("PXSTORY1114", `Unknown expression ${face} for ${node.name ?? ""}`, node.span),
            expressionHint(character, face)));
          continue;
        }
        if (faceExpression !== undefined && faceExpression.faceAssetId === undefined &&
            character !== undefined)
          diagnostics.push({...error("PXSTORY1163",
            `Expression ${face} of ${node.name ?? ""} has no faceAssetId; no face is shown`, node.span),
            severity: "warning"});
        if (faceExpression?.faceAssetId !== undefined && context.resourceAssets !== undefined)
          resolveResource(node, `asset:${faceExpression.faceAssetId}`);
        faceArgument = face === "none" ? "none" : faceExpression?.id ?? face;
      }
      const spoken = continuedText(node.text ?? "");
      // `@bob [extend] hi` names its speaker; a speaker block's later lines may go on.
      const namedExtend = spoken.extend && node.raw.trim().startsWith("@");
      if (namedExtend) diagnostics.push(withHint(error("PXSTORY1186",
        "[extend] goes on in the message on screen, which keeps its speaker; a line that names a speaker starts a new message",
        node.span), `Write the line without its speaker: ${node.text ?? ""}`));
      const spokenShown = shownText(node, spoken.text);
      if (spokenShown === undefined || namedExtend) continue;
      emit(node, "dialogue", {speaker: localizedName ?? character?.displayName ?? node.name ?? "", character: literal ? "" : character?.id ?? node.name ?? "", text: spokenShown.text,
        ...spokenShown.args, ...(spoken.extend ? {extend: "true"} : {}),
        ...(resolvedVoice === undefined ? {} : {voice: resolvedVoice}),
        ...(faceArgument === undefined ? {} : {face: faceArgument}),
        ...(direction === undefined ? {} : {direction})}, node.text ?? "", sourceId);
      continue;
    }
    if (node.kind === "narration") {
      const told = continuedText(node.text ?? "");
      const toldShown = shownText(node, told.text);
      if (toldShown === undefined) continue;
      emit(node, "narration", {text: toldShown.text, ...toldShown.args,
        ...(told.extend ? {extend: "true"} : {})}, node.text ?? "");
      continue;
    }
    if (node.kind !== "command" || node.name === undefined) continue;
    const args = argumentMap(node);
    // With effect=, [transition] takes the effect's uniforms by name, even
    // one called like a transition argument (softness, color...).
    const allowed = !Object.hasOwn(builtinNamedArguments, node.name) ? undefined
      : node.name === "transition" && args.has("effect")
        ? builtinNamedArguments[node.name]!.filter((name) => name === "rule" ||
          !(storyTransitionArguments as readonly string[]).includes(name))
        : builtinNamedArguments[node.name];
    // A project effect takes its uniforms by name: [effect dream amount=0.8],
    // [transition 1s effect=ink-wipe softness=0.2]. The build checks the names
    // against the effect's descriptor.
    const effectParameters = new Map<string, StoryArgument>();
    const takesEffectParameters = node.name === "effect" ||
      (node.name === "transition" && args.has("effect"));
    // [call] takes its subroutine's parameters by name.
    if (allowed !== undefined && node.name !== "call") {
      let unknown = false;
      for (const [name, argument] of args) {
        if (name.startsWith("$") || allowed.includes(name)) continue;
        if (takesEffectParameters && identifierPattern.test(name)) {
          effectParameters.set(name, argument);
          continue;
        }
        const rewritten = writtenElsewhere(node, name, args);
        const suggestion = closestName(name, allowed, 2);
        diagnostics.push(withHint(error("PXSTORY1017",
          `Unknown ${node.name} argument: ${name}`, argument.span), rewritten !== undefined ? rewritten
          : suggestion !== undefined ? `Did you mean ${suggestion}=?`
          : allowed.length === 0 ? `[${node.name}] takes no named arguments`
          : `[${node.name}] takes ${allowed.map((value) => `${value}=`).join(", ")}`));
        unknown = true;
      }
      if (unknown) continue;
    }
    // [call] takes its subroutine's parameters by name, but not goto= (its label is target=).
    if (node.name === "call" && args.has("goto")) {
      diagnostics.push(withHint(error("PXSTORY1017", "Unknown call argument: goto", args.get("goto")!.span),
        writtenElsewhere(node, "goto", args)!));
      continue;
    }
    const positional = (index: number): string | undefined => stringValue(args.get(`$${index}`));
    const named = (name: string): string | undefined => stringValue(args.get(name));
    // The project effect uniforms as the JSON `params` argument, or null
    // after reporting a value that is not one to four numbers or a colour.
    const effectParams = (): {params?: string} | null => {
      if (effectParameters.size === 0) return {};
      const values: Record<string, number[]> = {};
      for (const [name, argument] of effectParameters) {
        const parsed = storyEffectParameterValue(stringValue(argument) ?? "");
        if (parsed === undefined) {
          diagnostics.push(error("PXSTORY1280",
            `effect parameter ${name} must be one to four numbers (0.5 or 0.5,0.5) or a colour (#RRGGBB)`,
            argument.span));
          return null;
        }
        values[name] = parsed;
      }
      return {params: JSON.stringify(values)};
    };
    // Labels are read in NFC, so a target spelled with combining marks finds its label.
    const authoredTarget = named(node.name === "choice" ? "goto" : "target") ?? positional(0);
    const target = authoredTarget === undefined ? undefined : normalizeStoryName(authoredTarget);
    switch (node.name) {
      case "id": {
        const identity = named("value") ?? positional(0);
        if (identity === undefined || !identifierPattern.test(identity)) {
          diagnostics.push(error("PXSTORY1210", "id requires a stable identifier", node.span));
        } else if (pendingAuthoredSourceId !== undefined) {
          diagnostics.push(error("PXSTORY1211", "id must be followed by one observable Story operation", node.span));
        } else if (authoredSourceIds.has(identity)) {
          diagnostics.push(error("PXSTORY1212", `Duplicate authored Story id: ${identity}`, node.span));
        } else {
          authoredSourceIds.add(identity);
          pendingAuthoredSourceId = identity;
        }
        break;
      }
      case "choice.wait": break;
      // Declarations were read before compiling; they emit nothing.
      case "var": break;
      case "say":
      case "narrate": {
        const authoredText = args.get("text")?.value;
        const authoredSpeaker = args.get("speaker")?.value;
        const authoredCharacter = args.get("character")?.value;
        if (typeof authoredText !== "string" || authoredText.length === 0 ||
            (node.name === "say" &&
             (typeof authoredSpeaker !== "string" || authoredSpeaker.trim().length === 0)) ||
            (authoredCharacter !== undefined && typeof authoredCharacter !== "string")) {
          diagnostics.push(error("PXSTORY1149",
            `${node.name} requires nonempty string text${node.name === "say" ? " and speaker" : ""}`,
            node.span));
          break;
        }
        if (node.name === "say") {
          const character = typeof authoredCharacter === "string" && authoredCharacter.length > 0
            ? characters.get(authoredCharacter) : undefined;
          if (authoredCharacter !== undefined && authoredCharacter !== "" &&
              (context.characters?.length ?? 0) > 0 && character === undefined) {
            diagnostics.push(withHint(error("PXSTORY1102", `Unknown character alias: ${authoredCharacter}`, node.span),
              characterHint(authoredCharacter)));
            break;
          }
          const said = continuedText(authoredText);
          const saidShown = shownText(node, said.text);
          if (saidShown === undefined) break;
          emit(node, "dialogue", {speaker: authoredSpeaker as string,
            character: character?.id ?? (authoredCharacter as string | undefined) ?? "",
            text: saidShown.text, ...saidShown.args, ...(said.extend ? {extend: "true"} : {})}, authoredText);
        } else {
          const told = continuedText(authoredText);
          const toldShown = shownText(node, told.text);
          if (toldShown === undefined) break;
          emit(node, "narration", {text: toldShown.text, ...toldShown.args,
            ...(told.extend ? {extend: "true"} : {})}, authoredText);
        }
        break;
      }
      case "chapter": {
        // `[chapter 第一章 天台]` takes every word as the title.
        const words: string[] = [];
        for (let index = 0; positional(index) !== undefined; index += 1) words.push(positional(index)!);
        const title = named("title") ?? (words.length > 0 ? words.join(" ") : undefined);
        if (!title) diagnostics.push(error("PXSTORY1144", "chapter requires a title", node.span));
        else emit(node, "scene", {title});
        break;
      }
      case "bg": {
        const assetName = named("asset") ?? positional(0);
        if (assetName === undefined) diagnostics.push(error("PXSTORY1110", "bg requires a resource", node.span));
        else {
          const resolved = resolveResource(node, assetName, "bg");
          const framing = framingArguments(node, named);
          // transition= and its arguments, else the Story's [transition.default]
          // with what this line writes over it.
          const fallback = named("transition") === undefined ? defaultTransition : undefined;
          const transition = fallback !== undefined
            ? transitionArguments(node, (name) => named(name) ?? fallback.arguments[name], fallback.style)
            : writesTransition(named) ? transitionArguments(node, named, named("transition")) : {};
          if (framing !== undefined && resolved !== undefined && transition !== null) emit(node, "background", {
            asset: resolved,
            ...transition,
            ...framing,
          });
        }
        break;
      }
      case "image": {
        // [image cg1 ev_uni_c12_01 x=-300 y=-616 zoom=0.35 anchor=960,947]
        const name = named("name") ?? positional(0);
        const assetName = named("asset") ?? positional(1);
        const duration = named("duration");
        const alpha = named("alpha");
        const fromAlpha = named("from-alpha");
        const z = named("z");
        const framing = framingArguments(node, named);
        const unit = (value: string | undefined) => value === undefined ||
          (positiveNumberPattern.test(value) && Number(value) <= 1);
        if (name === undefined || assetName === undefined)
          diagnostics.push(error("PXSTORY1232", "image requires a name and a resource", node.span));
        else if (!identifierPattern.test(name))
          diagnostics.push(error("PXSTORY1233", "image name must be a stable identifier", node.span));
        else if (!unit(alpha) || !unit(fromAlpha))
          diagnostics.push(error("PXSTORY1234", "image alpha must be between 0 and 1", node.span));
        else if (z !== undefined && !/^-?\d{1,4}$/u.test(z))
          diagnostics.push(error("PXSTORY1235", "image z must be an integer", node.span));
        else if (duration !== undefined && !validAudioDuration(duration))
          diagnostics.push(error("PXSTORY1236", "image duration must be a non-negative number of ms or s", node.span));
        else if (framing !== undefined) {
          const resolved = resolveResource(node, assetName, "bg");
          const byte = (value: string) => String(Math.round(Number(value) * 255));
          if (resolved !== undefined) emit(node, "image", {
            name, asset: resolved, ...framing,
            ...(alpha === undefined ? {} : {alpha: byte(alpha)}),
            ...(fromAlpha === undefined ? {} : {fromAlpha: byte(fromAlpha)}),
            ...(z === undefined ? {} : {z}),
            ...(duration === undefined ? {} : {duration}),
          });
        }
        break;
      }
      case "image.hide": {
        const name = named("name") ?? positional(0);
        const duration = named("duration") ?? positional(1);
        if (name === undefined || (name !== "all" && !identifierPattern.test(name)))
          diagnostics.push(error("PXSTORY1237", "image.hide requires an image name or all", node.span));
        else if (duration !== undefined && !validAudioDuration(duration))
          diagnostics.push(error("PXSTORY1236", "image duration must be a non-negative number of ms or s", node.span));
        else emit(node, "hideImage", {name: name === "all" ? "*" : name,
          ...(duration === undefined ? {} : {duration})});
        break;
      }
      case "transition": {
        // Everything the script changed since the last displayed frame is
        // revealed together: [bg ... transition=none] [show ...] [transition 500ms]
        // [transition wipe-left 1s softness=0.2]: the style and the time are
        // the unnamed words, in either order.
        let style = named("style");
        let duration = named("duration");
        let extra = false;
        let styleWord: string | null = null;
        for (let index = 0; args.has(`$${index}`); index += 1) {
          const value = positional(index)!;
          if (duration === undefined && storyDurationMs(value) !== undefined) duration = value;
          else if (style === undefined && storyDurationMs(value) === undefined) {
            style = value;
            styleWord = `$${index}`;
          } else extra = true;
        }
        const wait = named("wait");
        // effect= reveals through a project transition shader instead.
        const effect = named("effect");
        const params = effectParams();
        const timed = (name: string) => name === "duration" ? duration ?? "500ms" : named(name);
        if (extra) {
          diagnostics.push(withHint(error("PXSTORY1016", "[transition] takes one style and one time", node.span),
            `[transition ${style ?? "dissolve"} ${duration ?? "500ms"}]`));
          break;
        }
        if (wait !== undefined && wait !== "true" && wait !== "false") {
          diagnostics.push(withHint(error("PXSTORY1239", "transition wait must be true or false", args.get("wait")!.span),
            `[transition ${style ?? "dissolve"} ${duration ?? "500ms"} wait=false]`));
          break;
        }
        if (effect !== undefined) {
          if (!identifierPattern.test(effect))
            diagnostics.push(error("PXSTORY1281", "transition effect must be a project effect id", node.span));
          else if (style !== undefined || named("rule") !== undefined)
            diagnostics.push(withHint(error("PXSTORY1282", `transition takes a style or effect=, not both (${
              style ?? "rule="})`, node.span), `[transition ${duration ?? "1s"} effect=${effect}]`));
          else if (duration !== undefined && storyDurationMs(duration) === undefined)
            diagnostics.push(withHint(error("PXSTORY1238", "transition duration must be a time such as 500ms or 1.5s", node.span),
              `[transition 1s effect=${effect}]`));
          else if (params !== null) emit(node, "transition", {
            duration: duration ?? "500ms", effect, ...(wait === undefined ? {} : {wait}), ...params,
          });
          break;
        }
        const transition = transitionArguments(node, timed, style, false,
          named("style") !== undefined ? undefined : styleWord);
        if (transition === null) break;
        const {transition: chosen, ...rest} = transition;
        emit(node, "transition", {
          style: chosen ?? "dissolve", ...rest, duration: duration ?? "500ms", ...(wait === undefined ? {} : {wait}),
        });
        break;
      }
      case "transition.default": {
        // [transition.default fade 1s]: the transition a later [bg] in this
        // Story uses when it names none. Nothing runs here.
        let style = named("style");
        let styleWord: string | null = null;
        const authored: Record<string, string> = {};
        for (let index = 0; args.has(`$${index}`); index += 1) {
          const value = positional(index)!;
          if (authored.duration === undefined && named("duration") === undefined &&
              storyDurationMs(value) !== undefined) authored.duration = value;
          else if (style === undefined) {
            style = value;
            styleWord = `$${index}`;
          }
        }
        for (const name of ["duration", ...storyTransitionArguments])
          if (named(name) !== undefined) authored[name] = named(name)!;
        if (style === undefined) {
          diagnostics.push(withHint(error("PXSTORY1285", "[transition.default] needs a transition", node.span),
            "[transition.default dissolve 500ms]"));
          break;
        }
        if (transitionArguments(node, (name) => authored[name], style, false,
          named("style") !== undefined ? undefined : styleWord) === null) break;
        defaultTransition = {style, arguments: authored};
        break;
      }
      case "show": {
        // [show kei smile left]: after the alias, each positional token is a
        // stage position keyword or the expression, in any order.
        const alias = positional(0);
        const authoredAsset = named("asset");
        let expressionAlias: string | undefined;
        let authoredPosition: string | undefined;
        let extrasValid = true;
        const shown = alias === undefined ? undefined : characters.get(alias);
        const isExpression = (word: string): boolean => shown?.expressions.some((value) =>
          value.id === word || value.name === word || value.aliases.includes(word)) ?? false;
        for (let index = 1; args.has(`$${index}`); index += 1) {
          const value = positional(index);
          const isPosition = characterPosition(value) !== undefined;
          // [show kei happy centre]: a spelling of a position (centre, middle)
          // that is not one of the character's expressions.
          const meant = value === undefined || isPosition || isExpression(value) ? undefined
            : storyPositionSuggestion(value);
          if (meant !== undefined && authoredPosition === undefined) {
            diagnostics.push(withHint(error("PXSTORY1128", `Unknown character position: ${value}`,
              args.get(`$${index}`)!.span), storyLineWith("show", node.arguments, {replace: {[`$${index}`]: meant}})));
            extrasValid = false;
          } else if (value !== undefined && isPosition && authoredPosition === undefined) authoredPosition = value;
          else if (value !== undefined && !isPosition && expressionAlias === undefined) expressionAlias = value;
          else {
            diagnostics.push(error("PXSTORY1016", `Duplicate show ${isPosition ? "position" : "expression"}: ${value ?? ""}`,
              args.get(`$${index}`)!.span));
            extrasValid = false;
          }
        }
        const z = named("z");
        const flip = named("flip");
        if (alias === undefined) diagnostics.push(error("PXSTORY1112", "show requires a character alias", node.span));
        else if (named("rotate") !== undefined && !signedNumberPattern.test(named("rotate")!))
          diagnostics.push(error("PXSTORY1155", "show rotate must be a number of degrees", node.span));
        else if (z !== undefined && !/^-?\d{1,2}$/u.test(z))
          diagnostics.push(withHint(error("PXSTORY1235", `show z must be a whole number from -99 to 99, not ${z}`,
            args.get("z")!.span), `[show ${alias} z=1]: higher stands in front`));
        else if (flip !== undefined && flip !== "true" && flip !== "false")
          diagnostics.push(withHint(error("PXSTORY1264", `show flip must be true or false, not ${flip}`,
            args.get("flip")!.span), `[show ${alias} flip=true]`));
        else if (extrasValid) {
          const transition = writesTransition(named)
            ? transitionArguments(node, named, named("transition"), true) : {};
          if (transition === null) break;
          const shown = showArguments(node, alias, {
            ...(expressionAlias === undefined ? {} : {expression: expressionAlias}),
            ...(authoredPosition === undefined ? {} : {position: authoredPosition}),
            ...(authoredAsset === undefined ? {} : {asset: authoredAsset}),
            ...(named("scale") === undefined ? {} : {scale: named("scale")!}),
            ...(named("y") === undefined ? {} : {y: named("y")!}),
          });
          if (shown !== undefined) emit(node, "showCharacter", {
            ...shown,
            ...(named("x") === undefined ? {} : {x: named("x")!}),
            ...(named("y") === undefined ? {} : {y: named("y")!}),
            ...(named("scale") === undefined ? {} : {scale: named("scale")!}),
            ...(named("rotate") === undefined ? {} : {rotate: named("rotate")!}),
            ...(z === undefined ? {} : {z}),
            ...(flip === undefined ? {} : {flip}),
            ...transition,
          });
        }
        break;
      }
      case "arrange": {
        // [arrange off]: characters shown without a position stand where the
        // Player puts them (the centre) instead of being spread out.
        const mode = named("mode") ?? positional(0);
        if (mode !== "on" && mode !== "off" || args.has("$1"))
          diagnostics.push(withHint(error("PXSTORY1263", "arrange must be on or off", node.span), "[arrange off]"));
        else emit(node, "timeline", {mode: "arrange", value: mode});
        break;
      }
      case "direction": {
        // [direction off], [direction camera=off]: automatic direction, from
        // this line on (saved, across scenes); on returns to the project's.
        const mode = named("mode") ?? positional(0);
        const parts = (["focus", "camera", "motion"] as const).filter((part) => named(part) !== undefined);
        const badPart = parts.find((part) => named(part) !== "on" && named(part) !== "off");
        if (mode === undefined && parts.length === 0)
          diagnostics.push(withHint(error("PXSTORY1430",
            "[direction] needs on or off, or a part to set (focus=, camera=, motion=)", node.span),
            "[direction off] turns automatic direction off; [direction camera=off] only its camera"));
        else if ((mode !== undefined && mode !== "on" && mode !== "off") || args.has("$1")) {
          const written = mode !== "on" && mode !== "off" ? mode : stringValue(args.get("$1"));
          const meant = /^(?:true|yes|enable[d]?|1)$/iu.test(written ?? "") ? "on" : mode === "on" ? "on" : "off";
          diagnostics.push(withHint(error("PXSTORY1431", `direction must be on or off, not ${written ?? ""}`,
            node.span), storyLineWith("direction", node.arguments, {replace: {$0: meant},
              drop: [...args.keys()].filter((key) => /^\$[1-9]/u.test(key))})));
        }
        else if (badPart !== undefined)
          diagnostics.push(withHint(error("PXSTORY1432", `direction ${badPart}= is on or off, not ${named(badPart) ?? ""}`,
            args.get(badPart)?.span ?? node.span), storyLineWith("direction", node.arguments, {set: {[badPart]: "off"}})));
        else emit(node, "timeline", {mode: "direction", ...(mode === undefined ? {} : {value: mode}),
          ...Object.fromEntries(parts.map((part) => [part, named(part) === "on" ? "true" : "false"]))});
        break;
      }
      case "credits": {
        // [credits duration=40s skippable=false] ... [endcredits]: one roll
        // item per line: text, `# heading`, `[image name]`, or empty (a gap).
        const duration = named("duration") ?? positional(0) ?? "30s";
        const skippable = named("skippable");
        const size = named("size");
        const color = named("color");
        const font = named("font");
        const milliseconds = durationMilliseconds(duration);
        if (milliseconds === undefined || milliseconds < 1000 || milliseconds > 600_000) {
          diagnostics.push(error("PXSTORY1271", "credits duration must be 1s to 600s", node.span));
          break;
        }
        if (skippable !== undefined && skippable !== "true" && skippable !== "false") {
          diagnostics.push(error("PXSTORY1271", "credits skippable must be true or false", node.span));
          break;
        }
        if (size !== undefined && (!/^\d+$/u.test(size) || Number(size) < 8 || Number(size) > 200)) {
          diagnostics.push(error("PXSTORY1271", "credits size must be 8 to 200 pixels", node.span));
          break;
        }
        if (color !== undefined && !/^#?[0-9a-fA-F]{6}(?:[0-9a-fA-F]{2})?$/u.test(color)) {
          diagnostics.push(error("PXSTORY1271", "credits color must be #RRGGBB or #RRGGBBAA", node.span));
          break;
        }
        let fontPath: string | undefined;
        if (font !== undefined) {
          const resolved = canonicalResourceReference(font, []);
          if (resolved === undefined || resolved.source !== font) {
            diagnostics.push(error("PXSTORY1183", "credits font must name a font file by its project-relative path", node.span));
            break;
          }
          rememberResource(resolved.source, node);
          fontPath = resolved.source;
        }
        const lines = (node.text ?? "").split(/\r?\n/u).map((line) => line.trim())
          .filter((line) => !line.startsWith(";"));
        while (lines.length > 0 && lines[0] === "") lines.shift();
        while (lines.length > 0 && lines.at(-1) === "") lines.pop();
        const items: JsonValue[] = [];
        let valid = true;
        for (const line of lines) {
          const image = /^\[image\s+(.+)\]$/u.exec(line);
          if (image !== null) {
            const resolved = resolveResource(node, image[1]!.trim(), "bg");
            if (resolved === undefined) valid = false;
            else items.push({image: resolved});
          } else if (line.startsWith("[")) {
            diagnostics.push(error("PXSTORY1272",
              `credits lines are text, # headings or [image name]: ${line}`, node.span));
            valid = false;
          } else if (line.startsWith("#")) items.push({text: line.replace(/^#+\s*/u, ""), heading: true});
          else items.push({text: line});
        }
        if (items.length === 0 && valid) {
          diagnostics.push(error("PXSTORY1272", "credits needs at least one line", node.span));
          break;
        }
        if (!valid) break;
        const rgb = color === undefined ? undefined : color.replace(/^#/u, "").match(/../gu)!
          .map((pair) => String(Number.parseInt(pair, 16))).join(",");
        emit(node, "timeline", {mode: "credits", items: JSON.stringify(items), duration,
          ...(skippable === undefined ? {} : {skippable}),
          ...(size === undefined ? {} : {size}),
          ...(rgb === undefined ? {} : {color: rgb}),
          ...(fontPath === undefined ? {} : {font: fontPath})}, node.raw.trim());
        break;
      }
      case "face": {
        const alias = named("character") ?? positional(0);
        const wanted = named("face") ?? positional(named("character") === undefined ? 1 : 0);
        const transition = named("transition");
        const character = alias === undefined ? undefined : characters.get(alias);
        if (alias === undefined || wanted === undefined) {
          diagnostics.push(error("PXSTORY1260", "face requires a character and a face", node.span));
          break;
        }
        if (character === undefined) {
          diagnostics.push(withHint(error("PXSTORY1113", `Unknown character alias: ${alias}`, node.span),
            characterHint(alias)));
          break;
        }
        const faceTransition = transition === undefined && !writesTransition(named) ? {}
          : transitionArguments(node, named, transition, true);
        if (faceTransition === null) break;
        const layered = layeredExpressions(character);
        if (layered.length === 0) {
          diagnostics.push(error("PXSTORY1261",
            `${alias} has no layered expressions (.pxportrait with base and expression layers)`,
            node.span));
          break;
        }
        const byName = character.expressions.find((value) => value.id === wanted ||
          value.aliases.includes(wanted) || value.name === wanted);
        const key = byName === undefined ? wanted
          : layered.find((item) => item.expression === byName)?.face;
        const byBody = new Map<string, (typeof layered)[number]>();
        for (const item of layered)
          if (item.face === key && !byBody.has(item.base)) byBody.set(item.base, item);
        if (byBody.size === 0) {
          diagnostics.push(error("PXSTORY1262", `No layered expression of ${alias} shows face ${wanted}`,
            node.span));
          break;
        }
        const faces = [...byBody.values()].map((item) => {
          if (context.resourceAssets !== undefined) resolveResource(node, `asset:${item.expression.assetId}`);
          return {base: item.base, sprite: `asset:${item.expression.assetId}`,
            expression: item.expression.id};
        });
        emit(node, "showCharacter", {character: character.id, faces: JSON.stringify(faces), ...faceTransition});
        break;
      }
      case "move": {
        const alias = named("character") ?? positional(0);
        const character = alias === undefined ? undefined : characters.get(alias);
        // [move yuki right]: the word after the character is the position.
        const positionWord = `$${named("character") === undefined ? 1 : 0}`;
        const authoredPosition = stringValue(args.get(positionWord));
        const position = characterPosition(authoredPosition);
        if (args.has(`$${named("character") === undefined ? 2 : 1}`)) {
          // The line with the first word that is a position in its place, the other extra words left out.
          const first = named("character") === undefined ? 1 : 0;
          const extra: string[] = [];
          for (let index = first + 1; args.has(`$${index}`); index += 1) extra.push(`$${index}`);
          const meant = [first, ...extra.map((key) => Number(key.slice(1)))]
            .map((index) => stringValue(args.get(`$${index}`)))
            .map((word) => word === undefined ? undefined : storyPositionSuggestion(word))
            .find((word) => word !== undefined) ?? "right";
          diagnostics.push(withHint(error("PXSTORY1016", "move takes one character and one position", node.span),
            storyLineWith("move", node.arguments, {drop: extra, replace: {[`$${first}`]: meant}})));
          break;
        }
        if (alias === undefined) diagnostics.push(error("PXSTORY1129", "move requires a character alias", node.span));
        else if ((context.characters?.length ?? 0) > 0 && character === undefined) diagnostics.push(withHint(error("PXSTORY1130", `Unknown character alias: ${alias}`, node.span), characterHint(alias)));
        else if (authoredPosition !== undefined && position === undefined) {
          const meant = storyPositionSuggestion(authoredPosition);
          diagnostics.push(withHint(error("PXSTORY1131", `Unknown character position: ${authoredPosition}`,
            args.get(positionWord)?.span ?? node.span),
          meant !== undefined ? storyLineWith("move", node.arguments, {replace: {[positionWord]: meant}})
            : `${storyLineWith("move", node.arguments, {replace: {[positionWord]: "right"}})}: positions are ${
              storyCharacterPositions.join(", ")}`));
        }
        else if ([authoredPosition, named("x"), named("y"), named("scale"), named("rotate")].every((value) => value === undefined)) diagnostics.push(error("PXSTORY1132", "move requires position, x, y, scale, or rotate", node.span));
        else if (named("rotate") !== undefined && !signedNumberPattern.test(named("rotate")!))
          diagnostics.push(error("PXSTORY1155", "move rotate must be a number of degrees", node.span));
        else emit(node, "timeline", {
          mode: "move",
          target: character?.id ?? alias,
          ...(position === undefined ? {} : {position}),
          ...(named("x") === undefined ? {} : {x: named("x")!}),
          ...(named("y") === undefined ? {} : {y: named("y")!}),
          ...(named("scale") === undefined ? {} : {scale: named("scale")!}),
          ...(named("rotate") === undefined ? {} : {rotate: named("rotate")!}),
          ...(named("duration") === undefined ? {} : {duration: named("duration")!}),
          ...(named("ease") === undefined ? {} : {ease: named("ease")!}),
          ...(named("wait") === undefined ? {} : {wait: named("wait")!}),
        });
        break;
      }
      case "hide": {
        // [hide image=cg1 400ms] / [hide image=all] is [image.hide].
        const image = named("image");
        if (image !== undefined) {
          const duration = named("duration") ?? positional(0);
          // [hide yuki image=cg1]: a character as well as the image.
          const word = named("duration") === undefined ? positional(0) : undefined;
          if (named("transition") !== undefined ||
              storyTransitionArguments.some((name) => named(name) !== undefined) ||
              args.has(`$${named("duration") === undefined ? 1 : 0}`) ||
              (word !== undefined && characters.get(word) !== undefined))
            diagnostics.push(error("PXSTORY1245",
              "hide image= takes only a duration; hide characters in a separate [hide]", node.span));
          else if (image !== "all" && !identifierPattern.test(image))
            diagnostics.push(error("PXSTORY1237", "hide image= requires an image name or all", node.span));
          else if (duration !== undefined && !validAudioDuration(duration))
            diagnostics.push(error("PXSTORY1236", "image duration must be a non-negative number of ms or s", node.span));
          else emit(node, "hideImage", {name: image === "all" ? "*" : image,
            ...(duration === undefined ? {} : {duration})});
          break;
        }
        const alias = positional(0);
        const character = alias === undefined ? undefined : characters.get(alias);
        if (alias === undefined) {
          diagnostics.push(error("PXSTORY1115", "hide requires a character alias", node.span));
          break;
        }
        // [hide yuki 800ms]: a time after the character is the fade's.
        const hiding = (name: string) => name === "duration" ? named("duration") ?? positional(1) : named(name);
        const transition = writesTransition(hiding)
          ? transitionArguments(node, hiding, named("transition")) : {};
        if (transition === null) break;
        if (positional(0) === "all") emit(node, "hideCharacters", transition);
        else emit(node, "hideCharacter", {character: character?.id ?? alias, ...transition});
        break;
      }
      case "choice": {
        // The first option of a choice starts with a hidden label whenever
        // the operation compiled just before it is another choice's option:
        // the Player gathers the options in a row up to a label of their own,
        // so the two blocks stay two menus, one after the other, whatever
        // lines that compile to nothing ([var], comments, [id], a speaker)
        // stand between them.
        if ((choiceGroups.get(node) ?? [node])[0] === node && operations.at(-1)?.kind === "choiceOption")
          emit(node, "label", {target: choiceMenuLabel(sourceOf(node))}, node.raw.trim(),
            choiceBodySourceId(sourceOf(node), "menu"));
        // if="expr" hides the option while the expression is false.
        const source = named("if");
        const condition = source === undefined ? undefined
          : parseStoryExpression(source, knownVariables());
        if (args.has("scene")) diagnostics.push(error("PXSTORY1215", "Cross-scene choice requires compileStoryProject; compileStory only resolves labels in one document", node.span));
        else if (named("text") === undefined) diagnostics.push(withHint(error("PXSTORY1116", "choice requires text", node.span),
          "[choice text=\"Go\" goto=label], or in a block: - text -> label"));
        else if (condition !== undefined && (condition.error !== undefined || condition.encoded === undefined))
          diagnostics.push(withHint(error("PXSTORY1133",
            `Invalid choice condition: ${condition.error ?? "unknown error"}`,
            unknownVariableSpan(node, condition.error, args.get("if")?.span, args.get("if")?.span ?? node.span)),
            formulaHint(condition.error, source)));
        else {
          // Without a target, picking the option goes on after the choice.
          if (target !== undefined && !labels.has(target)) diagnostics.push(withHint(error("PXSTORY1117",
            `Unknown choice target: ${target}`, node.span), labelHint(target)));
          else if (target !== undefined && !flowAllowed(nodeIndex, target, node.span, "This option")) break;
          // else=disabled reason="...": greyed out instead of hidden.
          const otherwise = named("else");
          const reason = named("reason");
          let disabledArgs: Record<string, string> = {};
          if (otherwise !== undefined && otherwise !== "disabled" && otherwise !== "hide") {
            diagnostics.push(withHint(error("PXSTORY1248", `choice else must be disabled or hide, not ${otherwise}`,
              args.get("else")!.span), "else disabled shows the option greyed out while its condition is false"));
            break;
          }
          if (otherwise !== undefined && condition === undefined) {
            diagnostics.push(withHint(error("PXSTORY1248", "choice else= needs an if condition", node.span),
              "Write - text -> label if <condition> else disabled"));
            break;
          }
          if (reason !== undefined && otherwise !== "disabled") {
            diagnostics.push(withHint(error("PXSTORY1248", "choice reason= is shown only with else=disabled",
              args.get("reason")!.span), "Write - text -> label if <condition> else disabled \"reason\""));
            break;
          }
          // The text and a greyed-out option's reason take inline [if],
          // styles and {…} values, shown when the choice is.
          const shown = shownText(node, named("text")!, true,
            otherwise === "disabled" && reason !== undefined && reason !== "" ? [reason] : []);
          if (shown === undefined) break;
          if (otherwise === "disabled")
            disabledArgs = {else: "disabled", ...(reason === undefined || reason === "" ? {} : {reason: shown.also[0]!})};
          // [choice duration=5s default=2]: when time runs out, option 2 (or
          // a label) is taken.
          const group = choiceGroups.get(node) ?? [node];
          const duration = named("duration");
          const fallback = named("default") === undefined ? undefined : normalizeStoryName(named("default")!);
          let timeoutArgs: Record<string, string> = {};
          if (duration !== undefined || fallback !== undefined) {
            const durationMs = duration === undefined ? undefined : durationMilliseconds(duration);
            const position = fallback !== undefined && /^\d+$/u.test(fallback) ? Number(fallback) : undefined;
            if (group[0] !== node) {
              diagnostics.push(withHint(error("PXSTORY1246", "duration= and default= go on the first option of a choice",
                node.span), "Write them on the block's line: [choice duration=5s default=1]"));
              break;
            }
            if (duration === undefined || durationMs === undefined || durationMs < 500 || durationMs > 600_000) {
              diagnostics.push(withHint(error("PXSTORY1246",
                duration === undefined ? "choice default= needs duration=" : "choice duration must be 500ms to 600s",
                (args.get("duration") ?? args.get("default"))!.span), "[choice duration=5s default=1]"));
              break;
            }
            if (fallback === undefined) {
              diagnostics.push(withHint(error("PXSTORY1247", "A timed choice needs default=", args.get("duration")!.span),
                "default= is the option number (1 is the first) or a label to go to when time runs out"));
              break;
            }
            const fallbackTarget = position === undefined ? fallback
              : position >= 1 && position <= group.length ? effectiveTarget(group[position - 1]!) ?? "" : undefined;
            if (position !== undefined && fallbackTarget === undefined) {
              diagnostics.push(withHint(error("PXSTORY1247",
                `choice default=${fallback} names no option; this choice has ${group.length}`, args.get("default")!.span),
                `Write a number from 1 to ${group.length}, or a label`));
              break;
            }
            if (position === undefined && !labels.has(fallback)) {
              diagnostics.push(withHint(error("PXSTORY1247", `Unknown choice default label: ${fallback}`,
                args.get("default")!.span), labelHint(fallback)));
              break;
            }
            if (position === undefined && !flowAllowed(nodeIndex, fallback, args.get("default")!.span, "default=")) break;
            timeoutArgs = {timeout: duration, ...(fallbackTarget === "" ? {} : {timeoutTarget: fallbackTarget!}),
              ...(position === undefined ? {} : {timeoutOption: String(position)})};
            // An option that may be hidden or greyed out is not taken when
            // time runs out then: the story goes on after the choice.
            if (position !== undefined && argumentMap(group[position - 1]!).has("if"))
              diagnostics.push(withHint({...error("PXSTORY1284",
                `default=${position} names an option with a condition; when it is false at the end, ` +
                "the story goes on after the choice instead", args.get("default")!.span), severity: "warning"},
                "Make the default an option without if, or a label (default=<label>) for that case"));
          }
          if (!warnedChoices.has(group) && group.length > 0 &&
              group.every((option) => argumentMap(option).has("if") &&
                stringValue(argumentMap(option).get("else")) === "disabled")) {
            warnedChoices.add(group);
            const timed = argumentMap(group[0]!).has("duration");
            if (!timed) diagnostics.push(withHint({...error("PXSTORY1249",
              "Every option of this choice can be greyed out; when all are, nothing can be chosen and the story goes on after it",
              group[0]!.span), severity: "warning"}, "Leave one option without a condition, or follow the choice with the lines for that case"));
          }
          // An option with a body goes to it; the body goes on to the label.
          if (target !== undefined) bodyTargets.set(node, target);
          const goes = choiceLayout.bodied.has(node) ? choiceBodyLabel(sourceOf(node)) : target;
          emit(node, "choiceOption", {text: shown.text, ...shown.args,
            ...(goes === undefined ? {} : {target: goes}),
            ...(condition?.encoded === undefined ? {} : {condition: condition.encoded}),
            ...disabledArgs, ...timeoutArgs}, named("text")!);
        }
        break;
      }
      case "jump":
        if (args.has("scene")) diagnostics.push(error("PXSTORY1215", "Cross-scene jump requires compileStoryProject; compileStory only resolves labels in one document", node.span));
        else if (target === undefined || !labels.has(target)) diagnostics.push(withHint(error("PXSTORY1118",
          `Unknown jump target: ${target ?? ""}`, node.span), target === undefined
          ? "Write the label to jump to: [jump name]"
          : target === "end" ? "[end] ends the story; [jump end] needs a label *end" : labelHint(target)));
        else if (flowAllowed(nodeIndex, target, node.span, "[jump]")) emit(node, "jump", {target});
        break;
      case "call": {
        if (args.has("scene")) { diagnostics.push(error("PXSTORY1215", "Cross-scene call requires compileStoryProject; compileStory only resolves labels in one document", node.span)); break; }
        // `[call price("sword")]`: a call is written with its arguments by name.
        const parenthesis = authoredTarget === undefined ? -1 : authoredTarget.indexOf("(");
        if (parenthesis > 0 && labels.has(normalizeStoryName(authoredTarget!.slice(0, parenthesis)))) {
          const name = normalizeStoryName(authoredTarget!.slice(0, parenthesis));
          const first = subroutines.get(name)?.parameters[0]?.name ?? "name";
          const inner = authoredTarget!.slice(parenthesis + 1).replace(/\)\s*$/u, "").trim();
          diagnostics.push(withHint(error("PXSTORY1320", `[call] takes its arguments by name, without ( )`, node.span),
            `[call ${labelShown(name)} ${first}=${inner || "..."}]`));
          break;
        }
        if (target === undefined || !labels.has(target)) {
          diagnostics.push(withHint(error("PXSTORY1119", `Unknown call target: ${target ?? ""}`, node.span),
            target === undefined ? "Write the label to call: [call name]" : labelHint(target)));
          break;
        }
        // [call shop_price item="sword" -> price]: arguments by parameter
        // name, and the variable the [return] value goes to. Nothing else.
        const subroutine = subroutines.get(target);
        const parameters = subroutine?.parameters ?? [];
        const example = `[call ${labelShown(target)}${parameters.map((entry) => ` ${entry.name}=${
          entry.type === "string" ? "\"...\"" : entry.type === "boolean" ? "true" : "1"}`).join("")} -> result]`;
        const callArguments: Record<string, unknown> = {};
        let valid = true;
        // `d=d + 1`: words of a calculation written with spaces belong to
        // the argument before them.
        const operatorWord = /^(?:[-+*\/%<>]|[<>=!]=|&&|\|\||and|or|not)$/u;
        const written: StoryArgument[] = [];
        for (const argument of node.arguments ?? []) {
          const previous = written.at(-1);
          if (previous?.name !== undefined && !["target", "scene"].includes(previous.name) &&
              argument.name === undefined && argument.raw !== "->" &&
              !/^(?:=>|→|⇒|➡|ー[>＞]|[－−][>＞]|＞)$/u.test(argument.raw) &&
              (operatorWord.test(argument.raw) || operatorWord.test(previous.raw.split(" ").at(-1)!) ||
               /[-+*\/%<>=!&|(,]$/u.test(previous.raw) || /^[-+*\/%<>=!&|),]/u.test(argument.raw))) {
            const raw = `${previous.raw} ${argument.raw}`;
            written[written.length - 1] = {...previous, raw, value: raw,
              span: {...previous.span, end: argument.span.end}};
            continue;
          }
          written.push(argument);
        }
        const targetArgument = args.get("target") ?? args.get("$0");
        const arrow = written.findIndex((argument) => argument.name === undefined && argument.raw === "->");
        const skipped = new Set<number>();
        for (const [position, argument] of written.entries()) {
          if (argument === targetArgument || position === arrow || (arrow >= 0 && position === arrow + 1) ||
              skipped.has(position)) continue;
          if (argument.name === undefined) {
            // `→ n`, `=> n`, `- > n`: the result arrow misspelled; `5`: an argument without its name.
            const misspelled = /^(?:=>|→|⇒|➡|-|ー[>＞]|[－−][>＞]|＞|>)$/u.test(argument.raw);
            const next = written[position + 1];
            diagnostics.push(withHint(error("PXSTORY1320", misspelled
              ? `${argument.raw} is not the result arrow of [call]; write ->`
              : `[call] takes arguments as name=value; ${argument.raw} has no name`, argument.span),
              misspelled ? `-> ${next?.raw ?? "result"}`
                : argument.raw.endsWith(",") ? "Write the arguments without commas: " + example
                : parameters.length > 0 ? `${parameters[Math.min(position - 1, parameters.length - 1)]!.name}=${argument.raw}   (${example})`
                : `*${labelShown(target)} takes no arguments: [call ${labelShown(target)}]`));
            valid = false;
            if (misspelled && next !== undefined && next.name === undefined) skipped.add(position + 1);
            continue;
          }
          if (argument.name === "target") continue;
          const parameterName = normalizeStoryName(argument.name);
          const parameter = parameters.find((entry) => entry.name === parameterName);
          if (parameter === undefined) {
            diagnostics.push(withHint(error("PXSTORY1320", `*${labelShown(target)} has no parameter ${parameterName}`, argument.span),
              parameters.length === 0 ? `Give the label parameters: *${labelShown(target)} ${parameterName}=0`
                : `*${labelShown(target)} takes ${parameters.map((entry) => `${entry.name}=`).join(", ")}`));
            valid = false;
            continue;
          }
          const encoded = storyValueOperand(argument, knownVariables());
          if ("error" in encoded) {
            diagnostics.push(withHint(error(encoded.bare ? "PXSTORY1257" : "PXSTORY1320",
              `Argument ${parameterName}: ${encoded.error}`, argument.span),
              encoded.bare ? `[call ${labelShown(target)} ${parameterName}="${argument.raw}"]` : formulaHint(encoded.error, argument.raw)));
            valid = false;
            continue;
          }
          // Checked like [set]: a parameter keeps the type of its default.
          if (!typeFits(parameter.type, encoded.type)) {
            diagnostics.push(withHint(error("PXSTORY1123",
              `Parameter ${parameterName} of *${labelShown(target)} is ${parameter.type}, but the argument gives ${encoded.type}`,
              argument.span), `${parameterName}=${parameter.type === "string" ? `"${argument.raw.replace(/^["']|["']$/gu, "")}"`
              : parameter.value}   (its default is ${parameter.type === "string" ? JSON.stringify(parameter.value) : parameter.value})`));
            valid = false;
            continue;
          }
          callArguments[parameterName] = encoded.value;
        }
        const resultWritten = arrow < 0 ? undefined : written[arrow + 1];
        const result = resultWritten === undefined ? undefined : normalizeStoryName(resultWritten.raw);
        const resultVariable = result === undefined ? undefined : variables.get(result);
        const returned = [...subroutine?.returnTypes ?? []].filter((type) => type !== "unknown");
        if (arrow >= 0 && result === undefined) {
          diagnostics.push(withHint(error("PXSTORY1320", "-> needs the variable the result goes to", node.span),
            `[call ${labelShown(target)} -> price]`));
          valid = false;
        } else if (result !== undefined && game !== undefined && resultVariable === undefined) {
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${result}`,
            resultWritten!.span), localElsewhere(result) ?? variableHint(result)));
          valid = false;
        } else if (resultVariable?.role === "loop") {
          diagnostics.push(withHint(error("PXSTORY1312", `${result} is the [for] loop's variable; it takes each item in turn`,
            resultWritten!.span), `Put the result in another variable: -> ${result}_result`));
          valid = false;
        } else if (result !== undefined && subroutine !== undefined && returned.length === 0 &&
                   !subroutine.returnTypes.has("unknown")) {
          diagnostics.push(withHint(error("PXSTORY1320", `*${labelShown(target)} returns no value for -> ${result}`,
            resultWritten!.span), `End *${labelShown(target)} with [return value], or leave out -> ${result}`));
          valid = false;
        } else if (resultVariable !== undefined && returned.some((type) => !typeFits(resultVariable.type, type))) {
          diagnostics.push(withHint(error("PXSTORY1123", `*${labelShown(target)} returns ${returned.join(" or ")}, but ${
            result} is ${resultVariable.type}`, resultWritten!.span),
            `Put the result in ${returned[0] === "integer" ? "an" : "a"} ${returned[0]} variable: [var ${result}_value=${returned[0] === "string" ? "\"\""
              : returned[0] === "boolean" ? "false" : returned[0] === "number" ? "0.0" : "0"}] and -> ${result}_value`));
          valid = false;
        }
        if (!valid) break;
        emit(node, "callFragment", {target,
          ...(Object.keys(callArguments).length === 0 ? {} : {args: JSON.stringify(callArguments)}),
          ...(result === undefined ? {} : {result,
            ...(resultVariable === undefined ? {} : {resultType: resultVariable.type, resultScope: resultVariable.scope})})});
        break;
      }
      case "return": {
        // [return value]: what a subroutine gives its [call ... -> name].
        const source = (node.arguments ?? []).map((value) => value.raw).join(" ");
        if (source.trim() === "") { emit(node, "return", {}); break; }
        if (currentOwner === undefined) {
          diagnostics.push(withHint(error("PXSTORY1325", "[return value] gives a value back to a [call], but this line is not in a subroutine",
            node.span), "Put it under a label that is [call]ed (*price ... [return count * 10]); outside one, write [end] or [jump]"));
          break;
        }
        const value = parseStoryValueExpression(source, knownVariables());
        if (value.error !== undefined || value.encoded === undefined) {
          diagnostics.push(withHint(error("PXSTORY1320", `Invalid [return] value: ${value.error ?? "unknown error"}`,
            node.span), localElsewhere(/^Unknown game variable '([^']+)'$/u.exec(value.error ?? "")?.[1] ?? "") ??
            formulaHint(value.error, source)));
          break;
        }
        emit(node, "return", {expression: value.encoded});
        break;
      }
      case "local": {
        // [local x=0]: a variable of the running subroutine, gone when it
        // returns. Read before compiling (a [local] outside one is reported there).
        const declaration = storyVariableDeclaration(node, []);
        if (declaration === undefined || currentOwner === undefined) break;
        if (declaration.type === "list" || declaration.type === "table") {
          diagnostics.push(withHint(error("PXSTORY1322", "A [local] holds a value, not a list or table", node.span),
            "Declare lists and tables with [var]"));
          break;
        }
        emit(node, "setVariable", {name: declaration.name, value: String(declaration.default),
          scope: "local", type: declaration.type});
        break;
      }
      case "end": emit(node, "endStory", {}); break;
      case "wait": {
        // [wait] without a time waits for a click (KAG [waitclick], Ren'Py pause).
        const duration = named("duration") ?? positional(0);
        if (duration === undefined) emit(node, "wait", {click: "true"});
        else if (!validAudioDuration(duration))
          diagnostics.push(withHint(error("PXSTORY1120", `wait takes a duration, not ${duration}`, node.span),
            "[wait 500ms] or [wait 1.5s] pauses; [wait] alone waits for a click"));
        else emit(node, "wait", {duration});
        break;
      }
      case "set": {
        // [set x=3] stores a value; [set x = a + b * 2] calculates one with
        // the condition grammar. A right-hand side that is one word the
        // variable's type accepts stays a plain value, so it compiles exactly
        // as it did before [set] took expressions.
        // The long form needs both: [set name=gold value=3]. A variable that
        // is itself called `name` is set by the short form.
        const longForm = named("name") !== undefined && named("value") !== undefined;
        let variableName = longForm ? normalizeStoryName(named("name")!) : undefined;
        let value = longForm ? named("value") : undefined;
        let calculation = longForm ? args.get("value")!.raw : undefined;
        if (!longForm) {
          const assignment = setAssignment(node);
          variableName = assignment?.name === undefined ? undefined : normalizeStoryName(assignment.name);
          const single = assignment === undefined ? undefined : singleStoryToken(assignment.value);
          // [set title=] stores the empty text. One number, true/false or
          // quoted text is stored as it is; a bare word is a variable to read.
          value = assignment?.value === "" ? "" :
            single === undefined || !/^(?:["']|-?\d|true$|false$)/u.test(single) ? undefined
              : literalText(decodeValue(single).value);
          if (assignment !== undefined && assignment.value.length > 0) calculation = assignment.value;
        }
        const descriptor = variableName === undefined ? undefined : variables.get(variableName);
        const literalFits = (text: string | undefined): boolean => {
          if (text === undefined) return false;
          const parsed = decodeValue(text).value;
          return descriptor === undefined || (descriptor.type === "integer"
            ? typeof parsed === "number" && Number.isInteger(parsed) : typeof parsed === descriptor.type);
        };
        if (variableName === undefined || (value === undefined && calculation === undefined))
          diagnostics.push(withHint(error("PXSTORY1121", "set requires a variable and value", node.span),
            "Write [set name=value] or [set name = expression]"));
        else if (!isStoryName(variableName))
          diagnostics.push(withHint(error("PXSTORY1121", `set needs a variable name before =, not ${variableName}`,
            node.span), /[\s+*\/%<>=!&|()]/u.test(variableName) ? "Write [set name=value] or [set name = expression]"
            : storyNameHint(variableName)!));
        else if (game !== undefined && descriptor === undefined) diagnostics.push(withHint(error("PXSTORY1122",
          `Unknown game variable: ${variableName}`, variableArgumentSpan(node, variableName)),
          localElsewhere(variableName) ?? variableHint(variableName)));
        else if (descriptor?.role === "loop") diagnostics.push(withHint(error("PXSTORY1312",
          `${variableName} is the [for] loop's variable; it takes each item in turn`, node.span),
          `Copy it into another variable: [set ${variableName}_copy = ${variableName}]`));
        else if ((descriptor?.type === "list" || descriptor?.type === "table") && calculation !== undefined &&
                 /^\s*(?:\[.*\]|\{.*\})\s*$/u.test(calculation)) {
          const list = descriptor.type === "list";
          const empty = /^\s*(?:\[\s*\]|\{\s*\})\s*$/u.test(calculation);
          diagnostics.push(withHint(error("PXSTORY1254", `[set] does not write a whole ${descriptor.type}`, node.span),
            empty ? `[${descriptor.type}.clear ${variableName}]`
              : list ? `[list.clear ${variableName}] then [list.add ${variableName} "item"] for each item`
              : `[table.clear ${variableName}] then [table.set ${variableName} "key" 1] for each entry`));
        } else if (descriptor?.type === "list" && calculation !== undefined &&
                   /\+\s*\[/u.test(calculation)) {
          const added = /\+\s*\[\s*(.*?)\s*\]\s*$/u.exec(calculation)?.[1] ?? "\"item\"";
          diagnostics.push(withHint(error("PXSTORY1254", "A list is not added to with +", node.span),
            `[list.add ${variableName} ${added}]`));
        }
        else if (literalFits(value) && typeof decodeValue(value!).value === "number" &&
                 Number.isInteger(decodeValue(value!).value) && !Number.isSafeInteger(decodeValue(value!).value))
          // The Player would refuse the program: say so here.
          diagnostics.push(withHint(error("PXSTORY1254", `Whole number ${value} is too large`, node.span),
            `The largest whole number is ${Number.MAX_SAFE_INTEGER}`));
        else if (literalFits(value)) {
          emit(node, "setVariable", {
            name: variableName,
            value: value!,
            ...(descriptor === undefined ? {} : {scope: descriptor.scope, type: descriptor.type}),
          });
        } else if (calculation === undefined) {
          diagnostics.push(error("PXSTORY1123", `Value for ${variableName} does not match ${descriptor!.type}`, node.span));
        } else {
          const expression = parseStoryValueExpression(calculation, knownVariables());
          const type = expression.valueType;
          const fits = type === undefined || type === "unknown" || descriptor === undefined ||
            type === descriptor.type || (descriptor.type === "number" && type === "integer");
          if (expression.error !== undefined || expression.encoded === undefined) {
            const unknown = /^Unknown game variable '([^']+)'$/u.exec(expression.error ?? "")?.[1];
            // [set x=1 y=2], [set x=1 scope=profile] and [set title=Hello World]
            // once dropped everything after the first word without a word.
            const words = tokenizeStoryCommand(calculation).tokens.map(({raw}) => raw);
            const extra = words.slice(1).find((word) => /^[A-Za-z_][A-Za-z0-9_.-]*=/u.test(word));
            const plainWords = words.length > 1 && words.every((word) => /^[^\s"'()+*\/%<>=!&|-]+$/u.test(word));
            const bareText = unknown !== undefined && words.length === 1 && !endedLoopVariables.has(unknown) &&
              (descriptor === undefined || descriptor.type === "string") && /^[^\s"'()+*\/%<>=!&|,.-]+$/u.test(calculation.trim()) &&
              localElsewhere(unknown) === undefined && closestName(unknown, variables.keys(), 1) === undefined;
            const hint = bareText ? `Text is written in quotes: [set ${variableName}="${calculation.trim()}"]`
              : extra?.startsWith("scope=")
              ? `scope belongs on the variable's declaration: [var ${variableName}=... ${extra}]`
              : extra !== undefined ? `One variable per [set]: put [set ${extra}] on its own line`
              : plainWords || (unknown === undefined && descriptor?.type === "string" &&
                  expression.error?.startsWith("Unexpected") === true &&
                  !/\[|\.\s*(?:count|length|size|len)\b|\b(?:len|length|size)\s*\(/u.test(calculation))
                ? `Quote text that has spaces: [set ${variableName}="${plainWords ? words.join(" ") : "..."}"]`
              : formulaHint(expression.error, calculation);
            diagnostics.push(withHint(error(bareText ? "PXSTORY1257" : "PXSTORY1254",
              bareText ? `${calculation.trim()} is not a variable; text is written in quotes`
              : extra !== undefined ? `[set] sets one variable; ${extra} cannot follow the value`
                : `Invalid [set] expression: ${expression.error ?? "unknown error"}`,
              unknownVariableSpan(node, expression.error, undefined, node.span)), hint));
          } else if (expression.encoded === JSON.stringify({kind: "literal", value: null})) {
            diagnostics.push(withHint(error("PXSTORY1254", "Invalid [set] expression: a variable cannot hold null",
              node.span), `Write a value ${variableName} can hold`));
          } else if (!fits) {
            diagnostics.push(withHint(error("PXSTORY1123",
              `${variableName} is ${descriptor!.type}, but the expression gives ${type}`, node.span),
              descriptor!.type === "integer" && type === "number"
                ? `${variableName} holds whole numbers: write round(${calculation}) or floor(${calculation})`
                : `Calculate a ${descriptor!.type} value, or declare ${variableName} with another type`));
          } else emit(node, "setVariable", {
            name: variableName,
            expression: expression.encoded,
            ...(descriptor === undefined ? {} : {scope: descriptor.scope, type: descriptor.type}),
          });
        }
        break;
      }
      case "input": {
        // [input var=name prompt="..." default="..." max=16]: the Player asks
        // for text and stores it in a string variable.
        const writtenVariable = named("var") ?? positional(0);
        const variableName = writtenVariable === undefined ? undefined : normalizeStoryName(writtenVariable);
        const maxLength = named("max") ?? "32";
        const descriptor = variableName === undefined ? undefined : variables.get(variableName);
        if (variableName === undefined || !isStoryName(variableName) || /^[0-9]/u.test(variableName))
          diagnostics.push(withHint(error("PXSTORY1420", "input needs var= naming a variable", node.span),
            "[input var=hero prompt=\"Your name?\"] stores the text in the string variable hero"));
        else if (game !== undefined && descriptor === undefined)
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${variableName}`,
            variableArgumentSpan(node, variableName)), variableHint(variableName)));
        else if (descriptor !== undefined && descriptor.type !== "string")
          diagnostics.push(error("PXSTORY1123", `input stores text, but ${variableName} is ${descriptor.type}`, node.span));
        else if (!/^\d+$/u.test(maxLength) || Number(maxLength) < 1 || Number(maxLength) > 256)
          diagnostics.push(error("PXSTORY1421", "input max must be an integer from 1 to 256", node.span));
        else emit(node, "ui", {
          route: "input", operation: "input", variable: variableName,
          prompt: named("prompt") ?? "", default: named("default") ?? "", maxLength,
          ...(descriptor === undefined ? {} : {scope: descriptor.scope}),
        });
        break;
      }
      case "list.add": case "list.remove": case "list.clear":
      case "table.set": case "table.add": case "table.remove": case "table.clear": {
        // Lowered to [set name = <function>(name, ...)], so saves, rollback
        // and every Player see an ordinary variable change.
        const family = node.name.startsWith("list") ? "list" : "table";
        const verb = node.name.slice(family.length + 1);
        const nameArgument = args.get("name") ?? args.get("$0");
        const written = named("name") ?? positional(0);
        const variableName = written === undefined ? undefined : normalizeStoryName(written);
        const descriptor = variableName === undefined ? undefined : variables.get(variableName);
        const usage = family === "list" ? `[list.${verb} 所持品${verb === "clear" ? "" : " \"薬草\""}]`
          : `[table.${verb} 回数${verb === "clear" ? "" : verb === "remove" ? " \"会話\"" : verb === "add" ? " \"会話\" 1" : " \"会話\" 3"}]`;
        if (variableName === undefined) {
          diagnostics.push(withHint(error("PXSTORY1310", `${node.name} needs a ${family} variable`, node.span), usage));
          break;
        }
        // The same line as it should be written: the list first, no commas,
        // no `=`, text in quotes.
        const rest = (node.arguments ?? []).filter((argument) => argument !== nameArgument);
        // Commas count only outside parentheses and quotes: max(1, 2) is
        // one calculation; `所持品, "薬草"` is a list of values.
        {
          const restText = rest.map((argument) => argument.raw).join(" ");
          const parts = splitTopLevelCommas(restText.replace(/^\s*,/u, "")).map((part) => part.trim())
            .filter((part) => part !== "");
          if (written!.endsWith(",") || /^\s*,/u.test(restText) || parts.length > 1) {
            const name = written!.replace(/,$/u, "");
            diagnostics.push(withHint(error("PXSTORY1310", `${node.name} takes its values without commas`, node.span),
              family === "list" && parts.length > 1 ? parts.map((item) => `[${node.name} ${name} ${item}]`).join(" ")
                : `[${node.name} ${[name, ...parts].join(" ")}]`));
            break;
          }
        }
        if (/^["']/u.test(nameArgument?.raw ?? "")) {
          const other = rest.find((argument) => variables.get(argument.raw)?.type === family);
          diagnostics.push(withHint(error("PXSTORY1310", `${node.name} names the ${family} first`, node.span),
            other !== undefined ? `[${node.name} ${other.raw} ${nameArgument!.raw}]` : usage));
          break;
        }
        if (rest.some((argument) => argument.raw === "=" || argument.name !== undefined)) {
          const words = rest.filter((argument) => argument.raw !== "=").flatMap((argument) =>
            argument.name === undefined ? [argument.raw] : [argument.name, argument.raw]);
          diagnostics.push(withHint(error("PXSTORY1310", `${node.name} takes its key and value without =`, node.span),
            `[${node.name} ${written} ${words.map((word, at) => at === 0 && !/^["'\d-]/u.test(word) ? `"${word}"` : word).join(" ")}]`));
          break;
        }
        if (game !== undefined && descriptor === undefined) {
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${variableName}`,
            variableArgumentSpan(node, variableName)), `Declare it with [var ${variableName}=${family === "list" ? "[]" : "{}"}]`));
          break;
        }
        if (descriptor?.role === "loop") {
          diagnostics.push(withHint(error("PXSTORY1312", `${variableName} is the [for] loop's variable; it takes each item in turn`,
            node.span), `Name the ${family} the loop goes through: [${node.name} <${family}> ...]`));
          break;
        }
        if (descriptor !== undefined && descriptor.type !== family) {
          diagnostics.push(withHint(error("PXSTORY1310", `${node.name} needs a ${family}; ${variableName} is ${descriptor.type}`,
            node.span), `Declare a ${family}: [var ${variableName}=${family === "list" ? "[]" : "{}"}]`));
          break;
        }
        // [list.clear 所持品] takes the list only; more words are a mistake, never ignored.
        if (verb === "clear" && rest.length > 0) {
          const leftover = rest.map((argument) => argument.raw).join(" ");
          diagnostics.push(withHint(error("PXSTORY1310", `${node.name} takes only the ${family}; ${leftover} is left over`,
            {...rest[0]!.span, end: rest.at(-1)!.span.end}), `[${node.name} ${written}]${family === "list"
              ? `   (to empty it and add an item: [${node.name} ${written}] then [list.add ${written} ${leftover}])`
              : `   (to take out one name: [table.remove ${written} ${leftover}])`}`));
          break;
        }
        // A value: quoted text, a number, a variable or a calculation. Lists
        // and tables hold text and numbers (no list in a list), and
        // [table.add] adds whole numbers.
        const operand = (argument: StoryArgument | undefined, what: string,
          accepts: readonly string[] = ["string", "integer", "number"]): unknown => {
          if (argument === undefined) {
            diagnostics.push(withHint(error("PXSTORY1310", `${node.name} needs ${what}`, node.span), usage));
            return undefined;
          }
          const encoded = storyValueOperand(argument, knownVariables());
          if ("error" in encoded) {
            const line = (node.arguments ?? []).map((other) => other === argument ? `"${argument.raw}"` : other.raw).join(" ");
            diagnostics.push(withHint(error(encoded.bare ? "PXSTORY1257" : "PXSTORY1310",
              `${node.name} ${what}: ${encoded.error}`, argument.span),
              encoded.bare ? `[${node.name} ${line}]` : formulaHint(encoded.error, argument.raw)));
            return undefined;
          }
          if (!accepts.some((type) => typeFits(type, encoded.type))) {
            const wanted = accepts.map((type) => type === "string" ? "text" : type === "integer" ? "a whole number" : "a number");
            diagnostics.push(withHint(error("PXSTORY1123", `${node.name} ${what} must be ${wanted.join(" or ")}; ${argument.raw} is ${encoded.type === "list" || encoded.type === "table"
              ? `a ${encoded.type}` : encoded.type}`, argument.span),
              accepts.length === 1 && accepts[0] === "string" ? `Write the key in quotes: [${node.name} ${variableName} "key" ...]`
                : encoded.type === "list" ? `Add its items one by one: [for x in ${argument.raw}] [${node.name} ${variableName} x] [endfor]`
                : accepts.length === 1 && accepts[0] === "string" ? `Write the key in quotes: "${argument.raw.replace(/^["']|["']$/gu, "")}"`
                : accepts.includes("string") ? "Write text in quotes or a number" : `round(${argument.raw}) or a whole number such as 1`));
            return undefined;
          }
          return encoded.value;
        };
        const self = {kind: "variable", name: variableName};
        let call: unknown;
        if (verb === "clear") call = {kind: "call", name: `${family}Clear`, arguments: [self]};
        else if (family === "list") {
          // Everything after the list is one calculation: [list.add L a + 3].
          const itemArgument = calculationArgument(args.get("value") ?? args.get("$1"), rest.slice(1));
          if (itemArgument === "leftover") {
            diagnostics.push(leftoverDiagnostic(node, written!, rest, 0, "an item"));
            break;
          }
          const item = operand(itemArgument, "an item");
          if (item !== undefined) call = {kind: "call", name: verb === "add" ? "listAdd" : "listRemove", arguments: [self, item]};
        } else {
          const keyArgument = args.get("key") ?? args.get("$1");
          const key = operand(keyArgument, "a key", ["string"]);
          // After the key, everything is one calculation: [table.add T "k" n + 2].
          const third = verb === "remove" ? args.get("$2")
            : calculationArgument(args.get(verb === "add" ? "amount" : "value") ?? args.get("$2"), rest.slice(2));
          if (verb === "remove" && third !== undefined) {
            diagnostics.push(withHint(error("PXSTORY1310", `table.remove takes only a key; ${rest.slice(1)
              .map((word) => word.raw).join(" ")} is left over`, node.span), `[table.remove ${written} ${rest[0]!.raw}]`));
            break;
          }
          if (third === "leftover") {
            diagnostics.push(leftoverDiagnostic(node, written!, rest, 1, verb === "add" ? "an amount" : "a value"));
            break;
          }
          const value = verb === "remove" ? undefined
            : verb === "add" && third === undefined ? {kind: "literal", value: 1}
            : operand(third, verb === "add" ? "an amount" : "a value", verb === "add" ? ["integer"] : undefined);
          if (key !== undefined && (verb === "remove" || value !== undefined))
            call = {kind: "call", name: verb === "set" ? "tablePut" : verb === "add" ? "tableAdd" : "tableRemove",
              arguments: verb === "remove" ? [self, key] : [self, key, value]};
        }
        if (call === undefined) break;
        emit(node, "setVariable", {name: variableName, expression: JSON.stringify(call),
          scope: descriptor?.scope ?? "session", type: family});
        break;
      }
      case "add": {
        const writtenVariable = named("name") ?? positional(0);
        const variableName = writtenVariable === undefined ? undefined : normalizeStoryName(writtenVariable);
        const amount = named("amount") ?? positional(1);
        const descriptor = variableName === undefined ? undefined : variables.get(variableName);
        if (variableName === undefined || amount === undefined ||
            !/^-?\d+$/u.test(amount) || !Number.isSafeInteger(Number(amount)))
          diagnostics.push(withHint(error("PXSTORY1150", "add requires a variable and a safe integer amount", node.span),
            amount !== undefined && !/^-?\d+$/u.test(amount)
              ? `[add] adds a whole number such as 1 or -2; for a calculation write [set ${variableName ?? "name"} = ${
                variableName ?? "name"} + ${amount}]`
              : `[add ${variableName ?? "name"} 1]   (a variable and a whole number; -1 takes one away)`));
        else if (game !== undefined && descriptor === undefined)
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${variableName}`,
            variableArgumentSpan(node, variableName)), variableHint(variableName)));
        else if (descriptor?.role === "loop")
          diagnostics.push(withHint(error("PXSTORY1312", `${variableName} is the [for] loop's variable; it takes each item in turn`,
            node.span), `Count in another variable: [var ${variableName}_total=0] and [add ${variableName}_total 1]`));
        else if (descriptor !== undefined && descriptor.type !== "integer")
          diagnostics.push(withHint(error("PXSTORY1151", `add requires an integer variable: ${variableName}`, node.span),
            descriptor.type === "number" ? `${variableName} holds decimals: [set ${variableName} = ${variableName} + ${amount}]`
              : `[add] counts whole numbers; ${variableName} is ${descriptor.type}. Count in a variable declared [var ${
                variableName}_count=0]`));
        else emit(node, "setVariable", {
          name: variableName,
          add: amount,
          ...(descriptor === undefined ? {} : {scope: descriptor.scope}),
        });
        break;
      }
      case "if": {
        const source = (node.arguments ?? []).map((value) => value.raw).join(" ");
        const expression = parseStoryExpression(source, knownVariables());
        if (expression.error !== undefined || expression.encoded === undefined) {
          diagnostics.push(withHint(error(
            "PXSTORY1133",
            `Invalid condition expression: ${expression.error ?? "unknown error"}`,
            unknownVariableSpan(node, expression.error, node.arguments?.[0]?.span, node.span),
          ), formulaHint(expression.error, source)));
        } else {
          emit(node, "condition", {expression: expression.encoded});
        }
        conditions.push({elseifs: 0, sawElse: false});
        break;
      }
      case "elseif": {
        // [elseif b] lowers to [else] + a nested [if b]; the [endif] closes
        // every condition the chain opened, so the Runtime needs nothing new.
        const open = conditions.at(-1);
        const source = (node.arguments ?? []).map((value) => value.raw).join(" ");
        const expression = parseStoryExpression(source, knownVariables());
        if (open !== undefined && loops.length > 0 && conditions.length === loops.at(-1)!.ifDepth)
          diagnostics.push(withHint(error("PXSTORY1290",
            `[elseif] inside a [${loops.at(-1)!.kind}] belongs to an [if] opened before the loop`, node.span),
            `Close the loop with [end${loops.at(-1)!.kind}] first, or open an [if] inside the loop`));
        else if (open === undefined)
          diagnostics.push(withHint(error("PXSTORY1243", "[elseif] needs an open [if]", node.span),
            `Start the chain with [if ${source || "<condition>"}], or delete this line`));
        else if (open.sawElse)
          diagnostics.push(withHint(error("PXSTORY1244", "[elseif] cannot follow [else] in the same [if]", node.span),
            "Move this [elseif] and its lines above the [else]; [else] comes last, just before [endif]"));
        else if (expression.error !== undefined || expression.encoded === undefined)
          diagnostics.push(withHint(error("PXSTORY1133",
            `Invalid condition expression: ${expression.error ?? "unknown error"}`,
            unknownVariableSpan(node, expression.error, node.arguments?.[0]?.span, node.span)),
            formulaHint(expression.error, source)));
        else {
          const sourceId = claimSourceId(node);
          emit(node, "else", {}, node.raw.trim(), sourceId);
          emit(node, "condition", {expression: expression.encoded}, node.raw.trim(),
            `${sourceId}/elseif`);
          open.elseifs += 1;
        }
        break;
      }
      case "else":
        // An [else] in a loop would pair with the loop's own condition.
        if (loops.length > 0 && conditions.length === loops.at(-1)!.ifDepth) {
          diagnostics.push(withHint(error("PXSTORY1290",
            `[else] inside a [${loops.at(-1)!.kind}] belongs to an [if] opened before the loop`, node.span),
            `Close the loop with [end${loops.at(-1)!.kind}] first, or open an [if] inside the loop`));
          break;
        }
        if (conditions.length > 0) conditions.at(-1)!.sawElse = true;
        emit(node, "else", {});
        break;
      case "endif": {
        if (loops.length > 0 && conditions.length === loops.at(-1)!.ifDepth) {
          diagnostics.push(withHint(error("PXSTORY1290", `[endif] inside a [${loops.at(-1)!.kind}] closes an [if] opened before the loop`,
            node.span), `Close the loop with [end${loops.at(-1)!.kind}] first`));
          break;
        }
        const closed = conditions.pop();
        const sourceId = claimSourceId(node);
        emit(node, "endCondition", {}, node.raw.trim(), sourceId);
        for (let index = 1; index <= (closed?.elseifs ?? 0); index += 1)
          emit(node, "endCondition", {}, node.raw.trim(), `${sourceId}/elseif${index}`);
        break;
      }
      // [while c] ... [endwhile] is a label, a condition and a jump back:
      // the operations [if] and [jump] use, so the Player needs no loop operation.
      case "while": {
        const source = (node.arguments ?? []).map((value) => value.raw).join(" ");
        const expression = parseStoryExpression(source, knownVariables());
        const sourceId = claimSourceId(node);
        const loop = {node, top: loopLabel(sourceId, "top"), end: loopLabel(sourceId, "end"),
          at: nodes.indexOf(node), reads: parseStoryValueExpression(source, knownVariables()).variables,
          ifDepth: conditions.length, kind: "while" as const};
        loops.push(loop);
        if (expression.error !== undefined || expression.encoded === undefined) {
          diagnostics.push(withHint(error("PXSTORY1133",
            `Invalid loop condition: ${expression.error ?? "unknown error"}`,
            unknownVariableSpan(node, expression.error, node.arguments?.[0]?.span, node.span)),
            formulaHint(expression.error, source)));
          break;
        }
        emit(node, "label", {target: loop.top}, node.raw.trim(), `${sourceId}/while`);
        emit(node, "condition", {expression: expression.encoded}, node.raw.trim(), sourceId);
        break;
      }
      case "for": {
        // [for item in list]: an index from 1 to count(list), the item in
        // `item` each time round; [endfor] closes it. The loop makes `item`
        // itself, for its lines only. Its place and item live where the line
        // is: in the running subroutine's call (scope "local"), so a call
        // into the same subroutine has its own, else in the saved game.
        // It lowers to the operations [while] uses.
        const words = (node.arguments ?? []).map((value) => value.raw);
        const sourceId = claimSourceId(node);
        const loop: (typeof loops)[number] = {node, top: loopLabel(sourceId, "top"), end: loopLabel(sourceId, "end"),
          at: nodes.indexOf(node), reads: undefined, ifDepth: conditions.length, kind: "for" as const};
        loops.push(loop);
        const itemName = words[0] === undefined ? undefined : normalizeStoryName(words[0]);
        const listName = words[2] === undefined ? undefined : normalizeStoryName(words[2]);
        if (words.length !== 3 || words[1] !== "in" || itemName === undefined || listName === undefined) {
          diagnostics.push(withHint(error("PXSTORY1311", "[for] is written [for item in list]", node.span),
            "[for item in 所持品] ... [endfor]"));
          break;
        }
        if (!isStoryVariableName(itemName)) {
          diagnostics.push(withHint(error("PXSTORY1311", `The loop's variable must be a variable name (${itemName})`,
            node.span), `[for ${storyNameHint(itemName, true)?.match(/write (\S+)$/u)?.[1] ?? "item"} in ${listName}]`));
          break;
        }
        const list = variables.get(listName);
        const clash = variables.get(itemName);
        if (game !== undefined && list === undefined) {
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${listName}`,
            variableArgumentSpan(node, listName)), localElsewhere(listName) ?? variableHint(listName).replace("=0]", "=[]]")));
          break;
        }
        if (list !== undefined && list.type !== "list" && list.type !== "table") {
          diagnostics.push(withHint(error("PXSTORY1311", `[for] goes through a list or a table; ${listName} is ${list.type}`,
            node.span), `Declare it as a list: [var ${listName}=[]]`));
          break;
        }
        if (clash !== undefined) {
          const what = clash.role === "loop" ? "the variable of the [for] loop around this one"
            : clash.role === "parameter" ? `a parameter of *${labelShown(clash.owner!)}`
            : clash.role === "local" ? `a [local] of *${labelShown(clash.owner!)}` : "a game variable ([var])";
          diagnostics.push(withHint(error("PXSTORY1312", `The loop makes its variable ${itemName} itself, but ${itemName} is already ${what}`,
            variableArgumentSpan(node, itemName)), clash.role === undefined
            ? `Remove [var ${itemName}=...] (the loop declares it), or name the loop's variable another way: [for ${itemName}_item in ${listName}]`
            : `Name the loop's variable another way: [for ${itemName}_item in ${listName}]`));
          break;
        }
        const scope = currentOwner === undefined ? "session" : "local";
        const index = `pxfor.${stableId(sourceId)}`;
        const variable = (name: string) => ({kind: "variable", name});
        // A table's [for] goes through its names (keys), in their order.
        const items = list?.type === "table" ? {kind: "call", name: "keys", arguments: [variable(listName)]}
          : variable(listName);
        emit(node, "setVariable", {name: index, value: "0", scope, type: "integer"},
          node.raw.trim(), `${sourceId}/for`);
        emit(node, "label", {target: loop.top}, node.raw.trim(), `${sourceId}/while`);
        emit(node, "condition", {expression: JSON.stringify({kind: "binary", op: "less", left: variable(index),
          right: {kind: "call", name: "count", arguments: [variable(listName)]}})}, node.raw.trim(), sourceId);
        emit(node, "setVariable", {name: index, expression: JSON.stringify({kind: "binary", op: "add",
          left: variable(index), right: {kind: "literal", value: 1}}), scope, type: "integer"},
          node.raw.trim(), `${sourceId}/next`);
        emit(node, "setVariable", {name: itemName, expression: JSON.stringify({kind: "call", name: "item",
          arguments: [items, variable(index)]}), scope,
          ...(list?.type === "table" ? {type: "string"} : {})}, node.raw.trim(), `${sourceId}/item`);
        loopVariables.push({name: itemName, type: (list?.type === "table" ? "string" : "unknown") as GameVariable["type"],
          default: "", scope: scope as "session", role: "loop", ...(currentOwner === undefined ? {} : {owner: currentOwner})});
        loop.variable = itemName;
        break;
      }
      case "endfor":
      case "endwhile": {
        const closeLoop = (): void => {
          const closed = loops.pop();
          if (closed?.variable !== undefined) endedLoopVariables.add(loopVariables.pop()!.name);
        };
        const loop = loops.at(-1);
        if (loop === undefined || (loop.kind === "for") !== (node.name === "endfor")) {
          diagnostics.push(withHint(error("PXSTORY1290", loop === undefined ? `[${node.name}] closes no loop`
            : `[${node.name}] closes a [${loop.kind}] loop`, node.span),
            loop === undefined ? "Start the loop with [while <condition>] or [for item in list]"
              : `Close it with [end${loop.kind}]`));
          if (loop !== undefined) closeLoop();
          break;
        }
        if (conditions.length !== loop.ifDepth) {
          diagnostics.push(withHint(error("PXSTORY1290", `[${node.name}] comes before the [endif] of an [if] inside the loop`,
            node.span), `Close the [if] with [endif] before [${node.name}]`));
          closeLoop();
          break;
        }
        closeLoop();
        const sourceId = claimSourceId(node);
        emit(node, "jump", {target: loop.top}, node.raw.trim(), sourceId);
        emit(node, "endCondition", {}, node.raw.trim(), `${sourceId}/endwhile`);
        emit(node, "label", {target: loop.end}, node.raw.trim(), `${sourceId}/break`);
        // A loop that cannot end once entered: its condition reads nothing
        // the body changes, and nothing in the body leaves it.
        const body = nodes.slice(loop.at + 1, nodes.indexOf(node));
        const written = new Set<string>();
        let leaves = loop.reads === undefined;
        for (const inner of body) {
          if (inner.kind !== "command" || inner.name === undefined) continue;
          const innerArgs = argumentMap(inner);
          if (["break", "jump", "call", "return", "end", "choice", "input"].includes(inner.name) ||
              extensions.has(inner.name)) leaves = true;
          if (inner.name === "set") {
            const name = stringValue(innerArgs.get("name")) ?? setAssignment(inner)?.name;
            if (name !== undefined) written.add(name);
          } else if (inner.name === "add" || inner.name === "input" ||
              /^(?:list|table)\.(?:add|remove|clear|set)$/u.test(inner.name)) {
            // [list.add L x] and the rest change their list or table (the first word).
            const name = stringValue(innerArgs.get("name")) ?? stringValue(innerArgs.get("var")) ??
              stringValue(innerArgs.get("$0")) ?? inner.arguments?.[0]?.raw;
            if (name !== undefined) written.add(normalizeStoryName(name));
          }
        }
        const conditionSource = (loop.node.arguments ?? []).map((value) => value.raw).join(" ");
        const random = /\b(?:random|chance)\s*\(/u.test(conditionSource);
        if (!leaves && !random && !(loop.reads ?? []).some((name) => written.has(name)))
          diagnostics.push(withHint({...error("PXSTORY1293",
            (loop.reads ?? []).length === 0 ? "This loop's condition never changes, so once it starts it never ends"
              : `Nothing in this loop changes ${loop.reads!.join(" or ")}, so once it starts it never ends`,
            loop.node.span), severity: "warning"},
            "Change the condition's variables inside the loop with [set] or [add], or leave it with [break]"));
        break;
      }
      case "break":
      case "continue": {
        const loop = loops.at(-1);
        if (loop === undefined) {
          diagnostics.push(withHint(error("PXSTORY1292", `[${node.name}] is only allowed inside a [while] or [for] loop`,
            node.span), node.name === "break"
            ? "Use [jump label] to go elsewhere, or put [break] between [while <condition>] and [endwhile] (or [for item in list] and [endfor])"
            : "Put [continue] between [while <condition>] and [endwhile], or [for item in list] and [endfor]"));
          break;
        }
        emit(node, "jump", {target: node.name === "break" ? loop.end : loop.top});
        break;
      }
      case "voice":
      case "bgm":
      case "ambience":
      case "se": {
        const words: string[] = [];
        if (named("asset") !== undefined) words.push(named("asset")!);
        for (let index = 0; args.has(`$${index}`); index += 1) words.push(positional(index) ?? "");
        // [bgm opening then theme]: the first plays once, the last loops.
        const tracks = node.name === "bgm" && words.length > 1 ? storyMusicTracks(words, "bgm")
          : words.length === 0 ? [] : [words[0]!];
        if (isStoryMusicProblem(tracks)) {
          diagnostics.push(withHint(error(tracks.code, tracks.message, node.span), tracks.hint));
          break;
        }
        const asset = tracks[0];
        const fade = named("fade");
        const loop = named("loop");
        const volume = named("volume");
        const channel = named("channel");
        const loopProblem = storyLoopPointsProblem(named("loop-start"), named("loop-end"), loop,
          `${node.name} ${tracks.join(" then ")}`);
        if (loopProblem !== undefined) {
          diagnostics.push(withHint({...error(loopProblem.code, loopProblem.message,
            args.get("loop-start")?.span ?? args.get("loop-end")?.span ?? node.span),
          ...(loopProblem.severity === undefined ? {} : {severity: loopProblem.severity})}, loopProblem.hint));
          if (loopProblem.severity === undefined) break;
        }
        // A numbered sound effect channel may loop and fade in like ambience.
        const durable = node.name === "bgm" || node.name === "ambience" ||
          (node.name === "se" && channel !== undefined);
        if (asset === undefined) diagnostics.push(error("PXSTORY1124", `${node.name} requires a resource`, node.span));
        else if (channel !== undefined && !validSoundChannel(channel))
          diagnostics.push(error("PXSTORY1177", "se channel must be an integer from 1 to 64", node.span));
        else if (volume !== undefined && !validPlaybackVolume(volume))
          diagnostics.push(error("PXSTORY1140", `${node.name} volume must be a number from 0 to 100`, node.span));
        else if (fade !== undefined && (!durable || !validAudioDuration(fade)))
          diagnostics.push(error("PXSTORY1146", `${node.name} fade must be a nonnegative duration of at most 2147483647ms; voice and se without channel= do not support fade`, node.span));
        else if (loop !== undefined && (!durable || (loop !== "true" && loop !== "false")))
          diagnostics.push(error("PXSTORY1147", `${node.name} loop must be true or false; voice and se without channel= do not support loop`, node.span));
        else {
          const category = node.name === "bgm" || node.name === "ambience" || node.name === "voice"
            ? node.name : "se";
          const resolved = tracks.map((track) => resolveResource(node, track, category));
          const undecodable = resolved.find((path) => path !== undefined && !playerDecodesAudio(path));
          if (undecodable !== undefined)
            diagnostics.push(error("PXSTORY1178",
              `The Player cannot play ${undecodable}: ${node.name} plays ${playerAudioExtensions.join(", ")} files`,
              node.span, "Convert it, for example to .ogg or .flac, and name the converted file"));
          else if (resolved.every((path) => path !== undefined)) {
            emit(node, node.name === "se" ? "soundEffect" : node.name, {
              asset: resolved[0]!,
              ...(resolved.length > 1 ? {queue: JSON.stringify(resolved.slice(1))} : {}),
              ...(fade === undefined ? {} : {fade}),
              ...(loop === undefined ? {} : {loop}),
              ...(named("loop-start") === undefined ? {} : {loopStart: named("loop-start")!}),
              ...(named("loop-end") === undefined ? {} : {loopEnd: named("loop-end")!}),
              ...(volume === undefined ? {} : {volume}),
              ...(channel === undefined ? {} : {channel}),
            });
          }
        }
        break;
      }
      case "act": {
        // [act kei nod], [act window hop], [act bg shake-head loop=-1], and
        // [act image=cg1 float]: `bg` is the background, image= an [image]
        // layer. [act character=bg ...] still reaches a character aliased bg.
        const image = named("image");
        const alias = named("character") ?? (image === undefined ? positional(0) : undefined);
        const preset = named("preset") ??
          positional(named("character") === undefined && image === undefined ? 1 : 0);
        if (image !== undefined && named("character") !== undefined) {
          diagnostics.push(error("PXSTORY1175", "act takes a character or image=, not both", node.span));
          break;
        }
        if (image !== undefined && !identifierPattern.test(image)) {
          diagnostics.push(error("PXSTORY1174", "act image must be an [image] name", node.span));
          break;
        }
        if (alias === undefined && image === undefined) {
          diagnostics.push(error("PXSTORY1112",
            "act requires a character alias, window, bg, or image=<name>", node.span));
          break;
        }
        const background = image === undefined && alias === "bg" && named("character") === undefined;
        const time = named("duration");
        const action = actionArguments(node,
          image !== undefined ? {image} : background ? {image: "$bg"} : {character: alias!}, preset, {
          ...(named("size") === undefined ? {} : {size: named("size")!}),
          ...(time === undefined ? {} : {time}),
          ...(named("loop") === undefined ? {} : {loop: named("loop")!}),
          ...(named("ease") === undefined ? {} : {ease: named("ease")!}),
        });
        if (action === undefined) break;
        if (image !== undefined && !imageNames.has(image)) diagnostics.push({
          ...error("PXSTORY1176", `act image=${image} names no [image] in this Story; ` +
            "it plays only if another Story has shown that layer", node.span),
          severity: "warning",
        });
        emit(node, "actorAction", action);
        break;
      }
      case "se.stop": {
        const fade = named("duration") ?? positional(0);
        const channel = named("channel");
        if (fade !== undefined && !validAudioDuration(fade))
          diagnostics.push(error("PXSTORY1146", "se.stop fade must be a nonnegative duration of at most 2147483647ms", node.span));
        else if (channel !== undefined && !validSoundChannel(channel))
          diagnostics.push(error("PXSTORY1177", "se.stop channel must be an integer from 1 to 64", node.span));
        else emit(node, "stopSoundEffect", {
          ...(fade === undefined ? {} : {fade}),
          ...(channel === undefined ? {} : {channel}),
        });
        break;
      }
      case "voice.stop": emit(node, "stopVoice", {}); break;
      // Full-screen text: [nvl] collects lines on a page, [nvl.clear] starts
      // a new page and [adv] returns to the message window.
      case "nvl": emit(node, "textMode", {mode: "nvl"}); break;
      case "adv": emit(node, "textMode", {mode: "adv"}); break;
      case "nvl.clear": emit(node, "textMode", {mode: "clear"}); break;
      // [auto on speed=20 wait=2500ms lock=true] plays by itself until
      // [auto off]; lock=true also ignores the player (Artemis autoplay).
      case "auto": {
        const mode = named("mode") ?? positional(0);
        const speed = named("speed");
        const wait = named("wait");
        const lock = named("lock");
        if (mode !== "on" && mode !== "off")
          diagnostics.push(error("PXSTORY1156", "auto must be on or off", node.span));
        else if (mode === "off" && (speed ?? wait ?? lock) !== undefined)
          diagnostics.push(error("PXSTORY1156", "auto off takes no speed, wait or lock", node.span));
        else if (speed !== undefined && !(/^\d+$/u.test(speed) && Number(speed) <= 1000))
          diagnostics.push(error("PXSTORY1156", "auto speed must be 0 to 1000 ms per character", node.span));
        else if (wait !== undefined && (!validAudioDuration(wait) || (durationMilliseconds(wait) ?? 0) > 60_000))
          diagnostics.push(error("PXSTORY1156", "auto wait must be a duration of at most 60s", node.span));
        else if (lock !== undefined && lock !== "true" && lock !== "false")
          diagnostics.push(error("PXSTORY1156", "auto lock must be true or false", node.span));
        else emit(node, "autoMode", {mode,
          ...(speed === undefined ? {} : {speed}), ...(wait === undefined ? {} : {wait}),
          ...(lock === undefined ? {} : {lock})});
        break;
      }
      case "skip.stop": emit(node, "skipControl", {op: "stop"}); break;
      case "skip.disable": emit(node, "skipControl", {op: "disable"}); break;
      case "skip.enable": emit(node, "skipControl", {op: "enable"}); break;
      case "bgm.queue": {
        // [bgm.queue ending then credits]: plays after the current track's
        // pass; the last one loops.
        const words: string[] = [];
        if (named("asset") !== undefined) words.push(named("asset")!);
        for (let index = 0; args.has(`$${index}`); index += 1) words.push(positional(index) ?? "");
        const tracks = storyMusicTracks(words, "bgm.queue");
        if (isStoryMusicProblem(tracks)) {
          diagnostics.push(withHint(error(tracks.code, tracks.message, node.span), tracks.hint));
          break;
        }
        const loop = named("loop");
        const loopProblem = storyLoopPointsProblem(named("loop-start"), named("loop-end"), loop,
          `bgm.queue ${tracks.join(" then ")}`);
        if (loopProblem !== undefined) {
          diagnostics.push(withHint({...error(loopProblem.code, loopProblem.message, node.span),
            ...(loopProblem.severity === undefined ? {} : {severity: loopProblem.severity})}, loopProblem.hint));
          if (loopProblem.severity === undefined) break;
        }
        if (loop !== undefined && loop !== "true" && loop !== "false") {
          diagnostics.push(withHint(error("PXSTORY1147", "bgm.queue loop must be true or false", node.span),
            `[bgm.queue ${tracks.join(" then ")} loop=false]`));
          break;
        }
        const resolved = tracks.map((track) => resolveResource(node, track, "bgm"));
        const undecodable = resolved.find((path) => path !== undefined && !playerDecodesAudio(path));
        if (undecodable !== undefined) {
          diagnostics.push(error("PXSTORY1178", `The Player cannot play ${undecodable}: bgm.queue plays ${
            playerAudioExtensions.join(", ")} files`, node.span, "Convert it, for example to .ogg or .flac, and name the converted file"));
          break;
        }
        if (resolved.every((path) => path !== undefined)) emit(node, "musicControl", {op: "queue",
          queue: JSON.stringify(resolved),
          ...(loop === undefined ? {} : {loop}),
          ...(named("loop-start") === undefined ? {} : {loopStart: named("loop-start")!}),
          ...(named("loop-end") === undefined ? {} : {loopEnd: named("loop-end")!})});
        break;
      }
      case "bgm.queue.clear": emit(node, "musicControl", {op: "clear"}); break;
      case "bgm.pause": emit(node, "musicControl", {op: "pause"}); break;
      case "bgm.resume": emit(node, "musicControl", {op: "resume"}); break;
      case "bgm.next": {
        const fade = named("fade") ?? positional(0);
        if (fade !== undefined && !validAudioDuration(fade))
          diagnostics.push(withHint(error("PXSTORY1146", "bgm.next fade must be a time such as 2s", node.span),
            "[bgm.next fade=2s]"));
        else emit(node, "musicControl", {op: "next", ...(fade === undefined ? {} : {fade})});
        break;
      }
      case "bgm.stop":
      case "ambience.stop": {
        const fade = named("duration") ?? positional(0);
        if (fade !== undefined && !validAudioDuration(fade))
          diagnostics.push(error("PXSTORY1146", `${node.name} fade must be a nonnegative duration of at most 2147483647ms`, node.span));
        else emit(node, node.name === "bgm.stop" ? "stopBgm" : "stopAmbience", {
          ...(fade === undefined ? {} : {fade}),
        });
        break;
      }
      case "video": {
        const asset = named("asset") ?? positional(0);
        if (asset === undefined) diagnostics.push(error("PXSTORY1136", "video requires a resource", node.span));
        else {
          const resolved = resolveResource(node, asset, "video");
          if (resolved !== undefined) {
            const skippable = named("skippable");
            if (skippable !== undefined && skippable !== "true" && skippable !== "false") {
              diagnostics.push(error("PXSTORY1137", "video skippable must be true or false", node.span));
            } else {
              emit(node, "video", {
                asset: resolved,
                ...(skippable === undefined ? {} : {skippable}),
              });
            }
          }
        }
        break;
      }
      case "timeline": {
        const timeline = named("timeline") ?? positional(0);
        if (timeline === undefined) diagnostics.push(error("PXSTORY1125", "timeline requires a clip", node.span));
        else {
          const resolved = resolveResource(node, timeline);
          const awaitPlayback = named("await");
          const speed = named("speed");
          if (awaitPlayback !== undefined && awaitPlayback !== "true" && awaitPlayback !== "false")
            diagnostics.push(error("PXSTORY1147", "timeline await must be true or false", node.span));
          else if (speed !== undefined && (!positiveNumberPattern.test(speed) ||
              !Number.isFinite(Math.fround(Number(speed))) || Math.fround(Number(speed)) <= 0))
            diagnostics.push(error("PXSTORY1148", "timeline speed must be a positive finite playback rate", node.span));
          else if (resolved !== undefined) emit(node, "timeline", {
            timeline: resolved,
            ...(awaitPlayback === undefined ? {} : {await: awaitPlayback}),
            ...(speed === undefined ? {} : {speed}),
          });
        }
        break;
      }
      case "motion": {
        const asset = named("asset") ?? positional(0);
        if (asset === undefined) diagnostics.push(error("PXSTORY1220", "motion requires a .pxmotion resource", node.span));
        else {
          const resolved = resolveResource(node, asset);
          const awaitPlayback = named("await");
          const speed = named("speed");
          const source = canonicalResourceReference(
            context.resources?.[asset] ?? asset, context.resourceAssets ?? [],
          )?.source;
          if (source !== undefined && !source.endsWith(".pxmotion"))
            diagnostics.push(error("PXSTORY1221", "motion asset must be a .pxmotion resource", node.span));
          else if (awaitPlayback !== undefined && awaitPlayback !== "true" && awaitPlayback !== "false")
            diagnostics.push(error("PXSTORY1222", "motion await must be true or false", node.span));
          else if (speed !== undefined && (!positiveNumberPattern.test(speed) ||
              !Number.isFinite(Number(speed)) || Number(speed) <= 0 || Number(speed) > 16))
            diagnostics.push(error("PXSTORY1223", "motion speed must be between 0 and 16", node.span));
          else if (resolved !== undefined) emit(node, "timeline", {
            mode: "stage-motion", timeline: resolved,
            ...(awaitPlayback === undefined ? {} : {await: awaitPlayback}),
            ...(speed === undefined ? {} : {speed}),
          });
        }
        break;
      }
      case "motion.stop":
        emit(node, "timeline", {mode: "stage-motion-stop"});
        break;
      case "ui": emit(node, "ui", {route: named("route") ?? positional(0) ?? "", operation: named("operation") ?? "push"}); break;
      case "hud": {
        const visible = named("visible") ?? positional(0);
        // duration= (or time=) is the open/close fade (Artemis msgon/msgoff time).
        const time = named("duration") ?? positional(1);
        if (visible !== "true" && visible !== "false")
          diagnostics.push(error("PXSTORY1152", "hud visible must be true or false", node.span));
        else if (time !== undefined && (!validAudioDuration(time) ||
                 (durationMilliseconds(time) ?? 0) > 10_000))
          diagnostics.push(error("PXSTORY1153", "hud duration must be a duration of at most 10s", node.span));
        else emit(node, "hudVisibility", {visible, ...(time === undefined ? {} : {time})});
        break;
      }
      case "unlock": {
        const kind = named("kind") ?? positional(0);
        const id = named("id") ?? positional(1);
        if (kind === undefined || id === undefined) {
          diagnostics.push(error("PXSTORY1134", "unlock requires kind and id", node.span));
        } else if (!identifierPattern.test(kind) || !identifierPattern.test(id)) {
          diagnostics.push(error("PXSTORY1135", "unlock kind and id must be stable identifiers", node.span));
        } else {
          emit(node, "unlock", {kind, id});
        }
        break;
      }
      case "effect": {
        const value = named("value") ?? positional(0);
        // duration= is how long the effect takes to come in; `[effect none]`
        // removes a project Stage effect.
        const duration = named("duration") ?? positional(1);
        const params = effectParams();
        if (value === undefined || value.length === 0)
          diagnostics.push(error("PXSTORY1126", "effect requires a preset", node.span));
        else if (duration !== undefined && !validAudioDuration(duration))
          diagnostics.push(error("PXSTORY1283", "effect duration must be a non-negative number of ms or s", node.span));
        else if (value === "none" && (duration !== undefined || effectParameters.size > 0))
          diagnostics.push(error("PXSTORY1283", "[effect none] takes no duration or parameters", node.span));
        else if (params !== null)
          emit(node, "effect", {value, ...(duration === undefined ? {} : {duration}), ...params});
        break;
      }
      case "tone": {
        // A whole-screen tone (Artemis colortone), lowered to the effect
        // operation: a look, or a colour of the author's own (color=).
        const mode = named("mode") ?? positional(0);
        const color = named("color");
        const amount = named("amount");
        const duration = named("duration") ?? (mode === undefined ? positional(0) : positional(1));
        if (mode === undefined && color === undefined)
          diagnostics.push(withHint(error("PXSTORY1142", "[tone] needs a look or a colour", node.span),
            "[tone evening], [tone night] or [tone color=#FFB070]"));
        else if (mode !== undefined && !storyToneLooks.includes(mode)) {
          const meant = mode === "off" || mode === "clear" ? "none" : closestName(mode, storyToneLooks, 3);
          diagnostics.push(withHint(error("PXSTORY1142", `tone is ${storyToneLooks.join(", ")}, not ${mode}`, node.span),
            meant === undefined ? `[tone evening], or [tone color=#FFB070] for a colour of your own`
              : storyLineWith("tone", node.arguments, {replace: {$0: meant}})));
        } else if (color !== undefined && (mode !== undefined || !hexColorPattern.test(color)))
          diagnostics.push(withHint(error("PXSTORY1436", mode !== undefined
            ? `tone ${mode} has its own colour; color= is for a tone of your own` : "tone color must be #RRGGBB", node.span),
            mode !== undefined ? `[tone ${mode}], or [tone color=${color}]` : "[tone color=#FFB070]"));
        else if (amount !== undefined && !unitNumber(amount))
          diagnostics.push(withHint(error("PXSTORY1436", "tone amount is from 0 to 1", args.get("amount")?.span ?? node.span),
            storyLineWith("tone", node.arguments, {set: {amount: "0.5"}})));
        else if (!dressingDuration(node, duration)) break;
        else emit(node, "effect", {value: "tone", ...(mode === undefined ? {} : {mode}),
          ...(color === undefined ? {} : {color: color.replace(/^#/u, "")}),
          ...(amount === undefined ? {} : {amount}), ...(duration === undefined ? {} : {duration})});
        break;
      }
      case "particles": {
        // [particles snow amount=heavy wind=-1 layer=back]; [particles none].
        const kind = named("kind") ?? positional(0);
        const amount = named("amount");
        const wind = named("wind");
        const layer = named("layer");
        const duration = named("duration") ?? positional(1);
        const kinds = [...storyParticleKinds, "none"];
        if (kind === undefined || !kinds.includes(kind)) {
          const meant = kind === undefined ? undefined : kind === "off" || kind === "stop" ? "none"
            : storyParticleSynonyms[kind] ?? closestName(kind, kinds, 3);
          diagnostics.push(withHint(error("PXSTORY1434", kind === undefined ? "[particles] needs what falls or floats"
            : `particles are ${kinds.join(", ")}, not ${kind}`, node.span),
            meant === undefined ? "[particles snow], [particles rain] or [particles none]"
              : storyLineWith("particles", node.arguments, {replace: {$0: meant}})));
        } else if (amount !== undefined && !(amount in storyParticleAmounts))
          diagnostics.push(withHint(error("PXSTORY1435", `particles amount is light, normal or heavy, not ${amount}`,
            args.get("amount")?.span ?? node.span), storyLineWith("particles", node.arguments, {set: {amount: "heavy"}})));
        else if (wind !== undefined && (!signedNumberPattern.test(wind) || Math.abs(Number(wind)) > 3))
          diagnostics.push(withHint(error("PXSTORY1435", "particles wind is a number from -3 (to the left) to 3 (to the right)",
            args.get("wind")?.span ?? node.span), storyLineWith("particles", node.arguments, {set: {wind: "1"}})));
        else if (layer !== undefined && layer !== "front" && layer !== "back")
          diagnostics.push(withHint(error("PXSTORY1435", `particles layer is front (before the characters) or back, not ${layer}`,
            args.get("layer")?.span ?? node.span), storyLineWith("particles", node.arguments, {set: {layer: "back"}})));
        else if (kind === "none" && (amount !== undefined || wind !== undefined))
          diagnostics.push(withHint(error("PXSTORY1435", "[particles none] takes only layer= and duration=", node.span),
            "[particles none]"));
        else if (dressingDuration(node, duration)) emit(node, "timeline", {mode: "particles", value: kind,
          ...(amount === undefined ? {} : {amount: String(storyParticleAmounts[amount])}),
          ...(wind === undefined ? {} : {wind}), ...(layer === undefined ? {} : {layer}),
          ...(duration === undefined ? {} : {duration})});
        break;
      }
      case "mask": {
        // [mask vignette]; [mask image=keyhole_mask]; [mask none].
        const written = named("kind") ?? positional(0);
        const image = named("image");
        const amount = named("amount");
        const duration = named("duration") ?? positional(written === undefined ? 0 : 1);
        const kinds = [...storyMaskKinds, "none"];
        if (written === undefined && image === undefined)
          diagnostics.push(withHint(error("PXSTORY1437", "[mask] needs a shape or an image", node.span),
            "[mask vignette], [mask scope] or [mask image=mask_heart]"));
        else if (written !== undefined && (!kinds.includes(written) || image !== undefined)) {
          const meant = written === "off" ? "none" : closestName(written, kinds, 3);
          diagnostics.push(withHint(error("PXSTORY1437", image !== undefined
            ? `a mask is a shape (${storyMaskKinds.join(", ")}) or an image=, not both`
            : `mask is ${kinds.join(", ")} or image=, not ${written}`, node.span),
            image !== undefined ? `[mask image=${image}]` : meant === undefined ? "[mask vignette]"
              : storyLineWith("mask", node.arguments, {replace: {$0: meant}})));
        } else if (amount !== undefined && !unitNumber(amount))
          diagnostics.push(withHint(error("PXSTORY1437", "mask amount is from 0 to 1", args.get("amount")?.span ?? node.span),
            storyLineWith("mask", node.arguments, {set: {amount: "0.6"}})));
        else if (dressingDuration(node, duration)) {
          const resolved = image === undefined ? undefined : resolveResource(node, image, "bg");
          if (image === undefined || resolved !== undefined) emit(node, "timeline", {mode: "mask",
            value: written ?? "image", ...(resolved === undefined ? {} : {image: resolved}),
            ...(amount === undefined ? {} : {amount}), ...(duration === undefined ? {} : {duration})});
        }
        break;
      }
      case "letterbox":
      case "curtain": {
        // [letterbox on size=0.1]; [curtain on color=#FFFFFF 2s]; ... off.
        const mode = named("mode") ?? positional(0);
        const size = node.name === "letterbox" ? named("size") : undefined;
        const color = named("color");
        const duration = named("duration") ?? positional(1);
        if (mode !== "on" && mode !== "off") {
          const meant = mode === undefined ? "on" : /^(?:none|false|no|hide|out)$/iu.test(mode) ? "off" : "on";
          diagnostics.push(withHint(error("PXSTORY1438", `${node.name} is on or off${mode === undefined ? "" : `, not ${mode}`}`,
            node.span), mode === undefined ? `[${node.name} on]` : storyLineWith(node.name, node.arguments, {replace: {$0: meant}})));
        } else if (size !== undefined && (!positiveNumberPattern.test(size) || Number(size) > 0.4))
          diagnostics.push(withHint(error("PXSTORY1438", "letterbox size is each bar's height, a fraction of the screen from 0 to 0.4",
            args.get("size")?.span ?? node.span), storyLineWith("letterbox", node.arguments, {set: {size: "0.12"}})));
        else if (color !== undefined && !hexColorPattern.test(color))
          diagnostics.push(withHint(error("PXSTORY1441", `${node.name} color must be #RRGGBB`, args.get("color")?.span ?? node.span),
            storyLineWith(node.name, node.arguments, {set: {color: "#000000"}})));
        else if (dressingDuration(node, duration)) emit(node, "timeline", {mode: node.name, value: mode,
          ...(size === undefined ? {} : {size}), ...(color === undefined ? {} : {color: color.replace(/^#/u, "")}),
          ...(duration === undefined ? {} : {duration})});
        break;
      }
      case "caption": {
        // [caption 三年前 · 東京]: a place or time card; style=subtitle for
        // song or voice subtitles; [caption none] clears it.
        const words: string[] = [];
        for (let index = 0; positional(index) !== undefined; index += 1) words.push(positional(index)!);
        const text = named("text") ?? (words.length > 0 ? words.join(" ") : undefined);
        const style = named("style");
        const at = named("at");
        const duration = named("duration");
        if (text === undefined || text.length === 0)
          diagnostics.push(withHint(error("PXSTORY1439", "[caption] needs its words", node.span),
            "[caption 三年前 · 東京], or [caption none] to clear it"));
        else if (style !== undefined && style !== "place" && style !== "subtitle")
          diagnostics.push(withHint(error("PXSTORY1439", `caption style is place or subtitle, not ${style}`,
            args.get("style")?.span ?? node.span), storyLineWith("caption", node.arguments, {set: {style: "subtitle"}})));
        else if (at !== undefined && !storyCaptionPlaces.includes(at))
          diagnostics.push(withHint(error("PXSTORY1439", `caption at= is ${storyCaptionPlaces.join(", ")}, not ${at}`,
            args.get("at")?.span ?? node.span), storyLineWith("caption", node.arguments,
              {set: {at: closestName(at, storyCaptionPlaces, 4) ?? "top"}})));
        else if (text === "none" && (style !== undefined || at !== undefined || duration !== undefined))
          diagnostics.push(withHint(error("PXSTORY1439", "[caption none] takes nothing else", node.span), "[caption none]"));
        else if (dressingDuration(node, duration)) {
          // Filled in as a dialogue line is: inline tags checked, [if] and
          // {name} values written for the Player.
          const shown = text === "none" ? undefined : shownText(node, text);
          if (text === "none" || shown !== undefined)
            emit(node, "timeline", {mode: "caption", ...(shown === undefined ? {} : {text: shown.text, ...shown.args}),
              ...(style === undefined ? {} : {style}), ...(at === undefined ? {} : {at}),
              ...(duration === undefined ? {} : {hold: duration})});
        }
        break;
      }
      case "notice": {
        // [notice 獲得了鑰匙]: a short HUD notice on notice.text, filled in
        // as a line is ([if], {name}, its translation).
        const words: string[] = [];
        for (let index = 0; positional(index) !== undefined; index += 1) words.push(positional(index)!);
        const text = named("text") ?? (words.length > 0 ? words.join(" ") : undefined);
        const duration = named("duration");
        if (text === undefined || text.length === 0)
          diagnostics.push(withHint(error("PXSTORY1443", "[notice] needs its words", node.span),
            "[notice 獲得了鑰匙]"));
        else if (dressingDuration(node, duration)) {
          const shown = shownText(node, text);
          if (shown !== undefined)
            emit(node, "ui", {operation: "notice", text: shown.text, ...shown.args,
              ...(duration === undefined ? {} : {duration})});
        }
        break;
      }
      case "flash": {
        // A coloured screen flash (Artemis `flash`), lowered to the effect operation.
        const color = named("color") ?? "ffffff";
        const alpha = named("alpha") ?? "1";
        const duration = named("duration") ?? positional(0) ?? "200ms";
        const loop = named("loop") ?? "1";
        if (!/^#?[0-9a-fA-F]{6}$/u.test(color))
          diagnostics.push(error("PXSTORY1141", "flash color must be six hex digits", node.span));
        else if (!/^(?:0(?:\.\d+)?|1(?:\.0+)?)$/u.test(alpha))
          diagnostics.push(error("PXSTORY1141", "flash alpha must be a number from 0 to 1", node.span));
        else if (!validAudioDuration(duration))
          diagnostics.push(error("PXSTORY1141", "flash duration must be a nonnegative duration", node.span));
        else if (!/^[1-9]\d?$/u.test(loop))
          diagnostics.push(error("PXSTORY1141", "flash loop must be a whole number from 1 to 99", node.span));
        else emit(node, "effect", {value: "flash", color: color.replace(/^#/u, ""), alpha, duration, loop});
        break;
      }
      case "shake": {
        const duration = named("duration") ?? positional(0);
        const amplitude = named("amplitude") ?? positional(1);
        const target = named("target");
        // dir= switches to the Artemis quake: `count` swings, each 0.85x the last.
        const dir = named("dir");
        const count = named("count");
        if (duration === undefined) diagnostics.push(error("PXSTORY1138", "shake requires a duration", node.span));
        else if (target !== undefined && target !== "stage" && target !== "window")
          diagnostics.push(error("PXSTORY1139", "shake target must be stage or window", node.span));
        else if (dir !== undefined && dir !== "h" && dir !== "v" && dir !== "r")
          diagnostics.push(error("PXSTORY1154", "shake dir must be h, v or r", node.span));
        else if (count !== undefined && (dir === undefined || !/^[1-9][0-9]?$|^100$/u.test(count)))
          diagnostics.push(error("PXSTORY1154", "shake count needs dir= and must be 1 to 100", node.span));
        else emit(node, "shake", {
          duration,
          ...(amplitude === undefined ? {} : {amplitude}),
          ...(target === undefined || target === "stage" ? {} : {target}),
          ...(dir === undefined ? {} : {dir}),
          ...(count === undefined ? {} : {count}),
        });
        break;
      }
      case "camera": {
        // [camera push-in hero] plays a named move; [camera x=120 zoom=1.2
        // focus=bg blur=0.6] moves by values; any other word is a preset.
        // A bare time first is how long ([camera 300ms zoom=1.2]), as after a move.
        const leadingTime = named("move") === undefined && named("value") === undefined &&
          positional(0) !== undefined && /^\d|^\.\d/u.test(positional(0)!) && validAudioDuration(positional(0)!)
          ? positional(0) : undefined;
        const first = named("move") ?? named("value") ?? (leadingTime === undefined ? positional(0) : undefined);
        const move = named("move") ?? (first !== undefined &&
          (storyCameraMoves as readonly string[]).includes(first) ? first : undefined);
        const value = move === undefined ? first : undefined;
        const x = named("x");
        const y = named("y");
        const zoom = named("zoom");
        const rotate = named("rotate");
        const focus = named("focus");
        const blur = named("blur");
        const sway = named("sway");
        // After a move's name: who it is about and how long, in either order
        // ([camera rack-focus bg 1s], [camera pan-left 2s]).
        const afterMove = move === undefined || named("move") !== undefined ? [] : [1, 2, 3]
          .map((index) => positional(index)).filter((word): word is string => word !== undefined);
        const isTime = (word: string) => /^\d|^\.\d/u.test(word) && validAudioDuration(word);
        const movedFor = afterMove.filter(isTime);
        const movedWho = afterMove.filter((word) => !isTime(word));
        const duration = named("duration") ?? leadingTime ?? movedFor[0];
        if (leadingTime !== undefined && named("duration") !== undefined) {
          diagnostics.push(withHint(error("PXSTORY1446", "camera takes one how long", node.span),
            `Keep one: [camera ${leadingTime} zoom=1.2]`));
          break;
        }
        const ease = named("ease");
        const wait = named("wait");
        const hasCoordinates = [x, y, zoom, rotate, focus, blur, sway].some((part) => part !== undefined);
        const finite = (text: string) =>
          /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/u.test(text) && Number.isFinite(Number(text));
        const timing = (): Record<string, string> | undefined => {
          if (duration !== undefined && !validAudioDuration(duration)) {
            diagnostics.push(error("PXSTORY1222", "camera duration must be a non-negative number of ms or s", node.span));
            return undefined;
          }
          if (wait !== undefined && wait !== "true" && wait !== "false") {
            diagnostics.push(error("PXSTORY1223", "camera wait must be true or false", node.span));
            return undefined;
          }
          return {...(duration === undefined ? {} : {duration}), ...(ease === undefined ? {} : {ease}),
            ...(wait === undefined ? {} : {wait})};
        };
        if (named("move") !== undefined && !(storyCameraMoves as readonly string[]).includes(named("move")!)) {
          diagnostics.push(withHint(error("PXSTORY1444", `${named("move")} is not a camera move`, node.span),
            `Use one of ${storyCameraMoves.join(", ")}: [camera push-in hero]`));
        } else if (move !== undefined) {
          if (hasCoordinates || named("value") !== undefined) {
            diagnostics.push(withHint(error("PXSTORY1455", `camera ${move} cannot be combined with x, y, zoom, rotate, focus, ` +
              "blur or sway", node.span), `Write the move alone ([camera ${move}]), or the values alone in another [camera]`));
            break;
          }
          const amount = named("amount");
          if (amount !== undefined && (!finite(amount) || Number(amount) < 0 || Number(amount) > 4)) {
            diagnostics.push(error("PXSTORY1445", "camera amount must be a number from 0 to 4 (1 is the stock size)", node.span));
            break;
          }
          if (movedFor.length > 1 || movedWho.length > 1 || (movedFor.length > 0 && named("duration") !== undefined) ||
            (movedWho.length > 0 && (named("target") !== undefined || named("image") !== undefined))) {
            diagnostics.push(withHint(error("PXSTORY1446", `camera ${move} takes one who and one how long`, node.span),
              `[camera ${move} hero 1s]`));
            break;
          }
          const target = stageTarget(node, named("target") ?? movedWho[0], named("image"));
          if (target === null) break;
          if (move === "rack-focus" && target === undefined) {
            diagnostics.push(withHint(error("PXSTORY1446", "rack-focus needs who to focus on", node.span),
              "Name a character, bg or image=<name>: [camera rack-focus bg]"));
            break;
          }
          const times = timing();
          if (times === undefined) break;
          emit(node, "camera", {move, ...(target === undefined ? {} : {target}),
            ...(amount === undefined ? {} : {amount}), ...times});
        } else if (named("target") !== undefined || named("amount") !== undefined) {
          diagnostics.push(withHint(error("PXSTORY1446", `camera ${named("target") !== undefined ? "target" : "amount"}= ` +
            "goes with a named move", node.span),
          named("target") !== undefined ? `[camera push-in ${named("target")}], or focus=${named("target")} to focus on them`
            : "[camera push-in amount=0.5]"));
        } else if (value !== undefined && hasCoordinates)
          diagnostics.push(withHint(error("PXSTORY1455", `camera ${value} is a preset, which cannot be combined with x, y, ` +
            "zoom, rotate, focus, blur or sway", node.span), `Write the preset alone ([camera ${value}]), or the values ` +
            "alone: [camera zoom=1.2 300ms]"));
        else if (value !== undefined && value.length > 0) emit(node, "camera", {value});
        else if (!hasCoordinates && named("image") === undefined)
          diagnostics.push(withHint(error("PXSTORY1127", "camera requires a move, a preset or x, y, zoom, rotate, focus, " +
            "blur or sway", node.span), "[camera push-in], [camera zoom=1.2] or [camera focus=bg blur=0.6]"));
        else if ([x, y].some((coordinate) => coordinate !== undefined && !finite(coordinate)) ||
          (zoom !== undefined && (!positiveNumberPattern.test(zoom) || Number(zoom) <= 0 || !Number.isFinite(Number(zoom)))))
          diagnostics.push(error("PXSTORY1221", "camera x and y must be finite numbers; zoom must be positive", node.span));
        else if (rotate !== undefined && (!finite(rotate) || Math.abs(Number(rotate)) > 360))
          diagnostics.push(error("PXSTORY1447", "camera rotate must be degrees from -360 to 360", node.span));
        else if ([blur, sway].some((part) => part !== undefined && !unitNumber(part)))
          diagnostics.push(withHint(error("PXSTORY1447", "camera blur and sway must be numbers from 0 to 1", node.span),
            "0 is off, 1 the most: [camera blur=0.6]"));
        else {
          // focus= is a depth (a number or far, back, stage, near) or who
          // to focus on (their depth when the camera moves).
          // image=<name> focuses on an [image] layer.
          const focusDepth = focus === undefined ? undefined : depthValue(focus);
          if (focus !== undefined && focusDepth !== undefined && named("image") !== undefined) {
            diagnostics.push(withHint(error("PXSTORY1446", "camera takes focus= or image=, not both", node.span),
              "Keep one: [camera focus=bg blur=0.6] or [camera image=sign blur=0.6]"));
            break;
          }
          const focusTarget = focusDepth !== undefined ? undefined
            : stageTarget(node, focus, named("image"));
          if (focusTarget === null) break;
          const times = timing();
          if (times === undefined) break;
          emit(node, "camera", {
            ...(x === undefined ? {} : {x}), ...(y === undefined ? {} : {y}),
            ...(zoom === undefined ? {} : {zoom}), ...(rotate === undefined ? {} : {rotate}),
            ...(focusDepth === undefined ? {} : {focus: String(focusDepth)}),
            ...(focusTarget === undefined ? {} : {target: focusTarget}),
            ...(blur === undefined ? {} : {blur}), ...(sway === undefined ? {} : {sway}),
            ...times,
          });
        }
        break;
      }
      case "depth": {
        // [depth bg far], [depth hero near 600ms], [depth image=sign 2],
        // [depth particles back]: how far from the camera a target stands.
        const image = named("image");
        const rawTarget = named("target") ?? (image === undefined ? positional(0) : undefined);
        const rawValue = named("value") ?? positional(image === undefined && named("target") === undefined ? 1 : 0);
        // [depth far]: the one word is how far, not who.
        const onlyDistance = named("target") === undefined && image === undefined && rawTarget !== undefined &&
          positional(1) === undefined && named("value") === undefined && depthValue(rawTarget) !== undefined;
        const target = onlyDistance ? undefined : stageTarget(node, rawTarget, image);
        if (target === null) break;
        if (target === undefined) {
          diagnostics.push(withHint(error("PXSTORY1448", "depth needs who it places", node.span),
            "Name a character, bg, particles or image=<name>: [depth bg far]"));
          break;
        }
        const depth = rawValue === undefined ? undefined : depthValue(rawValue);
        if (depth === undefined) {
          diagnostics.push(withHint(error("PXSTORY1449", rawValue === undefined ? "depth needs how far"
            : `${rawValue} is not a depth`, node.span),
          `Write far, back, stage, near, or a number from ${storyDepthRange.min} to ${storyDepthRange.max}: [depth bg far]`));
          break;
        }
        const duration = named("duration") ?? positional(image === undefined && named("target") === undefined ? 2 : 1);
        const wait = named("wait");
        if (duration !== undefined && !validAudioDuration(duration)) {
          diagnostics.push(error("PXSTORY1222", "depth duration must be a non-negative number of ms or s", node.span));
          break;
        }
        if (wait !== undefined && wait !== "true" && wait !== "false") {
          diagnostics.push(error("PXSTORY1223", "depth wait must be true or false", node.span));
          break;
        }
        emit(node, "timeline", {mode: "depth", target, value: String(depth),
          ...(duration === undefined ? {} : {duration}),
          ...(named("ease") === undefined ? {} : {ease: named("ease")!}),
          ...(wait === undefined ? {} : {wait})});
        break;
      }
      default: {
        const descriptor = extensions.get(node.name);
        if (descriptor === undefined) {
          const suggestion = closestName(node.name, [...builtinStoryCommands, ...extensions.keys(), ...macroNames], 2);
          diagnostics.push(withHint(error("PXSTORY1199", `Unknown Story command: ${node.name}`, node.span),
            suggestion !== undefined ? `Did you mean [${suggestion}]?`
              : "docs/story-reference.md lists every command"));
          break;
        }
        // `[command ... -> name]`: the variable the handler's result goes to.
        const written = node.arguments ?? [];
        const arrow = written.findIndex((argument) => argument.name === undefined && argument.raw === "->");
        const resultWritten = arrow < 0 ? undefined : written[arrow + 1];
        const result = resultWritten === undefined || resultWritten.name !== undefined
          ? undefined : normalizeStoryName(resultWritten.raw);
        const resultVariable = result === undefined ? undefined : variables.get(result);
        let resultValid = true;
        if (arrow >= 0 && result === undefined) {
          diagnostics.push(withHint(error("PXSTORY1207", "-> needs the variable the result goes to", node.span),
            `[${descriptor.id} ... -> name]`));
          resultValid = false;
        } else if (result !== undefined && descriptor.result === undefined) {
          diagnostics.push(withHint(error("PXSTORY1208", `[${descriptor.id}] gives no result for -> ${result}`,
            resultWritten!.span), `Leave out -> ${result}; a command gives one when its manifest declares "result"`));
          resultValid = false;
        } else if (result !== undefined && game !== undefined && resultVariable === undefined) {
          diagnostics.push(withHint(error("PXSTORY1122", `Unknown game variable: ${result}`,
            resultWritten!.span), localElsewhere(result) ?? variableHint(result)));
          resultValid = false;
        } else if (resultVariable?.role === "loop") {
          diagnostics.push(withHint(error("PXSTORY1312", `${result} is the [for] loop's variable; it takes each item in turn`,
            resultWritten!.span), `Put the result in another variable: -> ${result}_result`));
          resultValid = false;
        } else if (resultVariable !== undefined && descriptor.result !== undefined &&
                   !typeFits(resultVariable.type, descriptor.result)) {
          diagnostics.push(withHint(error("PXSTORY1123", `[${descriptor.id}] gives ${descriptor.result}, but ${
            result} is ${resultVariable.type}`, resultWritten!.span),
            `Put the result in a ${descriptor.result} variable`));
          resultValid = false;
        }
        const normalized = normalizeExtensionArguments(node, descriptor, diagnostics);
        if (normalized !== undefined) {
          let labelsValid = true;
          for (const parameter of descriptor.parameters) {
            const value = normalized[parameter.name];
            // A label parameter (editorHint "target") names a label of the Story.
            if (parameter.editorHint === "target" && typeof value === "string") {
              const label = normalizeStoryName(value);
              if (!labels.has(label) && !labelAliases.has(label)) {
                diagnostics.push(withHint(error("PXSTORY1209", `[${descriptor.id}] ${parameter.name}: the Story has no label ${value}`,
                  argumentMap(node).get(parameter.name)?.span ?? node.span), labelHint(label)));
                labelsValid = false;
              } else normalized[parameter.name] = label;
            }
            if (parameter.type !== "resource" || value === undefined) continue;
            const collected = collectStructuredResource(node, value);
            if (collected !== undefined) normalized[parameter.name] = collected;
          }
          if (labelsValid && resultValid)
            emit(node, "customNode", {type: descriptor.id, value: canonicalJson(normalized, false).trim(),
              ...(result === undefined ? {} : {result,
                ...(resultVariable === undefined ? {} : {resultType: resultVariable.type, resultScope: resultVariable.scope})})});
        }
      }
    }
  }

  for (const loop of loops)
    diagnostics.push(withHint(error("PXSTORY1290", `[${loop.kind}] is missing its [end${loop.kind}]`, loop.node.span),
      `Add [end${loop.kind}] after the lines the loop repeats`));

  if (pendingAuthoredSourceId !== undefined) {
    diagnostics.push(error(
      "PXSTORY1213",
      `Story id ${pendingAuthoredSourceId} is not followed by an observable operation`,
    ));
  }

  if (macroOrigins.size > 0) {
    for (const [index, diagnostic] of diagnostics.entries()) {
      const origin = diagnostic.span === undefined ? undefined : macroOrigins.get(diagnostic.span);
      if (origin === undefined || diagnostic.details?.startsWith("in macro ")) continue;
      diagnostics[index] = {...diagnostic, details: [`in macro ${origin}`, diagnostic.details]
        .filter((part) => part !== undefined).join(": ")};
    }
  }

  const seenSourceIds = new Set<string>();
  for (const operation of operations) {
    if (seenSourceIds.has(operation.sourceId))
      diagnostics.push(error("PXSTORY1219", `Story source id is used by more than one operation: ${operation.sourceId}`));
    seenSourceIds.add(operation.sourceId);
  }
  const valid = !diagnostics.some((item) => item.severity === "error");
  const locations = [...resourceLocations].map(([source, span]) => ({source, span}));
  // Every diagnostic with a hint, and with the names the author wrote (diagnostic-hints.ts).
  diagnostics.splice(0, diagnostics.length, ...authorDiagnostics(diagnostics, context.authorNames));
  if (!valid) return {resourceDependencies: [...resourceDependencies].sort(),
    resourceLocations: locations, diagnostics, valid: false};
  return {
    runtimeIr: {format: "PrismatiXRuntimeIR", schemaRevision: 1, documentId: context.documentId, committedRevision: context.committedRevision ?? 0, operations},
    sourceMap: {format: "PrismatiXSourceMap", schemaRevision: 1, documentId: context.documentId, mappings},
    resourceDependencies: [...resourceDependencies].sort(),
    resourceLocations: locations,
    diagnostics,
    valid: true,
  };
}

// Every built-in command name; storyCommandSchema (story-command-schema.ts)
// describes each one and the schema tests keep the two in step.
/** What the Player's audio decoders (SDL_mixer: WAV, Vorbis, Opus, FLAC,
 * MP3, AIFF, VOC, AU) read. AAC/M4A, WMA and MIDI are not among them. */
const playerAudioExtensions = [".ogg", ".opus", ".flac", ".mp3", ".wav", ".aiff", ".aif", ".voc", ".au"];
/** A cataloged asset identity has no extension and is not judged here. */
function playerDecodesAudio(reference: string): boolean {
  const dot = reference.lastIndexOf(".");
  return dot <= reference.lastIndexOf("/") || playerAudioExtensions.includes(reference.slice(dot).toLowerCase());
}

const builtinStoryCommands = ["id", "chapter", "say", "narrate", "bg", "image", "image.hide", "transition", "transition.default", "arrange", "direction", "show", "move", "hide", "choice", "choice.wait", "jump", "call", "return", "end", "wait", "set", "add", "if", "elseif", "else", "endif", "voice", "bgm", "bgm.stop", "bgm.queue", "bgm.queue.clear", "bgm.next", "bgm.pause", "bgm.resume", "se", "ambience", "ambience.stop", "video", "timeline", "motion", "motion.stop", "ui", "notice", "hud", "unlock", "effect", "flash", "tone", "particles", "mask", "letterbox", "curtain", "caption", "shake", "camera", "act", "se.stop", "voice.stop", "nvl", "adv", "nvl.clear", "auto", "skip.stop", "skip.disable", "skip.enable", "macro", "endmacro", "endchoice", "var", "face", "credits", "endcredits", "input", "while", "depth", "perform", "endwhile", "break", "continue",
  "list.add", "list.remove", "list.clear", "table.set", "table.add", "table.remove", "table.clear", "for", "endfor",
  "local"];
