// `prismatix dev`: an edit that changes only the text of Story lines patches
// the running Preview in place (PreviewHost patchRuntimeIr), so it keeps the
// story's position and everything played so far. Any other edit (lines
// added, removed or moved, another command, a screen, a picture) restarts
// the scene in a new Preview, as before.

import {statSync} from "node:fs";
import {join} from "node:path";
import type {BuildArtifact} from "@prisx/prismatix-authoring-sdk";

/**
 * The size and time of every media file a build reads, by project path: a
 * picture or sound edited in place keeps its path, so the compiled files
 * alone would not show it.
 */
export function mediaStamps(root: string, artifact: BuildArtifact): ReadonlyMap<string, string> {
  const stamps = new Map<string, string>();
  for (const dependency of artifact.dependencies) {
    const info = statSync(join(root, dependency.source), {throwIfNoEntry: false});
    stamps.set(dependency.source, info === undefined ? "missing" : `${info.size}:${info.mtimeMs}`);
  }
  return stamps;
}

export function sameMedia(before: ReadonlyMap<string, string>, after: ReadonlyMap<string, string>): boolean {
  return before.size === after.size && [...before].every(([path, stamp]) => after.get(path) === stamp);
}

/**
 * Whether `next` compiles the same Story structure as `previous`: the same
 * Runtime IR document and operations, in order, with the same kinds and
 * Story lines (stable source ids). Only the text may differ. The Preview
 * checks the compiled program again and restarts when it does not line up.
 */
export function sameStoryStructure(previous: BuildArtifact, next: BuildArtifact): boolean {
  if (previous.runtimeIrPath !== next.runtimeIrPath ||
      previous.runtimeIr.documentId !== next.runtimeIr.documentId) return false;
  // Every other compiled file, and the media, stay the same.
  for (const uri of new Set([...Object.keys(previous.files), ...Object.keys(next.files)]))
    if (previous.files[uri] !== next.files[uri] && !/\.(?:pxir|pxmap|pxstory|pxids\.json)$/iu.test(uri)) return false;
  const media = (artifact: BuildArtifact) => artifact.dependencies.map((item) => `${item.logicalPath}|${item.source}`).sort().join(";");
  if (media(previous) !== media(next)) return false;
  const before = previous.runtimeIr.operations;
  const after = next.runtimeIr.operations;
  if (before.length !== after.length) return false;
  for (let index = 0; index < before.length; index += 1) {
    const a = before[index]!;
    const b = after[index]!;
    if (a.kind !== b.kind || a.sourceId !== b.sourceId) return false;
  }
  return true;
}
