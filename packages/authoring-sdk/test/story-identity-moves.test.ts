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

test("reordered options keep their identities without renew; a caller's moves too, a block as one entry", () => {
  const original = externalizeStoryIds(story([1, 2, 3]), {path});
  const marker = original.source!.split("\n")[0]!;
  const edited = `${marker}\n${story([2, 1, 3])}`;
  // Options are matched as units: no renew and no list of moves needed.
  const plain = synchronizeStoryIdentityMap(edited, original.map!, {path});
  assert.equal(plain.valid, true, JSON.stringify(plain.diagnostics));
  assert.deepEqual(identities(edited, plain.map!), identities(original.source!, original.map!));
  assert.ok(plain.movedOperations.length > 0);
  // Option 1's three lines (4-6) went to 7-9: one line each, or one block.
  for (const moves of [[0, 1, 2].map((offset) => ({from: 4 + offset, to: 7 + offset})), [{from: 4, to: 7, lines: 3}]]) {
    const synced = synchronizeStoryIdentityMap(edited, original.map!, {path, moves, previousSource: original.source!});
    assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
    assert.deepEqual(identities(edited, synced.map!), identities(original.source!, original.map!));
    assert.equal(synchronizeStoryIdentityMap(edited, original.map!, {path, moves}).valid, false,
      "moves need the Story the sidecar was written for");
  }
});

test("a caller's moves count even when the lines read the same", () => {
  // Two equal lines swapped: the fingerprints are unchanged, the moves are not ignored.
  const original = externalizeStoryIds("*start\n[add n 1]\nA.\n[add n 1]\n[end]\n", {path});
  const marker = original.source!.split("\n")[0]!;
  const moves = [{from: 3, to: 5}, {from: 5, to: 3}];
  const synced = synchronizeStoryIdentityMap(original.source!, original.map!,
    {path, moves, previousSource: original.source!});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  const ids = (map: StoryIdentityMap) => map.entries.map((entry) => entry.sourceId);
  const before = ids(original.map!);
  assert.deepEqual(ids(synced.map!), [before[0], before[3], before[2], before[1], before[4]]);
  assert.equal(marker, "; @prismatix-ids");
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

test("random option reorders with repeated texts keep every identity that can be told (property)", () => {
  let seed = 0x1d5;
  const random = (below: number): number => {
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    return seed % below;
  };
  const texts = ["はい", "いいえ", "待つ"];
  const bodies = [[], ["[add 好感度 1]"], ["[add 好感度 1]", "嬉しい。"], ["そうか。"], ["そうか。", "[add 好感度 1]"]];
  for (let round = 0; round < 150; round += 1) {
    // Units: an option line and its body; several choices, texts and bodies repeating.
    const blocks = Array.from({length: 1 + random(3)}, () => Array.from({length: 2 + random(3)}, () =>
      ({text: texts[random(texts.length)]!, body: bodies[random(bodies.length)]!})));
    const render = (order: readonly (readonly number[])[]) => ["[var 好感度=0]", "始まり。",
      ...blocks.flatMap((units, block) => ["[choice]", ...order[block]!.flatMap((unit) =>
        [`- ${units[unit]!.text}`, ...units[unit]!.body.map((line) => `  ${line}`)]), "[endchoice]", `間${block}。`]),
      "[end]", ""].join("\n");
    const identity = blocks.map((units) => units.map((_, index) => index));
    const original = externalizeStoryIds(render(identity), {path});
    assert.equal(original.valid, true, JSON.stringify(original.diagnostics));
    const order = identity.map((units) => {
      const shuffled = [...units];
      for (let index = shuffled.length - 1; index > 0; index -= 1) {
        const other = random(index + 1);
        [shuffled[index], shuffled[other]] = [shuffled[other]!, shuffled[index]!];
      }
      return shuffled;
    });
    const edited = `${original.source!.split("\n")[0]}\n${render(order)}`;
    const synced = synchronizeStoryIdentityMap(edited, original.map!, {path});
    assert.equal(synced.valid, true, `round ${round}: ${JSON.stringify(synced.diagnostics)}\n${edited}`);
    assert.deepEqual([synced.added, synced.removed.length], [0, 0], `round ${round}\n${edited}`);
    // Each unit's identities, in the original and after the reorder.
    const unitIds = (source: string, map: StoryIdentityMap) => {
      const nodes = parseStory(source, path).nodes.filter((node) => node.kind !== "comment" &&
        !(node.kind === "command" && node.name === "var"));
      const result: string[][][] = blocks.map(() => []);
      let block = -1;
      let previousBlock: string | undefined;
      nodes.forEach((node, index) => {
        const id = map.entries[index]!.sourceId!;
        if (node.kind === "command" && node.name === "choice") {
          if (node.choiceBlock !== previousBlock) { block += 1; previousBlock = node.choiceBlock; }
          result[block]!.push([id]);
        } else if (node.choiceBody !== undefined) result[block]!.at(-1)!.push(id);
      });
      return result;
    };
    const before = unitIds(original.source!, original.map!);
    const after = unitIds(edited, synced.map!);
    blocks.forEach((units, block) => {
      order[block]!.forEach((unit, position) => {
        const key = (index: number) => JSON.stringify(units[index]);
        const twins = units.map((_, index) => index).filter((index) => key(index) === key(unit));
        // A unit that has a twin with the same text and body can take the twin's identities.
        if (twins.length === 1) assert.deepEqual(after[block]![position], before[block]![unit], `round ${round}\n${edited}`);
        else assert.ok(twins.some((twin) => JSON.stringify(before[block]![twin]) === JSON.stringify(after[block]![position])),
          `round ${round}\n${edited}`);
      });
    });
  }
});
