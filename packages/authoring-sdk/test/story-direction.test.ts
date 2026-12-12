import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, diagnosticHints, parseStory, storyCommandSchema, storyLineOptions,
  validateDocument} from "../src/index.js";

const kei = {format: "PrismatiXCharacter" as const, schemaRevision: 1 as const,
  id: "11111111-1111-4111-8111-111111111111", displayName: "慧", aliases: ["kei"], expressions: []};

function compile(source: string) {
  return compileStory(parseStory(source, "Story/direction.pxstory"), {documentId: "direction", characters: [kei]});
}

function operations(source: string) {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map(({kind, arguments: args}) => ({kind, args}));
}

function problems(source: string) {
  return compile(source).diagnostics.map(({code, hint}) => ({code, hint}));
}

test("[direction] turns automatic direction, or one part of it, on or off", () => {
  assert.deepEqual(operations("[direction off]\n[direction on]\n"), [
    {kind: "timeline", args: {mode: "direction", value: "off"}},
    {kind: "timeline", args: {mode: "direction", value: "on"}},
  ]);
  assert.deepEqual(operations("[direction camera=off]\n[direction focus=on motion=off]\n"), [
    {kind: "timeline", args: {mode: "direction", camera: "false"}},
    {kind: "timeline", args: {mode: "direction", focus: "true", motion: "false"}},
  ]);
  // on and a part together: the project's settings, then that part.
  assert.deepEqual(operations("[direction on camera=off]\n"), [
    {kind: "timeline", args: {mode: "direction", value: "on", camera: "false"}},
  ]);
});

test("[direction] mistakes say what is wrong and what to write", () => {
  assert.deepEqual(problems("[direction]\n"), [{code: "PXSTORY1430",
    hint: "[direction off] turns automatic direction off; [direction camera=off] only its camera"}]);
  assert.deepEqual(problems("[direction false]\n"), [{code: "PXSTORY1431", hint: "[direction off]"}]);
  assert.deepEqual(problems("[direction yes]\n"), [{code: "PXSTORY1431", hint: "[direction on]"}]);
  assert.deepEqual(problems("[direction off now]\n"), [{code: "PXSTORY1431", hint: "[direction off]"}]);
  assert.deepEqual(problems("[direction camera=false]\n"), [{code: "PXSTORY1432", hint: "[direction camera=off]"}]);
  assert.equal(problems("[direction zoom=off]\n")[0]?.code, "PXSTORY1017");
  for (const code of ["PXSTORY1430", "PXSTORY1431", "PXSTORY1432", "PXSTORY1433"])
    assert.ok(diagnosticHints[code] !== undefined, `${code} has a fallback hint`);
});

test("a line's direction=off keeps the focus where it is for that line", () => {
  const lines = operations("@kei[direction=off] ……。\n@kei 次。\n");
  assert.deepEqual(lines.map(({args}) => args.direction), ["off", undefined]);
  assert.deepEqual(problems("@kei[direction=on] ……。\n").map(({code}) => code), ["PXSTORY1433"]);
  assert.deepEqual(problems("@kei[direction=off direction=off] ……。\n").map(({code}) => code), ["PXSTORY1016"]);
});

test("the schema describes [direction] and the line option, with Traditional Chinese labels", () => {
  const direction = storyCommandSchema().find((command) => command.name === "direction");
  assert.ok(direction !== undefined);
  assert.equal(direction.family, "stage");
  assert.equal(direction.labels?.["zh-TW"], "自動演出");
  assert.deepEqual(direction.requiresAnyOf, ["mode", "focus", "camera", "motion"]);
  const labels = Object.fromEntries(direction.parameters.map((parameter) => [parameter.name, parameter.labels?.["zh-TW"]]));
  assert.deepEqual(labels, {mode: labels.mode, focus: "聚焦", camera: "運鏡", motion: "進退場"});
  assert.ok(labels.mode, "the Studio names [direction] mode= too");
  const mode = direction.parameters.find((parameter) => parameter.name === "mode")!;
  assert.ok(mode.kind.type === "enum");
  assert.deepEqual(mode.kind.values, ["on", "off"]);
  assert.equal(mode.kind.labels?.on?.["zh-TW"], "開");
  assert.equal(mode.kind.labels?.off?.["zh-TW"], "關");
  const option = storyLineOptions.find((item) => item.name === "direction");
  assert.deepEqual(option?.kind, {type: "enum", values: ["off"], labels: {off: {"zh-TW": "關"}}});
});

test("player.direction in a project is true, false or the parts to turn off", () => {
  const project = (direction: unknown) => ({format: "PrismatiXProject", schemaRevision: 1,
    id: "direction", name: "Direction", version: "0.2.0", contentVersion: "test-v1", saveVersion: 1,
    resolution: {width: 1280, height: 720}, entry: {story: "scene01", ui: "title"},
    defaultLocale: "en-US", supportedLocales: ["en-US"], storyIndex: "Story/story.pxindex",
    gameCatalog: "Content/game.pxgame", extensions: [], uiEntryPoints: {title: "Content/UI/Title.pxui"},
    assets: [], characters: [], settings: {"player.direction": direction}});
  for (const value of [true, false, {camera: false}, {focus: false, motion: true}])
    assert.equal(validateDocument("project", project(value)).valid, true, JSON.stringify(value));
  for (const value of ["off", {zoom: false}, {camera: "no"}])
    assert.equal(validateDocument("project", project(value)).valid, false, JSON.stringify(value));
});
