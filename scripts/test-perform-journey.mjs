#!/usr/bin/env node
// A performance the project made itself (a .pxperform file listed in
// prismatix.json storyPerformances), through the real project path: the
// Starter with the file added passes `prismatix validate`, builds (packs) and
// plays in the QA Player through `prismatix test`:
//
//   1. Played through, it lands where its steps say (a push-in, a depth, a roll).
//   2. Saved while it plays and loaded, it goes on from there to the same end.
//   3. Rolled back while it plays, the line on screen (which the player has
//      read) shows again with the camera as it was before it; one more step
//      back is the line before; played again, it lands at the same end.
//
//   node scripts/test-perform-journey.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA>

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdir, mkdtemp, readFile, rm, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");

function options(argv) {
  const result = new Map();
  for (let index = 0; index < argv.length; index += 2) {
    const key = argv[index];
    const value = argv[index + 1];
    if (!key?.startsWith("--") || value === undefined) throw new Error(`Unexpected arguments: ${argv.join(" ")}`);
    result.set(key.slice(2), resolve(value));
  }
  for (const name of ["cli", "packager", "player-qa"])
    if (!result.has(name)) throw new Error(`--${name} is required`);
  return result;
}

const args = options(process.argv.slice(2));
const cli = args.get("cli");
const {createStarter} = await import(pathToFileURL(join(dirname(cli), "starter.js")).href);
const environment = {...process.env, SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"};

function runCli(cliArguments) {
  return new Promise((accept, reject) => {
    const child = spawn(process.execPath, [cli, ...cliArguments], {stdio: "pipe", windowsHide: true, env: environment});
    let stdout = "", stderr = "";
    child.stdout.on("data", (chunk) => { stdout += chunk; });
    child.stderr.on("data", (chunk) => { stderr += chunk; });
    const timer = setTimeout(() => child.kill(), 600_000);
    child.on("error", reject);
    child.on("close", (code, signal) => {
      clearTimeout(timer);
      if (code === 0) return accept({stdout, stderr});
      process.stderr.write(stdout);
      process.stderr.write(stderr);
      reject(new Error(`prismatix ${cliArguments.join(" ")} exited with ${code ?? signal}`));
    });
  });
}

const four = (text) => ({"zh-TW": text, "zh-CN": text, ja: text, en: text});
const performance = {
  format: "PrismatiXPerformance", schemaRevision: 1, name: "door-slam", labels: four("Door slam"),
  parameters: [{name: "who", kind: "who", labels: four("Who")}],
  length: "4s",
  steps: [
    {at: "0ms", do: "[shake 300ms 6]"},
    {at: "0ms", do: "[camera push-in %who 1200ms]"},
    {at: "2500ms", do: "[depth %who near duration=600ms]"},
    {at: "3200ms", do: "[camera rotate=-2 duration=500ms]"},
  ],
};

const story = `*start
[bg street duration=0]
[show koharu normal right]
最初。
前。
[perform door-slam koharu]
後。
[end]
`;

const journey = `
const paths = JSON.parse(process.env.PRISMATIX_PERFORM_REPORT);
const camera = (state) => ({zoom: state.stage.camera.zoom, x: state.stage.camera.x, y: state.stage.camera.y,
  rotation: state.stage.camera.rotation, moving: state.stage.camera.moving,
  depths: Object.values(state.stage.depths ?? {})});
async function at(px, text, timeoutMs = 20_000) {
  await px.waitUntil((state) => state.dialogue.text.includes(text) && state.dialogue.finished &&
    !state.stage.camera.moving, {timeoutMs});
  await px.sleep(300);
  return await px.state();
}
export default async function perform(px) {
  const report = {};
  await px.waitFor({route: "title", idle: true}, {timeoutMs: 60_000});
  await px.jump("start");
  await px.waitFor({appState: "game"}, {timeoutMs: 15_000});
  await at(px, "最初");
  await px.advance();
  report.before = camera(await at(px, "前"));
  // 1. Played through.
  await px.advance();
  report.end = camera(await at(px, "後"));
  // 2. Saved while it plays (after the push-in started, before the depth).
  await px.input("rollback");
  await at(px, "前");
  await px.advance();
  await px.sleep(500);
  let state = await px.state();
  report.saving = {text: state.dialogue.text, busy: state.busy, camera: camera(state)};
  await px.save(1);
  report.saved = camera(await at(px, "後"));
  await px.load(1);
  state = await px.state();
  report.loading = {text: state.dialogue.text, camera: camera(state)};
  report.loaded = camera(await at(px, "後"));
  // 3. Rolled back while it plays.
  await px.load(1);
  await px.sleep(200);
  await px.input("rollback");
  state = await px.waitUntil((s) => s.dialogue.text.includes("前") && s.dialogue.finished && !s.stage.camera.moving,
    {timeoutMs: 20_000});
  await px.sleep(300);
  state = await px.state();
  report.rolledBack = {text: state.dialogue.text, camera: camera(state)};
  // One more step back: the line before.
  await px.input("rollback");
  report.rolledBackAgain = (await at(px, "最初")).dialogue.text;
  // Rolled back after the performance ended, on the line after it: the line before.
  await px.advanceUntil({textContains: "後"}, {timeoutMs: 30_000});
  await at(px, "後");
  await px.input("rollback");
  report.fromAfter = {text: (await at(px, "前")).dialogue.text, camera: camera(await px.state())};
  await px.advance();
  report.replayed = camera(await at(px, "後"));
  const {writeFile} = await import("node:fs/promises");
  await writeFile(paths.report, JSON.stringify(report, null, 2));
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-perform-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Performances", id: "performances", toolSource: "checkout",
    install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  delete settings.settings?.["player.splashes"];
  delete settings.uiEntryPoints?.splash;
  await writeFile(projectFile, JSON.stringify({...settings,
    storyPerformances: ["Story/performances/door-slam.pxperform"]}, null, 2));
  await mkdir(join(project, "Story", "performances"), {recursive: true});
  await writeFile(join(project, "Story", "performances", "door-slam.pxperform"), JSON.stringify(performance, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await runCli(["validate", project]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "perform.mjs"), journey);
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const paths = {report: join(scratch, "report.json")};
  environment.PRISMATIX_PERFORM_REPORT = JSON.stringify(paths);
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  assert.equal(JSON.parse(test.stdout).ok, true, `${test.stdout}\n${test.stderr}`);
  const report = JSON.parse(await readFile(paths.report, "utf8"));
  const near = (left, right, label) => assert.ok(Math.abs(left - right) < 1e-3, `${label}: ${left} is not ${right}`);
  const shown = JSON.stringify(report, null, 2);
  // 1. Its steps land.
  near(report.before.zoom, 1, "before the performance");
  assert.deepEqual(report.before.depths, [], `no depth before it: ${shown}`);
  assert.ok(report.end.zoom > 1.1, `the push-in lands: ${shown}`);
  near(report.end.rotation, -2, "the roll lands");
  assert.equal(report.end.depths.length, 1, `the depth lands: ${shown}`);
  near(report.end.depths[0], -0.3, "the depth lands");
  // 2. Saved halfway: the save is made inside it, and the load goes on to the same end.
  assert.ok(report.saving.text.includes("前") && report.saving.camera.depths.length === 0,
    `the save is made while the performance plays: ${shown}`);
  assert.deepEqual(report.saved, report.end, "played on after the save, it lands where it would have");
  assert.ok(report.loading.camera.depths.length === 0, `a load lands inside the performance, before its depth: ${shown}`);
  assert.deepEqual(report.loaded, report.end, "loaded halfway, it goes on to the same end");
  // 3. Rolled back halfway: the line on screen, which the player has read,
  // with the camera before the performance; one more step back, the line
  // before; from the line after it, the line on screen during it.
  assert.ok(report.rolledBack.text.includes("前"), `rolled back halfway, the line shown during it: ${shown}`);
  assert.ok(report.rolledBackAgain.includes("最初"), `one more step back, the line before: ${shown}`);
  assert.ok(report.fromAfter.text.includes("前") && report.fromAfter.camera.depths.length === 0,
    `rolled back from the line after it, the line before it as it was: ${shown}`);
  near(report.rolledBack.camera.zoom, 1, "rolled back, the camera is where it was before");
  near(report.rolledBack.camera.rotation, 0, "rolled back, no roll");
  assert.deepEqual(report.rolledBack.camera.depths, [], `rolled back, no depth: ${shown}`);
  assert.deepEqual(report.replayed, report.end, "played again after the rollback, it lands at the same end");
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: a project's own performance validates, packs and plays; ` +
    "saved, loaded and rolled back halfway, it lands where playing through does\n");
} finally {
  // PRISMATIX_KEEP_SCRATCH=1 keeps the project to look at.
  if (failed || process.env.PRISMATIX_KEEP_SCRATCH === "1") process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
