// Author-defined commands (typed [macro]s): what an editor shows for them,
// where their lines come from at run time (the source map's macro frames),
// and turning Story lines into one (extractStoryCommand).
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";

import {collectStoryMacros, compileStory, decodeSourceMap, encodeSourceMap, extractStoryCommand, parseStory,
  storyCommandSchema, validateDocument} from "../src/index.js";
import type {RuntimeSourceMap} from "../src/index.js";

const fixture = (name: string): Buffer => readFileSync(new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url));

const documented = `; 角色登場：角色從左邊走進來，站好
; 登場時播放音效
; 誰：登場的角色
; 誰@en: Who enters
; 音效@ja: 効果音
; @en: Character enters
; @ja: キャラ登場
[macro 角色登場 誰:character 音效:se=door]
@%誰 我來了。
[招手 who=%誰]
[endmacro]

; 招手：角色揮揮手
[macro 招手 who:character]
[act %who nod]
[endmacro]

*start
[角色登場 白音]
[end]
`;

test("the comment lines above [macro] are the command's description and its fields' labels", () => {
  const document = parseStory(documented, "Story/main.pxstory");
  const schema = storyCommandSchema([], {macros: collectStoryMacros(document)});
  const enter = schema.find((command) => command.name === "角色登場")!;
  assert.equal(enter.description, "角色登場：角色從左邊走進來，站好\n登場時播放音效");
  assert.deepEqual(enter.labels, {en: "Character enters", ja: "キャラ登場", "zh-TW": "角色登場"});
  const [who, sound] = enter.parameters;
  assert.equal(who!.description, "登場的角色");
  assert.deepEqual(who!.labels, {en: "Who enters", "zh-TW": "登場的角色"});
  assert.equal(sound!.description, undefined);
  assert.deepEqual(sound!.labels, {ja: "効果音", "zh-TW": "音效"});
  assert.deepEqual(who!.kind, {type: "character"});
  assert.equal(who!.required, true);
  assert.equal(sound!.default, "door");
  // One comment line is the description, as before.
  assert.equal(schema.find((command) => command.name === "招手")!.description, "招手：角色揮揮手");
});

test("each operation of a command knows the command lines it runs in (source map macro frames)", () => {
  const compiled = compileStory(parseStory(documented, "Story/main.pxstory"),
    {documentId: "custom-commands", committedRevision: 1});
  assert.deepEqual(compiled.diagnostics.filter((item) => item.severity === "error"), []);
  const map = compiled.sourceMap!;
  const call = map.mappings.filter((mapping) => mapping.startLine === 19);
  assert.deepEqual(call.map((mapping) => mapping.macroFrames), [
    [{name: "角色登場", sourceUri: "Story/main.pxstory", line: 9}],
    [{name: "角色登場", sourceUri: "Story/main.pxstory", line: 10}, {name: "招手", sourceUri: "Story/main.pxstory", line: 15}],
  ]);
  assert.equal(map.mappings.find((mapping) => mapping.startLine === 20)!.macroFrames, undefined);
  assert.equal(validateDocument("sourceMap", map).valid, true);
  // Binary: a map with frames sets the frames flag and reads back the same;
  // one without stays the bytes it always was (flags 0).
  const bytes = encodeSourceMap(map);
  assert.equal(bytes[12], 1);
  assert.deepEqual(decodeSourceMap(bytes), map);
  const plain: RuntimeSourceMap = {...map, mappings: map.mappings.map(({macroFrames: _frames, ...rest}) => rest)};
  assert.equal(encodeSourceMap(plain)[12], 0);
});

test("the macro-frames fixtures are what the compiler writes, in both forms (the engine reads the same files)", () => {
  const json = JSON.parse(fixture("source-map-macro-frames.pxmap").toString("utf8")) as RuntimeSourceMap;
  const binary = fixture("source-map-macro-frames.binary.pxmap");
  const compiled = compileStory(parseStory(fixture("source-map-macro-frames.pxstory").toString("utf8"),
    "Story/main.pxstory"), {documentId: "contract.macro-frames", committedRevision: 1});
  assert.deepEqual(compiled.sourceMap, json);
  assert.deepEqual(Buffer.from(encodeSourceMap(json)), binary);
  assert.deepEqual(decodeSourceMap(binary), json);
});

test("a misspelt call of an author-defined command suggests it", () => {
  const compiled = compileStory(parseStory(documented.replace("[角色登場 白音]", "[角色登塲 白音]"), "Story/main.pxstory"),
    {documentId: "custom-commands", committedRevision: 1});
  const unknown = compiled.diagnostics.find((item) => item.code === "PXSTORY1199")!;
  assert.match(unknown.message, /角色登塲/u);
  assert.equal(unknown.hint, "Did you mean [角色登場]?");
});

const scene = `*start
@白音 你好
[show 白音 smile left]
[se door volume=80]
@白音 「走吧」 只剩 50%
[bg room transition=fade]
[end]
`;

test("lines become a command: what they name becomes typed parameters, and the call does what they did", () => {
  const {extraction, diagnostics} = extractStoryCommand(scene, {startLine: 2, endLine: 5, name: "登場",
    description: "白音走進來", parameterNames: {character: "誰"}, path: "Story/main.pxstory"});
  assert.deepEqual(diagnostics, []);
  assert.ok(extraction);
  assert.equal(extraction.call, "[登場 誰=白音]");
  assert.deepEqual(extraction.parameters, [
    {name: "誰", type: "character", value: "白音", required: true},
    {name: "where", type: "position", value: "left", required: false},
    {name: "sound", type: "se", value: "door", required: false},
  ]);
  assert.equal(extraction.definition, [
    "; 白音走進來",
    "[macro 登場 誰:character where:position=left sound:se=door]",
    "@%誰 你好",
    "[show %誰 smile %where]",
    "[se %sound volume=80]",
    "@%誰 「走吧」 只剩 50%%",
    "[endmacro]", ""].join("\n"));
  assert.ok(extraction.source.startsWith("*start\n[登場 誰=白音]\n[bg room transition=fade]\n[end]\n"));
  const operations = (source: string) => compileStory(parseStory(source, "Story/main.pxstory"),
    {documentId: "d", committedRevision: 1}).runtimeIr!.operations.map((operation) =>
    [operation.kind, operation.arguments]);
  assert.deepEqual(operations(extraction.source), operations(scene));
  // An editor shows it as a block with pickers at once.
  const block = storyCommandSchema([], {macros: collectStoryMacros(parseStory(extraction.source))})
    .find((command) => command.name === "登場")!;
  assert.deepEqual(block.parameters.map((parameter) => parameter.kind.type), ["character", "position", "asset"]);
});

test("lines that cannot be a command are refused with what to do", () => {
  const refused = (startLine: number, endLine: number, name = "x", source = scene) =>
    extractStoryCommand(source, {startLine, endLine, name}).diagnostics[0]!;
  assert.match(refused(1, 2).hint!, /Leave labels/u);
  assert.equal(refused(2, 3, "show").code, "PXSTORY1191");
  assert.match(refused(2, 3, "a.b").hint!, /without \./u);
  assert.equal(refused(3, 99).code, "PXSTORY1442");
  const block = "*start\n[if gold > 1]\n@白音 有錢\n[endif]\n[end]\n";
  assert.match(refused(3, 4, "x", `[var gold=0]\n${block}`).hint!, /whole block/u);
  // Only what the author asks for is lifted.
  const characters = extractStoryCommand(scene, {startLine: 3, endLine: 4, name: "y", lift: ["character"]});
  assert.equal(characters.extraction!.definition.split("\n")[0], "[macro y who:character]");
});

test("lines that call the author's own commands and [call] lift their values too, one character per character", () => {
  const source = `[macro 招手 who:character]
@%who （揮手）
[endmacro]

*start
@小春 早安。
[show koharu]
[招手 小春]
[call 打招呼 who=koharu]
[end]

*打招呼 who="nobody"
@{who} 嗨。
[return]
`;
  const koharu = {format: "PrismatiXCharacter", schemaRevision: 1, id: "koharu", displayName: "小春",
    aliases: ["koharu"], expressions: []} as const;
  const {extraction, diagnostics} = extractStoryCommand(source, {startLine: 6, endLine: 9, name: "見面",
    characters: [koharu], path: "Story/main.pxstory"});
  assert.deepEqual(diagnostics, []);
  assert.ok(extraction);
  assert.deepEqual(extraction.parameters, [{name: "who", type: "character", value: "koharu", required: true}]);
  assert.equal(extraction.call, "[見面 who=koharu]");
  assert.equal(extraction.definition, ["[macro 見面 who:character]", "@%who 早安。", "[show %who]", "[招手 %who]",
    "[call 打招呼 who=%who]", "[endmacro]", ""].join("\n"));
  // Without the project's characters, a spelling is a character of its own.
  const apart = extractStoryCommand(source, {startLine: 6, endLine: 9, name: "見面"}).extraction!;
  assert.deepEqual(apart.parameters.map((parameter) => [parameter.name, parameter.value]),
    [["who", "小春"], ["who2", "koharu"]]);
  assert.equal(apart.definition.split("\n")[4], "[call 打招呼 who=%who2]");
});
