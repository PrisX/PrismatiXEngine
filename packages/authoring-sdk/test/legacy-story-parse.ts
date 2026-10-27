// parseStory as it was before it read the Story syntax blocks
// (story-syntax-parse.ts), frozen here as the reference the new one must
// equal node for node and diagnostic for diagnostic (story-syntax.test.ts).
// Do not change it to follow the grammar; change story-syntax.test.ts.

import {fnv1a64 as stableId} from "../src/fnv1a64.js";
import type {AuthoringDiagnostic, JsonValue, SourceSpan, StoryArgument, StoryDocument,
  StoryNode} from "../src/types.js";

const maximumStoryBytes = 16 * 1024 * 1024;
const identifierPattern = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;

interface SourceLine {
  readonly text: string;
  readonly line: number;
  /** Legacy UTF-16 index remains part of generated operation identities. */
  readonly offset: number;
  readonly byteOffset: number;
}

function sourceLines(text: string): SourceLine[] {
  const result: SourceLine[] = [];
  let offset = 0;
  let byteOffset = 0;
  let line = 1;
  while (offset < text.length) {
    const newline = text.indexOf("\n", offset);
    const end = newline < 0 ? text.length : newline;
    const raw = text.slice(offset, end).replace(/\r$/u, "");
    result.push({text: raw, line, offset, byteOffset});
    if (newline < 0) break;
    byteOffset += Buffer.byteLength(text.slice(offset, newline + 1), "utf8");
    offset = newline + 1;
    line += 1;
  }
  if (text.length === 0 || text.endsWith("\n"))
    result.push({text: "", line, offset: text.length, byteOffset});
  return result;
}

function span(path: string, line: SourceLine, startColumn: number, endColumn: number): SourceSpan {
  const byteAt = (column: number) => line.byteOffset +
    Buffer.byteLength(line.text.slice(0, column - 1), "utf8");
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
interface Token {
  readonly raw: string;
  readonly start: number;
  readonly end: number;
}

function tokenizeCommand(value: string): {tokens: Token[]; error?: string} {
  const tokens: Token[] = [];
  let index = 0;
  while (index < value.length) {
    while (index < value.length && /[ \t\r\n]/u.test(value[index]!)) index += 1;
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
      } else if (/[ \t\r\n]/u.test(character) && squareDepth === 0 && objectDepth === 0) {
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

function parseArguments(path: string, line: SourceLine, tokens: readonly Token[],
  diagnostics: AuthoringDiagnostic[], argumentBaseColumn: number,
  namedArguments = true): StoryArgument[] {
  const seenNames = new Set<string>();
  return tokens.map((token) => {
    // `if` is an expression, not a command's name=value argument list.
    // Preserve operators and quoted '=' characters for the expression parser.
    const equals = namedArguments ? token.raw.indexOf("=") : -1;
    const name = equals > 0 ? token.raw.slice(0, equals) : undefined;
    const raw = equals > 0 ? token.raw.slice(equals + 1) : token.raw;
    const start = argumentBaseColumn + token.start + (equals > 0 ? equals + 1 : 0);
    const argumentSpan = span(path, line, start, start + raw.length);
    if (name !== undefined) {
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
const speakerTerminators = new Set(["[", "「", "『", "（", "(", "“"]);

function validLiteralSpeaker(value: string): boolean {
  return value.trim().length > 0 && Buffer.byteLength(value, "utf8") <= 512 &&
    !/[\u0000-\u001f\u007f]/u.test(value);
}

/** Length of a bracketed `[...]` group starting at `start`, quote-aware. */
function bracketLength(value: string, start: number): number | undefined {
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

/** Prose ending in one unescaped backslash continues on the next line. */
function continues(text: string): boolean {
  const trailing = /\\+$/u.exec(text)?.[0].length ?? 0;
  return trailing % 2 === 1;
}

// Inline text tags no command shares a name with: a line opening with one is
// prose (`[b]Loud[/b] she said.`), not a command.
const leadingTextTag = /^\[(?:\/?[bi]|br|\/(?:font|size|color|ruby)|(?:font|size|color|ruby)=[^\]]*|w [^\]]*|speed [^\]]*|\/speed|\/?nowait)\]/u;

function isProse(trimmed: string): boolean {
  return !trimmed.startsWith(";") && !trimmed.startsWith("*") &&
    (!trimmed.startsWith("[") || leadingTextTag.test(trimmed));
}

/** A bare `[choice]` opens a block when its first option line follows. */
function startsChoiceBlock(lines: readonly SourceLine[], from: number): boolean {
  for (let index = from; index < lines.length; index += 1) {
    const text = lines[index]!.text.trim();
    if (text.length === 0 || text.startsWith(";")) continue;
    return text.startsWith("-");
  }
  return false;
}

/**
 * One block option: `- text -> label`, optionally `scene=id`, and
 * `if <expression>` after the target. Quote the text (`- "a -> b" -> x`) when
 * it contains `->`. The node is an ordinary `[choice]` command.
 */
function parseChoiceOption(path: string, line: SourceLine,
  diagnostics: AuthoringDiagnostic[]): StoryNode | undefined {
  const trimmed = line.text.trim();
  const column = line.text.indexOf(trimmed) + 1;
  const lineSpan = span(path, line, column, column + trimmed.length);
  const invalid = (message: string): undefined => {
    diagnostics.push(error("PXSTORY1240", message, lineSpan));
    return undefined;
  };
  if (!trimmed.startsWith("-"))
    return invalid("A [choice] block holds `- text -> label` lines");
  const body = trimmed.slice(1).trimStart();
  const bodyColumn = column + trimmed.length - body.length;
  let label: string | undefined;
  let afterLabel: number;
  if (body.startsWith("\"")) {
    let end = 1;
    while (end < body.length && body[end] !== "\"") end += body[end] === "\\" ? 2 : 1;
    try { label = JSON.parse(body.slice(0, end + 1)) as string; } catch { label = undefined; }
    afterLabel = end + 1;
    if (label === undefined || !body.slice(afterLabel).trimStart().startsWith("->"))
      return invalid("A quoted choice text must be followed by -> label");
    afterLabel = body.indexOf("->", afterLabel);
  } else {
    afterLabel = body.indexOf("->");
    if (afterLabel < 0) return invalid("A choice option needs -> and a label: `- text -> label`");
    label = body.slice(0, afterLabel).trim();
  }
  if (label.length === 0) return invalid("A choice option needs text before ->");
  let rest = body.slice(afterLabel + 2);
  let restColumn = bodyColumn + afterLabel + 2;
  const leading = rest.length - rest.trimStart().length;
  rest = rest.trimStart();
  restColumn += leading;
  // `if` starts the condition, which runs to the end of the line.
  const condition = /(?:^|\s)if\s+(\S.*)$/u.exec(rest);
  const flow = condition === undefined || condition === null ? rest
    : rest.slice(0, condition.index).trimEnd();
  const tokenized = tokenizeCommand(flow);
  if (tokenized.error !== undefined) return invalid(tokenized.error);
  const flowArguments = parseArguments(path, line, tokenized.tokens, diagnostics, restColumn);
  const textSpan = span(path, line, bodyColumn, bodyColumn + Math.max(1, afterLabel));
  const expression = condition?.[1]?.trim();
  const expressionColumn = expression === undefined ? 0
    : restColumn + rest.lastIndexOf(expression);
  return {
    id: `story-${stableId(`${path}:${line.offset}:${trimmed}`)}`,
    kind: "command",
    span: lineSpan,
    raw: line.text,
    name: "choice",
    arguments: [
      {name: "text", raw: label, value: label, span: textSpan},
      ...flowArguments,
      ...(expression === undefined ? [] : [{name: "if", raw: expression, value: expression,
        span: span(path, line, expressionColumn, expressionColumn + expression.length)}]),
    ],
  };
}

export function legacyParseStory(text: string, path = "Story/untitled.pxstory"): StoryDocument {
  const diagnostics: AuthoringDiagnostic[] = [];
  const nodes: StoryNode[] = [];
  if (Buffer.byteLength(text, "utf8") > maximumStoryBytes) {
    diagnostics.push(error("PXSTORY1001", "Story exceeds the 16 MiB limit"));
    return {path, nodes, diagnostics};
  }
  if (text.startsWith("﻿")) {
    diagnostics.push(error("PXSTORY1002", "Story must be UTF-8 without a BOM"));
    text = text.slice(1);
  }

  let activeSpeaker: {readonly name: string; readonly literal: boolean;
    readonly display: boolean} | undefined;
  const lines = sourceLines(text);
  for (let lineIndex = 0; lineIndex < lines.length; lineIndex += 1) {
    const line = lines[lineIndex]!;
    let trimmed = line.text.trim();
    if (trimmed.length === 0) {
      activeSpeaker = undefined;
      continue;
    }
    const startColumn = line.text.indexOf(trimmed) + 1;
    let lineSpan = span(path, line, startColumn, startColumn + trimmed.length);
    let raw = line.text;
    // One displayed line may span several source lines: `text\` joins the
    // next non-blank line with a newline, so long prose stays readable.
    let prose = trimmed;
    if (isProse(trimmed) && continues(trimmed)) {
      const parts = [trimmed.slice(0, -1).trimEnd()];
      let last = line;
      while (continues(last.text.trim()) && lineIndex + 1 < lines.length &&
             lines[lineIndex + 1]!.text.trim().length > 0) {
        lineIndex += 1;
        last = lines[lineIndex]!;
        const next = last.text.trim();
        parts.push(continues(next) ? next.slice(0, -1).trimEnd() : next);
        raw += `\n${last.text}`;
      }
      prose = parts.join("\n");
      trimmed = raw.trim();
      const lastText = last.text.trimEnd();
      lineSpan = {path, start: lineSpan.start,
        end: span(path, last, lastText.length + 1, lastText.length + 1).end};
    }
    // Deterministic fallback for unannotated source. Published save/seen
    // identity can be pinned independently of path, offset, and prose with
    // an [id ...] directive immediately before an observable operation.
    const id = `story-${stableId(`${path}:${line.offset}:${trimmed}`)}`;
    if (trimmed.startsWith(";")) {
      nodes.push({id, kind: "comment", span: lineSpan, raw, text: trimmed.slice(1).trim()});
      continue;
    }
    if (trimmed.startsWith("*")) {
      const name = trimmed.slice(1).trim();
      if (!identifierPattern.test(name)) diagnostics.push(error("PXSTORY1010", "Label must be a stable identifier", lineSpan));
      nodes.push({id, kind: "label", span: lineSpan, raw, name});
      continue;
    }
    if (trimmed.startsWith("@")) {
      // `@alias` starts a speaker block; `@alias text` speaks exactly one
      // line. Quoted and non-identifier names (`@"A B"`, `@湊`) are
      // display names rather than character aliases.
      const body = prose.slice(1);
      let cursor = body.length - body.trimStart().length;
      let name: string | undefined;
      let literal = false;
      let display = false;
      if (body[cursor] === "\"") {
        let end = cursor + 1;
        while (end < body.length && body[end] !== "\"") end += body[end] === "\\" ? 2 : 1;
        let parsed: unknown;
        try { parsed = JSON.parse(body.slice(cursor, end + 1)) as unknown; }
        catch { parsed = undefined; }
        if (typeof parsed === "string" && validLiteralSpeaker(parsed)) name = parsed;
        literal = true;
        cursor = end + 1;
      } else {
        const begin = cursor;
        while (cursor < body.length && !/\s/u.test(body[cursor]!) &&
               !speakerTerminators.has(body[cursor]!)) cursor += 1;
        const authored = body.slice(begin, cursor);
        literal = !identifierPattern.test(authored);
        display = literal;
        if (authored.length > 0 && (!literal || validLiteralSpeaker(authored))) name = authored;
      }
      if (name === undefined) {
        diagnostics.push(error(literal ? "PXSTORY1015" : "PXSTORY1011", literal
          ? "Literal speaker must be a non-empty name of at most 512 UTF-8 bytes"
          : "Speaker must be a character alias or display name", lineSpan));
        activeSpeaker = undefined;
        continue;
      }
      let options: StoryArgument[] | undefined;
      if (body[cursor] === "[") {
        const length = bracketLength(body, cursor);
        const tokenized = length === undefined ? undefined
          : tokenizeCommand(body.slice(cursor + 1, cursor + length - 1));
        if (length === undefined || tokenized === undefined || tokenized.error !== undefined) {
          diagnostics.push(error("PXSTORY1013",
            tokenized?.error ?? "Speaker options are missing a closing bracket", lineSpan));
          activeSpeaker = undefined;
          continue;
        }
        options = parseArguments(path, line, tokenized.tokens, diagnostics,
          startColumn + cursor + 2);
        cursor += length;
      }
      const spoken = body.slice(cursor).trim();
      const speakerFields = {name, ...(literal ? {literalSpeaker: true} : {}),
        ...(display ? {displaySpeaker: true} : {})};
      if (spoken.length === 0) {
        if (options !== undefined) diagnostics.push(error("PXSTORY1018",
          "Speaker options apply to one line; write its text after them", lineSpan));
        activeSpeaker = {name, literal, display};
        nodes.push({id, kind: "speaker", span: lineSpan, raw, ...speakerFields});
      } else {
        activeSpeaker = undefined;
        nodes.push({id, kind: "dialogue", span: lineSpan, raw, text: spoken,
          ...speakerFields, ...(options === undefined ? {} : {options})});
      }
      continue;
    }
    if (trimmed.startsWith("[") && !isProse(trimmed)) {
      if (!trimmed.endsWith("]")) {
        diagnostics.push(error("PXSTORY1012", "Command is missing a closing bracket", lineSpan));
        continue;
      }
      const inside = trimmed.slice(1, -1);
      const leadingWhitespace = inside.length - inside.trimStart().length;
      const commandText = inside.trim();
      const tokenized = tokenizeCommand(commandText);
      if (tokenized.error !== undefined || tokenized.tokens.length === 0) {
        diagnostics.push(error("PXSTORY1013", tokenized.error ?? "Command name is required", lineSpan));
        continue;
      }
      const [command, ...argumentTokens] = tokenized.tokens;
      const parsedArguments = parseArguments(path, line, argumentTokens, diagnostics,
        startColumn + 1 + leadingWhitespace, command!.raw !== "if" && command!.raw !== "elseif");
      if (command!.raw === "choice" && argumentTokens.length === 0 &&
          startsChoiceBlock(lines, lineIndex + 1)) {
        // [choice] / `- text -> label` lines / [endchoice]: each option is an
        // ordinary [choice text=... goto=...] node with its own identity.
        let end = lineIndex + 1;
        let options = 0;
        for (; end < lines.length; end += 1) {
          const optionLine = lines[end]!;
          const optionText = optionLine.text.trim();
          if (optionText === "[endchoice]") break;
          if (optionText.length === 0 || optionText.startsWith(";")) continue;
          const option = parseChoiceOption(path, optionLine, diagnostics);
          if (option !== undefined) {
            nodes.push(option);
            options += 1;
          }
        }
        if (end >= lines.length)
          diagnostics.push(error("PXSTORY1241", "[choice] block is missing its [endchoice]", lineSpan));
        else if (options === 0)
          diagnostics.push(error("PXSTORY1242", "[choice] block has no options", lineSpan));
        activeSpeaker = undefined;
        lineIndex = end;
        continue;
      }
      if (command!.raw === "endchoice") {
        diagnostics.push(error("PXSTORY1241", "[endchoice] closes no [choice] block", lineSpan));
        continue;
      }
      if (command!.raw === "endcredits") {
        diagnostics.push(error("PXSTORY1270", "[endcredits] closes no [credits] block", lineSpan));
        continue;
      }
      if (command!.raw === "macro" || command!.raw === "credits") {
        // A macro body stays source text; each call parses it after
        // substitution. A credits body is the roll, one item per line.
        const name = command!.raw;
        const close = `[end${name}]`;
        let end = lineIndex + 1;
        while (end < lines.length && lines[end]!.text.trim() !== close) end += 1;
        if (end >= lines.length)
          diagnostics.push(error(name === "macro" ? "PXSTORY1190" : "PXSTORY1270",
            `${name} is missing its ${close}`, lineSpan));
        const body = lines.slice(lineIndex + 1, end).map((bodyLine) => bodyLine.text).join("\n");
        const last = lines[Math.min(end, lines.length - 1)]!;
        nodes.push({id, kind: "command", raw, name, arguments: parsedArguments, text: body,
          span: {path, start: lineSpan.start,
            end: span(path, last, last.text.length + 1, last.text.length + 1).end}});
        activeSpeaker = undefined;
        lineIndex = end;
        continue;
      }
      nodes.push({
        id,
        kind: "command",
        span: lineSpan,
        raw,
        name: command!.raw,
        arguments: parsedArguments,
      });
      continue;
    }
    nodes.push({
      id,
      kind: activeSpeaker === undefined ? "narration" : "dialogue",
      span: lineSpan,
      raw,
      text: prose,
      ...(activeSpeaker === undefined ? {} : {
        name: activeSpeaker.name,
        ...(activeSpeaker.literal ? {literalSpeaker: true} : {}),
        ...(activeSpeaker.display ? {displaySpeaker: true} : {}),
      }),
    });
  }
  return {path, nodes, diagnostics};
}
