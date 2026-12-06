#!/usr/bin/env node
// A project whose files lie more than 300 characters deep is checked,
// previewed, played and packed on Windows, and a game installed so deep that
// its data files pass 260 characters starts. The Player, PreviewHost and
// Packager declare longPathAware in their application manifest; Windows
// honours it only while LongPathsEnabled is on, so this test exits with 77
// (skipped) when it is off.
//
// Windows cannot start an executable, or give a process a working folder,
// more than 260 characters deep, whatever the manifest says: the project
// folder and the game folder stay below that, and the files under them go
// past it.
//
//   node scripts/test-windows-long-paths.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player <PrismatiXPlayer> --player-qa <PrismatiXPlayerQA>
//     --preview-host <PrismatiXPreviewHost>

import assert from "node:assert/strict";
import {execFileSync, spawnSync} from "node:child_process";
import {mkdir, mkdtemp, readFile, readdir, rename, rm, stat, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, relative, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const skipped = 77;
const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const name = basename(process.argv[1]);

if (process.platform !== "win32") {
  process.stdout.write(`${name}: skipped, Windows only\n`);
  process.exit(skipped);
}
// The same value `prismatix doctor` reports as windows.long-paths.
function longPathsEnabled() {
  try {
    const text = execFileSync("reg", ["query", "HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem",
      "/v", "LongPathsEnabled"], {encoding: "utf8", windowsHide: true, stdio: ["ignore", "pipe", "ignore"]});
    const match = /LongPathsEnabled\s+REG_DWORD\s+0x([0-9a-f]+)/iu.exec(text);
    return match !== null && Number.parseInt(match[1], 16) !== 0;
  } catch { return false; }
}
if (!longPathsEnabled()) {
  process.stdout.write(`${name}: skipped, LongPathsEnabled is off on this computer, so Windows limits every ` +
    "path to 260 characters (turn it on in Group Policy or HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem)\n");
  process.exit(skipped);
}

function options(argv) {
  const result = new Map();
  for (let index = 0; index < argv.length; index += 2) {
    const key = argv[index];
    const value = argv[index + 1];
    if (!key?.startsWith("--") || value === undefined) throw new Error(`Unexpected arguments: ${argv.join(" ")}`);
    result.set(key.slice(2), resolve(value));
  }
  for (const option of ["cli", "packager", "player", "player-qa", "preview-host"])
    if (!result.has(option)) throw new Error(`--${option} is required`);
  return result;
}

const args = options(process.argv.slice(2));
const cli = args.get("cli");
const {createStarter} = await import(pathToFileURL(join(dirname(cli), "starter.js")).href);

function runCli(cliArguments, {expectedStatus = 0, env} = {}) {
  const result = spawnSync(process.execPath, [cli, ...cliArguments],
    {encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000, env: {...process.env, ...env}});
  if (expectedStatus !== null && result.status !== expectedStatus) {
    process.stderr.write(result.stdout ?? "");
    process.stderr.write(result.stderr ?? "");
    throw new Error(`prismatix ${cliArguments.join(" ")} exited with ${result.status ?? result.signal}`);
  }
  return result;
}

// Folders named so that `parent` grows to at least `length` characters.
function deepen(parent, length, label) {
  let path = parent;
  for (let index = 1; path.length < length; index += 1)
    path = join(path, `${label}-${String(index).padStart(2, "0")}-folder-name`);
  return path;
}

async function files(root) {
  const found = [];
  for (const entry of await readdir(root, {withFileTypes: true, recursive: true}))
    if (entry.isFile()) found.push(join(entry.parentPath, entry.name));
  return found;
}

// The executable carries longPathAware in its manifest (an RT_MANIFEST
// resource is stored as plain UTF-8 text).
async function assertLongPathAware(executable) {
  const text = (await readFile(executable)).toString("latin1");
  assert.match(text, /<longPathAware xmlns="http:\/\/schemas\.microsoft\.com\/SMI\/2016\/WindowsSettings">true<\/longPathAware>/u,
    `${executable} does not declare longPathAware`);
}

// The log lines of a run that say a file could not be opened or decoded.
const loadFailure = /PXASSET\d+|failed to (?:load|decode|open)|could not be (?:read|opened|loaded)|cannot be opened|not found/iu;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-long-paths-"));
let failed = true;
try {
  for (const option of ["packager", "player", "player-qa", "preview-host"]) await assertLongPathAware(args.get(option));

  // The project folder itself is short enough to start tools in (the
  // Player in .prismatix/run, PreviewHost in a .prismatix/dev revision);
  // its assets lie more than 300 characters deep.
  const project = join(deepen(scratch, 120, "project"), "game");
  await createStarter(project, {name: "Long paths", id: "long-paths",
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [module, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${module}`),
          "junction");
    }});
  const deepBackgrounds = deepen(join(project, "Assets", "Backgrounds"), 300, "backgrounds");
  const deepPortraits = deepen(join(project, "Assets", "Characters", "koharu"), 300, "portraits");
  const background = relative(project, join(deepBackgrounds, "street.jpg")).replaceAll("\\", "/");
  const portrait = relative(project, join(deepPortraits, "normal.png")).replaceAll("\\", "/");
  await mkdir(deepBackgrounds, {recursive: true});
  await mkdir(deepPortraits, {recursive: true});
  await rename(join(project, "Assets", "Backgrounds", "street.jpg"), join(project, background));
  await rename(join(project, "Assets", "Characters", "koharu", "normal.png"), join(project, portrait));
  const edit = async (path, from, to) => {
    const text = await readFile(join(project, path), "utf8");
    assert.ok(text.includes(from), `${path} does not name ${from}`);
    await writeFile(join(project, path), text.replaceAll(from, to));
  };
  await edit("prismatix.json", "Assets/Backgrounds/street.jpg", background);
  await edit("Content/UI/Title.tsx", "Assets/Backgrounds/street.jpg", background);
  await edit("Characters/koharu.pxcharacter", "Assets/Characters/koharu/normal.png", portrait);
  for (const file of [background, portrait]) assert.ok(join(project, file).length > 300);

  // Checked and previewed: the Preview revision links the assets at the
  // same depth under .prismatix/dev.
  runCli(["validate", project]);
  const preview = runCli(["dev", project, "--once", "--preview-host", args.get("preview-host"), "--json"]);
  for (const line of preview.stderr.split(/\r?\n/u).filter((text) => text.startsWith("{"))) {
    const record = JSON.parse(line);
    assert.notEqual(record.severity, "error", `Preview reported an error: ${line}`);
  }

  // Played: a development run leaves the assets in the project, where the
  // Player reads them through PRISMATIX_CONTENT_FALLBACK, as `run --dev`
  // sets it. The QA Player stands in for it so a journey can drive it.
  runCli(["run", project, "--dev", "--prepare", "--packager", args.get("packager"), "--player", args.get("player-qa")]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "deep.mjs"), `
    import assert from "node:assert/strict";
    export default async function (px) {
      await px.waitFor({appState: "title", idle: true});
      assert.equal(await px.resourceExists(${JSON.stringify(background)}), true, "the deep background is readable");
      assert.equal(await px.resourceExists(${JSON.stringify(portrait)}), true, "the deep portrait is readable");
      // Up to the first choice: the street and both portraits are shown.
      await px.jump("main:開始");
      await px.advanceUntil({choices: true});
      await px.screenshot("deep.png");
      await px.save(1);
    }
  `);
  const play = async (label, distribution, env = {}) => {
    const dataRoot = deepen(join(scratch, "data", label), 300, "data");
    const test = runCli(["test", "--project", project, "--package", distribution, "--json", "--data-root", dataRoot],
      {expectedStatus: null, env});
    const report = JSON.parse(test.stdout);
    assert.equal(report.ok, true, `${label}: ${test.stdout}\n${test.stderr}`);
    // The Player wrote its log and saves more than 300 characters deep.
    const logs = (await files(dataRoot)).filter((file) => file.endsWith(".log"));
    assert.ok(logs.length > 0 && logs.every((log) => log.length > 300), `${label}: no deep Player log in ${dataRoot}`);
    for (const log of logs) {
      const failures = (await readFile(log, "utf8")).split(/\r?\n/u).filter((line) => loadFailure.test(line));
      assert.deepEqual(failures, [], `${label}: the Player could not read a file (${log})`);
    }
  };
  await play("run", join(project, ".prismatix", "run"), {
    PRISMATIX_CONTENT_FALLBACK: [join(project, ".prismatix", "run-artifact"), project].join(";")});

  // Packed into a game folder whose data files lie more than 260
  // characters deep while its executable and libraries can still be started.
  const probe = join(scratch, "probe");
  runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", probe, "--no-transcode"]);
  const layout = (await files(probe)).map((file) => relative(probe, file));
  // A build folder also holds the shader compilers and the native-extension
  // test library; the game ships only the libraries its Player loads.
  const code = layout.filter((file) => /\.(?:exe|dll|manifest)$/iu.test(file));
  assert.deepEqual(code.filter((file) => /dxcompiler|dxil|shadercross|TestNativePlugin/iu.test(basename(file))), [],
    "the game ships a build tool or test library");
  const longestCode = Math.max(...code.map((file) => file.length));
  const longestData = Math.max(...layout.filter((file) => !/\.(?:exe|dll|manifest)$/iu.test(file))
    .map((file) => file.length));
  // Windows loads an executable and its libraries only below 260
  // characters (MAX_PATH including the terminating NUL). Its side-by-side
  // loader also looks for the private engine assembly under language
  // folders (<game>\en-US\Engine\Engine.manifest) and refuses to start
  // the game (STATUS_NAME_TOO_LONG) once such a candidate passes 255
  // characters, which was measured to leave 226 for the game folder.
  const assembly = code.find((file) => /^[^\\]+\\[^\\]+\.manifest$/u.test(file));
  const root = Math.min(258 - longestCode,
    assembly === undefined ? Infinity : 255 - 1 - `en-US\\${assembly}`.length);
  assert.ok(root + 1 + longestData > 260,
    `the game's data files (${longestData}) are not deeper than its libraries (${longestCode}) to test this`);
  const parent = deepen(join(scratch, "g"), root - 40, "game");
  const game = join(parent, "x".repeat(root - parent.length - 1));
  await rm(probe, {recursive: true, force: true});
  runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", game, "--no-transcode"]);
  const installed = await files(game);
  // Branding adds the engine folder's assembly to the Player's manifest and
  // must keep longPathAware.
  for (const executable of installed.filter((file) => dirname(file) === game && file.endsWith(".exe")))
    await assertLongPathAware(executable);
  assert.ok(installed.some((file) => file.length > 260), `no file in ${game} passes 260 characters`);
  await play("installed", game);

  failed = false;
  process.stdout.write(`${name}: a project ${Math.max(...[background, portrait].map((file) => join(project, file).length))} ` +
    `characters deep validated, previewed, played and packed; a game with data ${Math.max(...installed.map((file) => file.length))} ` +
    "characters deep played\n");
} finally {
  if (failed) process.stderr.write(`Kept ${scratch}\n`);
  else await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
}
