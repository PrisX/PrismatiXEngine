import assert from "node:assert/strict";
import test from "node:test";

import {scaleUiDocument} from "../src/project/scale-ui.js";

const screen = {
  format: "PrismatiXUIScene", width: 1920, height: 1080,
  nodes: [
    {name: "Root", layout: {x: 0, y: 0, width: 1920, height: 1080, margin: 0}, appearance: {}, runtimeProperties: {}},
    {name: "Rule", layout: {x: 96, y: 124, width: 1728, height: 1}, appearance: {borderWidth: 1, cornerRadius: 12},
      runtimeProperties: {}},
    {name: "Title", layout: {x: 980, y: 192, width: 844, height: 64},
      appearance: {shadowBlur: 9, shadowOffsetY: 3},
      runtimeProperties: {fontSize: 46, letterSpacing: 3, lineHeight: 1.6, contentPadding: [30, 0, 60, 0],
        itemExtent: {type: "vec2", x: 300, y: 60}}},
  ],
};

test("an extension's screen is scaled to the game's resolution like the stock screens", () => {
  const scaled = scaleUiDocument(screen, 1280, 720) as typeof screen;
  assert.equal(scaled.width, 1280);
  assert.equal(scaled.height, 720);
  assert.deepEqual(scaled.nodes[0]!.layout, {x: 0, y: 0, width: 1280, height: 720, margin: 0});
  const rule = scaled.nodes[1]!;
  assert.deepEqual(rule.layout, {x: 64, y: 82.667, width: 1152, height: 1}, "a hairline stays a pixel");
  assert.deepEqual(rule.appearance, {borderWidth: 1, cornerRadius: 8});
  const title = scaled.nodes[2]!;
  assert.deepEqual(title.runtimeProperties, {fontSize: 31, letterSpacing: 2, lineHeight: 1.6,
    contentPadding: [20, 0, 40, 0], itemExtent: {type: "vec2", x: 200, y: 40}});
  assert.deepEqual(title.appearance, {shadowBlur: 6, shadowOffsetY: 2});
  assert.equal(screen.nodes[2]!.runtimeProperties.fontSize, 46, "the source document is left as it was");
});

test("a screen already at the game's resolution is left alone", () => {
  assert.equal(scaleUiDocument(screen, 1920, 1080), screen);
  const sizeless = {format: "PrismatiXUIScene", nodes: []};
  assert.equal(scaleUiDocument(sizeless, 1280, 720), sizeless, "a document without a size is not guessed at");
});
