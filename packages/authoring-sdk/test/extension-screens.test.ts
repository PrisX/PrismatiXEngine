// Extensions that bring screens (ui.routes, compiled .pxui in a package) and
// label their commands in the editor languages (labels, descriptions).
import assert from "node:assert/strict";
import test from "node:test";

import {extensionCommandSchema, gameExtensionManifest, storyCommandSchema, validateDocument,
  validateExtensionPackage, writeExtensionPackage} from "../src/index.js";
import type {ExtensionCommand, GameExtensionManifest} from "../src/index.js";

const encoder = new TextEncoder();
const command: ExtensionCommand = {
  id: "map.open", displayName: "Map select", description: "Shows the next choice on a map.",
  labels: {"zh-TW": "地圖選擇", "zh-CN": "地图选择", ja: "マップ選択", en: "Map select"},
  descriptions: {"zh-TW": "接下來的選項顯示在地圖上。", en: "The next choice shows on a map."},
  parameters: [{name: "map", type: "resource", required: true, resourceFilter: "*.map.json",
    labels: {"zh-TW": "地圖", en: "Map"}, descriptions: {ja: "マップファイル"}}],
};
const manifest = {format: "PrismatiXExtension", schemaRevision: 1, language: "javascript", id: "map-select",
  version: "1.0.0", requiredEngineVersion: ">=0.1.0 <0.2.0", entry: "dist/main.js", capabilities: ["runtime", "ui"],
  safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
  commands: [command], actions: [], ui: {routes: {map: "ui/map.pxui"}}};
const screen = {format: "PrismatiXUIScene", schemaRevision: 1, id: "11111111-2222-4333-8444-555555555555", revision: 1,
  name: "Map", width: 1920, height: 1080, rootId: "11111111-2222-4333-8444-555555555556",
  nodes: [{id: "11111111-2222-4333-8444-555555555556", parentId: null, order: 0, kind: "group", runtimeType: "Container",
    name: "MapRoot", visible: true, locked: false,
    layout: {mode: "free", x: 0, y: 0, width: 1920, height: 1080, anchorX: 0, anchorY: 0, anchorRight: 1, anchorBottom: 1,
      pivotX: 0, pivotY: 0, margin: 0, alignment: "fill", sizeRule: "fill"},
    runtimeProperties: {}, bindings: {}}],
  theme: [], behaviorGraph: {nodes: [], links: [], groups: []}, behaviorTriggers: [], visualStateGroups: []};

function packageFiles(screenText: string | undefined, routes: Record<string, string> = {map: "ui/map.pxui"}) {
  return [
    {path: "pxext.json", data: encoder.encode(JSON.stringify({format: "PrismatiXExtensionPackage", formatVersion: 1,
      id: "prisx/map-select", version: "1.0.0", manifest: "map-select.pxextension", license: "MIT"}))},
    {path: "map-select.pxextension", data: encoder.encode(JSON.stringify({...manifest, ui: {routes}}))},
    {path: "dist/main.js", data: encoder.encode("Engine.SetUiData('ext.map.title', '');\n")},
    {path: "README.md", data: encoder.encode("# Map\n")},
    {path: "LICENSE", data: encoder.encode("MIT\n")},
    ...screenText === undefined ? [] : [{path: "ui/map.pxui", data: encoder.encode(screenText)}],
  ];
}

test("a manifest may label commands and parameters per language and bring screens", () => {
  const checked = validateDocument("extension", manifest, "map-select.pxextension");
  assert.equal(checked.valid, true, JSON.stringify(checked.diagnostics));
  const misspelt = validateDocument("extension", {...manifest, commands: [{...command, labels: {fr: "Carte"}}]}, "x.pxextension");
  assert.equal(misspelt.valid, false, "only the editor languages");
  const onStock = validateDocument("extension", {...manifest, ui: {routes: {hud: "ui/Hud.tsx"}}}, "x.pxextension");
  assert.ok(onStock.diagnostics.some((item) => item.code === "PXSDKSEM1142"), "a Player route is refused");
  const notAScreen = validateDocument("extension", {...manifest, ui: {routes: {map: "ui/map.json"}}}, "x.pxextension");
  assert.equal(notAScreen.valid, false, "a route names a .tsx or .pxui");
});

test("the command schema carries an extension's labels and descriptions", () => {
  const schema = extensionCommandSchema(command);
  assert.deepEqual(schema.labels, command.labels);
  assert.deepEqual(schema.descriptions, command.descriptions);
  assert.deepEqual(schema.parameters[0]!.labels, {"zh-TW": "地圖", en: "Map"});
  assert.deepEqual(schema.parameters[0]!.descriptions, {ja: "マップファイル"});
  // Without zh-TW the editors' base label is the English one.
  const english = extensionCommandSchema({...command, labels: {en: "Map select"}});
  assert.equal(english.labels?.["zh-TW"], "Map select");
  assert.ok(storyCommandSchema([command]).some((item) => item.name === "map.open" && item.labels?.ja === "マップ選択"));
});

test("the Player's manifest leaves the screens out; the game build compiles them as routes", () => {
  const game = gameExtensionManifest(manifest as unknown as GameExtensionManifest);
  assert.equal("ui" in game, false);
  assert.equal(game.schemaRevision, 1);
});

test("a package holds each route's compiled screen as ui/<route>.pxui, and nothing else there", async () => {
  const good = await validateExtensionPackage(writeExtensionPackage(packageFiles(JSON.stringify(screen))));
  assert.equal(good.valid, true, JSON.stringify(good.diagnostics));
  const missing = await validateExtensionPackage(writeExtensionPackage(packageFiles(undefined)));
  assert.ok(missing.diagnostics.some((item) => item.code === "PXEXTPKG1010"), "the route's screen must be in the package");
  const broken = await validateExtensionPackage(writeExtensionPackage(packageFiles("{\"format\":\"nope\"}")));
  assert.ok(broken.diagnostics.some((item) => item.code === "PXEXTPKG1011"), "a screen must be a UI document");
  const misplaced = await validateExtensionPackage(writeExtensionPackage(packageFiles(JSON.stringify(screen), {map: "ui/other.pxui"})));
  assert.ok(misplaced.diagnostics.some((item) => item.code === "PXEXTPKG1010"), "a packaged screen is ui/<route>.pxui");
});
