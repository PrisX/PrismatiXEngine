import assert from "node:assert/strict";
import test from "node:test";

import {collectStoryMacros, compileStory, createStoryAssetIndex, createStoryMacroLibrary, parseStory,
  storyCommandSchema} from "../src/index.js";
import type {AuthoringDiagnostic, CharacterDocument} from "../src/index.js";

const shirone: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1, id: "11111111-1111-4111-8111-111111111111",
  displayName: "白音", aliases: ["shirone"], defaultExpressionId: "22222222-2222-4222-8222-222222222222",
  expressions: [{id: "22222222-2222-4222-8222-222222222222", name: "Smile", aliases: ["smile"],
    assetId: "33333333-3333-4333-8333-333333333333"}],
};

const macros = [
  "; 角色登場：角色走進來，站好，播放音效",
  "[macro 角色登場 誰:character 表情:text=smile 位置:position=center 音效:se=door 音量:number=80]",
  "[show %誰 %表情 offstage-left transition=none]",
  "[move %誰 %位置 duration=800ms]",
  "[se %音效 volume=%音量]",
  "[endmacro]",
  "",
  "; 章節標題：黑底白字的標題卡",
  "[macro 章節標題 標題:text 停留:text=2s 淡入:flag=true 樣式:fade|dissolve=fade]",
  "[transition %樣式 1s]",
  "[chapter %標題]",
  "[wait %停留]",
  "[endmacro]",
].join("\n");

const storyAssets = createStoryAssetIndex({se: ["Assets/se"]},
  ["Assets/se/door.ogg", "Assets/se/bell.ogg"]);

function compile(source: string) {
  const library = createStoryMacroLibrary([{path: "Story/_macros.pxstory", source: macros}]);
  assert.deepEqual(library.diagnostics, []);
  return compileStory(parseStory(`${source}\n`, "Story/day1.pxstory"), {documentId: "day1",
    characters: [shirone], storyMacros: library.library, storyAssets});
}
function problem(source: string, code: string): AuthoringDiagnostic {
  const found = compile(source).diagnostics.find((item) => item.code === code);
  assert.ok(found, `${code} expected for ${source}: ${JSON.stringify(compile(source).diagnostics)}`);
  return found;
}

test("typed author-defined commands expand when the call fits", () => {
  const result = compile("[角色登場 shirone 位置=left 音效=bell]\n[章節標題 第一章 停留=3s]");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.runtimeIr!.operations.map(({kind}) => kind),
    ["showCharacter", "timeline", "soundEffect", "transition", "scene", "wait"]);
  assert.equal(result.runtimeIr!.operations[1]!.arguments.position, "1");
  // A rule parameter takes the Player's own rule images by name.
  const rules = createStoryMacroLibrary([{path: "Story/_macros.pxstory",
    source: "[macro 換場 圖:rule=iris]\n[transition wipe 1s rule=%圖]\n[endmacro]\n"}]);
  const wiped = compileStory(parseStory("[換場]\n[換場 blinds]\n", "Story/day1.pxstory"),
    {documentId: "day1", storyMacros: rules.library, storyAssets: createStoryAssetIndex({rule: ["Assets/rule"]}, [])});
  assert.equal(wiped.valid, true, JSON.stringify(wiped.diagnostics));
  assert.deepEqual(wiped.runtimeIr!.operations.map(({arguments: args}) => args.pattern), ["iris", "blinds"]);
});

test("a wrong call is an error whose hint is the call as it should be", () => {
  assert.equal(problem("[角色登場 nobody]", "PXSTORY1198").hint, "Write the call as [角色登場 誰=shirone]");
  assert.equal(problem("[角色登場 shirone 位置=centre]", "PXSTORY1198").hint,
    "Write the call as [角色登場 誰=shirone 位置=center]");
  assert.equal(problem("[角色登場 shirone 音效=dor]", "PXSTORY1198").hint,
    "Write the call as [角色登場 誰=shirone 音效=door]");
  assert.equal(problem("[角色登場 shirone 音量=loud]", "PXSTORY1198").hint,
    "Write the call as [角色登場 誰=shirone 音量=80]");
  assert.equal(problem("[章節標題 序章 淡入=yes]", "PXSTORY1198").hint,
    "Write the call as [章節標題 標題=序章 淡入=true]");
  assert.equal(problem("[章節標題 序章 樣式=wipe]", "PXSTORY1198").hint,
    "Write the call as [章節標題 標題=序章 樣式=fade]");
  assert.match(problem("[章節標題 序章 樣式=wipe]", "PXSTORY1198").message, /one of fade, dissolve/u);
  // Missing, unknown and extra values.
  assert.equal(problem("[章節標題]", "PXSTORY1195").hint, "Write the call as [章節標題 標題=…]");
  assert.equal(problem("[章節標題 序章 停=3s]", "PXSTORY1195").hint, "Write the call as [章節標題 標題=序章 停留=3s]");
  assert.match(problem("[章節標題 序章 3 true fade extra]", "PXSTORY1195").message, /one too many/u);
});

test("declarations, recursion and names that clash are errors with hints", () => {
  const declared = (source: string) => createStoryMacroLibrary([{path: "Story/m.pxstory", source}]).diagnostics;
  const unknownType = declared("[macro greet who:charcter]\nhi\n[endmacro]\n")[0]!;
  assert.equal(unknownType.code, "PXSTORY1192");
  assert.match(unknownType.hint ?? "", /Did you mean who:character\? Types are text, number, flag/u);
  const wrongDefault = declared("[macro greet times:number=many]\nhi\n[endmacro]\n")[0]!;
  assert.equal(wrongDefault.hint, "[macro greet times:number=1]");
  const clash = declared("[macro bgm track]\nhi\n[endmacro]\n")[0]!;
  assert.equal(clash.code, "PXSTORY1191");
  assert.ok((clash.hint ?? "").length > 0);
  const loop = compileStory(parseStory("[macro first]\n[second]\n[endmacro]\n[macro second]\n[first]\n[endmacro]\n[first]\n"),
    {documentId: "loop"}).diagnostics.find((item) => item.code === "PXSTORY1194")!;
  assert.match(loop.hint ?? "", /cannot call itself/u);
});

test("storyCommandSchema shows author-defined commands as first-class blocks", () => {
  const library = createStoryMacroLibrary([{path: "Story/_macros.pxstory", source: macros}]).library;
  const local = parseStory("; 招手：角色揮揮手\n[macro 招手 誰:character]\n[act %誰 nod]\n[endmacro]\n",
    "Story/day1.pxstory");
  const defined = collectStoryMacros(local, {storyMacros: library});
  assert.deepEqual(defined.map(({name}) => name), ["招手", "角色登場", "章節標題"]);
  const schema = storyCommandSchema([], {macros: defined});
  const enter = schema.find((item) => item.name === "角色登場")!;
  assert.equal(enter.description, "角色登場：角色走進來，站好，播放音效");
  assert.deepEqual(enter.macro, {source: "Story/_macros.pxstory", line: 2});
  assert.deepEqual(enter.parameters, [
    {name: "誰", kind: {type: "character"}, positional: 0, required: true},
    {name: "表情", kind: {type: "text"}, positional: 1, default: "smile"},
    {name: "位置", kind: {type: "position", values: ["far-left", "left", "center-left", "center",
      "center-right", "right", "far-right", "offstage-left", "offstage-right"]}, positional: 2, default: "center"},
    {name: "音效", kind: {type: "asset", category: "se"}, positional: 3, default: "door"},
    {name: "音量", kind: {type: "number"}, positional: 4, default: "80"},
  ]);
  const title = schema.find((item) => item.name === "章節標題")!;
  assert.deepEqual(title.parameters.map(({kind}) => kind), [{type: "text"}, {type: "text"}, {type: "boolean"},
    {type: "enum", values: ["fade", "dissolve"]}]);
  assert.equal(schema.find((item) => item.name === "招手")!.description, "招手：角色揮揮手");
  // Plain JSON, like the rest of the schema.
  assert.deepEqual(JSON.parse(JSON.stringify(enter)), enter);
});
