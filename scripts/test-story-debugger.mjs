#!/usr/bin/env node
// The Story debugger (Engine/Session/StoryDebugger.h) end to end over the
// native channels an editor uses (docs/studio-preview.md, "Story debugger"):
//
//   --preview-host <PrismatiXPreviewHost>
//     The Preview Host's "storyDebug" request: breakpoints sent before any
//     document is loaded wait, bind when the story is applied and stop on
//     its first line; stackTrace names the author's label; after a second
//     apply the same breakpoint stops again without being sent again.
//
//   --cli <packages/cli/dist/src/cli.js> --packager <PrismatiXPackager> --player <PrismatiXPlayer>
//     The development Player of `prismatix run --dev`: breakpoints given with
//     --debug stop on the line the game opens at, the DevSession op
//     debugEvents waits for that stop (no polling), and after
//     `run --dev --reuse` reloads the game the same breakpoint stops it again
//     without being sent again.
//
// The WASM Preview's "debug" control is checked by scripts/test-wasm-preview.mjs.

import assert from "node:assert/strict";
import {spawn, spawnSync} from "node:child_process";
import {cp, mkdir, mkdtemp, readFile, rm, symlink, unlink, writeFile} from "node:fs/promises";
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
  return result;
}

/** Newline-delimited JSON from a stream, with waits for the message a step expects. */
class Lines {
  constructor(stream, label) {
    this.messages = [];
    this.waiters = [];
    this.label = label;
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
  /** The first message from `from` on that `test` accepts. */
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
          ...(message.event === undefined ? {} : {event: message.event}),
          ...(message.state === undefined ? {} : {state: message.state, line: message.sourceLine})}));
        reject(new Error(`${this.label}: no ${what} within ${timeoutMs} ms; got ${JSON.stringify(got)}`));
      }, timeoutMs);
      if (!check()) this.waiters.push(check);
    });
  }
}

const storyDebugEvent = (kind) => (message) => message.type === "debug" && message.scope === "storyDebug" &&
  message.event?.event === kind;

async function previewHost(executable) {
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-story-debug-host-"));
  const project = join(scratch, "project");
  await cp(join(repositoryRoot, "PrismatiXEngine", "Tests", "Fixtures", "PreviewHostScript"), project, {recursive: true});
  // Revision 1, and the same story committed again as revision 2 (an edit
  // that changed nothing the debugger sees): the second apply is a new program.
  for (const revision of [1, 2]) {
    const ir = JSON.parse(await readFile(join(repositoryRoot, "Contracts", "fixtures", "story-debug.pxir"), "utf8"));
    await writeFile(join(project, `story-debug-${revision}.pxir`), JSON.stringify({...ir, committedRevision: revision}));
    await cp(join(repositoryRoot, "Contracts", "fixtures", "story-debug.pxmap"), join(project, `story-debug-${revision}.pxmap`));
  }
  const host = spawn(executable, [], {stdio: ["pipe", "pipe", "pipe"], windowsHide: true,
    env: {...process.env, SDL_VIDEO_DRIVER: process.env.SDL_VIDEO_DRIVER ?? "dummy",
      SDL_RENDER_DRIVER: process.env.SDL_RENDER_DRIVER ?? "software", SDL_AUDIO_DRIVER: process.env.SDL_AUDIO_DRIVER ?? "dummy"}});
  let errors = "";
  host.stderr.setEncoding("utf8");
  host.stderr.on("data", (chunk) => { errors += chunk; });
  const lines = new Lines(host.stdout, "PreviewHost");
  const envelope = {protocol: "PrismatiXPreviewProtocol", schemaRevision: 1, protocolVersion: 1, sessionId: "story-debug"};
  let next = 0;
  const send = (type, fields = {}) => {
    const requestId = `${type}-${++next}`;
    host.stdin.write(`${JSON.stringify({type, ...envelope, requestId, documentId: "contract.story-debug",
      revision: 1, ...fields})}\n`);
    return requestId;
  };
  const answer = (requestId, what) => lines.wait((message) => message.requestId === requestId && !message.async,
    what);
  const debug = async (request) => {
    const id = send("storyDebug", {request});
    const response = await answer(id, `storyDebug ${request.command}`);
    assert.equal(response.type, "storyDebugResult", JSON.stringify(response));
    return response.result;
  };
  try {
    await answer(send("hello", {documentId: "", revision: 0}), "hello");
    // Before any document: kept, waiting for the story.
    const set = await debug({command: "setBreakpoints", breakpoints: [{file: "Story/main.pxstory", line: 18}]});
    assert.equal(set.ok, true, JSON.stringify(set));
    assert.equal(set.breakpoints[0].pending, true, JSON.stringify(set));

    const apply = (revision) => {
      const from = lines.messages.length;
      const id = send("applyRuntimeIr", {revision, projectRoot: project.replaceAll("\\", "/"), committedRevision: revision,
        irPath: `story-debug-${revision}.pxir`});
      return {from, id};
    };
    const first = apply(1);
    const applied = await answer(first.id, "apply");
    assert.equal(applied.type, "runtimeIrApplied", JSON.stringify(applied));
    const bound = await lines.wait(storyDebugEvent("breakpoints"), "a breakpoints event", first.from);
    assert.deepEqual(bound.event.breakpoints[0], {id: 1, verified: true, file: "Story/main.pxstory", line: 19,
      requestedLine: 18});
    const stopped = await lines.wait(storyDebugEvent("stopped"), "a stop on the first line", first.from);
    assert.equal(stopped.event.reason, "breakpoint");
    assert.equal(stopped.event.frames[0].line, 19);
    assert.equal(stopped.event.frames[0].name, "start");
    const trace = await debug({command: "stackTrace"});
    assert.equal(trace.paused, true, JSON.stringify(trace));
    assert.equal(trace.frames[0].line, 19);
    assert.equal((await debug({command: "continue"})).running, true);

    // A second apply: the same breakpoint stops the new program, unsent.
    const second = apply(2);
    await answer(second.id, "second apply");
    const again = await lines.wait(storyDebugEvent("stopped"), "a stop after the second apply", second.from);
    assert.equal(again.event.frames[0].line, 19);
    assert.equal(lines.messages.slice(second.from).some(storyDebugEvent("breakpoints")), false,
      "bound as before: no breakpoints event");
    assert.equal((await debug({command: "continue"})).ok, true);
    await answer(send("shutdown", {documentId: "", revision: 0}), "shutdown");
    host.stdin.end();
    await new Promise((accept) => host.once("exit", accept));
  } catch (error) {
    process.stderr.write(errors.slice(-4000));
    throw error;
  } finally {
    if (host.exitCode === null) host.kill();
    await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
  process.stdout.write("Preview Host: pending breakpoints bind on apply and stop on the first line, again after a re-apply\n");
}

async function developmentPlayer(cli, packager, player) {
  const cliModules = dirname(cli);
  const {createStarter} = await import(pathToFileURL(join(cliModules, "starter.js")).href);
  const {PlaySessionClient} = await import(pathToFileURL(join(cliModules, "play-session.js")).href);
  const runCli = (cliArguments) => {
    const result = spawnSync(process.execPath, [cli, ...cliArguments],
      {encoding: "utf8", stdio: "pipe", windowsHide: true, timeout: 600_000});
    if (result.status !== 0) {
      process.stderr.write(result.stdout ?? "");
      process.stderr.write(result.stderr ?? "");
      throw new Error(`prismatix ${cliArguments.join(" ")} exited with ${result.status ?? result.signal}`);
    }
    return result;
  };
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-story-debug-player-"));
  const project = join(scratch, "game");
  const linked = ["cli", "authoring-sdk", "runtime"].map((name) => join(project, "node_modules", "@prisx", `prismatix-${name}`));
  let run;
  let output = "";
  let failed = true;
  try {
    await createStarter(project, {name: "Story debug", id: "story-debug", empty: true,
      toolSource: "checkout", install: async (directory) => {
        await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
        for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
          ["runtime", "runtime-sdk"]])
          await symlink(join(repositoryRoot, ...path.split("/")), join(directory, "node_modules", "@prisx", `prismatix-${name}`),
            "junction");
      }});
    // A story of its own (without save identities: nothing here saves).
    await rm(join(project, "Story", "main.pxstory.pxids.json"), {force: true});
    await writeFile(join(project, "Story", "main.pxstory"), "*start\n第一行。\n第二行。\n[end]\n");
    const debugFile = join(scratch, "debug.json");
    await writeFile(debugFile, JSON.stringify([
      {command: "setBreakpoints", breakpoints: [{file: "Story/main.pxstory", line: 2}]},
      {command: "setWatches", watches: ["gold"]},
    ]));
    const tools = ["--packager", packager, "--player", player];
    run = spawn(process.execPath, [cli, "run", project, "--dev", "--json", "--at", "Story/main.pxstory:2",
      "--debug", debugFile, ...tools], {stdio: ["ignore", "pipe", "pipe"], windowsHide: true});
    run.stdout.setEncoding("utf8");
    run.stderr.setEncoding("utf8");
    run.stdout.on("data", (chunk) => { output += chunk; });
    run.stderr.on("data", (chunk) => { output += chunk; });
    const exited = new Promise((accept) => run.once("exit", accept));

    const devRoot = join(project, ".prismatix");
    const connect = async () => {
      const deadline = Date.now() + 180_000;
      for (;;) {
        const opened = await PlaySessionClient.open(devRoot);
        if ("client" in opened) return opened.client;
        if (run.exitCode !== null) throw new Error(`run --dev exited (${run.exitCode}): ${output.slice(-4000)}`);
        if (Date.now() > deadline) throw new Error(`no development session: ${opened.reason}\n${output.slice(-4000)}`);
        await new Promise((accept) => setTimeout(accept, 200));
      }
    };
    // Waits with debugEvents (DevSession.h) until the story stops.
    const waitForStop = async (client, what) => {
      const seen = [];
      const deadline = Date.now() + 60_000;
      while (Date.now() < deadline) {
        const waited = await client.request("debugEvents", {timeoutMs: 10_000}, 15_000);
        assert.equal(waited.ok, true, JSON.stringify(waited));
        seen.push(...waited.result.events);
        const stop = seen.find((event) => event.event === "stopped");
        if (stop !== undefined) return {stop, seen};
      }
      throw new Error(`${what}: no stop; events ${JSON.stringify(seen)}\n${output.slice(-4000)}`);
    };

    let client = await connect();
    const first = await waitForStop(client, "the first run");
    assert.equal(first.stop.reason, "breakpoint", JSON.stringify(first));
    assert.equal(first.stop.frames[0].line, 2, JSON.stringify(first));
    assert.equal(first.stop.frames[0].file, "Story/main.pxstory");
    assert.equal(first.stop.frames[0].name, "start");
    const bound = first.seen.find((event) => event.event === "breakpoints");
    assert.ok(bound?.breakpoints[0]?.verified === true, JSON.stringify(first.seen));
    const state = await client.request("debug", {request: {command: "state"}});
    assert.equal(state.ok && state.result.response.paused, true, JSON.stringify({state, seen: first.seen}));
    const resumed = await client.request("debug", {request: {command: "continue"}});
    assert.equal(resumed.ok && resumed.result.response.ok, true, JSON.stringify(resumed));
    // One client at a time: let the reuse run connect.
    client.close();

    // The reload keeps the debugger: nothing is sent again.
    const reuse = runCli(["run", project, "--dev", "--reuse-only", "--json", "--at", "Story/main.pxstory:2", ...tools]);
    assert.match(reuse.stderr, /"run\.reuse"/u, reuse.stderr);
    client = await connect();
    const second = await waitForStop(client, "the reloaded game");
    assert.equal(second.stop.reason, "breakpoint", JSON.stringify(second));
    assert.equal(second.stop.frames[0].line, 2, JSON.stringify(second));
    assert.ok(second.stop.watches.some((watch) => watch.expression === "gold"), JSON.stringify(second.stop));

    await client.request("quit", {}, 5_000);
    client.close();
    const code = await Promise.race([exited, new Promise((accept) => setTimeout(() => accept("timeout"), 30_000))]);
    assert.equal(code, 0, `run --dev ended with ${code}: ${output.slice(-4000)}`);
    failed = false;
  } finally {
    if (run && run.exitCode === null) run.kill();
    if (failed) process.stderr.write(`run --dev said:\n${output.slice(-12_000)}\nKept ${scratch}\n`);
    else {
      // The links to this checkout's packages go first, on their own: a
      // recursive removal must never reach through them.
      for (const link of linked) await unlink(link).catch(() => undefined);
      await rm(scratch, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
    }
  }
  process.stdout.write("Development Player: --debug breakpoints stop where the game opens, again after --reuse\n");
}

const args = options(process.argv.slice(2));
if (args.has("preview-host")) await previewHost(args.get("preview-host"));
if (args.has("cli")) {
  for (const name of ["packager", "player"]) if (!args.has(name)) throw new Error(`--${name} is required with --cli`);
  await developmentPlayer(args.get("cli"), args.get("packager"), args.get("player"));
}
if (!args.has("preview-host") && !args.has("cli")) throw new Error("Give --preview-host and/or --cli --packager --player");
process.stdout.write(`${basename(process.argv[1])}: passed\n`);
