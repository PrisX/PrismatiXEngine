import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory} from "../src/index.js";
import type {GameDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, gallery: [], unlockables: [],
  variables: [{name: "cost", type: "integer", default: 0, scope: "session"},
    {name: "gold", type: "integer", default: 0, scope: "session"}]};

function compile(source: string) {
  return compileStory(parseStory(source, "Story/calls.pxstory"), {documentId: "calls", game});
}

const subroutine = "*price item=\"\" count=1 each=50\n[local total=0]\n[set total = count * each]\n" +
  "[if item == \"sword\"]\n[set total = total * 2]\n[endif]\n[return total]\n";

test("a label with parameters is a subroutine; [call ... -> x] passes values and takes its result", () => {
  const result = compile(`[call price item="sword" count=gold + 1 -> cost]\n{cost}\n[end]\n${subroutine}`);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const ops = result.runtimeIr!.operations;
  const call = ops.find(({kind}) => kind === "callFragment")!.arguments;
  assert.equal(call.result, "cost");
  assert.equal(call.resultType, "integer");
  assert.deepEqual(Object.keys(JSON.parse(call.args!)), ["item", "count"]);
  assert.deepEqual(JSON.parse(call.args!).item, {kind: "literal", value: "sword"});
  const label = ops.find(({kind, arguments: args}) => kind === "label" && args.target === "price")!.arguments;
  assert.deepEqual(JSON.parse(label.params!), [{name: "item", value: "", type: "string"},
    {name: "count", value: "1", type: "integer"}, {name: "each", value: "50", type: "integer"}]);
  const local = ops.find(({arguments: args}) => args.name === "total" && args.value === "0")!.arguments;
  assert.equal(local.scope, "local");
  assert.ok(ops.find(({kind}) => kind === "return")!.arguments.expression !== undefined);
  // A plain [call] and [return] compile exactly as before.
  const plain = compile("[call there]\n[end]\n*there\n[return]\n").runtimeIr!.operations;
  assert.deepEqual(plain.map(({kind, arguments: args}) => [kind, args]),
    [["callFragment", {target: "there"}], ["endStory", {}], ["label", {target: "there"}], ["return", {}]]);
});

test("subroutine mistakes", () => {
  const first = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")!;
  assert.equal(first(`[call price colour=1]\n[end]\n${subroutine}`).code, "PXSTORY1320");
  assert.match(first(`[call price colour=1]\n[end]\n${subroutine}`).hint ?? "", /item=, count=, each=/u);
  assert.equal(first(`[call price ->]\n[end]\n${subroutine}`).code, "PXSTORY1320");
  assert.equal(first(`[call price -> nobody]\n[end]\n${subroutine}`).code, "PXSTORY1122");
  assert.equal(first("*sub gold=1\n[return]\n").code, "PXSTORY1321");
  // Finding 19: `*Chapter One` is a label with a space, not a parameter.
  const spaced = first("*Chapter One\nHello\n");
  assert.equal(spaced.code, "PXSTORY1010");
  assert.match(spaced.hint ?? "", /^\*Chapter_One/u);
  assert.equal(first("[end]\n*sub\n[local bag=[]]\n[return]\n").code, "PXSTORY1322");
  assert.equal(first("[end]\n*sub x=1\n[return x +]\n").code, "PXSTORY1320");
});

const firstError = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error");

test("L5: each subroutine has its own parameters and [local]s", () => {
  // Two subroutines may each have an `n` of their own type (finding 8).
  const own = compile("[call a n=2 -> cost]\n[call b n=\"hi\"]\n[end]\n*a n=1\n[local tmp=3]\n[call b n=\"x\"]\n" +
    "[return n * tmp]\n*b n=\"\"\n[if n == \"hi\"]\nB got hi\n[endif]\n[return]\n");
  assert.equal(own.valid, true, JSON.stringify(own.diagnostics));
  // Using one outside its subroutine is an error that says where it lives.
  const outside = firstError("[call a n=2 -> cost]\n[set cost = n]\n[end]\n*a n=1\n[return n]\n")!;
  assert.equal(outside.code, "PXSTORY1254");
  assert.match(outside.hint ?? "", /n is a parameter of \*a and exists only inside it/u);
  assert.equal(firstError("[call a]\n[end]\n*a\n[local tmp=1]\n[call b]\n[return]\n*b\n[set tmp = 2]\n[return]\n")!.code,
    "PXSTORY1122");
  // [local] at the top level is a game variable's job.
  const top = firstError("[local x=0]\n")!;
  assert.equal(top.code, "PXSTORY1326");
  assert.equal(top.hint, "[var x=0]");
  // One subroutine cannot give one name two types.
  assert.equal(firstError("[end]\n*a n=1\n[local n=\"x\"]\n[return]\n")!.code, "PXSTORY1322");
  // A [for] inside a subroutine keeps its place and item in the call (scope local).
  const loop = compile("[var kids=[\"a\", \"b\"]]\n[call walk d=0]\n[end]\n*walk d=0\n[for k in kids]\n" +
    "[if d < 1]\n[call walk d=d + 1]\n[endif]\n{d}:{k}\n[endfor]\n[return]\n");
  assert.equal(loop.valid, true, JSON.stringify(loop.diagnostics));
  const sets = loop.runtimeIr!.operations.filter(({kind}) => kind === "setVariable");
  assert.ok(sets.length === 3 && sets.every(({arguments: args}) => args.scope === "local"), JSON.stringify(sets));
  // A choice option's [set] on a parameter stays in the call (finding 1).
  const option = compile("[call shop -> cost]\n[end]\n*shop qty=1\n[choice]\n- Buy two\n  [set qty = 2]\n- Buy one\n" +
    "[endchoice]\n[return qty * 10]\n");
  assert.equal(option.valid, true, JSON.stringify(option.diagnostics));
  const set = option.runtimeIr!.operations.find(({kind, arguments: args}) => kind === "setVariable" && args.name === "qty")!;
  assert.equal(set.arguments.scope, "local");
});

test("L5/L6: a subroutine is entered only by [call] and left by [return]", () => {
  const sub = "*price item=\"\" count=1\nPrice of {item}\n[return count * 10]\n";
  // Finding 14: jump to it, fall into it.
  const jumped = firstError(`[jump price]\n${sub}`)!;
  assert.equal(jumped.code, "PXSTORY1324");
  assert.equal(jumped.hint, "[call price item=... count=...]");
  const fell = firstError(`Hello\n${sub}`)!;
  assert.equal(fell.code, "PXSTORY1324");
  assert.match(fell.hint ?? "", /\[end\]/u);
  // Into a subroutine's own label, and out of one.
  assert.equal(firstError("[jump inner]\n[call s]\n[end]\n*s\n*inner\n[return]\n")!.code, "PXSTORY1324");
  const out = firstError("[call s]\n*after\n[end]\n*s\n[jump after]\n[return]\n")!;
  assert.equal(out.code, "PXSTORY1324");
  assert.match(out.hint ?? "", /\[return\]/u);
  // A choice target out of a subroutine, and a jump into a [for] loop.
  assert.equal(firstError("[call s]\n*after\n[end]\n*s\n[choice]\n- Go -> after\n[endchoice]\n[return]\n")!.code, "PXSTORY1324");
  assert.equal(firstError("[var L=[1]]\n[jump inside]\n[for x in L]\n*inside\n{x}\n[endfor]\n")!.code, "PXSTORY1324");
  // Labels inside a subroutine and jumps within it are fine.
  const within = compile("[call s]\n[end]\n*s\n*again\n[if gold < 3]\n[add gold 1]\n[jump again]\n[endif]\n[return]\n");
  assert.equal(within.valid, true, JSON.stringify(within.diagnostics));
  // Finding 14: [return value] outside a subroutine.
  const returned = firstError("[var r=0]\n[return 5]\n")!;
  assert.equal(returned.code, "PXSTORY1325");
  assert.match(returned.hint ?? "", /\[return count \* 10\]/u);
});

test("L6/finding 7: [call] arguments and result are checked", () => {
  const sub = "[end]\n*price item=\"\" count=1\n[return count * 10]\n";
  const typed = firstError(`[call price count="abc" -> cost]\n${sub}`)!;
  assert.equal(typed.code, "PXSTORY1123");
  assert.match(typed.hint ?? "", /^count=1/u);
  const result = firstError(`[var label="x"]\n[call price -> label]\n${sub}`)!;
  assert.equal(result.code, "PXSTORY1123");
  assert.match(result.hint ?? "", /\[var label_value=0\] and -> label_value/u);
  assert.equal(firstError(`[var T={}]\n[call price -> T]\n${sub}`)!.code, "PXSTORY1123");
  // A misspelled arrow, a value without its name, ( ) and commas.
  const arrow = firstError(`[call price item="a" count=2 → cost]\n${sub}`)!;
  assert.equal(arrow.code, "PXSTORY1320");
  assert.equal(arrow.hint, "-> cost");
  assert.equal(firstError(`[call price item="a" => cost]\n${sub}`)!.hint, "-> cost");
  assert.match(firstError(`[call price 5]\n${sub}`)!.hint ?? "", /^item=5/u);
  assert.equal(firstError(`[call price("sword")]\n${sub}`)!.hint, "[call price item=\"sword\"]");
  // L4: text is quoted.
  const bare = firstError(`[call price item=sword]\n${sub}`)!;
  assert.equal(bare.code, "PXSTORY1257");
  assert.equal(bare.hint, "[call price item=\"sword\"]");
  // A result arrow on a subroutine that returns nothing.
  assert.equal(firstError("[call s -> cost]\n[end]\n*s\n[return]\n")!.code, "PXSTORY1320");
  // Words of a calculation may have spaces.
  const spaced = compile(`[call price count=gold * 2 + 1 -> cost]\n${sub}`);
  assert.equal(spaced.valid, true, JSON.stringify(spaced.diagnostics));
});
