import assert from "node:assert/strict";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {cmdShimTargets, locatePnpm} from "../src/pnpm-command.js";

const node = "node-under-test";

async function folder(t: test.TestContext): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-pnpm-"));
  t.after(() => rm(root, {recursive: true, force: true}));
  return root;
}

async function file(path: string, text = ""): Promise<string> {
  await mkdir(join(path, ".."), {recursive: true});
  await writeFile(path, text);
  return path;
}

// pnpm's own global bin (PNPM_HOME/bin) writes a shim into its global store.
const pnpmGlobalShim = String.raw`@SETLOCAL
@SET "_PNPM_RESTORE_TITLE="
@GOTO #_undefined_# 2>NUL || (IF "%_PNPM_RESTORE_TITLE%"=="1" TITLE %COMSPEC%) & "%~dp0\..\global\v11\8285\node_modules\pnpm\pnpm"  %*
`;
// npm's cmd-shim, for a pnpm installed with npm somewhere else.
const npmShim = (target: string) => String.raw`@ECHO off
GOTO start
:find_dp0
SET dp0=%~dp0
EXIT /b
:start
SETLOCAL
CALL :find_dp0
IF EXIST "%dp0%\node.exe" (
  SET "_prog=%dp0%\node.exe"
) ELSE (
  SET "_prog=node"
  SET PATHEXT=%PATHEXT:;.JS;=;%
)
endLocal & goto #_undefined_# 2>NUL || title %COMSPEC% & "%_prog%"  "%dp0%${"\\"}${target}" %*
`;

test("a Windows shim's targets are read from it, Node.js left out", () => {
  const home = join(tmpdir(), "a", "pnpm");
  const shim = join(home, "bin", "pnpm.cmd");
  assert.deepEqual(cmdShimTargets(shim, pnpmGlobalShim),
    [join(home, "global", "v11", "8285", "node_modules", "pnpm", "pnpm")]);
  assert.deepEqual(cmdShimTargets(shim, npmShim(String.raw`..\lib\pnpm\bin\pnpm.cjs`)),
    [join(home, "lib", "pnpm", "bin", "pnpm.cjs")]);
});

test("pnpm's own global bin (pnpm.cmd into PNPM_HOME's store) runs through its package's entry", async (t) => {
  const home = await folder(t);
  const bin = join(home, "bin");
  await file(join(bin, "pnpm.cmd"), pnpmGlobalShim);
  const packageRoot = join(home, "global", "v11", "8285", "node_modules", "pnpm");
  // Its launcher is a shell script until a native binary replaces it.
  await file(join(packageRoot, "pnpm"), "# pnpm's native binary replaces this file\nexec node bin/pnpm.mjs\n");
  const entry = await file(join(packageRoot, "bin", "pnpm.mjs"), "");
  const found = await locatePnpm({platform: "win32", path: bin, launcher: "", node});
  assert.deepEqual(found, {command: [node, entry], directory: bin});
});

test("npm's global pnpm and Corepack's shim are found beside or through the shim", async (t) => {
  const root = await folder(t);
  const npmPrefix = join(root, "npm");
  await file(join(npmPrefix, "pnpm.cmd"), npmShim(String.raw`node_modules\pnpm\bin\pnpm.cjs`));
  const beside = await file(join(npmPrefix, "node_modules", "pnpm", "bin", "pnpm.cjs"));
  assert.deepEqual((await locatePnpm({platform: "win32", path: npmPrefix, launcher: "", node})).command, [node, beside]);

  const elsewhere = join(root, "shims");
  await file(join(elsewhere, "pnpm.cmd"), npmShim(String.raw`..\lib\pnpm\bin\pnpm.cjs`));
  const target = await file(join(root, "lib", "pnpm", "bin", "pnpm.cjs"));
  assert.deepEqual((await locatePnpm({platform: "win32", path: elsewhere, launcher: "", node})).command, [node, target]);

  const nodeFolder = join(root, "node");
  await file(join(nodeFolder, "pnpm.cmd"), String.raw`@"%~dp0\node.exe" "%~dp0\node_modules\corepack\dist\pnpm.js" %*`);
  const corepack = await file(join(nodeFolder, "node_modules", "corepack", "dist", "pnpm.js"));
  assert.deepEqual((await locatePnpm({platform: "win32", path: nodeFolder, launcher: "", node})).command, [node, corepack]);
});

test("the pnpm that runs this process is used as it is, pnpm.exe included", async (t) => {
  const root = await folder(t);
  const exe = await file(join(root, "@pnpm", "exe", "pnpm.exe"));
  assert.deepEqual(await locatePnpm({platform: "win32", path: "", launcher: exe, node}), {command: [exe]});
  const script = await file(join(root, "pnpm", "bin", "pnpm.cjs"));
  assert.deepEqual(await locatePnpm({platform: "win32", path: "", launcher: script, node}), {command: [node, script]});
  // npm (or anything else) launching this process is not pnpm.
  const npm = await file(join(root, "npm", "bin", "npm-cli.js"));
  await assert.rejects(locatePnpm({platform: "win32", path: "", launcher: npm, node}), /pnpm was not found on PATH/u);
});

test("PATH order wins; a broken shim is passed over and named when nothing runs", async (t) => {
  const root = await folder(t);
  const broken = join(root, "broken");
  await file(join(broken, "pnpm.cmd"), pnpmGlobalShim);
  await assert.rejects(locatePnpm({platform: "win32", path: broken, launcher: "", node}),
    (error: Error) => error.message.includes(join(broken, "pnpm.cmd")) && /cannot run/u.test(error.message));
  const standalone = join(root, "standalone");
  const exe = await file(join(standalone, "pnpm.exe"));
  assert.deepEqual(await locatePnpm({platform: "win32", path: [broken, standalone].join(";"), launcher: "", node}),
    {command: [exe], directory: standalone});
});

test("never a relative PATH entry or one inside the project", async (t) => {
  const root = await folder(t);
  const project = join(root, "game");
  const inside = join(project, "node_modules", ".bin");
  await file(join(inside, "pnpm.exe"));
  const outside = join(root, "tools");
  const exe = await file(join(outside, "pnpm.exe"));
  assert.deepEqual((await locatePnpm({platform: "win32", path: ["bin", inside, outside].join(";"), launcher: "", node,
    project})).command, [exe]);
});

test("on macOS and Linux the first pnpm on PATH runs as it is", {skip: process.platform === "win32"}, async (t) => {
  const root = await folder(t);
  const pnpm = await file(join(root, "pnpm"), "#!/bin/sh\n");
  assert.deepEqual(await locatePnpm({platform: "linux", path: `relative:${root}`, launcher: "", node}),
    {command: [pnpm], directory: root});
});
