// Small helpers the project pipeline shares: bounded reads, project paths, listings.
import {createHash} from "node:crypto";
import {lstatSync, readdirSync, realpathSync} from "node:fs";
import {readdir} from "node:fs/promises";
import {isAbsolute, join, relative, sep} from "node:path";
import {readBoundedUtf8File} from "@prismatix/authoring-sdk";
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

/** Folders a manifest may not name code or extensions in: other tools own them. */
const foreignFolders = new Set(["node_modules", ".git", ".svn", ".hg"]);

/**
 * A file the manifest names as code the build compiles and imports (a TSX
 * screen or component) or as an extension manifest: inside the project by
 * its real path (symlinks and junctions followed), and not under
 * node_modules, .git, .svn or .hg. `field` names the manifest field for the
 * error, which says where such files may live.
 */
export function projectCodeFile(root: string, virtualPath: string, field: string): string {
  const where = field === "extensions"
    ? "an extension lives in the project's own folders, such as Extensions/<owner>/<name> or Content/Extensions/<id>"
    : "screens and components live in the project's own folders, such as Content/UI";
  const refuse = (why: string): never => {
    throw new Error(`prismatix.json ${field} names ${virtualPath}, ${why}; ${where}`);
  };
  const target = projectFile(root, virtualPath);
  const segments = virtualPath.split("/").map((segment) => segment.toLowerCase());
  const foreign = segments.find((segment) => foreignFolders.has(segment));
  if (foreign !== undefined) refuse(`which is under ${foreign}`);
  let real: string;
  try { real = realpathSync.native(target); }
  catch { return target; }  // A missing file is reported where it is read.
  const realRoot = realpathSync.native(root);
  const inside = relative(realRoot, real);
  if (inside === "" || inside.startsWith("..") || isAbsolute(inside)) refuse("which leads outside the project through a link");
  const realForeign = inside.split(sep).map((segment) => segment.toLowerCase()).find((segment) => foreignFolders.has(segment));
  if (realForeign !== undefined) refuse(`which leads into ${realForeign} through a link`);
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
