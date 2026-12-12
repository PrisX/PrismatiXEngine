// A local static host for a Web export (`prismatix publish web --serve`):
// serves the exact folder that will be uploaded, on 127.0.0.1 only. With
// headers (the default) each response carries what the export's `_headers`
// asks for, as Netlify and Cloudflare Pages do; without them it answers as
// GitHub Pages and itch.io do (content types only), which the game must
// also run on. (scripts/serve-web-export.mjs is the checkout's copy for the
// browser tests.)

import {createReadStream, readFileSync} from "node:fs";
import {stat} from "node:fs/promises";
import {createServer, type Server} from "node:http";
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
  ".mp4": "video/mp4", ".gz": "application/gzip"};

/** A server for `directory`; `headers` false answers without `_headers`. Not yet listening. */
export function webBuildServer(directory: string, options: {readonly headers?: boolean} = {}): Server {
  const root = resolve(directory);
  const rules = options.headers === false ? [] : parseHeaders(readFileSync(join(root, "_headers"), "utf8"));
  return createServer((request, response) => {
    void (async () => {
      try {
        const pathname = decodeURIComponent(new URL(request.url ?? "/", "http://localhost").pathname);
        const path = join(root, pathname.endsWith("/") ? `${pathname}index.html` : pathname);
        const within = relative(root, path);
        if (within === ".." || within.startsWith(`..${sep}`) || isAbsolute(within) || within === "_headers")
          throw new Error("Invalid path");
        const file = await stat(path);
        if (!file.isFile()) throw new Error("Not a file");
        response.writeHead(200, {"Content-Type": types[extname(path).toLowerCase()] ?? "application/octet-stream",
          ...headersFor(rules, pathname), "Content-Length": String(file.size)});
        if (request.method === "HEAD") response.end();
        else createReadStream(path).pipe(response);
      } catch {
        response.writeHead(404, {"Content-Type": "text/plain; charset=utf-8"});
        response.end("Not found");
      }
    })();
  });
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
