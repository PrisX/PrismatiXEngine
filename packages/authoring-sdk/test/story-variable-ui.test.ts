// Story variables as screen data: the paths a screen binds, and validate
// checking a vars. binding against the declared variables.
import assert from "node:assert/strict";
import test from "node:test";

import {storyVariableUiPaths, textTemplatePlaceholders, validateDocument, validatePlayerUiContract} from "../src/index.js";

const variables = [{name: "gold", type: "integer"}, {name: "trust", type: "number"}, {name: "met", type: "boolean"},
  {name: "hero", type: "string"}, {name: "bag", type: "list"}];

test("each variable gives the paths and types a control binds", () => {
  assert.deepEqual(storyVariableUiPaths(variables), [
    {path: "vars.gold", type: "number"}, {path: "vars.gold.text", type: "string"},
    {path: "vars.trust", type: "number"}, {path: "vars.trust.text", type: "string"},
    {path: "vars.met", type: "boolean"}, {path: "vars.met.text", type: "string"},
    {path: "vars.hero", type: "string"}, {path: "vars.hero.empty", type: "boolean"}, {path: "vars.hero.text", type: "string"},
    {path: "vars.bag.items", type: "array"}, {path: "vars.bag.count", type: "integer"},
    {path: "vars.bag.empty", type: "boolean"}, {path: "vars.bag.text", type: "string"}]);
});

test("a binding to a variable the game does not declare is an error naming the closest", () => {
  const document = {nodes: [{id: "a", name: "Gold", bindings: {text: {path: "vars.gold.txt"}}},
    {id: "b", name: "Bar", bindings: {value: {path: "vars.trust"}}},
    {id: "c", name: "Bag", itemSource: {path: "vars.bags.items"}}]};
  const diagnostics = validatePlayerUiContract({uiEntryPoints: {hud: "Content/UI/HUD.tsx"}, storyVariables: variables},
    new Map([["Content/UI/HUD.pxui", document]]));
  assert.deepEqual(diagnostics.filter((item) => item.code === "PXBUILD1100").map((item) => item.message), [
    "The Player publishes no UI data at vars.gold.txt; did you mean vars.gold.text?",
    "The Player publishes no UI collection at vars.bags.items"]);
});

test("a variable named in any language binds by its own name", () => {
  const document = {nodes: [{id: "a", name: "Study", bindings: {text: {path: "vars.學力.text"}}}]};
  const diagnostics = validatePlayerUiContract({uiEntryPoints: {hud: "Content/UI/HUD.tsx"},
    storyVariables: [{name: "學力", type: "integer"}]}, new Map([["Content/UI/HUD.pxui", document]]));
  assert.deepEqual(diagnostics.filter((item) => item.code === "PXBUILD1100"), []);
  // The UI contract's binding path pattern takes the name too.
  const project = {format: "PrismatiXProject", schemaRevision: 1, settings: {"player.uiData": {"體力": 3}}};
  const checked = validateDocument("project", project);
  assert.ok(!checked.diagnostics.some((item) => String(item.message).includes("player.uiData")), JSON.stringify(checked.diagnostics));
});

test("a number with a range has a share of it and its ends to bind", () => {
  assert.deepEqual(storyVariableUiPaths([{name: "hp", type: "integer", minimum: 0, maximum: 100}]).map(({path}) => path),
    ["vars.hp", "vars.hp.text", "vars.hp.percent", "vars.hp.minimum", "vars.hp.maximum"]);
  const document = {nodes: [{id: "a", name: "Meter", bindings: {value: {path: "vars.hp.percent"}}},
    {id: "b", name: "Other", bindings: {value: {path: "vars.gold.percent"}}}]};
  const diagnostics = validatePlayerUiContract({uiEntryPoints: {hud: "Content/UI/HUD.tsx"},
    storyVariables: [{name: "hp", type: "integer", minimum: 0, maximum: 100}, {name: "gold", type: "integer"}]},
    new Map([["Content/UI/HUD.pxui", document]]));
  assert.deepEqual(diagnostics.filter((item) => item.code === "PXBUILD1100").map((item) => item.details),
    ["nodes[1].bindings.value:vars.gold.percent"], "a number without a range has no percent");
});

test("a template's placeholders are checked like bindings", () => {
  assert.deepEqual(textTemplatePlaceholders("日期：{日期} {gold:,.2} {{x}} {vars.hp.percent:.0%} {w=300}").map(({path}) => path),
    ["vars.日期.text", "vars.gold", "vars.hp.percent"], "{w=300} is not a placeholder");
  const document = {nodes: [{id: "a", name: "Date", bindings: {text: {template: "日期：{日期} {gold:,}"}}},
    {id: "b", name: "Bad", bindings: {text: {template: "{golds} G"}}}]};
  const diagnostics = validatePlayerUiContract({uiEntryPoints: {hud: "Content/UI/HUD.tsx"},
    storyVariables: [{name: "日期", type: "string"}, {name: "gold", type: "integer"}]},
    new Map([["Content/UI/HUD.pxui", document]]));
  assert.deepEqual(diagnostics.filter((item) => item.code === "PXBUILD1100").map((item) => item.details),
    ["nodes[1].bindings.text.template:vars.golds.text"]);
});

test("a comparison takes numbers; a number alone on visible or enabled says to compare it", () => {
  const document = {nodes: [
    {id: "a", name: "Buy", bindings: {visible: {path: "vars.gold", compare: {op: ">", value: 0}},
      enabled: {path: "vars.gold", compare: {op: ">=", path: "vars.trust"}}}},
    {id: "b", name: "Bad", bindings: {visible: {path: "vars.hero", compare: {op: "==", value: 1}}}},
    {id: "c", name: "Missing", bindings: {visible: {path: "vars.gold", compare: {op: "<", path: "vars.prise"}}}},
    {id: "d", name: "Bare", bindings: {visible: {path: "vars.gold"}, enabled: {path: "vars.met"}}}]};
  const diagnostics = validatePlayerUiContract({uiEntryPoints: {hud: "Content/UI/HUD.tsx"}, storyVariables: variables},
    new Map([["Content/UI/HUD.pxui", document]]));
  assert.deepEqual(diagnostics.filter((item) => ["PXBUILD1100", "PXBUILD1109", "PXBUILD2109"].includes(item.code))
    .map((item) => `${item.code} ${item.details}: ${item.message}`), [
    "PXBUILD1109 nodes[1].bindings.visible:vars.hero: A comparison needs numbers, but vars.hero is string",
    "PXBUILD1100 nodes[2].bindings.visible.compare:vars.prise: The Player publishes no UI data at vars.prise; did you mean vars.trust?",
    "PXBUILD2109 nodes[3].bindings.visible:vars.gold: vars.gold is a number and visible takes true or false, so it is left unbound; " +
      "compare it, e.g. vars.gold > 0"]);
});
