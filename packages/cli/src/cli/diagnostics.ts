// Diagnostics and progress records, readable lines or NDJSON with --json.
// The catalogue alone: --help must not load the compiler.
import {authorDiagnostic, diagnosticHints} from "@prisx/prismatix-authoring-sdk/diagnostic-hints";
import type {AuthoringDiagnostic, CompileProjectInput} from "@prisx/prismatix-authoring-sdk";
import type {ExtensionLogRecord} from "../player-output.js";
import {cliDiagnosticHints} from "./diagnostic-hints.js";
import {invocation, machineOutput, writeStderr} from "./io.js";

const stackFrame = /^\s+at\s/u;

/**
 * What an author reads: a message or hint without a JavaScript stack (its
 * "    at ..." frames) and without the "Error: " a thrown error prints with.
 */
export function authorText(text: string): string {
  return text.split(/\r?\n/u).filter((line) => !stackFrame.test(line)).join("\n")
    .replace(/^(?:[A-Z][A-Za-z]*)?Error: /u, "").trim();
}

/** A caught error as an author-facing hint: its message, never its stack. */
export function errorHint(error: unknown): string {
  return authorText(error instanceof Error ? error.message : String(error));
}

export function diagnostic(code: string, message: string, path?: string, hint?: string): AuthoringDiagnostic {
  return {severity: "error", code, message: authorText(message),
    ...(path === undefined ? {} : {path}), ...(hint === undefined ? {} : {hint: authorText(hint)})};
}

/**
 * Every diagnostic leaves with its message and hint free of stack frames;
 * PRISMATIX_DEBUG=1 keeps the original text under `debug` for a bug report.
 */
export function forAuthors(original: AuthoringDiagnostic): AuthoringDiagnostic {
  // A hint for every code (the catalogues) and no names the compiler made up.
  const fallback = catalogueHint(original.code);
  const value = authorDiagnostic(original, undefined, fallback === undefined ? {} : {[original.code]: fallback});
  const message = authorText(value.message);
  const hint = value.hint === undefined ? undefined : authorText(value.hint);
  if (message === value.message && hint === value.hint) return value;
  return {...value, message, ...(hint === undefined ? {} : {hint}),
    ...(process.env.PRISMATIX_DEBUG === "1" ? {debug: [value.message, value.hint].filter(Boolean).join("\n")} : {})};
}

export function printDiagnostics(original: readonly AuthoringDiagnostic[]): void {
  const values = original.map(forAuthors);
  for (const value of values) {
    if (machineOutput()) writeStderr(`${JSON.stringify(invocation().taggedRecords
      ? {event: "diagnostic", ...value} : value)}\n`);
    else {
      const at = value.span ? `${value.span.path}:${value.span.start.line}:${value.span.start.column}` : value.path;
      writeStderr(`${value.severity} ${value.code}${at ? ` (${at})` : ""}: ${value.message}\n`);
      // What to do, then the particulars (each missing glyph and its line, say).
      if (value.hint) writeStderr(`  ${value.hint}\n`);
      if (value.details) writeStderr(`${String(value.details).split("\n").map((line) => `  ${line}`).join("\n")}\n`);
    }
  }
}

// An extension log line the Player wrote while `run` plays the game.
export function extensionRecord(record: ExtensionLogRecord): void {
  writeStderr(`${JSON.stringify({event: "run.extension", severity: record.severity,
    code: record.severity === "error" ? "PXJS7001" : "PXCLI1317", message: record.message,
    ...(record.path === undefined ? {} : {path: record.path, span: {path: record.path,
      start: {line: record.line, column: record.column}, end: {line: record.line, column: record.column}}}),
    ...(record.details === undefined ? {} : {details: record.details})})}\n`);
}

/** The catalogue's hint for a code: the CLI's own, else the SDK's (Story and build codes). */
export function catalogueHint(code: string): string | undefined {
  return cliDiagnosticHints[code] ?? diagnosticHints[code];
}

export function progress(original: Readonly<Record<string, unknown>>): void {
  // A warning carries what to do about it, like a diagnostic.
  const hint = original.hint === undefined && (original.severity === "warning" || original.severity === "error") &&
    typeof original.code === "string" ? catalogueHint(original.code) : undefined;
  const value = hint === undefined ? original : {...original, hint};
  writeStderr(machineOutput() ? `${JSON.stringify(invocation().taggedRecords
    ? {event: "progress", ...value} : value)}\n`
    : `${String(value.message)}\n${hint === undefined ? "" : `  ${hint}\n`}`);
}

// When the last record of each phase went out, and at which count.
const progressClock = new Map<string, {readonly time: number; readonly current: number}>();

/** Interval between --json progress records of one phase: at most ten a second. */
export const machineProgressIntervalMs = 100;

/**
 * Whether a record of `phase` at `current` is due. Steps report every input;
 * this keeps --json to at most ten records a second per phase (and a
 * terminal to one every 512 inputs or 2 s). A phase's first and last record
 * always go out.
 */
export function progressDue(phase: string, current: number, total: number | undefined, done: boolean,
  now = Date.now()): boolean {
  const last = progressClock.get(phase);
  const edge = current === 0 || done || (total !== undefined && current >= total) || last === undefined ||
    current < last.current;
  if (!edge && (machineOutput() ? now - last.time < machineProgressIntervalMs
    : current - last.current < 512 && now - last.time < 2000)) return false;
  progressClock.set(phase, {time: now, current});
  return true;
}

export function buildProgress(phase: string, current: number, total: number | undefined,
  bytes = 0, done = false, reuse?: {readonly files: number; readonly bytes: number}, input?: string): void {
  if (!progressDue(phase, current, total, done)) return;
  const labels: Readonly<Record<string, string>> = {
    load: "Loading project", compile: "Compiling Story and UI",
    copy: "Copying artifact inputs",
    "clone-existing": "Cloning owned artifact",
    "fingerprint-output": "Fingerprinting artifact output",
    "compare-unchanged": "Comparing authored inputs with existing artifact",
    "reuse-artifact": "Keeping unchanged artifact",
    "verify-reuse-source": "Checking reused media revision", publish: "Publishing artifact",
    "update-artifact": "Updating changed artifact files",
    "transcode-scan": "Hashing media for distribution.transcode", transcode: "Transcoding media",
  };
  const label = labels[phase] ?? phase;
  const count = total === undefined ? `${current} files` : `${current}/${total}`;
  const amount = bytes > 0 ? `, ${(bytes / 1024 ** 2).toFixed(1)} MiB` : "";
  const reused = reuse?.files ? `, ${reuse.files} reused` : "";
  progress({event: "progress", severity: "information", code: "PXCLI1102", phase,
    current, ...(total === undefined ? {} : {total}), bytes, done,
    ...(reuse === undefined ? {} : {reusedFiles: reuse.files, reusedBytes: reuse.bytes}),
    ...(input === undefined ? {} : {input}),
    message: `${label}: ${count}${amount}${reused}${done ? " (done)" : ""}`});
}

export function storyProgressReporter(): NonNullable<CompileProjectInput["onStoryProgress"]> {
  const lastHumanReport = {parse: 0, compile: 0};
  return (value) => {
    const {phase, globalCurrent: current, globalTotal: total} = value;
    const step = Math.max(1, Math.ceil(total / 20));
    if (machineOutput() ? !progressDue(`story-${phase}`, current, total, current === total)
      : current !== 1 && current !== total && current - lastHumanReport[phase] < step) return;
    lastHumanReport[phase] = current;
    const label = value.cached ? "Reusing Story cache"
      : phase === "parse" ? "Parsing Story" : "Compiling Story";
    progress({event: "progress", severity: "information", code: "PXCLI1103",
      phase: `story-${phase}`, current, total, done: current === total,
      ...(value.cached === undefined ? {} : {cached: value.cached}),
      locale: value.locale, sceneId: value.sceneId,
      ...(value.sourcePath === undefined ? {} : {sourcePath: value.sourcePath}),
      message: `${label}: ${current}/${total} scenes (${value.locale}: ${value.sceneId})`});
  };
}
