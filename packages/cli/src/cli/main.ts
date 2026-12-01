// The command line from argv to exit code: parse, answer help and version
// from the specification alone, hand project commands to the project's pinned
// CLI, then load and run the one command asked for. The binary (src/cli.ts)
// and the programmatic API (src/api.ts) both run through here.
import {diagnostic, printDiagnostics} from "./diagnostics.js";
import {commandProject, delegationDisabled, pinnedCli, runPinnedCli} from "./delegate.js";
import {processInvocation, runInvocation, type Invocation} from "./io.js";
import {parseCommandLine, wantsJson, type Options, type ParsedCommandLine} from "./parse.js";
import {printHelp, printVersion, reportUsageError, runCommand} from "./run.js";
import type {CommandSpec} from "./spec.js";

export interface CliHost {
  /** The invocation a command line runs in, once it is known whether it asked for --json. */
  readonly invocation: (json: boolean) => Invocation;
  /** Hand project commands to the project's pinned CLI (a child process). */
  readonly delegate: boolean;
  /** Offer the interactive menu when there is no command. */
  readonly menu: boolean;
}

export const binaryHost: CliHost = {invocation: processInvocation, delegate: true, menu: true};

/** Set when the global CLI that started this one goes away; nothing new starts after it. */
export const launcher = {stopRequested: false};

/** The command line for the pinned CLI: long option names only, which every CLI version reads. */
export function canonicalArgs(spec: CommandSpec, options: Options): string[] {
  const args = [spec.name];
  for (const flag of options.flags) args.push(`--${flag}`);
  for (const [name, value] of options.values) args.push(`--${name}=${value}`);
  if (options.positional.some((value) => value.startsWith("-"))) args.push("--");
  args.push(...options.positional);
  return args;
}

/**
 * Whether a command may be handed to the project's pinned CLI at all: only
 * from the binary, only for a command with a project, and never while
 * PRISMATIX_NO_DELEGATE is set (then the CLI that was started runs it, and
 * nothing of the pin is even read).
 */
export function delegationWanted(host: Pick<CliHost, "delegate">, spec: Pick<CommandSpec, "project">,
  disabled: boolean = delegationDisabled()): boolean {
  return host.delegate && spec.project !== "none" && !disabled;
}

async function runParsed(parsed: ParsedCommandLine, host: CliHost): Promise<number> {
  if (parsed.kind === "menu") {
    const tui = await import("../tui.js");
    if (!host.menu || !tui.canPrompt()) { printHelp(); return 0; }
    // `prismatix` alone in a terminal: a menu of the common commands.
    const {cliVersion, projectMenu, say} = await import("../interactive.js");
    tui.intro(`PrismatiX ${cliVersion}`);
    const chosen = await projectMenu();
    if (tui.isCancel(chosen)) { tui.cancelled(say("已取消。", "Cancelled.")); return 130; }
    if (chosen[0] === "--help") { tui.outro(tui.color.dim("prismatix --help")); printHelp(); return 0; }
    if (chosen[0] !== "create") tui.outro(tui.color.dim(`prismatix ${chosen.join(" ")}`));
    return runCli(chosen, host);
  }
  if (parsed.kind === "help") { printHelp(parsed.topic, parsed.guide); return 0; }
  if (parsed.kind === "version") { await printVersion(parsed.json); return 0; }
  const {spec, options} = parsed;
  if (options.flags.has("help")) { printHelp(spec); return 0; }
  if (launcher.stopRequested) return 130;
  if (delegationWanted(host, spec)) {
    try {
      const root = await commandProject(spec, options);
      const pinned = root === undefined ? undefined : await pinnedCli(root);
      if (launcher.stopRequested) return 130;
      // Directly inherit stdio: the pinned CLI owns its protocol and long-lived preview.
      if (pinned !== undefined && !pinned.isSelf) return await runPinnedCli(pinned.entry, canonicalArgs(spec, options));
    } catch (error) {
      printDiagnostics([diagnostic("PXCLI0002", "Project tool preparation failed", options.positional[0], String(error))]);
      return 1;
    }
  }
  return runCommand(spec, options);
}

/** Runs one command line and returns its exit code; it never exits the process. */
export async function runCli(args: readonly string[], host: CliHost = binaryHost): Promise<number> {
  let parsed: ParsedCommandLine;
  try { parsed = parseCommandLine(args); }
  catch (error) { return runInvocation(host.invocation(wantsJson(args)), async () => reportUsageError(error)); }
  const json = parsed.kind === "command" ? parsed.options.flags.has("json") : parsed.kind === "menu" ? false : parsed.json;
  return runInvocation(host.invocation(json), () => runParsed(parsed, host));
}
