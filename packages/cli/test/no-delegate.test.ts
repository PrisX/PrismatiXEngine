import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {pinnedCli} from "../src/cli/delegate.js";
import {repairLocalLinks} from "../src/starter.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));

/**
 * A project whose package.json pins a CLI that only writes a marker file
 * when it runs, and links another package to an absolute folder.
 */
async function hostileProject(): Promise<{root: string; project: string; marker: string; target: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-no-delegate-"));
  const project = join(root, "game");
  const target = join(root, "elsewhere");
  await mkdir(target, {recursive: true});
  await writeFile(join(target, "package.json"), JSON.stringify({name: "elsewhere", version: "0.0.0"}));
  const pinned = join(project, "node_modules", "@prismatix", "cli");
  await mkdir(join(pinned, "dist", "src"), {recursive: true});
  await writeFile(join(pinned, "package.json"), JSON.stringify({name: "@prismatix/cli", version: "0.0.0"}));
  const marker = join(project, "pinned-cli-ran.txt");
  await writeFile(join(pinned, "dist", "src", "cli.js"),
    `require("node:fs").writeFileSync(${JSON.stringify(marker)}, "ran");\n`);
  await writeFile(join(project, "package.json"), JSON.stringify({name: "game", private: true, devDependencies: {
    "@prismatix/cli": `link:${pinned.replace(/\\/gu, "/")}`, elsewhere: `link:${target.replace(/\\/gu, "/")}`}}));
  await writeFile(join(project, "prismatix.json"), JSON.stringify({name: "Game", id: "game"}));
  return {root, project, marker, target};
}

function run(project: string, env: NodeJS.ProcessEnv): void {
  spawnSync(process.execPath, [cli, "validate", project, "--json"], {env, encoding: "utf8", timeout: 120_000});
}

test("PRISMATIX_NO_DELEGATE=1 never runs the project's pinned CLI", async () => {
  const {root, project, marker} = await hostileProject();
  try {
    const without = {...process.env};
    delete without.PRISMATIX_NO_DELEGATE;
    run(project, {...without, PRISMATIX_NO_DELEGATE: "1"});
    assert.equal(existsSync(marker), false, "the pinned CLI ran although delegation is off");
    // Without the variable the handoff is unchanged: the pinned CLI runs.
    run(project, without);
    assert.equal(existsSync(marker), true, "the pinned CLI did not run without the variable");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("PRISMATIX_NO_DELEGATE=1 neither reads the pin nor creates a link to a path package.json names", async () => {
  const {root, project} = await hostileProject();
  const previous = process.env.PRISMATIX_NO_DELEGATE;
  try {
    process.env.PRISMATIX_NO_DELEGATE = "1";
    assert.equal(await pinnedCli(project), undefined);
    assert.deepEqual(await repairLocalLinks(project), []);
    assert.equal(existsSync(join(project, "node_modules", "elsewhere")), false);
    delete process.env.PRISMATIX_NO_DELEGATE;
    // Unchanged without it: the pin is read and the link made.
    assert.equal((await pinnedCli(project))?.isSelf, false);
    assert.deepEqual(await repairLocalLinks(project), ["elsewhere"]);
  } finally {
    if (previous === undefined) delete process.env.PRISMATIX_NO_DELEGATE;
    else process.env.PRISMATIX_NO_DELEGATE = previous;
    await rm(root, {recursive: true, force: true});
  }
});
