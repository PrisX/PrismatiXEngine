#!/usr/bin/env node
// A chapter card as PrismatiX Studio's presets make it (a screen at route
// "chapter" binding chapter.title, its whole face a Dismiss button running
// overlay.close), opened by the Story with [ui route=chapter operation=push],
// played in the QA Player through `prismatix test`:
//
//   1. The card shows the title of the [chapter] that ran just before it,
//      not the one of the line before (chapter.title used to follow only
//      the HUD's lines).
//   2. Its Dismiss button and Escape both go back to the HUD and the Story
//      goes on (they used to do nothing on a pushed screen).
//   3. As the Story's very first command it shows (the HUD used to replace
//      it when the game started).
//
// A 37-character title fits the card's box with minFontSize, textOverflow
// and maxLines, and a 19-character speaker name fits the stock name plate.
//
//   node scripts/test-chapter-card-journey.mjs --cli packages/cli/dist/src/cli.js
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

const longTitle = "第一章　在星光墜落的海岸線上，我們與那個被遺忘的約定再次相遇了一次又一次。";
const speaker = "アーデルハイト・フォン・アイゼンベルク";
assert.equal([...longTitle].length, 37);
assert.equal([...speaker].length, 19);

const story = `*start
[chapter ${longTitle}]
[ui route=chapter operation=push]
第一行。
[chapter 第二章　燈塔]
[ui route=chapter operation=push]
@lady 第二行。
[end]
`;

const card = `// A chapter card as PrismatiX Studio's presets make it.
import {Button, Group, Scene, Text} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="Chapter" width={1280} height={720}>
    <Group name="ChapterRoot" fill style={{background: "#0B0F16FF"}}>
      <Text name="ChapterTitle" position={[107, 320]} size={[1066, 67]} fontSize={39} wrap
        horizontalAlignment="Center" verticalAlignment="Center" bind={{text: "chapter.title"}}
        minFontSize={24} textOverflow="ellipsis" maxLines={2} />
      <Button name="Dismiss" fill text="" style={{background: "#00000000"}} action="overlay.close" focusMode="All" />
    </Group>
  </Scene>
);
`;

const journey = `
const shots = JSON.parse(process.env.PRISMATIX_CHAPTER_SHOTS);
async function card(px) {
  const control = (await px.controls("ChapterTitle")).find((item) => item.name === "ChapterTitle");
  return {text: control?.text, fit: control?.fit, rect: control?.rect};
}
export default async function chapterCard(px) {
  const problems = [];
  const report = {};
  await px.waitFor({route: "title", idle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  // 3. The Story's first command opens the card.
  const opened = await px.waitFor({route: "chapter", frames: 10}, {timeoutMs: 15_000}).then(() => true, () => false);
  if (!opened) problems.push("the card that is the Story's first command never showed");
  await px.sleep(500);
  await px.screenshot(shots.first);
  // 1. With the title of the [chapter] just run, fitted to its box.
  report.first = await card(px);
  if (report.first.text !== ${JSON.stringify(longTitle)}) problems.push("first card: " + JSON.stringify(report.first));
  // The game has finished starting (the title's fade out, which a slow
  // machine is still in when the card shows) before the player goes on.
  await px.waitFor({appState: "game"}, {timeoutMs: 15_000});
  // 2. The full-screen Dismiss goes back to the HUD; the Story goes on.
  if (opened) {
    await px.click("Dismiss");
    const back = await px.waitFor({route: "hud", frames: 5}, {timeoutMs: 10_000}).then(() => true, () => false);
    if (!back) problems.push("Dismiss left the card open");
  }
  await px.advanceUntil({textContains: "第一行"}, {timeoutMs: 20_000});
  await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 10_000});
  await px.advance();
  const second = await px.waitFor({route: "chapter", frames: 10}, {timeoutMs: 15_000}).then(() => true, () => false);
  if (!second) problems.push("the second card never showed");
  report.second = await card(px);
  if (report.second.text !== "第二章　燈塔") problems.push("second card: " + JSON.stringify(report.second));
  // 2. Escape goes back too.
  await px.key("Escape");
  const escaped = await px.waitFor({route: "hud", frames: 5}, {timeoutMs: 10_000}).then(() => true, () => false);
  if (!escaped) problems.push("Escape left the card open");
  await px.advanceUntil({textContains: "第二行"}, {timeoutMs: 20_000});
  await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 10_000});
  await px.sleep(300);
  await px.screenshot(shots.speaker);
  report.speaker = (await px.controls("Speaker")).find((item) => item.name === "Speaker");
  await px.log("chapter-card " + JSON.stringify(report));
  if (problems.length > 0) throw new Error(problems.join("; "));
  const {writeFile} = await import("node:fs/promises");
  await writeFile(shots.report, JSON.stringify(report));
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-chapter-card-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Chapter card", id: "chapter-card", empty: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  await writeFile(join(project, "Content", "UI", "Chapter.tsx"), card);
  await mkdir(join(project, "Characters"), {recursive: true});
  await writeFile(join(project, "Characters", "lady.pxcharacter"), JSON.stringify({format: "PrismatiXCharacter",
    schemaRevision: 1, revision: 1, displayName: speaker, aliases: ["lady"], expressions: []}, null, 2));
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  delete settings.settings?.["player.splashes"];
  delete settings.uiEntryPoints?.splash;
  await writeFile(projectFile, JSON.stringify({...settings,
    uiEntryPoints: {...settings.uiEntryPoints, chapter: "Content/UI/Chapter.tsx"},
    characters: [{alias: "lady", displayName: speaker, source: "Characters/lady.pxcharacter"}]}, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "chapter-card.mjs"), journey);
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shots = {first: join(scratch, "first-card.png"), speaker: join(scratch, "speaker.png"),
    report: join(scratch, "report.json")};
  environment.PRISMATIX_CHAPTER_SHOTS = JSON.stringify(shots);
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  assert.equal(JSON.parse(test.stdout).ok, true, `${test.stdout}\n${test.stderr}`);
  const report = JSON.parse(await readFile(shots.report, "utf8"));
  // The long title fits its box: shrunk, on at most two lines, and what is
  // shown is the title (cut with an ellipsis only where it must be).
  assert.ok(report.first.fit && report.first.fit.fontSize >= 24 && report.first.fit.fontSize < 39,
    `the title shrinks to fit: ${JSON.stringify(report.first)}`);
  // The speaker's name fits the stock name plate.
  assert.ok(report.speaker?.fit, `the name plate fits its name: ${JSON.stringify(report.speaker)}`);
  assert.ok(report.speaker.fit.shownText.startsWith(speaker.slice(0, 6)), JSON.stringify(report.speaker));
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: the chapter card shows its [chapter], as the Story's first ` +
    "command too, and Dismiss and Escape go back to the HUD\n");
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
