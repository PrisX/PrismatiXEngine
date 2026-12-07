import assert from "node:assert/strict";
import {cp, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

import {compileLoaded, loadProject} from "../src/project/load.js";

// docs/examples/stage-direction.pxstory, the example of automatic direction
// and stage dressing the Story reference points to, compiles against the
// Starter sample it is written for, so it never drifts from the language.
const repository = resolve("../..");

test("the stage direction example compiles on the Starter sample", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-stage-direction-"));
  try {
    await cp(join(repository, "Samples", "Starter"), root, {recursive: true});
    await writeFile(join(root, "Story", "main.pxstory"),
      await readFile(join(repository, "docs", "examples", "stage-direction.pxstory"), "utf8"));
    await rm(join(root, "Story", "main.pxstory.pxids.json"), {force: true});
    const loaded = await loadProject(root);
    const result = await compileLoaded(loaded, undefined, undefined, undefined, undefined, undefined, undefined,
      false, true);
    const errors = result.diagnostics.filter((item) => item.severity === "error");
    assert.deepEqual(errors, []);
    assert.equal(result.valid, true);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
