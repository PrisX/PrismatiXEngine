import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, formatStoryChoiceOption, parseStory, parseStoryCst, printStoryCst,
  storyCommandSchema} from "../src/index.js";
import type {GameDocument, StoryChoiceBlock} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, gallery: [], unlockables: [],
  variables: [{name: "affection", type: "integer", default: 0, scope: "session"},
    {name: "route", type: "string", default: "", scope: "session"}]};

function compile(source: string) {
  return compileStory(parseStory(source, "Story/sets.pxstory"), {documentId: "sets", game});
}

function options(source: string) {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.filter(({kind}) => kind === "choiceOption").map(({arguments: args}) => args);
}

test("an option carries the [set]/[add] lines under it, run when it is picked", () => {
  const [park, home, stay] = options([
    "[choice]",
    "- 公園へ -> park",
    "  [set route=\"park\"]",
    "  [add affection 1]",
    "- 家に帰る -> home if affection > 3 else disabled \"まだ\"",
    "  [set affection = affection * 2]",
    "- 何もしない",
    "[endchoice]",
    "*park", "公園。", "*home", "家。", "",
  ].join("\n"));
  assert.deepEqual(JSON.parse(park!.set!), [
    {name: "route", value: "park", scope: "session", type: "string"},
    {name: "affection", add: "1", scope: "session"}]);
  assert.equal(park!.target, "park");
  assert.equal(home!.else, "disabled");
  assert.deepEqual(JSON.parse(home!.set!)[0].name, "affection");
  assert.ok(JSON.parse(JSON.parse(home!.set!)[0].expression).op === "multiply");
  // No target: picking it goes on after the block.
  assert.deepEqual(stay, {text: "何もしない"});
  // The assignments are no operations of their own and take no identity.
  const ops = compile("[choice]\n- a\n  [set route=\"a\"]\n- b\n[endchoice]\nafter\n").runtimeIr!.operations;
  assert.deepEqual(ops.map(({kind}) => kind), ["choiceOption", "choiceOption", "narration"]);
});

test("targetless options, conditions and timed defaults", () => {
  const [first, second] = options("[choice duration=3s default=2]\n- Go -> there\n- Stay -> if affection > 1\n[endchoice]\n*there\n.\n");
  assert.equal(first!.timeoutOption, "2");
  assert.equal(first!.timeoutTarget, undefined);
  assert.equal(second!.target, undefined);
  assert.ok(second!.condition !== undefined);
  // The long form may leave goto out too.
  assert.deepEqual(options("[choice text=Stay]\n"), [{text: "Stay"}]);
  assert.equal(storyCommandSchema().find(({name}) => name === "choice")!.requiresAnyOf, undefined);
});

test("mistakes in an option's assignments", () => {
  const stray = compile("[choice]\n[set route=\"x\"]\n- a\n[endchoice]\n").diagnostics;
  assert.equal(stray[0]?.code, "PXSTORY1240");
  assert.match(stray[0]?.hint ?? "", /line after the - text -> label/u);
  const unknown = compile("[choice]\n- a\n  [set nobody=1]\n[endchoice]\n").diagnostics;
  assert.equal(unknown[0]?.code, "PXSTORY1122");
  assert.equal(compile("[choice]\n- a\n  [add route 1]\n[endchoice]\n").diagnostics[0]?.code, "PXSTORY1151");
});

test("the syntax keeps assignment lines and prints options without a target", () => {
  const source = "[choice]\n- a -> x\n  [set route=\"a\"]\n- b\n[endchoice]\n";
  const document = parseStoryCst(source);
  assert.equal(printStoryCst(document), source);
  const block = document.blocks[0] as StoryChoiceBlock;
  assert.deepEqual(block.items.map((item) => item.option?.text ?? (item.assignment ? "set" : "raw")), ["a", "set", "b"]);
  assert.equal(formatStoryChoiceOption(block.items[2]!.option!), "- b");
  assert.equal(formatStoryChoiceOption({text: "c", target: "", condition: "x > 1"}), "- c -> if x > 1");
});

test("L6/finding 5: an arrow typo in an option is an error with the line as it should be", () => {
  for (const [line, arrow] of [["- Go => shop", "=>"], ["- Go → shop", "→"], ["- Go - > shop", "- >"],
    ["- 行く ー＞ shop", "ー＞"], ["- 行く ＞ shop", "＞"], ["- Go −> shop", "−>"]] as const) {
    const found = compile(`[choice]\n${line}\n[endchoice]\nafter\n*shop\n[end]\n`).diagnostics[0]!;
    assert.equal(found.code, "PXSTORY1240", line);
    assert.match(found.message, new RegExp(`^${arrow.replace(/[.*+?^${}()|[\]\-]/gu, "\$&")} is not the arrow`, "u"), line);
    assert.match(found.hint ?? "", / -> shop/u, line);
  }
  const missing = compile("[choice]\n- Go ->\n[endchoice]\n").diagnostics[0]!;
  assert.equal(missing.code, "PXSTORY1240");
  assert.match(missing.hint ?? "", /^- Go -> label, or - Go \(without ->\)/u);
  // `->` written without a space still works; a quoted text may hold an arrow.
  assert.equal(compile("[choice]\n- Go ->shop\n- \"A → B\"\n[endchoice]\n*shop\n[end]\n").valid, true);
});

test("finding 19: first mistakes get the spelling to write", () => {
  const first = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")!;
  const local = first("[end]\n*s\n[local x]\n[return]\n");
  assert.equal(local.code, "PXSTORY1250");
  assert.match(local.hint ?? "", /\[local x=0\]/u);
  const end = first("[jump end]\n");
  assert.equal(end.code, "PXSTORY1118");
  assert.match(end.hint ?? "", /\[end\] ends the story/u);
  // A label may share a command's name.
  assert.equal(compile("[jump if]\n*if\n[end]\n").valid, true);
  const twice = first("[end]\n*s n=1\n[local n=\"x\"]\n[return]\n");
  assert.equal(twice.code, "PXSTORY1322");
  assert.match(twice.hint ?? "", /n2/u);
});
