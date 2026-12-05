// Choice options as units for the identity sidecar (story-external-identity.ts).
//
// Reordering the options of a choice moves each option together with its
// body. Lines are matched one by one only after their options are: an option
// and its body are one unit, matched within its choice by the option's text
// and its body's lines, with position as the tie-break. So identical option
// texts (`- はい` in two choices, or twice in one) keep their identities
// wherever their choice puts them, and an option keeps its identity when a
// line moves into or out of its body.
//
// The sidecar records where each line stands so the previous version's units
// are known without its source: an option's `choice` is the operation index
// of its choice's first option, a body line's `in` the operation index of its
// option. Sidecars written without them are matched line by line only.

import type {StoryNode} from "./types.js";

export interface StoryIdentityStructure {
  /** On an option of a [choice] block: the operation index of the block's first option. */
  readonly choice?: number;
  /** On a line of an option's body: the operation index of that option. */
  readonly in?: number;
}

/** The structure fields of `nodes` (the observable operations, in order). */
export function storyIdentityStructure(nodes: readonly StoryNode[]): StoryIdentityStructure[] {
  const indexOf = new Map(nodes.map((node, index) => [node.id, index]));
  const firstOption = new Map<string, number>();
  return nodes.map((node, index) => {
    const structure: {choice?: number; in?: number} = {};
    if (node.kind === "command" && node.name === "choice" && node.choiceBlock !== undefined) {
      if (!firstOption.has(node.choiceBlock)) firstOption.set(node.choiceBlock, index);
      structure.choice = firstOption.get(node.choiceBlock)!;
    }
    const option = node.choiceBody === undefined ? undefined : indexOf.get(node.choiceBody);
    if (option !== undefined) structure.in = option;
    return structure;
  });
}

/** Whether a sidecar entry list records the structure (one written since structure was added). */
export function hasIdentityStructure(entries: readonly StoryIdentityStructure[], optionCount: number): boolean {
  return optionCount === 0 || entries.some((entry) => entry.choice !== undefined);
}

interface Side {
  readonly fingerprints: readonly string[];
  readonly structure: readonly StoryIdentityStructure[];
}

interface Block {
  readonly options: number[];
}

function blocksOf(side: Side): Block[] {
  const byKey = new Map<number, Block>();
  const blocks: Block[] = [];
  side.structure.forEach((entry, index) => {
    if (entry.choice === undefined) return;
    let block = byKey.get(entry.choice);
    if (block === undefined) {
      block = {options: []};
      byKey.set(entry.choice, block);
      blocks.push(block);
    }
    block.options.push(index);
  });
  return blocks;
}

function bodiesOf(side: Side): Map<number, number[]> {
  const bodies = new Map<number, number[]>();
  side.structure.forEach((entry, index) => {
    if (entry.in === undefined) return;
    const body = bodies.get(entry.in) ?? [];
    body.push(index);
    bodies.set(entry.in, body);
  });
  return bodies;
}

/** Pairs of equal items of two short lists, in order (a longest common subsequence). */
function commonSubsequence(left: readonly number[], right: readonly number[],
  same: (left: number, right: number) => boolean): Array<[number, number]> {
  const rows = left.length + 1;
  const columns = right.length + 1;
  const table = new Array<number>(rows * columns).fill(0);
  for (let row = left.length - 1; row >= 0; row -= 1)
    for (let column = right.length - 1; column >= 0; column -= 1)
      table[row * columns + column] = same(left[row]!, right[column]!)
        ? table[(row + 1) * columns + column + 1]! + 1
        : Math.max(table[(row + 1) * columns + column]!, table[row * columns + column + 1]!);
  const pairs: Array<[number, number]> = [];
  for (let row = 0, column = 0; row < left.length && column < right.length;) {
    if (same(left[row]!, right[column]!)) {
      pairs.push([left[row]!, right[column]!]);
      row += 1;
      column += 1;
    } else if (table[(row + 1) * columns + column]! >= table[row * columns + column + 1]!) row += 1;
    else column += 1;
  }
  return pairs;
}

/**
 * The operations of the previous version (`old`) and this one (`current`)
 * that are the same option or body line, found unit by unit: choices whose
 * options have the same texts are the same choice (the n-th such choice the
 * n-th), and within a choice each option goes with the option of the same
 * text and body lines, then of the same text, in order.
 */
export function matchOptionUnits(old: Side, current: Side,
  sameShape: (oldIndex: number, newIndex: number) => boolean): Map<number, number> {
  const pairs = new Map<number, number>();
  const pairedNew = new Set<number>();
  const pair = (oldIndex: number, newIndex: number): void => {
    if (pairs.has(oldIndex) || pairedNew.has(newIndex) || !sameShape(oldIndex, newIndex)) return;
    pairs.set(oldIndex, newIndex);
    pairedNew.add(newIndex);
  };
  const oldBodies = bodiesOf(old);
  const newBodies = bodiesOf(current);
  const signature = (side: Side, block: Block) =>
    block.options.map((index) => side.fingerprints[index]!).sort().join(",");
  const oldBlocks = new Map<string, Block[]>();
  for (const block of blocksOf(old)) {
    const key = signature(old, block);
    oldBlocks.set(key, [...oldBlocks.get(key) ?? [], block]);
  }
  const used = new Map<string, number>();
  for (const block of blocksOf(current)) {
    const key = signature(current, block);
    const count = used.get(key) ?? 0;
    used.set(key, count + 1);
    const previous = oldBlocks.get(key)?.[count];
    if (previous === undefined) continue;
    const unitKey = (side: Side, bodies: Map<number, number[]>, option: number) =>
      [side.fingerprints[option]!, ...(bodies.get(option) ?? []).map((index) => side.fingerprints[index]!)].join(",");
    const units: Array<[number, number]> = [];
    const remainingOld = [...previous.options];
    const remainingNew = [...block.options];
    for (const key of [(side: Side, bodies: Map<number, number[]>, option: number) => unitKey(side, bodies, option),
      (side: Side, _bodies: Map<number, number[]>, option: number) => side.fingerprints[option]!]) {
      for (const option of [...remainingNew]) {
        const wanted = key(current, newBodies, option);
        const match = remainingOld.findIndex((candidate) => key(old, oldBodies, candidate) === wanted);
        if (match < 0) continue;
        units.push([remainingOld[match]!, option]);
        remainingOld.splice(match, 1);
        remainingNew.splice(remainingNew.indexOf(option), 1);
      }
    }
    for (const [oldOption, newOption] of units) {
      pair(oldOption, newOption);
      for (const [oldLine, newLine] of commonSubsequence(oldBodies.get(oldOption) ?? [], newBodies.get(newOption) ?? [],
        (left, right) => old.fingerprints[left] === current.fingerprints[right] && sameShape(left, right)))
        pair(oldLine, newLine);
    }
  }
  return pairs;
}
