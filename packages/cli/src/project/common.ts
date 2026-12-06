// Small helpers the project pipeline shares: bounded reads, project paths, listings.
import {createHash} from "node:crypto";
import {closeSync, fstatSync, lstatSync, openSync, readdirSync, readlinkSync, readSync, realpathSync, statSync} from "node:fs";
import {readdir} from "node:fs/promises";
import {basename, dirname, isAbsolute, join, relative, sep} from "node:path";
import {readBoundedUtf8File} from "@prisx/prismatix-authoring-sdk";
import {resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";

export const maxDocumentBytes = 16 * 1024 * 1024;

export function safeVirtualPath(value: string): boolean {
  return value.length > 0 && !value.startsWith("/") && !value.includes("\\") &&
    !value.includes(":") && !value.includes("\0") &&
    value.split("/").every((part) => part.length > 0 && part !== "." && part !== "..");
}

/**
 * Every file under one project folder, as project paths, for the folders an
 * extension parameter bundles (`resourceBundle`). Like resourceIncludes it
 * never follows a symbolic link, never leaves the project and lists no
 * tool folders; a missing folder lists nothing.
 */
export function listResourceDirectory(root: string, folder: string, consulted?: Set<string>): string[] {
  if (!safeVirtualPath(folder) ||
      [".prismatix", ".git", "node_modules"].includes(folder.split("/")[0]!.toLowerCase())) return [];
  const absolute = projectFile(root, folder);
  try {
    if (!lstatSync(absolute).isDirectory()) return [];
  } catch { return []; }
  const canonicalRoot = realpathSync(root);
  const relativeReal = relative(canonicalRoot, realpathSync(absolute));
  if (relativeReal === ".." || relativeReal.startsWith(`..${sep}`) || isAbsolute(relativeReal))
    throw new Error(`${folder} is outside the project`);
  const files: string[] = [];
  const visit = (directory: string): void => {
    consulted?.add(directory);
    for (const entry of readdirSync(directory, {withFileTypes: true})) {
      if (entry.isSymbolicLink()) continue;
      const path = join(directory, entry.name);
      if (entry.isDirectory()) visit(path);
      else if (entry.isFile()) {
        files.push(relative(root, path).split(sep).join("/"));
        if (files.length > 100_000) throw new Error(`${folder} holds more than 100000 files`);
      }
    }
  };
  visit(absolute);
  return files.sort((left, right) => left.localeCompare(right, "en"));
}

export function projectFile(root: string, virtualPath: string): string {
  if (!safeVirtualPath(virtualPath)) throw new Error(`Unsafe project path: ${virtualPath}`);
  const target = resolve(root, ...virtualPath.split("/"));
  const prefix = root.endsWith(sep) ? root : `${root}${sep}`;
  if (target !== root && !target.startsWith(prefix)) throw new Error(`Project path escapes root: ${virtualPath}`);
  return target;
}

/**
 * Folders that may not hold project code (screens, the modules they import,
 * extension entries and modules, native libraries): other tools own them, or
 * the CLI does (.prismatix).
 */
export const foreignCodeFolders: ReadonlySet<string> = new Set(["node_modules", ".git", ".svn", ".hg", ".prismatix"]);

/** A folder name as Windows opens it: trailing dots and spaces are dropped, case is ignored. */
function folderKey(segment: string): string {
  return segment.replace(/[. ]+$/u, "").toLowerCase();
}

/** Why a path is not project code, or undefined when it is. */
export class CodePathRefusal extends Error {
  constructor(readonly reason: string) {
    super(reason);
    this.name = "CodePathRefusal";
  }
}

/** `relative(from, to)` leaves `from`: `..`, `../x` or another drive. A folder named `..foo` stays inside. */
function leaves(rel: string): boolean {
  return rel === ".." || rel.startsWith(`..${sep}`) || isAbsolute(rel);
}

/**
 * The real path of `path`, or, while it does not exist yet, the real path of
 * its nearest existing parent folder followed by the missing names. A link
 * whose target does not exist yet resolves to where it points, so a junction
 * to a folder outside the project that is created later is outside now.
 */
export function realPathOrNearest(path: string, depth = 0): string {
  if (depth > 32) throw new CodePathRefusal("which goes through too many links");
  const missing: string[] = [];
  let current = resolve(path);
  for (;;) {
    try { return join(realpathSync.native(current), ...missing.reverse()); }
    catch (error) {
      const code = (error as NodeJS.ErrnoException).code;
      if (code !== "ENOENT" && code !== "ENOTDIR") throw error;
      let entry: ReturnType<typeof lstatSync> | undefined;
      try { entry = lstatSync(current); } catch { entry = undefined; }
      if (entry?.isSymbolicLink())
        return join(realPathOrNearest(resolve(dirname(current), readlinkSync(current)), depth + 1), ...missing.reverse());
      if (entry !== undefined) throw error;
      const parent = dirname(current);
      if (parent === current) throw error;
      missing.push(basename(current));
      current = parent;
    }
  }
}

/**
 * A path's letters relative to the project root or, when it is spelled from
 * the root's real path, relative to that: a bundler hands over real paths, so
 * a project under a link (on macOS /var, where the temporary folder is, is
 * /private/var) names its own files from the real root.
 */
function lexicalInside(root: string, absolute: string): string {
  const direct = relative(resolve(root), resolve(absolute));
  if (direct !== "" && !leaves(direct)) return direct;
  let realRoot: string;
  try { realRoot = realpathSync.native(root); } catch { return direct; }
  const fromReal = relative(realRoot, resolve(absolute));
  return fromReal !== "" && !leaves(fromReal) ? fromReal : direct;
}

/**
 * Confines a path that will be compiled, bundled, loaded or run as project
 * code: by its letters inside `root` and not under a foreign folder
 * (node_modules, .git, .svn, .hg, .prismatix, in any case and with trailing
 * dots or spaces), and by its real path (symlinks, junctions and 8.3 short
 * names resolved; for a file that does not exist yet, its nearest existing
 * parent) inside the real root and not under a foreign folder either.
 * Returns the real path, which is what a caller should open. Throws
 * CodePathRefusal.
 */
export function confineCodePath(root: string, absolute: string): string {
  const lexical = lexicalInside(root, absolute);
  if (lexical === "" || leaves(lexical)) throw new CodePathRefusal("which is outside the project");
  const foreign = lexical.split(sep).map(folderKey).find((segment) => foreignCodeFolders.has(segment));
  if (foreign !== undefined) throw new CodePathRefusal(`which is under ${foreign}`);
  const real = realPathOrNearest(absolute);
  const inside = relative(realpathSync.native(root), real);
  if (inside === "" || leaves(inside)) throw new CodePathRefusal("which leads outside the project through a link");
  const realForeign = inside.split(sep).map(folderKey).find((segment) => foreignCodeFolders.has(segment));
  if (realForeign !== undefined) throw new CodePathRefusal(`which leads into ${realForeign} through a link`);
  return real;
}

/**
 * Reads a confined code file as UTF-8 (at most maxDocumentBytes), closing the
 * gap between the check and the read as far as Node allows: the file is
 * opened by the real path the check returned, and after opening, the path is
 * resolved and confined again and must name the very file that was opened
 * (same device and file ID), so a link swapped between the check and the
 * open is refused. What remains: a hard link inside the project to a file
 * outside it reads as an ordinary project file (no path check can tell), and
 * a swap of a parent folder after the open cannot change which file was read.
 */
export function readConfinedCode(root: string, absolute: string): {readonly real: string; readonly text: string} {
  const real = confineCodePath(root, absolute);
  const descriptor = openSync(real, "r");
  try {
    const opened = fstatSync(descriptor, {bigint: true});
    if (!opened.isFile()) throw new CodePathRefusal("which is not a regular file");
    if (opened.size > BigInt(maxDocumentBytes)) throw new RangeError(`File exceeds ${maxDocumentBytes} bytes: ${absolute}`);
    const again = confineCodePath(root, absolute);
    const now = statSync(again, {bigint: true});
    if (again !== real || now.dev !== opened.dev || now.ino !== opened.ino)
      throw new CodePathRefusal("which changed while it was being read");
    const bytes = Buffer.alloc(Number(opened.size) + 1);
    let used = 0;
    for (;;) {
      if (used === bytes.length) throw new RangeError(`File grew while it was being read: ${absolute}`);
      const count = readSync(descriptor, bytes, used, bytes.length - used, null);
      if (count === 0) break;
      used += count;
    }
    return {real, text: new TextDecoder("utf-8", {fatal: true, ignoreBOM: true}).decode(bytes.subarray(0, used))};
  } finally { closeSync(descriptor); }
}

/**
 * Reads a file a bundler pulls into project code: the project's own code as
 * readConfinedCode reads it, or a package the project installed, under its
 * own node_modules by its real path too (pnpm's .pnpm folder is inside it).
 * A link that leads out of the project, from its code or from node_modules,
 * is refused (CodePathRefusal), so an import can never read a file outside.
 */
export function readBundledCode(root: string, absolute: string): {readonly real: string; readonly text: string} {
  const lexical = lexicalInside(root, absolute);
  if (lexical === "" || leaves(lexical)) throw new CodePathRefusal("which is outside the project");
  if (folderKey(lexical.split(sep)[0]!) !== "node_modules") return readConfinedCode(root, absolute);
  const real = realPathOrNearest(absolute);
  const modules = realpathSync.native(join(resolve(root), "node_modules"));
  const inside = relative(realpathSync.native(root), modules);
  if (inside === "" || leaves(inside)) throw new CodePathRefusal("whose node_modules folder leads outside the project");
  const within = relative(modules, real);
  if (within === "" || leaves(within)) throw new CodePathRefusal("which leads outside the project through a link");
  const descriptor = openSync(real, "r");
  try {
    const opened = fstatSync(descriptor, {bigint: true});
    if (!opened.isFile()) throw new CodePathRefusal("which is not a regular file");
    if (opened.size > BigInt(maxDocumentBytes)) throw new RangeError(`File exceeds ${maxDocumentBytes} bytes: ${absolute}`);
    const bytes = Buffer.alloc(Number(opened.size));
    let used = 0;
    while (used < bytes.length) {
      const count = readSync(descriptor, bytes, used, bytes.length - used, null);
      if (count === 0) break;
      used += count;
    }
    return {real, text: new TextDecoder("utf-8", {fatal: true, ignoreBOM: true}).decode(bytes.subarray(0, used))};
  } finally { closeSync(descriptor); }
}

/**
 * A file the manifest names as code the build compiles and imports (a TSX
 * screen or component) or as an extension manifest: inside the project by
 * its real path (symlinks and junctions followed; a missing file by its
 * nearest existing parent), and not under node_modules, .git, .svn, .hg or
 * .prismatix. `field` names the manifest field for the error (or the whole
 * subject, such as "prismatix ui compile", when `owner` is ""), which says
 * where such files may live. Returns the project path; a caller that reads
 * it uses readConfinedCode.
 */
export function projectCodeFile(root: string, virtualPath: string, field: string,
  owner = "prismatix.json"): string {
  const where = field === "extensions"
    ? "an extension lives in the project's own folders, such as Extensions/<owner>/<name> or Content/Extensions/<id>"
    : "screens and components live in the project's own folders, such as Content/UI";
  const target = projectFile(root, virtualPath);
  try { confineCodePath(root, target); }
  catch (error) {
    if (!(error instanceof CodePathRefusal)) throw error;
    throw new Error(`${[owner, field].filter(Boolean).join(" ")} names ${virtualPath}, ${error.reason}; ${where}`);
  }
  return target;
}

export async function readBoundedText(path: string): Promise<string> {
  return readBoundedUtf8File(path, maxDocumentBytes);
}

export async function readJson(path: string): Promise<unknown> {
  const text = await readBoundedText(path);
  if (text.startsWith("\uFEFF")) throw new Error(`Canonical JSON contains a BOM: ${path}`);
  return JSON.parse(text) as unknown;
}

export function sha256Text(text: string): string {
  return createHash("sha256").update(text, "utf8").digest("hex");
}

export function object(value: unknown): Record<string, unknown> | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
}

export const mebibytes = (bytes: number): string => `${(bytes / 1024 ** 2).toFixed(1)} MiB`;

export async function listFiles(root: string, directory = root): Promise<string[]> {
  const output: string[] = [];
  for (const entry of await readdir(directory, {withFileTypes: true})) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) output.push(...await listFiles(root, path));
    else if (entry.isFile()) output.push(relative(root, path).split(sep).join("/"));
  }
  return output.sort();
}

export function pathWithin(root: string, path: string): boolean {
  const rel = relative(root, path);
  return rel === "" || (!isAbsolute(rel) && rel !== ".." && !rel.startsWith(`..${sep}`) && !rel.startsWith("../"));
}

export function waitFor(milliseconds: number): Promise<void> {
  return new Promise((accept) => setTimeout(accept, milliseconds));
}

/** An integer option within bounds, or `fallback` when it is absent. */
export function integerOption(options: Options, name: string, fallback: number,
  minimum: number, maximum: number): number {
  const raw = options.values.get(name);
  if (raw === undefined) return fallback;
  const value = Number(raw);
  if (!Number.isSafeInteger(value) || value < minimum || value > maximum)
    throw new RangeError(`--${name} must be an integer from ${minimum} to ${maximum}`);
  return value;
}
