// Turns a command line into a command and its options, checked against the
// declaration in spec.ts. Every refusal is a UsageError (exit code 2) whose
// message says what to type instead, with a did-you-mean when a name is close.
import {
  commandOptions, commands, findCommand, helpTopics, type CommandSpec, type Condition, type OptionSpec, type ParsedLine,
  removedCommands,
} from "./spec.js";

export interface Options {readonly values: Map<string, string>; readonly flags: Set<string>; readonly positional: string[]}

export class UsageError extends Error {
  constructor(message: string, readonly command?: string) {
    super(message);
    this.name = "UsageError";
  }
}

export type ParsedCommandLine =
  | {readonly kind: "menu"}
  | {readonly kind: "help"; readonly topic?: CommandSpec; readonly guide?: string; readonly json: boolean}
  | {readonly kind: "version"; readonly json: boolean}
  | {readonly kind: "command"; readonly spec: CommandSpec; readonly name: string; readonly args: readonly string[];
    readonly options: Options};

/** Optimal string alignment distance: insertions, deletions, substitutions and adjacent swaps. */
export function editDistance(left: string, right: string): number {
  const rows = left.length + 1;
  const columns = right.length + 1;
  const table: number[][] = Array.from({length: rows}, (_, row) =>
    Array.from({length: columns}, (_, column) => row === 0 ? column : column === 0 ? row : 0));
  for (let row = 1; row < rows; row += 1) {
    for (let column = 1; column < columns; column += 1) {
      const cost = left[row - 1] === right[column - 1] ? 0 : 1;
      let best = Math.min(table[row - 1]![column]! + 1, table[row]![column - 1]! + 1, table[row - 1]![column - 1]! + cost);
      if (row > 1 && column > 1 && left[row - 1] === right[column - 2] && left[row - 2] === right[column - 1])
        best = Math.min(best, table[row - 2]![column - 2]! + 1);
      table[row]![column] = best;
    }
  }
  return table[left.length]![right.length]!;
}

/** The known names closest to `value`, best first; none when nothing is plausibly meant. */
export function closest(value: string, known: Iterable<string>, limit = 3): string[] {
  const needle = value.toLowerCase();
  const allowed = Math.max(1, Math.floor(needle.length / 3));
  return [...new Set(known)]
    .map((name) => {
      const candidate = name.toLowerCase();
      const distance = editDistance(needle, candidate);
      // A prefix of three or more letters ("val" for validate) is also a likely intent.
      const prefix = needle.length >= 3 && candidate.startsWith(needle);
      return {name, score: prefix ? Math.min(distance, 0.5) : distance};
    })
    .filter((item) => item.score <= allowed)
    .sort((a, b) => a.score - b.score || a.name.localeCompare(b.name))
    .slice(0, limit)
    .map((item) => item.name);
}

function didYouMean(candidates: readonly string[]): string {
  if (candidates.length === 0) return "";
  return ` (did you mean ${candidates.length === 1 ? candidates[0] : `${candidates.slice(0, -1).join(", ")} or ${candidates.at(-1)}`}?)`;
}

/** Every command name and alias. */
export function commandNames(): string[] {
  return commands.flatMap((command) => [command.name, ...command.aliases ?? []]);
}

/** Whether `--json` appears before `--`, for reporting errors found before the options are parsed. */
export function wantsJson(args: readonly string[]): boolean {
  const end = args.indexOf("--");
  return (end < 0 ? args : args.slice(0, end)).includes("--json");
}

function unknownCommand(name: string): UsageError {
  const removed = removedCommands[name];
  if (removed !== undefined) return new UsageError(`${name} was removed; ${removed}`);
  return new UsageError(`Unknown command: ${name}${didYouMean(closest(name, commandNames()).map((value) => `prismatix ${value}`))}`);
}

/** Reads the whole command line: top-level help and version, or one command and its options. */
export function parseCommandLine(args: readonly string[]): ParsedCommandLine {
  const [first, ...rest] = args;
  if (first === undefined) return {kind: "menu"};
  if (first === "--help" || first === "-h") {
    if (rest.length > 0 && rest[0] !== "--json") throw new UsageError("Use prismatix help <command> or prismatix <command> --help");
    return {kind: "help", json: rest.includes("--json")};
  }
  if (first === "--version" || first === "-v") {
    if (rest.some((value) => value !== "--json")) throw new UsageError("Use prismatix --version [--json]");
    return {kind: "version", json: rest.includes("--json")};
  }
  if (first.startsWith("-")) throw new UsageError(`Expected a command before ${first}; run prismatix --help for the list`);
  const spec = findCommand(first);
  if (spec === undefined) throw unknownCommand(first);
  const options = parseOptions(spec, rest);
  if (spec.name === "help") {
    const topic = options.positional[0];
    if (topic === undefined) return {kind: "help", json: options.flags.has("json")};
    if (Object.hasOwn(helpTopics, topic)) return {kind: "help", guide: topic, json: options.flags.has("json")};
    const found = findCommand(topic);
    if (found === undefined) throw unknownCommand(topic);
    return {kind: "help", topic: found, json: options.flags.has("json")};
  }
  if (spec.name === "version") return {kind: "version", json: options.flags.has("json")};
  return {kind: "command", spec, name: first, args: rest, options};
}

function optionLabel(option: OptionSpec): string {
  return `--${option.name}`;
}

function holds(condition: Condition, line: ParsedLine): boolean {
  if (typeof condition === "string") return line.values.has(condition) || line.flags.has(condition);
  if ("subcommand" in condition) return condition.subcommand.includes(line.positional[0] ?? "");
  if ("not" in condition) return !holds(condition.not, line);
  if ("any" in condition) return condition.any.some((item) => holds(item, line));
  const value = line.values.get(condition.option);
  return value !== undefined && (typeof condition.equals === "string" ? [condition.equals] : condition.equals).includes(value);
}

function checkPositionals(spec: CommandSpec, positional: readonly string[]): void {
  const fail = (message = spec.usageError ?? `Use ${spec.usage[0]}`): never => { throw new UsageError(message, spec.name); };
  if (spec.subcommands !== undefined) {
    const sub = spec.subcommands.find((item) => item.name === positional[0]);
    if (sub === undefined) {
      const near = positional[0] === undefined ? [] : closest(positional[0], spec.subcommands.map((item) => item.name));
      if (spec.name === "import" && positional.length >= 2 && positional.length <= 3)
        fail(`Unknown import format ${positional[0]}; expected ${spec.subcommands.map((item) => item.name).join(", ")}` +
          didYouMean(near));
      return fail(`${spec.usageError ?? `Use ${spec.usage[0]}`}${didYouMean(near.map((name) => `prismatix ${spec.name} ${name}`))}`);
    }
    const required = sub.args.filter((arg) => !arg.optional).length;
    const counts = sub.counts;
    const valid = counts !== undefined ? counts.includes(positional.length)
      : positional.length >= 1 + required && (sub.args.some((arg) => arg.variadic) || positional.length <= 1 + sub.args.length);
    if (!valid) fail();
    return;
  }
  if (spec.namedPathsOnly) {
    if (positional.length > 1) fail("Expected one project or save path; quote paths containing spaces");
    if (positional.length === 1) fail(`${spec.name} uses named paths, not a positional project path`);
    return;
  }
  const args = spec.args ?? [];
  if (args.some((arg) => arg.variadic) || positional.length <= args.length) return;
  fail(args.length === 0 ? `${spec.name} takes no arguments` : "Expected one project or save path; quote paths containing spaces");
}

function checkValue(option: OptionSpec, value: string): void {
  if (option.invalid === undefined) return;
  if (option.choices !== undefined && !option.choices.includes(value)) throw new UsageError(option.invalid);
  if (option.range !== undefined) {
    const number = Number(value);
    if (!/^-?\d+$/u.test(value) || !Number.isSafeInteger(number) || number < option.range[0] || number > option.range[1])
      throw new UsageError(option.invalid);
  }
}

/** One command's options, positionals and constraints. */
export function parseOptions(spec: CommandSpec, args: readonly string[]): Options {
  const known = commandOptions(spec);
  const byName = new Map(known.map((option) => [option.name, option]));
  const byShort = new Map(known.filter((option) => option.short !== undefined).map((option) => [option.short!, option]));
  const values = new Map<string, string>();
  const flags = new Set<string>();
  const positional: string[] = [];
  const unknown = (written: string): UsageError => new UsageError(`Unknown option for ${spec.name}: ${written}` +
    didYouMean(closest(written.replace(/^-+/u, ""), known.map((option) => option.name)).map((name) => `--${name}`)), spec.name);
  for (let index = 0; index < args.length; index += 1) {
    const argument = args[index]!;
    if (argument === "--") { positional.push(...args.slice(index + 1)); break; }
    let option: OptionSpec | undefined;
    let inline: string | undefined;
    if (argument.startsWith("--")) {
      const equals = argument.indexOf("=");
      const name = argument.slice(2, equals < 0 ? undefined : equals);
      if (equals >= 0) inline = argument.slice(equals + 1);
      // A repeated option is refused before its name is checked, as it always was.
      option = byName.get(name);
      if ((values.has(name) && option?.repeatable !== true) || flags.has(name)) throw new UsageError(`Duplicate option: --${name}`, spec.name);
      if (option === undefined) {
        const removed = spec.removed?.find((entry) => entry.name === name);
        if (removed !== undefined)
          throw new UsageError(`--${name} was removed; ${removed.use}`, spec.name);
        throw unknown(`--${name}`);
      }
    } else if (/^-[A-Za-z](?:=|$)/u.test(argument)) {
      option = byShort.get(argument[1]!);
      if (option === undefined) throw unknown(argument.slice(0, 2));
      if (argument.length > 2) inline = argument.slice(3);
      if ((values.has(option.name) && option.repeatable !== true) || flags.has(option.name))
        throw new UsageError(`Duplicate option: --${option.name}`, spec.name);
    } else {
      positional.push(argument);
      continue;
    }
    if (option.kind === "flag") {
      if (inline !== undefined) throw new UsageError(`${optionLabel(option)} is a flag and does not accept a value`, spec.name);
      flags.add(option.name);
      continue;
    }
    const value = inline ?? args[++index];
    if (value === undefined || value.length === 0 || value.startsWith("--"))
      throw new UsageError(`${optionLabel(option)} requires a value`, spec.name);
    const earlier = values.get(option.name);
    values.set(option.name, earlier === undefined ? value : `${earlier},${value}`);
  }
  const options: Options = {values, flags, positional};
  // --help shows the help whatever else the line holds.
  if (flags.has("help")) return options;
  checkPositionals(spec, positional);
  for (const [name, value] of values) checkValue(byName.get(name)!, value);
  for (const rule of spec.rules ?? []) {
    if (rule.kind === "check") {
      const message = rule.test(options);
      if (message !== undefined) throw new UsageError(message, spec.name);
    } else if (rule.kind === "conflicts") {
      if (holds(rule.options[0], options) && holds(rule.options[1], options) && (rule.when === undefined || holds(rule.when, options)))
        throw new UsageError(rule.message, spec.name);
    } else if (holds(rule.option, options) && !holds(rule.requires, options)) {
      throw new UsageError(rule.message, spec.name);
    }
  }
  return options;
}
