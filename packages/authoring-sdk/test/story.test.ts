import assert from "node:assert/strict";
import {readFileSync, writeFileSync} from "node:fs";
import test from "node:test";

import {applyStoryIdentityMap, canonicalJson, compileStory, externalizeStoryIds, formatStory, parseStory,storyCommandCompletions,
  synchronizeStoryIdentityMap, validateDocument} from "../src/index.js";
import type {CharacterDocument, ExtensionManifest, GameDocument} from "../src/index.js";

const character: CharacterDocument = {
  format: "PrismatiXCharacter",
  schemaRevision: 1,
  id: "11111111-1111-4111-8111-111111111111",
  displayName: "雪",
  displayNames: {"ja-JP": "ゆき"},
  aliases: ["yuki"],
  defaultExpressionId: "22222222-2222-4222-8222-222222222222",
  expressions: [{id:"22222222-2222-4222-8222-222222222222",name:"Smile",aliases:["smile"],assetId:"33333333-3333-4333-8333-333333333333"}],
};

test("Story dialogue uses the authored locale name without changing actor identity", () => {
  const document = parseStory("@yuki\nおはよう。\n", "Story/ja-JP/intro.pxstory");
  const localized = compileStory(document, {documentId: "intro", locale: "ja-JP",
    characters: [character]});
  const fallback = compileStory(document, {documentId: "intro", locale: "zh-TW",
    characters: [character]});
  assert.equal(localized.valid, true, JSON.stringify(localized.diagnostics));
  assert.equal(localized.runtimeIr?.operations[0]?.arguments.speaker, "ゆき");
  assert.equal(fallback.runtimeIr?.operations[0]?.arguments.speaker, "雪");
  assert.equal(localized.runtimeIr?.operations[0]?.arguments.character, character.id);
  assert.equal(localized.runtimeIr?.operations[0]?.operationId,
    fallback.runtimeIr?.operations[0]?.operationId);
});

test("quoted Story speaker keeps visible name separate without inventing a character", () => {
  const document = parseStory('@"村雨"\n早安，主人。\n',
    "Story/zh-TW/intro.pxstory");
  const result = compileStory(document, {documentId: "intro", characters: [character]});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.equal(result.runtimeIr?.operations[0]?.kind, "dialogue");
  assert.equal(result.runtimeIr?.operations[0]?.arguments.speaker, "村雨");
  assert.equal(result.runtimeIr?.operations[0]?.arguments.character, "");
  assert.equal(result.runtimeIr?.operations[0]?.arguments.text, "早安，主人。");
  const malformed = parseStory('@"村雨\n早安。\n');
  assert.ok(malformed.diagnostics.some((item) => item.code === "PXSTORY1015"));
});

test("say and narrate preserve source line breaks inside one dialogue operation", () => {
  const document = parseStory(
    '[say speaker="稟" text="一行目\\n二行目"]\n[narrate text="空\\n白"]\n');
  const result = compileStory(document, {documentId: "multiline"});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.runtimeIr?.operations.map(({kind, arguments: args}) =>
    [kind, args.text, args.speaker ?? ""]), [
    ["dialogue", "一行目\n二行目", "稟"],
    ["narration", "空\n白", ""],
  ]);
  const invalid = compileStory(parseStory('[say speaker="" text="hello"]\n'),
    {documentId: "invalid-multiline"});
  assert.equal(invalid.valid, false);
  assert.ok(invalid.diagnostics.some(({code}) => code === "PXSTORY1149"));
});

test("add authors a checked integer increment with catalog scope", () => {
  const game: GameDocument = {format:"PrismatiXGame", schemaRevision:1,
    variables:[{name:"score", type:"integer", default:0, scope:"session"},
      {name:"name", type:"string", default:"", scope:"profile"}]};
  const result = compileStory(parseStory("[add name=score amount=2]\n"),
    {documentId:"increment", game});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.runtimeIr?.operations[0]?.arguments,
    {name:"score", add:"2", scope:"session"});
  for (const line of ["[add name=score amount=1.5]", "[add name=name amount=1]",
    "[add name=missing amount=1]"]) {
    const invalid = compileStory(parseStory(line), {documentId:"bad-increment", game});
    assert.equal(invalid.valid, false, line);
  }
});

test("hud visibility is an explicit Story operation", () => {
  const result = compileStory(parseStory("[hud visible=false]\n[hud visible=true]\n"),
    {documentId:"hud-visibility"});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.runtimeIr?.operations.map(({kind, arguments: args}) => [kind, args]), [
    ["hudVisibility", {visible:"false"}],
    ["hudVisibility", {visible:"true"}],
  ]);
  const invalid = compileStory(parseStory("[hud visible=maybe]\n"),
    {documentId:"invalid-hud-visibility"});
  assert.equal(invalid.valid, false);
  assert.ok(invalid.diagnostics.some(({code}) => code === "PXSTORY1152"));
});

test("hide all clears actors with one readable operation and optional instant transition", () => {
  const result = compileStory(parseStory(
    "[hide all]\n[hide all transition=none]\n[hide yuki transition=none]\n[hide yuki 800ms]\n" +
    "[hide yuki transition=fade duration=1s]\n",
    "Story/clear.pxstory"), {documentId: "clear", characters: [character]});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.runtimeIr?.operations.map(({kind, arguments: args}) => [kind, args]), [
    ["hideCharacters", {}],
    ["hideCharacters", {transition:"none"}],
    ["hideCharacter", {character:character.id, transition:"none"}],
    ["hideCharacter", {character:character.id, duration:"800ms"}],
    ["hideCharacter", {character:character.id, transition:"fade", duration:"1s"}],
  ]);
  const invalid = compileStory(parseStory("[hide all transition=maybe]\n[hide all transition=auto]\n"),
    {documentId: "invalid-clear"});
  assert.equal(invalid.valid, false);
  assert.deepEqual(invalid.diagnostics.map((item) => item.code), ["PXSTORY1285", "PXSTORY1145"]);
  const namedAll = compileStory(parseStory("[hide character=all]\n"),
    {documentId: "named-all", characters: [{...character, aliases:["all"]}]});
  assert.equal(namedAll.valid, true, JSON.stringify(namedAll.diagnostics));
  assert.deepEqual(namedAll.runtimeIr?.operations.map(({kind, arguments: args}) => [kind, args]), [
    ["hideCharacter", {character:character.id}],
  ]);
});
const game: GameDocument = {
  format: "PrismatiXGame",
  schemaRevision: 1,
  variables: [{name:"affection",type:"integer",default:0,scope:"profile"}],
};
const extension: ExtensionManifest = {
  format: "PrismatiXExtension",
  schemaRevision: 1,
  language: "javascript",
  id: "weather",
  version: "1.0.0",
  requiredEngineVersion: "^0.1.0",
  entry: "weather.js",
  capabilities: ["runtime"],
  commands: [
    {id:"weather",parameters:[{name:"type",type:"string",required:true,enum:["rain","snow"]},{name:"strength",type:"number",required:true,range:{minimum:0,maximum:1}}]},
    {id:"stage.compose",parameters:[
      {name:"offset",type:"vec2",required:true},
      {name:"bounds",type:"rect",required:true},
      {name:"tint",type:"color",required:true},
      {name:"tags",type:"array",required:true},
      {name:"metadata",type:"object",required:true},
      {name:"asset",type:"resource",required:true},
    ]},
  ],
  actions: [],
};

const source = `; Chapter 1

*start
[bg classroom]
[show yuki smile center x=-12 y=8 scale=0.67]

@yuki
早安。
今天也請多指教。

[set affection=10]
[weather type=rain strength=0.8]
[choice text="早安。" goto=normal]
[choice text="妳今天來得真早。" goto=tease]
[choice.wait]

*normal
@yuki
嗯！
[jump target=continue]

*tease
@yuki
偶爾啦……

*continue
`;

test("line-oriented parser retains source spans without indentation semantics", () => {
  const plain = parseStory(source, "Story/zh-TW/ch01.pxstory");
  const indented = parseStory(source.split("\n").map((line) => line.length === 0 ? line : `    ${line}`).join("\n"), "Story/zh-TW/ch01.pxstory");
  assert.equal(plain.diagnostics.length, 0);
  assert.deepEqual(plain.nodes.map((node) => [node.kind, node.name, node.text]), indented.nodes.map((node) => [node.kind, node.name, node.text]));
  const firstDialogue = plain.nodes.find((node) => node.kind === "dialogue");
  assert.equal(firstDialogue?.span.start.line, 8);
  assert.equal(firstDialogue?.span.start.column, 1);
});

test("Story rejects duplicate named arguments and locates values after bracket padding", () => {
  const source = "  [  hide character=雪 character=other ]\n";
  const parsed = parseStory(source, "Story/duplicate.pxstory");
  const argument = parsed.nodes[0]?.arguments?.[0];
  assert.equal(argument?.span.start.column, source.indexOf("雪") + 1);
  assert.equal(argument?.span.start.offset, Buffer.byteLength(source.slice(0, source.indexOf("雪")), "utf8"));
  const duplicate = parsed.diagnostics.find((item) => item.code === "PXSTORY1016");
  assert.equal(duplicate?.span?.start.column, source.indexOf("other") + 1);
  assert.equal(duplicate?.span?.start.offset,
    Buffer.byteLength(source.slice(0, source.indexOf("other")), "utf8"));
  assert.equal(compileStory(parsed, {documentId: "duplicate"}).valid, false);
  assert.equal(parseStory("[if affection == 2]\n").diagnostics.length, 0);
});

test("invalid Story resource points to its authored argument value", () => {
  const source = "  [  bg asset=../outside.png ]\n";
  const compiled = compileStory(parseStory(source, "Story/unsafe.pxstory"),
    {documentId: "unsafe"});
  const issue = compiled.diagnostics.find((item) => item.code === "PXSTORY1111");
  assert.equal(compiled.valid, false);
  assert.equal(issue?.span?.start.column, source.indexOf("../outside.png") + 1);
  assert.equal(issue?.span?.end.column,
    source.indexOf("../outside.png") + 1 + "../outside.png".length);
});

test("Story rejects misspelled built-in parameters before packaging", () => {
  const source = "[show yuki transision=auto]\n";
  const compiled = compileStory(parseStory(source, "Story/typo.pxstory"),
    {documentId: "typo", characters: [character]});
  const issue = compiled.diagnostics.find((item) => item.code === "PXSTORY1017");
  assert.equal(compiled.valid, false);
  assert.equal(issue?.span?.start.column, source.indexOf("auto") + 1);
  assert.match(issue?.message ?? "", /transision/u);
  const variable = compileStory(parseStory("[set affection=10]\n"),
    {documentId: "variable", game});
  assert.equal(variable.valid, true, JSON.stringify(variable.diagnostics));
  assert.deepEqual(storyCommandCompletions().find((item) => item.id === "chapter")?.parameters,
    [{name: "title", required: true}]);
  assert.ok(storyCommandCompletions().find((item) => item.id === "choice")?.parameters
    .some((item) => item.name === "scene"));
  assert.ok(storyCommandCompletions().find((item) => item.id === "bgm")?.parameters
    .some((item) => item.name === "loop-start"));
  assert.deepEqual(storyCommandCompletions().find((item) => item.id === "voice")?.parameters,
    [{name: "asset", required: true}, {name: "volume", required: false}]);
  for (const name of ["constructor", "toString", "__proto__"]) {
    const unknown = compileStory(parseStory(`[${name} value=1]\n`),
      {documentId: `unknown-${name}`});
    assert.equal(unknown.valid, false);
    assert.ok(unknown.diagnostics.some((item) => item.code === "PXSTORY1199"));
  }
});

test("blank lines end speaker scope so the next text paragraph is narration", () => {
  const parsed = parseStory(`@yuki\n第一句。\n第二句。\n\n這是旁白。\n@yuki\n又是對話。\n`, "Story/paragraphs.pxstory");
  assert.equal(parsed.diagnostics.length, 0);
  assert.deepEqual(
    parsed.nodes.filter((node) => node.kind === "dialogue" || node.kind === "narration").map((node) => [node.kind, node.name, node.text]),
    [
      ["dialogue", "yuki", "第一句。"],
      ["dialogue", "yuki", "第二句。"],
      ["narration", undefined, "這是旁白。"],
      ["dialogue", "yuki", "又是對話。"],
    ],
  );
});

/**
 * A Story with its save identities in a sidecar, as a project build reads it:
 * the sidecar is written for `source` (its [id] lines move into it), and
 * `edit` changes the Story afterwards.
 */
function withSidecar(source: string, path: string, edit = (text: string) => text) {
  const moved = externalizeStoryIds(source, {path});
  assert.equal(moved.valid, true, JSON.stringify(moved.diagnostics));
  return applyStoryIdentityMap(parseStory(edit(moved.source!), path), moved.map!);
}

test("chapter authors a durable in-story presentation title", () => {
  const source = "[chapter title=\"CHAPTER 1-1\"]\nDialogue.\n";
  const compiled = compileStory(withSidecar(source, "chapter.pxstory"), {documentId: "chapter-fixture"});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const chapter = compiled.runtimeIr!.operations.find((operation) => operation.kind === "scene");
  assert.equal(chapter?.arguments.title, "CHAPTER 1-1");
  const shifted = compileStory(withSidecar(source, "chapter.pxstory",
    (text) => text.replace("[chapter", "; inserted note\n[chapter")), {documentId: "chapter-fixture"});
  assert.equal(chapter?.operationId,
    shifted.runtimeIr!.operations.find((operation) => operation.kind === "scene")?.operationId);
  const missing = compileStory(parseStory("[chapter]\n", "missing.pxstory"),
    {documentId: "chapter-fixture"});
  assert.equal(missing.valid, false);
  assert.ok(missing.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1144"));
});

test("single-document Story compilation points cross-scene authors to the project API", () => {
  for (const command of ["jump", "call", "choice"] as const) {
    const syntax = command === "choice"
      ? '[choice text="Continue" scene=next goto=start]'
      : `[${command} scene=next target=start]`;
    const compiled = compileStory(parseStory(`*start\n${syntax}\n`, "Story/one.pxstory"),
      {documentId: "one"});
    assert.equal(compiled.valid, false);
    assert.ok(compiled.diagnostics.some((item) => item.code === "PXSTORY1215" &&
      item.message.includes("compileStoryProject")), JSON.stringify(compiled.diagnostics));
  }
});

test("Story compiler emits only executable semantic operations and source maps", () => {
  const parsed = parseStory(source, "Story/zh-TW/ch01.pxstory");
  const compiled = compileStory(parsed, {
    documentId: "chapter01.scene01",
    committedRevision: 7,
    characters: [character],
    game,
    extensions: [extension],
    resources: {classroom:"Assets/Images/classroom.png"},
  });
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.ok(compiled.runtimeIr);
  assert.ok(compiled.sourceMap);
  assert.equal(validateDocument("runtimeIr", compiled.runtimeIr).valid, true);
  assert.equal(validateDocument("sourceMap", compiled.sourceMap).valid, true);
  assert.equal(compiled.runtimeIr!.operations.some((operation) => ["sequence", "group", "document", "choice-wrapper"].includes(operation.kind)), false);
  assert.equal(compiled.runtimeIr!.operations.some((operation) => operation.kind === "customNode" && operation.arguments.type === "weather"), true);
  assert.deepEqual(
    compiled.runtimeIr!.operations.find((operation) => operation.kind === "setVariable")?.arguments,
    {name:"affection",value:"10",scope:"profile",type:"integer"},
  );
  const shown = compiled.runtimeIr!.operations.find((operation) => operation.kind === "showCharacter");
  assert.equal(shown?.arguments.character, character.id);
  assert.equal(shown?.arguments.expression, character.expressions[0]!.id);
  assert.equal(shown?.arguments.sprite, `asset:${character.expressions[0]!.assetId}`);
  assert.equal(shown?.arguments.position, "2");
  assert.equal(shown?.arguments.x, "-12");
  assert.equal(shown?.arguments.y, "8");
  assert.equal(shown?.arguments.scale, "0.67");
  assert.equal(compiled.sourceMap!.mappings.length, compiled.runtimeIr!.operations.length);
});

test("durable audio Story commands lower to typed Runtime IR operations", () => {
  const compiled = compileStory(
    parseStory([
      "[bgm Assets/Audio/theme-intro.ogg then Assets/Audio/theme.ogg fade=250ms loop-start=12.5s]",
      "[ambience Assets/Audio/rain.ogg loop=false fade=100ms]",
      "[ambience.stop duration=80ms]",
      "[bgm.queue Assets/Audio/theme-intro.ogg then Assets/Audio/theme.ogg loop-end=529200]",
      "[bgm.next fade=1s]", "[bgm.queue.clear]", "[bgm.pause]", "[bgm.resume]",
      "[bgm.stop duration=120ms]",
    ].join("\n"), "Story/audio.pxstory"),
    {documentId: "audio"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["bgm", {asset:"Assets/Audio/theme-intro.ogg",queue:"[\"Assets/Audio/theme.ogg\"]",fade:"250ms",loopStart:"12.5s"}],
    ["ambience", {asset:"Assets/Audio/rain.ogg",fade:"100ms",loop:"false"}],
    ["stopAmbience", {fade:"80ms"}],
    ["musicControl", {op:"queue",queue:"[\"Assets/Audio/theme-intro.ogg\",\"Assets/Audio/theme.ogg\"]",loopEnd:"529200"}],
    ["musicControl", {op:"next",fade:"1s"}],
    ["musicControl", {op:"clear"}],
    ["musicControl", {op:"pause"}],
    ["musicControl", {op:"resume"}],
    ["stopBgm", {fade:"120ms"}],
  ]);
  assert.deepEqual(compiled.resourceDependencies, [
    "Assets/Audio/rain.ogg", "Assets/Audio/theme-intro.ogg", "Assets/Audio/theme.ogg",
  ]);
});

test("Story audio commands carry a per-cue volume", () => {
  const compiled = compileStory(
    parseStory([
      "[se Assets/Audio/click.ogg volume=35]",
      "[bgm Assets/Audio/theme.ogg volume=62.5]",
      "[ambience Assets/Audio/rain.ogg loop=true fade=500ms volume=40]",
    ].join("\n"), "Story/volume.pxstory"),
    {documentId: "volume"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments.volume]), [
    ["soundEffect", "35"], ["bgm", "62.5"], ["ambience", "40"],
  ]);
  for (const volume of ["loud", "-5", "101", "50%"]) {
    const invalid = compileStory(
      parseStory(`[se Assets/Audio/click.ogg volume=${volume}]`, "Story/volume-invalid.pxstory"),
      {documentId: "volume-invalid"});
    assert.equal(invalid.valid, false, volume);
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1140"), volume);
  }
});

test("Story audio options reject unsupported or invalid playback requests", () => {
  const invalid = [
    ["[bgm Assets/Audio/intro.ogg then ../escape.ogg]", "PXSTORY1111"],
    ["[bgm Assets/Audio/intro.ogg then]", "PXSTORY1148"],
    ["[bgm Assets/Audio/intro.ogg Assets/Audio/theme.ogg]", "PXSTORY1148"],
    ["[bgm Assets/Audio/theme.ogg loop=false loop-start=2s]", "PXSTORY1143"],
    ["[bgm Assets/Audio/theme.ogg loop-start=soon]", "PXSTORY1143"],
    ["[bgm Assets/Audio/theme.ogg loop-start=4s loop-end=2s]", "PXSTORY1143"],
    ["[bgm.queue]", "PXSTORY1148"],
    ["[bgm.next fade=soon]", "PXSTORY1146"],
    ["[se Assets/Audio/click.ogg loop-start=2s]", "PXSTORY1017"],
    ["[ambience Assets/Audio/rain.ogg loop=maybe]", "PXSTORY1147"],
    ["[voice Assets/Audio/line.ogg fade=250ms]", "PXSTORY1146"],
    ["[se Assets/Audio/click.ogg loop=true]", "PXSTORY1147"],
    ["[bgm.stop duration=999999999999999999ms]", "PXSTORY1146"],
    ["[ambience.stop duration=soon]", "PXSTORY1146"],
  ] as const;
  for (const [source, code] of invalid) {
    const compiled = compileStory(parseStory(source, "Story/audio-invalid.pxstory"),
      {documentId: "audio-invalid"});
    assert.equal(compiled.valid, false, source);
    assert.ok(compiled.diagnostics.some((diagnostic) => diagnostic.code === code),
      `${source}: ${JSON.stringify(compiled.diagnostics)}`);
  }
});

test("Story audio names a file format the Player cannot decode at build time", () => {
  for (const source of ["[bgm Assets/Audio/theme.m4a]", "[se Assets/Audio/click.wma]",
    "[voice Assets/Audio/line.aac]", "[bgm Assets/Audio/intro.mid then Assets/Audio/theme.ogg]"]) {
    const compiled = compileStory(parseStory(source, "Story/audio-format.pxstory"),
      {documentId: "audio-format"});
    assert.equal(compiled.valid, false, source);
    const diagnostic = compiled.diagnostics.find((entry) => entry.code === "PXSTORY1178");
    assert.match(diagnostic?.message ?? "", /cannot play .*\.(m4a|wma|aac|mid)/u, source);
  }
  // FLAC, MP3, Opus and WAV play, whatever the file is called.
  const playable = compileStory(parseStory([
    "[bgm \"Assets/Music/2-01. この櫻ノ詩の下.FLAC\"]",
    "[se Assets/Audio/click.mp3]", "[voice Assets/Audio/line.opus]", "[ambience Assets/Audio/rain.wav]",
  ].join("\n"), "Story/audio-format.pxstory"), {documentId: "audio-format"});
  assert.equal(playable.valid, true, JSON.stringify(playable.diagnostics));
});

test("unlock lowers to a typed Runtime IR operation", () => {
  const compiled = compileStory(
    parseStory("[unlock kind=cg id=ev101a]\n", "Story/unlock.pxstory"),
    {documentId: "unlock"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["unlock", {kind:"cg", id:"ev101a"}],
  ]);
});

test("video lowers to a typed Runtime IR operation and resource dependency", () => {
  const compiled = compileStory(
    parseStory("[video asset=Assets/Video/op.mp4 skippable=true]\n", "Story/video.pxstory"),
    {documentId: "video"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["video", {asset:"Assets/Video/op.mp4", skippable:"true"}],
  ]);
  assert.deepEqual(compiled.resourceDependencies, ["Assets/Video/op.mp4"]);
});

test("timeline authors waiting and playback speed without a script workaround", () => {
  const compiled = compileStory(
    parseStory("[timeline Content/Motion/intro.pxanim await=true speed=1.25]\n", "Story/intro.pxstory"),
    {documentId: "intro"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["timeline", {timeline:"Content/Motion/intro.pxanim", await:"true", speed:"1.25"}],
  ]);
  assert.deepEqual(compiled.resourceDependencies, ["Content/Motion/intro.pxanim"]);
  for (const [options, code] of [
    ["await=maybe", "PXSTORY1147"], ["speed=0", "PXSTORY1148"],
    ["speed=1e100", "PXSTORY1148"], ["speed=1e-100", "PXSTORY1148"],
  ] as const) {
    const invalid = compileStory(
      parseStory(`[timeline Content/Motion/intro.pxanim ${options}]\n`, "Story/invalid-timeline.pxstory"),
      {documentId: "invalid-timeline"},
    );
    assert.equal(invalid.valid, false);
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === code));
  }
});

test("Stage motion plays, stops, and records its resource dependency", () => {
  const compiled = compileStory(
    parseStory("[motion Content/Motion/intro.pxmotion await=true speed=1.5]\n[motion.stop]\n", "Story/motion.pxstory"),
    {documentId: "stage-motion"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["timeline", {mode:"stage-motion", timeline:"Content/Motion/intro.pxmotion", await:"true", speed:"1.5"}],
    ["timeline", {mode:"stage-motion-stop"}],
  ]);
  assert.deepEqual(compiled.resourceDependencies, ["Content/Motion/intro.pxmotion"]);
  for (const [argument, code] of [
    ["Content/Motion/intro.pxanim", "PXSTORY1221"],
    ["Content/Motion/intro.pxmotion await=maybe", "PXSTORY1222"],
    ["Content/Motion/intro.pxmotion speed=17", "PXSTORY1223"],
  ] as const) {
    const invalid = compileStory(
      parseStory(`[motion ${argument}]\n`, "Story/invalid-motion.pxstory"),
      {documentId: "invalid-motion"},
    );
    assert.equal(invalid.valid, false);
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === code));
  }
});

test("background transition rules lower with timing and both resources", () => {
  const compiled = compileStory(
    parseStory("[bg asset=Assets/Backgrounds/shrine.png transition=wipe rule=Content/Images/Rules/rule_7.png duration=1500ms softness=0.25]\n", "Story/background-rule.pxstory"),
    {documentId: "background-rule"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["background", {
      asset:"Assets/Backgrounds/shrine.png",
      transition:"wipe",
      duration:"1500ms",
      rule:"Content/Images/Rules/rule_7.png",
      softness:"0.25",
    }],
  ]);
  assert.deepEqual(compiled.resourceDependencies, [
    "Assets/Backgrounds/shrine.png", "Content/Images/Rules/rule_7.png",
  ]);
});

test("shake lowers to an explicit Runtime IR operation", () => {
  const compiled = compileStory(
    parseStory("[shake duration=250ms amplitude=15]\n", "Story/shake.pxstory"),
    {documentId: "shake"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["shake", {duration:"250ms", amplitude:"15"}],
  ]);
});

test("Story catalog assignments lower declared scope and scalar type explicitly", () => {
  const catalog: GameDocument = {
    format: "PrismatiXGame",
    schemaRevision: 1,
    variables: [
      {name:"route",type:"string",default:"common",scope:"session"},
      {name:"endingUnlocked",type:"boolean",default:false,scope:"profile"},
      {name:"affection",type:"number",default:0,scope:"profile"},
    ],
  };
  const compiled = compileStory(
    parseStory('[set route="rin"]\n[set endingUnlocked=true]\n[set affection=5]\n', "Story/catalog-variables.pxstory"),
    {documentId:"catalog-variables",game:catalog},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => operation.arguments), [
    {name:"route",value:"rin",scope:"session",type:"string"},
    {name:"endingUnlocked",value:"true",scope:"profile",type:"boolean"},
    {name:"affection",value:"5",scope:"profile",type:"number"},
  ]);
});

test("if expressions preserve comparison operators and quoted equals through Story parsing", () => {
  const catalog: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, variables: [
    {name: "affection", type: "integer", default: 0, scope: "session"},
    {name: "route", type: "string", default: "a=b", scope: "session"},
  ]};
  const cases = [
    ["affection >= 1", "greater-equal"], ["affection<=1", "less-equal"],
    ["affection != 1", "not-equal"], ["affection==1", "equal"],
    ['route == "a=b"', "equal"], ['route!="a=b"', "not-equal"],
  ] as const;
  for (const [expression, expectedOperator] of cases) {
    const source = `  [if ${expression}]\nYes.\n[else]\nNo.\n[endif]\n`;
    const parsed = parseStory(source, "Story/comparison.pxstory");
    const compiled = compileStory(parsed, {documentId: "comparison", game: catalog});
    assert.equal(compiled.valid, true, `${expression}: ${JSON.stringify(compiled.diagnostics)}`);
    const condition = compiled.runtimeIr?.operations.find((operation) => operation.kind === "condition");
    assert.equal(JSON.parse(String(condition?.arguments.expression)).op, expectedOperator);
    const argument = parsed.nodes[0]?.arguments?.[0];
    assert.equal(argument?.span.start.offset, 6);
    assert.equal(argument?.span.start.column, 7);
    assert.equal(source.slice(argument!.span.start.offset, argument!.span.end.offset), argument?.raw);
  }
  const assignment = parseStory('[set route="a=b"]\n', "Story/assignment.pxstory");
  assert.equal(assignment.nodes[0]?.arguments?.[0]?.name, "route");
  assert.equal(assignment.nodes[0]?.arguments?.[0]?.value, "a=b");
  assert.equal(assignment.nodes[0]?.arguments?.[0]?.span.start.offset, 11);
});

test("Story spans use UTF-8 offsets without changing generated operation ids", () => {
  const source = "雪: 你好\n[end]\n";
  const parsed = parseStory(source, "Story/example.pxstory");
  const ending = parsed.nodes[1];
  assert.equal(parsed.nodes[0]?.id, "story-9b9af225d160ec5e");
  assert.equal(ending?.id, "story-0244633fd1dd8653");
  assert.equal(ending?.span.start.column, 1);
  assert.equal(ending?.span.start.offset,
    Buffer.byteLength("雪: 你好\n", "utf8"));
  assert.equal(Buffer.from(source).subarray(ending!.span.start.offset,
    ending!.span.end.offset).toString("utf8"), "[end]");
});

test("character placement names and authored moves lower to explicit Runtime commands", () => {
  const compiled = compileStory(
    parseStory(`[show yuki left x=24 scale=0.8]\n[move yuki right x=-48 y=32 scale=1 duration=450ms ease=easeInOut wait=true]\n`, "Story/placement.pxstory"),
    {documentId:"placement", characters:[character]},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => [operation.kind, operation.arguments]), [
    ["showCharacter", {character:character.id, position:"1", x:"24", scale:"0.8"}],
    ["timeline", {mode:"move", target:character.id, position:"3", x:"-48", y:"32", scale:"1", duration:"450ms", ease:"easeInOut", wait:"true"}],
  ]);

  const invalid = compileStory(
    parseStory(`[show yuki centre]\n`, "Story/invalid-placement.pxstory"),
    {documentId:"invalid-placement", characters:[character]},
  );
  assert.equal(invalid.valid, false);
  assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1128"));
});

test("show accepts a path-first sprite without a character catalog", () => {
  const compiled = compileStory(
    parseStory("[show yoshino center asset=Assets/Characters/yoshino.png y=24 scale=0.65 transition=none]\n", "Story/direct-sprite.pxstory"),
    {documentId:"direct-sprite"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => operation.arguments), [{
    character:"yoshino", sprite:"Assets/Characters/yoshino.png", position:"2", y:"24", scale:"0.65", transition:"none",
  }]);
  assert.deepEqual(compiled.resourceDependencies, ["Assets/Characters/yoshino.png"]);
  const automatic = compileStory(parseStory(
    "[show yoshino asset=Assets/Characters/yoshino.pxportrait transition=auto]\n",
    "Story/auto-expression.pxstory"), {documentId:"auto-expression"});
  assert.equal(automatic.valid, true, JSON.stringify(automatic.diagnostics));
  assert.equal(automatic.runtimeIr?.operations[0]?.arguments.transition, "auto");
  const invalid = compileStory(parseStory("[show yoshino transition=maybe]\n", "Story/invalid-show.pxstory"), {documentId:"invalid-show"});
  assert.equal(invalid.valid, false);
  assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1285"));
});

test("effect and camera commands require presets and lower to explicit RuntimeIR kinds", () => {
  const compiled = compileStory(
    parseStory("[effect fade]\n[camera pan]\n", "Story/effects.pxstory"),
    {documentId:"effects"},
  );
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) =>
    [operation.kind, operation.arguments.value]), [
    ["effect", "fade"],
    ["camera", "pan"],
  ]);

  const missing = compileStory(
    parseStory("[effect]\n[camera]\n", "Story/missing-effects.pxstory"),
    {documentId:"missing-effects"},
  );
  assert.equal(missing.valid, false);
  assert.ok(missing.diagnostics.some((item) => item.code === "PXSTORY1126"));
  assert.ok(missing.diagnostics.some((item) => item.code === "PXSTORY1127"));
});

test("camera pans and zooms inline without a motion resource", () => {
  const compiled = compileStory(parseStory(
    "[camera x=120 y=-30 zoom=1.2 duration=800ms ease=inOutQuad wait=false]\n" +
    "[camera x=0 duration=1.5s]\n" +
    "[camera zoom=1 duration=0]\n",
    "Story/camera-pan.pxstory"), {documentId:"camera-pan"});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) => operation.arguments), [
    {x:"120", y:"-30", zoom:"1.2", duration:"800ms", ease:"inOutQuad", wait:"false"},
    {x:"0", duration:"1.5s"},
    {zoom:"1", duration:"0"},
  ]);
  const invalid = compileStory(parseStory(
    "[camera x=bad]\n[camera zoom=0]\n[camera x=10 duration=-1]\n[camera x=10 wait=maybe]\n",
    "Story/invalid-camera.pxstory"), {documentId:"invalid-camera"});
  assert.equal(invalid.valid, false);
  for (const code of ["PXSTORY1221", "PXSTORY1222", "PXSTORY1223"])
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === code));
});

test("framed backgrounds, image layers, and screen transitions lower to Runtime IR", () => {
  const compiled = compileStory(parseStory(
    "[bg Assets/BG/wide.png transition=none x=-800 y=-473 zoom=0.9 anchor=1920,1126]\n" +
    "[bg Assets/BG/wide.png x=-600 duration=2s ease=inOutSine from-zoom=1.1]\n" +
    "[image cg1 Assets/CG/event.png x=-300 y=-616 zoom=0.35 anchor=960,947 alpha=1 z=9 duration=300ms from-alpha=0]\n" +
    "[image.hide cg1 400ms]\n[image.hide all]\n" +
    "[transition 500ms]\n[transition wipe rule=Assets/Rule/wipe.png softness=0.2 duration=1s wait=false]\n" +
    "[transition fade 2s color=#FFFFFF hold=500ms]\n[transition wipe-left 1s]\n[transition push-up 800ms]\n" +
    "[act window hop size=5]\n",
    "Story/framing.pxstory"), {documentId:"framing"});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  assert.deepEqual(compiled.runtimeIr?.operations.map((operation) =>
    [operation.kind, operation.arguments]), [
    ["background", {asset:"Assets/BG/wide.png", transition:"none", x:"-800", y:"-473",
      zoom:"0.9", anchor:"1920,1126"}],
    ["background", {asset:"Assets/BG/wide.png", duration:"2s", x:"-600", fromZoom:"1.1",
      ease:"inOutSine"}],
    ["image", {name:"cg1", asset:"Assets/CG/event.png", x:"-300", y:"-616", zoom:"0.35",
      anchor:"960,947", alpha:"255", fromAlpha:"0", z:"9", duration:"300ms"}],
    ["hideImage", {name:"cg1", duration:"400ms"}],
    ["hideImage", {name:"*"}],
    ["transition", {style:"dissolve", duration:"500ms"}],
    ["transition", {style:"wipe", rule:"Assets/Rule/wipe.png", softness:"0.2", duration:"1s", wait:"false"}],
    ["transition", {style:"fade", color:"FFFFFF", hold:"500ms", duration:"2s"}],
    ["transition", {style:"wipe", pattern:"horizontal", reverse:"true", duration:"1s"}],
    ["transition", {style:"push-up", duration:"800ms"}],
    ["actorAction", {character:"$window", preset:"hop", size:"5"}],
  ]);
  const invalid = compileStory(parseStory(
    "[bg Assets/BG/a.png zoom=0]\n[bg Assets/BG/a.png anchor=10]\n" +
    "[image Assets/CG/a.png]\n[image cg1 Assets/CG/a.png alpha=2]\n" +
    "[transition -1]\n[transition duration=soon]\n[transition 1s wait=maybe]\n[transition 1s rule=x.png]\n" +
    "[transition wipe 1s]\n",
    "Story/invalid-framing.pxstory"), {documentId:"invalid-framing"});
  assert.equal(invalid.valid, false);
  for (const code of ["PXSTORY1230", "PXSTORY1231", "PXSTORY1232", "PXSTORY1234",
                      "PXSTORY1285", "PXSTORY1238", "PXSTORY1239", "PXSTORY1286", "PXSTORY1287"])
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === code), code);
});

test("Story extension commands accept structured JSON literals and preserve typed payloads", () => {
  const parsed = parseStory(
    `[stage.compose offset=[100, 200] bounds=[0,0,1280,720] tint=[255,128,64,255] tags=["night", "rain"] metadata={"weather":"rain", "strength":0.8} asset={"path":"Assets/CG/rain.webp"}]\n`,
    "Story/structured-extension.pxstory",
  );
  assert.equal(parsed.diagnostics.length, 0, JSON.stringify(parsed.diagnostics));
  const command = parsed.nodes.find((node) => node.kind === "command");
  assert.deepEqual(command?.arguments?.find((argument) => argument.name === "offset")?.value, [100, 200]);
  assert.deepEqual(command?.arguments?.find((argument) => argument.name === "metadata")?.value, {weather:"rain",strength:0.8});

  const compiled = compileStory(parsed, {documentId:"structured-extension",extensions:[extension]});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const operation = compiled.runtimeIr?.operations.find((item) => item.kind === "customNode");
  assert.ok(operation);
  const payload = operation.arguments.value;
  if (typeof payload !== "string") {
    assert.fail("expected customNode payload to be a JSON string");
  }
  assert.deepEqual(JSON.parse(payload), {
    asset:{path:"Assets/CG/rain.webp"},
    bounds:[0,0,1280,720],
    metadata:{strength:0.8,weather:"rain"},
    offset:[100,200],
    tags:["night","rain"],
    tint:[255,128,64,255],
  });
});

test("Story extension structured literals fail closed for malformed JSON and typed shapes", () => {
  const malformed = parseStory(`[stage.compose offset=[100,] bounds=[0,0,1,1] tint=[0,0,0,255] tags=[] metadata={} asset="x"]\n`, "Story/malformed-json.pxstory");
  assert.ok(malformed.diagnostics.some((item) => item.code === "PXSTORY1014"));
  assert.equal(compileStory(malformed, {documentId:"malformed",extensions:[extension]}).valid, false);

  const wrongShape = compileStory(
    parseStory(`[stage.compose offset=[1,2,3] bounds=[0,0,1,1] tint=[300,0,0,255] tags={} metadata=[] asset=1]\n`, "Story/wrong-shape.pxstory"),
    {documentId:"wrong-shape",extensions:[extension]},
  );
  assert.equal(wrongShape.valid, false);
  assert.ok(wrongShape.diagnostics.filter((item) => item.code === "PXSTORY1202").length >= 5);
});

test("Story compiler fails closed for unresolved flow and extension contracts", () => {
  const parsed = parseStory(`*start\n[jump missing]\n[weather type=hail strength=2]\n[removed value=1]\n`, "Story/bad.pxstory");
  const compiled = compileStory(parsed, {documentId:"bad",extensions:[extension]});
  assert.equal(compiled.valid, false);
  assert.equal(compiled.runtimeIr, undefined);
  assert.ok(compiled.diagnostics.some((item) => item.code === "PXSTORY1118"));
  assert.ok(compiled.diagnostics.some((item) => item.code === "PXSTORY1203"));
  assert.ok(compiled.diagnostics.some((item) => item.code === "PXSTORY1205"));
  assert.ok(compiled.diagnostics.some((item) => item.code === "PXSTORY1199"));
});

test("sidecar Story ids survive prose edits, insertions, and source path changes", () => {
  // Written as [id] lines, which the sidecar keeps by name.
  const compile = (text: string, path: string) => compileStory(withSidecar(text, path), {
    documentId: "commercial.prologue",
  });
  const first = compile(
    "Fallback line.\n[id opening.memory]\nOld localized text.\n",
    "Story/zh-TW/old.pxstory",
  );
  const second = compile(
    "Another fallback.\nInserted line.\n[id opening.memory]\n完全不同的翻譯。\n",
    "Story/zh-TW/renamed.pxstory",
  );
  assert.equal(first.valid, true, JSON.stringify(first.diagnostics));
  assert.equal(second.valid, true, JSON.stringify(second.diagnostics));
  const firstPinned = first.runtimeIr!.operations.at(-1)!;
  const secondPinned = second.runtimeIr!.operations.at(-1)!;
  assert.equal(firstPinned.sourceId, secondPinned.sourceId);
  assert.equal(firstPinned.operationId, secondPinned.operationId);
});

test("authored Story ids fail closed when duplicated or dangling", () => {
  const compiled = compileStory(parseStory(
    "[id duplicated]\nOne.\n[id duplicated]\nTwo.\n[id dangling]\n",
    "Story/invalid-identity.pxstory",
  ), {documentId: "identity-test"});
  assert.equal(compiled.valid, false);
  // Each written [id] line is itself the error; the sidecar is where an identity lives.
  assert.deepEqual(compiled.diagnostics.filter((diagnostic) => diagnostic.code === "PXSTORY1419")
    .map((diagnostic) => diagnostic.span?.start.line), [1, 3, 5]);
  assert.ok(compiled.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1212"));
  assert.ok(compiled.diagnostics.some((diagnostic) => diagnostic.code === "PXSTORY1213"));
});

test("parser recovers after malformed commands", () => {
  const parsed = parseStory(`[bg "unterminated]\nNarration survives.\n*end\n`, "Story/recovery.pxstory");
  assert.equal(parsed.diagnostics.length, 1);
  assert.equal(parsed.nodes.some((node) => node.kind === "narration" && node.text === "Narration survives."), true);
  assert.equal(parsed.nodes.some((node) => node.kind === "label" && node.name === "end"), true);
});

test("Story compiler golden output remains cross-language stable", () => {
  const logicalPath = "Contracts/fixtures/story-compiler-golden.pxstory";
  const fixture = (name: string): string => readFileSync(new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url), "utf8");
  const compiled = compileStory(parseStory(fixture("story-compiler-golden.pxstory"), logicalPath), {documentId:"contract.story-golden",committedRevision:1});
  assert.equal(compiled.valid, true);
  assert.equal(canonicalJson(compiled.runtimeIr!), fixture("story-compiler-golden.pxir"));
  assert.equal(canonicalJson(compiled.sourceMap!), fixture("story-compiler-golden.pxmap"));
});

// The language golden: every construct settled by the 2026-12 language review,
// compiled here and run by PrismatiXContractTests (StoryLanguage) through
// CompileRuntimeIr, so the SDK and the Player agree on the IR.
test("Story language golden output is the IR the Player's tests run", () => {
  const logicalPath = "Contracts/fixtures/story-language-golden.pxstory";
  const url = (name: string) => new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url);
  const fixture = (name: string): string => readFileSync(url(name), "utf8");
  const context = {documentId: "contract.story-language", committedRevision: 1,
    game: {format: "PrismatiXGame" as const, schemaRevision: 1 as const, variables: [], gallery: [], unlockables: []}};
  const source = fixture("story-language-golden.pxstory");
  const compiled = compileStory(parseStory(source, logicalPath), context);
  assert.deepEqual(compiled.diagnostics, []);
  // The same Story after an option was added above the one whose body a
  // save is made in, with the identities `prismatix ids --sync --write`
  // keeps (the sidecar of the Story as written): the Player's tests load a
  // save made in the first program into this one.
  const externalized = externalizeStoryIds(source, {path: logicalPath});
  assert.equal(externalized.valid, true, JSON.stringify(externalized.diagnostics));
  const edited = externalized.source!.replace("- 傘に入る\n", "- 待つ\n  しばらく待った。\n- 傘に入る\n");
  assert.notEqual(edited, externalized.source);
  const synced = synchronizeStoryIdentityMap(edited, externalized.map!, {path: logicalPath});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  assert.equal(synced.added, 2);
  const recompiled = compileStory(applyStoryIdentityMap(parseStory(edited, logicalPath), synced.map!), context);
  assert.deepEqual(recompiled.diagnostics, []);
  const outputs = {"story-language-golden.pxir": canonicalJson(compiled.runtimeIr!),
    "story-language-golden-edited.pxir": canonicalJson(recompiled.runtimeIr!)};
  for (const [name, text] of Object.entries(outputs)) {
    if (process.env.PRISMATIX_UPDATE_GOLDENS === "1") writeFileSync(url(name), text);
    assert.equal(text, fixture(name), name);
  }
});

// The Story the Player's rollback property test plays (RollbackProperty in
// PrismatiXContractTests).
test("rollback property Story output is the IR the Player's tests run", () => {
  const url = (name: string) => new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url);
  const context = {documentId: "contract.rollback-property", committedRevision: 1,
    game: {format: "PrismatiXGame" as const, schemaRevision: 1 as const, variables: [], gallery: [], unlockables: []}};
  const source = readFileSync(url("rollback-property.pxstory"), "utf8");
  const compiled = compileStory(parseStory(source, "Contracts/fixtures/rollback-property.pxstory"), context);
  assert.deepEqual(compiled.diagnostics, []);
  const text = canonicalJson(compiled.runtimeIr!);
  if (process.env.PRISMATIX_UPDATE_GOLDENS === "1") writeFileSync(url("rollback-property.pxir"), text);
  assert.equal(text, readFileSync(url("rollback-property.pxir"), "utf8"));
});

// Indentation means nothing: formatStory, and any other indentation, compiles
// to the same bytes, with or without a sidecar, on the goldens and the samples.
test("formatting changes no byte of the compiled program, and the sidecars still fit", () => {
  const root = new URL("../../../../", import.meta.url);
  const read = (path: string): string => readFileSync(new URL(path, root), "utf8");
  const sources = [
    {path: "Contracts/fixtures/story-language-golden.pxstory", map: undefined},
    {path: "Contracts/fixtures/story-compiler-golden.pxstory", map: undefined},
    {path: "Samples/Starter/Story/main.pxstory", map: "Samples/Starter/Story/main.pxstory.pxids.json"},
  ];
  const context = {documentId: "format", committedRevision: 1,
    game: {format: "PrismatiXGame" as const, schemaRevision: 1 as const, variables: [], gallery: [], unlockables: []}};
  for (const {path, map} of sources) {
    const source = read(path);
    const compileText = (text: string) => {
      const parsed = parseStory(text, path);
      const document = map === undefined ? parsed : applyStoryIdentityMap(parsed, JSON.parse(read(map)) as unknown);
      const compiled = compileStory(document, context);
      assert.deepEqual(compiled.diagnostics.filter(({severity}) => severity === "error"), [], path);
      return canonicalJson(compiled.runtimeIr!);
    };
    const expected = compileText(source);
    const formatted = formatStory(source);
    assert.equal(formatStory(formatted), formatted, `${path} formats idempotently`);
    const flat = source.split("\n").map((line) => line.trimStart()).join("\n");
    for (const variant of [formatted, flat]) assert.equal(compileText(variant), expected, path);
  }
});
