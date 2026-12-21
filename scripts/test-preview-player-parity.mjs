#!/usr/bin/env node
// The WASM Preview draws a line as the Player does. For the stock HUD and for
// a look whose message window has a show transition, the Starter is built
// twice from the same Story: packed and played in the QA Player up to its
// second line (a screenshot once it rests), and built as the Studio builds
// its Preview (`build --artifact-only --provisional-ids --placeholder-images`)
// and sought to that line in the WASM Preview as the Studio drives it:
// apply, seekStory, one frame. The message window and its text must match
// the Player's; a show transition caught partway (a translucent window a few
// pixels low) or another UI font does not.
//
//   node scripts/test-preview-player-parity.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA> --preview <prismatix-preview.mjs>

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdir, mkdtemp, readFile, readdir, rm, stat, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";
import {deflateSync} from "node:zlib";
import {readPng} from "./png-pixels.mjs";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");

function options(argv) {
  const result = new Map();
  for (let index = 0; index < argv.length; index += 2) {
    const key = argv[index];
    const value = argv[index + 1];
    if (!key?.startsWith("--") || value === undefined) throw new Error(`Unexpected arguments: ${argv.join(" ")}`);
    result.set(key.slice(2), resolve(value));
  }
  for (const name of ["cli", "packager", "player-qa", "preview"])
    if (!result.has(name)) throw new Error(`--${name} is required`);
  return result;
}

const args = options(process.argv.slice(2));
const cli = args.get("cli");
const {createStarter} = await import(pathToFileURL(join(dirname(cli), "starter.js")).href);
const sdk = await import(pathToFileURL(join(repositoryRoot, "packages", "authoring-sdk", "dist", "src", "index.js")).href);
const environment = {...process.env, SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"};

const story = `*start
[bg street duration=0]
@白音 第一行。
@白音 The message window reads over the picture, as in the game.
[end]
`;

// The QA Player at the second line, once it rests.
const journey = `
export default async function line(px) {
  await px.waitFor({route: "title", idle: true}, {timeoutMs: 60_000});
  await px.jump("start");
  await px.waitFor({appState: "game"}, {timeoutMs: 15_000});
  await px.advanceUntil({textContains: "message window"}, {timeoutMs: 20_000});
  await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 20_000});
  await px.sleep(1500);
  await px.screenshot(process.env.PRISMATIX_PARITY_SHOT);
}
`;

// The Starter sample's own HUD (designed at 1920x1080) with the message
// window sliding in as a look's does (Nocturne: 0.5 s, 11 px).
async function transitionHud() {
  const source = await readFile(join(repositoryRoot, "Samples", "Starter", "Content", "UI", "HUD.tsx"), "utf8");
  const panel = `<Group name="ADVPanel"\n`;
  assert.ok(source.includes(panel), "the Starter's HUD has its ADVPanel");
  return source.replace(panel, `${panel}        showTransition={{seconds: 0.5, offset: {y: sf(11)}}}\n`)
    .replace("@prismatix/authoring-sdk", "@prisx/prismatix-authoring-sdk");
}

const cases = [
  {name: "stock HUD", id: "stock"},
  {name: "a look whose message window slides in", id: "look", resolution: {width: 1920, height: 1080}, hud: await transitionHud()},
];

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

async function makeProject(project, look) {
  await createStarter(project, {name: "Parity", id: `parity-${look.id}`, toolSource: "checkout",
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
  if (look.resolution) settings.resolution = look.resolution;
  if (look.hud) {
    await writeFile(join(project, "Content", "UI", "HUD.tsx"), look.hud);
    settings.uiEntryPoints = {...settings.uiEntryPoints, hud: "Content/UI/HUD.tsx"};
  }
  await writeFile(projectFile, JSON.stringify(settings, null, 2));
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  await runCli(["ids", project, "--write"]);
  await runCli(["validate", project]);
}

async function playerShot(project, scratch) {
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "line.mjs"), journey);
  const output = join(scratch, "qa");
  await runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shot = join(scratch, "player.png");
  environment.PRISMATIX_PARITY_SHOT = shot;
  const test = await runCli(["test", "--project", project, "--package", output, "--json",
    "--data-root", join(scratch, "data")]);
  assert.equal(JSON.parse(test.stdout).ok, true, `${test.stdout}\n${test.stderr}`);
  return readPng(shot);
}

// The second line drawn by the WASM Preview, as the Studio's stage preview draws it.
async function previewFrame(project, scratch, width, height) {
  const artifact = join(scratch, "studio-preview");
  await runCli(["build", project, "--artifact-only", "--provisional-ids", "--placeholder-images", "--output", artifact]);
  const modulePath = args.get("preview");
  const create = (await import(pathToFileURL(modulePath).href)).default;
  const module = await create({locateFile: (file) => join(dirname(modulePath), file), print: () => {}, printErr: () => {}});
  const seed = async (from, to) => {
    module.FS.mkdirTree(to);
    for (const name of await readdir(from)) {
      const source = join(from, name);
      if ((await stat(source)).isDirectory()) await seed(source, `${to}/${name}`);
      else module.FS.writeFile(`${to}/${name}`, await readFile(source));
    }
  };
  await seed(artifact, "/project");
  const call = (name, returns, types) => module.cwrap(name, returns, types);
  const manifest = JSON.parse(await readFile(join(artifact, "project.pxproject"), "utf8"));
  const handle = call("px_preview_create", "number", ["string"])(JSON.stringify({surface: "memory", width, height,
    logicalWidth: manifest.resolution.width, logicalHeight: manifest.resolution.height}));
  const drain = call("px_preview_drain_events", "string", ["number"]);
  const events = [];
  const take = () => { events.push(...JSON.parse(drain(handle))); };
  take();
  // The Studio stamps the built Runtime IR (revision 0) with its revision.
  const ir = sdk.decodeRuntimeIr(new Uint8Array(await readFile(join(artifact, "Runtime", "main.pxir"))));
  ir.committedRevision = 1;
  const bytes = sdk.encodeRuntimeIr(ir);
  const staged = call("px_preview_stage_runtime_ir", "number", ["number", "number"])(handle, bytes.length);
  assert.ok(staged, "the Preview takes the Runtime IR");
  module.HEAPU8.set(bytes, staged);
  const identity = {protocol: "PrismatiXPreviewProtocol", schemaRevision: 1, protocolVersion: 1,
    sessionId: "parity", documentId: ir.documentId, revision: 1};
  const envelope = new TextEncoder().encode(JSON.stringify({...identity, type: "apply", requestId: "apply", payload: {}}));
  const pointer = module._malloc(envelope.length + 1);
  module.HEAPU8.set(envelope, pointer);
  module.HEAPU8[pointer + envelope.length] = 0;
  const applied = call("px_preview_apply", "number", ["number", "number"])(handle, pointer);
  module._free(pointer);
  take();
  assert.equal(applied, 1, `the Preview applies the build: ${JSON.stringify(events)}`);
  const operation = ir.operations.findIndex((item) => item.kind === "dialogue" &&
    String(item.arguments?.text ?? "").includes("message window"));
  assert.ok(operation > 0, "the build has the second line");
  const sought = call("px_preview_control", "number", ["number", "string"])(handle, JSON.stringify({...identity,
    type: "control", requestId: "seek", payload: {command: "seekStory", operation, branchPath: []}}));
  take();
  assert.equal(sought, 1, `the Preview seeks to the line: ${JSON.stringify(events)}`);
  assert.equal(call("px_preview_tick", "number", ["number", "number"])(handle, 1000), 1);
  take();
  const errors = events.flatMap((event) => event.diagnostics ?? []).filter((item) => item.severity === "error" || item.severity === "fatal");
  assert.deepEqual(errors, [], "the Preview reports no error");
  const header = call("px_preview_frame", "number", ["number"])(handle) >>> 2;
  const [, frameWidth, frameHeight, pixels] = module.HEAPU32.subarray(header, header + 4);
  assert.deepEqual([frameWidth, frameHeight], [width, height]);
  const rgba = module.HEAPU8.slice(pixels, pixels + width * height * 4);
  await writeFile(join(scratch, "preview.png"), png(width, height, rgba));
  return {width, height, pixel: (x, y) => [...rgba.subarray((y * width + x) * 4, (y * width + x) * 4 + 3)]};
}

// An RGBA PNG, beside the Player's screenshot, to compare by eye.
function png(width, height, rgba) {
  const raw = Buffer.alloc((width * 4 + 1) * height);
  for (let y = 0; y < height; y++) Buffer.from(rgba.buffer, y * width * 4, width * 4).copy(raw, y * (width * 4 + 1) + 1);
  const crcTable = Array.from({length: 256}, (_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
  });
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type, "latin1"), data]);
    let c = 0xFFFFFFFF;
    for (const byte of body) c = crcTable[(c ^ byte) & 255] ^ (c >>> 8);
    const length = Buffer.alloc(4), crc = Buffer.alloc(4);
    length.writeUInt32BE(data.length);
    crc.writeUInt32BE((c ^ 0xFFFFFFFF) >>> 0);
    return Buffer.concat([length, body, crc]);
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width);
  header.writeUInt32BE(height, 4);
  header[8] = 8;
  header[9] = 6;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", header),
    chunk("IDAT", deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]);
}

// Mean difference per channel over the lower third of the screen (the
// message window, its name and its text), and the largest over 32 px blocks.
function compare(player, preview) {
  let total = 0, count = 0, worst = 0, at = [0, 0];
  const block = 32;
  for (let top = Math.floor(player.height * 2 / 3); top + block <= player.height; top += block)
    for (let left = 0; left + block <= player.width; left += block) {
      let sum = 0, samples = 0;
      for (let y = top; y < top + block; y += 2)
        for (let x = left; x < left + block; x += 2) {
          const a = player.pixel(x, y), b = preview.pixel(x, y);
          sum += Math.abs(a[0] - b[0]) + Math.abs(a[1] - b[1]) + Math.abs(a[2] - b[2]);
          samples += 3;
        }
      total += sum;
      count += samples;
      if (sum / samples > worst) [worst, at] = [sum / samples, [left, top]];
    }
  return {mean: total / count, worst, at};
}

const scratch = await mkdtemp(join(tmpdir(), "prismatix-parity-"));
const linked = [];
let failed = true;
try {
  const results = [];
  // PRISMATIX_PARITY_ONLY=look runs one case.
  for (const look of cases.filter((item) => !process.env.PRISMATIX_PARITY_ONLY || item.id === process.env.PRISMATIX_PARITY_ONLY)) {
    const folder = join(scratch, look.id);
    const project = join(folder, "game");
    linked.push(...["cli", "authoring-sdk", "runtime"].map((name) => join(project, "node_modules", "@prisx", `prismatix-${name}`)));
    await makeProject(project, look);
    const player = await playerShot(project, folder);
    const preview = await previewFrame(project, folder, player.width, player.height);
    const difference = compare(player, preview);
    results.push(`${look.name}: mean ${difference.mean.toFixed(2)}, worst block ${difference.worst.toFixed(2)} at ${difference.at.join(",")}`);
    // Text drawn by two renderers differs by a little at its edges; a
    // translucent window or a bolder face differs by tens of levels.
    assert.ok(difference.mean < 4 && difference.worst < 30,
      `${look.name}: the Preview's message window is not the Player's (${results.at(-1)}); kept ${folder}`);
  }
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: sought to a line, the WASM Preview draws the message window as ` +
    `the QA Player does (${results.join("; ")})\n`);
} finally {
  // PRISMATIX_KEEP_SCRATCH=1 keeps the projects and pictures to look at.
  if (failed || process.env.PRISMATIX_KEEP_SCRATCH === "1") process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
