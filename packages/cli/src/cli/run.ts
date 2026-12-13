// Runs a parsed command line. Each command's implementation is imported only
// when that command runs, so `prismatix --help` never loads the compiler and
// `validate` never loads the Android, web or importer code.
import {printDiagnostics, diagnostic} from "./diagnostics.js";
import {invocation, writeStdout} from "./io.js";
import {commandHelp, style, topLevelHelp, workflowsHelp} from "./help.js";
import {UsageError, type Options} from "./parse.js";
import type {CommandSpec} from "./spec.js";
import {cliVersion, formatVersionReport, versionReport} from "./version.js";

type Command = (options: Options) => Promise<number>;

const implementations: Readonly<Record<string, () => Promise<Command>>> = {
  create: async () => (await import("../commands/create.js")).createCommand,
  dev: async () => (await import("../commands/dev.js")).devCommand,
  add: async () => (await import("../commands/add.js")).addCommand,
  eject: async () => (await import("../commands/eject.js")).ejectCommand,
  import: async () => (await import("../importers/command.js")).importCommand,
  validate: async () => (await import("../commands/validate.js")).validateCommand,
  build: async () => (await import("../commands/build.js")).buildCommand,
  run: async () => (await import("../commands/run.js")).runCommand,
  test: async () => (await import("../test-command.js")).testCommand,
  ids: async () => (await import("../commands/ids.js")).idsCommand,
  l10n: async () => (await import("../commands/l10n.js")).l10nCommand,
  voice: async () => (await import("../commands/voice.js")).voiceCommand,
  format: async () => (await import("../commands/format.js")).formatCommand,
  ui: async () => (await import("../commands/ui.js")).uiCommand,
  release: async () => (await import("../commands/release.js")).releaseCommand,
  pack: async () => (await import("../commands/pack.js")).packCommand,
  publish: async () => (await import("../commands/publish.js")).publishCommand,
  "verify-package": async () => (await import("../commands/patch.js")).verifyPackageCommand,
  "plan-patch": async () => (await import("../commands/patch.js")).planPatchCommand,
  "create-overlay": async () => {
    const {overlayCommand} = await import("../commands/overlay.js");
    return (options) => overlayCommand("create-overlay", options);
  },
  "verify-overlay": async () => {
    const {overlayCommand} = await import("../commands/overlay.js");
    return (options) => overlayCommand("verify-overlay", options);
  },
  "overlay-keygen": async () => (await import("../commands/overlay.js")).overlayKeygenCommand,
  extension: async () => (await import("../commands/extension.js")).extensionCliCommand,
  augment: async () => (await import("../commands/augment.js")).augmentCommand,
  licenses: async () => (await import("../commands/licenses.js")).licensesCommand,
  "inspect-save": async () => (await import("../commands/inspect-save.js")).inspectSaveCommand,
  "inspect-audio": async () => (await import("../commands/inspect-audio.js")).inspectAudioCommand,
  doctor: async () => (await import("../commands/doctor.js")).doctorCommand,
  completion: async () => (await import("../commands/completion.js")).completionCommand,
};

/** Runs one command in the current invocation and returns its exit code. */
export async function runCommand(spec: CommandSpec, options: Options): Promise<number> {
  const load = implementations[spec.name];
  if (load === undefined) throw new Error(`No implementation for ${spec.name}`);
  return (await load())(options);
}

/** Prints the top-level help, one command's help or a help topic on stdout. */
export function printHelp(topic?: CommandSpec, guide?: string): void {
  const paint = style(invocation().colors("stdout"));
  writeStdout(guide === "workflows" ? workflowsHelp(paint)
    : topic === undefined ? topLevelHelp(cliVersion, paint) : commandHelp(topic, paint));
}

export async function printVersion(json: boolean): Promise<void> {
  const report = await versionReport();
  writeStdout(json ? `${JSON.stringify({version: report})}\n` : formatVersionReport(report));
}

/** Reports a refused command line: PXCLI0001, with where to read more. */
export function reportUsageError(error: unknown): number {
  const message = error instanceof Error ? error.message : String(error);
  printDiagnostics([diagnostic("PXCLI0001", "Invalid command arguments", undefined, message)]);
  if (!invocation().json && error instanceof UsageError)
    invocation().write("stderr", `  See prismatix ${error.command === undefined ? "--help" : `${error.command} --help`}\n`);
  return 2;
}

/** The commands with an implementation (help and version are answered by main.ts). */
export function implementedCommands(): readonly string[] {
  return Object.keys(implementations);
}
