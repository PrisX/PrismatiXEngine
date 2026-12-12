import assert from "node:assert/strict";
import {cp, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

import {collectStoryMacros, createStoryMacroLibrary, parseStory, storyCommandSchema} from "@prisx/prismatix-authoring-sdk";

import {compileLoaded, loadProject} from "../src/project/load.js";

// docs/examples/custom-commands, the example of your own commands (shared
// typed macros) and a subroutine the Story reference and the Story debugger
// docs point to, compiles on the Starter sample it is written for; an editor
// sees its commands as blocks, and its source map says which command lines
// each operation runs in.
const repository = resolve("../..");
const example = join(repository, "docs", "examples", "custom-commands");

test("the custom commands example compiles on the Starter sample", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-custom-commands-"));
  try {
    await cp(join(repository, "Samples", "Starter"), root, {recursive: true});
    await rm(join(root, "Story", "main.pxstory.pxids.json"), {force: true});
    for (const name of ["main.pxstory", "_commands.pxstory"])
      await writeFile(join(root, "Story", name), await readFile(join(example, name), "utf8"));
    const manifestPath = join(root, "prismatix.json");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    await writeFile(manifestPath, JSON.stringify({...manifest, storyMacros: ["Story/_commands.pxstory"]}, null, 2));
    const loaded = await loadProject(root);
    const result = await compileLoaded(loaded, undefined, undefined, undefined, undefined, undefined, undefined,
      false, true);
    assert.deepEqual(result.diagnostics.filter((item) => item.severity === "error"), []);
    assert.equal(result.valid, true);
    const frames = (result.artifact?.sourceMap?.mappings ?? []).flatMap((mapping) => mapping.macroFrames ?? []);
    assert.ok(frames.some((frame) => frame.name === "角色登場" && frame.sourceUri === "Story/_commands.pxstory"),
      JSON.stringify(frames.slice(0, 3)));
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("an editor shows the example's commands with the labels written above them", async () => {
  const shared = createStoryMacroLibrary([{path: "Story/_commands.pxstory",
    source: await readFile(join(example, "_commands.pxstory"), "utf8")}]);
  assert.deepEqual(shared.diagnostics, []);
  const story = parseStory(await readFile(join(example, "main.pxstory"), "utf8"), "Story/main.pxstory");
  const schema = storyCommandSchema([], {macros: collectStoryMacros(story, {storyMacros: shared.library})});
  const enter = schema.find((command) => command.name === "角色登場")!;
  assert.equal(enter.description, "角色登場：角色從畫面左邊走到位置上，說一句開場白");
  assert.equal(enter.labels?.en, "Character enters");
  assert.deepEqual(enter.parameters.map((parameter) => [parameter.name, parameter.kind.type, parameter.description]),
    [["誰", "character", "登場的角色"], ["位置", "position", "站到哪裡"], ["台詞", "text", "登場時說的話"]]);
});
