import assert from "node:assert/strict";
import test from "node:test";

import {compileProject, compileStoryProject, externalizeStoryIds, stableSourceIdReport, StoryProjectCompilationCache,
  synchronizeAlignedStoryIdentityMap, synchronizeStoryIdentityMap,
  type StoryIdentityMap, type StoryIndexDocument} from "../src/index.js";

const sourcePath = "Story/en/main.pxstory";
const mapPath = `${sourcePath}.pxids.json`;
const storyIndex: StoryIndexDocument = {
  format: "PrismatiXStoryIndex", schemaRevision: 1, id: "story", entryScene: "main",
  chapters: [{id: "chapter", title: "Chapter", scenes: ["main"]}],
  scenes: [{id: "main", identityNamespace: "legacy:main",
    sources: {en: sourcePath}}],
};

function compile(source: string, map?: StoryIdentityMap) {
  return compileStoryProject({storyIndex, locale: "en", sourceFiles: {
    [sourcePath]: source,
    ...(map === undefined ? {} : {[mapPath]: JSON.stringify(map)}),
  }});
}

test("external identity maps keep the identities [id] lines named, without them in the Story", () => {
  const original = "*start\n[id legacy.greeting]\nHello.\n[id legacy.end]\n[end]\n";
  // Written in a Story, [id] lines are an error that points to the migration.
  assert.deepEqual(compile(original).diagnostics.map(({code}) => code), ["PXSTORY1419", "PXSTORY1419"]);
  // What the lines were named, as the migration reads them.
  const named = stableSourceIdReport(original, {path: sourcePath, documentId: "legacy:main"});
  const converted = externalizeStoryIds(original, {path: sourcePath});
  assert.equal(converted.valid, true, JSON.stringify(converted.diagnostics));
  assert.equal(converted.assigned, 1); // The label had no inline id.
  assert.equal(converted.source, "; @prismatix-ids\n*start\nHello.\n[end]\n");
  assert.deepEqual(converted.map!.entries.map(entry => entry.id).slice(1),
    ["legacy.greeting", "legacy.end"]);
  const after = compile(converted.source!, converted.map);
  assert.equal(after.valid, true, JSON.stringify(after.diagnostics));
  // The build's own scene operations aside.
  assert.deepEqual(after.runtimeIr!.operations.map(operation => operation.sourceId)
    .filter(sourceId => !sourceId.startsWith("story-project-")), named.entries.map(entry => entry.sourceId));
  assert.equal(after.sourceMap!.mappings.find(mapping =>
    mapping.operationId === after.runtimeIr!.operations.find(operation =>
      operation.text === "Hello.")?.operationId)?.startLine, 3);
});

test("external ids survive prose edits and non-executable inserted lines", () => {
  const converted = externalizeStoryIds("*start\nHello.\n[end]\n", {path: sourcePath});
  const changed = "; @prismatix-ids\n; new comment\n*start\n\nGood morning.\n[end]\n";
  const before = compile(converted.source!, converted.map);
  const after = compile(changed, converted.map);
  assert.equal(after.valid, true, JSON.stringify(after.diagnostics));
  assert.equal(after.runtimeIr!.operations.find(operation => operation.kind === "narration")?.operationId,
    before.runtimeIr!.operations.find(operation => operation.kind === "narration")?.operationId);
});

test("external ids fail closed for inserted or reordered executable operations", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const added = compile("*start\nFirst.\nNew.\nSecond.\n[end]\n", converted.map);
  assert.equal(added.valid, false);
  assert.ok(added.diagnostics.some(diagnostic => diagnostic.code === "PXSTORY1405"));
  const moved = compile("*start\nSecond.\nFirst.\n[end]\n", converted.map);
  assert.equal(moved.valid, false);
  assert.ok(moved.diagnostics.some(diagnostic => diagnostic.code === "PXSTORY1409"));
});

test("sidecar sync preserves old operation ids across distinct insertions and edits", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const before = compile(converted.source!, converted.map);
  const changed = "; @prismatix-ids\n*start\nFirst revised.\nSecond.\nNew line.\n[end]\n";
  const synced = synchronizeStoryIdentityMap(changed, converted.map,
    {path: sourcePath});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.equal(synced.preserved, 4);
  assert.equal(synced.added, 1);
  assert.deepEqual(synced.addedOperations.map(operation => ({
    operation: operation.operation, line: operation.line,
    kind: operation.kind, preview: operation.preview,
  })), [{operation: 4, line: 5, kind: "narration", preview: "New line."}]);
  assert.match(synced.addedOperations[0]!.sourceId, /^story-[0-9a-f]{16}$/u);
  assert.deepEqual(synced.removed, []);
  assert.deepEqual(synced.removedOperations, []);
  const after = compile(changed, synced.map);
  assert.equal(after.valid, true, JSON.stringify(after.diagnostics));
  const ids = (result: typeof before) => result.runtimeIr!.operations.map(operation => operation.operationId);
  assert.deepEqual(ids(after).filter(id => ids(before).includes(id)), ids(before));
  assert.equal(synchronizeStoryIdentityMap(changed, synced.map, {path: sourcePath}).added, 0);
});

test("sidecar sync reports deletions for save migration review", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const changed = "; @prismatix-ids\n*start\nFirst.\n[end]\n";
  const synced = synchronizeStoryIdentityMap(changed, converted.map, {path: sourcePath});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.equal(synced.preserved, 3);
  assert.equal(synced.added, 0);
  assert.deepEqual(synced.addedOperations, []);
  assert.deepEqual(synced.removed, [`source:${converted.map!.entries[2]!.sourceId}`]);
  assert.deepEqual(synced.removedOperations, [{oldOperation: 3,
    identity: `source:${converted.map!.entries[2]!.sourceId}`, kind: "narration"}]);
  assert.equal(compile(changed, synced.map).valid, true);
});

test("sidecar sync rejects duplicated, ambiguous moves, or overlapping ambiguous edits, naming the lines", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const repeated = externalizeStoryIds("*start\nA.\nB.\nA.\n[end]\n", {path: sourcePath});
  for (const [changed, map, code, hint] of [
    // Which A. moved? Both read the same.
    ["; @prismatix-ids\n*start\nB.\nA.\nA.\n[end]\n", repeated.map, "PXSTORY1413", /Lines 4 and 5 read the same/u],
    ["; @prismatix-ids\n*start\nFirst.\nFirst.\nSecond.\n[end]\n", converted.map, "PXSTORY1416", /Line 4 reads the same as line 3/u],
    ["; @prismatix-ids\n*start\nChanged.\nInserted.\nSecond.\n[end]\n", converted.map, "PXSTORY1414", /Lines 3 to 4/u],
  ] as const) {
    const result = synchronizeStoryIdentityMap(changed, map, {path: sourcePath});
    assert.equal(result.valid, false, changed);
    const found = result.diagnostics.find(diagnostic => diagnostic.code === code);
    assert.ok(found, JSON.stringify(result.diagnostics));
    assert.match(found.hint ?? "", hint);
  }
});

test("sidecar sync keeps lines that moved and says which", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const changed = "; @prismatix-ids\n*start\nSecond.\nFirst.\n[end]\n";
  const result = synchronizeStoryIdentityMap(changed, converted.map, {path: sourcePath});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual([result.preserved, result.added, result.removed.length], [4, 0, 0]);
  assert.equal(result.movedOperations.length, 1);
  const entries = converted.map!.entries;
  assert.deepEqual(result.map!.entries.map(entry => entry.sourceId),
    [entries[0]!.sourceId, entries[2]!.sourceId, entries[1]!.sourceId, entries[3]!.sourceId]);
});

test("sidecar sync with renew gives unmatched operations new identities instead of failing", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\nThird.\n[end]\n", {path: sourcePath});
  const entries = converted.map!.entries;
  for (const changed of [
    "; @prismatix-ids\n*start\nSecond.\nFirst.\nThird.\n[end]\n",
    "; @prismatix-ids\n*start\nFirst.\nFirst.\nSecond.\nThird.\n[end]\n",
    "; @prismatix-ids\n*start\nChanged.\nInserted.\nSecond.\nThird.\n[end]\n",
    "; @prismatix-ids\n*start\nFirst.\n[jump target=start]\nThird.\n[end]\n",
  ]) {
    const synced = synchronizeStoryIdentityMap(changed, converted.map, {path: sourcePath, renew: true});
    assert.equal(synced.valid, true, `${changed}: ${JSON.stringify(synced.diagnostics)}`);
    assert.equal(compile(changed, synced.map).valid, true, changed);
    // The label, Third. and [end] are untouched by every edit above.
    const kept = synced.map!.entries.map(entry => entry.sourceId ?? entry.id);
    for (const index of [0, 3, 4]) assert.ok(kept.includes(entries[index]!.sourceId ?? entries[index]!.id), changed);
    assert.equal(synchronizeStoryIdentityMap(changed, synced.map, {path: sourcePath}).added, 0);
  }
});

test("aligned sidecar sync preserves repeated show commands after a proven argument edit", () => {
  const original = "*start\n[show hero asset=Assets/hero.pxportrait]\n" +
    "First.\n[show hero asset=Assets/hero.pxportrait]\nSecond.\n[end]\n";
  const converted = externalizeStoryIds(original, {path: sourcePath});
  assert.equal(converted.valid, true);
  const changed = converted.source!.replace(
    "[show hero asset=Assets/hero.pxportrait]",
    "[show hero asset=Assets/hero.pxportrait transition=none]");
  assert.equal(synchronizeStoryIdentityMap(changed, converted.map,
    {path: sourcePath}).valid, false,
  "fingerprint-only matching cannot prove which repeated show was edited");
  const allowed = (before: string, after: string, _kind: string, command?: string) =>
    command === "show" && after.replace(" transition=none]", "]") === before;
  const synced = synchronizeAlignedStoryIdentityMap(converted.source!, changed,
    converted.map, {path: sourcePath, isAllowedEdit: allowed});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.equal(synced.preserved, converted.map!.entries.length);
  assert.deepEqual(synced.map!.entries.map((entry) => entry.sourceId ?? entry.id),
    converted.map!.entries.map((entry) => entry.sourceId ?? entry.id));
  const compiled = compile(changed, synced.map);
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const reordered = changed.replace("First.\n", "Second.\n")
    .replace("Second.\n[end]", "First.\n[end]");
  const rejected = synchronizeAlignedStoryIdentityMap(converted.source!, reordered,
    converted.map, {path: sourcePath, isAllowedEdit: allowed});
  assert.equal(rejected.valid, false);
  assert.ok(rejected.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1417"));
});

test("declared external identities fail closed when the sidecar is missing", () => {
  const converted = externalizeStoryIds("*start\nHello.\n[end]\n", {path: sourcePath});
  const missing = compile(converted.source!);
  assert.equal(missing.valid, false);
  assert.ok(missing.diagnostics.some(diagnostic => diagnostic.code === "PXSTORY1411"));
});

test("project compiler uses external ids but does not distribute the sidecar", () => {
  const source = "*start\nHello.\n[end]\n";
  const converted = externalizeStoryIds(source, {path: "Story/main.pxstory"});
  const result = compileProject({sourceFiles: {
    "Story/main.pxstory": source,
    "Story/main.pxstory.pxids.json": JSON.stringify(converted.map),
  }});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.equal(result.artifact!.files["Story/main.pxstory.pxids.json"], undefined);
  assert.ok(result.artifact!.dependencies.every(dependency =>
    dependency.logicalPath !== "Story/main.pxstory.pxids.json"));
  assert.ok(result.artifact!.binaryFiles["Runtime/main.pxir"]);
});

test("provisional ids let an unsynced Story compile with a warning, never in a release build", () => {
  const converted = externalizeStoryIds("*start\nFirst.\nSecond.\n[end]\n", {path: sourcePath});
  const edited = "; @prismatix-ids\n*start\nFirst.\nNew line.\nSecond.\n[end]\n";
  const sourceFiles = {[sourcePath]: edited, [mapPath]: JSON.stringify(converted.map)};
  const strict = compileStoryProject({storyIndex, locale: "en", sourceFiles});
  assert.equal(strict.valid, false);
  assert.equal(strict.diagnostics.find(diagnostic => diagnostic.code === "PXSTORY1405")?.severity, "error");

  const provisional = compileStoryProject({storyIndex, locale: "en", sourceFiles,
    unsyncedStoryIds: "provisional"});
  assert.equal(provisional.valid, true, JSON.stringify(provisional.diagnostics));
  const warning = provisional.diagnostics.find(diagnostic => diagnostic.code === "PXSTORY1405");
  assert.equal(warning?.severity, "warning");
  assert.match(warning?.message ?? "", /1 new/u);
  assert.match(warning?.hint ?? "", /prismatix ids --sync --write/u);
  assert.equal(warning?.span?.start.line, 4);
  // The temporary ids are the ones ids --sync --write gives the new line.
  const synced = synchronizeStoryIdentityMap(edited, converted.map, {path: sourcePath});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  const written = compile(edited, synced.map);
  assert.deepEqual(provisional.runtimeIr, written.runtimeIr);

  // A moved line keeps its identity once ids --sync --write records it.
  const moved = compileStoryProject({storyIndex, locale: "en", unsyncedStoryIds: "provisional",
    sourceFiles: {[sourcePath]: "; @prismatix-ids\n*start\nSecond.\nFirst.\n[end]\n",
      [mapPath]: JSON.stringify(converted.map)}});
  assert.equal(moved.valid, true, JSON.stringify(moved.diagnostics));
  assert.match(moved.diagnostics.find(diagnostic => diagnostic.code === "PXSTORY1405")?.hint ?? "",
    /prismatix ids --sync --write/u);
  // One that cannot be told apart from another needs review; it still plays,
  // with the review command in the hint.
  const repeated = externalizeStoryIds("*start\nA.\nB.\nA.\n[end]\n", {path: sourcePath});
  const ambiguous = compileStoryProject({storyIndex, locale: "en", unsyncedStoryIds: "provisional",
    sourceFiles: {[sourcePath]: "; @prismatix-ids\n*start\nB.\nA.\nA.\n[end]\n",
      [mapPath]: JSON.stringify(repeated.map)}});
  assert.equal(ambiguous.valid, true, JSON.stringify(ambiguous.diagnostics));
  assert.match(ambiguous.diagnostics.find(diagnostic => diagnostic.code === "PXSTORY1405")?.hint ?? "",
    /prismatix ids --sync to review/u);

  // A Story that lost its ; @prismatix-ids marker is still an error.
  const unmarked = compileStoryProject({storyIndex, locale: "en", unsyncedStoryIds: "provisional",
    sourceFiles: {[sourcePath]: "*start\nFirst.\nNew line.\nSecond.\n[end]\n",
      [mapPath]: JSON.stringify(converted.map)}});
  assert.equal(unmarked.valid, false);
});

test("a shared cache never hands provisional ids to a strict compile", () => {
  const converted = externalizeStoryIds("*start\nFirst.\n[end]\n", {path: sourcePath});
  const sourceFiles = {[sourcePath]: "; @prismatix-ids\n*start\nFirst.\nAdded.\n[end]\n",
    [mapPath]: JSON.stringify(converted.map)};
  const cache = new StoryProjectCompilationCache();
  assert.equal(cache.compile({storyIndex, locale: "en", sourceFiles,
    unsyncedStoryIds: "provisional"}).valid, true);
  const strict = cache.compile({storyIndex, locale: "en", sourceFiles});
  assert.equal(strict.valid, false);
  assert.ok(strict.diagnostics.some(diagnostic =>
    diagnostic.code === "PXSTORY1405" && diagnostic.severity === "error"));
});
