import {AuthoredSourceChanged} from "./project/load.js";

/** Directories under the project root whose changes are not author edits. */
const ignoredRoots: ReadonlySet<string> = new Set([".prismatix", ".git", "node_modules", "dist"]);

/**
 * Whether a recursive `fs.watch` event on the project root is an author edit
 * that `prismatix dev` must rebuild for.
 *
 * Windows reports some events (the build touching the project root, for
 * example) with no file name. They are not edits; counting them restarted the
 * Preview right after launch, which skipped the title screen.
 */
export function isProjectEdit(filename: string | Buffer | null | undefined): boolean {
  if (filename === null || filename === undefined) return false;
  const path = String(filename);
  if (path.length === 0) return false;
  return !ignoredRoots.has(path.split(/[\\/]/u)[0] ?? "");
}

/**
 * Whether a failed build failed only because a source changed while it was
 * read. `prismatix dev` builds again at once instead of waiting for a watcher
 * event, which the watcher can miss (an atomic save on Linux, for example):
 * the author is never left looking at a build older than their files.
 */
export function sourceChangedDuringBuild(error: unknown): boolean {
  for (let current = error, depth = 0; current instanceof Error && depth < 8; current = current.cause, depth += 1)
    if (current instanceof AuthoredSourceChanged) return true;
  return false;
}
