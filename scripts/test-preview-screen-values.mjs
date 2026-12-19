#!/usr/bin/env node
// A screen previewed while the Story plays in the native Preview Host
// (PrismatiXEngine/Tests/Fixtures/PreviewScreenValues): the Preview plays
// lines, then previews a screen (applyUiScene) whose values are
//
//   - the Story's, as of the line the Preview stands on, for every variable
//     the request's sample data does not name;
//   - the sample's for the variables it names;
//
// and whose conditions on numbers (visibleWhen="vars.coins >= vars.price",
// "vars.coins > 0") compare those values. The screen's controls are read
// from the "uiRuntime" debug event's uiControls.
//
//   node scripts/test-preview-screen-values.mjs --cli <packages/cli/dist/src/cli.js> --preview-host <PrismatiXPreviewHost>

import assert from "node:assert/strict";
import {spawn, spawnSync} from "node:child_process";
import {cp, mkdir, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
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
if (!cli || !executable) throw new Error("Usage: test-preview-screen-values.mjs --cli <cli.js> --preview-host <PrismatiXPreviewHost>");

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
          scope: message.scope, ...(message.code === undefined ? {} : {code: message.code, message: message.message}),
          ...(message.uiControls === undefined ? {} : {controls: message.uiControls.map((item) =>
            `${item.name}:${item.visible ? "shown" : "hidden"}:${item.text ?? ""}`)})}));
        reject(new Error(`PreviewHost: no ${what} within ${timeoutMs} ms; got ${JSON.stringify(got).slice(-4000)}`));
      }, timeoutMs);
      if (!check()) this.waiters.push(check);
    });
  }
}

const run = (command) => {
  const result = spawnSync(process.execPath, [cli, ...command], {encoding: "utf8", windowsHide: true,
    maxBuffer: 64 * 1024 * 1024});
  assert.equal(result.status, 0, `prismatix ${command[0]}:\n${result.stdout.slice(-3000)}\n${result.stderr.slice(-3000)}`);
  return JSON.parse(result.stdout.trim().split(/\r?\n/u).at(-1));
};

const scratch = await mkdtemp(join(tmpdir(), "prismatix-preview-screen-values-"));
let host;
try {
  const project = join(scratch, "project");
  const output = join(scratch, "artifact");
  await cp(join(repositoryRoot, "PrismatiXEngine", "Tests", "Fixtures", "PreviewScreenValues"), project, {recursive: true});
  const result = run(["build", project, "--artifact-only", "--output", output, "--json"]);
  // The screen as Studio previews it: compiled from its TSX, written beside
  // the game the Preview plays.
  const compiled = run(["ui", "compile", join(project, "Content", "UI", "Shop.tsx"), "--json", "--project", project]);
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const screen = compiled.document;
  await mkdir(join(output, "Content", "UI"), {recursive: true});

  host = spawn(executable, [], {stdio: ["pipe", "pipe", "pipe"], windowsHide: true,
    env: {...process.env, SDL_VIDEO_DRIVER: process.env.SDL_VIDEO_DRIVER ?? "dummy",
      SDL_RENDER_DRIVER: process.env.SDL_RENDER_DRIVER ?? "software", SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"}});
  let errors = "";
  host.stderr.setEncoding("utf8");
  host.stderr.on("data", (chunk) => { errors += chunk; });
  const lines = new Lines(host.stdout);
  const envelope = {protocol: "PrismatiXPreviewProtocol", schemaRevision: 1, protocolVersion: 1, sessionId: "screen-values"};
  let next = 0;
  let documentId = "";
  let revision = 0;
  const send = (type, fields = {}) => {
    const requestId = `${type}-${++next}`;
    host.stdin.write(`${JSON.stringify({type, ...envelope, requestId, documentId, revision, ...fields})}\n`);
    return requestId;
  };
  const answer = (requestId, what) => lines.wait((message) => message.requestId === requestId && !message.async, what);
  const runtimeState = (message) => message.type === "state" && message.scope === "runtime";
  const story = (await readFile(join(project, "Story", "main.pxstory"), "utf8")).split(/\r?\n/u);
  const lineOf = (text) => story.indexOf(text) + 1;

  await answer(send("hello", {documentId: "", revision: 0}), "hello");
  const {decodeRuntimeIr} = await import(pathToFileURL(join(repositoryRoot, "packages", "authoring-sdk", "dist", "src", "index.js")).href);
  const ir = decodeRuntimeIr(new Uint8Array(await readFile(join(output, result.runtimeIr))));
  documentId = ir.documentId;
  revision = 1;
  await writeFile(join(output, "Runtime", "preview-1.pxir"), JSON.stringify({...ir, committedRevision: revision}));
  const applied = await answer(send("applyRuntimeIr", {projectRoot: output.replaceAll("\\", "/"),
    committedRevision: revision, irPath: "Runtime/preview-1.pxir"}), "apply");
  assert.equal(applied.type, "runtimeIrApplied", JSON.stringify(applied));
  await lines.wait((message) => runtimeState(message) && message.sourceLine === lineOf("Three coins."), "the first line");

  // Previews the screen and waits until its controls read as `expected`
  // (name -> [shown, text] or shown alone).
  let screenRevision = screen.revision - 1;
  const preview = async (label, sampleData, expected) => {
    const from = lines.messages.length;
    // Each apply is the screen's next revision, as Studio sends an edit.
    await writeFile(join(output, "Content", "UI", "Shop.pxui"), JSON.stringify({...screen, revision: screenRevision + 1}));
    const response = await answer(send("applyUiScene", {documentId: screen.id, revision: ++screenRevision,
      projectRoot: output.replaceAll("\\", "/"), sceneId: screen.id, uiPath: "Content/UI/Shop.pxui",
      ...(sampleData ? {sampleData: {format: "PrismatiXUiSampleData", version: 1, ...sampleData}} : {})}), label);
    assert.equal(response.type, "uiApplied", `${label}: ${JSON.stringify(response)}`);
    assert.deepEqual(response.sampleDiagnostics, [], `${label}: every sample value is used`);
    // Requests are handled one per frame: a few answered requests are a few frames.
    for (let frame = 0; frame < 4; ++frame) await answer(send("hello", {documentId: "", revision: 0}), "a frame");
    const reads = (message) => Object.entries(expected).every(([name, want]) => {
      const control = message.uiControls?.find((item) => item.name === name);
      if (!control) return false;
      const [shown, text] = Array.isArray(want) ? want : [want];
      return control.visible === shown && (text === undefined || control.text === text);
    });
    await lines.wait((message) => message.type === "debug" && message.scope === "uiRuntime" && reads(message),
      `${label}: ${JSON.stringify(expected)}`, from, 15_000);
  };

  // On "Three coins." (coins 3, price 9 as declared), the sample names
  // price 5: coins comes from the Story, price from the sample; 3 >= 5 is false.
  await preview("the first line with a sample price", {variables: {price: 5}},
    {Coins: [true, "3"], Price: [true, "5"], Affordable: false, HasCoins: true});

  // One line on: coins is 12, the sample's price still 5; 12 >= 5.
  // (The first advance may only finish the line's typing.)
  let on = 0;
  for (let attempt = 0; attempt < 4 && on !== lineOf("Twelve coins."); ++attempt) {
    const advanced = await answer(send("advance"), "advance");
    assert.equal(advanced.type, "advanceAccepted", JSON.stringify(advanced));
    on = advanced.sourceLine;
  }
  assert.equal(on, lineOf("Twelve coins."), "the Preview is on the second line");
  await preview("the second line with a sample price", {variables: {price: 5}},
    {Coins: [true, "12"], Price: [true, "5"], Affordable: true, HasCoins: true});

  // The sample names coins 0 instead: price is the Story's 9; both
  // conditions are false.
  await preview("a sample of no coins", {variables: {coins: 0}},
    {Coins: [true, "0"], Price: [true, "9"], Affordable: false, HasCoins: false});

  // No sample: the Story's values alone; 12 >= 9.
  await preview("no sample", undefined, {Coins: [true, "12"], Price: [true, "9"], Affordable: true, HasCoins: true});

  await answer(send("shutdown", {documentId: "", revision: 0}), "shutdown");
  process.stdout.write(`${JSON.stringify({ok: true, checks: ["Story values on the line", "sample values over them",
    "number comparisons on both", "no sample: the Story's"]})}\n`);
} finally {
  if (host && host.exitCode === null) host.kill();
  await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
}
