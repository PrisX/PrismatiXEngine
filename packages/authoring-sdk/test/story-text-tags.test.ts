// Text tags that move or fade glyphs: the engine's [wave] and [shake] and an
// extension's own, declared in its manifest's textTags, checked when the
// Story and the manifest are built.
import assert from "node:assert/strict";
import test from "node:test";

import {builtinTextTags, checkTextTagExpression, compileStory, parseStory, storyCommandTextTagNames, textTagDeclarations,
  textTagProblems,
  validateDocument} from "../src/index.js";
import type {ExtensionManifest} from "../src/index.js";

const fx: ExtensionManifest = {
  format: "PrismatiXExtension", schemaRevision: 1, id: "fx", version: "1.0.0",
  requiredEngineVersion: ">=0.1.0 <0.2.0", language: "javascript", entry: "main.js",
  capabilities: ["runtime"], commands: [], actions: [],
  textTags: [{name: "bounce", description: "Glyphs hop one after another",
    parameters: [{name: "height", default: 8, range: {minimum: 0, maximum: 40}}],
    y: "-height * abs(sin(2 * pi * t - i * 0.4))", alpha: "clamp(t * 4 - i * 0.2, 0, 1)"}],
};

const compile = (source: string, extensions: readonly ExtensionManifest[] = [fx]) =>
  compileStory(parseStory(source, "Story/main.pxstory"), {documentId: "tags", extensions});
const findings = (compiled: ReturnType<typeof compile>) =>
  compiled.diagnostics.map((item) => `${item.severity}:${item.code}`);

test("the engine's own text tags are declared the way an extension declares one", () => {
  assert.deepEqual(builtinTextTags.map((tag) => tag.name), ["wave", "shake"]);
  for (const tag of builtinTextTags) assert.deepEqual(textTagProblems([{...tag, name: `my-${tag.name}`}]), []);
  assert.deepEqual(textTagDeclarations([fx]).map((tag) => tag.name), ["wave", "shake", "bounce"]);
});

test("a line may open with any text tag closed on it; [shake]text says how to write that", () => {
  const kindsOf = (source: string) => parseStory(source, "Story/main.pxstory").nodes.map((node) => node.kind);
  assert.deepEqual(kindsOf("[shake]Earthquake![/shake]\n"), kindsOf("Earthquake!\n"), "the engine's [shake] tag");
  assert.deepEqual(kindsOf("[bounce amp=3]hop![/bounce] she said.\n"), kindsOf("hop!\n"), "an extension's tag");
  assert.deepEqual(kindsOf("[shake]\n"), kindsOf("[shake 300ms]\n"), "[shake] alone is the command");
  const compiled = compile("[shake]Earthquake![/shake] Run!\n");
  assert.deepEqual(compiled.diagnostics.filter((item) => item.severity === "error"), []);
  const opened = parseStory("[shake]Earthquake!\n", "Story/main.pxstory").diagnostics.map((item) => item.message).join(" ");
  assert.match(opened, /close it on the same line \(\[shake\]\.\.\.\[\/shake\]\)/u);
  assert.ok(storyCommandTextTagNames.every((name) => builtinTextTags.some((tag) => tag.name === name)));
  const clash = validateDocument("extension", {...fx, textTags: [{name: "bg", y: "1"}]});
  assert.ok(clash.diagnostics.some((item) => item.code === "PXSDKSEM1143" && item.message.includes("[bg] is also a Story command")),
    JSON.stringify(clash.diagnostics));
});

test("a manifest's text tags validate, and a bad one is reported where it is", () => {
  assert.equal(validateDocument("extension", fx).valid, true, JSON.stringify(validateDocument("extension", fx).diagnostics));
  const bad: ExtensionManifest = {...fx, textTags: [
    {name: "wave", y: "1"},
    {name: "b"},
    {name: "drift", parameters: [{name: "t"}], x: "speed * t"},
  ]};
  const result = validateDocument("extension", bad);
  assert.equal(result.valid, false);
  const details = result.diagnostics.map((item) => `${item.code} ${item.details ?? ""}`);
  assert.ok(details.includes("PXSDKSEM1143 /textTags/0/name"), details.join("\n"));
  assert.ok(details.includes("PXSDKSEM1143 /textTags/1/name"), details.join("\n"));
  assert.ok(details.includes("PXSDKSEM1143 /textTags/2/parameters/0/name"), details.join("\n"));
  assert.ok(details.includes("PXSDKSEM1143 /textTags/2/x"), details.join("\n"));
  assert.equal(checkTextTagExpression("clamp(t, 0)", []), "clamp takes 3 arguments at character 12");
  assert.equal(checkTextTagExpression("-amp * sin(2 * pi * t - i * spread)", ["amp", "spread"]), undefined);
});

test("a Story line may use a declared text tag with its parameters", () => {
  const ok = compile("Hello [wave]there[/wave], [bounce height=12]friend[/bounce] [shake amp=3]![/shake]\n");
  assert.deepEqual(findings(ok), [], JSON.stringify(ok.diagnostics));
  const line = ok.runtimeIr!.operations.find((operation) => operation.kind === "narration")!;
  assert.match(line.text, /\[bounce height=12\]friend\[\/bounce\]/u);
  assert.deepEqual(findings(compile("A [bounce speed=2]x[/bounce]\n")), ["error:PXSTORY1214"]);
  assert.deepEqual(findings(compile("A [wave amp=big]x[/wave]\n")), ["error:PXSTORY1214"]);
  // Without the extension, [bounce] is not a tag the Player knows.
  assert.deepEqual(findings(compile("A [bounce]x[/bounce]\n", [])), ["warning:PXSTORY1180", "warning:PXSTORY1180"]);
  assert.deepEqual(findings(compile("A [wave]x\n")), ["warning:PXSTORY1182"]);
  // The engine's tags may open a line, as [b] may: it is prose, not a command.
  assert.deepEqual(findings(compile("[wave]Hey[/wave] there.\n")), []);
  assert.deepEqual(findings(compile("[choice]\n- [wave]Go[/wave]\n[endchoice]\n")).filter((item) => item.endsWith("1197")),
    ["error:PXSTORY1197"]);
});
