import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, compileStoryProject, createStoryMacroLibrary, isStoryName, isStoryVariableName, mergeStoryVariables,
  normalizeStoryName, parseStory, storyNameHint, validateDocument} from "../src/index.js";
import type {CharacterDocument, GameDocument, StoryIndexDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, variables: [], gallery: [], unlockables: []};

function compile(source: string, context: Record<string, unknown> = {}) {
  return compileStory(parseStory(source, "Story/names.pxstory"), {documentId: "names", game, ...context});
}

test("a Story name is letters and digits of any language, _, - and ., read in NFKC", () => {
  for (const name of ["start", "chapter-1.intro_2", "_flag", "1st", "公園", "好感度", "名前2", "Ünïcödé", "Ѐлка",
    "가나다", "ラスト・シーン", "ＡＢＣ"]) assert.equal(isStoryName(name), true, name);
  for (const name of ["", "-x", ".x", "公園 夜", "公園　夜", "「公園」", "公園。", "a,b", "x".repeat(257),
    "a\u200db", "a\u200cb", "a\ufe0fb", "a\u00adb", "a\u200fb"])
    assert.equal(isStoryName(name), false, name);
  // L1: NFKC, as Python and Ren'Py read names: full-width, half-width and ligatures are one name.
  assert.equal(normalizeStoryName("ＨＰ"), "HP");
  assert.equal(normalizeStoryName("ｶﾈ"), "カネ");
  assert.equal(normalizeStoryName("ﬁ"), "fi");
  // Invisible characters are refused, saying which and where.
  assert.match(storyNameHint("a\u200db") ?? "", /invisible character \(U\+200D\) after "a"; retype it as ab/u);
  // L2: a variable name has no - or .
  assert.equal(isStoryVariableName("hp_max"), true);
  assert.equal(isStoryVariableName("hp-max"), false);
  assert.equal(isStoryVariableName("a.b"), false);
  assert.match(storyNameHint("hp-max", true) ?? "", /write hp_max$/u);
  // か + combining dakuten is が.
  const decomposed = "が";
  assert.equal(normalizeStoryName(decomposed), "が");
  assert.equal(isStoryName(decomposed), true);
  assert.match(storyNameHint("公園　夜") ?? "", /公園_夜/u);
  assert.equal(storyNameHint("ＡＢＣ"), undefined);
  assert.equal(storyNameHint("公園"), undefined);
});

test("labels, jumps and choices take names in any language", () => {
  const result = compile("[jump 公園]\n*公園\n[choice]\n- 帰る -> 家\n[endchoice]\n*家\nfin\n");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const operations = result.runtimeIr!.operations;
  assert.deepEqual(operations.map(({kind, arguments: args}) => [kind, args.target]), [
    ["jump", "公園"], ["label", "公園"], ["choiceOption", "家"], ["label", "家"], ["narration", undefined]]);
  // A target written with a combining mark finds the composed label.
  const nfd = compile("*が\n[jump が]\n");
  assert.equal(nfd.valid, true, JSON.stringify(nfd.diagnostics));
  assert.equal(nfd.runtimeIr!.operations[1]!.arguments.target, "が");
  // Spaces and full-width forms are not name characters; the hint says what to write.
  const spaced = compile("*公園　夜\n").diagnostics.find(({code}) => code === "PXSTORY1010");
  assert.ok(spaced?.hint?.includes("公園_夜"), JSON.stringify(spaced));
  // Full-width letters are the half-width name (NFKC).
  const wide = compile("[jump ABC]\n*ＡＢＣ\n");
  assert.equal(wide.valid, true, JSON.stringify(wide.diagnostics));
  assert.equal(wide.runtimeIr!.operations[1]!.arguments.target, "ABC");
  const invisible = compile("*a\u200db\n").diagnostics[0]!;
  assert.equal(invisible.code, "PXSTORY1010");
  assert.match(invisible.message, /invisible character \(U\+200D\)/u);
  // Finding 19: KAG's `*start|Title`.
  const kag = compile("*start|Title\n").diagnostics[0]!;
  assert.equal(kag.code, "PXSTORY1010");
  assert.match(kag.hint ?? "", /^Drop \|Title: write \*start/u);
});

test("variables declared, set, compared and shown in any language", () => {
  const result = compile([
    "[var 好感度=0]", "[var 名前=\"湊\"]", "[set 好感度 = 好感度 + 2]", "[add 好感度 1]",
    "[if 好感度 >= 3 && 名前 == \"湊\"]", "{名前}の好感度は{好感度}。", "[endif]",
    "[input var=名前 prompt=\"名前は？\"]", "",
  ].join("\n"));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const operations = result.runtimeIr!.operations;
  assert.equal(operations[0]!.arguments.name, "好感度");
  assert.deepEqual(JSON.parse(operations[0]!.arguments.expression!).left, {kind: "variable", name: "好感度"});
  assert.equal(operations[1]!.arguments.name, "好感度");
  assert.equal(operations[3]!.arguments.text, "{名前}の好感度は{好感度}。");
  assert.equal(operations[5]!.arguments.variable, "名前");
  // An unknown name: the usual error, with a suggestion.
  const typo = compile("[var 好感度=0]\n[set 好感=1]\n").diagnostics[0]!;
  assert.equal(typo.code, "PXSTORY1122");
  assert.equal(typo.hint, "Did you mean 好感度?");
  // {笑} that is no variable stays text and is not worth a warning; one letter
  // off a variable is.
  assert.deepEqual(compile("[var 好感度=0]\n（{笑}）\n").diagnostics, []);
  assert.match(compile("[var 好感度=0]\n{好感}\n").diagnostics[0]?.hint ?? "", /Did you mean \{好感度\}/u);
  // The published catalog accepts the names.
  assert.equal(validateDocument("game", {format: "PrismatiXGame", schemaRevision: 1,
    variables: [{name: "好感度", type: "integer", default: 0, scope: "session"}], gallery: [], unlockables: []}).valid, true);
  assert.equal(validateDocument("game", {format: "PrismatiXGame", schemaRevision: 1,
    variables: [{name: "好感度　", type: "integer", default: 0, scope: "session"}], gallery: [], unlockables: []}).valid, false);
});

test("macros and their parameters take names in any language", () => {
  const result = compile([
    "[macro 叫ぶ 誰 台詞 大きさ=150%]", "@%誰 [size=%大きさ]%台詞[/size]", "@%誰様 %%", "[endmacro]",
    "[叫ぶ 湊 「わあ」]", "[叫ぶ 誰=雫 台詞=「うるさい」 大きさ=200%]", "",
  ].join("\n"));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const texts = result.runtimeIr!.operations.map(({arguments: args}) => [args.speaker, args.text]);
  assert.deepEqual(texts, [["湊", "[size=150%]「わあ」[/size]"], ["湊様", "%"],
    ["雫", "[size=200%]「うるさい」[/size]"], ["雫様", "%"]]);
  const shared = createStoryMacroLibrary([{path: "Story/_m.pxstory", source: "[macro 場面転換 背景]\n[bg %背景]\n[endmacro]\n"}]);
  assert.deepEqual(shared.diagnostics, []);
  assert.ok(shared.library.macros.has("場面転換"));
  // An ASCII parameter followed by an ASCII letter is still no parameter.
  const ascii = compile("[macro talk who]\n@x %whox\n[endmacro]\n[talk a]\n");
  assert.equal(ascii.runtimeIr!.operations[0]!.arguments.text, "%whox");
  const bad = compile("[macro a\u200db]\nx\n[endmacro]\n").diagnostics.find(({code}) => code === "PXSTORY1191");
  assert.match(bad?.hint ?? "", /invisible character/u);
  const parameter = compile("[macro m hp-max]\nx\n[endmacro]\n").diagnostics.find(({code}) => code === "PXSTORY1192");
  assert.match(parameter?.hint ?? "", /hp_max/u);
});

test("character and expression aliases in any language", () => {
  const minato: CharacterDocument = {format: "PrismatiXCharacter", schemaRevision: 1,
    id: "11111111-1111-4111-8111-111111111111", displayName: "Minato", aliases: ["湊"],
    defaultExpressionId: "22222222-2222-4222-8222-222222222222",
    expressions: [{id: "22222222-2222-4222-8222-222222222222", name: "Smile", aliases: ["笑顔"],
      assetId: "33333333-3333-4333-8333-333333333333"}]};
  assert.equal(validateDocument("character", minato).valid, true, JSON.stringify(validateDocument("character", minato).diagnostics));
  const result = compile("[show 湊 笑顔 left]\n@湊[笑顔] やあ。\n", {characters: [minato]});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const [shown, again, line] = result.runtimeIr!.operations;
  assert.equal(shown!.arguments.character, minato.id);
  assert.equal(again!.arguments.expression, minato.expressions[0]!.id);
  assert.equal(line!.arguments.speaker, "Minato");
});

test("scene ids in any language", () => {
  const storyIndex: StoryIndexDocument = {format: "PrismatiXStoryIndex", schemaRevision: 1, id: "s",
    entryScene: "序章", chapters: [{id: "第一部", title: "第一部", scenes: ["序章", "公園"]}],
    scenes: [{id: "序章", sources: {ja: "序章.pxstory"}}, {id: "公園", sources: {ja: "公園.pxstory"}}]};
  assert.equal(validateDocument("storyIndex", storyIndex).valid, true);
  const result = compileStoryProject({storyIndex, locale: "ja", sourceFiles: {
    "序章.pxstory": "始まり。\n[jump 夜 scene=公園]\n", "公園.pxstory": "*夜\n夜の公園。\n[end]\n"}});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
});

test("ASCII Stories compile exactly as before", () => {
  const source = "*start\n[var gold=1]\n[set gold = gold + 1]\n{gold}\n[jump start]\n";
  const result = compile(source);
  assert.equal(result.valid, true);
  assert.deepEqual(result.runtimeIr!.operations.map(({kind, arguments: args}) => [kind, args]), [
    ["label", {target: "start"}],
    ["setVariable", {name: "gold", expression: JSON.stringify({kind: "binary", op: "add",
      left: {kind: "variable", name: "gold"}, right: {kind: "literal", value: 1}}), scope: "session", type: "integer"}],
    ["narration", {text: "{gold}"}],
    ["jump", {target: "start"}],
  ]);
});

test("L1/L2: NFKC names, invisible characters, look-alikes and variable names", () => {
  // ＨＰ and HP, ｶﾈ and カネ are one variable.
  const result = compile("[var ＨＰ=1]\n[var ｶﾈ=2]\n[set HP = カネ + 1]\n{HP} {ＨＰ} {カネ}\n");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.equal(result.runtimeIr!.operations[0]!.arguments.name, "HP");
  assert.equal(result.runtimeIr!.operations[1]!.arguments.text, "{HP} {HP} {カネ}");
  // A name with an invisible character is refused with where it is.
  const invisible = compile("[var a\u200db=1]\n").diagnostics[0]!;
  assert.equal(invisible.code, "PXSTORY1250");
  assert.match(invisible.hint ?? "", /U\+200D/u);
  // `hp-max` is no variable name (`hp-1` is subtraction).
  const dashed = compile("[var hp-max=10]\n").diagnostics[0]!;
  assert.equal(dashed.code, "PXSTORY1250");
  assert.match(dashed.hint ?? "", /write hp_max$/u);
  const subtract = compile("[var hp=10]\n[var n=0]\n[set n = hp-1]\n");
  assert.equal(subtract.valid, true, JSON.stringify(subtract.diagnostics));
  assert.equal(JSON.parse(subtract.runtimeIr!.operations[0]!.arguments.expression!).op, "subtract");
  // Look-alikes (Cyrillic а beside Latin a) are warned, naming both places.
  const span = (line: number) => ({path: "Story/x.pxstory", start: {line, column: 1, offset: 0}, end: {line, column: 2, offset: 1}});
  const merged = mergeStoryVariables(game, [
    {name: "xa", type: "integer", default: 0, scope: "session", span: span(1)},
    {name: "x\u0430", type: "integer", default: 0, scope: "session", span: span(2)}]);
  assert.deepEqual(merged.diagnostics.map(({code, severity}) => [code, severity]), [["PXSTORY1256", "warning"]]);
  assert.match(merged.diagnostics[0]!.message, /Story\/x\.pxstory:1.*Story\/x\.pxstory:2/u);
  assert.match(merged.diagnostics[0]!.hint ?? "", /Use one spelling/u);
  // A catalog name must already be NFKC: the Player matches names exactly.
  const wide = mergeStoryVariables({...game, variables: [{name: "ｶﾈ", type: "integer", default: 0, scope: "session"}]}, []);
  assert.equal(wide.diagnostics[0]?.code, "PXSTORY1250");
  assert.match(wide.diagnostics[0]?.hint ?? "", /Write it カネ/u);
  // The published catalog refuses a variable name with - or an invisible character.
  for (const name of ["hp-max", "a.b", "a\u200db"])
    assert.equal(validateDocument("game", {format: "PrismatiXGame", schemaRevision: 1,
      variables: [{name, type: "integer", default: 0, scope: "session"}], gallery: [], unlockables: []}).valid, false, name);
});
