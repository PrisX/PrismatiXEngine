// Running the native Packager and reading its NDJSON events and diagnostics.
import {spawn} from "node:child_process";
import {existsSync} from "node:fs";
import {extname, join} from "node:path";
import type {AuthoringDiagnostic} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, progress} from "../cli/diagnostics.js";
import {currentDirectory, machineOutput, onStop, writeStderr, writeStdout, resolvePath as resolve} from "../cli/io.js";
import {findProgram, isBareProgramName, neutralWorkingFolder} from "../program-path.js";
import type {Options} from "../cli/parse.js";
import {
  discoverRuntimeTool, RuntimeDiscoveryFailure, runtimeDiscoveryHint, type RuntimeDiscoveryOptions,
} from "../runtime-discovery.js";
import {object} from "./common.js";

export class PackagerFailure extends Error {
  constructor(readonly diagnostics: readonly AuthoringDiagnostic[]) {
    super(diagnostics[0]?.message ?? "Packager failed");
    this.name = "PackagerFailure";
  }
}

export function packageDiagnostic(value: unknown): AuthoringDiagnostic | undefined {
  const source = object(value);
  if (source === undefined || typeof source.code !== "string" ||
      typeof source.message !== "string") return undefined;
  const span = object(source.span);
  const start = object(span?.start);
  const end = object(span?.end);
  const validPosition = (position: Record<string, unknown> | undefined) =>
    position !== undefined && typeof position.line === "number" &&
    typeof position.column === "number" && typeof position.offset === "number";
  return {
    severity: source.severity === "warning" || source.severity === "information"
      ? source.severity : "error",
    code: source.code,
    message: source.message,
    ...(typeof source.documentId === "string" && source.documentId.length > 0
      ? {documentId: source.documentId} : {}),
    ...(typeof source.sourceId === "string" && source.sourceId.length > 0
      ? {sourceId: source.sourceId} : {}),
    ...(span !== undefined && typeof span.path === "string" &&
        validPosition(start) && validPosition(end)
      ? {path: span.path, span: {path: span.path,
          start: {line: start!.line as number, column: start!.column as number,
            offset: start!.offset as number},
          end: {line: end!.line as number, column: end!.column as number,
            offset: end!.offset as number}}} : {}),
    ...(typeof source.hint === "string" && source.hint.length > 0
      ? {hint: source.hint} : {}),
    ...(typeof source.cause === "string" && source.cause.length > 0
      ? {cause: source.cause} : {}),
  };
}

export function packageEvents(output: string): readonly Record<string, unknown>[] {
  const events: Record<string, unknown>[] = [];
  for (const line of output.split(/\r?\n/u)) {
    if (line.trim().length === 0) continue;
    try {
      const parsed = object(JSON.parse(line) as unknown);
      if (parsed !== undefined) events.push(parsed);
    } catch {
      // A native tool that emits non-protocol output is rejected below when
      // the required completed/failed event cannot be found.
    }
  }
  return events;
}

export function failedPackageDiagnostics(events: readonly Record<string, unknown>[]): readonly AuthoringDiagnostic[] {
  const failed = [...events].reverse().find((event) => event.event === "failed");
  if (failed === undefined) return [];
  const values = Array.isArray(failed.diagnostics) ? failed.diagnostics :
    failed.diagnostic === undefined ? [failed] : [failed.diagnostic];
  return values.map(packageDiagnostic).filter((value): value is AuthoringDiagnostic => value !== undefined);
}

/**
 * Runs a program and collects its output. A tool named without a folder
 * (`codesign`, `xcrun`, `ditto`) is resolved to an absolute path first, from
 * absolute PATH entries outside the working folder and `projectRoot`, and
 * started from a neutral folder unless `cwd` says otherwise, so a same-named
 * program in a project folder never runs (program-path.ts).
 */
export async function runProcess(executable: string, args: readonly string[], input?: string,
  cwd?: string, stream = false, onStdoutChunk?: (chunk: string) => void,
  projectRoot?: string): Promise<{code: number; stdout: string; stderr: string}> {
  let program = executable;
  let workingFolder = cwd;
  if (isBareProgramName(executable)) {
    // The folder the CLI works in counts as the project when it is one.
    const here = currentDirectory();
    const found = await findProgram(executable,
      [projectRoot, cwd, existsSync(join(here, "prismatix.json")) ? here : undefined]);
    if (found === undefined)
      throw Object.assign(new Error(`spawn ${executable} ENOENT: ${executable} was not found on PATH ` +
        "(folders inside the project and relative PATH entries are not searched)"), {code: "ENOENT"});
    program = found;
    workingFolder ??= neutralWorkingFolder();
  }
  return new Promise((accept, reject) => {
    const script = [".js", ".mjs", ".cjs"].includes(extname(program).toLowerCase());
    const child = spawn(script ? process.execPath : program,
      script ? [program, ...args] : [...args],
      {cwd: workingFolder, stdio: ["pipe", "pipe", "pipe"], windowsHide: true});
    let stdout = ""; let stderr = "";
    let outputError: Error | undefined;
    const limit = 16 * 1024 * 1024;
    const capture = (previous: string, value: string, observed = false): string => {
      const combined = previous + value;
      if (combined.length <= limit) return combined;
      if (!stream && !observed) {
        outputError = new Error("Child process output exceeds the 16 MiB capture limit");
        child.kill();
      }
      return combined.slice(-limit);
    };
    const cleanup = onStop(() => { child.kill(); });
    child.stdout.setEncoding("utf8"); child.stderr.setEncoding("utf8");
    child.stdout.on("data", (value: string) => {
      stdout = capture(stdout, value, onStdoutChunk !== undefined);
      onStdoutChunk?.(value);
      if (stream && !writeStdout(value)) { child.stdout.pause(); process.stdout.once("drain", () => child.stdout.resume()); }
    });
    child.stderr.on("data", (value: string) => {
      stderr = capture(stderr, value);
      if (stream && !writeStderr(value)) { child.stderr.pause(); process.stderr.once("drain", () => child.stderr.resume()); }
    });
    child.stdin.on("error", (error) => { outputError = error; child.kill(); });
    child.on("error", (error) => { cleanup(); reject(error); });
    child.on("close", (code) => {
      cleanup();
      if (outputError !== undefined) reject(outputError);
      else accept({code: code ?? 1, stdout, stderr});
    });
    if (input !== undefined) child.stdin.end(input); else child.stdin.end();
  });
}

export function runtimeOptions(options: Options): RuntimeDiscoveryOptions {
  const runtime = options.values.get("runtime");
  const previewHost = options.values.get("preview-host");
  const packager = options.values.get("packager");
  const player = options.values.get("player");
  return {
    ...(runtime === undefined ? {} : {runtime}),
    ...(previewHost === undefined ? {} : {previewHost}),
    ...(packager === undefined ? {} : {packager}),
    ...(player === undefined ? {} : {player}),
  };
}

export function discoveryDiagnostic(code: string, message: string, error: RuntimeDiscoveryFailure,
  path?: string): AuthoringDiagnostic {
  return diagnostic(code, message, path, runtimeDiscoveryHint(error));
}

export function packageOutputObserver(activity = "Packaging", streamMachineOutput = true): (chunk: string) => void {
  if (machineOutput() && streamMachineOutput) return (chunk) => { writeStdout(chunk); };
  let pending = "";
  let skipLongLine = false;
  const reported = new Map<string, {current: number; time: number}>();
  return (chunk) => {
    pending += chunk;
    for (;;) {
      const newline = pending.indexOf("\n");
      if (newline < 0) break;
      const line = pending.slice(0, newline).trim();
      pending = pending.slice(newline + 1);
      if (skipLongLine) { skipLongLine = false; continue; }
      let event: Record<string, unknown>;
      try { event = JSON.parse(line) as Record<string, unknown>; } catch { continue; }
      if (event.event !== "progress" || typeof event.phase !== "string" ||
          typeof event.current !== "number" || typeof event.total !== "number") continue;
      const previous = reported.get(event.phase);
      const now = Date.now();
      if (previous !== undefined && event.current !== 0 && event.current < event.total &&
          event.current - previous.current < 512 && now - previous.time < 2000) continue;
      reported.set(event.phase, {current: event.current, time: now});
      progress({event: "progress", severity: "information", code: "PXCLI1210",
        phase: event.phase, current: event.current, total: event.total,
        message: `${activity} ${event.phase}: ${event.current}/${event.total} ` +
          String(event.message ?? "").slice(0, 240)});
    }
    // Native progress records should be short. Do not retain an unbounded
    // partial line from a malformed or unrelated tool override.
    if (pending.length > 1024 * 1024) { pending = ""; skipLongLine = true; }
  };
}

export async function verifyPackagedContents(directory: string, options: Options): Promise<{
  readonly archives: number; readonly resources: number; readonly rawBytes: number;
}> {
  const packager = await discoverRuntimeTool("packager", runtimeOptions(options));
  const result = await runProcess(packager.path, ["--verify-package", resolve(directory)],
    undefined, undefined, false, packageOutputObserver("Verifying", false));
  const events = packageEvents(result.stdout);
  const failed = failedPackageDiagnostics(events);
  if (failed.length > 0) throw new PackagerFailure(failed);
  const verified = events.find((event) => event.event === "verified");
  if (result.code !== 0 || verified === undefined ||
      !Number.isSafeInteger(verified.archives) ||
      !Number.isSafeInteger(verified.resources) ||
      !Number.isSafeInteger(verified.rawBytes) ||
      Number(verified.archives) < 1 || Number(verified.resources) < 1 ||
      Number(verified.rawBytes) < 0)
    throw new Error(`Native package verification failed or returned an invalid result: ${result.stderr || result.stdout}`);
  return {archives: Number(verified.archives), resources: Number(verified.resources),
    rawBytes: Number(verified.rawBytes)};
}
