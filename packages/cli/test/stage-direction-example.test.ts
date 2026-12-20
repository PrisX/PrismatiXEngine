import assert from "node:assert/strict";
import {cp, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

import {compileLoaded, loadProject} from "../src/project/load.js";

// docs/examples/stage-direction.pxstory and camera-depth.pxstory, the
// examples the Story reference points to, compile against the Starter sample
// they are written for, so they never drift from the language.
const repository = resolve("../..");

for (const example of ["stage-direction", "camera-depth"])
  test(`the ${example} example compiles on the Starter sample`, async () => {
    const root = await mkdtemp(join(tmpdir(), `prismatix-${example}-`));
    try {
      await cp(join(repository, "Samples", "Starter"), root, {recursive: true});
      await writeFile(join(root, "Story", "main.pxstory"),
        await readFile(join(repository, "docs", "examples", `${example}.pxstory`), "utf8"));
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
