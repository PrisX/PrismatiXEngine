// Choice options with a body: the lines indented under an option run when it
// is picked, then the story goes on after [endchoice] (or to `-> label`).
// The compiled program uses only labels, jumps and options, every generated
// name comes from the option's own line identity, and the body's lines are
// ordinary Story lines with ordinary save identities.

import assert from "node:assert/strict";
import test from "node:test";

import {applyStoryIdentityMap, compileStory, externalizeStoryIds, formatStoryChoiceOption, parseStory, parseStoryCst,
  printStoryCst, renderStoryBlock, reparseStoryCst, stableSourceIdReport, storyCommandSchema,
  synchronizeStoryIdentityMap} from "../src/index.js";
import type {GameDocument, RuntimeIrOperation, StoryChoiceBlock} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, gallery: [], unlockables: [],
  variables: [{name: "mood", type: "integer", default: 0, scope: "session"},
    {name: "route", type: "string", default: "", scope: "session"}]};

function compile(source: string, path = "Story/bodies.pxstory") {
  return compileStory(parseStory(source, path), {documentId: "bodies", game});
}

function operations(source: string): readonly RuntimeIrOperation[] {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations;
}

/** Each operation as `kind target-or-text`, with generated names shortened to their part. */
function flow(ops: readonly RuntimeIrOperation[]): string[] {
  const named = new Map<string, string>();
  const short = (name: string): string => {
    if (!name.startsWith("pxchoice.")) return name;
    if (!named.has(name)) named.set(name, `${name.endsWith(".end") ? "end" : "body"}${named.size + 1}`);
    return named.get(name)!;
  };
  return ops.map(({kind, arguments: args}) => `${kind} ${args.target !== undefined ? short(args.target)
    : args.text ?? args.name ?? ""}`.trim());
}

const umbrella = [
  "[choice]",
  "- 撐傘",
  "  @白音 「一起撐吧。」",
  "  [set mood = 1]",
  "- 淋雨 -> rain",
  "- 什麼都不說",
  "[endchoice]",
  "雨還在下。",
  "[end]",
  "*rain",
  "淋濕了。",
  "[end]",
  "",
].join("\n");

test("an option's body runs when it is picked, then the story goes on after the choice", () => {
  assert.deepEqual(flow(operations(umbrella)), [
    "choiceOption body1", "choiceOption rain", "choiceOption 什麼都不說",
    // An option without a target (or no option offered) goes on after the choice.
    "jump end2",
    "label body1", "dialogue 「一起撐吧。」", "setVariable mood", "jump end2",
    "label end2", "narration 雨還在下。", "endStory", "label rain", "narration 淋濕了。", "endStory",
  ]);
  // A choice without bodies compiles as before: its options and nothing else.
  assert.deepEqual(flow(operations("[choice]\n- a\n- b -> x\n[endchoice]\n*x\n")),
    ["choiceOption a", "choiceOption x", "label x"]);
});

test("one mechanism: [set] lines under an option are its body", () => {
  const ops = operations("[choice]\n- 公園へ -> park\n  [set route = \"park\"]\n  [add mood 1]\n- 家\n[endchoice]\n" +
    "*park\n公園。\n");
  assert.deepEqual(flow(ops), ["choiceOption body1", "choiceOption 家", "jump end2", "label body1",
    "setVariable route", "setVariable mood", "jump park", "label end2", "label park", "narration 公園。"]);
  assert.ok(ops.every(({arguments: args}) => args.set === undefined));
  // They are lines of their own, with identities like any line.
  const report = stableSourceIdReport("[choice]\n- a\n  [set mood = 1]\n- b\n[endchoice]\n");
  assert.deepEqual(report.entries.map(({command, line}) => [command, line]), [["choice", 2], ["set", 3], ["choice", 4]]);
});

test("a body and a target: the body runs, then the story goes to the label", () => {
  const ops = operations("[choice]\n- Go -> there\n  Off we go.\n[endchoice]\nStay.\n[end]\n*there\nThere.\n");
  assert.deepEqual(flow(ops), ["choiceOption body1", "jump end2", "label body1", "narration Off we go.",
    "jump there", "label end2", "narration Stay.", "endStory", "label there", "narration There."]);
});

test("bodies hold any lines: conditions, loops, calls and nested choices with their own bodies", () => {
  const source = [
    "[var items=[\"a\"]]",
    "[choice]",
    "- 調べる",
    "  [if mood > 0]",
    "    機嫌がいい。",
    "  [else]",
    "    いつも通り。",
    "  [endif]",
    "  [for it in items]",
    "  {it}",
    "  [endfor]",
    "  [call helper]",
    "  [choice]",
    "  - 奥へ",
    "    奥に進んだ。",
    "  - 戻る -> back",
    "    戻った。",
    "  [endchoice]",
    "  探索終わり。",
    "- 帰る -> back",
    "[endchoice]",
    "続き。",
    "[end]",
    "*back",
    "帰った。",
    "[end]",
    "*helper",
    "手伝い。",
    "[return]",
    "",
  ].join("\n");
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const shown = flow(result.runtimeIr!.operations);
  // The outer options, then its body, which holds the inner choice and its bodies.
  assert.deepEqual(shown.slice(0, 4), ["choiceOption body1", "choiceOption back", "jump end2", "label body1"]);
  const inner = shown.indexOf("narration 奥に進んだ。");
  const after = shown.indexOf("narration 探索終わり。");
  assert.ok(inner > 0 && after > inner && shown.indexOf("narration 続き。") > after, shown.join("\n"));
  assert.ok(shown.includes("callFragment helper"));
  // The inner option with a body and a target goes on to it after its body.
  assert.equal(shown[shown.indexOf("narration 戻った。") + 1], "jump back");
});

test("generated names come from the options' own identities, so edits elsewhere leave them alone", () => {
  const first = compile(umbrella).runtimeIr!.operations;
  // Moving the whole choice down a line changes the fallback identities; with
  // a sidecar, adding an option above keeps every name and body line.
  const externalized = externalizeStoryIds(umbrella, {path: "Story/bodies.pxstory"});
  assert.equal(externalized.valid, true, JSON.stringify(externalized.diagnostics));
  const before = compileStory(applyStoryIdentityMap(parseStory(externalized.source!, "Story/bodies.pxstory"),
    externalized.map!), {documentId: "bodies", game}).runtimeIr!.operations;
  const edited = externalized.source!.replace("- 撐傘\n", "- 先に走る\n  走った。\n- 撐傘\n");
  const synced = synchronizeStoryIdentityMap(edited, externalized.map!, {path: "Story/bodies.pxstory"});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  const after = compileStory(applyStoryIdentityMap(parseStory(edited, "Story/bodies.pxstory"), synced.map!),
    {documentId: "bodies", game}).runtimeIr!.operations;
  const body = (ops: readonly RuntimeIrOperation[]) => {
    const start = ops.findIndex(({kind, text}) => kind === "dialogue" && text.includes("一起撐吧"));
    return ops.slice(start - 1, start + 3).map(({operationId, sourceId, kind, arguments: args}) =>
      ({operationId, sourceId, kind, args}));
  };
  assert.deepEqual(body(after), body(before));
  assert.equal(first.length, before.length);
  // The names are the option's identity, hashed: never a position.
  assert.match(before.find(({kind}) => kind === "choiceOption")!.arguments.target!, /^pxchoice\.[0-9a-f]{16}\.body$/u);
});

test("options named by [id] anchors stay together, and their names follow the anchor in every language", () => {
  const program = (source: string) => {
    const externalized = externalizeStoryIds(source, {path: "Story/bodies.pxstory"});
    assert.equal(externalized.valid, true, JSON.stringify(externalized.diagnostics));
    // Anchors by name, as an import or a translation shares them across languages.
    const map = {...externalized.map!, entries: externalized.map!.entries.map(({sourceId: _sourceId, ...entry}, index) =>
      ({...entry, id: `line${index}`}))};
    const result = compileStory(applyStoryIdentityMap(parseStory(externalized.source!, "Story/bodies.pxstory"), map),
      {documentId: "bodies", game});
    assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
    return result.runtimeIr!.operations;
  };
  const english = program("[choice]\n- Umbrella\n  Together.\n  [set mood = 1]\n- Rain -> rain\n[endchoice]\nOn.\n*rain\nWet.\n");
  const japanese = program("[choice]\n- 傘\n  一緒に。\n  [set mood = 1]\n- 雨 -> rain\n[endchoice]\n続き。\n*rain\n濡れた。\n");
  assert.deepEqual(flow(english).slice(0, 4), ["choiceOption body1", "choiceOption rain", "jump end2", "label body1"]);
  const control = (ops: readonly RuntimeIrOperation[]) => ops.filter(({kind}) => kind !== "narration")
    .map(({kind, sourceId, arguments: {target}}) => [kind, sourceId, target]);
  assert.deepEqual(control(japanese), control(english));
});

test("a timed choice whose default option has a body takes it when time runs out", () => {
  const ops = operations("[choice duration=5s default=2]\n- 行く -> there\n- 待つ\n  待った。\n[endchoice]\n" +
    "後。\n[end]\n*there\n.\n");
  const [first, second] = ops;
  assert.equal(first!.arguments.timeoutOption, "2");
  assert.equal(first!.arguments.timeoutTarget, second!.arguments.target);
  assert.match(second!.arguments.target!, /\.body$/u);
});

test("inside a subroutine a body uses its parameters and [local]s, and may [return]", () => {
  const result = compile([
    "[call shop qty=1 -> mood]", "[end]",
    "*shop qty=1", "[local price=10]",
    "[choice]", "- 二つ", "  [set qty = 2]", "  [return qty * price]", "- 一つ", "[endchoice]",
    "[return qty * price]", "",
  ].join("\n"));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const set = result.runtimeIr!.operations.find(({kind, arguments: args}) => kind === "setVariable" && args.name === "qty")!;
  assert.equal(set.arguments.scope, "local");
  // Jumping out of a body is fine.
  assert.equal(compile("[choice]\n- a\n  [jump x]\n- b\n[endchoice]\n*x\n[end]\n").valid, true);
});

test("a macro may be called in a body, and may hold a choice with bodies", () => {
  const ops = operations("[macro pick]\n[choice]\n- 右\n  右へ。\n- 左\n[endchoice]\n[endmacro]\n" +
    "[choice]\n- 迷う\n  [pick]\n  迷った。\n- 進む\n[endchoice]\n終わり。\n");
  const shown = flow(ops);
  assert.ok(shown.indexOf("narration 右へ。") < shown.indexOf("narration 迷った。"), shown.join("\n"));
  assert.ok(shown.indexOf("narration 迷った。") < shown.indexOf("narration 終わり。"));
});

test("the three likeliest mistakes say what to type", () => {
  const first = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")!;
  // Forgetting to indent the body.
  const flat = first("[choice]\n- 撐傘\n@白音 「一起撐吧。」\n- 淋雨\n[endchoice]\n");
  assert.equal(flat.code, "PXSTORY1330");
  assert.equal(flat.span?.start.line, 3);
  assert.match(flat.hint ?? "", /@白音 「一起撐吧。」 +\(with 2 spaces before it\)/u);
  // Indenting the next option.
  const option = first("[choice]\n- 撐傘\n  @白音 「一起撐吧。」\n  - 淋雨\n[endchoice]\n");
  assert.equal(option.code, "PXSTORY1331");
  assert.match(option.hint ?? "", /^Line it up with the other options: - 淋雨$/u);
  // [endchoice] inside a body.
  const closing = first("[choice]\n- 撐傘\n  一起撐吧。\n  [endchoice]\n雨還在下。\n");
  assert.equal(closing.code, "PXSTORY1332");
  assert.match(closing.hint ?? "", /\[endchoice\]$/u);
  assert.equal(compile("[choice]\n- 撐傘\n  一起撐吧。\n  [endchoice]\n雨還在下。\n").diagnostics.length, 1);
});

test("indentation: tabs or two or more spaces; what is ambiguous or full-width is reported, never guessed", () => {
  const codes = (source: string) => compile(source).diagnostics.map(({code, severity}) => `${code}${severity === "warning" ? "?" : ""}`);
  assert.deepEqual(codes("[choice]\n- a\n\tA.\n\t[set mood = 1]\n- b\n    B.\n[endchoice]\n"), []);
  // Tabs and spaces may mix where the reading does not depend on a tab's
  // width; a tab beside two spaces does (a tab may be 2 columns wide, or 8).
  assert.deepEqual(codes("[choice]\n- a\n\tA.\n\t  [set mood = 1]\n[endchoice]\n"), []);
  assert.deepEqual(codes("[choice]\n- a\n\tA.\n  [set mood = 1]\n[endchoice]\n"), ["PXSTORY1333"]);
  assert.deepEqual(codes("[choice]\n- a\n  A.\n  \t[set mood = 1]\n[endchoice]\n"), []);
  assert.deepEqual(codes("\t[choice]\n\t- a\n    A.\n\t- b\n\t[endchoice]\n"), ["PXSTORY1333"]);
  // A full-width space, one space.
  const wide = compile("[choice]\n- a\n　A.\n[endchoice]\n").diagnostics;
  assert.deepEqual(wide.map(({code}) => code), ["PXSTORY1333"]);
  assert.match(wide[0]!.hint ?? "", /half-width/u);
  assert.deepEqual(codes("[choice]\n- a\n A.\n[endchoice]\n"), ["PXSTORY1333"]);
  // Less indented than the body's first line: still the body, with a hint.
  const less = compile("[choice]\n- a\n    A.\n  B.\n[endchoice]\n");
  assert.deepEqual(less.diagnostics.map(({code, severity}) => [code, severity]), [["PXSTORY1334", "warning"]]);
  assert.ok(less.runtimeIr!.operations.some(({text}) => text === "B."));
});

test("lines that only look like a body are errors with a hint", () => {
  const code = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")?.code;
  assert.equal(code("[choice]\n- a\n  A.\n[endchoice]\n  B.\n"), "PXSTORY1335");
  assert.equal(code("[choice]\n  [set mood = 1]\n- a\n[endchoice]\n"), "PXSTORY1335");
  assert.equal(code("[choice]\n[set mood = 1]\n- a\n[endchoice]\n"), "PXSTORY1240");
  // A label in a body (nothing may jump into one), an [if] that leaves it.
  const label = compile("[choice]\n- a\n  *inside\n  A.\n[endchoice]\n[jump inside]\n").diagnostics[0]!;
  assert.equal(label.code, "PXSTORY1336");
  assert.match(label.hint ?? "", /\[jump inside\]/u);
  assert.equal(code("[choice]\n- a\n  [if mood > 0]\n  A.\n- b\n[endchoice]\n[endif]\n"), "PXSTORY1337");
  assert.equal(code("[if mood > 0]\n[choice]\n- a\n  [endif]\n[endchoice]\n"), "PXSTORY1337");
});

test("the syntax tree holds each option's body as blocks, with where it starts", () => {
  const source = "[choice]\n- a -> x\n  [set route = \"a\"]\n\n  @guide Hi.\n- b\n  [choice]\n  - c\n    C.\n  [endchoice]\n[endchoice]\n";
  const document = parseStoryCst(source);
  assert.equal(printStoryCst(document), source);
  const block = document.blocks[0] as StoryChoiceBlock;
  assert.equal(block.closed, true);
  const options = block.items.filter((item) => item.option !== undefined);
  assert.deepEqual(options.map((item) => [item.option!.text, item.line, item.body?.map(({kind}) => kind)]),
    [["a", 1, ["command", "blank", "dialogue"]], ["b", 5, ["choice"]]]);
  const inner = options[1]!.body![0] as StoryChoiceBlock;
  assert.deepEqual(inner.items.map((item) => [item.option?.text, item.line, item.body?.length]), [["c", 1, 1]]);
  // Written again from its fields, the block keeps its bodies as written.
  assert.deepEqual(renderStoryBlock(block), source.trimEnd().split("\n"));
  assert.equal(formatStoryChoiceOption(options[1]!.option!), "- b");
  // An edit inside a body re-parses as a full parse would.
  const edited = source.replace("    C.", "    C!");
  assert.equal(printStoryCst(reparseStoryCst({text: source, document}, edited)), edited);
  assert.equal(storyCommandSchema().find(({name}) => name === "choice")!.requiresAnyOf, undefined);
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
