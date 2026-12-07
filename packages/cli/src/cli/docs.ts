// docs/cli.md, generated from the command specification so the reference
// never drifts from what the CLI accepts. `pnpm --filter @prisx/prismatix-cli run
// docs` rewrites it; a test fails when it is stale.
import {optionDescription, optionSignature} from "./help.js";
import {
  commands, exitCodes, globalOptions, groupTitles, workflowNotes, workflows,
  type CommandGroup, type CommandSpec, type OptionSpec,
} from "./spec.js";

const cell = (text: string): string => text.replaceAll("|", "\\|");
const anchor = (command: CommandSpec): string => `#prismatix-${command.name}`;

function optionTable(options: readonly OptionSpec[], command: CommandSpec): string[] {
  return ["| Option | Description |", "| --- | --- |",
    ...options.map((option) => `| \`${cell(optionSignature(option).trim())}\` | ${cell(optionDescription(option, command.rules ?? []))} |`)];
}

/**
 * The HTML comment (invisible on the page) that tells
 * packages/cli/test/docs-examples.test.ts how to treat an example it cannot
 * run as written; see CommandSpec.examples.
 */
function docTestAnnotation(example: string, docTest: string | undefined): string[] {
  if (docTest === undefined) return [];
  const match = /^(skip|exit \d+): (.+)$/u.exec(docTest);
  if (match === null) throw new Error(`Example annotation "${docTest}" must be "skip: <why>" or "exit <n>: <why>"`);
  const prefix = example.split("\"")[0]!.trim();
  return [`<!-- doc-test: ${match[1]} "${prefix}" — ${match[2]} -->`];
}

function commandSection(command: CommandSpec): string[] {
  const lines = [`### prismatix ${command.name}`, "", `${command.summary}.`];
  if (command.whenToUse !== undefined) lines.push("", `Use it when ${command.whenToUse}.`);
  lines.push("", "```text", ...command.usage, "```");
  if (command.description?.length) {
    lines.push("", "```text", ...command.description, "```");
  }
  if (command.subcommands?.length) {
    lines.push("", "| Subcommand | What it does |", "| --- | --- |",
      ...command.subcommands.map((sub) => `| \`${sub.name}${sub.args.map((arg) =>
        ` ${arg.optional ? "[" : "<"}${arg.name}${arg.variadic ? "..." : ""}${arg.optional ? "]" : ">"}`).join("")}\` | ${cell(sub.summary)} |`));
  }
  const authored = command.options.filter((option) => !option.developer);
  const developer = command.options.filter((option) => option.developer);
  if (authored.length > 0) lines.push("", ...optionTable(authored, command));
  if (developer.length > 0) lines.push("", "Developer options:", "", ...optionTable(developer, command));
  if (command.examples?.length) {
    lines.push("", ...command.examples.flatMap(([example, , docTest]) => docTestAnnotation(example, docTest)),
      "```bash", ...command.examples.map(([example, note]) => note === "" ? example : `${example}   # ${note}`), "```");
  }
  if (command.seeAlso?.length)
    lines.push("", `See also: ${command.seeAlso.map((name) => {
      if (name === "help workflows") return "[which command when](#which-command-when)";
      const target = commands.find((item) => item.name === name);
      return target === undefined ? `\`${name}\`` : `[${name}](${anchor(target)})`;
    }).join(", ")}.`);
  return lines;
}

/** The whole reference page. */
export function cliReference(): string {
  const groups = Object.keys(groupTitles) as CommandGroup[];
  const lines = [
    "# Command line reference",
    "",
    "<!-- Generated from packages/cli/src/cli/spec.ts by `pnpm --filter @prisx/prismatix-cli run docs`; do not edit by hand. -->",
    "",
    "`prismatix <command> --help` (or `prismatix help <command>`) prints the same information in the terminal.",
    "[Getting started](getting-started.md) walks through the usual commands in order.",
    "",
    "## Commands",
    "",
  ];
  for (const group of groups) {
    lines.push(`**${groupTitles[group]}**`, "", "| Command | What it does |", "| --- | --- |");
    for (const command of commands.filter((item) => item.group === group))
      lines.push(`| [\`${command.name}\`](${anchor(command)}) | ${cell(command.summary)} |`);
    lines.push("");
  }
  lines.push("## Which command when?", "",
    "`prismatix help workflows` prints this table in the terminal.", "",
    "| To | Run |", "| --- | --- |",
    ...workflows.map(([task, command]) => `| ${cell(task)} | \`prismatix ${cell(command)}\` |`), "",
    ...workflowNotes, "",
    "## Global options", "", ...optionTable(globalOptions, commands[0]!), "",
    "`--json` is read only before `--`: after `--`, every argument is a positional value.",
    "Short options take their value as the next argument (`-o dist`) or after `=` (`-o=dist`).", "",
    "## Progress records",
    "",
    "With `--json`, long steps write `progress` records on stderr: `phase`, `current`, `total` when known,",
    "`bytes`, `done` and a readable `message`. A step that works through inputs (`compare-unchanged`,",
    "`copy`, `transcode-scan`, `transcode`, `scan-artifact`, the output checks, and `story-parse` and",
    "`story-compile` per scene) reports each one, at most ten records a second per phase, naming it in",
    "`input` (story records: `sceneId` and `sourcePath`); the first and last record of a phase always",
    "appear. The Packager's own records, which `build` and `pack` pass on to stdout, follow the same rate,",
    "one per archive entry. New fields may appear; existing ones keep their meaning.", "",
    "`create` (code `PXCLI1505`) writes `create-template` (`done` true) once the starter template is",
    "copied, then `create-install` with `packageManager` (`npm` or `pnpm`) when the tools' install starts",
    "(`done` false) and when it has finished (`done` true). The readable \"Preparing the project's pinned",
    "PrismatiX tools\" line on stderr is still written.", "",
    "`add web-player` (`PXCLI1241`) and `add platform` (`PXCLI1274`, with `platform`) name the package in",
    "`package` and `version`. `add-source` says where it comes from: `source` is `local` (a tarball or,",
    "for a platform, a runtime folder), `registry` or `release` (the GitHub Release), `location` the path",
    "or URL, and `totalBytes` its size when known (not for a registry package that the package manager",
    "downloads). While the CLI downloads a tarball itself (the GitHub Release; for a platform also the",
    "registry), `add-download` records carry `current` and `bytes` (bytes received so far), `total`",
    "(the size, when the server states it) and `done`. The earlier records of these commands, with only",
    "`message`, are still written.", "",
    "## Exit codes", "", "| Code | Meaning |", "| --- | --- |",
    ...exitCodes.map(([code, meaning]) => `| ${code} | ${cell(meaning)} |`), "",
    "## Colour", "",
    "Help and doctor use colour only on a terminal. `NO_COLOR=1` turns it off and `FORCE_COLOR=1` turns it on.", "",
    "## Command reference", "");
  for (const command of commands) lines.push(...commandSection(command), "");
  return `${lines.join("\n").trimEnd()}\n`;
}
