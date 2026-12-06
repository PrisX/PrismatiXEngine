// The child process that evaluates TSX screens (see jsx-evaluate.ts). It is
// started with Node's permission model: it may read only the emitted modules,
// this file and the CLI's own authoring SDK (and its dependencies), may write
// only its result file, and may not start programs or workers, load addons,
// use WASI or the inspector. Before any screen runs it also takes away what
// the permission model of Node 22 and 24 leaves open: a screen may import
// only the emitted project modules and the SDK (no node: modules, packages or
// URLs), and fetch with its HTTP client, WebSocket, process.stdin (a socket),
// process.getBuiltinModule, process.binding, process.dlopen, process.execve,
// process.kill and process._debugProcess are removed. Its stdout and stderr
// are the null device.
//
// Started with `--wait <sdk>` (as the CLI always starts it) it loads the
// SDK, then waits for one line on stdin, which the CLI sends once the request
// is written, before it reads its request and runs it; a standby waits there
// until a screen needs it. One process still evaluates one request and exits,
// so nothing a screen does reaches another screen or project.
import {readFileSync, writeFileSync} from "node:fs";
import {registerHooks} from "node:module";
import {sep} from "node:path";
import {fileURLToPath} from "node:url";
import {format} from "node:util";

interface Request {
  readonly sdk: string;
  readonly result: string;
  readonly emitted: string;
  readonly trusted: readonly string[];
  readonly runner: string;
  readonly jobs: readonly {readonly entry: string; readonly path: string; readonly kind: "scene" | "component";
    readonly identities: boolean}[];
}

const stringify = JSON.stringify;
const [requestPath, mode, standbySdk] = process.argv.slice(2);
// A standby loads the SDK now and its request when the CLI says go; the
// CLI ending (stdin closing) ends it.
const preloaded = mode === "--wait" ? await import(standbySdk!) as typeof import("@prisx/prismatix-authoring-sdk") : undefined;
if (mode === "--wait") {
  const go = await new Promise<boolean>((accept) => {
    process.stdin.once("data", () => accept(true));
    process.stdin.once("end", () => accept(false));
    process.stdin.once("error", () => accept(false));
  });
  process.stdin.destroy();
  if (!go) process.exit(0);
}
const request = JSON.parse(readFileSync(requestPath!, "utf8")) as Request;
const fold = (path: string): string => process.platform === "win32" ? path.toLowerCase() : path;
const within = (path: string, folders: readonly string[]): boolean => {
  const value = fold(path);
  return folders.some((folder) => value === fold(folder) || value.startsWith(fold(folder).endsWith(sep) ? fold(folder) : fold(folder) + sep));
};
const filePath = (url: string): string | undefined => {
  if (!url.startsWith("file:")) return undefined;
  const parsed = new URL(url);
  parsed.search = ""; parsed.hash = "";
  return fileURLToPath(parsed);
};

// What any module may load: the emitted project modules and the SDK. Only
// the SDK's own modules (and this runner) may load node: modules.
registerHooks({
  resolve(specifier, context, nextResolve) {
    const parent = context.parentURL === undefined ? undefined : filePath(context.parentURL);
    const trustedParent = context.parentURL === undefined || context.parentURL === request.runner ||
      (parent !== undefined && within(parent, request.trusted));
    const resolved = nextResolve(specifier, context);
    if (resolved.url.startsWith("node:")) {
      if (trustedParent) return resolved;
    } else {
      const path = filePath(resolved.url);
      if (path !== undefined && (within(path, request.trusted) || within(path, [request.emitted]))) return resolved;
    }
    throw new Error(`A screen may import only @prisx/prismatix-authoring-sdk and the project's own modules, not ${specifier}`);
  },
});

const logs: {stream: "stdout" | "stderr"; text: string}[] = [];
let logBytes = 0;

try {
  const sdk = preloaded ?? await import(request.sdk) as typeof import("@prisx/prismatix-authoring-sdk");
  const write = writeFileSync;
  // fetch's HTTP client (undici) and everything Node loads it for. Pinning its
  // global dispatcher to nothing makes any later load of it fail, so no
  // route a global might take to it can make a request.
  for (const name of ["fetch", "WebSocket", "EventSource", "Request", "Response", "Headers", "FormData", "MessageEvent",
    "CloseEvent", "WebSocketStream"]) delete (globalThis as Record<string, unknown>)[name];
  Object.defineProperty(globalThis, Symbol.for("undici.globalDispatcher.1"), {value: undefined, writable: false, configurable: false});
  const unavailable = (): never => { throw new Error("This is not available to a screen"); };
  for (const name of ["getBuiltinModule", "binding", "_linkedBinding", "dlopen", "kill", "_kill", "execve", "loadEnvFile",
    "_debugProcess", "_debugEnd", "_getActiveHandles", "_getActiveRequests", "openStdin"])
    Object.defineProperty(process, name, {value: unavailable, writable: false, configurable: false});
  // stdin is a pipe from the CLI: a network socket, whose class could open connections.
  Object.defineProperty(process, "stdin", {get: unavailable, configurable: false});
  Object.defineProperty(process, "env", {value: {}, writable: false, configurable: false});
  for (const level of ["log", "info", "warn", "error", "debug", "trace"] as const) {
    const stream = level === "log" || level === "info" || level === "debug" ? "stdout" : "stderr";
    console[level] = (...values: unknown[]) => {
      if (logBytes > 64 * 1024) return;
      const text = format(...values);
      logBytes += text.length;
      logs.push({stream, text});
    };
  }
  const results: unknown[] = [];
  for (const job of request.jobs) {
    try {
      const module = await import(job.entry) as {readonly default?: unknown};
      let authored = module.default;
      if (typeof authored === "function") authored = (authored as () => unknown)();
      authored = await Promise.resolve(authored);
      if (authored === undefined) throw new TypeError("JSX UI modules must provide a default Scene or Component export");
      const nodeSources: unknown[] = [];
      const identities: unknown[] = [];
      let documentIdentity: unknown;
      const compiled = sdk.compileJsxUi(authored as Parameters<typeof sdk.compileJsxUi>[0], {path: job.path, kind: job.kind,
        onNodeSource: (index, location) => nodeSources.push([index,
          {fileName: location.fileName, lineNumber: location.lineNumber, columnNumber: location.columnNumber}]),
        ...(job.identities ? {
          onNodeIdentity: (index: number, identity: {id: string; seed: string; basis: string}) =>
            identities.push([index, {id: identity.id, seed: identity.seed, basis: identity.basis}]),
          onDocumentIdentity: (identity: {id: string; basis: string; authored: Record<string, string>}) => {
            documentIdentity = {id: identity.id, basis: identity.basis, authored: {...identity.authored}};
          }} : {})});
      results.push({ok: true, valid: compiled.valid, value: compiled.value, diagnostics: compiled.diagnostics,
        nodeSources, identities, ...(documentIdentity === undefined ? {} : {documentIdentity})});
    } catch (error) {
      results.push({ok: false, error: String(error)});
    }
  }
  write(request.result, stringify({results, logs}));
} catch (error) {
  writeFileSync(request.result, stringify({error: `The screen evaluator could not start: ${String(error)}`}));
}
