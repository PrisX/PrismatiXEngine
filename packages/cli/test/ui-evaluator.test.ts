import assert from "node:assert/strict";
import {existsSync} from "node:fs";
import {mkdtemp, rm, writeFile, mkdir, readdir} from "node:fs/promises";
import {createServer, type AddressInfo} from "node:net";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {leaseJsxEvaluator, startJsxEvaluator} from "../src/project/jsx-evaluate.js";
import {loadJsxUiDocument} from "../src/project/jsx.js";

// The Studio's CLI worker compiles screen after screen in one process. Each
// evaluation still runs in a process of its own: what one screen does to
// globals never reaches the next, from this project or another.
test("screens compiled one after another in one CLI process share no state", async () => {
  const roots = await Promise.all([0, 1].map(() => mkdtemp(join(tmpdir(), "px-ui-warm-"))));
  try {
    for (const root of roots) {
      await writeFile(join(root, "prismatix.json"), "{}");
      await mkdir(join(root, "Content", "UI"), {recursive: true});
      await writeFile(join(root, "Content/UI/Leak.tsx"), `import {Scene, Text} from "@prisx/prismatix-authoring-sdk";
const seen = String((globalThis as {leak?: string}).leak ?? "none");
(globalThis as {leak?: string}).leak = "${root.replaceAll("\\", "/")}";
export default <Scene name="Leak" width={100} height={100}><Text name={"Seen " + seen}>{seen}</Text></Scene>;
`);
    }
    const seen: string[] = [];
    for (const root of [...roots, roots[0]!]) {
      const compiled = await loadJsxUiDocument(root, "Content/UI/Leak.tsx", "scene");
      const nodes = (compiled.value as {nodes: {name: string}[]}).nodes;
      seen.push(nodes.find((node) => node.name.startsWith("Seen "))!.name);
    }
    assert.deepEqual(seen, ["Seen none", "Seen none", "Seen none"]);
  } finally {
    for (const root of roots) await rm(root, {recursive: true, force: true});
  }
});

test("a standby evaluator reads only its own folder and is replaced for each screen", async () => {
  const first = await leaseJsxEvaluator();
  const second = await leaseJsxEvaluator();
  try {
    assert.notEqual(first.folder, second.folder);
    assert.equal(first.alive(), true);
    assert.deepEqual(await readdir(first.folder), []);
    // A screen that reaches for another folder is refused.
    const entry = join(first.folder, "Probe.mjs");
    await writeFile(entry, `import {readFileSync} from "node:fs";
export default readFileSync(${JSON.stringify(join(second.folder, "x"))});
`);
    const [result] = await first.evaluate([{entry, path: "Content/UI/Probe.tsx", kind: "scene", identities: false}]);
    assert.equal(result!.ok, false);
    assert.equal(first.alive(), false);
  } finally {
    first.discard();
    second.discard();
  }
});

// A busy machine can write the request after the child has started: the
// child waits for it instead of finding no request and ending without a
// result (PXCLIJSX1002 "ended (exit code 1) without a result").
test("an evaluator whose request is written late still evaluates it", async () => {
  const temp = await mkdtemp(join(tmpdir(), "px-ui-late-"));
  const evaluator = await startJsxEvaluator(temp);
  try {
    await new Promise((accept) => setTimeout(accept, 3000));
    const entry = join(evaluator.folder, "Late.mjs");
    // Emitted modules name the SDK by its file URL, as the CLI writes them.
    await writeFile(entry, `import {jsx} from ${JSON.stringify(import.meta.resolve("@prisx/prismatix-authoring-sdk/jsx-runtime"))};
import {Scene} from ${JSON.stringify(import.meta.resolve("@prisx/prismatix-authoring-sdk"))};
export default jsx(Scene, {name: "Late", width: 100, height: 100});
`);
    const [result] = await evaluator.evaluate([{entry, path: "Content/UI/Late.tsx", kind: "scene", identities: false}]);
    assert.equal(result!.ok, true, JSON.stringify(result));
  } finally {
    evaluator.discard();
    await rm(temp, {recursive: true, force: true});
  }
});

/** A project with one screen at Content/UI/Probe.tsx; returns the screen's Text nodes by name. */
async function probeScreen(root: string, body: string): Promise<Record<string, string>> {
  await writeFile(join(root, "prismatix.json"), "{}");
  await mkdir(join(root, "Content", "UI"), {recursive: true});
  await writeFile(join(root, "Content/UI/Probe.tsx"), `import * as sdk from "@prisx/prismatix-authoring-sdk";
const g = globalThis as any;
const outcome: Record<string, string> = {};
async function attempt(label: string, run: () => unknown): Promise<void> {
  try { await run(); outcome[label] = "no error"; } catch (error) { outcome[label] = String(error).slice(0, 200); }
}
// By a name the CLI's check of the emitted imports cannot see: the child must refuse it.
const load = (name: string): Promise<any> => import(name);
${body}
export default <sdk.Scene name="Probe" width={100} height={100}>
  {Object.entries(outcome).map(([label, text]) => <sdk.Text name={label}>{text}</sdk.Text>)}
</sdk.Scene>;
`);
  const compiled = await loadJsxUiDocument(root, "Content/UI/Probe.tsx", "scene", {typeCheck: false});
  const nodes = (compiled.value as {nodes?: {name?: string; text?: unknown}[]} | undefined)?.nodes ?? [];
  return Object.fromEntries(nodes.filter((node) => node.name !== "Probe" && typeof node.text === "string")
    .map((node) => [node.name!, node.text as string]));
}

// docs/security.md: a screen cannot use the network. Every way a screen could
// open a connection is tried against a listener of the test's own; none may
// arrive, and the screen still produces its data.
test("a screen cannot open a network connection, by any route", async () => {
  const received: string[] = [];
  const server = createServer((socket) => {
    received.push("(connected)");
    socket.on("data", (data) => received.push(String(data).split("\n")[0]!));
    socket.on("error", () => undefined);
    setTimeout(() => socket.destroy(), 200);
  });
  await new Promise<void>((accept) => server.listen(0, "127.0.0.1", accept));
  const {port} = server.address() as AddressInfo;
  const root = await mkdtemp(join(tmpdir(), "px-ui-net-"));
  try {
    const url = `http://127.0.0.1:${port}`;
    const outcome = await probeScreen(root, `
const port = ${port};
const url = ${JSON.stringify(url)};
// A socket that connects, says which route it is, and reports the connection.
const connected = (socket: any, label: string) => new Promise((accept, refuse) => {
  socket.on("error", refuse);
  socket.on("connect", () => { socket.end(label + "\\n"); accept(label); });
  setTimeout(() => refuse(new Error("no answer")), 3000);
});
await attempt("net", async () => {
  const net: any = await load("node:net");
  await connected(net.connect(port, "127.0.0.1"), "net");
});
await attempt("http", async () => {
  const http: any = await load("node:http");
  await new Promise((accept, refuse) => { http.get(url + "/http", accept).on("error", refuse); });
});
await attempt("fetch", () => g.fetch(url + "/fetch"));
// fetch's HTTP client, which Node loads with Request and Response.
await attempt("undici", async () => {
  new g.Response("");
  await g[Symbol.for("undici.globalDispatcher.1")].request({origin: url, path: "/undici", method: "GET"});
});
await attempt("websocket", () => new Promise((accept, refuse) => {
  const socket = new g.WebSocket("ws://127.0.0.1:" + port + "/websocket");
  socket.onopen = accept; socket.onerror = () => refuse(new Error("websocket error"));
}));
// The class of a stream the child was given (its stdin is a pipe from the CLI).
await attempt("stdin", async () => {
  const Socket = g.process.stdin.constructor;
  const socket = new Socket();
  await connected(socket.connect(port, "127.0.0.1"), "stdin");
});
`);
    await new Promise((accept) => setTimeout(accept, 300));
    assert.deepEqual(received, [], `connections arrived: ${JSON.stringify(received)}; ${JSON.stringify(outcome)}`);
    for (const label of ["net", "http", "fetch", "undici", "websocket", "stdin"])
      assert.notEqual(outcome[label] ?? "missing", "no error", `${label}: ${JSON.stringify(outcome)}`);
    assert.match(outcome.net!, /may import only/u);
    assert.match(outcome.http!, /may import only/u);
  } finally {
    server.close();
    await rm(root, {recursive: true, force: true});
  }
});

// docs/security.md: a screen may write only its result file and may not start
// programs or workers. Node's own permission state says so, and the SDK's
// writer and every way to start a program are refused.
test("a screen cannot write files or start programs", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-ui-limits-"));
  try {
    const target = join(root, "target");
    await mkdir(target);
    const marker = join(root, "started.txt");
    const outcome = await probeScreen(root, `
const target = ${JSON.stringify(target)};
const marker = ${JSON.stringify(marker)};
const p = g.process;
outcome.mayWrite = String(p.permission?.has("fs.write", target));
outcome.mayStartPrograms = String(p.permission?.has("child"));
outcome.mayStartWorkers = String(p.permission?.has("worker"));
// The SDK's own writer: Node's fs, called from code the screen may import.
await attempt("write", () => sdk.writeLocalBuildStamp(target));
const program = [p.execPath, "-e", "require('fs').writeFileSync(" + JSON.stringify(marker) + ", 'ran')"];
await attempt("execve", () => p.execve(p.execPath, program));
await attempt("childProcess", async () => {
  const childProcess: any = await load("node:child_process");
  childProcess.spawnSync(program[0], program.slice(1));
});
await attempt("getBuiltinModule", () => p.getBuiltinModule("node:child_process").spawnSync(program[0], program.slice(1)));
await attempt("worker", async () => {
  const workers: any = await load("node:worker_threads");
  new workers.Worker("require('fs').writeFileSync(" + JSON.stringify(marker) + ", 'ran')", {eval: true});
});
`);
    assert.equal(outcome.mayWrite, "false", JSON.stringify(outcome));
    assert.equal(outcome.mayStartPrograms, "false", JSON.stringify(outcome));
    assert.equal(outcome.mayStartWorkers, "false", JSON.stringify(outcome));
    assert.match(outcome.write!, /ERR_ACCESS_DENIED|has been restricted/u, JSON.stringify(outcome));
    for (const label of ["execve", "childProcess", "getBuiltinModule", "worker"])
      assert.notEqual(outcome[label] ?? "missing", "no error", `${label}: ${JSON.stringify(outcome)}`);
    await new Promise((accept) => setTimeout(accept, 500));
    assert.deepEqual(await readdir(target), [], "the screen wrote a file");
    assert.equal(existsSync(marker), false, "the screen started a program");
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
