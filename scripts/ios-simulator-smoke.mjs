#!/usr/bin/env node
// Boots a packed iOS game in the iOS Simulator and drives it to its title
// screen (CI, ios-simulator job; docs/shipping.md, iOS). The game must be
// packed with the QA Player (out/build/ios-simulator-arm64/ios/qa): the
// simulator shares the Mac's network, so the QA IPC port the app opens on
// 127.0.0.1 is reachable from here like a desktop QA Player's.
//
//   node scripts/ios-simulator-smoke.mjs --app <Game.app> --bundle-id <id> [--out <dir>] [--device "iPhone 16"]

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdir, writeFile} from "node:fs/promises";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const repository = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const argument = (name) => {
  const index = process.argv.indexOf(`--${name}`);
  return index > 0 ? process.argv[index + 1] : undefined;
};
const app = resolve(argument("app") ?? "");
const bundleId = argument("bundle-id");
const out = resolve(argument("out") ?? "out/ci/ios-smoke");
const port = 47219;
assert.ok(argument("app") && bundleId, "usage: --app <Game.app> --bundle-id <id> [--out <dir>]");

function simctl(args, options = {}) {
  process.stdout.write(`$ xcrun simctl ${args.join(" ")}\n`);
  const result = spawnSync("xcrun", ["simctl", ...args], {encoding: "utf8", ...options});
  if (result.status !== 0) throw new Error(`simctl ${args[0]} failed (${result.status}): ${result.stderr}${result.stdout}`);
  return result.stdout;
}

/** The newest available iPhone simulator on the newest iOS runtime. */
function pickDevice(wanted) {
  const {devices} = JSON.parse(simctl(["list", "devices", "available", "--json"]));
  const runtimes = Object.keys(devices).filter((key) => key.includes("iOS")).sort((a, b) => {
    const version = (key) => key.split("iOS-")[1]?.split("-").map(Number) ?? [0];
    const [x, y] = [version(a), version(b)];
    return (y[0] - x[0]) || ((y[1] ?? 0) - (x[1] ?? 0));
  });
  for (const runtime of runtimes) {
    const phones = devices[runtime].filter((device) => device.name.startsWith(wanted ?? "iPhone"));
    if (phones.length > 0) return {...phones.at(-1), runtime};
  }
  throw new Error("No available iPhone simulator; install an iOS simulator runtime with Xcode");
}

const device = pickDevice(argument("device"));
process.stdout.write(`Simulator: ${device.name} (${device.runtime}, ${device.udid})\n`);
if (device.state !== "Booted") simctl(["boot", device.udid]);
simctl(["bootstatus", device.udid, "-b"]);
simctl(["install", device.udid, app]);
await mkdir(out, {recursive: true});
// SIMCTL_CHILD_ variables reach the app's environment.
simctl(["launch", "--terminate-running-process", device.udid, bundleId], {env: {...process.env,
  SIMCTL_CHILD_PRISMATIX_QA_IPC: `127.0.0.1:${port}`, SIMCTL_CHILD_SDL_AUDIO_DRIVER: "dummy"}});
const {PlayerTestClient} = await import(pathToFileURL(join(repository, "packages", "cli", "dist", "src", "qa-client.js")).href);
let client;
const deadline = Date.now() + 120_000;
while (client === undefined) {
  try { client = await PlayerTestClient.connect(port, out); }
  catch (error) {
    if (Date.now() > deadline) throw new Error(`The game opened no QA IPC on port ${port} within 120 s: ${error}`);
    await new Promise((accept) => setTimeout(accept, 1000));
  }
}
try {
  const state = await client.waitFor({route: "title", idle: true}, {timeoutMs: 150_000});
  const frame = await client.screenshot("title.png");
  await writeFile(join(out, "state.json"), `${JSON.stringify(state, null, 2)}\n`);
  assert.ok(frame.sampledColors >= 2, "the title screen rendered a single flat color");
  process.stdout.write(`Title screen idle in the simulator (${state.ui.screen}, ${frame.width}x${frame.height})\n`);
  await client.quit().catch(() => {});
} finally {
  client.close();
  spawnSync("xcrun", ["simctl", "io", device.udid, "screenshot", join(out, "simulator.png")], {stdio: "inherit"});
  spawnSync("xcrun", ["simctl", "terminate", device.udid, bundleId], {stdio: "inherit"});
}
