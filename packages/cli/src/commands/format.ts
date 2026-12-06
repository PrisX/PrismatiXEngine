// `prismatix format`: writes Story files in their canonical layout
// (formatStory). Only leading whitespace changes, so save identities, the
// .pxids.json sidecars and the compiled game stay as they are.
import {lstat, readdir} from "node:fs/promises";
import {extname, join, relative} from "node:path";
import {formatStory} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, writeStderr, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {readBoundedText} from "../project/common.js";
import {replaceTextWithBackup} from "./ids.js";

/** Folders a project keeps that hold no Story of the author's own. */
const skipped = new Set(["node_modules", ".prismatix", ".git", "dist"]);

async function storyFiles(path: string, out: string[]): Promise<void> {
  const info = await lstat(path);
  if (info.isSymbolicLink()) return;
  if (info.isFile()) {
    if (extname(path).toLowerCase() === ".pxstory") out.push(path);
    return;
  }
  if (!info.isDirectory()) return;
  for (const entry of (await readdir(path, {withFileTypes: true})).sort((a, b) => a.name.localeCompare(b.name))) {
    if (entry.isDirectory() && skipped.has(entry.name)) continue;
    await storyFiles(join(path, entry.name), out);
  }
}

export async function formatCommand(options: Options): Promise<number> {
  const root = resolve(options.values.get("project") ?? ".");
  const targets = options.positional.length > 0 ? options.positional.map((path) => resolve(path)) : [root];
  const check = options.flags.has("check");
  const files: string[] = [];
  try {
    for (const target of targets) {
      const before = files.length;
      await storyFiles(target, files);
      if (files.length === before && options.positional.length > 0)
        throw new Error(`${target} is not a .pxstory file or a folder holding one`);
    }
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1720", "Story files to format could not be read", undefined, String(error))]);
    return 1;
  }
  const changed: string[] = [];
  for (const file of files) {
    const source = await readBoundedText(file);
    const formatted = formatStory(source);
    if (formatted === source) continue;
    changed.push(file);
    if (!check) await replaceTextWithBackup(file, formatted);
  }
  const shown = (file: string): string => relative(root, file) || file;
  if (machineOutput()) writeStdout(`${JSON.stringify({check, scanned: files.length, changed: changed.map(shown)})}\n`);
  else if (check) {
    for (const file of changed) writeStderr(`not formatted: ${shown(file)}\n`);
    writeStdout(changed.length === 0 ? `${files.length} Story files are formatted\n`
      : `${changed.length} of ${files.length} Story files are not formatted; run prismatix format\n`);
  } else writeStdout(`Formatted ${changed.length} of ${files.length} Story files\n`);
  return check && changed.length > 0 ? 1 : 0;
}
