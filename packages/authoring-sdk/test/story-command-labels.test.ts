import assert from "node:assert/strict";
import test from "node:test";
import {storyActorActions, storyCommandSchema, storyLineOptions, storyTransitionStyles} from "../src/index.js";
import type {StoryLabels} from "../src/index.js";

const schema = storyCommandSchema();
const command = (name: string) => {
  const found = schema.find((entry) => entry.name === name);
  assert.ok(found, name);
  return found;
};

test("every built-in command and argument has its editor labels in four languages", () => {
  for (const entry of schema.filter((item) => !item.hidden)) {
    assert.ok(entry.labels?.["zh-TW"], `${entry.name} has a zh-TW label`);
    assert.ok(entry.labels?.["zh-CN"] && entry.labels.ja && entry.labels.en, `${entry.name} has zh-CN, ja and en labels`);
    for (const parameter of entry.parameters)
      assert.ok(parameter.labels?.["zh-TW"], `${entry.name} ${parameter.name} has a zh-TW label`);
  }
  // The words authors already see in the Studio, verbatim.
  assert.deepEqual(command("bg").labels, {"zh-TW": "背景", "zh-CN": "背景", ja: "背景", en: "Background"});
  assert.deepEqual(command("show").labels, {"zh-TW": "顯示角色", "zh-CN": "显示立绘", ja: "立ち絵を表示", en: "Show character"});
  const duration = command("bg").parameters.find((parameter) => parameter.name === "duration")!;
  assert.equal(duration.labels?.["zh-TW"], "時間");
  assert.equal(duration.labels?.["zh-CN"], "时长");
  const position = command("show").parameters.find((parameter) => parameter.name === "position")!;
  assert.ok(position.kind.type === "position" && position.kind.labels?.left?.["zh-TW"] === "左");
  const mode = command("direction").parameters.find((parameter) => parameter.name === "mode")!;
  assert.ok(mode.kind.type === "enum");
  assert.deepEqual(mode.kind.labels?.on, {"zh-TW": "開", "zh-CN": "开", ja: "オン", en: "On"});
});

test("the newest commands keep their own Traditional Chinese and gain the other languages", () => {
  for (const [name, label] of [["tone", "色調"], ["particles", "粒子"], ["mask", "遮罩"], ["letterbox", "遮幅"],
    ["curtain", "布幕"], ["caption", "字幕"], ["direction", "自動演出"]] as const) {
    const labels = command(name).labels!;
    assert.equal(labels["zh-TW"], label, name);
    assert.ok(labels["zh-CN"] && labels.ja && labels.en, `${name} in every language`);
  }
  const at = command("caption").parameters.find((parameter) => parameter.name === "at")!;
  assert.ok(at.kind.type === "enum" && at.kind.labels?.["top-left"]?.["zh-TW"] === "左上" &&
    at.kind.labels["top-left"].ja !== undefined);
});

test("transition styles and character actions have labels in four languages", () => {
  const four = (labels: StoryLabels | undefined, what: string) =>
    assert.ok(labels?.["zh-TW"] && labels["zh-CN"] && labels.ja && labels.en, what);
  for (const name of ["bg", "show", "hide", "face", "transition", "transition.default"]) {
    const style = command(name).parameters.find((parameter) => parameter.name === "transition" || parameter.name === "style")!;
    assert.ok(style.kind.type === "enum", name);
    for (const value of storyTransitionStyles) four(style.kind.labels?.[value], `${name} ${value}`);
  }
  const transition = command("transition").parameters.find((parameter) => parameter.name === "style")!;
  assert.ok(transition.kind.type === "enum");
  assert.deepEqual(transition.kind.labels?.dissolve, {"zh-TW": "溶解", "zh-CN": "溶解", ja: "ディゾルブ", en: "Dissolve"});
  assert.equal(transition.kind.labels?.fade?.["zh-TW"], "淡入淡出");
  assert.equal(transition.kind.labels?.["slide-left"]?.["zh-TW"], "向左滑入");
  const preset = command("act").parameters.find((parameter) => parameter.name === "preset")!;
  assert.ok(preset.kind.type === "enum");
  for (const action of storyActorActions) four(preset.kind.labels?.[action], `act ${action}`);
  assert.deepEqual(preset.kind.labels?.nod, {"zh-TW": "點頭", "zh-CN": "点头", ja: "うなずく", en: "Nod"});
  // A line's act= names the same actions the same way.
  const line = storyLineOptions.find((option) => option.name === "act")!;
  assert.ok(line.kind.type === "enum");
  assert.deepEqual(line.kind.labels, preset.kind.labels);
});

test("values the Studio has no words for stay unlabelled, not invented", () => {
  const unlabelled = new Set<string>();
  for (const entry of schema.filter((item) => !item.hidden))
    for (const parameter of entry.parameters)
      if (parameter.kind.type === "enum" || parameter.kind.type === "position")
        for (const value of parameter.kind.values)
          if (parameter.kind.labels?.[value] === undefined) unlabelled.add(value);
  // A choice's else= keeps its own words.
  assert.deepEqual([...unlabelled].sort(), ["disabled", "hide"]);
});
