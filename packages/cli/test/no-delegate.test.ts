import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdir, mkdtemp, realpath, rm, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";
import {fileURLToPath, pathToFileURL} from "node:url";

import {parseNoDelegate} from "../src/cli/delegate.js";
import {delegationWanted} from "../src/cli/main.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));
const delegateModule = pathToFileURL(fileURLToPath(new URL("../src/cli/delegate.js", import.meta.url))).href;
const starterModule = pathToFileURL(fileURLToPath(new URL("../src/starter.js", import.meta.url))).href;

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
  const pinned = join(project, "node_modules", "@prisx", "prismatix-cli");
  await mkdir(join(pinned, "dist", "src"), {recursive: true});
  await writeFile(join(pinned, "package.json"), JSON.stringify({name: "@prisx/prismatix-cli", version: "0.0.0"}));
  const marker = join(project, "pinned-cli-ran.txt");
  await writeFile(join(pinned, "dist", "src", "cli.js"),
    `require("node:fs").writeFileSync(${JSON.stringify(marker)}, "ran");\n`);
  await writeFile(join(project, "package.json"), JSON.stringify({name: "game", private: true, devDependencies: {
    "@prisx/prismatix-cli": `link:${pinned.replace(/\\/gu, "/")}`, elsewhere: `link:${target.replace(/\\/gu, "/")}`}}));
  await writeFile(join(project, "prismatix.json"), JSON.stringify({name: "Game", id: "game"}));
  await mkdir(join(project, "Story"), {recursive: true});
  await writeFile(join(project, "Story", "main.pxstory"), "*start\nHello.\n[end]\n");
  return {root, project, marker, target};
}

function environment(value: string | undefined): NodeJS.ProcessEnv {
  const env = {...process.env};
  delete env.PRISMATIX_NO_DELEGATE;
  delete env.PRISMATIX_UI_INPROCESS;
  return value === undefined ? env : {...env, PRISMATIX_NO_DELEGATE: value};
}

function run(args: readonly string[], env: NodeJS.ProcessEnv) {
  return spawnSync(process.execPath, [cli, ...args], {env, encoding: "utf8", timeout: 120_000});
}

/** Runs a module script in a fresh Node with this environment; returns its stdout. */
function script(source: string, env: NodeJS.ProcessEnv): string {
  const result = spawnSync(process.execPath, ["--input-type=module", "-e", source], {env, encoding: "utf8", timeout: 60_000});
  assert.equal(result.status, 0, result.stderr);
  return result.stdout.trim();
}

test("PRISMATIX_NO_DELEGATE values fail closed: anything but unset, empty, 0, false, no or off turns delegation off", () => {
  for (const value of ["1", "true", "TRUE", "yes", " 1 ", "on", "anything", "2"])
    assert.equal(parseNoDelegate(value), true, JSON.stringify(value));
  for (const value of [undefined, "", "  ", "0", "false", "FALSE", "no", "off", " Off "])
    assert.equal(parseNoDelegate(value), false, JSON.stringify(value));
});

test("the guard in main.ts on its own: no handoff while delegation is disabled", () => {
  // Independent of pinnedCli's own check: with the guard, nothing of the pin is read.
  assert.equal(delegationWanted({delegate: true}, {project: "positional"}, true), false);
  assert.equal(delegationWanted({delegate: true}, {project: "positional"}, false), true);
  assert.equal(delegationWanted({delegate: true}, {project: "none"}, false), false);
  assert.equal(delegationWanted({delegate: false}, {project: "positional"}, false), false, "the API never delegates");
});

test("PRISMATIX_NO_DELEGATE never runs the project's pinned CLI, and the command itself still runs", async () => {
  const {root, project, marker} = await hostileProject();
  try {
    for (const value of ["1", "true", " yes "]) {
      const result = run(["validate", project, "--json"], environment(value));
      assert.equal(existsSync(marker), false, `the pinned CLI ran with PRISMATIX_NO_DELEGATE=${JSON.stringify(value)}`);
      assert.equal(result.status, 0, `${result.stdout}\n${result.stderr}`);
      assert.match(result.stdout, /"valid":true/u);
    }
    // Without the variable (or with an off value) the handoff is unchanged: the pinned CLI runs.
    for (const value of [undefined, "0", "false", ""]) {
      await rm(marker, {force: true});
      run(["validate", project, "--json"], environment(value));
      assert.equal(existsSync(marker), true, `the pinned CLI did not run with PRISMATIX_NO_DELEGATE=${JSON.stringify(value)}`);
    }
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("doctor says delegation is off and does not run the pinned CLI", async () => {
  const {root, project, marker} = await hostileProject();
  try {
    const result = run(["doctor", project, "--json"], environment("1"));
    assert.equal(existsSync(marker), false);
    assert.match(result.stdout, /PRISMATIX_NO_DELEGATE is set, so the project's pinned CLI is not used/u);
    assert.match(result.stdout, /"delegation":"disabled"/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("PRISMATIX_NO_DELEGATE is read once: changing process.env later does not turn delegation back on", async () => {
  const {root, project} = await hostileProject();
  try {
    const output = script(`
      const {delegationDisabled, pinnedCli} = await import(${JSON.stringify(delegateModule)});
      delete process.env.PRISMATIX_NO_DELEGATE;
      console.log(JSON.stringify({disabled: delegationDisabled(), pinned: (await pinnedCli(${JSON.stringify(project)})) ?? null}));
    `, environment("1"));
    assert.deepEqual(JSON.parse(output), {disabled: true, pinned: null});
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("PRISMATIX_NO_DELEGATE: no link to a path the project names, but create's own links are still repaired", async (t) => {
  const {root, project, target} = await hostileProject();
  try {
    const link = join(project, "node_modules", "elsewhere");
    const repair = (reason: "pinned" | "create", value: string | undefined): unknown => JSON.parse(script(`
      const {repairLocalLinks} = await import(${JSON.stringify(starterModule)});
      console.log(JSON.stringify(await repairLocalLinks(${JSON.stringify(project)}, ${JSON.stringify(reason)})));
    `, environment(value)));
    // An existing project's links (on the way to its pinned CLI): skipped.
    assert.deepEqual(repair("pinned", "1"), []);
    assert.equal(existsSync(link), false);
    // create's links point at the CLI that is running: repaired with or without the variable.
    assert.deepEqual(repair("create", "1"), ["elsewhere"]);
    assert.equal(await realpath(link), await realpath(target));
    // A link broken the way pnpm breaks it; without the variable the pin's links are repaired too.
    await unlink(link);
    try { await symlink(join(project, "C-drive", "elsewhere"), link, process.platform === "win32" ? "junction" : "dir"); }
    catch { t.skip("this platform cannot create directory links here"); return; }
    assert.deepEqual(repair("pinned", undefined), ["elsewhere"]);
    assert.equal(await realpath(link), await realpath(target));
  } finally { await rm(root, {recursive: true, force: true}); }
});
