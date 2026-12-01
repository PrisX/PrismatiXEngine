import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, compileProject, parseStory, parseStoryCst, printStoryCst, renderStoryBlock,
  storyCommandSchema} from "../src/index.js";
import type {StoryChoiceBlock} from "../src/index.js";

function compile(source: string) {
  return compileStory(parseStory(source, "Story/choice.pxstory"), {documentId: "choice"});
}
const codes = (source: string) => compile(source).diagnostics.map(({code}) => code);
const labels = "*a\nA\n[end]\n*b\nB\n[end]\n*late\nL\n";

test("a timed choice carries its timeout and default on the first option", () => {
  const result = compile("[choice duration=5s default=2]\n- 行く -> a\n- 待つ -> b\n[endchoice]\n" + labels);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const [first, second] = result.runtimeIr!.operations;
  assert.deepEqual(first!.arguments, {text: "行く", target: "a", timeout: "5s", timeoutTarget: "b",
    timeoutOption: "2"});
  assert.deepEqual(second!.arguments, {text: "待つ", target: "b"});
  // default= a label; the long form writes it on the first option.
  const label = compile("[choice text=行く goto=a duration=3s default=late]\n[choice text=待つ goto=b]\n" + labels);
  assert.equal(label.valid, true, JSON.stringify(label.diagnostics));
  assert.deepEqual(label.runtimeIr!.operations[0]!.arguments,
    {text: "行く", target: "a", timeout: "3s", timeoutTarget: "late"});
  // An untimed block compiles exactly as before.
  assert.deepEqual(compile("[choice]\n- 行く -> a\n[endchoice]\n" + labels).runtimeIr!.operations[0]!.arguments,
    {text: "行く", target: "a"});
});

test("timed choice mistakes", () => {
  const block = (header: string) => `[choice ${header}]\n- 行く -> a\n- 待つ -> b\n[endchoice]\n${labels}`;
  assert.deepEqual(codes(block("duration=5s")), ["PXSTORY1247"]);
  assert.deepEqual(codes(block("default=1")), ["PXSTORY1246"]);
  assert.deepEqual(codes(block("duration=5s default=3")), ["PXSTORY1247"]);
  assert.deepEqual(codes(block("duration=5s default=nowhere")), ["PXSTORY1247"]);
  assert.deepEqual(codes(block("duration=100ms default=1")), ["PXSTORY1246"]);
  assert.deepEqual(codes(block("duration=5s default=1 speed=2")), ["PXSTORY1017"]);
  assert.deepEqual(codes("[choice text=行く goto=a]\n[choice text=待つ goto=b duration=5s default=1]\n" + labels),
    ["PXSTORY1246"]);
  const hint = compile(block("duration=5s")).diagnostics[0]!.hint!;
  assert.match(hint, /option number/u);
});

test("else disabled shows an option greyed out with a reason", () => {
  const source = "[var affection=0]\n[choice]\n- 告白する -> a if affection > 3 else disabled \"まだ早い\"\n" +
    "- 散歩する -> b\n[endchoice]\n" + labels;
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const options = result.runtimeIr!.operations.filter(({kind}) => kind === "choiceOption");
  assert.equal(options[0]!.arguments.else, "disabled");
  assert.equal(options[0]!.arguments.reason, "まだ早い");
  assert.equal(JSON.parse(options[0]!.arguments.condition!).op, "greater");
  // The long form, and without a reason.
  const long = compile("[var affection=0]\n[choice text=告白 goto=a if=\"affection > 3\" else=disabled reason=\"まだ\"]\n" +
    "[choice text=歩く goto=b]\n" + labels);
  assert.equal(long.valid, true, JSON.stringify(long.diagnostics));
  assert.equal(long.runtimeIr!.operations.find(({kind}) => kind === "choiceOption")!.arguments.reason, "まだ");
  const bare = compile("[var affection=0]\n[choice]\n- 告白 -> a if affection > 3 else disabled\n- 歩く -> b\n[endchoice]\n" + labels);
  assert.equal(bare.valid, true, JSON.stringify(bare.diagnostics));
  assert.deepEqual(bare.runtimeIr!.operations.find(({kind}) => kind === "choiceOption")!.arguments.else, "disabled");
  // A quoted "else" inside the condition is not the ending.
  const quoted = compile("[var route=\"x\"]\n[choice]\n- 行く -> a if route == \"x else y\"\n- b -> b\n[endchoice]\n" + labels);
  assert.equal(quoted.valid, true, JSON.stringify(quoted.diagnostics));
});

test("disabled option mistakes and the all-greyed warning", () => {
  const issues = (source: string) => compile("[var affection=0]\n" + source + labels)
    .diagnostics.map(({code, severity}) => `${code}:${severity}`);
  assert.deepEqual(issues("[choice text=a goto=a else=disabled]\n"), ["PXSTORY1248:error"]);
  assert.deepEqual(issues("[choice text=a goto=a if=\"affection > 1\" else=maybe]\n"), ["PXSTORY1248:error"]);
  assert.deepEqual(issues("[choice text=a goto=a if=\"affection > 1\" reason=\"x\"]\n"), ["PXSTORY1248:error"]);
  assert.deepEqual(issues("[choice]\n- a -> a if affection > 1 else nope\n[endchoice]\n"),
    ["PXSTORY1240:error", "PXSTORY1242:error"]);
  assert.deepEqual(issues("[choice]\n- a -> a if affection > 1 else disabled\n- b -> b if affection > 2 else disabled\n[endchoice]\n"),
    ["PXSTORY1249:warning"]);
  // A timed choice always has a way out, so it is not warned about.
  assert.deepEqual(issues("[choice duration=5s default=late]\n- a -> a if affection > 1 else disabled\n[endchoice]\n"), []);
});

test("the syntax tree keeps timed and disabled choices and prints them back", () => {
  const source = "[choice duration=5s default=2]\n- 告白する -> a if x > 3 else disabled \"まだ早い\"\n- 歩く -> b\n[endchoice]\n";
  const document = parseStoryCst(source);
  const block = document.blocks[0] as StoryChoiceBlock;
  assert.equal(block.kind, "choice");
  assert.deepEqual(block.args, [{name: "duration", raw: "5s"}, {name: "default", raw: "2"}]);
  assert.deepEqual(block.items[0]!.option, {text: "告白する", target: "a", condition: "x > 3", disabled: true,
    reason: "まだ早い"});
  assert.equal(printStoryCst(document), source);
  assert.deepEqual(renderStoryBlock(block), source.trimEnd().split("\n"));
  // A [choice text=...] line is an option of its own, not a block header.
  const single = parseStoryCst("[choice text=a goto=a]\n- b -> b\n");
  assert.equal(single.blocks[0]!.kind, "command");
});

test("the command schema lists the new choice arguments", () => {
  const choice = storyCommandSchema().find(({name}) => name === "choice")!;
  for (const name of ["else", "reason", "duration", "default"])
    assert.ok(choice.parameters.some((parameter) => parameter.name === name), name);
  const set = storyCommandSchema().find(({name}) => name === "set")!;
  assert.equal(set.parameters.find(({name}) => name === "value")!.kind.type, "formula");
});

test("a project build renames a default label like the scene's labels", () => {
  const compiled = compileProject({project: {name: "Timed"}, sourceFiles: {
    "Story/main.pxstory": "[choice duration=4s default=late]\n- a -> a\n- b -> b\n[endchoice]\n" + labels,
  }});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const option = compiled.artifact!.runtimeIr!.operations.find(({kind}) => kind === "choiceOption")!;
  const late = compiled.artifact!.runtimeIr!.operations.find(({kind, text}) => kind === "label" && text === "*late")!;
  assert.equal(option.arguments.timeoutTarget, late.arguments.target);
});

test("a default option with a condition is warned about", () => {
  const found = compile("[var ok=false]\n[choice duration=5s default=1]\n- 行く -> a if ok else disabled\n- 待つ -> b\n[endchoice]\n" + labels)
    .diagnostics.map(({code, severity}) => `${code}:${severity}`);
  assert.deepEqual(found, ["PXSTORY1284:warning"]);
  assert.deepEqual(compile("[var ok=false]\n[choice duration=5s default=late]\n- 行く -> a if ok else disabled\n- 待つ -> b\n[endchoice]\n" + labels)
    .diagnostics.map(({code}) => code), []);
  // An untimed choice whose every option can be greyed out still warns.
  assert.deepEqual(compile("[var ok=false]\n[choice]\n- 行く -> a if ok else disabled\n[endchoice]\n" + labels)
    .diagnostics.map(({code}) => code), ["PXSTORY1249"]);
});
