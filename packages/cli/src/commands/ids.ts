// `prismatix ids`: writes, checks and syncs the stable save identities of Story lines.
import {createHash, randomUUID} from "node:crypto";
import {constants} from "node:fs";
import {copyFile, mkdir, rename, rm, writeFile} from "node:fs/promises";
import {basename, dirname, isAbsolute, join, relative, sep} from "node:path";
import {
  applyStoryIdentityMap, type AuthoringDiagnostic, externalizeStoryIds, moveStoryIdsIntoIdentityMap, parseStory,
  serializeStoryIdentityMap, stableSourceIdReport, synchronizeStoryIdentityMap,
} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {writeStderr, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {regularFile} from "../cli/project-path.js";
import {object, projectFile, readBoundedText} from "../project/common.js";
import {loadProject} from "../project/load.js";
import {starterProjectId} from "./create.js";

export interface StoryIdentitySource {
  readonly absolutePath: string;
  readonly virtualPath: string;
  readonly source: string;
}

export async function identitySources(argument?: string): Promise<{
  readonly root: string; readonly documentId: string; readonly sources: readonly StoryIdentitySource[];
}> {
  if (argument !== undefined && argument.toLowerCase().endsWith(".pxstory")) {
    const absolutePath = resolve(argument);
    return {root: dirname(absolutePath), documentId: "main", sources: [{
      absolutePath, virtualPath: basename(absolutePath), source: await readBoundedText(absolutePath),
    }]};
  }
  const loaded = await loadProject(argument);
  const raw = object(loaded.project) ?? {};
  const name = typeof raw.name === "string" ? raw.name : "PrismatiX Game";
  const documentId = typeof raw.id === "string" ? raw.id : starterProjectId(name);
  // Shared macro files (storyMacros) emit no operations of their own; each
  // expansion is identified at its call site, so they need no identity map.
  const macroFiles = new Set((Array.isArray(raw.storyMacros) ? raw.storyMacros : [])
    .filter((path): path is string => typeof path === "string"));
  const sources = Object.entries(loaded.sourceFiles)
    .filter(([path]) => path.toLowerCase().endsWith(".pxstory") && !macroFiles.has(path))
    .map(([virtualPath, source]) => ({absolutePath: projectFile(loaded.root, virtualPath),
      virtualPath, source}));
  if (sources.length === 0) throw new Error("Project dependency graph contains no Story source files");
  return {root: loaded.root, documentId, sources};
}

export async function replaceTextWithBackup(path: string, text: string): Promise<void> {
  const temporary = `${path}.prismatix-new-${process.pid}`;
  const previous = `${path}.prismatix-old-${process.pid}`;
  await writeFile(temporary, text, "utf8");
  await rename(path, previous);
  try {
    await rename(temporary, path);
    await rm(previous, {force: true});
  } catch (error) {
    try { await rename(previous, path); } catch { /* The external backup remains recoverable. */ }
    await rm(temporary, {force: true});
    throw error;
  }
}

/** Ambiguities a renewed map resolves by giving the lines new save IDs. */
const renewableIdentityCodes: ReadonlySet<string | undefined> = new Set(["PXSTORY1413", "PXSTORY1414", "PXSTORY1415", "PXSTORY1416"]);

export async function syncExternalIdsCommand(collection: Awaited<ReturnType<typeof identitySources>>,
  options: Options): Promise<number> {
  const digest = (source: string) => createHash("sha256").update(source).digest("hex");
  const plans: Array<{value: StoryIdentitySource; mapPath: string; beforeHash: string;
    updatedText?: string; preserved: number; added: number; removed: readonly string[];
    addedOperations: ReturnType<typeof synchronizeStoryIdentityMap>["addedOperations"];
    removedOperations: ReturnType<typeof synchronizeStoryIdentityMap>["removedOperations"];
    movedOperations: ReturnType<typeof synchronizeStoryIdentityMap>["movedOperations"]}> = [];
  const diagnostics: AuthoringDiagnostic[] = [];
  const acceptRemovals = options.flags.has("write") && options.flags.has("accept-removals");
  for (const value of collection.sources) {
    const mapPath = `${value.absolutePath}.pxids.json`;
    if (!await regularFile(mapPath)) {
      diagnostics.push(diagnostic("PXSTORY1411",
        "Story identity sidecar is missing; use ids --write for a new Story",
        `${value.virtualPath}.pxids.json`));
      continue;
    }
    let source: string;
    let map: unknown;
    try {
      source = await readBoundedText(mapPath);
      map = JSON.parse(source) as unknown;
    } catch (error) {
      diagnostics.push(diagnostic("PXSTORY1403", "Story identity sidecar could not be read",
        `${value.virtualPath}.pxids.json`, String(error)));
      continue;
    }
    const options = {path: value.virtualPath, mapPath: `${value.virtualPath}.pxids.json`};
    let synced = synchronizeStoryIdentityMap(value.source, map, options);
    // Lines rewritten while others were added or removed (a Story replaced
    // as a whole, say) cannot be paired with their old save IDs. Accepting
    // removals gives them new IDs, as checks and playtests already do (the
    // renewed map), and drops the old ones: listed as removed below.
    if (!synced.valid && synced.diagnostics.some((item) => renewableIdentityCodes.has(item.code))) {
      const renewed = synchronizeStoryIdentityMap(value.source, map, {...options, renew: true});
      if (renewed.valid && renewed.map !== undefined) {
        if (acceptRemovals) synced = renewed;
        else diagnostics.push({...diagnostic("PXCLI1702",
          `${renewed.removedOperations.length} save ID${renewed.removedOperations.length === 1 ? "" : "s"} of ` +
          `${value.virtualPath} can be dropped and ${renewed.addedOperations.length} line` +
          `${renewed.addedOperations.length === 1 ? "" : "s"} given new ones`, value.virtualPath,
          "If these lines were written anew (a Story replaced as a whole), run prismatix ids --sync --write " +
          "--accept-removals: a save made on a dropped line resumes at the nearest earlier label"), severity: "warning"});
      }
    }
    if (!synced.valid || synced.map === undefined) {
      diagnostics.push(...synced.diagnostics);
      continue;
    }
    const changed = JSON.stringify(synced.map) !== JSON.stringify(map);
    plans.push({value, mapPath, beforeHash: digest(source),
      ...(changed ? {updatedText: serializeStoryIdentityMap(synced.map)} : {}),
      preserved: synced.preserved, added: synced.added, removed: synced.removed,
      addedOperations: synced.addedOperations, removedOperations: synced.removedOperations,
      movedOperations: synced.movedOperations});
  }
  printDiagnostics(diagnostics);
  if (diagnostics.some((item) => item.severity === "error")) {
    writeStdout(`${JSON.stringify({sync: true, dryRun: !options.flags.has("write"),
      changed: 0, diagnostics}, null, 2)}\n`);
    return 1;
  }
  const changes = plans.filter((plan) => plan.updatedText !== undefined);
  const write = options.flags.has("write");
  const removedOperations = plans.flatMap((plan) => plan.removedOperations.map((operation) =>
    ({path: plan.value.virtualPath, ...operation})));
  if (write && removedOperations.length > 0 && !options.flags.has("accept-removals")) {
    const refusal = diagnostic("PXSTORY1418",
      "Story identity sync removed saved operation anchors; review old saves and migration before writing the sidecar",
      removedOperations[0]!.path,
      "Preview with ids --sync; after reviewing the listed removals, rerun with --sync --write --accept-removals.");
    printDiagnostics([refusal]);
    writeStdout(`${JSON.stringify({sync: true, dryRun: true,
      changed: changes.length, removedOperations,
      diagnostics: [refusal]}, null, 2)}\n`);
    return 1;
  }
  let backup: string | undefined;
  if (write && changes.length > 0) {
    // Preflight the entire batch before modifying any source. A second check
    // immediately before replacement protects against ordinary concurrent edits.
    for (const plan of changes) {
      if (await readBoundedText(plan.value.absolutePath) !== plan.value.source ||
          digest(await readBoundedText(plan.mapPath)) !== plan.beforeHash)
        throw new Error(`Story or identity map changed during sync: ${plan.value.virtualPath}`);
    }
    backup = resolve(options.values.get("backup") ?? join(collection.root, ".prismatix",
      `identity-backup-${new Date().toISOString().replaceAll(":", "-")}-${randomUUID().slice(0, 8)}`));
    for (const plan of changes) {
      const relativePath = relative(collection.root, plan.mapPath);
      if (relativePath === ".." || relativePath.startsWith(`..${sep}`) || isAbsolute(relativePath))
        throw new Error(`Story identity map is outside the project backup root: ${plan.mapPath}`);
      const backupPath = join(backup, relativePath);
      await mkdir(dirname(backupPath), {recursive: true});
      await copyFile(plan.mapPath, backupPath, constants.COPYFILE_EXCL);
    }
    for (const plan of changes) {
      if (await readBoundedText(plan.value.absolutePath) !== plan.value.source ||
          digest(await readBoundedText(plan.mapPath)) !== plan.beforeHash)
        throw new Error(`Story or identity map changed during sync: ${plan.value.virtualPath}`);
      await replaceTextWithBackup(plan.mapPath, plan.updatedText!);
    }
  }
  const result = {sync: true, dryRun: !write, scanned: plans.length,
    changed: changes.length,
    preserved: plans.reduce((sum, plan) => sum + plan.preserved, 0),
    added: plans.reduce((sum, plan) => sum + plan.added, 0),
    removed: plans.flatMap((plan) => plan.removed.map((identity) =>
      ({path: plan.value.virtualPath, identity}))),
    addedOperations: plans.flatMap((plan) => plan.addedOperations.map((operation) =>
      ({path: plan.value.virtualPath, ...operation}))),
    removedOperations,
    // Lines that kept their save identity in another place: reordered
    // options (each with its body) and moved lines.
    movedOperations: plans.flatMap((plan) => plan.movedOperations.map((operation) =>
      ({path: plan.value.virtualPath, ...operation}))),
    ...(backup === undefined ? {} : {backup}),
    reports: changes.map((plan) => ({path: plan.value.virtualPath,
      preserved: plan.preserved, added: plan.added, removed: plan.removed,
      addedOperations: plan.addedOperations,
      removedOperations: plan.removedOperations,
      movedOperations: plan.movedOperations})),
  };
  const movedCount = result.movedOperations.length;
  if (movedCount > 0)
    writeStderr(`${write ? "Kept" : "Would keep"} the save IDs of ${movedCount} moved line${movedCount === 1 ? "" : "s"} ` +
      `(${result.movedOperations.slice(0, 5).map((operation) => `${operation.path}:${operation.line}`).join(", ")}` +
      `${movedCount > 5 ? ", ..." : ""}).\n`);
  writeStdout(`${JSON.stringify(result, null, 2)}\n`);
  return options.flags.has("check") && !write && changes.length > 0 ? 1 : 0;
}

export async function externalIdsCommand(collection: Awaited<ReturnType<typeof identitySources>>,
  options: Options): Promise<number> {
  const documentId = options.values.get("document-id") ?? collection.documentId;
  const summarize = (report: ReturnType<typeof stableSourceIdReport>) => ({
    path: report.path, total: report.total, anchored: report.anchored,
    fallback: report.fallback, valid: report.valid,
  });
  const write = options.flags.has("write");
  const replace = options.flags.has("replace-ids");
  const plans: Array<{value: StoryIdentitySource; mapPath: string; previousMap: boolean;
    assigned: number; before: ReturnType<typeof summarize>; after: ReturnType<typeof summarize>;
    // [id] lines moved into an existing sidecar.
    moved?: {source: string; mapText: string; previousMapText: string;
      result: ReturnType<typeof moveStoryIdsIntoIdentityMap>}}> = [];
  const diagnostics: AuthoringDiagnostic[] = [];
  let invalid = false;
  // Process one source at a time: commercial imports can have hundreds of
  // thousands of operations, and retaining every parsed node/map is wasteful.
  for (const value of collection.sources) {
    const mapPath = `${value.absolutePath}.pxids.json`;
    const previousMap = await regularFile(mapPath);
    if (previousMap) {
      const previousMapText = await readBoundedText(mapPath);
      const map = JSON.parse(previousMapText) as unknown;
      const document = parseStory(value.source, value.virtualPath);
      if (document.nodes.some((node) => node.kind === "command" && node.name === "id")) {
        // [id] lines beside a sidecar: moved into it. Only their own
        // problems stop the move, not other errors in the Story.
        const result = moveStoryIdsIntoIdentityMap(value.source, map, {path: value.virtualPath,
          mapPath: `${value.virtualPath}.pxids.json`, documentId, replace,
          acceptRemovals: options.flags.has("accept-removals")});
        diagnostics.push(...result.diagnostics);
        if (!result.valid || result.source === undefined || result.map === undefined) {
          invalid = true;
          plans.push({value, mapPath, previousMap, assigned: 0,
            before: summarize(stableSourceIdReport(document, {documentId})),
            after: summarize(stableSourceIdReport(document, {documentId})),
            moved: {source: value.source, mapText: previousMapText, previousMapText, result}});
          continue;
        }
        const after = stableSourceIdReport(applyStoryIdentityMap(parseStory(result.source, value.virtualPath),
          result.map, `${value.virtualPath}.pxids.json`), {documentId});
        plans.push({value, mapPath, previousMap, assigned: 0,
          before: summarize(stableSourceIdReport(document, {documentId})), after: summarize(after),
          moved: {source: result.source, mapText: serializeStoryIdentityMap(result.map), previousMapText, result}});
        continue;
      }
      const applied = applyStoryIdentityMap(document, map, `${value.virtualPath}.pxids.json`);
      const report = stableSourceIdReport(applied, {documentId});
      diagnostics.push(...report.diagnostics);
      // Nothing to write here: with --write its problems are reported for
      // the author and do not stop the other Stories' [id] lines moving.
      if (!report.valid && !write) invalid = true;
      plans.push({value, mapPath, previousMap, assigned: 0,
        before: summarize(report), after: summarize(report)});
      continue;
    }
    const before = stableSourceIdReport(value.source, {path: value.virtualPath, documentId});
    const converted = externalizeStoryIds(value.source,
      {path: value.virtualPath, documentId});
    const after = converted.map === undefined || converted.source === undefined
      ? before : stableSourceIdReport(applyStoryIdentityMap(
        parseStory(converted.source, value.virtualPath), converted.map), {documentId});
    diagnostics.push(...converted.diagnostics, ...after.diagnostics);
    if (!converted.valid || !after.valid) invalid = true;
    plans.push({value, mapPath, previousMap, assigned: converted.assigned,
      before: summarize(before), after: summarize(after)});
  }
  // What moving the [id] lines does (or would do), per Story.
  const moves = plans.flatMap((plan) => plan.moved === undefined ? [] : [{path: plan.value.virtualPath,
    moves: plan.moved.result.moves,
    ...(plan.moved.result.addedOperations.length === 0 ? {} : {addedOperations: plan.moved.result.addedOperations}),
    ...(plan.moved.result.removedOperations.length === 0 ? {} : {removedOperations: plan.moved.result.removedOperations}),
  }]);
  printDiagnostics(diagnostics);
  if (invalid) {
    writeStdout(`${JSON.stringify({external: true, dryRun: !write,
      assigned: 0, ...(moves.length === 0 ? {} : {movedIds: moves}), diagnostics}, null, 2)}\n`);
    return 1;
  }
  const rewrites = (plan: typeof plans[number]) => !plan.previousMap || plan.moved !== undefined;
  let backup: string | undefined;
  if (write && plans.some(rewrites)) {
    backup = resolve(options.values.get("backup") ?? join(collection.root, ".prismatix",
      `identity-backup-${new Date().toISOString().replaceAll(":", "-")}`));
    for (const plan of plans) {
      if (!rewrites(plan)) continue;
      if (await readBoundedText(plan.value.absolutePath) !== plan.value.source ||
          (plan.moved !== undefined && await readBoundedText(plan.mapPath) !== plan.moved.previousMapText))
        throw new Error(`Story source changed during identity map preparation: ${plan.value.absolutePath}`);
      for (const file of plan.moved === undefined ? [plan.value.absolutePath] : [plan.value.absolutePath, plan.mapPath]) {
        const relativePath = relative(collection.root, file);
        if (relativePath === ".." || relativePath.startsWith(`..${sep}`) || isAbsolute(relativePath))
          throw new Error(`Story source is outside the project backup root: ${file}`);
        const backupPath = join(backup, relativePath);
        await mkdir(dirname(backupPath), {recursive: true});
        await copyFile(file, backupPath);
      }
    }
    for (const plan of plans) {
      if (plan.moved === undefined) continue;
      // The sidecar first: should the Story not be written, the old one is put back.
      await replaceTextWithBackup(plan.mapPath, plan.moved.mapText);
      try {
        await replaceTextWithBackup(plan.value.absolutePath, plan.moved.source);
      } catch (error) {
        await replaceTextWithBackup(plan.mapPath, plan.moved.previousMapText);
        throw error;
      }
    }
    for (const plan of plans) {
      if (plan.previousMap) continue;
      const converted = externalizeStoryIds(plan.value.source,
        {path: plan.value.virtualPath, documentId});
      if (!converted.valid || converted.map === undefined || converted.source === undefined)
        throw new Error(`Story identity map changed during preparation: ${plan.value.virtualPath}`);
      await writeFile(plan.mapPath, serializeStoryIdentityMap(converted.map), {encoding: "utf8", flag: "wx"});
      try {
        if (converted.source !== plan.value.source)
          await replaceTextWithBackup(plan.value.absolutePath, converted.source);
      } catch (error) {
        // Only remove the sidecar created by this invocation. The original
        // source and independent backup remain recoverable.
        await rm(plan.mapPath, {force: true});
        throw error;
      }
    }
  }
  const reports = plans.map((plan) => write ? plan.after : plan.before);
  const result = {external: true, dryRun: !write,
    assigned: plans.reduce((sum, plan) => sum + plan.assigned, 0),
    total: reports.reduce((sum, report) => sum + report.total, 0),
    anchored: reports.reduce((sum, report) => sum + report.anchored, 0),
    fallback: reports.reduce((sum, report) => sum + report.fallback, 0),
    ...(moves.length === 0 ? {} : {movedIds: moves}),
    ...(backup === undefined ? {} : {backup}), reports};
  writeStdout(`${JSON.stringify(result, null, 2)}\n`);
  return options.flags.has("check") && result.fallback > 0 ? 1 : 0;
}

export async function idsCommand(options: Options): Promise<number> {
  try {
    if (options.flags.has("accept-removals") && !options.flags.has("write"))
      throw new Error("--accept-removals requires --write (ids --sync --write, or ids --write moving [id] lines)");
    if (options.flags.has("replace-ids") && options.flags.has("sync"))
      throw new Error("--replace-ids is for ids --write moving [id] lines, not --sync");
    const collection = await identitySources(options.positional[0]);
    if (options.flags.has("sync")) return syncExternalIdsCommand(collection, options);
    return externalIdsCommand(collection, options);
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1701", "Stable Story identity operation failed",
      options.positional[0], String(error))]);
    return 1;
  }
}
