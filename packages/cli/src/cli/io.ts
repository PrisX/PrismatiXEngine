// The surroundings of one command invocation: where its output goes, whether
// it speaks NDJSON, its working directory and how it learns to stop. The
// `prismatix` binary runs one invocation against the real process; the
// programmatic API (src/api.ts) runs many in one process, each with its own,
// so nothing one command sets leaks into the next.
import {AsyncLocalStorage} from "node:async_hooks";
import {resolve} from "node:path";

export type OutputStream = "stdout" | "stderr";

export interface Invocation {
  /** `--json`: results and records are NDJSON. */
  readonly json: boolean;
  /** Where relative paths and the default project resolve from. */
  readonly cwd: string;
  /** Prompts may be shown (a terminal, not CI, not --json, not the API). */
  readonly interactive: boolean;
  /** Writes output; false asks the caller to wait for the process stream's "drain", as stream.write does. */
  readonly write: (stream: OutputStream, text: string | Uint8Array) => boolean;
  /** Whether text written to `stream` may carry ANSI colours. */
  readonly colors: (stream: OutputStream) => boolean;
  /** Calls `handler` once on Ctrl+C, SIGTERM or an aborted API signal; returns its removal. */
  readonly onStop: (handler: () => void) => () => void;
  /** `dev --json` and `run --json` tag every stderr record with an `event`. */
  taggedRecords: boolean;
  /** How loading a project treats authored native libraries: builds sign them, validate only checks. */
  nativeSigningMode: "check" | "sign";
  /** Runtime manifests a compile read (UI types, input keys), for `run --dev`'s unchanged check. */
  readonly runtimeManifestInputs: Set<string>;
}

const storage = new AsyncLocalStorage<Invocation>();

function processStop(handler: () => void): () => void {
  let called = false;
  const once = (): void => {
    if (called) return;
    called = true;
    release();
    handler();
  };
  const release = (): void => {
    process.removeListener("SIGINT", once);
    process.removeListener("SIGTERM", once);
  };
  process.on("SIGINT", once);
  process.on("SIGTERM", once);
  return release;
}

/** Colour on a terminal only, unless NO_COLOR or FORCE_COLOR (https://no-color.org) say otherwise. */
export function terminalColors(stream: OutputStream, environment: NodeJS.ProcessEnv = process.env): boolean {
  if (environment.NO_COLOR !== undefined && environment.NO_COLOR !== "") return false;
  if (environment.FORCE_COLOR !== undefined) return environment.FORCE_COLOR !== "0" && environment.FORCE_COLOR !== "false";
  return Boolean((stream === "stdout" ? process.stdout : process.stderr).isTTY) && environment.TERM !== "dumb";
}

/** An invocation on the real process streams and signals. */
export function processInvocation(json = false): Invocation {
  return {
    json, interactive: true,
    get cwd() { return process.cwd(); },
    write: (stream, text) => (stream === "stdout" ? process.stdout : process.stderr).write(text),
    colors: (stream) => terminalColors(stream),
    onStop: processStop,
    taggedRecords: false, nativeSigningMode: "sign", runtimeManifestInputs: new Set(),
  };
}

let fallback: Invocation | undefined;

/** The current invocation; code running outside one (tests, library use) gets the process. */
export function invocation(): Invocation {
  return storage.getStore() ?? (fallback ??= processInvocation());
}

/** Runs `body` as `value`: every output, stop request and setting below it belongs to `value`. */
export function runInvocation<T>(value: Invocation, body: () => Promise<T>): Promise<T> {
  return storage.run(value, body);
}

export const machineOutput = (): boolean => invocation().json;
export const writeStdout = (text: string | Uint8Array): boolean => invocation().write("stdout", text);
export const writeStderr = (text: string | Uint8Array): boolean => invocation().write("stderr", text);
export const onStop = (handler: () => void): (() => void) => invocation().onStop(handler);
export const currentDirectory = (): string => invocation().cwd;

/**
 * path.resolve from the invocation's working directory. The CLI modules
 * import it as `resolve`, so a relative path an API caller passes resolves
 * against its `cwd` option, exactly as the binary resolves it against the
 * shell's; with the binary both are process.cwd().
 */
export function resolvePath(...segments: string[]): string {
  return resolve(invocation().cwd, ...segments);
}
