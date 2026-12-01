/**
 * Reads Ren'Py `.rpy` source into a tree of logical lines by indentation.
 * A logical line joins physical lines inside brackets, strings and after a
 * trailing backslash; `#` comments are dropped from the code but full-line
 * comments are kept on the next statement (translation files locate their
 * source line with them). Nothing is evaluated.
 */

export interface RpyNode {
  readonly file: string;
  /** First physical line, one-based. */
  readonly line: number;
  readonly endLine: number;
  readonly indent: number;
  /** The code with comments removed and continuation lines joined. */
  readonly text: string;
  /** The physical source lines of this statement (without its children). */
  readonly raw: readonly string[];
  /** Full-line comments directly above the statement, without `#`. */
  readonly comments: readonly string[];
  readonly children: RpyNode[];
}

export class RpySyntaxError extends Error {}

/** Every physical line of a node and its block, for untranslated blocks. */
export function nodeSource(node: RpyNode): string[] {
  return [...node.raw, ...node.children.flatMap(nodeSource)];
}

export function lastLine(node: RpyNode): number {
  return node.children.length === 0 ? node.endLine : lastLine(node.children.at(-1)!);
}

function indentWidth(line: string): number {
  let width = 0;
  for (const character of line) {
    if (character === " ") width += 1;
    else if (character === "\t") width = (Math.floor(width / 8) + 1) * 8;
    else break;
  }
  return width;
}

/** Scans one physical line, carrying string/bracket state; returns the code without a comment. */
function scan(line: string, state: {depth: number; quote: string | undefined}): string {
  let code = "";
  for (let index = 0; index < line.length; index += 1) {
    const character = line[index]!;
    if (state.quote !== undefined) {
      code += character;
      if (character === "\\" && index + 1 < line.length) { code += line[index + 1]!; index += 1; continue; }
      if (state.quote.length === 3 ? line.startsWith(state.quote, index) : character === state.quote) {
        if (state.quote.length === 3) { code += state.quote.slice(1); index += 2; }
        state.quote = undefined;
      }
      continue;
    }
    if (character === "#") break;
    if (character === "\"" || character === "'" || character === "`") {
      const triple = line.startsWith(character.repeat(3), index);
      state.quote = triple ? character.repeat(3) : character;
      code += triple ? state.quote : character;
      if (triple) index += 2;
      continue;
    }
    if ("([{".includes(character)) state.depth += 1;
    else if (")]}".includes(character)) state.depth = Math.max(0, state.depth - 1);
    code += character;
  }
  return code;
}

export function parseRpy(text: string, file: string): RpyNode[] {
  const lines = text.split(/\r\n|\r|\n/u);
  const roots: RpyNode[] = [];
  const stack: RpyNode[] = [];
  let comments: string[] = [];
  for (let index = 0; index < lines.length; index += 1) {
    const first = lines[index]!;
    const trimmed = first.trim();
    if (trimmed === "") continue;
    if (trimmed.startsWith("#")) { comments.push(trimmed.slice(1).trim()); continue; }
    const state = {depth: 0, quote: undefined as string | undefined};
    const raw = [first];
    let code = scan(first, state).trimEnd();
    let end = index;
    for (;;) {
      const joined = code.endsWith("\\") && state.quote === undefined;
      if (state.depth === 0 && state.quote === undefined && !joined) break;
      if (end + 1 >= lines.length) {
        if (state.quote !== undefined || state.depth > 0) throw new RpySyntaxError(`${file}:${index + 1}: an unclosed ${state.quote ?? "bracket"}`);
        break;
      }
      end += 1;
      raw.push(lines[end]!);
      const inString = state.quote !== undefined;
      const next = scan(lines[end]!, state);
      // Inside a string the newline is kept for the string reader; elsewhere lines join with a space.
      code = joined ? `${code.slice(0, -1)} ${next.trim()}` : inString ? `${code}\n${next}` : `${code} ${next.trim()}`;
      code = code.trimEnd();
    }
    const node: RpyNode = {file, line: index + 1, endLine: end + 1, indent: indentWidth(first),
      text: code.trim(), raw, comments, children: []};
    comments = [];
    while (stack.length > 0 && stack.at(-1)!.indent >= node.indent) stack.pop();
    if (stack.length === 0) roots.push(node);
    else stack.at(-1)!.children.push(node);
    stack.push(node);
    index = end;
  }
  return roots;
}

/** A Python string literal at `start` (with r/u/b/f prefixes): its value and the end offset. */
export function readString(text: string, start: number): {value: string; end: number} | undefined {
  let index = start;
  while (index < text.length && /[rRuUbBfF]/u.test(text[index]!) && index - start < 2) index += 1;
  const quote = text[index];
  if (quote !== "\"" && quote !== "'" && quote !== "`") return undefined;
  const raw = /[rR]/u.test(text.slice(start, index));
  const triple = text.startsWith(quote.repeat(3), index);
  const delimiter = triple ? quote.repeat(3) : quote;
  let position = index + delimiter.length;
  let value = "";
  while (position < text.length) {
    if (text.startsWith(delimiter, position)) return {value, end: position + delimiter.length};
    const character = text[position]!;
    if (character === "\\" && !raw && position + 1 < text.length) {
      const next = text[position + 1]!;
      // Ren'Py keeps \n as a line break, drops a backslash before a newline, keeps others literal.
      value += next === "n" ? "\n" : next === "\n" ? "" : next === "t" ? "\t" : next;
      position += 2;
      continue;
    }
    value += character;
    position += 1;
  }
  return undefined;
}

/** Ren'Py collapses whitespace runs (newlines included) in dialogue strings to one space. */
export function collapseSay(value: string): string {
  return value.replace(/[ \t]*\n[ \t\n]*/gu, " ").replace(/[ \t]{2,}/gu, " ");
}

/** Splits `a, b=c, d(e, f)` at top-level commas. */
export function splitArguments(text: string): string[] {
  const parts: string[] = [];
  let depth = 0, current = "", quote: string | undefined;
  for (let index = 0; index < text.length; index += 1) {
    const character = text[index]!;
    if (quote !== undefined) {
      current += character;
      if (character === "\\") { current += text[index + 1] ?? ""; index += 1; }
      else if (character === quote) quote = undefined;
      continue;
    }
    if (character === "\"" || character === "'") { quote = character; current += character; continue; }
    if ("([{".includes(character)) depth += 1;
    if (")]}".includes(character)) depth -= 1;
    if (character === "," && depth === 0) { parts.push(current.trim()); current = ""; continue; }
    current += character;
  }
  if (current.trim() !== "") parts.push(current.trim());
  return parts;
}

/** `Name(args)` -> name and the argument text, when the whole expression is one call. */
export function callExpression(text: string): {name: string; args: string} | undefined {
  const match = /^([A-Za-z_][\w.]*)\s*\(/u.exec(text.trim());
  if (match === null) return undefined;
  const body = text.trim();
  let depth = 0, quote: string | undefined;
  for (let index = match[0].length - 1; index < body.length; index += 1) {
    const character = body[index]!;
    if (quote !== undefined) { if (character === "\\") index += 1; else if (character === quote) quote = undefined; continue; }
    if (character === "\"" || character === "'") { quote = character; continue; }
    if (character === "(") depth += 1;
    if (character === ")") { depth -= 1; if (depth === 0) return index === body.length - 1 ? {name: match[1]!, args: body.slice(match[0].length, index)} : undefined; }
  }
  return undefined;
}

/** A literal Python value (string, number, True/False/None), or undefined. */
export function pythonLiteral(text: string): string | number | boolean | null | undefined {
  const trimmed = text.trim();
  if (trimmed === "True") return true;
  if (trimmed === "False") return false;
  if (trimmed === "None") return null;
  if (/^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/u.test(trimmed)) return Number(trimmed);
  const translated = /^_\((.*)\)$/su.exec(trimmed);
  const inner = translated !== null ? translated[1]!.trim() : trimmed;
  const string = readString(inner, 0);
  if (string !== undefined && string.end === inner.length) return string.value;
  return undefined;
}
