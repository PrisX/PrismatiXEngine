// Starting another program by name, safely. Windows starts a bare program
// name from the current folder before PATH (and a relative PATH entry means
// the current folder too), so a `codesign.exe` or `signtool.exe` dropped into
// a shared project could run when the CLI works in it. Every tool the CLI
// starts by name is first resolved here to an absolute path, from absolute
// PATH entries outside the project, and started from a neutral folder.

import {realpath, stat} from "node:fs/promises";
import {tmpdir} from "node:os";
import {delimiter, isAbsolute, join, relative, resolve, sep} from "node:path";

/** Whether `path` is `folder` or inside it, by real path where they exist. */
async function insideFolder(folder: string, path: string): Promise<boolean> {
  const real = async (value: string) => realpath(value).catch(() => resolve(value));
  const rel = relative(await real(folder), await real(path));
  return rel === "" || (!isAbsolute(rel) && rel !== ".." && !rel.startsWith(`..${sep}`));
}

/** A name with no folder in it: what a shell would look up on PATH. */
export function isBareProgramName(name: string): boolean {
  return !isAbsolute(name) && !/[\\/]/u.test(name);
}

/**
 * A program on PATH as an absolute path, or undefined: only absolute PATH
 * entries, none inside any of `excluded` (the project, the working folder;
 * a package script puts the project's node_modules/.bin first on PATH). On
 * Windows only programs CreateProcess starts without a shell: `.exe`, `.com`
 * (or the name as given when it has one of those).
 */
export async function findProgram(name: string, excluded: readonly (string | undefined)[] = [],
  environment: NodeJS.ProcessEnv = process.env, platform: NodeJS.Platform = process.platform):
  Promise<string | undefined> {
  if (!isBareProgramName(name)) return resolve(name);
  const windows = platform === "win32";
  const suffixes = windows ? (/\.(?:exe|com)$/iu.test(name) ? [""] : [".exe", ".com"]) : [""];
  const skip = excluded.filter((folder): folder is string => folder !== undefined);
  for (const directory of (environment.PATH ?? environment.Path ?? "").split(windows ? ";" : delimiter)) {
    if (!directory || !isAbsolute(directory)) continue;
    let refused = false;
    for (const folder of skip) if (await insideFolder(folder, directory)) { refused = true; break; }
    if (refused) continue;
    for (const suffix of suffixes) {
      const candidate = join(directory, `${name}${suffix}`);
      if (await stat(candidate).then((info) => info.isFile(), () => false)) return candidate;
    }
  }
  return undefined;
}

/** A folder to start tools in that holds nothing of any project. */
export function neutralWorkingFolder(): string {
  return tmpdir();
}
