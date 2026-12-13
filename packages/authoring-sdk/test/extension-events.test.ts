// Packs that work together declare the events they emit and hear; a build
// warns when one hears an event no extension of the project emits.
import assert from "node:assert/strict";
import test from "node:test";

import {extensionEventWarnings} from "../src/project-lints.js";
import {validateDocument} from "../src/index.js";
import type {ExtensionManifest} from "../src/index.js";

const base = {format: "PrismatiXExtension", schemaRevision: 1, version: "1.0.0", requiredEngineVersion: ">=0.1.0 <0.2.0",
  language: "javascript", entry: "main.js", capabilities: ["runtime"], commands: [], actions: []} as const;

test("events.provides and consumes validate and are checked across the project", () => {
  const inventory: ExtensionManifest = {...base, id: "inv", events: {provides: [{name: "inventory.give",
    description: "Gives the player an item", payload: {type: "object", properties: {item: {type: "string"}}, required: ["item"]}}]}};
  const roam: ExtensionManifest = {...base, id: "roam", events: {consumes: [{name: "inventory.give"},
    {name: "achievement.unlocked", optional: true}, {name: "calendar.dayEnded"}]}};
  for (const manifest of [inventory, roam])
    assert.equal(validateDocument("extension", manifest).valid, true, JSON.stringify(validateDocument("extension", manifest).diagnostics));
  const warnings = extensionEventWarnings([["Extensions/inv.pxextension", inventory], ["Extensions/roam.pxextension", roam]]);
  assert.deepEqual(warnings.map((item) => [item.code, item.path, item.message]), [["PXBUILD1144", "Extensions/roam.pxextension",
    "roam listens to calendar.dayEnded, which no extension of this project provides"]]);
  assert.equal(validateDocument("extension", {...base, id: "bad", events: {provides: [{name: "nodot"}]}}).valid, false);
});
