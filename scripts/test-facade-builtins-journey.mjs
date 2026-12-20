#!/usr/bin/env node
// Two built-in Story commands re-expressed on the public facade alone
// (`@prisx/prismatix-runtime`, nothing else): an extension's [same.bg] calls
// ctx.stage.background and its [same.bgm] ctx.audio.playBGM, and the game
// they leave is the one [bg] and [bgm] leave. Played in the QA Player
// through `prismatix test`:
//
//   1. After [bg] + [bgm] and after [same.bg] + [same.bgm] the Stage, the
//      music and the screen are the same (the state, and the screenshots
//      pixel for pixel).
//   2. A save made after the extension's commands loads into that game, and
//      rolling back across them puts back what the built-ins showed.
//
// The built-ins the facade does not re-express are in the capability table
// (packages/authoring-sdk/test/builtin-parity.test.ts, docs/extensions.md).
//
//   node scripts/test-facade-builtins-journey.mjs --cli packages/cli/dist/src/cli.js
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

const picture = "Content/UI/PrismatiX/PrismatiXEngine_Logo.png";
const music = "Content/UI/PrismatiX/logo.wav";
// Two scenes that differ only in who shows the picture and plays the music;
// each is played from a new game, so both start from the same empty Stage.
const story = `*start
空。
[bg ${picture}]
[bgm ${music}]
同じ。
[end]
*facade
空。
[same.bg path=${picture}]
[same.bgm path=${music}]
同じ。
[end]
`;

const manifest = {
  format: "PrismatiXExtension", schemaRevision: 1, language: "typescript", id: "same", version: "1.0.0",
  requiredEngineVersion: ">=0.1.0 <0.2.0", apiVersion: "0.1", entry: "main.ts", capabilities: ["runtime", "audio"],
  safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
  commands: ["bg", "bgm"].map((name) => ({id: `same.${name}`, displayName: `[${name}] on the facade`,
    await: false, rollback: "reversible", preview: "run", capabilities: name === "bgm" ? ["runtime", "audio"] : ["runtime"],
    parameters: [{name: "path", type: "string", required: true}]})),
  actions: [],
};

// Only the public facade: what any extension author has.
const main = `import {createPrismatiXContext, defineCommand} from "@prisx/prismatix-runtime";
const ctx = createPrismatiXContext();
defineCommand("same.bg", ({path}) => { ctx.stage.background(String(path), true); });
defineCommand("same.bgm", ({path}) => { ctx.audio.playBGM(String(path), {loop: true}); });
`;

const journey = (label, saveAndRollBack) => `
const shots = JSON.parse(process.env.PRISMATIX_FACADE_SHOTS);
const pick = (state) => ({background: state.stage.background, actors: state.stage.actors,
  music: state.audio.music, musicLoop: state.audio.musicLoop, musicPlaying: state.audio.musicPlaying});
async function settled(px, text) {
  await px.waitUntil((state) => state.dialogue.text.includes(text) && state.dialogue.finished && state.idle,
    {timeoutMs: 20_000});
  await px.sleep(800);
  return pick(await px.state());
}
export default async function scene(px) {
  const report = {};
  await px.waitFor({route: "title", idle: true}, {timeoutMs: 60_000});
  // Still pictures: the click-wait mark does not bob between the shots.
  await px.setting("reducedMotion", true);
  await px.jump(${JSON.stringify(label)});
  report.empty = await settled(px, "空");
  await px.advance();
  report.shown = await settled(px, "同じ");
  await px.screenshot(shots[${JSON.stringify(label)}]);
  if (${saveAndRollBack}) {
    await px.save(1);
    // Back across the extension's commands to the line before them.
    await px.input("rollback");
    report.rolledBack = await settled(px, "空");
    await px.load(1);
    report.loaded = await settled(px, "同じ");
    await px.screenshot(shots.loaded);
  }
  const {writeFile} = await import("node:fs/promises");
  await writeFile(shots.report + ${JSON.stringify(label)} + ".json", JSON.stringify(report));
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-facade-builtins-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Facade built-ins", id: "facade-builtins", empty: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  const folder = join(project, "Content", "Extensions", "same");
  await mkdir(folder, {recursive: true});
  await writeFile(join(folder, "same.pxextension"), JSON.stringify(manifest, null, 2));
  await writeFile(join(folder, "main.ts"), main);
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  delete settings.settings?.["player.splashes"];
  delete settings.uiEntryPoints?.splash;
  await writeFile(projectFile, JSON.stringify({...settings, resourceIncludes: ["Content/UI/PrismatiX"],
    extensions: ["Content/Extensions/same/same.pxextension"]}, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "builtin.mjs"), journey("start", false));
  await writeFile(join(project, "tests", "journeys", "facade.mjs"), journey("facade", true));
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shots = {start: join(scratch, "builtin.png"), facade: join(scratch, "facade.png"),
    loaded: join(scratch, "loaded.png"), report: join(scratch, "report-")};
  environment.PRISMATIX_FACADE_SHOTS = JSON.stringify(shots);
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  assert.equal(JSON.parse(test.stdout).ok, true, `${test.stdout}\n${test.stderr}`);
  const builtin = JSON.parse(await readFile(`${shots.report}start.json`, "utf8"));
  const facade = JSON.parse(await readFile(`${shots.report}facade.json`, "utf8"));
  assert.ok(builtin.shown.background.includes("PrismatiXEngine_Logo") && builtin.shown.musicPlaying,
    `the built-ins showed the picture and played the music: ${JSON.stringify(builtin)}`);
  // 1. The same game, and the same screen pixel for pixel.
  assert.deepEqual(facade.empty, builtin.empty, "both scenes start from the same game");
  assert.deepEqual(facade.shown, builtin.shown, "the facade leaves the game the built-ins leave");
  const [shownByBuiltins, shownByFacade, loaded] = await Promise.all([shots.start, shots.facade, shots.loaded]
    .map((path) => readFile(path)));
  assert.ok(shownByBuiltins.equals(shownByFacade), "the screenshots after the built-ins and after the facade are the same file");
  // 2. Rolled back across, and saved and loaded.
  assert.deepEqual(facade.rolledBack, facade.empty, "rolling back across the facade's commands puts back the game before them");
  assert.deepEqual(facade.loaded, facade.shown, "a save after the facade's commands loads into the same game");
  assert.ok(loaded.equals(shownByFacade), "the loaded screen is the same");
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: [bg] and [bgm] re-expressed on the public facade leave the same ` +
    "game, saved, loaded and rolled back\n");
} finally {
  // PRISMATIX_KEEP_SCRATCH=1 keeps the project and screenshots to look at.
  if (failed || process.env.PRISMATIX_KEEP_SCRATCH === "1") process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
