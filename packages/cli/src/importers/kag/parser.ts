/**
 * Reads KiriKiri KAG3 scenario (`.ks`) text into tokens: text runs, `[tag]`
 * and `@tag` commands with their attributes, `*label|title` lines, `;`
 * comments, TyranoScript `#name` speaker lines, `[iscript]`...`[endscript]` script blocks (kept as text, never
 * run) and `[macro]`...`[endmacro]` definitions. Nothing is evaluated.
 */

export interface KagLocation {
  readonly file: string;
  readonly line: number;
}

export function where(at: KagLocation): string { return `${at.file}:${at.line}`; }

export interface KagAttribute {
  /** Lowercased; `*` is the macro pass-through of every call attribute. */
  readonly name: string;
  /** `true` for a bare attribute without `=`. */
  readonly value: string | true;
}

export type KagToken =
  | {readonly kind: "text"; readonly text: string; readonly at: KagLocation}
  | {readonly kind: "tag"; readonly name: string; readonly attributes: readonly KagAttribute[];
    readonly at: KagLocation; readonly source: string; readonly macro?: string}
  | {readonly kind: "label"; readonly name: string; readonly title?: string; readonly at: KagLocation}
  | {readonly kind: "comment"; readonly text: string; readonly at: KagLocation}
  /** TyranoScript `#name` (or `#name:face`): who speaks the lines after it; `#` alone is narration. */
  | {readonly kind: "speaker"; readonly name: string; readonly face?: string; readonly at: KagLocation}
  | {readonly kind: "script"; readonly lines: readonly string[]; readonly at: KagLocation; readonly end: number}
  /** The end of a scenario line (text continues across it unless line ends are kept). */
  | {readonly kind: "eol"; readonly at: KagLocation};

export interface KagMacro {
  readonly name: string;
  readonly body: readonly KagToken[];
  readonly at: KagLocation;
}

export class KagSyntaxError extends Error {}

/** Attribute lookup; KAG attribute names are case-insensitive. */
export function attribute(token: {readonly attributes: readonly KagAttribute[]}, name: string): string | true | undefined {
  for (let index = token.attributes.length - 1; index >= 0; index -= 1)
    if (token.attributes[index]!.name === name) return token.attributes[index]!.value;
  return undefined;
}

export function textAttribute(token: {readonly attributes: readonly KagAttribute[]}, name: string): string | undefined {
  const value = attribute(token, name);
  return value === undefined ? undefined : value === true ? "true" : value;
}

/** Parses the inside of `[...]` or the rest of an `@` line: a name and attributes. */
export function parseTagBody(body: string, at: KagLocation): {name: string; attributes: KagAttribute[]} {
  let index = 0;
  const skip = () => { while (index < body.length && /\s/u.test(body[index]!)) index += 1; };
  skip();
  const nameMatch = /^[^\s=\]]+/u.exec(body.slice(index));
  if (nameMatch === null) throw new KagSyntaxError(`${where(at)}: a tag without a name`);
  const name = nameMatch[0].toLowerCase();
  index += nameMatch[0].length;
  const attributes: KagAttribute[] = [];
  for (;;) {
    skip();
    if (index >= body.length) break;
    const key = /^[^\s=]+/u.exec(body.slice(index))?.[0];
    if (key === undefined) throw new KagSyntaxError(`${where(at)}: unexpected '${body[index]}' in [${name}]`);
    index += key.length;
    skip();
    if (body[index] !== "=") { attributes.push({name: key.toLowerCase(), value: true}); continue; }
    index += 1;
    skip();
    const quote = body[index];
    let value: string;
    if (quote === "\"" || quote === "'") {
      const end = body.indexOf(quote, index + 1);
      if (end < 0) throw new KagSyntaxError(`${where(at)}: an unterminated ${quote} in [${name}]`);
      value = body.slice(index + 1, end);
      index = end + 1;
    } else {
      const raw = /^[^\s]*/u.exec(body.slice(index))![0];
      value = raw;
      index += raw.length;
    }
    attributes.push({name: key.toLowerCase(), value});
  }
  return {name, attributes};
}

/** The closing `]` of a tag opened at `start`, honouring quoted attribute values. */
function tagEnd(line: string, start: number): number {
  let quote: string | undefined;
  for (let index = start + 1; index < line.length; index += 1) {
    const character = line[index]!;
    if (quote !== undefined) { if (character === quote) quote = undefined; continue; }
    if ((character === "\"" || character === "'") && line[index - 1] === "=") { quote = character; continue; }
    if (character === "]") return index;
  }
  return -1;
}

export function parseKag(text: string, file: string): {tokens: KagToken[]; macros: KagMacro[]} {
  const lines = text.split(/\r\n|\r|\n/u);
  const tokens: KagToken[] = [];
  const macros: KagMacro[] = [];
  let macro: {name: string; body: KagToken[]; at: KagLocation} | undefined;
  const push = (token: KagToken) => {
    if (macro === undefined) { tokens.push(token); return; }
    if (token.kind === "tag" && token.name === "endmacro") {
      macros.push({name: macro.name, body: macro.body, at: macro.at});
      macro = undefined;
      return;
    }
    macro.body.push(token);
  };
  const tag = (body: string, at: KagLocation, source: string) => {
    const parsed = parseTagBody(body, at);
    if (parsed.name === "macro" && macro === undefined) {
      const name = textAttribute(parsed, "name");
      if (name === undefined || name === "") throw new KagSyntaxError(`${where(at)}: [macro] needs a name`);
      macro = {name: name.toLowerCase(), body: [], at};
      return parsed;
    }
    push({kind: "tag", name: parsed.name, attributes: parsed.attributes, at, source});
    return parsed;
  };
  for (let number = 0; number < lines.length; number += 1) {
    const at = {file, line: number + 1};
    const line = lines[number]!.replace(/^\t+/u, "");
    if (line.startsWith(";")) { push({kind: "comment", text: line.slice(1), at}); continue; }
    if (line.startsWith("#")) {
      const [name, face] = line.slice(1).trim().split(":", 2) as [string, string | undefined];
      push({kind: "speaker", name: name.trim(), ...(face === undefined || face.trim() === "" ? {} : {face: face.trim()}), at});
      continue;
    }
    if (line.startsWith("*")) {
      const bar = line.indexOf("|");
      const name = (bar < 0 ? line.slice(1) : line.slice(1, bar)).trim();
      const title = bar < 0 ? undefined : line.slice(bar + 1).trim();
      push({kind: "label", name, ...(title === undefined || title === "" ? {} : {title}), at});
      continue;
    }
    let script = false;
    if (line.startsWith("@")) {
      const parsed = tag(line.slice(1), at, line.trim());
      script = parsed.name === "iscript";
    } else {
      let run = "";
      let index = 0;
      while (index < line.length) {
        const character = line[index]!;
        if (character === "[" && line[index + 1] === "[") { run += "["; index += 2; continue; }
        if (character !== "[") { run += character; index += 1; continue; }
        const end = tagEnd(line, index);
        if (end < 0) throw new KagSyntaxError(`${where(at)}: a [ without its ]`);
        if (run !== "") { push({kind: "text", text: run, at}); run = ""; }
        const parsed = tag(line.slice(index + 1, end), at, line.slice(index, end + 1));
        index = end + 1;
        if (parsed.name === "iscript") { script = true; break; }
      }
      if (run !== "") push({kind: "text", text: run, at});
    }
    if (script) {
      // Script runs to a line holding [endscript] (or @endscript); it is kept, never run.
      const body: string[] = [];
      let end = number + 1;
      for (; end < lines.length; end += 1) {
        const trimmed = lines[end]!.trim();
        if (/^(?:\[endscript\]|@endscript)$/iu.test(trimmed)) break;
        body.push(lines[end]!);
      }
      if (end >= lines.length) throw new KagSyntaxError(`${where(at)}: [iscript] without [endscript]`);
      push({kind: "script", lines: body, at, end: end + 1});
      number = end;
      continue;
    }
    push({kind: "eol", at});
  }
  if (macro !== undefined) throw new KagSyntaxError(`${where(macro.at)}: [macro name=${macro.name}] without [endmacro]`);
  return {tokens, macros};
}
