// Which game folders this user's CLI built. A distribution (dist/<id>) or a
// development package (.prismatix/run) is reused, refreshed or started only
// when a record kept outside every project says this user's CLI published it,
// with the same retention key and the same output inventory (the folder's
// ownership marker, which lists every file's hash). Records inside a project
// folder (its provenance file, its marker, a loose key) travel with a shared
// project, so a project carrying a prebuilt Player cannot make `run` or
// `test` start it: without this user's record the folder is staged again.
//
// The records live in the user's own state folder (PRISMATIX_USER_STATE_DIR
// overrides it, for tests), one small file per output folder.

import {createHash} from "node:crypto";
import {mkdir, readFile, rename, writeFile} from "node:fs/promises";
import {homedir} from "node:os";
import {join, resolve} from "node:path";
import {outputOwnershipMarker} from "./output-safety.js";

export type ReuseKind = "loose" | "package" | "content";

/** The user's folder for CLI state: never inside a project. */
export function userStateDirectory(environment: NodeJS.ProcessEnv = process.env): string {
  if (environment.PRISMATIX_USER_STATE_DIR) return resolve(environment.PRISMATIX_USER_STATE_DIR);
  if (process.platform === "win32")
    return join(environment.LOCALAPPDATA ?? join(homedir(), "AppData", "Local"), "PrismatiX", "cli");
  if (process.platform === "darwin") return join(homedir(), "Library", "Application Support", "PrismatiX", "cli");
  return join(environment.XDG_STATE_HOME ?? join(homedir(), ".local", "state"), "prismatix", "cli");
}

const sha256 = (value: string | Uint8Array) => createHash("sha256").update(value).digest("hex");

function recordPath(output: string): string {
  const absolute = resolve(output);
  const key = process.platform === "win32" ? absolute.toLowerCase() : absolute;
  return join(userStateDirectory(), "outputs", `${sha256(key)}.json`);
}

/** The output inventory: a hash of the folder's ownership marker, which lists each file's hash. */
async function inventory(output: string): Promise<string | undefined> {
  const bytes = await readFile(join(output, outputOwnershipMarker)).catch(() => undefined);
  return bytes === undefined ? undefined : sha256(bytes);
}

async function readRecord(output: string): Promise<{output?: string; marker?: string; keys?: Record<string, string>}> {
  try { return JSON.parse(await readFile(recordPath(output), "utf8")) as Record<string, never>; }
  catch { return {}; }
}

/** Remembers that this user's CLI just published `output` with these keys. */
export async function writeReuseRecord(output: string, keys: Partial<Record<ReuseKind, string>>): Promise<void> {
  const marker = await inventory(output);
  if (marker === undefined) return;
  const path = recordPath(output);
  await mkdir(join(userStateDirectory(), "outputs"), {recursive: true});
  const temporary = `${path}.${process.pid}.tmp`;
  await writeFile(temporary, JSON.stringify({output: resolve(output), marker, keys}), {mode: 0o600});
  await rename(temporary, path);
}

/**
 * Whether this user's CLI published `output` as it is now (its marker
 * unchanged since), and, when `key` is given, with that key of `kind`.
 */
export async function reuseRecordMatches(output: string, kind?: ReuseKind, key?: string): Promise<boolean> {
  const record = await readRecord(output);
  const marker = await inventory(output);
  if (marker === undefined || record.marker !== marker) return false;
  return kind === undefined || key === undefined || record.keys?.[kind] === key;
}
