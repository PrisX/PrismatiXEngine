import assert from "node:assert/strict";
import {mkdtemp, rm, stat, writeFile} from "node:fs/promises";
import {createServer} from "node:net";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {PlaySessionClient, playSessionPath, playSessionToken, readPlaySession, writePlaySession,
  type PlaySessionRecord} from "../src/play-session.js";

const record = (overrides: Partial<PlaySessionRecord> = {}): PlaySessionRecord => ({
  format: "PrismatiXPlaySession", schemaRevision: 1, ownerPid: process.pid, playerPid: process.pid,
  port: 1, token: playSessionToken(), keepOpen: false, output: "run", ...overrides});

test("a play session record holds a 43-character secret and is read back only when well formed", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-play-session-"));
  try {
    assert.match(playSessionToken(), /^[A-Za-z0-9_-]{43}$/u);
    assert.notEqual(playSessionToken(), playSessionToken());
    const written = record();
    await writePlaySession(root, written);
    assert.deepEqual(await readPlaySession(root), written);
    if (process.platform !== "win32") assert.equal((await stat(playSessionPath(root))).mode & 0o077, 0);
    for (const broken of [{token: "short"}, {token: "x".repeat(40) + "/"}, {port: 0}, {port: 70000},
      {format: "Other"}, {schemaRevision: 2}, {ownerPid: "1"}]) {
      await writeFile(playSessionPath(root), JSON.stringify({...written, ...broken}));
      assert.equal(await readPlaySession(root), undefined, JSON.stringify(broken));
    }
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a play session is used only when its Player answers hello with its own pid, with the secret", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-play-session-"));
  const seen: Record<string, unknown>[] = [];
  let answerPid = process.pid;
  const server = createServer((socket) => {
    socket.setEncoding("utf8");
    socket.on("data", (chunk: string) => {
      for (const line of chunk.split("\n").filter(Boolean)) {
        const request = JSON.parse(line) as Record<string, unknown>;
        seen.push(request);
        socket.write(`${JSON.stringify({id: request.id, ok: true, result: {pid: answerPid}})}\n`);
      }
    });
  });
  await new Promise<void>((accept) => server.listen(0, "127.0.0.1", accept));
  try {
    const port = (server.address() as {port: number}).port;
    assert.deepEqual(await PlaySessionClient.open(root), {reason: "no game is open"});
    const written = record({port});
    await writePlaySession(root, written);
    const opened = await PlaySessionClient.open(root);
    assert.ok("client" in opened);
    opened.client.close();
    assert.equal(seen[0]?.op, "hello");
    assert.equal(seen[0]?.token, written.token);
    // Something else listening on the port is not the game.
    answerPid = process.pid + 1;
    const other = await PlaySessionClient.open(root);
    assert.ok("reason" in other && /another program/u.test(other.reason));
    // A record whose Player is gone is removed.
    await writePlaySession(root, record({port, playerPid: 2 ** 31 - 2}));
    const gone = await PlaySessionClient.open(root);
    assert.ok("reason" in gone && /closed/u.test(gone.reason));
    assert.equal(await readPlaySession(root), undefined);
  } finally {
    server.close();
    await rm(root, {recursive: true, force: true});
  }
});
