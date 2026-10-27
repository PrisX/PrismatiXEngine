// Finding a project folder from a command line. Light on purpose: the global
// CLI uses it to decide whether the project's pinned CLI should run a command
// before it loads anything heavy.
import {stat} from "node:fs/promises";
import {dirname, join} from "node:path";
import {currentDirectory, resolvePath as resolve} from "./io.js";
import type {Options} from "./parse.js";

/** Whether `path` is a regular file (following links). */
export async function regularFile(path: string): Promise<boolean> {
  try { return (await stat(path)).isFile(); } catch { return false; }
}

/** The project a folder or manifest argument names (default: the working directory). */
export async function resolveProjectPath(projectArgument?: string): Promise<{
  readonly root: string; readonly projectPath: string; readonly manifestExists: boolean;
}> {
  const candidate = resolve(currentDirectory(), projectArgument ?? ".");
  let directory = false;
  try { directory = (await stat(candidate)).isDirectory(); } catch { directory = false; }
  if (!directory) return {root: dirname(candidate), projectPath: candidate,
    manifestExists: await regularFile(candidate)};
  const beginner = join(candidate, "prismatix.json");
  const canonical = join(candidate, "project.pxproject");
  if (await regularFile(beginner)) return {root: candidate, projectPath: beginner, manifestExists: true};
  if (await regularFile(canonical)) return {root: candidate, projectPath: canonical, manifestExists: true};
  const conventionalStory = join(candidate, "Story", "main.pxstory");
  if (await regularFile(conventionalStory))
    return {root: candidate, projectPath: beginner, manifestExists: false};
  throw new Error(`No prismatix.json, project.pxproject, or Story/main.pxstory was found in ${candidate}`);
}

/** The project a `ui` command works in: --project, else the nearest folder up from the file with a manifest. */
export async function uiProject(options: Options): Promise<{readonly root: string; readonly projectPath: string}> {
  const explicit = options.values.get("project");
  if (explicit !== undefined) return resolveProjectPath(explicit);
  const file = options.positional[1];
  if (file === undefined) throw new Error("ui compile requires a .tsx file");
  for (let directory = dirname(resolve(file)); ; directory = dirname(directory)) {
    for (const name of ["prismatix.json", "project.pxproject"])
      if (await regularFile(join(directory, name))) return {root: directory, projectPath: join(directory, name)};
    if (dirname(directory) === directory) break;
  }
  throw new Error(`No prismatix.json or project.pxproject above ${file}; pass --project <dir>`);
}
