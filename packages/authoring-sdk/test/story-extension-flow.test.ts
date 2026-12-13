// Story flow through extension commands: `[command ... -> name]` stores what
// the handler returns, and a label parameter (editorHint "target") names a
// label of the Story, checked when the Story is built.
import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, extensionTypeDeclarations, parseStory} from "../src/index.js";
import type {ExtensionManifest} from "../src/index.js";

const inventory: ExtensionManifest = {
  format: "PrismatiXExtension", schemaRevision: 1, id: "inv", version: "1.0.0",
  requiredEngineVersion: ">=0.1.0 <0.2.0", language: "javascript", entry: "main.js",
  capabilities: ["runtime", "ui"],
  commands: [
    {id: "inv.present", await: true, rollback: "boundary", result: "string",
      parameters: [{name: "prompt", type: "string", default: "Which?"}]},
    {id: "inv.count", rollback: "boundary", result: "integer", parameters: []},
    {id: "inv.open", rollback: "transient", parameters: []},
    {id: "map.go", rollback: "boundary",
      parameters: [{name: "place", type: "string", required: true, editorHint: "target"}]},
  ],
  actions: [],
};

const compile = (source: string) => compileStory(parseStory(source, "Story/main.pxstory"),
  {documentId: "flow", extensions: [inventory]});
const codes = (compiled: ReturnType<typeof compile>) =>
  compiled.diagnostics.filter((item) => item.severity === "error").map((item) => item.code);

test("[command -> name] stores the handler's result in a typed variable", () => {
  const compiled = compile([
    "[var presented=\"\"]",
    "[var held=0]",
    "*start",
    "[inv.present prompt=\"Show what?\" -> presented]",
    "[inv.count -> held]",
    "[end]",
  ].join("\n"));
  assert.deepEqual(codes(compiled), [], JSON.stringify(compiled.diagnostics));
  const custom = compiled.runtimeIr!.operations.filter((operation) => operation.kind === "customNode");
  assert.deepEqual(custom.map((operation) => [operation.arguments.result, operation.arguments.resultType,
    operation.arguments.resultScope]), [["presented", "string", "session"], ["held", "integer", "session"]]);
  // The arrow and its variable are not arguments of the handler.
  assert.deepEqual(JSON.parse(custom[0]!.arguments.value!), {prompt: "Show what?"});
});

test("a result needs a declared result type, a known variable and a matching type", () => {
  const header = "[var presented=\"\"]\n[var held=0]\n*start\n";
  assert.deepEqual(codes(compile(`${header}[inv.open -> presented]\n`)), ["PXSTORY1208"]);
  assert.deepEqual(codes(compile(`${header}[inv.present ->]\n`)), ["PXSTORY1207"]);
  assert.deepEqual(codes(compile(`${header}[inv.present -> nothing]\n`)), ["PXSTORY1122"]);
  assert.deepEqual(codes(compile(`${header}[inv.present -> held]\n`)), ["PXSTORY1123"]);
  // A number variable takes an integer result.
  assert.deepEqual(codes(compile(`[var ratio=0.5]\n*start\n[inv.count -> ratio]\n`)), []);
});

test("a label parameter must name a label of the Story", () => {
  const ok = compile("*start\n[map.go place=garden]\n*garden\nHere.\n");
  assert.deepEqual(codes(ok), [], JSON.stringify(ok.diagnostics));
  const custom = ok.runtimeIr!.operations.find((operation) => operation.kind === "customNode")!;
  assert.deepEqual(JSON.parse(custom.arguments.value!), {place: "garden"});
  const missing = compile("*start\n[map.go place=gardn]\n*garden\nHere.\n");
  assert.deepEqual(codes(missing), ["PXSTORY1209"]);
  assert.match(String(missing.diagnostics.find((item) => item.code === "PXSTORY1209")?.hint), /garden/u);
});

test("generated handler types carry the declared result type", () => {
  const declarations = extensionTypeDeclarations(inventory, "inv.pxextension");
  const entry = (id: string) => declarations.slice(declarations.indexOf(`"${id}": {`),
    declarations.indexOf("\n    };\n", declarations.indexOf(`"${id}": {`)));
  assert.match(entry("inv.present"), /\n {6}readonly result: string;$/u);
  assert.match(entry("inv.count"), /\n {6}readonly result: number;$/u);
  assert.doesNotMatch(entry("inv.open"), /readonly result/u);
});
