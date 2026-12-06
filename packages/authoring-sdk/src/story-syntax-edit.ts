import {storyArgs, tokenizeStoryCommand, type StoryArg, type StoryBlock,
  type StoryChoiceOption, type StoryCommandBlock, type StoryLineEnding} from "./story-syntax-parse.js";
import {storyCharacterPositions} from "./story-staging.js";

// Editing Story blocks the way an author would: a block's lines are written
// again from its fields, keeping its indentation; one argument of a command
// changes in place and every other argument keeps its spelling, quoting and
// order. Browser-safe, like story-syntax-parse.ts.

// Argument values ----------------------------------------------------------------

/** The text an argument means: quotes removed and escapes resolved. */
export function decodeStoryArgValue(raw: string): string {
  if (raw.length >= 2 && raw.startsWith("\"") && raw.endsWith("\"")) {
    try {
      return JSON.parse(raw) as string;
    } catch {
      return raw.slice(1, -1);
    }
  }
  if (raw.length >= 2 && raw.startsWith("'") && raw.endsWith("'"))
    return raw.slice(1, -1).replace(/\\'/gu, "'").replace(/\\\\/gu, "\\");
  return raw;
}

/** Writes a value so it reads back as one argument (quoted only when it has to be). */
export function encodeStoryArgValue(value: string): string {
  if (value.length === 0) return "\"\"";
  if (/[\s"'\][{}]/u.test(value) && !/^[[{].*[\]}]$/u.test(value)) return JSON.stringify(value);
  return value;
}

export function formatStoryArgs(args: readonly StoryArg[]): string {
  return args.map((arg) => (arg.name === undefined ? arg.raw : `${arg.name}=${arg.raw}`)).join(" ");
}

/** Arguments of a command written as text (`bg room duration=1s`); tokens that do not split are dropped. */
export function parseStoryArgs(text: string, named = true): StoryArg[] {
  return storyArgs(tokenizeStoryCommand(text).tokens, named);
}

// Rendering ----------------------------------------------------------------------

function proseLines(text: string, indent = ""): string[] {
  const parts = text.split("\n");
  return parts.map((part, index) => `${indent}${part}${index < parts.length - 1 ? "\\" : ""}`);
}

function indentOf(line: string | undefined): string {
  return line === undefined ? "" : /^[ \t]*/u.exec(line)![0];
}

export function formatStoryChoiceOption(option: StoryChoiceOption): string {
  const text = option.text.includes("->") || option.text.startsWith("\"") ? JSON.stringify(option.text) : option.text;
  const otherwise = option.condition && option.disabled
    ? ` else disabled${option.reason ? ` ${JSON.stringify(option.reason)}` : ""}` : "";
  // No target: picking it goes on after the block (`- text`, `- text -> if x`).
  if (option.target === "" && !option.condition) return `- ${text}`;
  const target = option.target === "" ? "" : ` ${option.target}`;
  return `- ${text} ->${target}${option.condition ? ` if ${option.condition}${otherwise}` : ""}`;
}

export function formatStorySpeakerHead(speaker: string, options: readonly StoryArg[] | null): string {
  return `@${speaker}${options && options.length > 0 ? `[${formatStoryArgs(options)}]` : ""}`;
}

/** A block's source lines written again from its fields, with the indentation of its first line. */
export function renderStoryBlock(block: StoryBlock): string[] {
  const indent = indentOf(block.lines[0]);
  switch (block.kind) {
    case "blank":
      return [""];
    case "comment":
      return [`${indent}; ${block.text}`.replace(/; $/u, ";")];
    case "label":
      return [`${indent}*${block.name}`];
    case "narration":
      return proseLines(block.text, indent);
    case "speaker":
      return [`${indent}@${block.speaker}`, ...block.texts.flatMap((text) => proseLines(text, indent))];
    case "dialogue": {
      const head = formatStorySpeakerHead(block.speaker, block.options);
      const opensWithBracket = /^[「『（(“]/u.test(block.text);
      const gap = block.options && block.options.length > 0 ? " " : opensWithBracket ? block.gap : " ";
      return proseLines(`${head}${gap}${block.text}`, indent);
    }
    case "command":
      return [`${indent}[${[block.name, formatStoryArgs(block.args)].filter(Boolean).join(" ")}]`];
    case "choice":
      // An option keeps its line's indentation; its body keeps its lines.
      return [
        `${indent}[${["choice", formatStoryArgs(block.args ?? [])].filter(Boolean).join(" ")}]`,
        ...block.items.flatMap((item) => [
          item.option
            ? `${item.line === undefined ? indent : indentOf(block.lines[item.line])}${formatStoryChoiceOption(item.option)}`
            : item.raw ?? "",
          ...(item.body ?? []).flatMap((inner) => inner.lines),
        ]),
        ...(block.closed === false ? [] : [`${indent}[endchoice]`]),
      ];
    case "macro":
    case "credits":
      return [
        `${indent}[${[block.kind, formatStoryArgs(block.args)].filter(Boolean).join(" ")}]`,
        ...block.body,
        `${indent}[end${block.kind}]`,
      ];
  }
}

/**
 * A copy of `block` with `changes` applied and its lines written again. A
 * block with mixed line endings keeps them; lines it gains take the ending
 * of its last line.
 */
export function withStoryBlockChanges<T extends StoryBlock>(block: T, changes: Partial<T>): T {
  const next = {...block, ...changes} as T;
  next.lines = renderStoryBlock(next);
  if (block.eols !== undefined) {
    const last: StoryLineEnding = block.eols.at(-1) ?? "\n";
    next.eols = next.lines.map((_, at) => block.eols![at] ?? last);
  }
  return next;
}

// Command arguments --------------------------------------------------------------

/** What the argument helpers need to know about a command: its parameters and their positions. */
export interface StoryCommandLayout {
  readonly name: string;
  readonly params: readonly StoryParamLayout[];
  /** Written as `name=value` (`[set]`, `[var]`): its `name` and `value` parameters are that pair. */
  readonly assignment?: boolean | undefined;
}

export interface StoryParamLayout {
  readonly name: string;
  /** Index among positional arguments when the short form writes it without a name. */
  readonly positional?: number | undefined;
  /** Written only without its name (storyCommandSchema's positionalOnly). */
  readonly positionalOnly?: boolean | undefined;
}

// The compiler's positions (story-staging.ts): any other word is the expression.
const positionWords: ReadonlySet<string> = new Set(storyCharacterPositions);

function positionalIndexes(args: readonly StoryArg[]): number[] {
  const result: number[] = [];
  args.forEach((arg, index) => {
    if (arg.name === undefined) result.push(index);
  });
  return result;
}

/** Where a parameter currently lives in `args`, or -1. */
export function locateStoryParam(spec: StoryCommandLayout, param: StoryParamLayout, args: readonly StoryArg[]): number {
  const named = param.positionalOnly === true ? -1 : args.findIndex((arg) => arg.name === param.name);
  if (named >= 0) return named;
  if (param.positional === undefined) return -1;
  const slots = positionalIndexes(args);
  if (spec.name === "show" && (param.name === "expression" || param.name === "position")) {
    // After the alias, positional words are the position or the expression in either order.
    for (const slot of slots.slice(1)) {
      const isPosition = positionWords.has(args[slot]!.raw);
      if (param.name === "position" ? isPosition : !isPosition) return slot;
    }
    return -1;
  }
  if (spec.name === "chapter") return slots.length > 0 ? slots[0]! : -1;
  return slots[param.positional] ?? -1;
}

/** `[set name=value]` and `[var name=default ...]` pairs. */
export function storyAssignment(block: StoryCommandBlock): {name: string; value: string} | undefined {
  const reserved = block.name === "var" ? new Set(["type", "scope"]) : new Set<string>();
  const named = block.args.find((arg) => arg.name !== undefined && !reserved.has(arg.name) && arg.name !== "name" && arg.name !== "value");
  if (named) return {name: named.name!, value: decodeStoryArgValue(named.raw)};
  const name = block.args.find((arg) => arg.name === "name");
  const value = block.args.find((arg) => arg.name === "value");
  if (name && value) return {name: decodeStoryArgValue(name.raw), value: decodeStoryArgValue(value.raw)};
  return undefined;
}

/** The name or value of an assignment, also while only half of it is written (`name=` / `value=`). */
function assignmentPart(block: StoryCommandBlock, part: "name" | "value"): string | undefined {
  const pair = storyAssignment(block);
  if (pair) return pair[part];
  const arg = block.args.find((item) => item.name === part);
  return arg ? decodeStoryArgValue(arg.raw) : undefined;
}

export function writeStoryAssignment(block: StoryCommandBlock, name: string, value: string): StoryArg[] {
  const reserved = block.name === "var" ? new Set(["type", "scope"]) : new Set<string>();
  const kept = block.args.filter((arg) => arg.name !== undefined && reserved.has(arg.name));
  return [{name, raw: encodeStoryArgValue(value)}, ...kept];
}

/** The value of one parameter of a command, wherever and however it is written. */
export function readStoryParam(block: StoryCommandBlock, paramName: string,
  spec: StoryCommandLayout | undefined): string | undefined {
  if (spec === undefined) {
    const arg = block.args.find((item) => item.name === paramName);
    return arg ? decodeStoryArgValue(arg.raw) : undefined;
  }
  if (spec.name === "chapter" && paramName === "title") {
    const named = block.args.find((arg) => arg.name === "title");
    if (named) return decodeStoryArgValue(named.raw);
    const words = block.args.filter((arg) => arg.name === undefined).map((arg) => decodeStoryArgValue(arg.raw));
    return words.length > 0 ? words.join(" ") : undefined;
  }
  if ((spec.name === "if" || spec.name === "elseif") && paramName === "condition")
    return block.args.map((arg) => arg.raw).join(" ") || undefined;
  if (spec.assignment && (paramName === "name" || paramName === "value")) return assignmentPart(block, paramName);
  const param = spec.params.find((item) => item.name === paramName);
  if (!param) return undefined;
  const index = locateStoryParam(spec, param, block.args);
  return index >= 0 ? decodeStoryArgValue(block.args[index]!.raw) : undefined;
}

/**
 * New arguments with `paramName` set to `value` (removed when undefined or
 * empty): in place when it is already written, every other argument as it
 * was; a new value goes into the natural positional slot or by name.
 */
export function writeStoryParam(block: StoryCommandBlock, paramName: string, value: string | undefined,
  spec: StoryCommandLayout | undefined): StoryArg[] {
  const args = block.args.map((arg) => ({...arg}));
  if (spec && (spec.name === "if" || spec.name === "elseif") && paramName === "condition")
    return value === undefined || value.trim() === "" ? [] : [{raw: value.trim()}];
  if (spec && spec.name === "chapter" && paramName === "title")
    return value === undefined ? [] : [{raw: value.includes(" ") ? value : encodeStoryArgValue(value)}];
  if (spec?.assignment && (paramName === "name" || paramName === "value")) {
    const name = paramName === "name" ? value : assignmentPart(block, "name");
    const assigned = paramName === "value" ? value : assignmentPart(block, "value");
    if (name && assigned !== undefined) return writeStoryAssignment(block, name, assigned);
    // Half a pair (while it is being written): kept as name=/value= until both are there.
    const reserved = block.name === "var" ? new Set(["type", "scope"]) : new Set<string>();
    return [
      ...(name ? [{name: "name", raw: encodeStoryArgValue(name)}] : []),
      ...(assigned !== undefined && assigned !== "" ? [{name: "value", raw: encodeStoryArgValue(assigned)}] : []),
      ...block.args.filter((arg) => arg.name !== undefined && reserved.has(arg.name)),
    ];
  }
  const param = spec?.params.find((item) => item.name === paramName);
  const index = spec && param ? locateStoryParam(spec, param, args) : args.findIndex((arg) => arg.name === paramName);

  if (value === undefined || value === "") {
    if (index < 0) return args;
    const removed = args[index]!;
    args.splice(index, 1);
    // Removing a positional value shifts the ones after it: name them instead.
    if (removed.name === undefined && spec && spec.name !== "show") {
      const owner = new Map<number, string>();
      for (const item of spec.params) {
        const at = locateStoryParam(spec, item, block.args);
        if (at >= 0 && item.positionalOnly !== true) owner.set(at, item.name);
      }
      for (let at = index; at < args.length; at += 1) {
        const name = owner.get(at + 1);
        if (args[at]!.name === undefined && name) args[at]!.name = name;
      }
    }
    return args;
  }

  const raw = encodeStoryArgValue(value);
  if (index >= 0) {
    args[index] = {...args[index]!, raw};
    return args;
  }
  // New values: the first positional slot reads naturally; the rest go by name.
  const slots = positionalIndexes(args);
  const naturalPositional = param?.positional !== undefined && (param.positionalOnly === true ||
    (param.positional === slots.length &&
      (param.positional === 0 || spec?.name === "show" || spec?.name === "image" || spec?.name === "act" || spec?.name === "face")));
  if (naturalPositional) {
    // One written only by place goes before the word now in its place ([show kei smile left]).
    const insertAt = param.positionalOnly === true && slots[param.positional!] !== undefined ? slots[param.positional!]!
      : slots.length > 0 ? slots[slots.length - 1]! + 1 : 0;
    args.splice(insertAt, 0, {raw});
  } else args.push({name: paramName, raw});
  return args;
}

/** Arguments the layout does not describe (an editor keeps and shows them as written). */
export function unknownStoryArgs(block: StoryCommandBlock, spec: StoryCommandLayout | undefined): StoryArg[] {
  if (!spec || spec.name === "if" || spec.name === "elseif" || spec.name === "chapter") return [];
  if (spec.name === "set" || spec.name === "var") return [];
  const claimed = new Set<number>();
  for (const param of spec.params) {
    const index = locateStoryParam(spec, param, block.args);
    if (index >= 0) claimed.add(index);
  }
  return block.args.filter((_, index) => !claimed.has(index));
}
