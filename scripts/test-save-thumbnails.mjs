#!/usr/bin/env node
// Every save's picture is the Stage as the player left it (docs/ui-reference.md,
// Saving and loading), played with the QA Player through `prismatix test`:
//
//   1. A quick save and a save from the Save screen have the same picture:
//      on an empty Stage both are black, so their PNGs are the same size
//      (the Player logs each save's thumbnail size). A quick save used to
//      take the message window with it.
//   2. The Save screen opened through screen.open, or from the Load screen,
//      takes its picture as its own action does: the slot has one.
//   3. Once a background is up, a quick save and a save from the Save screen
//      both picture it: their PNGs are the same size and far larger than
//      the empty Stage's flat one.
//   4. A quick save and a quick load say so on screen, in the game's
//      language (stock text hud.quickSaved, hud.quickLoaded); a quick load
//      with no quick save says there is none instead of asking.
//
// The project is a Starter with the built-in placeholder art, created by
// this script with this checkout's tools, with a Story of three lines on an
// empty Stage and one on a background.
//
//   node scripts/test-save-thumbnails.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA>

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {createHash} from "node:crypto";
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

function runCli(cliArguments) {
  const result = spawnSync(process.execPath, [cli, ...cliArguments],
    {encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000});
  if (result.status !== 0) {
    process.stderr.write(result.stdout ?? "");
    process.stderr.write(result.stderr ?? "");
    throw new Error(`prismatix ${cliArguments.join(" ")} exited with ${result.status ?? result.signal}`);
  }
  return result;
}

// A new Story: \`ids --write\` gives its lines their identities.
const story = `*start
故事從這裡開始。
第二行。
第三行。
[bg room]
背景出現了。
[end]
`;

const journey = `
export default async function saveThumbnails(px) {
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "故事從這裡開始", idle: true}, {timeoutMs: 30_000});
  // A confirmation, when the look asks one, is accepted.
  const confirm = async () => {
    await px.waitFor({frames: 2});
    if (await px.uiData("dialog.visible").catch(() => false) === true) await px.action("dialog.accept");
  };
  // A save is written over the next frames, more of them on a slow software
  // renderer: wait for what is checked, up to 15 s, instead of a frame count.
  const eventually = async (describe, probe) => {
    const deadline = Date.now() + 15_000;
    for (;;) {
      const seen = await probe();
      if (seen.ok) return seen.value;
      if (Date.now() >= deadline) throw new Error(describe + " (last seen: " + JSON.stringify(seen.value) + ")");
      await px.sleep(32);
    }
  };
  const slot = (number, describe) => eventually(describe, async () => {
    const value = (await px.uiData("saveLoad.slots")).find((item) => item.argument === String(number));
    return {ok: value?.occupied === true && Boolean(value.image), value};
  });
  const saveScreen = () => px.waitUntil((state) => !state.busy.pendingSaveScreen && state.ui.screen === "save",
    {timeoutMs: 10_000});

  // PRISMATIX_SAVE_THUMBNAILS_SHOTS=<folder>: also keep pictures of the
  // notices and of the Load screen's slots, to look at.
  const shots = process.env.PRISMATIX_SAVE_THUMBNAILS_SHOTS;
  const shot = async (name) => { if (shots) await px.screenshot(shots + "/" + name + ".png"); };
  const notice = async (expected) => {
    await eventually("the quick save or load did not say " + JSON.stringify(expected), async () => {
      const text = await px.uiData("notice.text");
      return {ok: text === expected, value: text};
    });
    await px.waitFor({frames: 2});
    await shot("notice-" + expected);
    await px.setUiData("notice.text", "");
  };
  if (!(await px.controls("SaveNotice")).some((control) => control.name === "SaveNotice"))
    throw new Error("the stock HUD has no SaveNotice");
  // No quick save yet: Q.Load says so, without asking first.
  await px.action("load.quick");
  if (await px.uiData("dialog.visible").catch(() => false) === true) throw new Error("Q.Load asked to load a quick save that is not there");
  await notice("還沒有快速存檔");

  // The message window shows the line while the quick save is made.
  await px.action("save.quick");
  await confirm();
  await notice("已快速存檔");

  // The Save screen through screen.open, not its own action.
  await px.action("screen.open", "save");
  await saveScreen();
  await px.action("save.slot", 3);
  await confirm();
  await slot(3, "a save from the Save screen opened by screen.open has no picture");
  await px.action("overlay.close");
  await px.waitFor({frames: 3});

  // From the Load screen to the Save screen.
  await px.action("load.open");
  await px.waitUntil((state) => state.ui.screen === "load", {timeoutMs: 10_000});
  await px.action("save.open");
  await saveScreen();
  await px.action("save.slot", 4);
  await confirm();
  await slot(4, "a save from the Save screen opened from the Load screen has no picture");
  await px.action("overlay.close");
  await px.waitFor({frames: 3});

  // On the background: a quick save, then the Save screen.
  await px.advanceUntil({textContains: "背景出現了"}, {timeoutMs: 30_000});
  await px.waitFor({textContains: "背景出現了", idle: true, frames: 30}, {timeoutMs: 30_000});
  await px.action("save.quick");
  await confirm();
  await notice("已快速存檔");
  await px.action("screen.open", "save");
  await saveScreen();
  await px.action("save.slot", 5);
  await confirm();
  await slot(5, "a save from the Save screen on the background has no picture");
  await px.action("overlay.close");
  await px.waitFor({frames: 3});
  await px.action("load.open");
  await px.waitUntil((state) => state.ui.screen === "load", {timeoutMs: 10_000});
  await px.waitFor({frames: 10});
  await shot("load-screen");
  await px.action("overlay.close");
  await px.waitFor({frames: 3});
  // Q.Load loads it and says so.
  await px.action("load.quick");
  await confirm();
  await notice("已讀取快速存檔");
  await px.log("save-thumbnails: every save has its picture");
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-save-thumbnails-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Save thumbnails", id: "save-thumbnails", placeholderArt: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  // A Story of its own: the placeholder Story's line identities go with it.
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "save-thumbnails.mjs"), journey);
  const output = join(scratch, "qa");
  runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const dataRoot = join(scratch, "data");
  const test = runCli(["test", "--project", project, "--package", output, "--json", "--data-root", dataRoot]);
  const report = JSON.parse(test.stdout);
  assert.equal(report.ok, true, `${test.stdout}\n${test.stderr}`);

  // The Player logs each save with its thumbnail's size.
  const hash = createHash("sha256").update("save-thumbnails").digest("hex");
  const log = await readFile(join(dataRoot, `Game ${hash}`, "logs", "PrismatiXPlayer.log"), "utf8");
  const thumbs = (slot) => {
    const sizes = [...log.matchAll(new RegExp(`Saved slot ${slot} \\(thumb (\\d+) bytes\\)`, "gu"))]
      .map((match) => Number(match[1]));
    assert.ok(sizes.length > 0, `slot ${slot} was not saved:\n${log}`);
    return sizes;
  };
  const [[quick, quickOnBackground], [third], [fourth], [fifth]] = [thumbs(0), thumbs(3), thumbs(4), thumbs(5)];
  assert.ok(third > 0, "the save from the Save screen has a picture");
  assert.equal(quick, third, "the quick save's picture is the Stage alone, as the Save screen's is");
  assert.equal(fourth, third, "the Save screen from the Load screen takes the same picture");
  // The empty Stage is one flat colour; the background is a picture.
  assert.ok(quickOnBackground > 2 * third, `the quick save on the background has its picture (${quickOnBackground} bytes, empty Stage ${third})`);
  assert.equal(fifth, quickOnBackground, "the Save screen on the background takes the same picture as the quick save");
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: a quick save and the Save screen take the same Stage picture, ` +
    "and quick save and load say so\n");
} finally {
  if (failed) process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
