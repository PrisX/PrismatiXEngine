import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, mergeStoryVariables, parseStory, storyExpressionFunctions, validateDocument} from "../src/index.js";
import type {GameDocument} from "../src/index.js";

const empty: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, variables: [], gallery: [], unlockables: []};
const declarations = "[var 所持品=[]]\n[var 回数={}]\n[var 持ち物=\"\"]\n[var n=0]\n";

function compile(source: string) {
  return compileStory(parseStory(declarations + source, "Story/lists.pxstory"), {documentId: "lists", game: empty});
}

function operations(source: string): Record<string, string>[] {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map(({kind, arguments: args}) => ({kind, ...args}));
}

test("[var x=[]] declares a list and [var x={}] a table", () => {
  const result = compile("");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const merged = mergeStoryVariables(empty, [
    {name: "a", type: "list", default: ["x"], scope: "session", span: {path: "a", start: {line: 1, column: 1, offset: 0}, end: {line: 1, column: 1, offset: 0}}},
    {name: "a", type: "list", default: ["x"], scope: "session", span: {path: "b", start: {line: 1, column: 1, offset: 0}, end: {line: 1, column: 1, offset: 0}}},
  ]);
  // The same list declared in two scenes agrees.
  assert.deepEqual(merged.diagnostics, []);
  assert.equal(validateDocument("game", {...empty, variables: [{name: "所持品", type: "list", default: ["薬草"], scope: "session"},
    {name: "回数", type: "table", default: {会話: 1}, scope: "profile"}]}).valid, true);
});

test("list and table commands lower to [set] calculations", () => {
  const ops = operations("[list.add 所持品 薬草]\n[list.add 所持品 \"古い鍵\"]\n[list.remove 所持品 n]\n" +
    "[list.clear 所持品]\n[table.set 回数 ルート \"葵\"]\n[table.add 回数 会話]\n[table.add 回数 会話 n + 2]\n" +
    "[table.remove 回数 会話]\n[table.clear 回数]\n");
  const calls = ops.map((op) => JSON.parse(op.expression!) as {name: string; arguments: unknown[]});
  assert.deepEqual(calls.map(({name}) => name), ["listAdd", "listAdd", "listRemove", "listClear", "tablePut",
    "tableAdd", "tableAdd", "tableRemove", "tableClear"]);
  assert.deepEqual(calls[0]!.arguments, [{kind: "variable", name: "所持品"}, {kind: "literal", value: "薬草"}]);
  // A bare word naming a variable is the variable.
  assert.deepEqual(calls[2]!.arguments[1], {kind: "variable", name: "n"});
  assert.deepEqual(calls[5]!.arguments[2], {kind: "literal", value: 1});
  assert.ok(ops.every((op) => op.kind === "setVariable" && op.type === (op.name === "所持品" ? "list" : "table")));
});

test("functions read lists and tables, type-checked", () => {
  assert.ok(storyExpressionFunctions.includes("has"));
  const [condition] = operations("[if has(所持品, \"鍵\") && count(回数) > get(回数, \"会話\", 0)]\nx\n[endif]\n");
  assert.equal(JSON.parse(condition!.expression!).kind, "binary");
  operations("[set 持ち物 = pick(所持品)]\n[set n = count(keys(回数))]\n[set 持ち物 = item(所持品, 1)]\n");
  const wrong = compile("[if has(n, 1)]\nx\n[endif]\n").diagnostics[0]!;
  assert.match(wrong.message, /has\(\) needs a list or a table/u);
});

test("[for item in list] lowers to a counted loop", () => {
  const ops = operations("[for 持ち物 in 所持品]\n{持ち物}\n[if 持ち物 == \"鍵\"]\n[break]\n[endif]\n[endfor]\n");
  assert.deepEqual(ops.map(({kind}) => kind), ["setVariable", "label", "condition", "setVariable", "setVariable",
    "narration", "condition", "jump", "endCondition", "jump", "endCondition", "label"]);
  assert.match(ops[0]!.name!, /^pxfor\./u);
  assert.equal(JSON.parse(ops[4]!.expression!).name, "item");
  // A table's loop goes through its names.
  const table = operations("[for 持ち物 in 回数]\n[endfor]\n");
  assert.equal(JSON.parse(table[4]!.expression!).arguments[0].name, "keys");
});

test("mistakes are reported with hints", () => {
  const first = (source: string) => compile(source).diagnostics[0]!;
  assert.equal(first("[list.add n 1]\n").code, "PXSTORY1310");
  assert.match(first("[list.add nobody 1]\n").hint ?? "", /\[var nobody=\[\]\]/u);
  assert.equal(first("[list.add 所持品]\n").code, "PXSTORY1310");
  assert.equal(first("[for 持ち物 of 所持品]\n[endfor]\n").code, "PXSTORY1311");
  assert.match(first("[for x in 所持品]\n[endfor]\n").hint ?? "", /\[var x=""\]/u);
  assert.equal(first("[for 持ち物 in n]\n[endfor]\n").code, "PXSTORY1311");
  assert.equal(first("[for 持ち物 in 所持品]\n[endwhile]\n").code, "PXSTORY1290");
  assert.equal(first("[var big=[1,true]]\n").code, "PXSTORY1250");
});
