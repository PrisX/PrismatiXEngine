// `prismatix test`: runs journey scripts against a packaged QA Player.
//
// Each journey gets its own Player process with an isolated
// PRISMATIX_PLAYER_DATA_ROOT and PRISMATIX_QA_IPC=127.0.0.1:0. The Player
// writes the port it bound to PRISMATIX_QA_IPC_PORT_FILE; the runner connects
// and calls the journey's default export with a PlayerTestClient
// (qa-client.ts). Only PrismatiXPlayerQA answers; a shipped Player never
// opens the port, which the runner reports instead of hanging.

import {spawn, type ChildProcess} from "node:child_process";
import {mkdir, mkdtemp, readFile, readdir, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, extname, isAbsolute, join, relative} from "node:path";
import {pathToFileURL} from "node:url";
import {reuseRecordMatches} from "./reuse-records.js";

import {PlayerTestClient, type Journey, type JourneyContext} from "./qa-client.js";
import {projectExtensionRemapper} from "./extension-build.js";
import {writeStderr, writeStdout, resolvePath as resolve} from "./cli/io.js";

export interface TestCommandOptions {
  readonly values: ReadonlyMap<string, string>;
  readonly flags: ReadonlySet<string>;
  readonly positional: readonly string[];
}

export {testHelp} from "./cli/spec.js";

const journeyExtensions = [".ts", ".mts", ".js", ".mjs"];
const defaultJourneyTimeoutMs = 180_000;

interface JourneyResult {
  readonly name: string;
  readonly file: string;
  readonly passed: boolean;
  readonly seconds: number;
  readonly error?: string;
  /** The Player's PXPLAYER5031 report when the game could not start, extension lines remapped to .ts. */
  readonly bootFailure?: string;
  readonly logTail?: string;
  /** The end of what the Player wrote to stderr (a crash or sanitizer report), when the journey failed and it wrote any. */
  readonly stderrTail?: string;
  readonly dataRoot: string;
  readonly outputDirectory: string;
}

function isJourneyFile(name: string): boolean {
  return journeyExtensions.includes(extname(name)) && !name.endsWith(".d.ts") && !name.startsWith(".");
}

/**
 * A module that exports a journey: `export default` (a function or an
 * `export {x as default}`) or `export ... journey`. Others in
 * tests/journeys are helpers the journeys import, never run on their own.
 */
export function exportsJourney(source: string): boolean {
  const code = source.replace(/\/\*[\s\S]*?\*\//gu, "").replace(/(^|[^:"'`])\/\/.*$/gmu, "$1");
  return /\bexport\s+default\b/u.test(code) ||
    /\bexport\s*\{[^}]*\bas\s+(?:default|journey)\b[^}]*\}/u.test(code) ||
    /\bexport\s+(?:async\s+)?(?:function\s*\*?|const|let|var)\s+journey\b/u.test(code);
}

/** Lines of a Player log where an extension's script failed (PXJS7001: a command, Action or listener threw). */
export function scriptErrors(log: string): string[] {
  return log.split(/\r?\n/u).filter((line) => line.includes(" PXJS7001 "))
    .map((line) => line.slice(line.indexOf("PXJS7001 ")));
}

async function regularFile(path: string): Promise<boolean> {
  try { return (await stat(path)).isFile(); } catch { return false; }
}

async function readJsonObject(path: string): Promise<Record<string, unknown> | undefined> {
  try {
    const value: unknown = JSON.parse(await readFile(path, "utf8"));
    return typeof value === "object" && value !== null && !Array.isArray(value) ?
      value as Record<string, unknown> : undefined;
  } catch { return undefined; }
}

async function findJourneys(projectRoot: string, requested: readonly string[]): Promise<string[]> {
  const directory = join(projectRoot, "tests", "journeys");
  if (requested.length === 0) {
    let entries: string[];
    try { entries = await readdir(directory); }
    catch { throw new Error(`No journeys: ${directory} does not exist`); }
    const files: string[] = [];
    for (const name of entries.filter(isJourneyFile).sort()) {
      const file = join(directory, name);
      // A helper module the journeys import is not a journey.
      if (exportsJourney(await readFile(file, "utf8").catch(() => ""))) files.push(file);
    }
    if (files.length === 0) throw new Error(`No journeys in ${directory}`);
    return files;
  }
  const files: string[] = [];
  for (const name of requested) {
    const candidates = [resolve(name), ...journeyExtensions.map((extension) =>
      join(directory, name.endsWith(extension) ? name : `${name}${extension}`))];
    const found = await (async () => {
      for (const candidate of candidates) if (await regularFile(candidate)) return candidate;
      return undefined;
    })();
    if (found === undefined) throw new Error(`Journey not found: ${name} (looked in ${directory})`);
    files.push(found);
  }
  return files;
}

async function resolvePlayer(options: TestCommandOptions, projectRoot: string): Promise<string> {
  const explicit = options.values.get("player");
  if (explicit !== undefined) {
    const path = resolve(explicit);
    if (!await regularFile(path)) throw new Error(`--player ${path} is not a file`);
    return path;
  }
  const project = await readJsonObject(join(projectRoot, "prismatix.json"));
  const packageDirectory = options.values.get("package") !== undefined ?
    resolve(options.values.get("package")!) :
    typeof project?.id === "string" ? join(projectRoot, "dist", project.id) : undefined;
  if (packageDirectory === undefined)
    throw new Error("Name the Player with --player <exe> or the distribution with --package <dir>");
  // A distribution in the project folder is started only when this user's
  // CLI built it as it is (reuse-records.ts): a shared project could carry a
  // prebuilt Player of someone else's.
  const inside = relative(projectRoot, packageDirectory);
  if (inside !== "" && !inside.startsWith("..") && !isAbsolute(inside) &&
      !await reuseRecordMatches(packageDirectory))
    throw new Error(`${packageDirectory} was not built by prismatix on this computer (or changed since), so its Player ` +
      "is not started. Build it with `prismatix build --player <build>/PrismatiXPlayerQA" +
      (process.platform === "win32" ? ".exe" : "") + "`, or name a Player with --player");
  const distribution = project?.distribution as Record<string, unknown> | undefined;
  const suffix = process.platform === "win32" ? ".exe" : "";
  const names = [
    ...(typeof distribution?.executableName === "string" ? [distribution.executableName] : []),
    "PrismatiXPlayerQA", "PrismatiXPlayer"];
  // A macOS distribution keeps the Player in <Name>.app/Contents/MacOS.
  const bundles = process.platform !== "darwin" ? [] :
    (await readdir(packageDirectory).catch(() => [] as string[]))
      .filter(entry => entry.endsWith(".app")).map(entry => join(packageDirectory, entry, "Contents", "MacOS"));
  for (const directory of [packageDirectory, ...bundles])
    for (const name of names) {
      const path = join(directory, `${name}${suffix}`);
      if (await regularFile(path)) return path;
    }
  throw new Error(`No Player executable in ${packageDirectory}; pack the project with ` +
    "--player <build>/PrismatiXPlayerQA" + suffix + " or pass --player");
}

interface LoadedJourney {
  readonly run: Journey;
  /** The journey's own `export const timeoutMs`. */
  readonly timeoutMs?: number;
  /** `export const allowScriptErrors = true`: extension script errors do not fail it. */
  readonly allowScriptErrors?: boolean;
}

export async function loadJourney(file: string, scratch: string): Promise<LoadedJourney> {
  let module: Record<string, unknown>;
  try {
    module = await import(pathToFileURL(file).href) as Record<string, unknown>;
  } catch (error) {
    const code = (error as {code?: string}).code;
    if (![".ts", ".mts"].includes(extname(file)) ||
        (code !== "ERR_UNKNOWN_FILE_EXTENSION" && code !== "ERR_UNSUPPORTED_NODE_MODULES_TYPE_STRIPPING"))
      throw error;
    // Node without type stripping: transpile this one file.
    const ts = await import("typescript-compiler");
    const output = ts.transpileModule(await readFile(file, "utf8"), {fileName: file,
      compilerOptions: {module: ts.ModuleKind.ESNext, target: ts.ScriptTarget.ES2022}});
    const transpiled = join(scratch, `${basename(file, extname(file))}.mjs`);
    await writeFile(transpiled, output.outputText);
    module = await import(pathToFileURL(transpiled).href) as Record<string, unknown>;
  }
  const journey = module.default ?? module.journey;
  if (typeof journey !== "function")
    throw new Error(`${file} must export a default async function (px, context)`);
  const timeoutMs = module.timeoutMs;
  if (timeoutMs !== undefined && (typeof timeoutMs !== "number" || !Number.isInteger(timeoutMs) ||
      timeoutMs <= 0))
    throw new Error(`${file}: timeoutMs must be a positive whole number of milliseconds`);
  const allowScriptErrors = module.allowScriptErrors;
  if (allowScriptErrors !== undefined && typeof allowScriptErrors !== "boolean")
    throw new Error(`${file}: allowScriptErrors must be true or false`);
  return {run: journey as Journey, ...(timeoutMs === undefined ? {} : {timeoutMs}),
    ...(allowScriptErrors === true ? {allowScriptErrors} : {})};
}

export async function waitForPort(portFile: string, child: ChildProcess, exited: () => boolean,
  timeoutMs: number): Promise<number> {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (exited()) throw new Error(`The Player exited before opening QA IPC (code ${child.exitCode})`);
    try {
      const port = Number.parseInt((await readFile(portFile, "utf8")).trim(), 10);
      if (Number.isInteger(port) && port > 0) return port;
    } catch { /* not written yet */ }
    await new Promise((accept) => setTimeout(accept, 50));
  }
  throw new Error(`The Player did not open QA IPC within ${timeoutMs} ms; is it PrismatiXPlayerQA?`);
}

/** Player log positions in bundled TypeScript extensions, mapped back to their .ts lines. */
async function remapLog(text: string, projectRoot: string): Promise<string> {
  return (await projectExtensionRemapper(projectRoot))(text);
}

async function playerLogPaths(dataRoot: string): Promise<string[]> {
  const logs: string[] = [];
  try {
    for (const entry of (await readdir(dataRoot)).sort()) {
      const log = join(dataRoot, entry, "logs", "PrismatiXPlayer.log");
      if (await regularFile(log)) logs.push(log);
    }
  } catch { /* no data yet */ }
  return logs;
}

/** Where each Player log under a data root ends now: a journey reads only what it adds after. */
export async function playerLogOffsets(dataRoot: string): Promise<Map<string, number>> {
  const offsets = new Map<string, number>();
  for (const log of await playerLogPaths(dataRoot)) offsets.set(log, (await stat(log)).size);
  return offsets;
}

/**
 * The Player log a journey wrote: the part after `since` (the offsets before
 * the Player started), so a shared --data-root does not blame an earlier
 * journey's errors on this one. A log that is shorter than its offset was
 * started anew (rotated) and is read whole.
 */
export async function playerLog(dataRoot: string, since: ReadonlyMap<string, number> = new Map()):
  Promise<{path: string; text: string} | undefined> {
  const logs = await playerLogPaths(dataRoot);
  // The log this journey wrote to: the one that grew (a new one counts).
  let chosen: {path: string; text: string} | undefined;
  for (const path of logs) {
    const bytes = await readFile(path);
    const offset = since.get(path) ?? 0;
    const text = (bytes.length >= offset ? bytes.subarray(offset) : bytes).toString("utf8");
    if (chosen === undefined || (chosen.text === "" && text !== "")) chosen = {path, text};
  }
  return chosen;
}

function logTail(log: {path: string; text: string}, lines = 40): string {
  return `${log.path}:\n${log.text.split(/\r?\n/u).filter(Boolean).slice(-lines).join("\n")}`;
}

/**
 * The last "game could not start" report (PXPLAYER5031) in a Player log: the
 * diagnostic and the lines that continue it, such as a JavaScript stack.
 */
export function bootFailure(log: string): string | undefined {
  const lines = log.split(/\r?\n/u);
  let start = -1;
  for (let index = lines.length - 1; index >= 0 && start < 0; index -= 1)
    if (lines[index]!.includes("PXPLAYER5031 ")) start = index;
  if (start < 0) return undefined;
  const first = lines[start]!;
  const report = [first.slice(first.indexOf("PXPLAYER5031 "))];
  // Every log record starts with its "[time]"; other lines continue the report.
  for (const line of lines.slice(start + 1, start + 21)) {
    if (line.startsWith("[")) break;
    if (line.trim() !== "") report.push(line.trimEnd());
  }
  return report.join("\n");
}

function errorText(error: unknown): string {
  if (error instanceof Error) return error.stack ?? error.message;
  return String(error);
}

async function runJourney(file: string, player: string, options: TestCommandOptions,
  projectRoot: string, outputRoot: string, timeoutOverride: number | undefined): Promise<JourneyResult> {
  const name = basename(file, extname(file));
  const started = Date.now();
  const outputDirectory = join(outputRoot, name);
  await rm(outputDirectory, {recursive: true, force: true});
  await mkdir(outputDirectory, {recursive: true});
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-test-"));
  const sharedRoot = options.values.get("data-root");
  const dataRoot = sharedRoot !== undefined ? resolve(sharedRoot) : join(scratch, "user-data");
  await mkdir(dataRoot, {recursive: true});
  const logOffsets = await playerLogOffsets(dataRoot);
  const portFile = join(scratch, "qa-ipc.port");
  const workingDirectory = resolve(options.values.get("working-directory") ?? dirname(player));
  let exitCode: number | null | undefined;
  let child: ChildProcess | undefined;
  let client: PlayerTestClient | undefined;
  let failure: unknown;
  let connected = false;
  let stderr = "";
  const notes: string[] = [];
  let journey: LoadedJourney | undefined;
  try {
    journey = await loadJourney(file, scratch);
    const timeoutMs = timeoutOverride ?? journey.timeoutMs ?? defaultJourneyTimeoutMs;
    child = spawn(player, [], {cwd: workingDirectory, stdio: ["ignore", "ignore", "pipe"], windowsHide: false,
      env: {...process.env, PRISMATIX_PLAYER_DATA_ROOT: dataRoot,
        PRISMATIX_QA_IPC: "127.0.0.1:0", PRISMATIX_QA_IPC_PORT_FILE: portFile}});
    // The last 64 KiB the Player writes to stderr: what a crash, an abort or
    // a sanitizer says, which its own log cannot.
    child.stderr?.setEncoding("utf8");
    child.stderr?.on("data", (chunk: string) => { stderr = (stderr + chunk).slice(-65_536); });
    const exited = new Promise<void>((accept) => {
      child!.once("exit", (code) => { exitCode = code; accept(); });
      child!.once("error", (error) => { failure ??= error; exitCode = null; accept(); });
    });
    const port = await waitForPort(portFile, child, () => exitCode !== undefined, 60_000);
    connected = true;
    client = await PlayerTestClient.connect(port, outputDirectory);
    const context: JourneyContext = {name, file, projectRoot, outputDirectory, dataRoot,
      note: (message) => { notes.push(message); writeStdout(`  ${name}: ${message}\n`); }};
    let timer: NodeJS.Timeout | undefined;
    try {
      await Promise.race([
        Promise.resolve(journey!.run(client, context)),
        new Promise<never>((_, reject) => {
          timer = setTimeout(() => reject(new Error(`Journey timed out after ${timeoutMs} ms`)), timeoutMs);
        }),
        exited.then(() => { throw new Error(`The Player exited during the journey (code ${exitCode})`); }),
      ]);
    } finally { if (timer) clearTimeout(timer); }
    if (exitCode === undefined) await client.quit().catch(() => {});
    const closed = await Promise.race([exited.then(() => true),
      new Promise<boolean>((accept) => setTimeout(() => accept(false), 15_000))]);
    if (!closed) throw new Error("The Player did not exit within 15 s after quit");
    if (exitCode !== 0) throw new Error(`The Player exited with code ${exitCode}`);
    // A command, Action or listener that threw is logged and skipped by the
    // Player; the journey fails on it unless it says the errors are expected.
    const errors = journey.allowScriptErrors === true ? [] : scriptErrors((await playerLog(dataRoot, logOffsets))?.text ?? "");
    if (errors.length > 0)
      throw new Error(`Extension scripts failed during the journey (export const allowScriptErrors = true ` +
        `to accept it):\n${(await remapLog(errors.slice(0, 10).join("\n"), projectRoot))}` +
        (errors.length > 10 ? `\n... ${errors.length - 10} more` : ""));
  } catch (error) {
    failure ??= error;
  } finally {
    client?.close();
    if (child !== undefined && exitCode === undefined) child.kill();
  }
  const passed = failure === undefined;
  const log = passed ? undefined : await playerLog(dataRoot, logOffsets);
  // A Player that exits before opening its QA IPC usually could not start;
  // its own report says why better than the missing port does.
  const boot = log === undefined || connected ? undefined : bootFailure(log.text);
  const startFailure = boot === undefined ? undefined : await remapLog(boot, projectRoot);
  const result: JourneyResult = {name, file, passed, seconds: (Date.now() - started) / 1000,
    dataRoot, outputDirectory,
    ...(passed ? {} : {error: startFailure === undefined ? errorText(failure)
      : `The game could not start (Player exit code ${exitCode}): ${startFailure}`}),
    ...(startFailure === undefined ? {} : {bootFailure: startFailure}),
    ...(log === undefined ? {} : {logTail: await remapLog(logTail(log), projectRoot)}),
    ...(passed || stderr.trim() === "" ? {} : {stderrTail: stderr.trim()})};
  const keep = !passed || options.flags.has("keep-data") || sharedRoot !== undefined;
  if (!keep) await rm(scratch, {recursive: true, force: true}).catch(() => {});
  else if (sharedRoot !== undefined) await rm(portFile, {force: true}).catch(() => {});
  return result;
}

export async function testCommand(options: TestCommandOptions): Promise<number> {
  const json = options.flags.has("json");
  let results: JourneyResult[] = [];
  try {
    const projectRoot = resolve(options.values.get("project") ?? ".");
    const timeoutText = options.values.get("timeout");
    const timeoutMs = timeoutText === undefined ? undefined : Number(timeoutText);
    if (timeoutMs !== undefined && (!Number.isInteger(timeoutMs) || timeoutMs <= 0))
      throw new Error("--timeout must be a positive number of milliseconds");
    const journeys = await findJourneys(projectRoot, options.positional);
    const player = await resolvePlayer(options, projectRoot);
    const outputRoot = resolve(options.values.get("output") ?? join(projectRoot, ".prismatix", "test-results"));
    if (!json) writeStdout(`Player ${player}\n`);
    for (const file of journeys) {
      if (!json) writeStdout(`RUN  ${basename(file)}\n`);
      const result = await runJourney(file, player, options, projectRoot, outputRoot, timeoutMs);
      results = [...results, result];
      if (json) continue;
      writeStdout(`${result.passed ? "PASS" : "FAIL"} ${result.name} (${result.seconds.toFixed(1)} s)\n`);
      if (!result.passed) {
        writeStdout(`${result.error}\n`);
        if (result.logTail !== undefined) writeStdout(`--- Player log tail: ${result.logTail}\n---\n`);
        if (result.stderrTail !== undefined) writeStdout(`--- Player stderr: ${result.stderrTail}\n---\n`);
        writeStdout(`User data kept in ${result.dataRoot}\n`);
      }
    }
  } catch (error) {
    if (json) writeStdout(`${JSON.stringify({ok: false, error: String(error), journeys: results})}\n`);
    else writeStderr(`prismatix test: ${error instanceof Error ? error.message : String(error)}\n`);
    return 2;
  }
  const failed = results.filter((result) => !result.passed).length;
  if (json) writeStdout(`${JSON.stringify({ok: failed === 0, journeys: results})}\n`);
  else writeStdout(`${results.length - failed} passed, ${failed} failed\n`);
  return failed === 0 ? 0 : 1;
}
