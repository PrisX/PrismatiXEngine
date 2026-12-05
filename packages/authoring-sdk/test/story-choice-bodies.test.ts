// Choice options with a body: the lines after an option, up to the next option
// or [endchoice], run when it is picked, then the story goes on after
// [endchoice] (or to `-> label`). Indentation means nothing.
// The compiled program uses only labels, jumps and options, every generated
// name comes from the option's own line identity, and the body's lines are
// ordinary Story lines with ordinary save identities.

import assert from "node:assert/strict";
import test from "node:test";

import {applyStoryIdentityMap, compileStory, escapeStoryOptionText, externalizeStoryIds, formatStory, formatStoryChoiceOption,
  isStoryFormatted, parseStory, parseStoryCst, printStoryCst, renderStoryBlock, reparseStoryCst, stableSourceIdReport,
  storyCommandSchema, storyIndentationAfter, synchronizeStoryIdentityMap} from "../src/index.js";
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

test("a choice ends at its [endchoice]: the next block is the next menu, whatever lies between", () => {
  // The Player gathers options in a row up to a label of their own: a block
  // right after another starts with one (`menu`), so it is a menu of its own.
  const menus = (source: string): string[][] => {
    const result: string[][] = [];
    let current: string[] | undefined;
    for (const {kind, arguments: args} of operations(source)) {
      if (kind === "choiceOption") (current ??= (result.push([]), result.at(-1)!)).push(args.text ?? args.target ?? "");
      else current = undefined;
    }
    return result;
  };
  for (const between of ["", "\n", "\n\n", "\n; 下一個問題\n"]) {
    const source = `[choice]\n- 晴\n- 雨\n[endchoice]${between}\n[choice]\n- 傘\n- 帽子\n[endchoice]\n走吧。\n`;
    assert.deepEqual(menus(source), [["晴", "雨"], ["傘", "帽子"]], JSON.stringify(between));
    const labels = operations(source).filter(({kind}) => kind === "label");
    assert.equal(labels.length, 1, "one hidden label starts the second menu");
    assert.match(labels[0]!.arguments.target!, /^pxchoice\.[0-9a-f]+\.menu$/u);
  }
  // Two timed blocks in a row: each its own timer and default (PXSTORY1246 before).
  const timed = compile("[choice duration=5s default=1]\n- 等\n- 走\n[endchoice]\n" +
    "[choice duration=3s default=2]\n- 左\n- 右\n[endchoice]\n");
  assert.equal(timed.valid, true, JSON.stringify(timed.diagnostics));
  const options = timed.runtimeIr!.operations.filter(({kind}) => kind === "choiceOption");
  assert.deepEqual(options.map(({arguments: args}) => [args.text, args.timeout !== undefined, args.timeoutOption]),
    [["等", true, "1"], ["走", false, undefined], ["左", true, "2"], ["右", false, undefined]]);
  // With bodies too: each block keeps its own options and bodies.
  assert.deepEqual(menus("[choice]\n- 晴\n  好天氣。\n- 雨\n[endchoice]\n[choice]\n- 傘\n- 帽子\n  戴上。\n[endchoice]\n"),
    [["晴", "雨"], ["傘", "帽子"]]);
  // [choice] lines in a row outside blocks are still one menu.
  assert.deepEqual(menus("[choice text=a goto=x]\n[choice text=b goto=x]\n*x\n"), [["a", "b"]]);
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

/** The compiled program with the source map's places left out: what formatting must never change. */
function program(source: string): string {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return JSON.stringify(result.runtimeIr);
}

test("indentation means nothing: unindented, wildly indented, tabs and full-width spaces read alike", () => {
  const plain = umbrella.split("\n").map((line) => line.trimStart()).join("\n");
  const wild = umbrella.split("\n").map((line, index) => line.trim() === "" ? line
    : `${["", "\t", "      ", "　　", " \t　"][index % 5]}${line.trimStart()}`).join("\n");
  const expected = program(umbrella);
  for (const source of [plain, wild, umbrella.replaceAll("  @", "\t@").replaceAll("  [", "　[")]) {
    assert.deepEqual(compile(source).diagnostics, []);
    assert.equal(program(source), expected);
  }
  // A body line indented less than the option, or [endchoice] indented into the body: still the same choice.
  assert.equal(program("  [choice]\n    - 撐傘\n@白音 「一起撐吧。」\n [set mood = 1]\n  - 淋雨 -> rain\n      - 什麼都不說\n" +
    "        [endchoice]\n雨還在下。\n[end]\n*rain\n淋濕了。\n[end]\n"), expected);
});

test("nested choices need no indentation: [choice] … [endchoice] delimits itself", () => {
  const nested = ["[choice]", "- 調べる", "[choice]", "- 奥へ", "奥に進んだ。", "- 戻る -> back", "戻った。", "[endchoice]",
    "探索終わり。", "- 帰る -> back", "[endchoice]", "続き。", "[end]", "*back", "帰った。", "[end]", ""].join("\n");
  const shown = flow(operations(nested));
  assert.deepEqual(shown.slice(0, 4), ["choiceOption body1", "choiceOption back", "jump end2", "label body1"]);
  assert.ok(shown.indexOf("narration 奥に進んだ。") < shown.indexOf("narration 探索終わり。"), shown.join("\n"));
  assert.equal(shown[shown.indexOf("narration 戻った。") + 1], "jump back");
  const outer = parseStoryCst(nested).blocks[0] as StoryChoiceBlock;
  assert.deepEqual(outer.items.filter((item) => item.option).map((item) => [item.option!.text, item.body?.map(({kind}) => kind)]),
    [["調べる", ["choice", "narration"]], ["帰る", undefined]]);
});

test("`-- text` is text starting with `- `; `-` without a space is text too", () => {
  const ops = operations("[choice]\n- a\n-- 3 is the answer\n--- two dashes\n-3度の朝。\n- b\n[endchoice]\n-- outside\n");
  assert.deepEqual(flow(ops).filter((line) => line.startsWith("narration")),
    ["narration - 3 is the answer", "narration -- two dashes", "narration -3度の朝。", "narration - outside"]);
  assert.equal(flow(ops).filter((line) => line.startsWith("choiceOption")).length, 2);
});

test("the escape holds on continued lines, and `-->` is text starting with `->`", () => {
  // In an option's lines, a `\` continuation starting with `- ` must be
  // written `-- `; the Player shows `- ` (it showed the `-- `).
  const ops = operations("[choice]\n- a\n  一行目\\\n  -- 二行目\n  -->次へ\n- b\n[endchoice]\n-->outside\\\n-->continued\n");
  const texts = ops.filter(({kind}) => kind === "narration").map(({arguments: args}) => args.text);
  assert.deepEqual(texts, ["一行目\n- 二行目", "->次へ", "->outside\n->continued"]);
  assert.equal(ops.filter(({kind}) => kind === "choiceOption").length, 2, "neither line became an option");
  // Writers escape what they put on any line, the way the parser reads it.
  assert.equal(escapeStoryOptionText("->次へ"), "-->次へ");
  assert.equal(escapeStoryOptionText("一\n- 二\n->三"), "一\n-- 二\n-->三");
  assert.equal(escapeStoryOptionText("-3度"), "-3度");
  for (const text of ["- a", "->b", "-- c", "一\n- 二"]) {
    const line = escapeStoryOptionText(text).split("\n").join("\\\n");
    const back = operations(`[choice]\n- x\n  ${line.split("\n").join("\n  ")}\n[endchoice]\n`)
      .filter(({kind}) => kind === "narration").map(({arguments: args}) => args.text);
    assert.deepEqual(back, [text], text);
  }
});

test("formatStory indents bodies two spaces per level, keeps everything else, and changes no identity or program", () => {
  const messy = "; 註解\r\n[var n=0]\r\n\t[choice duration=5s default=2]\r\n  - 一\r\n@白音 甲\\\r\n   乙\r\n\r\n" +
    "  ; 中間的註解\r\n[choice]\r\n- 內\r\n內文。\r\n[endchoice]\r\n- 二\r\n [set n = 1]\r\n" +
    "   [endchoice]\r\n　後。  \r\n  [macro m]\r\n   keep  \r\n [endmacro]\r\n";
  const formatted = formatStory(messy);
  assert.equal(formatted, "; 註解\r\n[var n=0]\r\n[choice duration=5s default=2]\r\n- 一\r\n  @白音 甲\\\r\n  乙\r\n\r\n" +
    "  ; 中間的註解\r\n  [choice]\r\n  - 內\r\n    內文。\r\n  [endchoice]\r\n- 二\r\n  [set n = 1]\r\n" +
    "[endchoice]\r\n後。  \r\n[macro m]\r\n   keep  \r\n[endmacro]\r\n");
  assert.equal(formatStory(formatted), formatted);
  assert.equal(isStoryFormatted(formatted), true);
  assert.equal(program(formatted), program(messy));
  // Fallback identities and sidecar fingerprints ignore leading whitespace.
  assert.deepEqual(parseStory(formatted).nodes.map(({id}) => id), parseStory(messy).nodes.map(({id}) => id));
  const externalized = externalizeStoryIds(messy, {path: "Story/bodies.pxstory"});
  const reformatted = formatStory(externalized.source!);
  assert.equal(synchronizeStoryIdentityMap(reformatted, externalized.map!, {path: "Story/bodies.pxstory"}).added, 0);
  assert.deepEqual(applyStoryIdentityMap(parseStory(reformatted, "Story/bodies.pxstory"), externalized.map!).diagnostics, []);
  // Safe on mistakes: an unclosed choice leaves the rest as written; nothing is dropped.
  const broken = "[choice]\n- a\n   A.\n\t- b\n";
  assert.equal(formatStory(broken), broken);
  assert.equal(formatStory("   \n\t[choice]\n"), "\n[choice]\n");
  // An editor's Enter: under an option its body's indentation, after [choice] the options'.
  assert.equal(storyIndentationAfter(formatted, 3), "  ");
  assert.equal(storyIndentationAfter(formatted, 2), "");
  assert.equal(storyIndentationAfter(formatted, 10), "    ");
});

test("lines that are not options are errors with a hint", () => {
  const code = (source: string) => compile(source).diagnostics.find(({severity}) => severity === "error")?.code;
  assert.equal(code("[choice]\n  [set mood = 1]\n- a\n[endchoice]\n"), "PXSTORY1240");
  assert.equal(code("[choice]\n[set mood = 1]\n- a\n[endchoice]\n"), "PXSTORY1240");
  const before = compile("[choice]\nprose\n- a\n[endchoice]\n").diagnostics[0]!;
  assert.equal(before.code, "PXSTORY1240");
  assert.match(before.hint ?? "", /- and a space/u);
  assert.match(compile("[choice]\n-a\n- b\n[endchoice]\n").diagnostics[0]!.hint ?? "", /^- a$/u);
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
