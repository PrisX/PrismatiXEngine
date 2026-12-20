import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, createStoryPerformanceLibrary, parseStory, stockStoryPerformances, storyCommandSchema,
  storyPerformanceList} from "../src/index.js";
import type {CharacterDocument, StoryPerformanceLibrary} from "../src/index.js";

const kei: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1, id: "00000000-0000-4000-8000-000000000001",
  displayName: "Kei", aliases: ["kei"], expressions: [],
};

function compile(source: string, performances?: StoryPerformanceLibrary) {
  return compileStory(parseStory(`${source}\n`, "Story/perform.pxstory"),
    {documentId: "perform", characters: [kei], ...(performances === undefined ? {} : {performances})});
}

function operations(source: string, performances?: StoryPerformanceLibrary) {
  const result = compile(source, performances);
  assert.equal(result.valid, true, `${source}: ${JSON.stringify(result.diagnostics)}`);
  return result.runtimeIr!.operations;
}

function code(source: string, performances?: StoryPerformanceLibrary): string | undefined {
  return compile(source, performances).diagnostics.find((diagnostic) => diagnostic.severity === "error")?.code;
}

const four = (en: string) => ({"zh-TW": en, "zh-CN": en, ja: en, en});

test("[perform impact kei] plays its steps at their times and waits for the end", () => {
  const played = operations("[perform impact kei]");
  assert.deepEqual(played.map((operation) => operation.kind), ["shake", "effect", "camera", "wait", "camera", "wait"]);
  const camera = played.filter((operation) => operation.kind === "camera");
  assert.deepEqual(camera[0]!.arguments, {move: "push-in", target: kei.id, amount: "0.3", duration: "120ms",
    ease: "outCubic", wait: "false"});
  assert.equal(camera[1]!.arguments.move, "pull-back");
  assert.equal(camera[1]!.arguments.wait, "false");
  const waits = played.filter((operation) => operation.kind === "wait").map((operation) => operation.arguments.duration);
  assert.deepEqual(waits, ["450ms", "500ms"], "the time between steps, then to the end");
  // wait=false: the Story goes on once the last step has started.
  assert.deepEqual(operations("[perform impact kei wait=false]").filter((operation) => operation.kind === "wait")
    .map((operation) => operation.arguments.duration), ["450ms"]);
  // Who is optional for impact: straight in.
  assert.equal(operations("[perform impact]").find((operation) => operation.kind === "camera")!.arguments.target, undefined);
  // Every operation has its own identity, the same on every build.
  const ids = played.map((operation) => operation.operationId);
  assert.equal(new Set(ids).size, ids.length);
  assert.deepEqual(operations("[perform impact kei]").map((operation) => operation.operationId), ids);
});

test("every stock performance compiles, is named in four languages and lists its parameters", () => {
  const list = storyPerformanceList();
  assert.deepEqual(list.map((performance) => performance.name),
    ["impact", "heartbeat", "reveal", "flashback-in", "flashback-out", "tension"]);
  for (const performance of list) {
    for (const language of ["zh-TW", "zh-CN", "ja", "en"] as const) {
      assert.ok(performance.labels[language], `${performance.name} ${language}`);
      for (const parameter of performance.parameters) assert.ok(parameter.labels[language], `${performance.name}.${parameter.name}`);
    }
    const call = `[perform ${performance.name}${performance.parameters.some((parameter) => parameter.name === "who") ? " kei" : ""}]`;
    const played = operations(call);
    const total = played.filter((operation) => operation.kind === "wait")
      .reduce((sum, operation) => sum + Number(operation.arguments.duration!.replace("ms", "")), 0);
    assert.equal(total, performance.length, `${performance.name} lasts its length`);
  }
  const schema = storyCommandSchema().find((command) => command.name === "perform");
  assert.ok(schema, "perform is in the command schema");
  assert.equal((schema as {labels?: {en?: string}}).labels?.en, "Performance");
});

test("a project's .pxperform adds a performance; its mistakes say what to write", () => {
  const door = JSON.stringify({format: "PrismatiXPerformance", schemaRevision: 1, name: "door-slam",
    labels: four("Door slam"), parameters: [{name: "who", kind: "who", labels: four("Who"), default: ""}],
    length: "1s", steps: [{at: "0ms", do: "[shake 200ms 6]"}, {at: "300ms", do: "[camera push-in %who 400ms]"}]});
  const built = createStoryPerformanceLibrary([{path: "Story/door.pxperform", source: door}]);
  assert.deepEqual(built.diagnostics, []);
  assert.ok(storyPerformanceList(built.library).some((performance) => performance.name === "door-slam"));
  assert.equal(storyPerformanceList(built.library).length, stockStoryPerformances.length + 1);
  const played = operations("[perform door-slam kei]", built.library);
  assert.deepEqual(played.filter((operation) => operation.kind === "camera").map((operation) => operation.arguments),
    [{move: "push-in", target: kei.id, duration: "400ms", wait: "false"}]);
  for (const broken of ["{", JSON.stringify({format: "PrismatiXPerformance", schemaRevision: 1, name: "x", labels: four("x"),
    length: "1s", steps: []}), door.replace("\"door-slam\"", "\"Door Slam\""), door.replace("\"300ms\"", "\"2s\"")]) {
    const result = createStoryPerformanceLibrary([{path: "Story/bad.pxperform", source: broken}]);
    assert.equal(result.diagnostics[0]?.code, "PXSTORY1450", broken);
    assert.ok(result.diagnostics[0]?.hint, "says what to write");
  }
  const notStage = createStoryPerformanceLibrary([{path: "Story/x.pxperform",
    source: door.replace("[shake 200ms 6]", "[jump start]")}]).library;
  assert.equal(code("[perform door-slam]", notStage), "PXSTORY1454");
  const waits = createStoryPerformanceLibrary([{path: "Story/x.pxperform",
    source: door.replace("400ms]", "400ms wait=true]")}]).library;
  assert.equal(code("[perform door-slam]", waits), "PXSTORY1454");
});

test("a bad [perform] call names the problem and the call to write", () => {
  assert.equal(code("[perform]"), "PXSTORY1451");
  assert.equal(code("[perform explode]"), "PXSTORY1451");
  assert.equal(code("[perform reveal]"), "PXSTORY1453");
  assert.equal(code("[perform heartbeat kei]"), "PXSTORY1453");
  assert.equal(code("[perform impact colour=red]"), "PXSTORY1453");
  assert.equal(code("[perform impact wait=maybe]"), "PXSTORY1452");
  assert.equal(code("[perform impact nobody]"), "PXSTORY1113");
  const hint = compile("[perform reveal]").diagnostics[0]?.hint;
  assert.match(hint ?? "", /\[perform reveal who=/u);
});
