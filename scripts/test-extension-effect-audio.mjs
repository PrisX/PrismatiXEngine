#!/usr/bin/env node
// An extension's own effect and sound in a running game, played with the QA
// Player through `prismatix test` (docs/extensions.md, docs/ui-reference.md
// Custom render effects):
//
//   1. The extension brings a transition effect (`effects` in its manifest):
//      the Packager compiles it and the Player draws it. The shader paints a
//      magenta band at its wipe edge, so a screenshot taken partway shows the
//      band only where this shader drew it, between the incoming picture on
//      the left and the outgoing one on the right. It reads the texture
//      coordinate but not the vertex colour, which drew one flat colour on
//      Direct3D 12 until the Packager kept the colour input.
//   2. The extension's command makes a WAV in script and plays it with
//      ctx.audio.playBytes on the voice bus: the handle is a number and the
//      voice bus plays the in-memory file.
//
// The project is a Starter with the built-in placeholder art, created by
// this script with this checkout's tools. Needs a GPU device (graphicsTier
// "gpu-effects"): ctest labels it gpu.
//
//   node scripts/test-extension-effect-audio.mjs --cli packages/cli/dist/src/cli.js
//     --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA>

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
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
// A runner without a sound card still mixes (and reports) the voice bus.
const environment = {...process.env, SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"};

function runCli(cliArguments) {
  const result = spawnSync(process.execPath, [cli, ...cliArguments],
    {encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000, env: environment});
  if (result.status !== 0) {
    process.stderr.write(result.stdout ?? "");
    process.stderr.write(result.stderr ?? "");
    throw new Error(`prismatix ${cliArguments.join(" ")} exited with ${result.status ?? result.signal}`);
  }
  return result;
}

const story = `*start
[bg street]
第一行。
[fx.beep]
聽到了嗎？
[bg sky transition=none]
[transition 4s effect=ink-wipe]
天空。
[end]
`;

const manifest = {
  format: "PrismatiXExtension", schemaRevision: 1, language: "javascript", id: "fxdemo", version: "1.0.0",
  requiredEngineVersion: ">=0.1.0-0", entry: "fxdemo.js", capabilities: ["runtime", "audio"],
  safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
  effects: [{id: "ink-wipe", source: "effects/ink-wipe.pxeffect"}],
  commands: [{id: "fx.beep", displayName: "Beep", await: false, rollback: "transient", parameters: []}],
  actions: [],
};

const effect = {format: "PrismatiXEffect", schemaRevision: 1, id: "ink-wipe", targetLayer: "transition",
  shader: "ink-wipe.frag.hlsl", uniforms: []};

const shader = `cbuffer PrismatiXEffectContext : register(b0, space3) {
  float2 texelSize; float progress; float randomSeed; float4 parameters[8]; float4 viewport;
};
Texture2D fromTexture : register(t0, space2);
SamplerState fromSampler : register(s0, space2);
Texture2D toTexture : register(t1, space2);
SamplerState toSampler : register(s1, space2);
struct Input { float4 color : COLOR0; float2 uv : TEXCOORD0; };
// A wipe from the left whose edge is a magenta band; input.color unused.
float4 main(Input input) : SV_Target {
  float edge = progress * 1.2 - 0.1;
  if (abs(input.uv.x - edge) < 0.05) return float4(1.0, 0.0, 1.0, 1.0);
  return input.uv.x < edge ? toTexture.Sample(toSampler, input.uv) : fromTexture.Sample(fromSampler, input.uv);
}
`;

const script = `// fx.beep: a 0.4 s tone made here as a WAV, played as bytes on the voice bus.
function toneWav(seconds, rate) {
  const frames = Math.floor(seconds * rate);
  const bytes = new Uint8Array(44 + frames * 2);
  const view = new DataView(bytes.buffer);
  const text = (at, value) => { for (let i = 0; i < 4; i++) bytes[at + i] = value.charCodeAt(i); };
  text(0, "RIFF"); view.setUint32(4, 36 + frames * 2, true); text(8, "WAVE"); text(12, "fmt ");
  view.setUint32(16, 16, true); view.setUint16(20, 1, true); view.setUint16(22, 1, true);
  view.setUint32(24, rate, true); view.setUint32(28, rate * 2, true); view.setUint16(32, 2, true);
  view.setUint16(34, 16, true); text(36, "data"); view.setUint32(40, frames * 2, true);
  for (let i = 0; i < frames; i++)
    view.setInt16(44 + i * 2, Math.round(Math.sin(i * 2 * Math.PI * 440 / rate) * 12000), true);
  return bytes;
}
Engine.RegisterCommand("fx.beep", () => {
  Engine.SetVariable("beepHandle", Engine.PlayAudioBytes(toneWav(0.4, 22050), "voice"), "session");
});
`;

const journey = `
export default async function extensionEffectAudio(px) {
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.advanceUntil({textContains: "聽到了嗎"}, {timeoutMs: 60_000});
  const handle = await px.variable("beepHandle");
  const voice = await px.waitUntil((state) => String(state.audio.voice ?? "").startsWith("memory:audio/"),
    {timeoutMs: 10_000}).then((state) => state.audio.voice, () => null);
  await px.log("extension-effect-audio: handle " + JSON.stringify(handle) + " voice " + voice);
  if (!(Number(handle) > 0)) throw new Error("ctx.audio.playBytes gave no handle: " + JSON.stringify(handle));
  if (voice === null) throw new Error("the voice bus is not playing the extension's bytes");
  for (let click = 0; click < 3 && !(await px.state()).stage.transition; click++) await px.advance();
  const state = await px.waitUntil((seen) => seen.stage?.transition?.effect === "ink-wipe" &&
    seen.stage.transition.elapsed > 1.2, {timeoutMs: 30_000});
  const frame = await px.screenshot(process.env.PRISMATIX_EFFECT_SHOT);
  await px.log("extension-effect-audio: transition " + JSON.stringify(state.stage.transition) + " frame " +
    JSON.stringify(frame));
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
  return {width, height, pixel: (x, y) => [...pixels.subarray(y * stride + x * channels, y * stride + x * channels + 3)]};
}

const scratch = await mkdtemp(join(tmpdir(), "prismatix-extension-effect-"));
const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(scratch, "game", "node_modules", "@prisx", `prismatix-${name}`));
let failed = true;
try {
  const project = join(scratch, "game");
  await createStarter(project, {name: "Extension effect", id: "extension-effect", placeholderArt: true,
    toolSource: "checkout", install: async (directory) => {
      await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
      for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
        ["runtime", "runtime-sdk"]])
        await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
          "junction");
    }});
  const extension = join(project, "Extensions", "fxdemo");
  await mkdir(join(extension, "effects"), {recursive: true});
  await writeFile(join(extension, "fxdemo.pxextension"), JSON.stringify(manifest, null, 2));
  await writeFile(join(extension, "fxdemo.js"), script);
  await writeFile(join(extension, "effects", "ink-wipe.pxeffect"), JSON.stringify(effect, null, 2));
  await writeFile(join(extension, "effects", "ink-wipe.frag.hlsl"), shader);
  const projectFile = join(project, "prismatix.json");
  const settings = JSON.parse(await readFile(projectFile, "utf8"));
  await writeFile(projectFile, JSON.stringify({...settings, graphicsTier: "gpu-effects",
    extensions: ["Extensions/fxdemo/fxdemo.pxextension"]}, null, 2));
  // A Story of its own: the placeholder Story's line identities go with it.
  await writeFile(join(project, "Story", "main.pxstory"), story);
  await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
  runCli(["ids", project, "--write"]);
  await mkdir(join(project, "tests", "journeys"), {recursive: true});
  await writeFile(join(project, "tests", "journeys", "extension-effect-audio.mjs"), journey);
  const output = join(scratch, "qa");
  runCli(["build", project, "--packager", args.get("packager"), "--player", args.get("player-qa"),
    "--output", output, "--no-transcode"]);
  const shot = join(scratch, "mid-transition.png");
  environment.PRISMATIX_EFFECT_SHOT = shot;
  const test = runCli(["test", "--project", project, "--package", output, "--json", "--data-root", join(scratch, "data")]);
  const report = JSON.parse(test.stdout);
  assert.equal(report.ok, true, `${test.stdout}\n${test.stderr}`);

  // The band: a run of magenta columns across the middle row, with picture
  // on both sides of it (not one flat colour).
  const image = await readPng(shot);
  const row = Math.floor(image.height / 2);
  const magenta = ([r, g, b]) => r > 230 && g < 25 && b > 230;
  const columns = [];
  for (let x = 0; x < image.width; x++) if (magenta(image.pixel(x, row))) columns.push(x);
  assert.ok(columns.length > image.width * 0.06 && columns.length < image.width * 0.14,
    `the effect's magenta band is ${columns.length} of ${image.width} pixels wide`);
  const [first, last] = [columns[0], columns.at(-1)];
  assert.equal(last - first + 1, columns.length, "the band is one run of columns");
  assert.ok(first > image.width * 0.1 && last < image.width * 0.9, `the band (${first}-${last}) is partway across`);
  const [leftSide, rightSide] = [image.pixel(Math.floor(first / 2), row), image.pixel(Math.floor((last + image.width) / 2), row)];
  assert.ok(!magenta(leftSide) && !magenta(rightSide) && leftSide.join() !== rightSide.join(),
    `the pictures either side of the band differ (${leftSide} / ${rightSide})`);
  failed = false;
  process.stdout.write(`${basename(process.argv[1])}: an extension's transition effect draws in the Player ` +
    `(band at ${first}-${last}) and its playBytes plays on the voice bus\n`);
} finally {
  if (failed) process.stderr.write(`Kept ${scratch}\n`);
  else {
    // The links to this checkout's packages go first, on their own: a
    // recursive removal must never reach through them.
    for (const link of linked) await unlink(link).catch(() => undefined);
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}
