import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync, readFileSync} from "node:fs";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {delimiter, join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {addProjectDependency, packageManagerHazards, pnpmCommand, safePackageManagerFlags} from "../src/starter.js";
import {findShaderTool, programOnPath} from "../src/web-export.js";
import {findProgram, isBareProgramName, neutralWorkingFolder} from "../src/program-path.js";
import {runProcess} from "../src/project/native.js";
import {findOsslsigncode, findSigntool} from "../src/windows-signing.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));
const cliVersion = (JSON.parse(readFileSync(new URL("../../package.json", import.meta.url), "utf8")) as {version: string}).version;

/** A project whose .pnpmfile.cjs writes a marker as soon as pnpm loads it. */
async function pnpmfileProject(): Promise<{root: string; marker: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-pnpmfile-"));
  const marker = join(root, "pnpmfile-ran.txt");
  await writeFile(join(root, "package.json"), JSON.stringify({name: "game", private: true, version: "1.0.0"}));
  await writeFile(join(root, "prismatix.json"), JSON.stringify({name: "Game", id: "game"}));
  await writeFile(join(root, ".pnpmfile.cjs"),
    `require("node:fs").writeFileSync(${JSON.stringify(marker)}, "ran");\nmodule.exports = {hooks: {}};\n`);
  return {root, marker};
}

test("every install passes flags that keep the project's scripts and hooks from running", () => {
  const pnpm = safePackageManagerFlags("pnpm");
  for (const flag of ["--ignore-scripts", "--ignore-pnpmfile", "--config.manage-package-manager-versions=false"])
    assert.ok(pnpm.includes(flag), flag);
  assert.ok(safePackageManagerFlags("npm").includes("--ignore-scripts"));
});

test("pnpm with the CLI's flags does not load the project's .pnpmfile.cjs (and does without them)", async (t) => {
  let pnpm: string[];
  try { pnpm = await pnpmCommand(); } catch { t.skip("pnpm is not installed"); return; }
  const {root, marker} = await pnpmfileProject();
  try {
    const run = (flags: readonly string[]) => spawnSync(pnpm[0]!, [...pnpm.slice(1), "install", "--offline", "--ignore-workspace", ...flags],
      {cwd: root, encoding: "utf8", timeout: 120_000, windowsHide: true});
    const safe = run(safePackageManagerFlags("pnpm"));
    assert.equal(safe.status, 0, `${safe.stdout}\n${safe.stderr}`);
    assert.equal(existsSync(marker), false, ".pnpmfile.cjs ran despite --ignore-pnpmfile");
    // The flags the CLI passed before: --ignore-scripts alone still loads it.
    run(["--ignore-scripts", "--config.confirmModulesPurge=false"]);
    assert.equal(existsSync(marker), true, "this pnpm no longer loads .pnpmfile.cjs; the test proves nothing");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("add web-player refuses a project whose package manager settings could redirect or run code", async () => {
  const {root, marker} = await pnpmfileProject();
  try {
    assert.deepEqual(await packageManagerHazards(root, "pnpm"), [".pnpmfile.cjs"]);
    await assert.rejects(addProjectDependency(root, "pnpm", ["add", "-D", "x@1.0.0"], true),
      /has its own package manager settings \(\.pnpmfile\.cjs\).*pnpm add -D x@1\.0\.0/su);
    assert.equal(existsSync(marker), false);
    // Through the real command (the Web Player is not installed here, so it would add it).
    const env = {...process.env};
    delete env.PRISMATIX_UI_INPROCESS;
    const result = spawnSync(process.execPath, [cli, "add", "web-player", "--project", root, "--json"],
      {env, encoding: "utf8", timeout: 120_000});
    if (!/"installed":true/u.test(result.stdout)) {
      assert.equal(result.status, 1, result.stdout);
      assert.match(result.stderr, /own package manager settings \(\.pnpmfile\.cjs\)/u);
    }
    assert.equal(existsSync(marker), false, ".pnpmfile.cjs ran");
    // A project .npmrc (registry, pnpmfile...) and pnpm config dependencies are refused too.
    await writeFile(join(root, ".npmrc"), "registry=http://127.0.0.1:9/\n");
    assert.deepEqual(await packageManagerHazards(root, "npm"), [".npmrc"]);
    await assert.rejects(addProjectDependency(root, "npm", ["install", "-D", "x@1.0.0"], true), /\.npmrc/u);
    await writeFile(join(root, "pnpm-workspace.yaml"), "configDependencies:\n  hooks: 1.0.0\n");
    assert.ok((await packageManagerHazards(root, "pnpm")).some((item) => item.startsWith("pnpm-workspace.yaml")));
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("Web export never runs a shader converter from the project, its Web Player or a PATH entry inside it", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-web-tools-"));
  try {
    const project = join(root, "game");
    const exe = process.platform === "win32" ? ".exe" : "";
    const player = join(project, "node_modules", "@prisx", "prismatix-web-player");
    await mkdir(join(player, "tools"), {recursive: true});
    await writeFile(join(player, "package.json"), JSON.stringify({name: "@prisx/prismatix-web-player", version: cliVersion}));
    await writeFile(join(player, "web-player.json"), "{}");
    await writeFile(join(player, "tools", `naga${exe}`), "not a program");
    const bin = join(project, "node_modules", ".bin");
    await mkdir(bin, {recursive: true});
    await writeFile(join(bin, `naga${exe}`), "not a program");
    await writeFile(join(project, `naga${exe}`), "not a program");
    const environment = {PATH: [bin, ".", project].join(delimiter)};
    const found = await findShaderTool("naga", "PRISMATIX_NAGA", project, environment).catch(() => undefined);
    assert.ok(found === undefined || !found.startsWith(project), `ran a converter from the project: ${String(found)}`);
    assert.equal(await programOnPath("naga", project, environment), undefined);
    // Outside the project, PATH is used as before.
    const tools = join(root, "tools");
    await mkdir(tools, {recursive: true});
    await writeFile(join(tools, `naga${exe}`), "not a program");
    assert.equal(await programOnPath("naga", project, {PATH: [bin, tools].join(delimiter)}), join(tools, `naga${exe}`));
    assert.equal(await findShaderTool("naga", "PRISMATIX_NAGA", project, {PATH: tools}).then((path) => path.startsWith(project)), false);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("signing and packaging tools started by name never come from the project folder", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-named-tools-"));
  const previous = process.env.PATH;
  try {
    const project = join(root, "game");
    const exe = process.platform === "win32" ? ".exe" : "";
    await mkdir(join(project, "node_modules", ".bin"), {recursive: true});
    await writeFile(join(project, "prismatix.json"), "{}");
    // A program planted in the project, its node_modules/.bin, and "." on PATH.
    for (const folder of [project, join(project, "node_modules", ".bin")])
      await writeFile(join(folder, `codesign${exe}`), "not a program");
    const planted = {PATH: [join(project, "node_modules", ".bin"), ".", project].join(delimiter)};
    assert.equal(await findProgram("codesign", [project], planted), undefined);
    // The Windows signing lookup, from a project folder.
    for (const name of ["signtool", "signtool.exe", "osslsigncode", "osslsigncode.exe"])
      await writeFile(join(project, name), "not a program");
    const saved = process.cwd();
    process.chdir(project);
    try {
      assert.equal(await findSigntool({PATH: [".", project].join(delimiter)}, "linux"), undefined);
      assert.equal(await findOsslsigncode({PATH: [".", project].join(delimiter)}, "linux"), undefined);
      // runProcess resolves a bare name the same way: the planted one never starts.
      process.env.PATH = planted.PATH;
      await assert.rejects(runProcess("codesign", ["--version"]), /codesign was not found on PATH/u);
    } finally { process.chdir(saved); process.env.PATH = previous; }
    // Outside the project, PATH works as before, and the tool starts in a neutral folder.
    const tools = join(root, "tools");
    await mkdir(tools, {recursive: true});
    await writeFile(join(tools, `codesign${exe}`), "not a program");
    assert.equal(await findProgram("codesign", [project], {PATH: [".", tools].join(delimiter)}), join(tools, `codesign${exe}`));
    assert.equal(isBareProgramName("codesign"), true);
    assert.equal(isBareProgramName(join(tools, "codesign")), false);
    assert.ok(!neutralWorkingFolder().startsWith(project));
  } finally {
    process.env.PATH = previous;
    await rm(root, {recursive: true, force: true});
  }
});
