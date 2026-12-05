// Moving lines keeps their save identities: reordering options (with their
// bodies) or moving any block of lines changes the identity of nothing,
// with renew (an editor saving on every edit) as with a caller's own list
// of the lines it moved. docs/story-reference.md promises that a save inside
// an option's lines still loads after the options are reordered.
import assert from "node:assert/strict";
import test from "node:test";

import {externalizeStoryIds, parseStory, synchronizeStoryIdentityMap} from "../src/index.js";
import type {StoryIdentityMap} from "../src/index.js";

const path = "Story/main.pxstory";

/** Option i: its line, a line of its own and a line every option has. */
const option = (index: number): string[] =>
  [`- 選項${index}`, `  第${index}個選項的話。`, "  [add 好感度 1]"];

function story(order: readonly number[]): string {
  return ["開場。", "[choice]", ...order.flatMap(option), "[endchoice]", "結尾。", ""].join("\n");
}

/** Each line's identity, keyed by the line and which copy of it it is in its option. */
function identities(source: string, map: StoryIdentityMap): Map<string, string> {
  const nodes = parseStory(source, path).nodes.filter((node) => node.kind !== "comment");
  assert.equal(nodes.length, map.entries.length);
  const result = new Map<string, string>();
  let owner = "";
  for (const [index, node] of nodes.entries()) {
    const raw = node.raw.trim();
    if (raw.startsWith("- ")) owner = raw;
    const key = node.choiceBody === undefined ? raw : `${owner} / ${raw}`;
    const entry = map.entries[index]!;
    result.set(key, entry.id ?? entry.sourceId!);
  }
  return result;
}

function permutations(values: readonly number[]): number[][] {
  if (values.length <= 1) return [[...values]];
  return values.flatMap((value, index) =>
    permutations(values.filter((_, other) => other !== index)).map((rest) => [value, ...rest]));
}

test("every order of three options with bodies keeps every identity", () => {
  const original = externalizeStoryIds(story([1, 2, 3]), {path});
  assert.equal(original.valid, true, JSON.stringify(original.diagnostics));
  const before = identities(original.source!, original.map!);
  const marker = original.source!.split("\n")[0]!;
  for (const order of permutations([1, 2, 3])) {
    const edited = `${marker}\n${story(order)}`;
    const synced = synchronizeStoryIdentityMap(edited, original.map!, {path, renew: true});
    assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
    assert.deepEqual([synced.added, synced.removed.length], [0, 0], `order ${order.join("")}`);
    assert.deepEqual(identities(edited, synced.map!), before, `order ${order.join("")}`);
  }
});

test("a caller's list of moved lines keeps them without renew", () => {
  const original = externalizeStoryIds(story([1, 2, 3]), {path});
  const marker = original.source!.split("\n")[0]!;
  const edited = `${marker}\n${story([2, 1, 3])}`;
  // Without renew and without the moves, reordering is for a person to review.
  assert.equal(synchronizeStoryIdentityMap(edited, original.map!, {path}).valid, false);
  // Option 1's three lines (2-4 after the marker) went to 5-7.
  const moves = [0, 1, 2].map((offset) => ({from: 4 + offset, to: 7 + offset}));
  const synced = synchronizeStoryIdentityMap(edited, original.map!, {path, moves, previousSource: original.source!});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.deepEqual(identities(edited, synced.map!), identities(original.source!, original.map!));
  assert.equal(synchronizeStoryIdentityMap(edited, original.map!, {path, moves}).valid, false,
    "moves need the Story the sidecar was written for");
});

test("random block moves keep every identity (property)", () => {
  // A deterministic generator, so a failure repeats.
  let seed = 0x5eed;
  const random = (below: number): number => {
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    return seed % below;
  };
  // Blocks of lines: a line of their own and lines that occur in many blocks.
  const blocks = Array.from({length: 9}, (_, index) =>
    [`第${index}段。`, ...index % 3 === 0 ? ["[wait 1s]"] : [], `@白音 第${index}段的台詞。`, "[add 好感度 1]"]);
  const text = (order: readonly number[]) => [...order.flatMap((index) => blocks[index]!), "[end]", ""].join("\n");
  const keyed = (order: readonly number[], map: StoryIdentityMap): Map<string, string> => {
    const result = new Map<string, string>();
    let at = 0;
    for (const index of order) for (const [line] of blocks[index]!.entries()) {
      const entry = map.entries[at]!;
      result.set(`${index}:${line}`, entry.id ?? entry.sourceId!);
      at += 1;
    }
    return result;
  };
  for (let run = 0; run < 40; run += 1) {
    let order = [...blocks.keys()];
    const original = externalizeStoryIds(text(order), {path});
    const marker = original.source!.split("\n")[0]!;
    const expected = keyed(order, original.map!);
    let map = original.map!;
    for (let step = 0; step < 5; step += 1) {
      const from = random(order.length);
      const [block] = order.splice(from, 1);
      order.splice(random(order.length + 1), 0, block!);
      const synced = synchronizeStoryIdentityMap(`${marker}\n${text(order)}`, map, {path, renew: true});
      assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
      assert.deepEqual([synced.added, synced.removed.length], [0, 0], `run ${run} step ${step}: ${order.join(",")}`);
      map = synced.map!;
      assert.deepEqual(keyed(order, map), expected, `run ${run} step ${step}: ${order.join(",")}`);
    }
  }
});
