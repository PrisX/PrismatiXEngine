import assert from "node:assert/strict";
import test from "node:test";
import {storyCommandSchema} from "../src/index.js";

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

test("values the Studio has no words for stay unlabelled, not invented", () => {
  const unlabelled = new Set<string>();
  for (const entry of schema.filter((item) => !item.hidden))
    for (const parameter of entry.parameters)
      if (parameter.kind.type === "enum" || parameter.kind.type === "position")
        for (const value of parameter.kind.values)
          if (parameter.kind.labels?.[value] === undefined) unlabelled.add(value);
  // Transition styles and [act] actions are written as they are.
  const actions = ["hop", "jump", "startle", "yawn", "bow", "nod", "nods", "tremble", "shake-head", "sway", "float",
    "wiggle", "dip", "lift", "nudge-right", "nudge-left", "bob", "waver", "stop", "hide"];
  for (const value of unlabelled)
    assert.ok(/^(dissolve|fade|pixellate|wipe|(slide|push|wipe)-(left|right|up|down)|disabled)$/u.test(value) ||
      actions.includes(value), value);
  assert.ok(!unlabelled.has("left") && !unlabelled.has("on") && !unlabelled.has("evening"));
});
