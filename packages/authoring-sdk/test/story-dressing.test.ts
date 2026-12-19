import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, diagnosticHints, parseStory, storyCommandSchema} from "../src/index.js";

function compile(source: string) {
  return compileStory(parseStory(source, "Story/dressing.pxstory"), {documentId: "dressing"});
}

function operations(source: string) {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map(({kind, arguments: args}) => ({kind, args}));
}

function problems(source: string) {
  return compile(source).diagnostics.map(({code, hint}) => ({code, hint}));
}

test("[particles] is one line for weather, and none clears it", () => {
  assert.deepEqual(operations("[particles snow]\n[particles rain amount=heavy wind=-1.5 layer=back 2s]\n[particles none layer=back]\n"), [
    {kind: "timeline", args: {mode: "particles", value: "snow"}},
    {kind: "timeline", args: {mode: "particles", value: "rain", amount: "1.8", wind: "-1.5", layer: "back", duration: "2s"}},
    {kind: "timeline", args: {mode: "particles", value: "none", layer: "back"}},
  ]);
  for (const kind of ["petals", "dust", "embers"])
    assert.equal(operations(`[particles ${kind} amount=light]\n`)[0]!.args.amount, "0.5");
});

test("[particles] mistakes name the line to write", () => {
  assert.deepEqual(problems("[particles sakura]\n"), [{code: "PXSTORY1434", hint: "[particles petals]"}]);
  assert.deepEqual(problems("[particles off]\n"), [{code: "PXSTORY1434", hint: "[particles none]"}]);
  assert.deepEqual(problems("[particles snw]\n"), [{code: "PXSTORY1434", hint: "[particles snow]"}]);
  assert.equal(problems("[particles]\n")[0]?.code, "PXSTORY1434");
  assert.deepEqual(problems("[particles snow amount=lots]\n"), [{code: "PXSTORY1435", hint: "[particles snow amount=heavy]"}]);
  assert.deepEqual(problems("[particles snow wind=9]\n"), [{code: "PXSTORY1435", hint: "[particles snow wind=1]"}]);
  assert.deepEqual(problems("[particles snow layer=top]\n"), [{code: "PXSTORY1435", hint: "[particles snow layer=back]"}]);
  assert.deepEqual(problems("[particles none amount=heavy]\n"), [{code: "PXSTORY1435", hint: "[particles none]"}]);
  assert.deepEqual(problems("[particles snow 2min]\n"), [{code: "PXSTORY1440", hint: "[particles snow 1s]"}]);
});

test("[tone] takes a look or a colour, a strength and a time; the old forms compile as before", () => {
  assert.deepEqual(operations("[tone sepia]\n[tone gray]\n[tone none]\n").map(({args}) => args), [
    {value: "tone", mode: "sepia"}, {value: "tone", mode: "gray"}, {value: "tone", mode: "none"}]);
  assert.deepEqual(operations("[tone evening 1.5s]\n[tone night amount=0.7]\n[tone color=#FFB070 amount=0.5 duration=2s]\n")
    .map(({args}) => args), [
    {value: "tone", mode: "evening", duration: "1.5s"},
    {value: "tone", mode: "night", amount: "0.7"},
    {value: "tone", color: "FFB070", amount: "0.5", duration: "2s"},
  ]);
  assert.deepEqual(problems("[tone dusk]\n").map(({code}) => code), ["PXSTORY1142"]);
  assert.deepEqual(problems("[tone off]\n"), [{code: "PXSTORY1142", hint: "[tone none]"}]);
  assert.deepEqual(problems("[tone memry]\n"), [{code: "PXSTORY1142", hint: "[tone memory]"}]);
  assert.deepEqual(problems("[tone night color=#000080]\n").map(({code}) => code), ["PXSTORY1436"]);
  assert.deepEqual(problems("[tone color=blue]\n").map(({code}) => code), ["PXSTORY1436"]);
  assert.deepEqual(problems("[tone evening amount=2]\n"), [{code: "PXSTORY1436", hint: "[tone evening amount=0.5]"}]);
});

test("[mask] takes a shape or a picture", () => {
  assert.deepEqual(operations("[mask vignette]\n[mask scope amount=0.8 500ms]\n[mask none]\n").map(({args}) => args), [
    {mode: "mask", value: "vignette"}, {mode: "mask", value: "scope", amount: "0.8", duration: "500ms"},
    {mode: "mask", value: "none"}]);
  assert.deepEqual(operations("[mask image=Assets/bg/heart.png]\n")[0]!.args,
    {mode: "mask", value: "image", image: "Assets/bg/heart.png"});
  assert.deepEqual(problems("[mask off]\n"), [{code: "PXSTORY1437", hint: "[mask none]"}]);
  assert.deepEqual(problems("[mask scope image=Assets/bg/heart.png]\n"),
    [{code: "PXSTORY1437", hint: "[mask image=Assets/bg/heart.png]"}]);
  assert.equal(problems("[mask]\n")[0]?.code, "PXSTORY1437");
  assert.equal(problems("[mask vignette amount=-1]\n")[0]?.code, "PXSTORY1437");
});

test("[letterbox] and [curtain] are switches with a size, a colour and a time", () => {
  assert.deepEqual(operations("[letterbox on]\n[letterbox on size=0.1 color=#101010 1s]\n[letterbox off]\n" +
    "[curtain on color=#FFFFFF 2s]\n[curtain off]\n").map(({args}) => args), [
    {mode: "letterbox", value: "on"},
    {mode: "letterbox", value: "on", size: "0.1", color: "101010", duration: "1s"},
    {mode: "letterbox", value: "off"},
    {mode: "curtain", value: "on", color: "FFFFFF", duration: "2s"},
    {mode: "curtain", value: "off"},
  ]);
  assert.deepEqual(problems("[letterbox none]\n"), [{code: "PXSTORY1438", hint: "[letterbox off]"}]);
  assert.deepEqual(problems("[curtain]\n"), [{code: "PXSTORY1438", hint: "[curtain on]"}]);
  assert.deepEqual(problems("[letterbox on size=0.6]\n"), [{code: "PXSTORY1438", hint: "[letterbox on size=0.12]"}]);
  assert.deepEqual(problems("[curtain on color=white]\n"), [{code: "PXSTORY1441", hint: "[curtain on color=#000000]"}]);
});

test("[caption] shows a place card or a subtitle, and none clears it", () => {
  assert.deepEqual(operations("[caption 三年前 · 東京]\n[caption 歌詞の一行 style=subtitle at=top duration=6s]\n[caption none]\n")
    .map(({args}) => args), [
    {mode: "caption", text: "三年前 · 東京"},
    {mode: "caption", text: "歌詞の一行", style: "subtitle", at: "top", hold: "6s"},
    {mode: "caption"},
  ]);
  assert.equal(problems("[caption]\n")[0]?.code, "PXSTORY1439");
  // A quoted word is the caption whole, an `=` in it included.
  assert.deepEqual(operations("[caption \"a = b\"]\n[caption 'x=y' style=subtitle]\n").map(({args}) => args), [
    {mode: "caption", text: "a = b"}, {mode: "caption", text: "x=y", style: "subtitle"}]);
  // Filled in as a line is: a name kept for the Player, a calculation
  // compiled, inline tags checked.
  const filled = operations("[var gold=3]\n[caption text=\"[b]{gold}[/b] · {gold * 2}\"]\n").at(-1)!.args;
  assert.equal(filled.mode, "caption");
  assert.equal(filled.text, "[b]{gold}[/b] · {=0}");
  assert.ok(String(filled.interpolations).includes("gold"), String(filled.interpolations));
  assert.equal(problems("[caption text=\"[b]open\"]\n")[0]?.code !== undefined, true);
  assert.deepEqual(problems("[caption 東京 style=card]\n"), [{code: "PXSTORY1439", hint: "[caption 東京 style=subtitle]"}]);
  assert.deepEqual(problems("[caption 東京 at=topleft]\n"), [{code: "PXSTORY1439", hint: "[caption 東京 at=top-left]"}]);
  assert.deepEqual(problems("[caption none style=subtitle]\n"), [{code: "PXSTORY1439", hint: "[caption none]"}]);
});

test("the schema offers every dressing command, its values and their Traditional Chinese labels", () => {
  const schema = new Map(storyCommandSchema().map((command) => [command.name, command]));
  const labels: Record<string, string> = {particles: "粒子", mask: "遮罩", letterbox: "遮幅", curtain: "布幕", caption: "字幕"};
  for (const [name, label] of Object.entries(labels)) {
    const command = schema.get(name);
    assert.equal(command?.family, "effect", name);
    assert.equal(command?.labels?.["zh-TW"], label, name);
  }
  const kind = schema.get("particles")!.parameters.find((parameter) => parameter.name === "kind")!.kind;
  assert.deepEqual(kind.type === "enum" ? kind.values : [], ["snow", "rain", "petals", "dust", "embers", "none"]);
  assert.equal(kind.type === "enum" ? kind.labels?.petals?.["zh-TW"] : undefined, "花瓣");
  const tone = schema.get("tone")!.parameters.find((parameter) => parameter.name === "mode")!.kind;
  assert.deepEqual(tone.type === "enum" ? tone.values : [], ["evening", "night", "sepia", "memory", "gray", "none"]);
  for (const code of ["PXSTORY1434", "PXSTORY1435", "PXSTORY1436", "PXSTORY1437", "PXSTORY1438", "PXSTORY1439",
    "PXSTORY1440", "PXSTORY1441"])
    assert.ok(diagnosticHints[code] !== undefined, `${code} has a fallback hint`);
});

test("[notice] shows a short HUD notice, filled in as a line, in four languages", () => {
  assert.deepEqual(operations("[notice 獲得了鑰匙]\n[notice \"Found it\" duration=4s]\n").map(({kind, args}) => ({kind, args})), [
    {kind: "ui", args: {operation: "notice", text: "獲得了鑰匙"}},
    {kind: "ui", args: {operation: "notice", text: "Found it", duration: "4s"}},
  ]);
  const filled = operations("[var gold=3]\n[notice \"Gold {gold * 2}\"]\n").at(-1)!.args;
  assert.equal(filled.text, "Gold {=0}");
  assert.ok(String(filled.interpolations).includes("gold"), String(filled.interpolations));
  assert.deepEqual(problems("[notice]\n"), [{code: "PXSTORY1443", hint: "[notice 獲得了鑰匙]"}]);
  assert.equal(problems("[notice hi duration=2min]\n")[0]?.code, "PXSTORY1440");
  const notice = storyCommandSchema().find((command) => command.name === "notice")!;
  assert.deepEqual(notice.labels, {"zh-TW": "顯示提示", "zh-CN": "显示提示", ja: "通知を表示", en: "Show notice"});
});
