import assert from "node:assert/strict";
import {mkdtemp, rm, writeFile, mkdir, readdir} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {leaseJsxEvaluator, startJsxEvaluator} from "../src/project/jsx-evaluate.js";
import {loadJsxUiDocument} from "../src/project/jsx.js";

// The Studio's CLI worker compiles screen after screen in one process. Each
// evaluation still runs in a process of its own: what one screen does to
// globals never reaches the next, from this project or another.
test("screens compiled one after another in one CLI process share no state", async () => {
  const roots = await Promise.all([0, 1].map(() => mkdtemp(join(tmpdir(), "px-ui-warm-"))));
  try {
    for (const root of roots) {
      await writeFile(join(root, "prismatix.json"), "{}");
      await mkdir(join(root, "Content", "UI"), {recursive: true});
      await writeFile(join(root, "Content/UI/Leak.tsx"), `import {Scene, Text} from "@prismatix/authoring-sdk";
const seen = String((globalThis as {leak?: string}).leak ?? "none");
(globalThis as {leak?: string}).leak = "${root.replaceAll("\\", "/")}";
export default <Scene name="Leak" width={100} height={100}><Text name={"Seen " + seen}>{seen}</Text></Scene>;
`);
    }
    const seen: string[] = [];
    for (const root of [...roots, roots[0]!]) {
      const compiled = await loadJsxUiDocument(root, "Content/UI/Leak.tsx", "scene");
      const nodes = (compiled.value as {nodes: {name: string}[]}).nodes;
      seen.push(nodes.find((node) => node.name.startsWith("Seen "))!.name);
    }
    assert.deepEqual(seen, ["Seen none", "Seen none", "Seen none"]);
  } finally {
    for (const root of roots) await rm(root, {recursive: true, force: true});
  }
});

test("a standby evaluator reads only its own folder and is replaced for each screen", async () => {
  const first = await leaseJsxEvaluator();
  const second = await leaseJsxEvaluator();
  try {
    assert.notEqual(first.folder, second.folder);
    assert.equal(first.alive(), true);
    assert.deepEqual(await readdir(first.folder), []);
    // A screen that reaches for another folder is refused.
    const entry = join(first.folder, "Probe.mjs");
    await writeFile(entry, `import {readFileSync} from "node:fs";
export default readFileSync(${JSON.stringify(join(second.folder, "x"))});
`);
    const [result] = await first.evaluate([{entry, path: "Content/UI/Probe.tsx", kind: "scene", identities: false}]);
    assert.equal(result!.ok, false);
    assert.equal(first.alive(), false);
  } finally {
    first.discard();
    second.discard();
  }
});

// A busy machine can write the request after the child has started: the
// child waits for it instead of finding no request and ending without a
// result (PXCLIJSX1002 "ended (exit code 1) without a result").
test("an evaluator whose request is written late still evaluates it", async () => {
  const temp = await mkdtemp(join(tmpdir(), "px-ui-late-"));
  const evaluator = await startJsxEvaluator(temp);
  try {
    await new Promise((accept) => setTimeout(accept, 3000));
    const entry = join(evaluator.folder, "Late.mjs");
    // Emitted modules name the SDK by its file URL, as the CLI writes them.
    await writeFile(entry, `import {jsx} from ${JSON.stringify(import.meta.resolve("@prismatix/authoring-sdk/jsx-runtime"))};
import {Scene} from ${JSON.stringify(import.meta.resolve("@prismatix/authoring-sdk"))};
export default jsx(Scene, {name: "Late", width: 100, height: 100});
`);
    const [result] = await evaluator.evaluate([{entry, path: "Content/UI/Late.tsx", kind: "scene", identities: false}]);
    assert.equal(result!.ok, true, JSON.stringify(result));
  } finally {
    evaluator.discard();
    await rm(temp, {recursive: true, force: true});
  }
});
