import {readFile, realpath, stat} from "node:fs/promises";
import {basename, dirname, extname, isAbsolute, join, relative, resolve, sep} from "node:path";

/**
 * Finding pnpm without a shell, the way an author's shell finds it. pnpm
 * reaches PATH in several shapes, and the CLI must run every one of them:
 *
 * - a native executable (`pnpm.exe`, the standalone installer and @pnpm/exe;
 *   `pnpm` on macOS and Linux, also a link from Corepack or Homebrew);
 * - on Windows a `.cmd` shim, which only a shell can run. Its target is read
 *   from the shim: npm's global install (`node_modules\pnpm\bin\pnpm.cjs`
 *   beside it), Corepack's (`node_modules\corepack\dist\pnpm.js`), and pnpm's
 *   own global bin, whose shim points into PNPM_HOME's global store (the
 *   package's launcher or native binary, wherever that store is);
 * - the pnpm running this process (`npm_execpath` under `pnpm run`), which
 *   may itself be `pnpm.exe` or a JavaScript entry.
 *
 * The result is the argv prefix that runs it: `[executable]` or
 * `[node, script]`.
 */
export interface PnpmSearch {
  /** PATH to search; process.env.PATH by default. */
  readonly path?: string;
  /** npm_execpath of the parent package manager; process.env.npm_execpath by default. */
  readonly launcher?: string;
  readonly platform?: NodeJS.Platform;
  /** Node.js to run a JavaScript entry with; process.execPath by default. */
  readonly node?: string;
  /** A project whose own folders (node_modules/.bin) are never searched. */
  readonly project?: string;
}

export interface FoundPnpm {
  /** The argv prefix that runs pnpm. */
  readonly command: string[];
  /** The PATH entry it was found in (undefined for the parent package manager). */
  readonly directory?: string;
}

const scriptExtensions = new Set([".js", ".cjs", ".mjs"]);
const isFile = (path: string): Promise<boolean> => stat(path).then((info) => info.isFile(), () => false);

/** Whether `path` is `folder` or inside it (both already resolved). */
function insideFolder(folder: string, path: string): boolean {
  const rel = relative(folder, path);
  return rel === "" || (!isAbsolute(rel) && rel !== ".." && !rel.startsWith(`..${sep}`));
}

/** A file whose first bytes are a native executable's (PE, ELF, Mach-O). */
async function nativeExecutable(path: string): Promise<boolean> {
  const head = await readFile(path).then((bytes) => bytes.subarray(0, 4), () => undefined);
  if (head === undefined || head.length < 4) return false;
  const word = head.readUInt32BE(0);
  return (head[0] === 0x4d && head[1] === 0x5a) || word === 0x7f454c46 ||
    [0xfeedface, 0xfeedfacf, 0xcefaedfe, 0xcffaedfe, 0xcafebabe].includes(word);
}

/**
 * How to run a pnpm file: a script with Node.js, a native executable as it
 * is, and pnpm's extensionless package launcher (a shell script that starts
 * bin/pnpm.mjs, or the native binary that replaced it) through its package's
 * JavaScript entry when it is not native.
 */
async function runnable(target: string, node: string, platform: NodeJS.Platform): Promise<string[] | undefined> {
  if (!await isFile(target)) return undefined;
  const extension = extname(target).toLowerCase();
  if (scriptExtensions.has(extension)) return [node, target];
  if (extension === ".exe") return [target];
  if (extension === "" && platform !== "win32" && await nativeExecutable(target)) return [target];
  if (extension === "") {
    const packageRoot = dirname(target);
    for (const entry of ["bin/pnpm.cjs", "bin/pnpm.mjs", "bin/pnpm.js", "dist/pnpm.cjs"])
      if (await isFile(join(packageRoot, entry))) return [node, join(packageRoot, entry)];
    // A native binary without its .exe can still be run by Windows from a
    // copy named .exe, which pnpm installs beside it.
    if (await isFile(`${target}.exe`)) return [`${target}.exe`];
  }
  return undefined;
}

/**
 * The files a Windows .cmd shim starts, in the order it names them, resolved
 * against the shim's folder: `"%~dp0\..."` (pnpm, Corepack) and
 * `"%dp0%\..."` (npm's cmd-shim). Node.js itself (`node.exe`) is left out.
 */
export function cmdShimTargets(shim: string, text: string): string[] {
  const folder = dirname(shim);
  const targets: string[] = [];
  for (const match of text.matchAll(/"%(?:~dp0|dp0%)\\?([^"%]+)"/giu)) {
    const written = match[1]!.trim();
    if (written.length === 0 || /(^|\\)node(\.exe)?$/iu.test(written)) continue;
    targets.push(resolve(folder, written.replaceAll("\\", sep)));
  }
  return targets;
}

async function fromShim(shim: string, node: string, platform: NodeJS.Platform): Promise<string[] | undefined> {
  // npm's and Corepack's layouts beside the shim, without reading it.
  const folder = dirname(shim);
  for (const script of [join(folder, "node_modules", "pnpm", "bin", "pnpm.cjs"),
    join(folder, "node_modules", "corepack", "dist", "pnpm.js")])
    if (await isFile(script)) return [node, script];
  const text = await readFile(shim, "utf8").catch(() => "");
  for (const target of cmdShimTargets(shim, text).reverse()) {
    const command = await runnable(target, node, platform);
    if (command) return command;
  }
  return undefined;
}

/** Finds pnpm (see PnpmSearch); throws naming what it found when it cannot run it. */
export async function locatePnpm(search: PnpmSearch = {}): Promise<FoundPnpm> {
  const platform = search.platform ?? process.platform;
  const node = search.node ?? process.execPath;
  const windows = platform === "win32";
  const launcher = search.launcher ?? process.env.npm_execpath;
  if (launcher !== undefined && /^pnpm(\.(c?js|mjs|exe|cmd))?$/iu.test(basename(launcher))) {
    const command = extname(launcher).toLowerCase() === ".cmd" ? await fromShim(launcher, node, platform)
      : extname(launcher) === "" && !windows ? (await isFile(launcher) ? [launcher] : undefined)
      : await runnable(launcher, node, platform);
    if (command) return {command};
  }
  const projectReal = search.project === undefined ? undefined
    : await realpath(search.project).catch(() => resolve(search.project!));
  const unusable: string[] = [];
  const path = search.path ?? process.env.PATH ?? process.env.Path ?? "";
  for (const directory of path.split(windows ? ";" : ":")) {
    // Never a relative PATH entry (the working folder) or one inside the
    // project, such as node_modules/.bin that a package script puts on PATH.
    if (!directory || !isAbsolute(directory)) continue;
    if (projectReal !== undefined && insideFolder(projectReal, await realpath(directory).catch(() => resolve(directory))))
      continue;
    if (!windows) {
      const candidate = join(directory, "pnpm");
      if (await isFile(candidate)) return {command: [candidate], directory};
      continue;
    }
    const executable = join(directory, "pnpm.exe");
    if (await isFile(executable)) return {command: [executable], directory};
    const shim = join(directory, "pnpm.cmd");
    if (!await isFile(shim)) continue;
    const command = await fromShim(shim, node, platform);
    if (command) return {command, directory};
    unusable.push(shim);
  }
  if (unusable.length > 0)
    throw new Error(`pnpm was found (${unusable.join(", ")}) but what it starts is missing, so it cannot run. ` +
      "Reinstall pnpm (https://pnpm.io/installation) or enable it with `corepack enable pnpm`, then retry, " +
      "or pass --package-manager npm.");
  throw new Error("pnpm was not found on PATH. Install pnpm (https://pnpm.io/installation) or enable it with " +
    "`corepack enable pnpm`, then retry create, or pass --package-manager npm.");
}
