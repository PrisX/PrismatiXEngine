// Diagnostics and progress records, readable lines or NDJSON with --json.
import type {AuthoringDiagnostic, CompileProjectInput} from "@prismatix/authoring-sdk";
import type {ExtensionLogRecord} from "../player-output.js";
import {invocation, machineOutput, writeStderr} from "./io.js";

export function diagnostic(code: string, message: string, path?: string, hint?: string): AuthoringDiagnostic {
  return {severity: "error", code, message,
    ...(path === undefined ? {} : {path}), ...(hint === undefined ? {} : {hint})};
}

export function printDiagnostics(values: readonly AuthoringDiagnostic[]): void {
  for (const value of values) {
    if (machineOutput()) writeStderr(`${JSON.stringify(invocation().taggedRecords
      ? {event: "diagnostic", ...value} : value)}\n`);
    else {
      const at = value.span ? `${value.span.path}:${value.span.start.line}:${value.span.start.column}` : value.path;
      writeStderr(`${value.severity} ${value.code}${at ? ` (${at})` : ""}: ${value.message}\n`);
      if (value.hint ?? value.details) writeStderr(`  ${value.hint ?? value.details}\n`);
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

export function progress(value: Readonly<Record<string, unknown>>): void {
  writeStderr(machineOutput() ? `${JSON.stringify(invocation().taggedRecords
    ? {event: "progress", ...value} : value)}\n` : `${String(value.message)}\n`);
}

export function buildProgress(phase: string, current: number, total: number | undefined,
  bytes = 0, done = false, reuse?: {readonly files: number; readonly bytes: number}): void {
  const labels: Readonly<Record<string, string>> = {
    load: "Loading project", compile: "Compiling Story and UI",
    copy: "Copying artifact inputs", "verify-existing": "Checking existing output",
    "clone-existing": "Cloning owned artifact",
    "fingerprint-output": "Fingerprinting artifact output",
    "compare-unchanged": "Comparing authored inputs with existing artifact",
    "reuse-artifact": "Keeping unchanged artifact",
    "verify-before-publish": "Rechecking existing output",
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
    message: `${label}: ${count}${amount}${reused}${done ? " (done)" : ""}`});
}

export function storyProgressReporter(): NonNullable<CompileProjectInput["onStoryProgress"]> {
  const lastHumanReport = {parse: 0, compile: 0};
  return (value) => {
    const {phase, globalCurrent: current, globalTotal: total} = value;
    const step = Math.max(1, Math.ceil(total / 20));
    if (!machineOutput() && current !== 1 && current !== total &&
        current - lastHumanReport[phase] < step) return;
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
