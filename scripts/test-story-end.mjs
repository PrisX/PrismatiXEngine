#!/usr/bin/env node
// What follows the Story's end, played with the QA Player through `prismatix
// test`, the way a reader plays it: Enter on each line, a choice, then Enter
// on the last line.
//
//   1. With no player.navigation, a click past the last line returns to the
//      title (the default), and one click on its Start begins the story again.
//   2. With afterStoryEnd "stay" the last line stays on screen, the game
//      stays, and it shows no click-wait mark either.
//
// The project is an empty Starter, created by this script with this checkout's
// tools, with a Story of narration, a two-option choice, narration and [end].
//
//   node scripts/test-story-end.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA>

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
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

function runCli(cliArguments, expectedStatus = 0) {
  const result = spawnSync(process.execPath, [cli, ...cliArguments],
    {encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000});
  if (result.status !== expectedStatus) {
    process.stderr.write(result.stdout ?? "");
    process.stderr.write(result.stderr ?? "");
    throw new Error(`prismatix ${cliArguments.join(" ")} exited with ${result.status ?? result.signal}`);
  }
  return result;
}

const story = `; @prismatix-ids
*start
故事從這裡開始。
[choice]
- 往左走
  你走向左邊。
- 往右走
  你走向右邊。
[endchoice]
結束了。
[end]
`;

// PRISMATIX_STORY_END: "title" or "stay", what the journey expects.
const journey = `
export default async function storyEnd(px) {
  const expected = process.env.PRISMATIX_STORY_END;
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", dialogueActive: true, textContains: "故事從這裡開始"}, {timeoutMs: 30_000});
  const enter = () => px.input("advance");
  // Each line is read to its end before the reader goes on.
  const read = (text) => px.waitFor({textContains: text, idle: true}, {timeoutMs: 15_000});
  await read("故事從這裡開始");
  await enter();
  await px.waitFor({choices: 2}, {timeoutMs: 15_000});
  await px.choose(1);
  await read("你走向右邊");
  await enter();
  const last = await read("結束了");
  if (last.appState !== "game") throw new Error("the game left before its last line");
  // The last line waits for the reader; nothing leaves it by itself.
  await px.waitFor({appState: "game", vmState: "waitingClick", textContains: "結束了", stable: 30}, {timeoutMs: 15_000});
  if (expected === "title") {
    // The reader clicks past the last line with the mouse, in the middle of the screen.
    await px.tap(640, 240);
    await px.waitFor({appState: "title", frames: 10}, {timeoutMs: 15_000});
    await px.log("story-end: returned to the title");
    // One click on New Game starts the game again: the first click on the
    // title after [end] used to be reported as only highlighting the item.
    const start = (await px.controls("Start")).find((control) => control.name === "Start");
    if (!start?.rect || start.rect.width <= 0) throw new Error("the title has no Start button to click: " + JSON.stringify(start));
    await px.tap(start.rect.x + start.rect.width / 2, start.rect.y + start.rect.height / 2);
    await px.waitFor({appState: "game", textContains: "故事從這裡開始"}, {timeoutMs: 15_000});
    await px.log("story-end: one click on the title's Start began the story");
    return;
  }
  // The reader presses Enter on the last line.
  await enter();
  await px.waitFor({vmState: "finished", frames: 30}, {timeoutMs: 15_000});
  const state = await px.state();
  if (state.appState !== "game" || !state.dialogue.text.includes("結束了"))
    throw new Error("afterStoryEnd stay left the last line: " + JSON.stringify({appState: state.appState, dialogue: state.dialogue}));
  const mark = await px.uiData("dialogue.waiting");
  if (mark !== false) throw new Error("the finished story still shows a click-wait mark: " + JSON.stringify(mark));
  // Another Enter changes nothing.
  await enter();
  if ((await px.state()).appState !== "game") throw new Error("afterStoryEnd stay left the game on Enter");
  await px.log("story-end: the last line stayed");
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-story-end-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Story end", id: "story-end", empty: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  await writeFile(join(project, "Story", "main.pxstory"), story);
  // The new lines get their save identities, as an author's tools give them.
  runCli(["ids", project, "--sync", "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "story-end.mjs"), journey);
  const manifestPath = join(project, "prismatix.json");
  const manifest = JSON.parse(await readFile(manifestPath, "utf8"));

  for (const expected of ["title", "stay"]) {
    if (expected === "stay")
      await writeFile(manifestPath, JSON.stringify({...manifest, settings: {...manifest.settings,
        "player.navigation": {afterStoryEnd: "stay"}}}, null, 2));
    const output = join(scratch, `qa-${expected}`);
    runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
      "--output", output, "--no-transcode"]);
    process.env.PRISMATIX_STORY_END = expected;
    const test = runCli(["test", "--project", project, "--package", output, "--json",
      "--data-root", join(scratch, `data-${expected}`)]);
    const report = JSON.parse(test.stdout);
    assert.equal(report.ok, true, `${expected}: ${test.stdout}\n${test.stderr}`);
  }
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: the story's end returns to the title, or stays when asked\n`);
} finally {
  if (failed) process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
