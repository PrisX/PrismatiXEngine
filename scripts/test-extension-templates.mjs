#!/usr/bin/env node
// Every `prismatix extension create --template` plays as created
// (docs/extensions.md, Templates): a Starter gets one extension of each
// kind, made by this checkout's CLI and left as written except for the
// native one's library, which CMake builds from the template's own
// CMakeLists.txt. Then, for each extension: validate, `extension pack`
// (the native one signed with a key made by `extension keygen`), and one
// QA Player journey through a Story that uses them all:
//
//   command   [tplCommand.roll sides=6 -> rolled] stores a number from 1 to 6
//   hud       [tplHud.add amount=3]: the hud.corner badge shows 3
//   effect    [effect tpl-effect-sepia]: the Stage's pixels turn sepia
//   text-tag  a line with [tpl-text-tag-hop]...[/tpl-text-tag-hop] shows its text
//   screen    [tplScreen.ask] puts the next [choice] on its screen; a click on its second option sets way "right"
//   native    [tplNative.hello name="Aoi" -> greeting] gets the C library's answer
//
// Needs a GPU device (the effect needs graphicsTier "gpu-effects"): ctest
// labels it gpu.
//
//   node scripts/test-extension-templates.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA> --cmake <cmake>

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdir, mkdtemp, readFile, readdir, rm, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

import {readPng} from "./png-pixels.mjs";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");

function options(argv) {
  const result = new Map();
  for (let index = 0; index < argv.length; index += 2) {
    const key = argv[index];
    const value = argv[index + 1];
    if (!key?.startsWith("--") || value === undefined) throw new Error(`Unexpected arguments: ${argv.join(" ")}`);
    result.set(key.slice(2), key === "--cmake" && !/[\\/]/u.test(value) ? value : resolve(value));
  }
  for (const name of ["cli", "packager", "player-qa", "cmake"])
    if (!result.has(name)) throw new Error(`--${name} is required`);
  return result;
}

const args = options(process.argv.slice(2));
const cli = args.get("cli");
const {createStarter} = await import(pathToFileURL(join(dirname(cli), "starter.js")).href);
const environment = {...process.env, SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"};

function run(command, commandArguments, cwd) {
  const result = spawnSync(command, commandArguments,
    {cwd, encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000, env: environment});
  if (result.status !== 0) {
    process.stderr.write(result.stdout ?? "");
    process.stderr.write(result.stderr ?? "");
    throw new Error(`${basename(command)} ${commandArguments.join(" ")} exited with ${result.status ?? result.signal}`);
  }
  return result;
}
const prismatix = (cliArguments) => run(process.execPath, [cli, ...cliArguments]);

const templates = ["command", "screen", "hud", "effect", "text-tag", "native"];

const story = `*start
[var rolled=0]
[var way=""]
[var greeting=""]
[bg street]
第一行。
[tplCommand.roll sides=6 -> rolled]
[tplHud.add amount=3]
[effect tpl-effect-sepia 0.2s amount=1]
擲好了。
靜止的一行，沒有動的字。
[wave]波浪波浪[/wave]之後不動。
[shake]震動震動[/shake]之後不動。
[tpl-text-tag-hop]跳跳跳跳[/tpl-text-tag-hop]之後不動。
[tplScreen.ask]
[choice]
- 左
  [set way = "left"]
- 右
  [set way = "right"]
[endchoice]
[tplNative.hello name="Aoi" -> greeting]
結束。
[end]
`;

const journey = `
import {writeFile} from "node:fs/promises";

export default async function extensionTemplates(px) {
  const problems = [];
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.advanceUntil({textContains: "第一行"}, {timeoutMs: 60_000});
  await px.waitFor({idle: true}, {timeoutMs: 10_000});
  await px.screenshot(process.env.PRISMATIX_TEMPLATE_BEFORE);
  await px.advanceUntil({textContains: "擲好了"}, {timeoutMs: 30_000});
  const rolled = await px.variable("rolled");
  if (!(Number.isInteger(rolled) && rolled >= 1 && rolled <= 6)) problems.push("command: rolled is " + JSON.stringify(rolled));
  const count = await px.uiData("ext.tplHud.count");
  if (count !== 3) problems.push("hud: ext.tplHud.count is " + JSON.stringify(count));
  const badgeControls = await px.controls("Badge");
  const badge = badgeControls.find((control) => control.name === "BadgeCount");
  const box = badgeControls.find((control) => control.name === "BadgeBox");
  if (!badge?.visible || badge.text !== "3") problems.push("hud: the count is " + JSON.stringify(badge));
  if (!box?.visible || box.rect?.width !== 150 || !(box.rect.x > 900 && box.rect.y < 60))
    problems.push("hud: the box is " + JSON.stringify(box) + " (want 150 wide at the top right)");
  await px.sleep(800);
  await px.screenshot(process.env.PRISMATIX_TEMPLATE_AFTER);
  // Three frames of each line once it is typed out, and where its text is.
  const lines = {still: "靜止的一行", wave: "波浪波浪", shake: "震動震動", hop: "跳跳跳跳"};
  const text = {};
  for (const [name, words] of Object.entries(lines)) {
    await px.advanceUntil({textContains: words}, {timeoutMs: 30_000});
    await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 10_000});
    await px.sleep(300);
    const box = (await px.controls()).find((control) => control.visible && (control.text ?? "").includes(words));
    if (box?.rect === undefined) problems.push(name + ": no control shows the line");
    text[name] = {rect: box?.rect, line: box?.text, frames: []};
    for (let frame = 0; frame < 3; frame++) {
      const file = process.env.PRISMATIX_TEMPLATE_FRAMES + "/" + name + "-" + frame + ".png";
      await px.screenshot(file);
      text[name].frames.push(file);
      await px.sleep(90);
    }
  }
  const window = (await px.state()).window;
  await writeFile(process.env.PRISMATIX_TEMPLATE_FRAMES + "/text.json", JSON.stringify({window, text}));
  await px.advanceUntil({choices: 2}, {timeoutMs: 30_000});
  await px.waitFor({modal: "tpl-screen.ask", frames: 5}, {timeoutMs: 10_000});
  // A save made on the screen loads back onto it.
  await px.save(3);
  await px.load(3);
  await px.waitFor({modal: "tpl-screen.ask", choices: 2, frames: 5}, {timeoutMs: 10_000});
  const askControls = (await px.controls()).filter((control) => control.name.startsWith("Ask"));
  const asked = askControls.map((control) => control.name + "=" + (control.text ?? ""));
  // The second option's button, picked with a real click.
  const right = askControls.filter((control) => control.name === "AskOption" && control.visible)[1];
  if (right?.rect === undefined) problems.push("screen: no second option on the screen (controls " + asked.join(", ") + ")");
  else await px.tap(right.rect.x + right.rect.width / 2, right.rect.y + right.rect.height / 2);
  await px.advanceUntil({textContains: "結束"}, {timeoutMs: 30_000});
  const way = await px.variable("way");
  if (way !== "right") problems.push("screen: way is " + JSON.stringify(way) + " (controls " + asked.join(", ") + ")");
  const greeting = await px.variable("greeting");
  if (greeting !== "Hello from C, Aoi!") problems.push("native: greeting is " + JSON.stringify(greeting));
  await px.log("extension-templates: " + JSON.stringify({rolled, count, badge: badge?.text, asked, way, greeting}));
  if (problems.length > 0) throw new Error(problems.join("; "));
}
`;

// The share of sample points, across the Stage above the text box, whose
// colour has sepia's proportions (g/r 0.69, b/r 0.40).
function sepiaShare(image) {
  let sepia = 0, counted = 0;
  for (let row = 1; row <= 4; row++)
    for (let column = 1; column <= 9; column++) {
      const [r, g, b] = image.pixel(Math.floor(image.width * column / 10), Math.floor(image.height * row / 10));
      if (r < 40 || r > 245) continue;
      counted++;
      if (Math.abs(g / r - 0.692) < 0.06 && Math.abs(b / r - 0.402) < 0.06) sepia++;
    }
  assert.ok(counted >= 10, `only ${counted} sample points are neither too dark nor too bright to judge`);
  return sepia / counted;
}

// How many pixels of a line's first glyphs (where each line has its tagged
// run; the click-wait mark after the text bobs) differ most between two of
// its frames. The rectangle is the text control's, with room for glyphs
// that hop.
async function textMotion(window, line) {
  const images = await Promise.all(line.frames.map((file) => readPng(file)));
  const scale = images[0].width / (window?.logicalWidth ?? images[0].width);
  const left = Math.max(0, Math.floor(line.rect.x * scale));
  const right = Math.min(images[0].width, Math.ceil((line.rect.x + Math.min(line.rect.width, 150)) * scale));
  const top = Math.max(0, Math.floor((line.rect.y - 16) * scale));
  const bottom = Math.min(images[0].height, Math.ceil((line.rect.y + line.rect.height + 16) * scale));
  let most = 0;
  for (let a = 0; a < images.length; a++)
    for (let b = a + 1; b < images.length; b++) {
      let changed = 0;
      for (let y = top; y < bottom; y++)
        for (let x = left; x < right; x++) {
          const [p, q] = [images[a].pixel(x, y), images[b].pixel(x, y)];
          if (Math.abs(p[0] - q[0]) + Math.abs(p[1] - q[1]) + Math.abs(p[2] - q[2]) > 48) changed++;
        }
      most = Math.max(most, changed);
    }
  return most;
}

const scratch = await mkdtemp(join(tmpdir(), "prismatix-extension-templates-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Extension templates", id: "extension-templates", placeholderArt: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  for (const template of templates)
    prismatix(["extension", "create", `tpl-${template}`, "--project", project,
      ...(template === "native" ? ["--native"] : ["--template", template])]);

  // The native template's library, built as its CMakeLists.txt says.
  const native = join(project, "Content", "Extensions", "tpl-native");
  const cmakeBuild = join(native, ".build");
  run(args.get("cmake"), ["-S", native, "-B", cmakeBuild, "-DCMAKE_BUILD_TYPE=Release"]);
  run(args.get("cmake"), ["--build", cmakeBuild, "--config", "Release"]);
  const manifest = JSON.parse(await readFile(join(native, "tpl-native.pxextension"), "utf8"));
  const built = Object.entries(manifest.native.libraries).filter(([, library]) => existsSync(join(native, library.path)));
  assert.equal(built.length, 1, `CMake built one platform's library: ${built.map(([platform]) => platform).join(", ") || "none"}`);
  const [[platform]] = built;
  assert.deepEqual(await readdir(join(native, "native", platform)), [basename(built[0][1].path)],
    "native/<platform>/ holds the library alone");

  // Custom effects need the GPU tier; the Story uses every template.
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  assert.deepEqual(settings.extensions, templates.map((template) =>
    `Content/Extensions/tpl-${template}/tpl-${template}.pxextension`), "create registers each extension");
  await writeFile(projectFile, JSON.stringify({...settings, graphicsTier: "gpu-effects"}, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  prismatix(["ids", project, "--write"]);
  const validated = prismatix(["validate", project]);
  // Only notes that the Starter's unused placeholder pictures are unused and,
  // where no built Runtime is found next to the CLI (CI), that screens were
  // not checked against one (PXCLI1042). No template uses an experimental call.
  const warnings = [...`${validated.stdout}\n${validated.stderr}`.matchAll(/^warning (PX[A-Z]+\d+)/gmu)].map((match) => match[1]);
  assert.deepEqual(warnings.filter((code) => !["PXBUILD1140", "PXCLI1042"].includes(code)), [],
    `validate warns only about unused pictures:\n${validated.stderr}`);

  // Each extension packs; the native one with a key of its own.
  const packs = join(scratch, "packs");
  const key = join(scratch, "keys", "native.pem");
  prismatix(["extension", "keygen", key]);
  for (const template of templates)
    prismatix(["extension", "pack", `tpl-${template}`, "--project", project, "--owner", "qa", "--output", packs,
      ...(template === "native" ? ["--signing-key", key] : [])]);
  const packed = (await readdir(packs)).filter((name) => name.endsWith(".pxext")).sort();
  assert.deepEqual(packed, [...templates.map((template) => `qa-tpl-${template}-1.0.0.pxext`),
    `qa-tpl-native-1.0.0-native-${platform}.pxext`].sort(), "every extension packs, the native one with its library");

  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "extension-templates.mjs"), journey);
  const output = join(scratch, "qa");
  prismatix(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  environment.PRISMATIX_TEMPLATE_BEFORE = join(scratch, "before-effect.png");
  environment.PRISMATIX_TEMPLATE_AFTER = join(scratch, "after-effect.png");
  environment.PRISMATIX_TEMPLATE_FRAMES = join(scratch, "frames");
  await mkdir(environment.PRISMATIX_TEMPLATE_FRAMES, {recursive: true});
  const test = prismatix(["test", "--project", project, "--package", output, "--json", "--data-root", join(scratch, "data")]);
  const report = JSON.parse(test.stdout);
  assert.equal(report.ok, true, `${test.stdout}\n${test.stderr}`);
  const [before, after] = [sepiaShare(await readPng(environment.PRISMATIX_TEMPLATE_BEFORE)),
    sepiaShare(await readPng(environment.PRISMATIX_TEMPLATE_AFTER))];
  assert.ok(before < 0.5 && after > 0.9, `the effect turns the Stage sepia: ${before} of the points before, ${after} after`);
  // A still line's text stays put between frames; [wave], [shake] and the
  // template's tag move theirs.
  const {window, text} = JSON.parse(await readFile(join(environment.PRISMATIX_TEMPLATE_FRAMES, "text.json"), "utf8"));
  const motion = {};
  for (const [name, line] of Object.entries(text)) motion[name] = await textMotion(window, line);
  assert.ok(motion.still <= 4, `the still line's text does not move between frames (${motion.still} pixels changed)`);
  for (const name of ["wave", "shake", "hop"])
    assert.ok(motion[name] >= 30, `[${name}] moves its glyphs between frames (${motion[name]} pixels changed; ` +
      `the text is ${JSON.stringify(text[name].line)} at ${JSON.stringify(text[name].rect)})`);
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: ${templates.length} templates validate, pack and play ` +
    `(native library for ${platform}; sepia ${before.toFixed(2)} -> ${after.toFixed(2)}; ` +
    `text motion ${JSON.stringify(motion)})\n`);
} finally {
  if (failed) process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
