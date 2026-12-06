// A local stand-in for the extension registry: the HTTP API v1
// (docs/extensions-sharing.md, Registry HTTP API v1) with presigned uploads,
// or a static index served from a folder. Shared by the sharing tests, the
// extension round trip and the docs examples.

import {existsSync} from "node:fs";
import {readFile} from "node:fs/promises";
import {createServer, type IncomingMessage, type Server, type ServerResponse} from "node:http";
import {join} from "node:path";

import {
  resolveExtensionVersion,
  validateExtensionPackage,
  validateRegistryDocument,
  type RegistryVersion,
} from "@prisx/prismatix-authoring-sdk";

/** The publish token the stand-in accepts. */
export const registryToken = "secret-token";

export interface Stored {readonly document: RegistryVersion; readonly bytes: Uint8Array}

export class MockRegistry {
  readonly versions = new Map<string, Map<string, Stored>>();
  readonly uploads = new Map<string, {id: string; version: string; sha256: string; bytes?: Uint8Array}>();
  readonly requests: string[] = [];
  /** Serve this many bytes in place of a download, to test the hash check. */
  tamper: Uint8Array | undefined;
  leakedToken = false;
  server: Server | undefined;
  base = "";
  staticRoot: string | undefined;

  async start(): Promise<void> {
    this.server = createServer((request, response) => { void this.handle(request, response); });
    await new Promise<void>((done) => this.server!.listen(0, "127.0.0.1", done));
    const address = this.server.address() as {port: number};
    this.base = `http://127.0.0.1:${address.port}`;
  }

  async stop(): Promise<void> {
    await new Promise<void>((done) => this.server?.close(() => done()));
  }

  send(response: ServerResponse, status: number, value: unknown): void {
    response.writeHead(status, {"content-type": "application/json"});
    response.end(JSON.stringify(value));
  }

  fail(response: ServerResponse, status: number, code: string, message: string): void {
    this.send(response, status, {error: {code, message}});
  }

  async body(request: IncomingMessage): Promise<Buffer> {
    const chunks: Buffer[] = [];
    for await (const chunk of request) chunks.push(chunk as Buffer);
    return Buffer.concat(chunks);
  }

  details(id: string) {
    const versions = [...this.versions.get(id)!.values()].map((item) => item.document)
      .sort((left, right) => left.version < right.version ? 1 : -1);
    const latest = versions.find((item) => !item.yanked) ?? versions[0]!;
    return {id, owner: id.split("/")[0], name: id.split("/")[1], displayName: latest.metadata?.displayName,
      capabilities: latest.manifest.capabilities, latestVersion: latest.version,
      versions: versions.map((item) => ({version: item.version, requiredEngineVersion: item.requiredEngineVersion,
        yanked: item.yanked, sha256: item.sha256, size: item.size}))};
  }

  async handle(request: IncomingMessage, response: ServerResponse): Promise<void> {
    const url = new URL(request.url!, this.base);
    this.requests.push(`${request.method} ${url.pathname}`);
    if (this.staticRoot !== undefined) {
      // A static host: files only; a missing file is a plain 404 page.
      const path = join(this.staticRoot, ...url.pathname.split("/").filter(Boolean).map(decodeURIComponent));
      if (request.method === "GET" && existsSync(path) && !path.endsWith(this.staticRoot)) {
        try {
          const data = await readFile(path);
          response.writeHead(200, {"content-type": path.endsWith(".json") ? "application/json" : "application/octet-stream"});
          response.end(data);
          return;
        } catch { /* a folder */ }
      }
      // Some static hosts list a folder instead (python -m http.server).
      if (request.method === "GET" && existsSync(path)) {
        response.writeHead(200, {"content-type": "text/html; charset=utf-8"});
        response.end("<ul><li>index.json</li></ul>");
        return;
      }
      response.writeHead(404, {"content-type": "text/html"});
      response.end("<h1>404</h1>");
      return;
    }
    const parts = url.pathname.split("/").filter(Boolean).map(decodeURIComponent);
    const authorized = request.headers.authorization === `Bearer ${registryToken}`;
    if (request.method === "GET" && url.pathname === "/v1/search") {
      const query = (url.searchParams.get("q") ?? "").toLowerCase();
      const results = [...this.versions.keys()].filter((id) => id.includes(query)).map((id) => {
        const details = this.details(id);
        const latest = details.versions.find((item) => !item.yanked)!;
        return {id, latestVersion: latest.version, requiredEngineVersion: latest.requiredEngineVersion,
          capabilities: details.capabilities, displayName: details.displayName};
      });
      this.send(response, 200, {query, results, total: results.length, page: 1, pageSize: 20});
      return;
    }
    if (request.method === "GET" && parts[0] === "v1" && parts[1] === "extensions" && parts.length >= 4) {
      const id = `${parts[2]}/${parts[3]}`;
      const known = this.versions.get(id);
      if (known === undefined) { this.fail(response, 404, "not_found", `${id} is not published`); return; }
      if (parts.length === 4) { this.send(response, 200, this.details(id)); return; }
      if (parts[4] === "resolve") {
        const resolved = resolveExtensionVersion([...known.values()].map((item) => item.document),
          url.searchParams.get("range") ?? "*", url.searchParams.get("engine") ?? undefined);
        if (resolved.version === undefined) this.fail(response, 404, "no_matching_version", `nothing matches (${resolved.problem})`);
        else this.send(response, 200, resolved.version);
        return;
      }
      if (parts[4] === "versions" && parts.length === 6) {
        const stored = known.get(parts[5]!);
        if (stored === undefined) this.fail(response, 404, "not_found", "no such version");
        else this.send(response, 200, stored.document);
        return;
      }
    }
    if (request.method === "GET" && parts[0] === "files") {
      const stored = [...this.versions.values()].flatMap((map) => [...map.values()])
        .find((item) => item.document.download === `/files/${parts[1]}`);
      if (stored === undefined) { this.fail(response, 404, "not_found", "no file"); return; }
      response.writeHead(200, {"content-type": "application/octet-stream"});
      response.end(this.tamper ?? stored.bytes);
      return;
    }
    if (request.method === "POST" && url.pathname === "/v1/extensions") {
      if (!authorized) { this.fail(response, 401, "unauthorized", "a token is needed"); return; }
      const announced = JSON.parse((await this.body(request)).toString("utf8")) as unknown;
      const checked = validateRegistryDocument<{id: string; version: string; sha256: string}>("publishRequest", announced);
      if (!checked.valid) { this.fail(response, 400, "invalid", JSON.stringify(checked.diagnostics)); return; }
      if (this.versions.get(checked.value!.id)?.has(checked.value!.version)) {
        this.fail(response, 409, "version_exists", `${checked.value!.id}@${checked.value!.version} is already published`);
        return;
      }
      const uploadId = `u${this.uploads.size + 1}`;
      this.uploads.set(uploadId, {id: checked.value!.id, version: checked.value!.version, sha256: checked.value!.sha256});
      this.send(response, 201, {uploadId, uploadUrl: `/storage/${uploadId}?signature=abc`, uploadMethod: "PUT",
        uploadHeaders: {"x-storage-meta": "pxext"}});
      return;
    }
    if (request.method === "PUT" && parts[0] === "storage") {
      if (request.headers.authorization !== undefined) this.leakedToken = true;
      const upload = this.uploads.get(parts[1]!);
      if (upload === undefined || url.searchParams.get("signature") !== "abc" || request.headers["x-storage-meta"] !== "pxext") {
        response.writeHead(403); response.end(); return;
      }
      upload.bytes = new Uint8Array(await this.body(request));
      response.writeHead(200); response.end();
      return;
    }
    if (request.method === "POST" && parts[0] === "v1" && parts[1] === "uploads" && parts[3] === "confirm") {
      if (!authorized) { this.fail(response, 401, "unauthorized", "a token is needed"); return; }
      const upload = this.uploads.get(parts[2]!);
      if (upload?.bytes === undefined) { this.fail(response, 400, "not_uploaded", "upload the file first"); return; }
      // The registry runs the same check `prismatix extension add` does.
      const validation = await validateExtensionPackage(upload.bytes);
      if (!validation.valid || validation.sha256 !== upload.sha256 || validation.id !== upload.id) {
        this.fail(response, 422, "invalid_package", "the upload is not the announced package"); return;
      }
      const document: RegistryVersion = {id: upload.id, version: validation.version!,
        requiredEngineVersion: validation.manifest!.requiredEngineVersion, sha256: validation.sha256, size: validation.size,
        download: `/files/${upload.id.replace("/", "-")}-${validation.version}.pxext`, manifest: validation.manifest!,
        metadata: validation.metadata!, yanked: false};
      if (!this.versions.has(upload.id)) this.versions.set(upload.id, new Map());
      this.versions.get(upload.id)!.set(document.version, {document, bytes: upload.bytes});
      this.send(response, 200, document);
      return;
    }
    if (request.method === "POST" && parts[0] === "v1" && parts[1] === "extensions" && parts[6] === "yank") {
      if (!authorized) { this.fail(response, 401, "unauthorized", "a token is needed"); return; }
      const stored = this.versions.get(`${parts[2]}/${parts[3]}`)?.get(parts[5]!);
      if (stored === undefined) { this.fail(response, 404, "not_found", "no such version"); return; }
      const body = JSON.parse((await this.body(request)).toString("utf8")) as {yanked: boolean; reason?: string};
      const document = {...stored.document, yanked: body.yanked, ...(body.reason ? {yankedReason: body.reason} : {})};
      this.versions.get(`${parts[2]}/${parts[3]}`)!.set(parts[5]!, {...stored, document});
      this.send(response, 200, document);
      return;
    }
    this.fail(response, 404, "not_found", `${request.method} ${url.pathname}`);
  }
}
