// A local static host for a Web export (`prismatix publish web --serve`):
// serves the exact folder that will be uploaded, on 127.0.0.1 only. With
// headers (the default) each response carries what the export's `_headers`
// asks for, as Netlify and Cloudflare Pages do; without them it answers as
// GitHub Pages and itch.io do (content types only), which the game must
// also run on. This is the one implementation: scripts/serve-web-export.mjs,
// the checkout's server for the browser tests, imports it from the built CLI.

import {execFile} from "node:child_process";
import {createReadStream, readFileSync} from "node:fs";
import {stat} from "node:fs/promises";
import {createServer, type Server} from "node:http";
import {connect} from "node:net";
import {extname, isAbsolute, join, relative, resolve, sep} from "node:path";

interface HeaderRule {
  readonly pattern: string;
  readonly set: [string, string][];
  readonly detach: string[];
}

/** Parses `_headers`: a URL pattern on its own line, then indented `Name: value` or `! Name` lines. */
export function parseHeaders(text: string): HeaderRule[] {
  const rules: HeaderRule[] = [];
  for (const [index, raw] of text.split(/\r?\n/u).entries()) {
    const line = raw.replace(/\s+$/u, "");
    if (line === "" || line.trimStart().startsWith("#")) continue;
    if (!/^\s/u.test(line)) {
      if (!line.startsWith("/")) throw new Error(`_headers line ${index + 1}: a rule starts with a path: ${line}`);
      rules.push({pattern: line, set: [], detach: []});
      continue;
    }
    const rule = rules.at(-1);
    if (rule === undefined) throw new Error(`_headers line ${index + 1}: a header before any path`);
    const detach = /^\s*!\s*([!#$%&'*+.^_`|~0-9A-Za-z-]+)\s*$/u.exec(line);
    if (detach !== null) { rule.detach.push(detach[1]!.toLowerCase()); continue; }
    const header = /^\s*([!#$%&'*+.^_`|~0-9A-Za-z-]+):\s*(.+)$/u.exec(line);
    if (header === null) throw new Error(`_headers line ${index + 1}: not a header: ${line.trim()}`);
    rule.set.push([header[1]!, header[2]!]);
  }
  return rules;
}

const escape = (text: string): string => text.replace(/[.+?^${}()|[\]\\]/gu, "\\$&");
function matches(pattern: string, pathname: string): boolean {
  const source = pattern.split(/(\*|:[A-Za-z]\w*)/u).map((part) =>
    part === "*" ? ".*" : part.startsWith(":") && part.length > 1 ? "[^/]+" : escape(part)).join("");
  return new RegExp(`^${source}$`, "u").test(pathname);
}

/** The headers `_headers` gives a path (Cloudflare Pages' rules: all matching rules, `!` drops, repeats join). */
export function headersFor(rules: readonly HeaderRule[], pathname: string): Record<string, string> {
  const headers = new Map<string, {name: string; value: string}>();
  for (const rule of rules) {
    if (!matches(rule.pattern, pathname)) continue;
    for (const name of rule.detach) headers.delete(name);
    for (const [name, value] of rule.set) {
      const key = name.toLowerCase();
      const previous = headers.get(key);
      headers.set(key, previous ? {name: previous.name, value: `${previous.value}, ${value}`} : {name, value});
    }
  }
  return Object.fromEntries([...headers.values()].map(({name, value}) => [name, value]));
}

const types: Readonly<Record<string, string>> = {".html": "text/html; charset=utf-8",
  ".mjs": "text/javascript; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
  ".json": "application/json", ".wasm": "application/wasm", ".png": "image/png", ".ico": "image/x-icon",
  ".svg": "image/svg+xml", ".txt": "text/plain; charset=utf-8", ".md": "text/markdown; charset=utf-8",
  ".mp4": "video/mp4", ".gz": "application/gzip", ".webmanifest": "application/manifest+json"};

export interface WebBuildServerOptions {
  /** False answers without `_headers`, as GitHub Pages and itch.io do. */
  readonly headers?: boolean;
  /** Bodies served instead of the files at these URL paths (the browser tests' fault injection). */
  readonly overrides?: ReadonlyMap<string, string | Uint8Array>;
}

/** A server for `directory`. Not yet listening. */
export function webBuildServer(directory: string, options: WebBuildServerOptions = {}): Server {
  const root = resolve(directory);
  const overrides = options.overrides ?? new Map<string, string | Uint8Array>();
  const rules = options.headers === false ? [] : parseHeaders(readFileSync(join(root, "_headers"), "utf8"));
  return createServer((request, response) => {
    void (async () => {
      try {
        const pathname = decodeURIComponent(new URL(request.url ?? "/", "http://localhost").pathname);
        const path = join(root, pathname.endsWith("/") ? `${pathname}index.html` : pathname);
        const within = relative(root, path);
        if (within === ".." || within.startsWith(`..${sep}`) || isAbsolute(within) || within === "_headers")
          throw new Error("Invalid path");
        const override = overrides.get(pathname);
        const size = override === undefined ? await fileSize(path) : Buffer.byteLength(override);
        response.writeHead(200, {"Content-Type": types[extname(path).toLowerCase()] ?? "application/octet-stream",
          ...headersFor(rules, pathname), "Content-Length": String(size)});
        if (request.method === "HEAD") response.end();
        else if (override !== undefined) response.end(override);
        else createReadStream(path).pipe(response);
      } catch {
        response.writeHead(404, {"Content-Type": "text/plain; charset=utf-8"});
        response.end("Not found");
      }
    })();
  });
}

async function fileSize(path: string): Promise<number> {
  const file = await stat(path);
  if (!file.isFile()) throw new Error("Not a file");
  return file.size;
}

/** Starts serving on 127.0.0.1 (port 0: any free one); resolves with the address. */
export function listen(server: Server, port: number): Promise<string> {
  return new Promise((accept, reject) => {
    server.once("error", reject);
    server.listen(port, "127.0.0.1", () => {
      const address = server.address();
      accept(`http://127.0.0.1:${typeof address === "object" && address !== null ? address.port : port}/`);
    });
  });
}

/** Why a port could not be listened on, in an author's words. */
export function portProblem(port: number, error: unknown): string {
  const code = (error as NodeJS.ErrnoException | undefined)?.code;
  if (code === "EADDRINUSE") return `port ${port} is in use by another program`;
  if (code === "EACCES") return `port ${port} may not be used here (Windows reserves some port ranges for ` +
    "Hyper-V, WSL and Docker; ports below 1024 need administrator rights elsewhere)";
  if (code === "EADDRNOTAVAIL") return `127.0.0.1:${port} is not available on this computer`;
  return `port ${port} could not be used (${error instanceof Error ? error.message : String(error)})`;
}

/** Whether a program answers on 127.0.0.1:`port` (a connection is accepted within a moment). */
export function portAnswers(port: number, timeoutMs = 400): Promise<boolean> {
  return new Promise((accept) => {
    const socket = connect({host: "127.0.0.1", port});
    const done = (answer: boolean) => { socket.destroy(); accept(answer); };
    socket.setTimeout(timeoutMs, () => done(false));
    socket.once("connect", () => done(true));
    socket.once("error", () => done(false));
  });
}

/** Windows' excluded TCP port ranges (netsh int ipv4 show excludedportrange): [start, end] pairs. */
export function excludedPortRanges(netshOutput: string): Array<readonly [number, number]> {
  const ranges: Array<readonly [number, number]> = [];
  for (const match of netshOutput.matchAll(/^\s*(\d{1,5})\s+(\d{1,5})\b/gmu))
    ranges.push([Number(match[1]), Number(match[2])]);
  return ranges;
}

/**
 * Why a port could not be listened on, telling apart on Windows a port
 * another program holds (EACCES too when it listens on every address) from
 * one Windows reserves: a program that answers there holds it; otherwise
 * the excluded ranges say whether Windows reserves it.
 */
export async function explainPortProblem(port: number, error: unknown,
    probes: {answers?: (port: number) => Promise<boolean>; excluded?: () => Promise<string | undefined>} = {}): Promise<string> {
  const code = (error as NodeJS.ErrnoException | undefined)?.code;
  if (code !== "EACCES" || port === 0) return portProblem(port, error);
  if (await (probes.answers ?? portAnswers)(port)) return `port ${port} is in use by another program`;
  const table = await (probes.excluded ?? windowsExcludedPorts)();
  const range = table === undefined ? undefined : excludedPortRanges(table).find(([start, end]) => port >= start && port <= end);
  if (range !== undefined)
    return `port ${port} is reserved by Windows (excluded range ${range[0]}-${range[1]}, often for Hyper-V, WSL or Docker)`;
  return portProblem(port, error);
}

async function windowsExcludedPorts(): Promise<string | undefined> {
  if (process.platform !== "win32") return undefined;
  return await new Promise((accept) => {
    execFile("netsh", ["interface", "ipv4", "show", "excludedportrange", "protocol=tcp"], {windowsHide: true, timeout: 3000},
      (failure, stdout) => accept(failure ? undefined : stdout));
  });
}

export type ServeAttempt =
  | {readonly ok: true; readonly server: Server; readonly url: string; readonly fallbackFrom?: {port: number; problem: string}}
  | {readonly ok: false; readonly problem: string};

/**
 * Listens on `port`; when that fails for any reason (taken, or refused as on
 * Windows' excluded port ranges) and the author did not choose the port,
 * listens on any free one instead. A chosen port that fails is the answer.
 */
export async function listenWithFallback(make: () => Server, port: number, chosen: boolean,
    start: (server: Server, port: number) => Promise<string> = listen): Promise<ServeAttempt> {
  const first = make();
  try { return {ok: true, server: first, url: await start(first, port)}; }
  catch (error) {
    first.close();
    const problem = await explainPortProblem(port, error);
    if (chosen || port === 0) return {ok: false, problem};
    const second = make();
    try { return {ok: true, server: second, url: await start(second, 0), fallbackFrom: {port, problem}}; }
    catch (fallback) {
      second.close();
      return {ok: false, problem: `${problem}, and no free port was given either (${portProblem(0, fallback)})`};
    }
  }
}
