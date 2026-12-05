// What a Story means, read from its source, against what its compiled
// operations do: random valid Stories (flow-oracle/story-generator.ts) are
// run by an interpreter of the source semantics docs/story-reference.md gives
// (source-interpreter.ts) and by a walker of the compiled Runtime IR modelled
// on the Player's VM (ir-walker.ts), with the same picks; the lines shown,
// the menus offered and the variables at the end must agree. Ported from the
// independent review's differential fuzzer, with the cases it found included:
// a [var] between two choice blocks, a `\` on the last line of an option's
// body, and calculations in [list.add].
import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory} from "../src/index.js";
import type {GameDocument} from "../src/index.js";
import {prepare, runIr} from "./flow-oracle/ir-walker.js";
import {Budget, runSource, snapshot} from "./flow-oracle/source-interpreter.js";
import {generate, joinLines, render, rng} from "./flow-oracle/story-generator.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, gallery: [], unlockables: [], variables: []};

type Picker = ((view: [string, boolean][], timed: boolean) => number | "timeout") & {count: () => number};

function picker(seed: number): Picker {
  const random = rng(seed);
  let count = 0;
  const pick = ((view: [string, boolean][], timed: boolean) => {
    count += 1;
    const first = random.next();
    const second = random.next();
    const selectable = view.map((item, index) => item[1] ? -1 : index).filter((index) => index >= 0);
    if (timed && (first < 0.25 || selectable.length === 0)) return "timeout";
    return selectable[Math.floor(second * selectable.length)]!;
  }) as Picker;
  pick.count = () => count;
  return pick;
}

function initialGlobals(story: {intVars: {name: string}[]; whileVars: {name: string}[]}): Record<string, unknown> {
  const globals: Record<string, unknown> = {};
  for (const variable of story.intVars) globals[variable.name] = 0;
  for (const variable of story.whileVars) globals[variable.name] = 0;
  return {...globals, flag: false, 星: true, 所持品: [], 定数: [1, 2, 3], 回数: new Map()};
}

test("compiled Stories do what their source says (differential, 400 random Stories)", () => {
  const failures: string[] = [];
  const seen = {varBetweenChoices: 0, danglingContinuation: 0, listAddCalculation: 0};
  for (let seed = 1; seed <= 400; seed += 1) {
    const story = generate(seed);
    const lines = render(story);
    const source = joinLines(lines);
    if (/\[endchoice\]\n\[var 星=true\]\n\[choice\]/u.test(source.replace(/^[ \t]+/gmu, ""))) seen.varBetweenChoices += 1;
    if (/\\\n\s*(?:- |\[endchoice\])/u.test(source)) seen.danglingContinuation += 1;
    if (/^\s*\[list\.add 所持品 \S+ /mu.test(source)) seen.listAddCalculation += 1;
    const compiled = compileStory(parseStory(source, "Story/main.pxstory"), {documentId: "main", game});
    if (!compiled.valid) {
      failures.push(`seed ${seed}: invalid ${JSON.stringify(compiled.diagnostics.filter((item) => item.severity === "error"))}`);
      continue;
    }
    const prepared = prepare(compiled.runtimeIr);
    for (let walk = 0; walk < 4; walk += 1) {
      let expected;
      let actual;
      try {
        expected = runSource(story, picker(seed * 31 + walk));
        actual = runIr(prepared, initialGlobals(story), picker(seed * 31 + walk));
      } catch (error) {
        if (error instanceof Budget) break;
        failures.push(`seed ${seed} walk ${walk}: ${String(error)}`);
        break;
      }
      const sameTrace = JSON.stringify(expected.trace) === JSON.stringify(actual.trace);
      const sameGlobals = JSON.stringify(expected.globals) === JSON.stringify(snapshot(actual.globals));
      if (!sameTrace || !sameGlobals) {
        let at = 0;
        while (at < expected.trace.length && JSON.stringify(expected.trace[at]) === JSON.stringify(actual.trace[at])) at += 1;
        failures.push(`seed ${seed} walk ${walk}: differ at step ${at}: source ${JSON.stringify(expected.trace.slice(at, at + 2))} ` +
          `compiled ${JSON.stringify(actual.trace.slice(at, at + 2))}\n${source}`);
        break;
      }
    }
  }
  assert.deepEqual(failures.slice(0, 3), []);
  // The run covers the cases the review found.
  assert.ok(seen.varBetweenChoices > 0, JSON.stringify(seen));
  assert.ok(seen.danglingContinuation > 0, JSON.stringify(seen));
  assert.ok(seen.listAddCalculation > 0, JSON.stringify(seen));
});
