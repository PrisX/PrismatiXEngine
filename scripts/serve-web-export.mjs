import {createServer} from "node:http";
import {createReadStream, readFileSync} from "node:fs";
import {stat} from "node:fs/promises";
import {resolve, join, relative, extname, isAbsolute, sep} from "node:path";
import {pathToFileURL} from "node:url";

// A local static host for a Web export that behaves like the hosts the export
// targets (Cloudflare Pages, Netlify): its response headers come from the
// export's own `_headers` file, so a test fails when that file is wrong.
// {headers: false} answers as GitHub Pages and itch.io do, without them.
// (`prismatix publish web --serve` is the CLI's copy, packages/cli/src/web-serve.ts.)

/** Parses `_headers`: a URL pattern on its own line, then indented `Name: value` or `! Name` lines. */
export function parseHeaders(text) {
  const rules = [];
  for (const [index, raw] of text.split(/\r?\n/u).entries()) {
    const line = raw.replace(/\s+$/u, "");
    if (line === "" || line.trimStart().startsWith("#")) continue;
    if (!/^\s/u.test(line)) {
      if (!line.startsWith("/")) throw new Error(`_headers line ${index + 1}: a rule starts with a path: ${line}`);
      rules.push({pattern: line, set: [], detach: []});
      continue;
    }
    const rule = rules.at(-1);
    if (!rule) throw new Error(`_headers line ${index + 1}: a header before any path`);
    const detach = /^\s*!\s*([!#$%&'*+.^_`|~0-9A-Za-z-]+)\s*$/u.exec(line);
    if (detach) { rule.detach.push(detach[1].toLowerCase()); continue; }
    const header = /^\s*([!#$%&'*+.^_`|~0-9A-Za-z-]+):\s*(.+)$/u.exec(line);
    if (!header) throw new Error(`_headers line ${index + 1}: not a header: ${line.trim()}`);
    rule.set.push([header[1], header[2]]);
  }
  return rules;
}

const escape = text => text.replace(/[.+?^${}()|[\]\\]/gu, "\\$&");
/** `*` matches anything, `/` included; `:name` matches one path segment. */
function matches(pattern, pathname) {
  const source = pattern.split(/(\*|:[A-Za-z]\w*)/u).map(part =>
    part === "*" ? ".*" : part.startsWith(":") && part.length > 1 ? "[^/]+" : escape(part)).join("");
  return new RegExp(`^${source}$`, "u").test(pathname);
}

/**
 * The headers `_headers` gives a path: every matching rule applies in order,
 * `! Name` drops what earlier rules set, and a header two rules set is joined
 * with ", " (Cloudflare Pages' documented behaviour).
 */
export function headersFor(rules, pathname) {
  const headers = new Map();
  for (const rule of rules) {
    if (!matches(rule.pattern, pathname)) continue;
    for (const name of rule.detach) headers.delete(name);
    for (const [name, value] of rule.set) {
      const key = name.toLowerCase(), previous = headers.get(key);
      headers.set(key, previous ? {name: previous.name, value: `${previous.value}, ${value}`} : {name, value});
    }
  }
  return Object.fromEntries([...headers.values()].map(({name, value}) => [name, value]));
}

export function webExportServer(directory, overrides = new Map(), {headers = true} = {}) {
  const root = resolve(directory);
  const rules = headers ? parseHeaders(readFileSync(join(root, "_headers"), "utf8")) : [];
  // What a static host infers from the extension when `_headers` says nothing.
  const types = {".html": "text/html; charset=utf-8", ".mjs": "text/javascript; charset=utf-8",
    ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8", ".json": "application/json",
    ".png": "image/png", ".svg": "image/svg+xml", ".webmanifest": "application/manifest+json",
    ".wasm": "application/wasm", ".ico": "image/x-icon"};
  return createServer(async (request, response) => {
    try {
      const pathname = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
      const path = join(root, pathname.endsWith("/") ? `${pathname}index.html` : pathname);
      const within = relative(root, path);
      if (within === ".." || within.startsWith(`..${sep}`) || isAbsolute(within) || within === "_headers")
        throw new Error("Invalid path");
      const override = overrides.get(pathname);
      const file = override ? {size: override.length} : await stat(path);
      if (!override && !file.isFile()) throw new Error("Not a file");
      const headers = {"Content-Type": types[extname(path)] ?? "application/octet-stream",
        ...headersFor(rules, pathname), "Content-Length": file.size};
      response.writeHead(200, headers);
      if (request.method === "HEAD") response.end();
      else if (override) response.end(override);
      else createReadStream(path).pipe(response);
    } catch { response.writeHead(404); response.end("Not found"); }
  });
}
if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  if (!process.argv[2]) throw new Error("Usage: node scripts/serve-web-export.mjs <export-directory> [port]");
  const server = webExportServer(process.argv[2]);
  server.listen(Number(process.argv[3] ?? 8080), "127.0.0.1", () =>
    console.log(`Web game: http://127.0.0.1:${server.address().port}/`));
}
