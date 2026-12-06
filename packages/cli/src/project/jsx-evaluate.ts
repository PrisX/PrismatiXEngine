// Evaluating emitted TSX screens. A screen is code: by default it runs in a
// child Node process under Node's permission model (jsx-evaluate-child.ts),
// which may read only the emitted modules and the CLI's own SDK, may write
// only its result file, and may not start programs or workers, load addons,
// use WASI or the inspector. PRISMATIX_UI_INPROCESS=1 evaluates screens inside
// the CLI process instead, for a project you trust (docs/security.md).
import {spawn} from "node:child_process";
import {realpathSync, rmSync} from "node:fs";
import {lstat, mkdtemp, readFile, realpath, stat, writeFile} from "node:fs/promises";
import * as nodeModule from "node:module";
import {tmpdir} from "node:os";
import {basename, dirname, join} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";
import {type AuthoringDiagnostic, compileJsxUi, type UiDocumentIdentity, type UiNodeIdentity} from "@prisx/prismatix-authoring-sdk";
import {onStop, writeStderr, writeStdout} from "../cli/io.js";

export interface JsxNodeLocation {readonly fileName: string; readonly lineNumber: number; readonly columnNumber: number}

/** What evaluating one screen produced, as plain JSON. */
export type JsxEvaluation =
  | {readonly ok: true; readonly valid: boolean; readonly value: unknown;
    readonly diagnostics: AuthoringDiagnostic[]; readonly nodeSources: [number, JsxNodeLocation][];
    readonly identities: [number, UiNodeIdentity][]; readonly documentIdentity?: UiDocumentIdentity}
  | {readonly ok: false; readonly error: string};

export interface JsxEvaluationRequest {
  /** The emitted entry module. */
  readonly entry: string;
  readonly path: string;
  readonly kind: "scene" | "component";
  /** Report node and document identities (`ui compile`). */
  readonly identities: boolean;
}

/** Whether a value of PRISMATIX_UI_INPROCESS turns the child process off: only 1, true, yes or on. */
export function parseInProcess(value: string | undefined): boolean {
  return ["1", "true", "yes", "on"].includes((value ?? "").trim().toLowerCase());
}

// Read once, when the CLI is loaded, like PRISMATIX_NO_DELEGATE.
const inProcessAtStart = parseInProcess(process.env.PRISMATIX_UI_INPROCESS);

/** PRISMATIX_UI_INPROCESS=1: screens run inside the CLI process (only for projects you trust). */
export function uiEvaluationInProcess(): boolean {
  return inProcessAtStart;
}

const runner = fileURLToPath(new URL("./jsx-evaluate-child.js", import.meta.url));
const sdkEntry = import.meta.resolve("@prisx/prismatix-authoring-sdk");
/** Longest a batch of screens may take before the child is stopped. */
const evaluationTimeoutMs = 120_000;

/** Evaluates screens inside this process (PRISMATIX_UI_INPROCESS=1). */
export async function evaluateInProcess(requests: readonly JsxEvaluationRequest[]): Promise<JsxEvaluation[]> {
  const results: JsxEvaluation[] = [];
  for (const request of requests) {
    try {
      const module = await import(`${pathToFileURL(request.entry).href}?build=${Date.now()}`) as {readonly default?: unknown};
      let authored = module.default;
      if (typeof authored === "function") authored = (authored as () => unknown)();
      authored = await Promise.resolve(authored);
      if (authored === undefined) throw new TypeError("JSX UI modules must provide a default Scene or Component export");
      const nodeSources: [number, JsxNodeLocation][] = [];
      const identities: [number, UiNodeIdentity][] = [];
      let documentIdentity: UiDocumentIdentity | undefined;
      const compiled = compileJsxUi(authored as Parameters<typeof compileJsxUi>[0], {path: request.path, kind: request.kind,
        onNodeSource: (index, location) => nodeSources.push([index, location]),
        ...(request.identities ? {
          onNodeIdentity: (index: number, identity: UiNodeIdentity) => identities.push([index, identity]),
          onDocumentIdentity: (identity: UiDocumentIdentity) => { documentIdentity = identity; }} : {})});
      results.push({ok: true, valid: compiled.valid, value: compiled.value, diagnostics: [...compiled.diagnostics],
        nodeSources, identities, ...(documentIdentity === undefined ? {} : {documentIdentity})});
    } catch (error) {
      results.push({ok: false, error: String(error)});
    }
  }
  return results;
}

let readableRoots: Promise<string[]> | undefined;

/**
 * Where Node finds package `name` from `packageRoot`: the first
 * `<folder>/node_modules/<name>` up the tree that exists, as that path (in
 * pnpm's layout a link beside the package, not inside it).
 */
async function dependencyLocation(packageRoot: string, name: string): Promise<string | undefined> {
  for (let folder = packageRoot; ; folder = dirname(folder)) {
    if (basename(folder) !== "node_modules") {
      const candidate = join(folder, "node_modules", ...name.split("/"));
      if (await lstat(candidate).then(() => true, () => false)) return candidate;
    }
    if (dirname(folder) === folder) return undefined;
  }
}

/**
 * The paths the child may read besides the emitted modules: this CLI's
 * authoring SDK package and every package it depends on, found from the
 * SDK's own location (never from the project), each by every spelling Node
 * may reach it by: as looked up, by its real path, and by the real path
 * Node's module resolver computes, which resolves links but keeps Windows
 * 8.3 short names (C:\Users\RUNNER~1\...: a CLI installed under such
 * a path imports the SDK from there).
 */
export function sdkReadableRoots(): Promise<string[]> {
  return readableRoots ??= (async () => {
    const spellings = async (path: string): Promise<string[]> => {
      const found = [path, await realpath(path)];
      try { found.push(realpathSync(path)); } catch { /* realpath above found it */ }
      return [...new Set(found)];
    };
    const sdkLookup = join(dirname(fileURLToPath(sdkEntry)), "..", "..");
    const roots = new Set<string>();
    const visited = new Set<string>();
    const visit = async (packageRoot: string): Promise<void> => {
      const names = await spellings(packageRoot);
      for (const name of names) roots.add(name);
      const real = await realpath(packageRoot);
      if (visited.has(real)) return;
      visited.add(real);
      const manifest = JSON.parse(await readFile(join(real, "package.json"), "utf8")) as
        {dependencies?: Record<string, string>};
      for (const dependency of Object.keys(manifest.dependencies ?? {})) {
        for (const from of names) {
          const location = await dependencyLocation(from, dependency);
          // An optional dependency that is not installed.
          if (location !== undefined) await visit(location);
        }
      }
    };
    await visit(sdkLookup);
    return [...roots];
  })();
}

/** The permission flag this Node spells: --permission (stable since 22.13), else the experimental one. */
function permissionFlag(): string {
  if (process.allowedNodeEnvironmentFlags.has("--permission")) return "--permission";
  if (process.allowedNodeEnvironmentFlags.has("--experimental-permission")) return "--experimental-permission";
  throw new Error(`Node.js ${process.version} has no permission model, so TSX screens cannot be evaluated in a ` +
    "child process; use Node.js 22.15 or later, or set PRISMATIX_UI_INPROCESS=1 for a project you trust");
}

/** Whether this Node's permission model also refuses network access (no --allow-net given). */
export function permissionModelCoversNetwork(): boolean {
  return process.allowedNodeEnvironmentFlags.has("--allow-net");
}

/** The environment the child gets: none of the user's, so NODE_OPTIONS cannot loosen it and no secret is visible. */
function childEnvironment(): NodeJS.ProcessEnv {
  const environment: NodeJS.ProcessEnv = {};
  for (const name of ["SystemRoot", "windir", "TZ", "LANG", "LC_ALL"])
    if (process.env[name] !== undefined) environment[name] = process.env[name];
  return environment;
}

/** One child process that evaluates one request: started for it, or as a standby that waits for one. */
export interface JsxEvaluator {
  /** Where the emitted modules go: the only folder the child may read besides the SDK. */
  readonly folder: string;
  /** The SDK and Node the child loaded. */
  readonly key: string;
  readonly alive: () => boolean;
  /** Evaluates `requests` (their modules emitted in `folder`); the child then exits. */
  readonly evaluate: (requests: readonly JsxEvaluationRequest[]) => Promise<JsxEvaluation[]>;
  /** Stops the child and removes its folder. */
  readonly discard: () => void;
}

/** What a standby was started with: this Node and the SDK's build on disk. */
async function evaluatorKey(): Promise<string> {
  const sdk = await stat(fileURLToPath(sdkEntry)).catch(() => undefined);
  return [process.execPath, process.version, sdk?.size ?? 0, sdk?.mtimeMs ?? 0].join("|");
}

/**
 * Starts the evaluating child for `temp` under the permission model: it may
 * read only `temp`, its runner and the CLI's SDK, and write only its result
 * file. It loads the SDK and waits until evaluate() has written its request
 * and says go: a child that read the request as it started could find it not
 * yet written under load. A `standby` also never keeps the CLI running.
 */
export async function startJsxEvaluator(temp: string, standby = false): Promise<JsxEvaluator> {
  if (typeof (nodeModule as {registerHooks?: unknown}).registerHooks !== "function")
    throw new Error(`Node.js ${process.version} has no module.registerHooks; use Node.js 22.15 or later`);
  const folder = await realpath(temp);
  const key = await evaluatorKey();
  const requestPath = join(folder, "evaluate-request.json");
  const resultPath = join(folder, "evaluate-result.json");
  const trusted = await sdkReadableRoots();
  const runnerPath = await realpath(runner);
  const flags = [permissionFlag(), `--allow-fs-read=${folder}`, `--allow-fs-read=${runnerPath}`,
    ...trusted.map((root) => `--allow-fs-read=${root}`), `--allow-fs-write=${resultPath}`];
  const child = spawn(process.execPath, [...flags, runnerPath, requestPath, "--wait", sdkEntry],
    // Not in `folder`, which is removed while a standby may still be ending.
    {cwd: dirname(folder), env: childEnvironment(), stdio: ["pipe", "ignore", "ignore"], windowsHide: true});
  const ended = new Promise<number | string>((accept) => {
    child.once("error", (error) => accept(`could not start: ${String(error)}`));
    child.once("close", (status, signal) => accept(status ?? signal ?? "ended"));
  });
  // A standby never keeps the CLI running; stdin closing ends it.
  if (standby) { child.unref(); (child.stdin as {unref?: () => void} | null)?.unref?.(); }
  let used = false;
  const evaluator: JsxEvaluator = {
    folder, key,
    alive: () => !used && child.exitCode === null && child.signalCode === null,
    evaluate: async (requests) => {
      used = true;
      await writeFile(requestPath, JSON.stringify({sdk: sdkEntry, result: resultPath, emitted: folder, trusted,
        runner: pathToFileURL(runnerPath).href,
        // By real path, as the permission flags name them (a temporary folder may be reached by a short name).
        jobs: await Promise.all(requests.map(async (request) =>
          ({...request, entry: pathToFileURL(await realpath(request.entry)).href})))}), "utf8");
      child.stdin?.end("go\n");
      const releaseStop = onStop(() => { child.kill(); });
      const timer = setTimeout(() => { child.kill(); }, evaluationTimeoutMs);
      let code: number | string;
      try { code = await ended; }
      finally { clearTimeout(timer); releaseStop(); }
      if (child.killed && typeof code !== "number") code = `stopped after ${evaluationTimeoutMs / 1000} s or by the user`;
      return readEvaluation(requests, code, resultPath);
    },
    discard: () => {
      used = true;
      child.kill();
      try { rmSync(folder, {recursive: true, force: true}); } catch { /* the system's temporary folder is cleaned later */ }
    },
  };
  return evaluator;
}

/**
 * Evaluates screens in one child process under the permission model and
 * returns what it wrote to its result file. `temp` holds the emitted
 * modules; the request and result files go there too.
 */
export async function evaluateInChild(requests: readonly JsxEvaluationRequest[], temp: string): Promise<JsxEvaluation[]> {
  return (await startJsxEvaluator(temp)).evaluate(requests);
}

// One standby per CLI process (the Studio keeps a CLI worker running): the
// next single-screen compile finds a child that has already started and
// loaded the SDK. It is replaced when the SDK's build or Node changes.
let standby: Promise<JsxEvaluator | undefined> | undefined;
let waitingStandby: JsxEvaluator | undefined;
let exitHook = false;

function startStandby(): void {
  standby = (async () => {
    const folder = await mkdtemp(join(tmpdir(), "prismatix-jsx-"));
    try {
      return waitingStandby = await startJsxEvaluator(folder, true);
    } catch {
      rmSync(folder, {recursive: true, force: true});
      return undefined;
    }
  })().catch(() => undefined);
  if (!exitHook) {
    exitHook = true;
    // The standby and its folder end with the CLI.
    process.once("exit", () => { waitingStandby?.discard(); });
  }
}

/**
 * An evaluator for one screen whose modules are emitted into its `folder`:
 * the waiting standby when it matches this SDK and Node, else a new child;
 * a new standby starts behind it. The caller evaluates with it or discards it.
 */
export async function leaseJsxEvaluator(): Promise<JsxEvaluator> {
  const waiting = await standby;
  standby = undefined;
  if (waitingStandby === waiting) waitingStandby = undefined;
  startStandby();
  if (waiting !== undefined) {
    if (waiting.alive() && waiting.key === await evaluatorKey()) return waiting;
    waiting.discard();
  }
  return startJsxEvaluator(await mkdtemp(join(tmpdir(), "prismatix-jsx-")), true);
}

async function readEvaluation(requests: readonly JsxEvaluationRequest[], code: number | string,
  resultPath: string): Promise<JsxEvaluation[]> {
  const failure = (why: string): JsxEvaluation[] => requests.map(() => ({ok: false, error: why}));
  if (typeof code === "string") return failure(`Evaluating the screen ${code}`);
  let text: string;
  try {
    const size = (await stat(resultPath)).size;
    if (size > requests.length * 64 * 1024 * 1024) return failure("The screen's result is too large");
    text = await readFile(resultPath, "utf8");
  } catch {
    return failure(`Evaluating the screen ended (exit code ${code}) without a result; a screen may not call process.exit`);
  }
  let parsed: unknown;
  try { parsed = JSON.parse(text); } catch { return failure("The screen's result is not JSON"); }
  const body = parsed !== null && typeof parsed === "object" ? parsed as {results?: unknown; logs?: unknown; error?: unknown} : {};
  if (typeof body.error === "string") return failure(body.error);
  if (!Array.isArray(body.results) || body.results.length !== requests.length) return failure("The screen's result is malformed");
  // A screen's console output, where console.log and console.error put it in the CLI process.
  for (const line of Array.isArray(body.logs) ? body.logs as unknown[] : []) {
    const entry = line !== null && typeof line === "object" ? line as {stream?: unknown; text?: unknown} : {};
    if (typeof entry.text !== "string") continue;
    (entry.stream === "stdout" ? writeStdout : writeStderr)(`${entry.text}\n`);
  }
  return body.results.map((item: unknown): JsxEvaluation => {
    const value = item !== null && typeof item === "object" ? item as Record<string, unknown> : {};
    if (value.ok !== true) return {ok: false, error: typeof value.error === "string" ? value.error : "The screen could not be evaluated"};
    return {ok: true, valid: value.valid === true, value: value.value,
      diagnostics: Array.isArray(value.diagnostics) ? value.diagnostics as AuthoringDiagnostic[] : [],
      nodeSources: Array.isArray(value.nodeSources) ? (value.nodeSources as unknown[]).filter(locationEntry) : [],
      identities: Array.isArray(value.identities) ? (value.identities as unknown[]).filter(identityEntry) : [],
      ...(documentIdentityEntry(value.documentIdentity) ? {documentIdentity: value.documentIdentity} : {})};
  });
}

function locationEntry(value: unknown): value is [number, JsxNodeLocation] {
  if (!Array.isArray(value) || value.length !== 2 || !Number.isSafeInteger(value[0])) return false;
  const location = value[1] as Partial<JsxNodeLocation> | null;
  return location !== null && typeof location === "object" && typeof location.fileName === "string" &&
    typeof location.lineNumber === "number" && typeof location.columnNumber === "number";
}

function identityEntry(value: unknown): value is [number, UiNodeIdentity] {
  if (!Array.isArray(value) || value.length !== 2 || !Number.isSafeInteger(value[0])) return false;
  const identity = value[1] as Partial<UiNodeIdentity> | null;
  return identity !== null && typeof identity === "object" && typeof identity.id === "string" &&
    typeof identity.seed === "string" && typeof identity.basis === "string";
}

function documentIdentityEntry(value: unknown): value is UiDocumentIdentity {
  const identity = value as Partial<UiDocumentIdentity> | null | undefined;
  return identity !== null && typeof identity === "object" && typeof identity.id === "string" &&
    typeof identity.basis === "string" && identity.authored !== null && typeof identity.authored === "object";
}
