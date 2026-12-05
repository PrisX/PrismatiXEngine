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

const firstError = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")!;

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
  const ops = operations("[list.add 所持品 \"薬草\"]\n[list.add 所持品 \"古い鍵\"]\n[list.remove 所持品 n]\n" +
    "[list.clear 所持品]\n[table.set 回数 \"ルート\" \"葵\"]\n[table.add 回数 \"会話\"]\n[table.add 回数 \"会話\" n + 2]\n" +
    "[table.remove 回数 \"会話\"]\n[table.clear 回数]\n");
  const calls = ops.map((op) => JSON.parse(op.expression!) as {name: string; arguments: unknown[]});
  assert.deepEqual(calls.map(({name}) => name), ["listAdd", "listAdd", "listRemove", "listClear", "tablePut",
    "tableAdd", "tableAdd", "tableRemove", "tableClear"]);
  assert.deepEqual(calls[0]!.arguments, [{kind: "variable", name: "所持品"}, {kind: "literal", value: "薬草"}]);
  // A bare word naming a variable is the variable.
  assert.deepEqual(calls[2]!.arguments[1], {kind: "variable", name: "n"});
  assert.deepEqual(calls[5]!.arguments[2], {kind: "literal", value: 1});
  assert.ok(ops.every((op) => op.kind === "setVariable" && op.type === (op.name === "所持品" ? "list" : "table")));
});

test("text in list and table commands is quoted; their values are checked", () => {
  // L4: a bare word is a variable, never text.
  const bare = firstError("[list.add 所持品 薬草]\n");
  assert.equal(bare.code, "PXSTORY1257");
  assert.equal(bare.hint, "[list.add 所持品 \"薬草\"]");
  assert.equal(firstError("[list.add 所持品 hp]\n").hint, "[list.add 所持品 \"hp\"]");
  assert.equal(firstError("[table.add 回数 会話 1]\n").hint, "[table.add 回数 \"会話\" 1]");
  // Finding 19: commas, order, `=`.
  assert.equal(firstError("[list.add 所持品, \"薬草\"]\n").hint, "[list.add 所持品 \"薬草\"]");
  assert.equal(firstError("[list.add \"薬草\" 所持品]\n").hint, "[list.add 所持品 \"薬草\"]");
  assert.equal(firstError("[table.set 回数 会話 = 3]\n").hint, "[table.set 回数 \"会話\" 3]");
  // Finding 20: no list in a list, table.add adds whole numbers, keys are text.
  const nested = firstError("[var E=[]]\n[list.add E 所持品]\n");
  assert.equal(nested.code, "PXSTORY1123");
  assert.match(nested.hint ?? "", /\[for x in 所持品\]/u);
  const fraction = firstError("[table.add 回数 \"会話\" 1.5]\n");
  assert.equal(fraction.code, "PXSTORY1123");
  assert.match(fraction.hint ?? "", /round\(1\.5\)/u);
  assert.equal(firstError("[table.set 回数 n 1]\n").code, "PXSTORY1123");
  // L8: one way to empty a list or table.
  const cleared = firstError("[set 所持品 = []]\n");
  assert.equal(cleared.code, "PXSTORY1254");
  assert.equal(cleared.hint, "[list.clear 所持品]");
  assert.equal(firstError("[set 回数 = {}]\n").hint, "[table.clear 回数]");
  assert.equal(firstError("[set 所持品 = 所持品 + [\"x\"]]\n").hint, "[list.add 所持品 \"x\"]");
});

test("functions read lists and tables, type-checked", () => {
  assert.ok(storyExpressionFunctions.includes("has"));
  const [condition] = operations("[if has(所持品, \"鍵\") && count(回数) > get(回数, \"会話\", 0)]\nx\n[endif]\n");
  assert.equal(JSON.parse(condition!.expression!).kind, "binary");
  operations("[set 持ち物 = pick(所持品)]\n[set n = count(keys(回数))]\n[set 持ち物 = item(所持品, 1)]\n");
  const wrong = compile("[if has(n, 1)]\nx\n[endif]\n").diagnostics[0]!;
  assert.match(wrong.message, /has\(\) needs a list or a table/u);
  // Finding 19: the spellings of other languages point to the function.
  assert.equal(firstError("[if \"薬草\" in 所持品]\nx\n[endif]\n").hint, "has(所持品, \"薬草\") is true when the list holds it");
  assert.match(firstError("[set n = len(所持品)]\n").hint ?? "", /count\(所持品\)/u);
  assert.match(firstError("[set n = 所持品.count]\n").hint ?? "", /count\(所持品\)/u);
  assert.match(firstError("[set 持ち物 = 所持品[1]]\n").hint ?? "", /item\(所持品, 1\)/u);
  assert.match(firstError("[set n = count(n)]\n").hint ?? "", /count\(所持品\)/u);
});

test("[for item in list] lowers to a counted loop", () => {
  const ops = operations("[for もの in 所持品]\n{もの}\n[if もの == \"鍵\"]\n[break]\n[endif]\n[endfor]\n");
  assert.deepEqual(ops.map(({kind}) => kind), ["setVariable", "label", "condition", "setVariable", "setVariable",
    "narration", "condition", "jump", "endCondition", "jump", "endCondition", "label"]);
  assert.match(ops[0]!.name!, /^pxfor\./u);
  assert.equal(JSON.parse(ops[4]!.expression!).name, "item");
  // At the top level the loop's place and item are saved game state.
  assert.ok(ops.filter(({kind}) => kind === "setVariable").every(({scope}) => scope === "session"));
  // A table's loop goes through its names.
  const table = operations("[for もの in 回数]\n[endfor]\n");
  assert.equal(JSON.parse(table[4]!.expression!).arguments[0].name, "keys");
  // L5: the loop makes its variable itself, for its lines only.
  const after = firstError("[for もの in 所持品]\n[endfor]\n[set 持ち物 = もの]\n");
  assert.equal(after.code, "PXSTORY1254");
  assert.match(after.hint ?? "", /only between its \[for\] and \[endfor\]/u);
});

test("mistakes are reported with hints", () => {
  const first = (source: string) => compile(source).diagnostics[0]!;
  assert.equal(first("[list.add n 1]\n").code, "PXSTORY1310");
  assert.match(first("[list.add nobody 1]\n").hint ?? "", /\[var nobody=\[\]\]/u);
  assert.equal(first("[list.add 所持品]\n").code, "PXSTORY1310");
  assert.equal(first("[for 持ち物 of 所持品]\n[endfor]\n").code, "PXSTORY1311");
  // L5: a loop variable that is already a game variable, a loop's or one the loop changes.
  const clash = first("[for 持ち物 in 所持品]\n[endfor]\n");
  assert.equal(clash.code, "PXSTORY1312");
  assert.match(clash.hint ?? "", /\[for 持ち物_item in 所持品\]/u);
  assert.equal(first("[for x in 所持品]\n[for x in 所持品]\n[endfor]\n[endfor]\n").code, "PXSTORY1312");
  assert.equal(first("[for x in 所持品]\n[set x = \"a\"]\n[endfor]\n").code, "PXSTORY1312");
  assert.equal(first("[for x in n]\n[endfor]\n").code, "PXSTORY1311");
  assert.equal(first("[for x in 所持品]\n[endwhile]\n").code, "PXSTORY1290");
  assert.equal(first("[var big=[1,true]]\n").code, "PXSTORY1250");
});

test("after the list (and the key) everything is one calculation; leftovers are an error", () => {
  const ops = operations("[var a=1]\n[list.add 所持品 a + 3]\n[list.add 所持品 max(1, 2)]\n[list.remove 所持品 n * 2]\n" +
    "[table.set 回数 \"会話\" n + 2]\n[table.add 回数 \"会話\" max(n, 1) - 1]\n");
  const calls = ops.map((op) => JSON.parse(op.expression!) as {name: string; arguments: unknown[]});
  assert.deepEqual(calls[0]!.arguments[1], {kind: "binary", op: "add", left: {kind: "variable", name: "a"},
    right: {kind: "literal", value: 3}});
  assert.deepEqual(calls[1]!.arguments[1], {kind: "call", name: "max",
    arguments: [{kind: "literal", value: 1}, {kind: "literal", value: 2}]});
  assert.equal((calls[2]!.arguments[1] as {kind: string}).kind, "binary");
  assert.equal((calls[3]!.arguments[2] as {kind: string}).kind, "binary");
  assert.equal((calls[4]!.arguments[2] as {kind: string}).kind, "binary");
  // Words left over after a whole calculation.
  const two = firstError("[list.add 所持品 \"a\" \"b\"]\n");
  assert.equal(two.code, "PXSTORY1310");
  assert.match(two.message, /"b" is left over/u);
  assert.equal(two.hint, "[list.add 所持品 \"a\"] [list.add 所持品 \"b\"]");
  assert.match(firstError("[table.add 回数 \"会話\" 1 2]\n").hint ?? "", /^\[table\.add 回数 "会話" 1\]/u);
  assert.equal(firstError("[table.remove 回数 \"会話\" n]\n").hint, "[table.remove 回数 \"会話\"]");
  // Commas count only outside parentheses and quotes.
  assert.equal(firstError("[list.add 所持品 \"a\", \"b\"]\n").hint, "[list.add 所持品 \"a\"] [list.add 所持品 \"b\"]");
  assert.equal(compile("[list.add 所持品 \"a, b\"]\n").valid, true);
});
