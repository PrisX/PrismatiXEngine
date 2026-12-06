import assert from "node:assert/strict";
import test from "node:test";

import {parseStory, validateStoryLocalizationStructure} from "../src/index.js";

test("localized Stories may reflow dialogue while preserving control structure", () => {
  const reference = parseStory(`*start\n@yuki\n早安。\n[jump target=end]\n*end\n`, "Story/zh-TW/scene.pxstory");
  const localized = parseStory(`*start\n@yuki\nGood morning.\nHow are you?\n[jump target=end]\n*end\n`, "Story/en-US/scene.pxstory");
  assert.deepEqual(validateStoryLocalizationStructure(reference, localized), []);
});

test("localized Stories reject missing labels and changed branch targets", () => {
  const reference = parseStory(`*start\n[choice text="A" goto=end]\n[choice.wait]\n*end\n`, "Story/zh-TW/scene.pxstory");
  const localized = parseStory(`*start\n[choice text="A" goto=other]\n[choice.wait]\n*other\n`, "Story/en-US/scene.pxstory");
  const diagnostics = validateStoryLocalizationStructure(reference, localized);
  assert.ok(diagnostics.some((item) => item.code === "PXLOC1002"));
});

test("localized Stories compare the labels lines go to, however they are written", () => {
  const reference = parseStory(`*start
[jump end]
[call aside]
[choice]
- A -> end
[endchoice]
*aside
[return]
*end
`,
    "Story/zh-TW/scene.pxstory");
  const same = parseStory(`*start
[jump target=end]
[call target=aside]
[choice text="B" goto=end]
*aside
[return]
*end
`,
    "Story/en-US/scene.pxstory");
  assert.deepEqual(validateStoryLocalizationStructure(reference, same), []);
  const elsewhere = parseStory(`*start
[jump aside]
[call aside]
[choice]
- A -> end
[endchoice]
*aside
[return]
*end
`,
    "Story/en-US/scene.pxstory");
  assert.deepEqual(validateStoryLocalizationStructure(reference, elsewhere).map((item) => [item.code, item.details]),
    [["PXLOC1002", "at structural node 1: expected jump:end, received jump:aside"]]);
});
