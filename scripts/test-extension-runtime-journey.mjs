#!/usr/bin/env node
// An extension written against the public facade (@prisx/prismatix-runtime)
// in a running game, played with the QA Player through `prismatix test`
// (docs/extensions.md):
//
//   1. ctx.net.fetch reaches a real HTTP server: this script serves
//      http://127.0.0.1:<port>/score, the manifest declares that origin, and
//      the command's answer reaches the Story's variable. The server sees the
//      request as the extension wrote it.
//   2. Drawing inside the Stage: a green "stage-back" band and a blue
//      "stage-front" square around a character standing at the centre. In a
//      screenshot the band shows beside the character but not over it, the
//      square shows over it; after [camera zoom=2] both are twice as large
//      about the centre, as the character is.
//   3. A line filter (ctx.session.filterLines) rewrites a line with a text
//      tag; the message and the backlog on screen show the filtered text,
//      and the backlog keeps the tag.
//   4. UI slots: the extension's button joins the stock title menu under
//      Quit (title.menu) and the quick menu's row left of its first word
//      (hud.quick-menu); clicking the HUD one runs the extension's Action.
//   5. A line a command's handler shows (ctx.session.say) is clicked past by
//      advanceUntil like any other line, and the handler then goes on.
//
// The project is a Starter with the built-in placeholder art, created by
// this script with this checkout's tools.
//
//   node scripts/test-extension-runtime-journey.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA>

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createServer} from "node:http";
import {mkdir, mkdtemp, readFile, rm, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";
import {inflateSync} from "node:zlib";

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

// The server answers on this event loop, so the CLI runs as a child process
// without blocking it.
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

const story = `*start
[var score=""]
[var rang=0]
[var said=0]
[direction off]
[bg sky transition=none]
[show mannequin_a neutral center transition=none]
[draw.boxes]
我養了一隻[wave]貓[/wave]。
[net.score]
分數是{score}。
[say.line]
說完了。
[camera zoom=2 duration=0]
放大了。
[end]
`;

const manifestFor = (origin) => ({
  format: "PrismatiXExtension", schemaRevision: 1, language: "typescript", id: "journey", version: "1.0.0",
  apiVersion: "0.1", requiredEngineVersion: ">=0.1.0-0", entry: "main.ts",
  capabilities: ["runtime", "render", "ui", "net"], net: {origins: [origin]},
  safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
  commands: [
    {id: "draw.boxes", displayName: "Boxes", await: false, rollback: "transient", parameters: []},
    {id: "net.score", displayName: "Score", await: true, rollback: "boundary", parameters: []},
    {id: "say.line", displayName: "Say", await: true, rollback: "boundary", parameters: []},
  ],
  actions: [{id: "journey.ring", displayName: "Ring", parameters: []}],
  slots: [{slot: "title.menu", screen: "ui/TitleSlot.tsx"}, {slot: "hud.quick-menu", screen: "ui/QuickSlot.tsx"}],
});

const titleSlot = `import {Button, Scene} from "@prisx/prismatix-authoring-sdk";
export default (
  <Scene name="TitleSlot" width={1280} height={720}>
    <Button name="TitleExtra" size={[220, 36]} fontSize={18} text="Phone" action={{id: "journey.ring"}} />
  </Scene>
);
`;
const quickSlot = `import {Button, Scene} from "@prisx/prismatix-authoring-sdk";
export default (
  <Scene name="QuickSlot" width={1280} height={720}>
    <Button name="PhoneSlot" size={[70, 32]} fontSize={14} text="Phone" action={{id: "journey.ring"}}
      accessibilityLabel="Open the phone" />
  </Scene>
);
`;

const script = `import {createPrismatiXContext, defineAction, defineCommand} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();
declare const SERVER: string;

ctx.session.filterLines((line) => line.text.includes("貓") ? line.text.replace("貓", "狗") : undefined);

defineCommand("draw.boxes", () => {
  // A wide band across the character's chest, behind it; a square over it.
  ctx.renderer.upsert("band", {kind: "rect", phase: "stage-back", bounds: {x: 0, y: 260, w: 1280, h: 40},
    color: {r: 0, g: 255, b: 0, a: 255}});
  ctx.renderer.upsert("square", {kind: "rect", phase: "stage-front", bounds: {x: 620, y: 330, w: 40, h: 40},
    color: {r: 0, g: 0, b: 255, a: 255}});
});

defineAction("journey.ring", () => {
  ctx.variables.set("rang", Number(ctx.variables.get("rang") ?? 0) + 1);
});

defineCommand("say.line", async () => {
  await ctx.session.say("電話響了。");
  ctx.variables.set("said", 1);
});

defineCommand("net.score", async () => {
  const answer = await ctx.net.fetch(SERVER + "/score?player=aoi", {method: "POST", body: "{\\"n\\":1}",
    headers: {"Content-Type": "application/json", "X-Game": "journey"}});
  const value = answer.ok ? String((answer.json() as {score: number}).score) : "error " + answer.error;
  ctx.variables.set("score", value);
});
`;

const journey = `
export default async function extensionRuntime(px) {
  const shots = JSON.parse(process.env.PRISMATIX_JOURNEY_SHOTS);
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  const titleControls = await px.controls();
  const quit = titleControls.find((control) => control.name === "Quit");
  const titleExtra = titleControls.find((control) => control.name === "TitleExtra");
  await px.log("journey: title slot " + JSON.stringify(titleExtra) + " under " + JSON.stringify(quit));
  if (!titleExtra?.visible || !quit?.rect || !(titleExtra.rect.y >= quit.rect.y + quit.rect.height))
    throw new Error("the title.menu slot's button is not under Quit: " + JSON.stringify(titleExtra));
  await px.screenshot(shots.title);
  await px.action("game.start");
  const filtered = await px.advanceUntil({textContains: "我養了一隻"}, {timeoutMs: 60_000});
  await px.waitFor({idle: true}, {timeoutMs: 20_000}).catch(() => undefined);
  await px.log("journey: line " + JSON.stringify(filtered.dialogue.text));
  if (!filtered.dialogue.text.includes("狗") || filtered.dialogue.text.includes("貓"))
    throw new Error("the line filter did not rewrite the message: " + filtered.dialogue.text);
  await px.screenshot(shots.rest);
  const hudControls = await px.controls();
  const phone = hudControls.find((control) => control.name === "PhoneSlot");
  const first = hudControls.find((control) => control.name === "Quick0");
  await px.log("journey: quick-menu slot " + JSON.stringify(phone) + " before " + JSON.stringify(first));
  if (!phone?.visible || !phone.button || !first?.rect || Math.abs(phone.rect.y - first.rect.y) > 1 ||
      !(phone.rect.x + phone.rect.width <= first.rect.x && phone.rect.x + phone.rect.width >= first.rect.x - 8))
    throw new Error("the hud.quick-menu slot's button is not just left of the quick menu: " + JSON.stringify(phone));
  await px.click("PhoneSlot");
  const rang = await px.variable("rang");
  if (Number(rang) !== 1) throw new Error("the slot's button did not run the Action: " + JSON.stringify(rang));
  const scored = await px.advanceUntil({textContains: "分數是"}, {timeoutMs: 60_000});
  await px.log("journey: score line " + JSON.stringify(scored.dialogue.text));
  const score = await px.variable("score");
  if (String(score) !== "42") throw new Error("ctx.net.fetch gave " + JSON.stringify(score));
  await px.action("backlog.open");
  await px.waitFor({modal: "backlog", idle: true}, {timeoutMs: 20_000}).catch(() => undefined);
  const texts = (await px.controls()).filter((control) => control.visible && control.text)
    .map((control) => control.text);
  await px.log("journey: backlog " + JSON.stringify(texts));
  if (!texts.some((text) => text.includes("狗")) || texts.some((text) => text.includes("貓")))
    throw new Error("the backlog does not show the filtered line: " + JSON.stringify(texts));
  if (!texts.some((text) => text.includes("[wave]狗[/wave]")))
    throw new Error("the backlog's line lost its text tag: " + JSON.stringify(texts));
  await px.screenshot(shots.backlog);
  await px.route("closeModal", "backlog");
  await px.waitFor({modal: "", idle: true}, {timeoutMs: 20_000}).catch(() => undefined);
  const afterSay = await px.advanceUntil({textContains: "說完了"}, {timeoutMs: 60_000});
  await px.log("journey: after the handler's line " + JSON.stringify(afterSay.dialogue.text));
  if (Number(await px.variable("said")) !== 1)
    throw new Error("advanceUntil passed the handler's line but the handler did not go on");
  await px.advanceUntil({textContains: "放大了"}, {timeoutMs: 60_000});
  await px.waitFor({idle: true}, {timeoutMs: 20_000}).catch(() => undefined);
  await px.screenshot(shots.zoomed);
}
`;

// RGB(A) pixels of an 8-bit PNG (the Player's screenshots).
async function readPng(file) {
  const png = await readFile(file);
  let at = 8, width = 0, height = 0, type = 0, depth = 0;
  const data = [];
  while (at < png.length) {
    const length = png.readUInt32BE(at), kind = png.toString("latin1", at + 4, at + 8);
    const body = png.subarray(at + 8, at + 8 + length);
    if (kind === "IHDR") [width, height, depth, type] = [body.readUInt32BE(0), body.readUInt32BE(4), body[8], body[9]];
    if (kind === "IDAT") data.push(body);
    at += 12 + length;
  }
  assert.ok(depth === 8 && (type === 2 || type === 6), `unexpected PNG colour type ${type}, depth ${depth}`);
  const channels = type === 6 ? 4 : 3, stride = width * channels;
  const raw = inflateSync(Buffer.concat(data));
  const pixels = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    const filter = raw[y * (stride + 1)];
    for (let x = 0; x < stride; x++) {
      const value = raw[y * (stride + 1) + 1 + x];
      const left = x >= channels ? pixels[y * stride + x - channels] : 0;
      const up = y > 0 ? pixels[(y - 1) * stride + x] : 0;
      const corner = x >= channels && y > 0 ? pixels[(y - 1) * stride + x - channels] : 0;
      const guess = left + up - corner;
      const [a, b, c] = [Math.abs(guess - left), Math.abs(guess - up), Math.abs(guess - corner)];
      const paeth = a <= b && a <= c ? left : b <= c ? up : corner;
      pixels[y * stride + x] = (value + [0, left, up, (left + up) >> 1, paeth][filter]) & 255;
    }
  }
  // In the game's 1280x720 coordinates, whatever the window's size.
  const sx = width / 1280, sy = height / 720;
  return {width, height,
    pixel: (x, y) => {
      const at = Math.floor(y * sy) * stride + Math.floor(x * sx) * channels;
      return [...pixels.subarray(at, at + 3)];
    }};
}

const green = ([r, g, b]) => g > 200 && r < 60 && b < 60;
const blue = ([r, g, b]) => b > 200 && r < 60 && g < 60;

// The score server: one origin, the extension's only one.
const requests = [];
const server = createServer((request, response) => {
  let body = "";
  request.on("data", (chunk) => { body += chunk; });
  request.on("end", () => {
    requests.push({method: request.method, url: request.url, headers: request.headers, body});
    response.writeHead(200, {"Content-Type": "application/json"});
    response.end(JSON.stringify({score: 42}));
  });
});
await new Promise((accept) => server.listen(0, "127.0.0.1", accept));
const origin = `http://127.0.0.1:${server.address().port}`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-extension-journey-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Extension journey", id: "extension-journey", placeholderArt: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  const extension = join(project, "Extensions", "journey");
  await mkdir(extension, {recursive: true});
  await writeFile(join(extension, "journey.pxextension"), JSON.stringify(manifestFor(origin), null, 2));
  await mkdir(join(extension, "ui"), {recursive: true});
  await writeFile(join(extension, "ui", "TitleSlot.tsx"), titleSlot);
  await writeFile(join(extension, "ui", "QuickSlot.tsx"), quickSlot);
  await writeFile(join(extension, "main.ts"), script.replace("declare const SERVER: string;",
    `const SERVER = ${JSON.stringify(origin)};`));
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  await writeFile(projectFile, JSON.stringify({...settings, extensions: ["Extensions/journey/journey.pxextension"]},
    null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "extension-runtime.mjs"), journey);
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shots = {title: join(scratch, "title.png"), rest: join(scratch, "rest.png"), backlog: join(scratch, "backlog.png"),
    zoomed: join(scratch, "zoomed.png")};
  environment.PRISMATIX_JOURNEY_SHOTS = JSON.stringify(shots);
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  const report = JSON.parse(test.stdout);
  assert.equal(report.ok, true, `${test.stdout}\n${test.stderr}`);

  // 1. The request as the extension wrote it, once (the journal answers a replay).
  assert.equal(requests.length, 1, `one request reached the server: ${JSON.stringify(requests)}`);
  const [sent] = requests;
  assert.equal(sent.method, "POST");
  assert.equal(sent.url, "/score?player=aoi");
  assert.equal(sent.body, "{\"n\":1}");
  assert.equal(sent.headers["x-game"], "journey");
  assert.equal(sent.headers.cookie, undefined, "no cookies");

  // 2. At rest: the band (y 260-300) beside the character, not over it; the
  // square (620-660 x 330-370) over it.
  const rest = await readPng(shots.rest);
  assert.ok(green(rest.pixel(120, 280)) && green(rest.pixel(1160, 280)),
    `the stage-back band is drawn beside the character (${rest.pixel(120, 280)}, ${rest.pixel(1160, 280)})`);
  assert.ok(!green(rest.pixel(640, 280)), `the character stands in front of the band (${rest.pixel(640, 280)})`);
  assert.ok(blue(rest.pixel(640, 350)), `the stage-front square is over the character (${rest.pixel(640, 350)})`);
  assert.ok(!blue(rest.pixel(690, 350)), `the square is 40 pixels wide at rest (${rest.pixel(690, 350)})`);
  assert.ok(!green(rest.pixel(60, 200)), `the band is not at y 200 at rest (${rest.pixel(60, 200)})`);
  // After [camera zoom=2] about the centre (640, 360): the square spans
  // 600-680 x 300-380 and the band 160-240.
  const zoomed = await readPng(shots.zoomed);
  assert.ok(blue(zoomed.pixel(605, 305)) && blue(zoomed.pixel(675, 375)),
    `the camera doubles the square (${zoomed.pixel(605, 305)}, ${zoomed.pixel(675, 375)})`);
  assert.ok(green(zoomed.pixel(60, 200)) && !green(zoomed.pixel(60, 280)),
    `the camera moves the band (${zoomed.pixel(60, 200)}, ${zoomed.pixel(60, 280)})`);

  // 3. The backlog was on screen (its frame differs from the game's).
  const backlog = await readPng(shots.backlog);
  assert.ok(!green(backlog.pixel(120, 280)) || !blue(backlog.pixel(640, 350)), "the backlog covers the Stage");
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: ctx.net.fetch reached ${origin}, the stage-back and ` +
    "stage-front drawing sits among the characters and follows the camera, and the filtered line shows in the " +
    "message and the backlog\n");
} finally {
  server.close();
  // PRISMATIX_KEEP_SCRATCH=1 keeps the project and screenshots to look at.
  if (failed || process.env.PRISMATIX_KEEP_SCRATCH === "1") process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
