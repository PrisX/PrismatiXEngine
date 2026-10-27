// `@prismatix/cli/api`: run CLI commands inside a long-lived process (an
// editor's worker) instead of starting Node for each one. Every call is its
// own invocation: output, --json records, the working directory and stop
// requests belong to that call alone, and nothing it sets reaches the next.
// It never exits the process and never prompts.
import {existsSync} from "node:fs";
import {join, resolve} from "node:path";
import {StringDecoder} from "node:string_decoder";
import {fileURLToPath, pathToFileURL} from "node:url";

import {assertLocalBuildFresh} from "@prismatix/authoring-sdk/build-freshness";

import {pinnedCli} from "./cli/delegate.js";
import type {Invocation, OutputStream} from "./cli/io.js";
import {runCli} from "./cli/main.js";
import {cliVersion} from "./cli/version.js";

assertLocalBuildFresh(fileURLToPath(new URL("../..", import.meta.url)), "@prismatix/cli");

export {cliVersion};
export {commands as commandSpecs, type CommandSpec, type OptionSpec} from "./cli/spec.js";

export type {OutputStream};

/** One NDJSON line a command wrote (with --json: results on stdout, diagnostics and events on stderr). */
export type CommandRecord = Readonly<Record<string, unknown>>;

export interface RunCommandOptions {
  /** The working directory relative paths and the default project resolve against (default: process.cwd()). */
  readonly cwd?: string;
  /** Called with each chunk of text as the command writes it. */
  readonly onOutput?: (stream: OutputStream, text: string) => void;
  /** Called with each complete line that is a JSON object, as it arrives. */
  readonly onRecord?: (record: CommandRecord, stream: OutputStream) => void;
  /** Aborting asks the command to stop, as Ctrl+C does (dev and run close their Preview or Player). */
  readonly signal?: AbortSignal;
  /** Keep the full stdout and stderr text in the result (default true). */
  readonly capture?: boolean;
}

export interface RunCommandResult {
  /** 0 success, 1 failed, 2 invalid command line, 130 stopped (see docs/cli.md). */
  readonly exitCode: number;
  /** Every JSON-object line, in the order written, with the stream it came on. */
  readonly records: readonly {readonly stream: OutputStream; readonly record: CommandRecord}[];
  readonly stdout: string;
  readonly stderr: string;
}

/**
 * Runs one command line, for example `runCommand(["validate", "--json"], {cwd: project})`,
 * and resolves when it finishes. Pass `--json` for machine-readable output.
 * Commands run with this CLI's code; to match a project's pinned CLI, import
 * the API that `locateProjectCli` names.
 */
export async function runCommand(args: readonly string[], options: RunCommandOptions = {}): Promise<RunCommandResult> {
  const cwd = resolve(options.cwd ?? process.cwd());
  const capture = options.capture !== false;
  const text: Record<OutputStream, string> = {stdout: "", stderr: ""};
  const pending: Record<OutputStream, string> = {stdout: "", stderr: ""};
  const decoders: Record<OutputStream, StringDecoder> = {stdout: new StringDecoder("utf8"), stderr: new StringDecoder("utf8")};
  const records: {stream: OutputStream; record: CommandRecord}[] = [];
  const line = (stream: OutputStream, value: string): void => {
    const trimmed = value.trim();
    if (!trimmed.startsWith("{")) return;
    try {
      const parsed = JSON.parse(trimmed) as unknown;
      if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) return;
      records.push({stream, record: parsed as CommandRecord});
      options.onRecord?.(parsed as CommandRecord, stream);
    } catch { /* Human-readable output is not a record. */ }
  };
  const write = (stream: OutputStream, chunk: string | Uint8Array): boolean => {
    const value = typeof chunk === "string" ? chunk : decoders[stream].write(Buffer.from(chunk));
    if (value.length === 0) return true;
    if (capture) text[stream] += value;
    options.onOutput?.(stream, value);
    const lines = (pending[stream] + value).split("\n");
    pending[stream] = lines.pop() ?? "";
    for (const item of lines) line(stream, item);
    return true;
  };
  const onStop = (handler: () => void): (() => void) => {
    const signal = options.signal;
    if (signal === undefined) return () => {};
    if (signal.aborted) { queueMicrotask(handler); return () => {}; }
    signal.addEventListener("abort", handler, {once: true});
    return () => signal.removeEventListener("abort", handler);
  };
  const invocation = (json: boolean): Invocation => ({
    json, cwd, interactive: false, write, colors: () => false, onStop,
    taggedRecords: false, nativeSigningMode: "sign", runtimeManifestInputs: new Set(),
  });
  const exitCode = options.signal?.aborted ? 130
    : await runCli(args, {invocation, delegate: false, menu: false});
  for (const stream of ["stdout", "stderr"] as const) {
    const rest = decoders[stream].end();
    if (rest.length > 0) write(stream, rest);
    if (pending[stream].length > 0) { line(stream, pending[stream]); pending[stream] = ""; }
  }
  return {exitCode, records, stdout: text.stdout, stderr: text.stderr};
}

export interface ProjectCli {
  /** The version (or file:/link: dependency) the project pins. */
  readonly pinned: string;
  /** The pinned CLI is this one: runCommand already matches it. */
  readonly isSelf: boolean;
  /** A file: URL of the pinned CLI's `@prismatix/cli/api`, to `import()`; undefined for a CLI older than the API. */
  readonly api?: string;
}

/** The CLI a project pins, so an editor runs the project's commands with the tools it locked. */
export async function locateProjectCli(projectRoot: string): Promise<ProjectCli | undefined> {
  const pinned = await pinnedCli(resolve(projectRoot));
  if (pinned === undefined) return undefined;
  const api = join(pinned.entry, "..", "api.js");
  return {pinned: pinned.pinned, isSelf: pinned.isSelf, ...(existsSync(api) ? {api: pathToFileURL(api).href} : {})};
}
