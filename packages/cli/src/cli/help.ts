// Help text generated from the command specification: the grouped command
// list of `prismatix --help` and the page of one command.
import {
  commandOptions, commands, exitCodes, globalOptions, groupTitles, mostUsed, workflowNotes, workflows,
  type CommandGroup, type CommandSpec, type Condition, type OptionSpec, type Rule,
} from "./spec.js";

export interface Style {
  readonly bold: (text: string) => string;
  readonly dim: (text: string) => string;
  readonly accent: (text: string) => string;
}

const plain: Style = {bold: (text) => text, dim: (text) => text, accent: (text) => text};

/** ANSI styling when `enabled`, else plain text. */
export function style(enabled: boolean): Style {
  if (!enabled) return plain;
  const paint = (open: number, close: number) => (text: string): string => `\x1b[${open}m${text}\x1b[${close}m`;
  return {bold: paint(1, 22), dim: paint(2, 22), accent: paint(36, 39)};
}

function table(rows: readonly (readonly [string, string])[], paint: (text: string) => string, indent = "  ", minimum = 0): string[] {
  const width = Math.max(minimum, ...rows.map(([left]) => left.length));
  return rows.map(([left, right]) => right === "" ? `${indent}${paint(left)}`
    : `${indent}${paint(left)}${" ".repeat(width - left.length + 2)}${right}`);
}

function commandLabel(command: CommandSpec): string {
  return [command.name, ...command.aliases ?? []].join(", ");
}

/** `prismatix --help`: the commands by group, the usual ones first. */
export function topLevelHelp(version: string, paint: Style = plain): string {
  const groups = Object.keys(groupTitles) as CommandGroup[];
  const width = Math.max(...commands.map((command) => commandLabel(command).length));
  const lines = [
    `${paint.bold("PrismatiX")} ${version}: create, preview, check and ship visual novels`,
    "",
    `${paint.bold("Usage")}  prismatix <command> [project] [options]`,
    "       prismatix help <command>     what a command does, its options and examples",
    "       prismatix                    in a terminal: a menu of the common commands",
    "",
    paint.bold("Most used"),
    ...table(mostUsed.map(([command, note]) => [`prismatix ${command}`, note]), paint.accent),
  ];
  for (const group of groups) {
    lines.push("", paint.bold(groupTitles[group]));
    lines.push(...table(commands.filter((command) => command.group === group)
      .map((command) => [commandLabel(command), command.summary]), paint.accent, "  ", width));
  }
  lines.push("", `${paint.bold("Not sure which to use?")}  prismatix help workflows`,
    "",
    `${paint.bold("Options")}  -h, --help   --json   -v, --version`,
    `${paint.bold("Exit codes")}  ${exitCodes.map(([code, meaning]) => `${code} ${meaning.split(" (")[0]!.toLowerCase()}`).join(" · ")}`,
    paint.dim("Full reference: docs/cli.md · Shell completion: prismatix completion --help"), "");
  return lines.join("\n");
}

/** `prismatix help workflows`: the task, then the command for it. */
export function workflowsHelp(paint: Style = plain): string {
  return [
    paint.bold("Which command when?"),
    ...table(workflows.map(([task, command]) => [task, paint.accent(`prismatix ${command}`)]), (text) => text),
    "",
    ...workflowNotes.map((line) => `  ${line}`),
    "",
    paint.dim("More: prismatix <command> --help · docs/cli.md"), "",
  ].join("\n");
}

function conditionText(condition: Condition): string {
  if (typeof condition === "string") return `--${condition}`;
  if ("subcommand" in condition) return condition.subcommand.join(" or ");
  if ("not" in condition) {
    const inner = condition.not;
    if (typeof inner !== "string" && "option" in inner)
      return `not with --${inner.option} ${typeof inner.equals === "string" ? inner.equals : inner.equals.join("|")}`;
    return `not ${conditionText(inner)}`;
  }
  if ("any" in condition) return condition.any.map(conditionText).join(" or ");
  return `--${condition.option} ${typeof condition.equals === "string" ? condition.equals : condition.equals.join("|")}`;
}

/** The constraints the rules put on one option, as short notes for its help line. */
export function optionNotes(option: OptionSpec, rules: readonly Rule[]): string[] {
  const notes: string[] = [];
  for (const rule of rules) {
    if (rule.kind === "requires" && rule.option === option.name) {
      const text = conditionText(rule.requires);
      notes.push(text.startsWith("not ") ? text : `needs ${text}`);
    } else if (rule.kind === "conflicts" && rule.options[0] === option.name && rule.when === undefined) {
      notes.push(`not with --${rule.options[1]}`);
    }
  }
  return [...new Set(notes)];
}

/** `--output <dir>` with its short alias, as help and docs show it. */
export function optionSignature(option: OptionSpec): string {
  const long = `--${option.name}${option.kind === "flag" ? "" : ` ${option.placeholder ?? "<value>"}`}`;
  return option.short === undefined ? `    ${long}` : `-${option.short}, ${long}`;
}

/** The description of an option with its choices, default, environment variable and constraints. */
export function optionDescription(option: OptionSpec, rules: readonly Rule[]): string {
  const extras = [
    ...(option.choices === undefined ? [] : [option.choices.join("|")]),
    ...(option.default === undefined ? [] : [`default ${option.default}`]),
    ...(option.env === undefined ? [] : [`env ${option.env}`]),
    ...(option.repeatable ? ["repeatable"] : []),
    ...optionNotes(option, rules),
  ];
  return extras.length === 0 ? option.description : `${option.description} (${extras.join("; ")})`;
}

/** `prismatix <command> --help`. */
export function commandHelp(command: CommandSpec, paint: Style = plain): string {
  const rules = command.rules ?? [];
  const lines = [`${paint.bold(`prismatix ${command.name}`)}: ${command.summary}`];
  if (command.aliases?.length) lines.push(paint.dim(`Also: ${command.aliases.map((alias) => `prismatix ${alias}`).join(", ")}`));
  if (command.whenToUse !== undefined) lines.push(`${paint.bold("Use it when")} ${command.whenToUse}`);
  lines.push("", paint.bold("Usage"), ...command.usage.map((line) => `  ${line}`));
  if (command.description?.length) lines.push("", ...command.description.map((line) => line === "" ? "" : `  ${line}`));
  if (command.subcommands?.length) {
    lines.push("", paint.bold("Subcommands"),
      ...table(command.subcommands.map((sub) => [`${sub.name}${sub.args.map((arg) =>
        ` ${arg.optional ? "[" : "<"}${arg.name}${arg.variadic ? "..." : ""}${arg.optional ? "]" : ">"}`).join("")}`, sub.summary]), paint.accent));
  }
  const authored = command.options.filter((option) => !option.developer);
  const developer = command.options.filter((option) => option.developer);
  const all = commandOptions(command);
  const width = Math.max(...all.map((option) => optionSignature(option).length));
  const optionRows = (list: readonly OptionSpec[]) => table(list.map((option) =>
    [optionSignature(option), optionDescription(option, rules)]), paint.accent, "  ", width);
  if (authored.length > 0) lines.push("", paint.bold("Options"), ...optionRows(authored));
  if (developer.length > 0) lines.push("", paint.bold("Developer options"), ...optionRows(developer));
  lines.push("", paint.bold("Global options"), ...optionRows(globalOptions));
  if (command.examples?.length) {
    lines.push("", paint.bold("Examples"), ...table(command.examples.map(([example, note]) =>
      [example, note === "" ? "" : paint.dim(note)]), (text) => text));
  }
  if (command.seeAlso?.length) lines.push("", `${paint.bold("See also")}  ${command.seeAlso.map((name) => `prismatix ${name}`).join(", ")}`);
  lines.push("");
  return lines.join("\n");
}
