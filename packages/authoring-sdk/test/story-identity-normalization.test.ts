// A Story saved with a BOM, with CRLF line endings or with trailing spaces is
// the same Story: it compiles, formats and keeps every line's identity.
import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, externalizeStoryIds, formatStory, isStoryFormatted, parseStory,
  synchronizeStoryIdentityMap} from "../src/index.js";
import type {GameDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, variables: [], gallery: [], unlockables: []};
const path = "Story/main.pxstory";
const ids = (source: string) => parseStory(source, path).nodes.map((node) => node.id);
const operationIds = (source: string) => {
  const result = compileStory(parseStory(source, path), {documentId: "main", game});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map((operation) => operation.operationId);
};

const scene = "*start\n一行目\n二行目\n[choice]\n- はい\n  はいの話。\n- いいえ\n[endchoice]\n[end]\n";
const variants: Record<string, string> = {
  bom: `﻿${scene}`,
  crlf: scene.replaceAll("\n", "\r\n"),
  "bom and crlf": `﻿${scene.replaceAll("\n", "\r\n")}`,
  "trailing spaces": scene.replaceAll("\n", "  \n"),
  "trailing tabs and full-width spaces": scene.replaceAll("\n", "\t　\n"),
};

test("a BOM is read past: the Story compiles, formats and its lines keep their identities", () => {
  const parsed = parseStory(variants.bom!, path);
  assert.deepEqual(parsed.diagnostics, []);
  assert.deepEqual(operationIds(variants.bom!), operationIds(scene));
  // The formatter keeps the BOM it read, and calls the formatted text formatted.
  const formatted = formatStory(variants.bom!);
  assert.equal(formatted.startsWith("﻿"), true);
  assert.equal(isStoryFormatted(formatted), true);
});

test("identities do not depend on a BOM, line endings or trailing spaces", () => {
  // The case the review found: line 2 of a CRLF file had another identity.
  assert.deepEqual(ids("一行目\r\n二行目\r\n"), ids("一行目\n二行目\n"));
  for (const [name, source] of Object.entries(variants)) {
    assert.deepEqual(ids(source), ids(scene), name);
    assert.deepEqual(operationIds(source), operationIds(scene), name);
  }
});

test("a sidecar written for one form of the Story syncs with every other form unchanged", () => {
  const converted = externalizeStoryIds(scene, {path});
  assert.equal(converted.valid, true, JSON.stringify(converted.diagnostics));
  for (const [name, source] of Object.entries(variants)) {
    const marked = source.startsWith("﻿") ? `﻿; @prismatix-ids\n${source.slice(1)}` : `; @prismatix-ids\n${source}`;
    const synced = synchronizeStoryIdentityMap(marked, converted.map, {path});
    assert.equal(synced.valid, true, `${name}: ${JSON.stringify(synced.diagnostics)}`);
    assert.deepEqual([synced.added, synced.removed.length], [0, 0], name);
  }
});

test("ids --write on a Story with a BOM keeps the BOM first, before the marker", () => {
  const converted = externalizeStoryIds(variants.bom!, {path});
  assert.equal(converted.valid, true, JSON.stringify(converted.diagnostics));
  assert.equal(converted.source!.startsWith("\uFEFF; @prismatix-ids\n*start\n"), true);
  assert.equal(converted.source!.indexOf("\uFEFF", 1), -1);
  const synced = synchronizeStoryIdentityMap(converted.source!, converted.map, {path});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.equal(synced.added, 0);
});
