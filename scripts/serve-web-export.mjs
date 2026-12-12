import {access} from "node:fs/promises";
import {dirname, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

// A local static host for a Web export that behaves like the hosts the export
// targets (Cloudflare Pages, Netlify): its response headers come from the
// export's own `_headers` file, so a test fails when that file is wrong.
// {headers: false} answers as GitHub Pages and itch.io do, without them.
// The server itself is the CLI's (`prismatix publish web --serve`,
// packages/cli/src/web-serve.ts), loaded from the built CLI so the browser
// tests and authors are served by the same code.

const built = resolve(dirname(fileURLToPath(import.meta.url)), "../packages/cli/dist/src/web-serve.js");
try { await access(built); }
catch { throw new Error(`${built} is missing: build the CLI first (pnpm run cli:build)`); }
const serve = await import(pathToFileURL(built).href);

/** Parses `_headers`: a URL pattern on its own line, then indented `Name: value` or `! Name` lines. */
export const parseHeaders = serve.parseHeaders;

/**
 * The headers `_headers` gives a path: every matching rule applies in order,
 * `! Name` drops what earlier rules set, and a header two rules set is joined
 * with ", " (Cloudflare Pages' documented behaviour).
 */
export const headersFor = serve.headersFor;

/** A server for `directory`; `overrides` (URL path to body) is read at each request. Not yet listening. */
export function webExportServer(directory, overrides = new Map(), {headers = true} = {}) {
  return serve.webBuildServer(directory, {headers, overrides});
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  if (!process.argv[2]) throw new Error("Usage: node scripts/serve-web-export.mjs <export-directory> [port]");
  const server = webExportServer(process.argv[2]);
  server.listen(Number(process.argv[3] ?? 8080), "127.0.0.1", () =>
    console.log(`Web game: http://127.0.0.1:${server.address().port}/`));
}
