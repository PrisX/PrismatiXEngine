import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory, storyCameraMoves, storyDepthNames} from "../src/index.js";
import type {CharacterDocument} from "../src/index.js";

const kei: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1, id: "00000000-0000-4000-8000-000000000001",
  displayName: "Kei", aliases: ["kei"], expressions: [],
};

function compile(source: string) {
  return compileStory(parseStory(`${source}\n`, "Story/camera.pxstory"), {documentId: "camera", characters: [kei]});
}

function operation(source: string) {
  const result = compile(source);
  assert.equal(result.valid, true, `${source}: ${JSON.stringify(result.diagnostics)}`);
  return result.runtimeIr!.operations.at(-1)!;
}

function code(source: string): string | undefined {
  return compile(source).diagnostics.find((diagnostic) => diagnostic.severity === "error")?.code;
}

test("[camera] plays a named move read aloud: push-in towards someone, rack-focus onto the background", () => {
  assert.deepEqual(operation("[camera push-in kei]").arguments, {move: "push-in", target: kei.id});
  assert.deepEqual(operation("[camera rack-focus bg duration=1.2s wait=false]").arguments,
    {move: "rack-focus", target: "$bg", duration: "1.2s", wait: "false"});
  assert.deepEqual(operation("[camera rack-focus image=sign]").arguments, {move: "rack-focus", target: "sign"});
  // Who and how long follow the move's name in either order.
  assert.deepEqual(operation("[camera rack-focus bg 1s]").arguments, {move: "rack-focus", target: "$bg", duration: "1s"});
  assert.deepEqual(operation("[camera pan-left 2s]").arguments, {move: "pan-left", duration: "2s"});
  assert.deepEqual(operation("[camera push-in 800ms bg]").arguments, {move: "push-in", target: "$bg", duration: "800ms"});
  assert.deepEqual(operation("[camera pan-left amount=0.5 duration=2s ease=inOutSine]").arguments,
    {move: "pan-left", amount: "0.5", duration: "2s", ease: "inOutSine"});
  for (const move of storyCameraMoves.filter((name) => name !== "rack-focus"))
    assert.equal(operation(`[camera ${move}]`).arguments.move, move);
  // Any other word is still a camera preset.
  assert.deepEqual(operation("[camera pan]").arguments, {value: "pan"});
});

test("[camera] moves by values: roll, focus by depth or by who, depth of field and sway", () => {
  assert.deepEqual(operation("[camera zoom=1.2 rotate=-3 focus=far blur=0.6 sway=0.3 duration=800ms]").arguments,
    {zoom: "1.2", rotate: "-3", focus: "3", blur: "0.6", sway: "0.3", duration: "800ms"});
  assert.deepEqual(operation("[camera focus=kei blur=1]").arguments, {target: kei.id, blur: "1"});
  assert.deepEqual(operation("[camera focus=-0.3]").arguments, {focus: "-0.3"});
  assert.deepEqual(operation("[camera image=sign blur=0.5]").arguments, {target: "sign", blur: "0.5"});
});

test("[depth] places who it names by name or number, at once or over a time", () => {
  assert.deepEqual(operation("[depth bg far]").arguments, {mode: "depth", target: "$bg", value: String(storyDepthNames.far)});
  assert.deepEqual(operation("[depth kei near 600ms]").arguments,
    {mode: "depth", target: kei.id, value: "-0.3", duration: "600ms"});
  assert.deepEqual(operation("[depth image=sign 2 wait=false]").arguments,
    {mode: "depth", target: "sign", value: "2", wait: "false"});
  assert.equal(operation("[depth particles back]").arguments.target, "$particles");
  assert.equal(operation("[depth particles-front near]").arguments.target, "$particles.front");
});

test("bad camera and depth values say what is wrong and what to write", () => {
  const cases: readonly (readonly [string, string])[] = [
    ["[camera move=dolly]", "PXSTORY1444"],
    ["[camera push-in amount=9]", "PXSTORY1445"],
    ["[camera rack-focus]", "PXSTORY1446"],
    ["[camera pan-left 1s 2s]", "PXSTORY1446"],
    ["[camera push-in bg 1s duration=2s]", "PXSTORY1446"],
    ["[camera push-in kei image=sign]", "PXSTORY1446"],
    ["[camera zoom=1.2 target=kei]", "PXSTORY1446"],
    ["[camera rotate=400]", "PXSTORY1447"],
    ["[camera blur=2]", "PXSTORY1447"],
    ["[camera push-in zoom=2]", "PXSTORY1455"],
    ["[camera shake zoom=2]", "PXSTORY1455"],
    ["[camera 300ms zoom=1.2 duration=1s]", "PXSTORY1446"],
    ["[camera push-in nobody]", "PXSTORY1113"],
    ["[depth far]", "PXSTORY1448"],
    ["[depth]", "PXSTORY1448"],
    ["[depth bg -2]", "PXSTORY1449"],
    ["[depth bg deep]", "PXSTORY1449"],
    ["[depth bg far wait=maybe]", "PXSTORY1223"],
  ];
  for (const [source, expected] of cases) {
    assert.equal(code(source), expected, source);
    const diagnostic = compile(source).diagnostics.find((item) => item.severity === "error")!;
    assert.ok((diagnostic.hint ?? "").length > 0, `${source} has a hint`);
    assert.doesNotMatch(`${diagnostic.message} ${diagnostic.hint}`, /motion/u, `${source} is not about [motion]`);
    assert.doesNotMatch(diagnostic.message, /\$bg|\$particles|00000000-/u, `${source} shows no raw id`);
  }
});

test("a bare time in a camera line is how long, as after a move", () => {
  assert.deepEqual(operation("[camera 300ms zoom=1.2]").arguments, {zoom: "1.2", duration: "300ms"});
  assert.deepEqual(operation("[camera zoom=1.2 rotate=-2 1.5s]").arguments, {zoom: "1.2", rotate: "-2", duration: "1.5s"});
  assert.deepEqual(operation("[camera push-in 300ms]").arguments, {move: "push-in", duration: "300ms"});
});
