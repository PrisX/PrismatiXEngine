import {createHash, randomUUID} from "node:crypto";
import {constants, readFileSync, readdirSync} from "node:fs";
import {lstat, mkdir, open, readdir, rename, rm, writeFile} from "node:fs/promises";
import {dirname, join} from "node:path";
import {fileURLToPath} from "node:url";
import {gunzipSync, gzipSync} from "node:zlib";

import {StoryProjectCompilationCache} from "@prismatix/authoring-sdk";

const format = "PrismatiXStoryDiskCache/2";
const maxCompressedBytes = 128 * 1024 * 1024;
const maxJsonBytes = 512 * 1024 * 1024;
/** One folder per locale; in it the shared inputs and one file per scene. */
const cacheName = "story-scenes-v2";
const inputsName = "inputs.json.gz";
/** The single-file cache earlier CLIs wrote; removed when the new one is saved. */
const legacyCacheName = "story-scenes-v1.json.gz";

function cacheRoot(root: string): string {
  return join(root, ".prismatix", "cache", cacheName);
}

function digest(value: string): string {
  return createHash("sha256").update(value, "utf8").digest("hex");
}

/** File names come from hashes, never from author-controlled ids. */
function localeFolder(locale: string): string { return digest(`locale\0${locale}`).slice(0, 32); }
function sceneFile(sceneId: string): string { return `${digest(`scene\0${sceneId}`).slice(0, 40)}.json.gz`; }

function hashCompiledTree(hash: ReturnType<typeof createHash>, root: string): void {
  const visit = (directory: string): void => {
    for (const entry of readdirSync(directory, {withFileTypes: true})
      .sort((a, b) => a.name.localeCompare(b.name, "en"))) {
      const path = join(directory, entry.name);
      if (entry.isDirectory()) visit(path);
      else if (entry.isFile() && entry.name.endsWith(".js")) {
        hash.update(path.slice(root.length)).update("\0");
        hash.update(readFileSync(path)).update("\0");
      }
    }
  };
  visit(root);
}

let compilerIdentity: string | undefined;
/** The CLI and Authoring SDK code that produced a cached result. */
export function currentCompilerIdentity(): string {
  if (compilerIdentity !== undefined) return compilerIdentity;
  const hash = createHash("sha256").update(format).update("\0")
    .update(process.versions.node).update("\0");
  hashCompiledTree(hash, fileURLToPath(new URL(".", import.meta.url)));
  hashCompiledTree(hash, dirname(fileURLToPath(import.meta.resolve("@prismatix/authoring-sdk"))));
  compilerIdentity = hash.digest("hex");
  return compilerIdentity;
}

export async function regularDirectory(path: string, create: boolean): Promise<boolean> {
  try {
    const info = await lstat(path);
    return info.isDirectory() && !info.isSymbolicLink();
  } catch (error) {
    if (!create || (error as NodeJS.ErrnoException).code !== "ENOENT") return false;
    try { await mkdir(path); } catch { return false; }
    const info = await lstat(path);
    return info.isDirectory() && !info.isSymbolicLink();
  }
}

async function readBoundedCache(path: string): Promise<Buffer | undefined> {
  const handle = await open(path, constants.O_RDONLY | (constants.O_NOFOLLOW ?? 0));
  try {
    const info = await handle.stat();
    if (!info.isFile() || info.size > maxCompressedBytes) return undefined;
    const parts: Buffer[] = [];
    let size = 0;
    while (true) {
      const part = Buffer.allocUnsafe(Math.min(64 * 1024, maxCompressedBytes - size + 1));
      const {bytesRead} = await handle.read(part, 0, part.length, null);
      if (bytesRead === 0) break;
      size += bytesRead;
      if (size > maxCompressedBytes) return undefined;
      parts.push(part.subarray(0, bytesRead));
    }
    return Buffer.concat(parts, size);
  } finally { await handle.close(); }
}

/** A gzip JSON object of this cache format and compiler, or undefined. */
async function readRecord(path: string): Promise<Record<string, unknown> | undefined> {
  try {
    const info = await lstat(path);
    if (!info.isFile() || info.isSymbolicLink()) return undefined;
    const compressed = await readBoundedCache(path);
    if (compressed === undefined) return undefined;
    const value = JSON.parse(gunzipSync(compressed, {maxOutputLength: maxJsonBytes})
      .toString("utf8")) as unknown;
    if (value === null || typeof value !== "object" || Array.isArray(value)) return undefined;
    const record = value as Record<string, unknown>;
    return record.format === format && record.compiler === currentCompilerIdentity() ? record : undefined;
  } catch { return undefined; }
}

async function writeRecord(directory: string, name: string, value: unknown): Promise<boolean> {
  const json = JSON.stringify(value);
  if (Buffer.byteLength(json, "utf8") > maxJsonBytes) return false;
  const compressed = gzipSync(json, {level: 1});
  if (compressed.length > maxCompressedBytes) return false;
  const temporary = join(directory, `.${name}.${randomUUID()}.tmp`);
  try {
    await writeFile(temporary, compressed, {flag: "wx", mode: 0o600});
    await rename(temporary, join(directory, name));
    return true;
  } finally { await rm(temporary, {force: true}).catch(() => {}); }
}

/** What the disk holds per cache, so a save rewrites only changed files. */
const writtenInputs = new WeakMap<StoryProjectCompilationCache, Map<string, string>>();

/**
 * A local performance hint, never an authority for artifact publication.
 * Each scene is its own file: a damaged or stale one is skipped alone, and a
 * save writes only the scenes that were compiled again.
 */
export async function loadStoryCompilationCache(root: string): Promise<StoryProjectCompilationCache> {
  const cache = new StoryProjectCompilationCache();
  const written = new Map<string, string>();
  writtenInputs.set(cache, written);
  try {
    const base = cacheRoot(root);
    if (!await regularDirectory(dirname(dirname(base)), false) ||
        !await regularDirectory(dirname(base), false) ||
        !await regularDirectory(base, false)) return cache;
    for (const folder of (await readdir(base)).slice(0, 64)) {
      const directory = join(base, folder);
      if (!/^[0-9a-f]{32}$/u.test(folder) || !await regularDirectory(directory, false)) continue;
      const inputs = await readRecord(join(directory, inputsName));
      const locale = inputs?.locale;
      const compileInputs = inputs?.compileInputs;
      if (typeof locale !== "string" || typeof compileInputs !== "string" ||
          localeFolder(locale) !== folder) continue;
      const inputsHash = digest(compileInputs);
      const records: unknown[] = [];
      for (const name of (await readdir(directory)).slice(0, 8192)) {
        if (!/^[0-9a-f]{40}\.json\.gz$/u.test(name)) continue;
        const record = await readRecord(join(directory, name));
        const scene = record?.scene as {id?: unknown} | undefined;
        if (record?.inputs !== inputsHash || typeof scene?.id !== "string" ||
            sceneFile(scene.id) !== name) continue;
        records.push(scene);
      }
      cache.importSceneRecords(locale, compileInputs, records);
      written.set(locale, inputsHash);
    }
  } catch { /* A missing, stale, or damaged cache always falls back to compilation. */ }
  cache.markPersisted();
  return cache;
}

export async function saveStoryCompilationCache(root: string,
  cache: StoryProjectCompilationCache): Promise<void> {
  if (!cache.needsPersistence()) return;
  try {
    const base = cacheRoot(root);
    const stateRoot = dirname(dirname(base));
    if (!await regularDirectory(stateRoot, true) ||
        !await regularDirectory(dirname(base), true) ||
        !await regularDirectory(base, true)) return;
    let written = writtenInputs.get(cache);
    if (written === undefined) writtenInputs.set(cache, written = new Map());
    const compiler = currentCompilerIdentity();
    let complete = true;
    for (const group of cache.exportSceneChanges().locales) {
      const directory = join(base, localeFolder(group.locale));
      if (!await regularDirectory(directory, true)) { complete = false; continue; }
      const inputs = digest(group.compileInputs);
      if (written.get(group.locale) !== inputs) {
        if (!await writeRecord(directory, inputsName,
          {format, compiler, locale: group.locale, compileInputs: group.compileInputs})) {
          complete = false;
          continue;
        }
        written.set(group.locale, inputs);
        // Every scene compiled with the new inputs is in this group; files
        // compiled with older inputs can never be reused again.
        const kept = new Set(group.scenes.map((scene) => sceneFile((scene as {id: string}).id)));
        for (const name of await readdir(directory))
          if (/^[0-9a-f]{40}\.json\.gz$/u.test(name) && !kept.has(name))
            await rm(join(directory, name), {force: true});
      }
      for (const scene of group.scenes) {
        const id = (scene as {id: string}).id;
        if (!await writeRecord(directory, sceneFile(id), {format, compiler, inputs, scene}))
          complete = false;
      }
      for (const id of group.removed) await rm(join(directory, sceneFile(id)), {force: true});
    }
    await rm(join(dirname(base), legacyCacheName), {force: true});
    if (complete) cache.markPersisted();
  } catch { /* Cache IO cannot fail an otherwise valid build. */ }
}
