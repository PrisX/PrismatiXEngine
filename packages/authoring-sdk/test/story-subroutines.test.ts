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
  assert.match(first("*two words\n").hint ?? "", /no spaces/u);
  assert.equal(first("[local bag=[]]\n").code, "PXSTORY1322");
  assert.equal(first("*sub x=1\n[return x +]\n").code, "PXSTORY1320");
});
