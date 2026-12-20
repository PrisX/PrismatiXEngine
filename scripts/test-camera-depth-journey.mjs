#!/usr/bin/env node
// The 2.5D camera and depth, played in the QA Player through `prismatix test`
// on the Starter (its street and its two characters):
//
//   1. Depth alone changes nothing: the screen with the background far and a
//      character back, the camera at rest, is the screen without them.
//   2. Five camera states (rest, push in, pan, roll, push in on the far
//      character), each with and without depth of field: the state the QA
//      API reads is the one the Story asked for, and depth of field changes
//      the picture where the renderer draws it. The ten pictures are kept as
//      a contact sheet's frames (PRISMATIX_KEEP_SCRATCH=1).
//   3. Save and load land in the saved camera; a rollback puts back the
//      camera of the line before; a save during a move resumes the move.
//   4. Reduced motion lands a move (and a [perform]) at once; auto mode goes
//      on past a waited move and a [perform]; skipping lands every move,
//      depth and [perform] at its end.
//
//   node scripts/test-camera-depth-journey.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA> [--variant basic|gpu-effects|4x3]

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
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
    result.set(key.slice(2), key === "--variant" ? value : resolve(value));
  }
  for (const name of ["cli", "packager", "player-qa"])
    if (!result.has(name)) throw new Error(`--${name} is required`);
  return result;
}

// The pixels of a screenshot (an 8-bit RGB or RGBA PNG, as the QA Player
// writes), `channels` bytes each.
function decodePng(bytes) {
  let offset = 8, width = 0, height = 0, channels = 4;
  const data = [];
  while (offset < bytes.length) {
    const length = bytes.readUInt32BE(offset);
    const type = bytes.toString("latin1", offset + 4, offset + 8);
    if (type === "IHDR") {
      width = bytes.readUInt32BE(offset + 8);
      height = bytes.readUInt32BE(offset + 12);
      assert.equal(bytes[offset + 16], 8, "8-bit screenshots");
      channels = bytes[offset + 17] === 6 ? 4 : 3;
    }
    if (type === "IDAT") data.push(bytes.subarray(offset + 8, offset + 8 + length));
    offset += 12 + length;
  }
  const raw = inflateSync(Buffer.concat(data));
  const stride = width * channels;
  const pixels = Buffer.alloc(stride * height);
  for (let y = 0; y < height; ++y) {
    const filter = raw[y * (stride + 1)];
    for (let x = 0; x < stride; ++x) {
      const value = raw[y * (stride + 1) + 1 + x];
      const left = x >= channels ? pixels[y * stride + x - channels] : 0;
      const up = y > 0 ? pixels[(y - 1) * stride + x] : 0;
      const corner = x >= channels && y > 0 ? pixels[(y - 1) * stride + x - channels] : 0;
      const estimate = left + up - corner;
      const predicted = [0, left, up, (left + up) >> 1,
        Math.abs(estimate - left) <= Math.abs(estimate - up) && Math.abs(estimate - left) <= Math.abs(estimate - corner) ? left
          : Math.abs(estimate - up) <= Math.abs(estimate - corner) ? up : corner][filter];
      pixels[y * stride + x] = (value + predicted) & 255;
    }
  }
  return {width, height, channels, pixels};
}

// How far apart two screenshots are above the message window (its fade out
// after toggle-ui can still show in a slow build): the largest channel
// difference and the mean one.
function difference(left, right) {
  const a = decodePng(left), b = decodePng(right);
  assert.equal(a.pixels.length, b.pixels.length, "screenshots of one size");
  const end = Math.floor(a.height * 0.7) * a.width * a.channels;
  let largest = 0, total = 0, changed = 0;
  // Where the pixels that differ clearly are, for a failure to point at.
  const box = [Infinity, Infinity, -1, -1];
  for (let index = 0; index < end; ++index) {
    const delta = Math.abs(a.pixels[index] - b.pixels[index]);
    largest = Math.max(largest, delta);
    total += delta;
    if (delta <= 16) continue;
    ++changed;
    const pixel = Math.floor(index / a.channels), x = pixel % a.width, y = Math.floor(pixel / a.width);
    box[0] = Math.min(box[0], x); box[1] = Math.min(box[1], y); box[2] = Math.max(box[2], x); box[3] = Math.max(box[3], y);
  }
  return {largest, mean: total / end, changed, ...(changed > 0 ? {box} : {})};
}

// Whether a screen corner is empty (the clear colour where the background's
// edge came into view).
function emptyCorners(bytes) {
  const {width, height, channels, pixels} = decodePng(bytes);
  const empty = [];
  for (const [x, y] of [[1, 1], [width - 2, 1], [1, height - 2], [width - 2, height - 2]]) {
    const at = (y * width + x) * channels;
    if (pixels[at] + pixels[at + 1] + pixels[at + 2] < 12) empty.push(`${x},${y}`);
  }
  return empty;
}

const args = options(process.argv.slice(2));
const variant = args.get("variant") ?? "basic";
if (!["basic", "gpu-effects", "4x3"].includes(variant)) throw new Error(`Unknown --variant ${variant}`);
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

// Five camera states, each shown plain and then with depth of field.
const states = [
  ["一", "[camera reset duration=0]", "[camera focus=stage blur=0.8 duration=0]"],
  ["二", "[camera push-in koharu duration=0]", "[camera focus=stage blur=0.8 duration=0]"],
  ["三", "[camera pan-left amount=1.5 duration=0]", "[camera focus=stage blur=0.8 duration=0]"],
  ["四", "[camera zoom=1.2 rotate=-3 duration=0]", "[camera focus=stage blur=0.8 duration=0]"],
  ["五", "[camera push-in shirone amount=2 duration=0]", "[camera rack-focus bg duration=0]"],
];

const story = `*start
[bg street duration=0]
[show shirone normal left]
[show koharu normal right]
原樣。
[depth bg far]
[depth shirone back]
有了遠近，鏡頭還沒動。
${states.map(([name, plain, dof]) => `[camera reset duration=0]\n${plain}\n${name}：鏡頭。\n${dof}\n${name}：景深。`).join("\n")}
[camera reset duration=0]
[camera push-in shirone duration=4s wait=false]
動態中。
[camera pull-back duration=3s wait=false]
[perform impact koharu]
減少動態。
[camera push-in koharu duration=1s]
自動。
[perform flashback-in]
自動之後。
[camera pan-right duration=2s]
[depth koharu near duration=2s]
[perform tension koharu]
[camera sway]
略過中。
[choice]
- 結束
[endchoice]
完。
[end]
`;

const journey = `
const shots = JSON.parse(process.env.PRISMATIX_CAMERA_SHOTS);
const camera = (state) => ({...state.stage.camera, depths: state.stage.depths});
async function settled(px, text, timeoutMs = 20_000) {
  await px.waitUntil((state) => state.dialogue.text.includes(text) && state.dialogue.finished &&
    !state.stage.camera.moving, {timeoutMs});
  await px.sleep(400);
  return await px.state();
}
// The Stage alone: the message window hidden for the picture.
async function stageShot(px, path) {
  await px.input("toggle-ui");
  await px.sleep(1000);
  await px.screenshot(path);
  await px.input("toggle-ui");
  await px.sleep(200);
}
async function next(px, text) {
  await px.advance();
  return await settled(px, text);
}
export default async function cameraDepth(px) {
  const report = {frames: []};
  await px.waitFor({route: "title", idle: true}, {timeoutMs: 60_000});
  // Still pictures: no automatic lean, no bobbing click mark.
  await px.setting("reducedMotion", true);
  await px.jump("start");
  await px.waitFor({appState: "game"}, {timeoutMs: 15_000});
  let state = await settled(px, "原樣");
  report.depthOfField = state.stage.depthOfField;
  report.plain = camera(state);
  await stageShot(px, shots.plain);
  state = await next(px, "有了遠近");
  report.depthAtRest = camera(state);
  await stageShot(px, shots.depthAtRest);
  for (const [name] of ${JSON.stringify(states)}) {
    for (const [suffix, text] of [["", "：鏡頭"], ["-dof", "：景深"]]) {
      state = await next(px, name + text);
      const frame = {name: name + suffix, camera: camera(state)};
      report.frames.push(frame);
      await stageShot(px, shots.frame + name + suffix + ".png");
      if (name === "三" && suffix === "") {
        // 3. Saved here; two lines on, rolled back one, then loaded.
        await px.save(1);
        report.saved = frame.camera;
      }
    }
  }
  // Back one line from the last state's depth of field: its plain camera.
  await px.input("rollback");
  report.rolledBack = camera(await settled(px, "五：鏡頭"));
  await px.load(1);
  report.loaded = camera(await settled(px, "三：鏡頭"));
  // On from the load to the move in progress, with motion on.
  await px.setting("reducedMotion", false);
  await px.jump("start");
  await px.waitFor({appState: "game"}, {timeoutMs: 15_000});
  await settled(px, "原樣");
  await px.advanceUntil({textContains: "動態中"}, {timeoutMs: 30_000});
  state = await px.state();
  report.moving = {busy: state.busy, camera: camera(state)};
  await px.save(2);
  await px.waitUntil((s) => !s.stage.camera.moving, {timeoutMs: 20_000});
  report.moved = camera(await px.state());
  await px.load(2);
  state = await px.waitUntil((s) => s.dialogue.text.includes("動態中"), {timeoutMs: 20_000});
  report.resumed = camera(state);
  await px.waitUntil((s) => !s.stage.camera.moving, {timeoutMs: 20_000});
  report.resumedEnd = camera(await px.state());
  // 4. Reduced motion lands at once.
  await px.setting("reducedMotion", true);
  await px.advance();
  await px.waitUntil((s) => s.dialogue.text.includes("減少動態"), {timeoutMs: 20_000});
  report.reduced = camera(await px.state());
  await px.setting("reducedMotion", false);
  // Auto mode goes past the waited move to the lines after it.
  await px.setting("autoWaitMs", 200);
  await px.input("toggle-auto");
  await px.waitUntil((s) => s.dialogue.text.includes("自動之後"), {timeoutMs: 30_000});
  await px.input("toggle-auto");
  report.auto = camera(await px.state());
  // Skipping lands every move and depth at its end.
  await px.setting("skipReadOnly", false);
  await px.input("toggle-skip");
  await px.waitUntil((s) => s.choices.length > 0, {timeoutMs: 30_000});
  report.skipped = camera(await px.state());
  const {writeFile} = await import("node:fs/promises");
  await writeFile(shots.report, JSON.stringify(report, null, 2));
}
`;

const scratch = await mkdtemp(join(tmpdir(), "prismatix-camera-depth-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Camera and depth", id: "camera-depth", toolSource: "checkout",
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
    ...(variant === "gpu-effects" ? {graphicsTier: "gpu-effects"} : {}),
    ...(variant === "4x3" ? {resolution: {width: 1440, height: 1080}} : {})}, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "camera-depth.mjs"), journey);
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shots = {plain: join(scratch, "plain.png"), depthAtRest: join(scratch, "depth-at-rest.png"),
    frame: join(scratch, "frame-"), report: join(scratch, "report.json")};
  environment.PRISMATIX_CAMERA_SHOTS = JSON.stringify(shots);
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  assert.equal(JSON.parse(test.stdout).ok, true, `${test.stdout}\n${test.stderr}`);
  const report = JSON.parse(await readFile(shots.report, "utf8"));
  const near = (left, right, label) => assert.ok(Math.abs(left - right) < 1e-3, `${label}: ${left} is not ${right}`);
  // 1. Depth alone changes nothing on screen.
  assert.equal(report.depthAtRest.depths.$bg, 3, JSON.stringify(report.depthAtRest));
  assert.equal(Object.keys(report.plain.depths).length, 0, "no depth before [depth]");
  const [plain, depthAtRest] = await Promise.all([readFile(shots.plain), readFile(shots.depthAtRest)]);
  // A layer moved or scaled by even a pixel differs by several levels on
  // average; a few pixels drawn through another path (a software renderer's
  // filtering of the edge, a character finishing its fade) by far less.
  const atRest = difference(plain, depthAtRest);
  assert.ok(atRest.mean < 0.5, `the screen with depths at rest is the screen without them: ${JSON.stringify(atRest)}`);
  // 2. The five states read back as asked; depth of field changes the picture.
  const frame = (name) => report.frames.find((item) => item.name === name).camera;
  near(frame("一").zoom, 1, "rest");
  near(frame("二").zoom, 1.25, "push-in");
  assert.ok(frame("二").x < 0, `push-in towards the character on the right moves the picture left: ${frame("二").x}`);
  assert.ok(frame("三").x > 0 && frame("三").zoom > 1, `pan-left: ${JSON.stringify(frame("三"))}`);
  near(frame("四").rotation, -3, "roll");
  near(frame("五").zoom, 1.5, "push-in amount=2");
  near(frame("五-dof").focus, 3, "rack-focus to the far background");
  for (const [name] of states) {
    near(frame(`${name}-dof`).blur > 0 ? 1 : 0, 1, `${name} with depth of field`);
    const [without, withDof] = await Promise.all([readFile(`${shots.frame}${name}.png`),
      readFile(`${shots.frame}${name}-dof.png`)]);
    assert.deepEqual(emptyCorners(without), [], `state ${name} keeps the background's edges off screen`);
    const changed = difference(without, withDof);
    if (report.depthOfField)
      assert.ok(changed.changed > 10_000, `depth of field changes state ${name}'s picture: ${JSON.stringify(changed)}`);
    else assert.ok(changed.mean < 0.5, `a renderer without depth of field draws state ${name} sharp: ${JSON.stringify(changed)}`);
  }
  // 3. Save, load, rollback, and a move saved halfway.
  assert.deepEqual(report.loaded, report.saved, "a load lands in the saved camera");
  assert.deepEqual(report.rolledBack, frame("五"), "a rollback puts back the camera of the line before");
  assert.ok(report.moving.camera.moving && report.moving.busy.camera, `a move in progress: ${JSON.stringify(report.moving)}`);
  near(report.moved.zoom, 1.25, "the move lands");
  assert.ok(report.resumed.zoom < report.moved.zoom, `a load during the move resumes it: ${JSON.stringify(report.resumed)}`);
  assert.deepEqual(report.resumedEnd, report.moved, "the resumed move lands where it would have");
  // 4. Reduced motion, auto mode and skipping.
  near(report.reduced.zoom, 1, "under reduced motion pull-back and [perform impact] land at once");
  assert.equal(report.reduced.moving, false, "nothing moves under reduced motion");
  near(report.auto.zoom, 1.25, "auto mode goes on after the waited push-in");
  assert.ok(Object.values(report.skipped.depths).some((depth) => Math.abs(depth + 0.3) < 1e-3),
    `skipping lands koharu's depth: ${JSON.stringify(report.skipped.depths)}`);
  assert.equal(report.skipped.moving, false, "skipping lands every move");
  near(report.skipped.sway, 0.5, "skipping lands the sway");
  near(report.skipped.zoom, 1.15, "skipping lands [perform tension] at its end");
  failed = false;
  process.stdout.write(`${basename(process.argv[1])} (${variant}): depth at rest changes nothing; five camera states ` +
    `${report.depthOfField ? "with depth of field drawn" : "drawn sharp (no depth of field here)"}; ` +
    "saved, loaded, rolled back, reduced motion, auto and skip land as asked\n");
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
