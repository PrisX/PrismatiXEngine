#!/usr/bin/env node
// An extension's screens in the native Preview Host, played as in the
// Player (PrismatiXEngine/Tests/Fixtures/PreviewExtensionScreens):
//
//   - a story overlay (Engine.DefineOverlay, like the phone): the Story
//     keeps running beneath it, and a click on the game screen that no
//     control takes advances it;
//   - a screen of buttons (like TIPS): its button runs the extension's own
//     Action, a click elsewhere does not advance the Story behind it, and
//     its Close button closes it;
//   - UI slots on the stock HUD: the extension's button in the quick menu's
//     row (manifest `slots`, hud.quick-menu) runs its Action, and the
//     project's own label in the top right corner (`uiSlots`, hud.corner)
//     shows the extension's data.
//
//   node scripts/test-preview-extension-screens.mjs --cli <packages/cli/dist/src/cli.js> --preview-host <PrismatiXPreviewHost>
//
// Clicks go through the Preview Host's "pointerClick" request; the screen's
// controls are read from the runtime state's uiControls.

import assert from "node:assert/strict";
import {spawn, spawnSync} from "node:child_process";
import {cp, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const args = new Map();
for (let index = 2; index < process.argv.length; index += 2) {
  const key = process.argv[index];
  const value = process.argv[index + 1];
  if (!key?.startsWith("--") || value === undefined) throw new Error(`Unexpected arguments: ${process.argv.slice(2).join(" ")}`);
  args.set(key.slice(2), resolve(value));
}
const cli = args.get("cli");
const executable = args.get("preview-host");
if (!cli || !executable) throw new Error("Usage: test-preview-extension-screens.mjs --cli <cli.js> --preview-host <PrismatiXPreviewHost>");

/** Newline-delimited JSON from a stream, with waits for the message a step expects. */
class Lines {
  constructor(stream) {
    this.messages = [];
    this.waiters = [];
    let buffer = "";
    stream.setEncoding("utf8");
    stream.on("data", (chunk) => {
      buffer += chunk;
      for (let newline = buffer.indexOf("\n"); newline >= 0; newline = buffer.indexOf("\n")) {
        const line = buffer.slice(0, newline).trim();
        buffer = buffer.slice(newline + 1);
        if (!line.startsWith("{")) continue;
        try { this.messages.push(JSON.parse(line)); } catch { continue; }
        for (const waiter of [...this.waiters]) waiter();
      }
    });
  }
  wait(test, what, from = 0, timeoutMs = 30_000) {
    return new Promise((accept, reject) => {
      const check = () => {
        const index = this.messages.findIndex((message, at) => at >= from && test(message));
        if (index < 0) return false;
        this.waiters = this.waiters.filter((waiter) => waiter !== check);
        clearTimeout(timer);
        accept(this.messages[index]);
        return true;
      };
      const timer = setTimeout(() => {
        this.waiters = this.waiters.filter((waiter) => waiter !== check);
        const got = this.messages.slice(from).map((message) => ({type: message.type, requestId: message.requestId,
          ...(message.code === undefined ? {} : {code: message.code, message: message.message}),
          ...(message.uiRoute === undefined ? {} : {uiRoute: message.uiRoute, line: message.sourceLine})}));
        reject(new Error(`PreviewHost: no ${what} within ${timeoutMs} ms; got ${JSON.stringify(got).slice(-4000)}`));
      }, timeoutMs);
      if (!check()) this.waiters.push(check);
    });
  }
}

const scratch = await mkdtemp(join(tmpdir(), "prismatix-preview-extension-screens-"));
let host;
try {
  const project = join(scratch, "project");
  const output = join(scratch, "artifact");
  await cp(join(repositoryRoot, "PrismatiXEngine", "Tests", "Fixtures", "PreviewExtensionScreens"), project, {recursive: true});
  const built = spawnSync(process.execPath, [cli, "build", project, "--artifact-only", "--output", output, "--json"],
    {encoding: "utf8", windowsHide: true, maxBuffer: 64 * 1024 * 1024});
  assert.equal(built.status, 0, `the fixture builds:\n${built.stdout.slice(-3000)}\n${built.stderr.slice(-3000)}`);
  const result = JSON.parse(built.stdout.trim().split(/\r?\n/u).at(-1));

  host = spawn(executable, [], {stdio: ["pipe", "pipe", "pipe"], windowsHide: true,
    env: {...process.env, SDL_VIDEO_DRIVER: process.env.SDL_VIDEO_DRIVER ?? "dummy",
      SDL_RENDER_DRIVER: process.env.SDL_RENDER_DRIVER ?? "software", SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"}});
  let errors = "";
  host.stderr.setEncoding("utf8");
  host.stderr.on("data", (chunk) => { errors += chunk; });
  const lines = new Lines(host.stdout);
  const envelope = {protocol: "PrismatiXPreviewProtocol", schemaRevision: 1, protocolVersion: 1, sessionId: "extension-screens"};
  let next = 0;
  let documentId = "";
  let revision = 0;
  const send = (type, fields = {}) => {
    const requestId = `${type}-${++next}`;
    host.stdin.write(`${JSON.stringify({type, ...envelope, requestId, documentId, revision, ...fields})}\n`);
    return requestId;
  };
  const answer = (requestId, what) => lines.wait((message) => message.requestId === requestId && !message.async, what);
  const runtimeState = (message) => message.type === "state" && message.scope === "runtime" &&
    typeof message.uiRoute === "string";
  const latest = () => lines.messages.filter(runtimeState).at(-1) ?? {};
  const control = (message, name) => message.uiControls?.find((item) => item.name === name);
  // Requests are handled one per frame: three answered requests are three frames.
  const frames = async (count = 4) => {
    for (let frame = 0; frame < count; ++frame) await answer(send("hello", {documentId: "", revision: 0}), "a frame");
  };
  const click = async (x, y) => {
    const response = await answer(send("pointerClick", {x, y}), "pointerClick");
    assert.equal(response.type, "pointerClickQueued", JSON.stringify(response));
    await frames();
  };
  /** Clicks at (x, y) until `test` holds (the first click may only finish the line's typing). */
  const clickUntil = async (x, y, test, what) => {
    for (let attempt = 0; attempt < 4; ++attempt) {
      if (test(latest())) return latest();
      await click(x, y);
    }
    if (test(latest())) return latest();
    throw new Error(`no ${what} after four clicks: ${JSON.stringify({uiRoute: latest().uiRoute, line: latest().sourceLine,
      controls: latest().uiControls?.map((item) => item.name)})}\n${errors.slice(-2000)}`);
  };
  const story = (await readFile(join(project, "Story", "main.pxstory"), "utf8")).split(/\r?\n/u);
  const lineOf = (text) => story.indexOf(text) + 1;

  await answer(send("hello", {documentId: "", revision: 0}), "hello");
  const {decodeRuntimeIr} = await import(pathToFileURL(join(repositoryRoot, "packages", "authoring-sdk", "dist", "src", "index.js")).href);
  const ir = decodeRuntimeIr(new Uint8Array(await readFile(join(output, result.runtimeIr))));
  // An artifact-only build is revision 0; the Preview applies committed
  // revisions from 1, as `prismatix dev` numbers them (JSON IR is read too).
  documentId = ir.documentId;
  revision = 1;
  await writeFile(join(output, "Runtime", "preview-1.pxir"), JSON.stringify({...ir, committedRevision: revision}));
  const applied = await answer(send("applyRuntimeIr", {projectRoot: output.replaceAll("\\", "/"),
    committedRevision: revision, irPath: "Runtime/preview-1.pxir"}), "apply");
  assert.equal(applied.type, "runtimeIrApplied", JSON.stringify(applied));
  await lines.wait((message) => runtimeState(message) && message.sourceLine === lineOf("Opening line."), "the opening line");

  // The slots: the extension's button beside the quick menu, the project's
  // label in the corner, both on the stock HUD and wired as written.
  await frames();
  const opening = latest();
  assert.equal(opening.uiRoute, "hud");
  const slotBump = control(opening, "SlotBump");
  assert.ok(slotBump?.visible && control(opening, "CornerCount")?.text === "0",
    `the slots' controls are on the HUD: ${JSON.stringify(opening.uiControls?.map((item) => item.name))}`);
  const bumped = await answer(send("activateUiControl", {nodeId: slotBump.nodeId}), "activate the slot's button");
  assert.equal(bumped.type, "uiControlActivated", JSON.stringify(bumped));
  await frames();
  assert.equal(control(latest(), "CornerCount")?.text, "1", "the slot's button ran the Action; the corner shows it");
  assert.equal(latest().sourceLine, lineOf("Opening line."), "a slot's button does not advance the Story");

  // The HUD: a click advances, as before; the Story opens the overlay.
  await clickUntil(640, 360, (state) => state.uiRoute === "demooverlay" &&
    state.sourceLine === lineOf("Under the overlay, line one."), "overlay over its first line");

  // Under the story overlay a click no control takes advances the Story,
  // and the overlay stays.
  await clickUntil(640, 360, (state) => state.uiRoute === "demooverlay" &&
    state.sourceLine === lineOf("Under the overlay, line two."), "second line under the overlay");

  // Past the overlay: the panel opens over the last line.
  const panel = await clickUntil(640, 360, (state) => state.uiRoute === "demopanel" &&
    control(state, "Bump") !== undefined, "panel with its buttons");
  const panelLine = panel.sourceLine;
  assert.equal(panelLine, lineOf("After the panel."), "the Story ran on to the line under the panel");
  assert.equal(control(panel, "Count")?.text, "1", JSON.stringify(panel.uiControls));

  // The panel's button runs the extension's Action.
  const activated = await answer(send("activateUiControl", {nodeId: control(panel, "Bump").nodeId}), "activateUiControl");
  assert.equal(activated.type, "uiControlActivated", JSON.stringify(activated));
  await frames();
  assert.equal(control(latest(), "Count")?.text, "2", `the Action set the count: ${JSON.stringify(latest().uiControls)}`);

  // Clicks beside the buttons do not advance the Story behind the panel.
  for (let attempt = 0; attempt < 3; ++attempt) await click(1100, 600);
  assert.equal(latest().uiRoute, "demopanel");
  assert.equal(latest().sourceLine, panelLine, "the Story waits behind the panel");
  assert.equal(control(latest(), "Count")?.text, "2");

  // Its Close button closes it: the HUD is back.
  const closed = await answer(send("activateUiControl", {nodeId: control(latest(), "Close").nodeId}), "close");
  assert.equal(closed.type, "uiControlActivated", JSON.stringify(closed));
  await frames();
  assert.equal(latest().uiRoute, "hud", "the HUD after Close");

  const failures = lines.messages.filter((message) => message.type === "diagnostics" &&
    JSON.stringify(message).match(/PXPREVIEW1701|PXUIACTION|PXJS7/u));
  assert.deepEqual(failures, [], "no action or script failures");
  await answer(send("shutdown", {documentId: "", revision: 0}), "shutdown");
  process.stdout.write(`${JSON.stringify({ok: true, checks: ["overlay advances", "extension Action runs",
    "screen pauses the Story", "Close closes", "slots on the HUD"]})}\n`);
} finally {
  if (host && host.exitCode === null) host.kill();
  await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
}
