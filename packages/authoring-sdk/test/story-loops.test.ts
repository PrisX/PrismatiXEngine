import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, externalizeStoryIds, parseStory} from "../src/index.js";

function compile(source: string) {
  return compileStory(parseStory(source, "Story/loops.pxstory"), {documentId: "loops"});
}
const issues = (source: string) => compile(source).diagnostics.map(({code, severity}) => `${code}:${severity}`);

test("[while] lowers to a label, a condition and a jump back", () => {
  const result = compile("[var n=0]\n[while n < 3]\n[add n 1]\nline {n}\n[if n == 2]\n[continue]\n[endif]\n" +
    "[if n > 5]\n[break]\n[endif]\n[endwhile]\nafter\n");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const ops = result.runtimeIr!.operations;
  assert.deepEqual(ops.map(({kind}) => kind), ["label", "condition", "setVariable", "narration",
    "condition", "jump", "endCondition", "condition", "jump", "endCondition",
    "jump", "endCondition", "label", "narration"]);
  const top = ops[0]!.arguments.target!;
  const end = ops[12]!.arguments.target!;
  assert.match(top, /^pxloop\.[0-9a-f]+\.top$/u);
  assert.equal(ops[5]!.arguments.target, top, "[continue] goes back to the condition");
  assert.equal(ops[8]!.arguments.target, end, "[break] leaves the loop");
  assert.equal(ops[10]!.arguments.target, top, "[endwhile] jumps back");
  // Every operation has its own identity; the extra ones derive from their line.
  assert.equal(new Set(ops.map(({sourceId}) => sourceId)).size, ops.length);
  assert.equal(ops[0]!.sourceId, `${ops[1]!.sourceId}/while`);
});

test("nested loops each have their own labels", () => {
  const result = compile("[var i=0]\n[var j=0]\n[while i < 2]\n[set j=0]\n[while j < 2]\n[add j 1]\nx\n" +
    "[break]\n[endwhile]\n[add i 1]\n[endwhile]\n");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const labels = result.runtimeIr!.operations.filter(({kind}) => kind === "label").map(({arguments: a}) => a.target);
  assert.equal(new Set(labels).size, 4);
  const jumps = result.runtimeIr!.operations.filter(({kind}) => kind === "jump").map(({arguments: a}) => a.target);
  // [break] leaves the inner loop, not the outer one.
  assert.ok(jumps[0]!.endsWith(".end") && labels.includes(jumps[0]!));
  assert.ok(labels.indexOf(jumps[0]!) === 2, "the inner loop's end label");
});

test("loop mistakes and loops that can never end", () => {
  assert.deepEqual(issues("[var n=0]\n[while n < 3]\n[add n 1]\n"), ["PXSTORY1290:error"]);
  assert.deepEqual(issues("[endwhile]\n"), ["PXSTORY1290:error"]);
  assert.deepEqual(issues("[break]\n"), ["PXSTORY1292:error"]);
  assert.deepEqual(issues("[continue]\n"), ["PXSTORY1292:error"]);
  assert.deepEqual(issues("[var n=0]\n[while n < 3]\n[if n > 1]\n[add n 1]\n[endwhile]\n[endif]\n"),
    ["PXSTORY1290:error"]);
  assert.deepEqual(issues("[var n=0]\n[if n > 1]\n[while n < 3]\n[add n 1]\n[endif]\n[endwhile]\n"),
    ["PXSTORY1290:error"]);
  assert.deepEqual(issues("[var n=0]\n[while n <]\nx\n[endwhile]\n"), ["PXSTORY1133:error"]);
  // Nothing changes n: once entered, it never ends.
  assert.deepEqual(issues("[var n=0]\n[var m=0]\n[while n < 3]\n[add m 1]\nx\n[endwhile]\n"), ["PXSTORY1293:warning"]);
  assert.deepEqual(issues("[while true]\nx\n[endwhile]\n"), ["PXSTORY1293:warning"]);
  // A [break], a choice or a random condition can end it.
  assert.deepEqual(issues("[while true]\nx\n[break]\n[endwhile]\n"), []);
  assert.deepEqual(issues("[var n=0]\n[while n < 3]\n[set n = n + 1]\n[endwhile]\n"), []);
  assert.deepEqual(issues("[while chance(50)]\nx\n[endwhile]\n"), []);
  // Wave 3 QA: [list.add] changes the list its condition counts (and names in any language).
  assert.deepEqual(issues("[var 大清單=[]]\n[while count(大清單) < 3]\n[list.add 大清單 1]\n[endwhile]\n"), []);
  assert.deepEqual(issues("[var t={}]\n[while count(t) < 3]\n[table.add t \"a\"]\n[table.set t \"b\" 1]\n[endwhile]\n"), []);
  assert.match(compile("[var n=0]\n[var m=0]\n[while n < 3]\n[add m 1]\n[endwhile]\n").diagnostics[0]!.message, /changes n/u);
});

test("lines inside a loop keep identities like any other line", () => {
  const externalized = externalizeStoryIds("[var n=0]\n[while n < 2]\n[add n 1]\nこんにちは。\n[endwhile]\n");
  assert.equal(externalized.valid, true, JSON.stringify(externalized.diagnostics));
  assert.deepEqual(externalized.map!.entries.map(({kind, command}) => command ?? kind),
    ["while", "add", "narration", "endwhile"]);
});

test("[else] and [elseif] inside a loop cannot belong to an [if] opened before it", () => {
  const found = issues("[var a=true]\n[var b=false]\n[if a]\n[while b]\nx\n[else]\ny\n[endwhile]\n[endif]\n");
  assert.ok(found.includes("PXSTORY1290:error"), found.join());
  assert.ok(issues("[var a=true]\n[var b=false]\n[if a]\n[while b]\nx\n[elseif b]\ny\n[endwhile]\n[endif]\n")
    .includes("PXSTORY1290:error"));
  assert.ok(issues("[var b=false]\n[while b]\n[else]\n[endwhile]\n").includes("PXSTORY1290:error"));
  const hint = compile("[var a=true]\n[var b=false]\n[if a]\n[while b]\n[else]\n[endwhile]\n[endif]\n")
    .diagnostics.find(({code}) => code === "PXSTORY1290")!.hint!;
  assert.match(hint, /endwhile/u);
  // An [if] opened inside the loop may have its [else].
  assert.deepEqual(issues("[var b=false]\n[while b]\n[if b]\nx\n[else]\n[break]\n[endif]\n[endwhile]\n"), []);
});
