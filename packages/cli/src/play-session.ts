// The development session of `prismatix run --dev`: the Player a dev run
// started keeps a loopback channel open (PrismatiXEngine/Applications/Player/
// DevSession.h), and a later `run --dev --reuse` reloads that game with what
// it rebuilt and opens it at the Story position, instead of starting another
// Player. The run that started the game owns it (the game closes when that
// process exits) and records it in <project>/.prismatix/play-session.json:
// the Player's port and the session's secret, which every request carries.

import {randomBytes} from "node:crypto";
import {readFile, rename, rm, writeFile} from "node:fs/promises";
import {connect, type Socket} from "node:net";
import {join} from "node:path";

export const playSessionFile = "play-session.json";

export interface PlaySessionRecord {
  readonly format: "PrismatiXPlaySession";
  readonly schemaRevision: 1;
  /** The `run` process that started the game; the game closes with it. */
  readonly ownerPid: number;
  readonly playerPid: number;
  /** The Player's loopback port (127.0.0.1). */
  readonly port: number;
  readonly token: string;
  /** Closing the window hides the game (--keep-open). */
  readonly keepOpen: boolean;
  /** The development package the Player runs from. */
  readonly output: string;
}

/** A new session secret: 32 random bytes, base64url (43 characters). */
export function playSessionToken(): string {
  return randomBytes(32).toString("base64url");
}

export function playSessionPath(devRoot: string): string {
  return join(devRoot, playSessionFile);
}

/** Whether a process is running (signal 0 checks without signalling). */
export function processAlive(pid: number): boolean {
  if (!Number.isSafeInteger(pid) || pid <= 0) return false;
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return (error as NodeJS.ErrnoException).code === "EPERM";
  }
}

export async function writePlaySession(devRoot: string, record: PlaySessionRecord): Promise<void> {
  const path = playSessionPath(devRoot);
  const partial = `${path}.${process.pid}.partial`;
  // Only this user may read the secret (POSIX; on Windows the profile's ACL).
  await writeFile(partial, `${JSON.stringify(record)}\n`, {mode: 0o600});
  await rename(partial, path);
}

/** Removes the record when it still names this owner. */
export async function removePlaySession(devRoot: string, ownerPid: number): Promise<void> {
  const record = await readPlaySession(devRoot);
  if (record?.ownerPid === ownerPid) await rm(playSessionPath(devRoot), {force: true});
}

export async function readPlaySession(devRoot: string): Promise<PlaySessionRecord | undefined> {
  let value: unknown;
  try { value = JSON.parse(await readFile(playSessionPath(devRoot), "utf8")); } catch { return undefined; }
  if (value === null || typeof value !== "object" || Array.isArray(value)) return undefined;
  const record = value as Partial<PlaySessionRecord>;
  if (record.format !== "PrismatiXPlaySession" || record.schemaRevision !== 1 ||
      !Number.isSafeInteger(record.ownerPid) || !Number.isSafeInteger(record.playerPid) ||
      !Number.isSafeInteger(record.port) || record.port! <= 0 || record.port! > 65535 ||
      typeof record.token !== "string" || !/^[A-Za-z0-9_-]{32,256}$/u.test(record.token) ||
      typeof record.output !== "string") return undefined;
  return {...record, keepOpen: record.keepOpen === true} as PlaySessionRecord;
}

/** A Player's answer: its result, or the error it reported. */
export type PlaySessionResponse =
  | {readonly ok: true; readonly result: Readonly<Record<string, unknown>>}
  | {readonly ok: false; readonly error: {readonly code: string; readonly message: string}};

/** One connection to a running game's development session. */
export class PlaySessionClient {
  private buffer = "";
  private nextId = 1;
  private readonly waiting = new Map<number, (response: PlaySessionResponse) => void>();
  private closed = false;

  private constructor(private readonly socket: Socket, readonly record: PlaySessionRecord) {
    socket.setEncoding("utf8");
    socket.on("data", (chunk: string) => {
      this.buffer += chunk;
      for (let newline = this.buffer.indexOf("\n"); newline >= 0; newline = this.buffer.indexOf("\n")) {
        const line = this.buffer.slice(0, newline);
        this.buffer = this.buffer.slice(newline + 1);
        let message: {id?: unknown; ok?: unknown; result?: unknown; error?: unknown};
        try { message = JSON.parse(line) as typeof message; } catch { continue; }
        const accept = typeof message.id === "number" ? this.waiting.get(message.id) : undefined;
        if (accept === undefined) continue;
        this.waiting.delete(message.id as number);
        const error = message.error as {code?: unknown; message?: unknown} | undefined;
        accept(message.ok === true
          ? {ok: true, result: (message.result ?? {}) as Record<string, unknown>}
          : {ok: false, error: {code: String(error?.code ?? "PXCLI1320"), message: String(error?.message ?? "no answer")}});
      }
    });
    const lost = (): void => {
      this.closed = true;
      for (const accept of this.waiting.values())
        accept({ok: false, error: {code: "PXCLI1320", message: "the game closed the connection"}});
      this.waiting.clear();
    };
    socket.on("close", lost);
    socket.on("error", lost);
  }

  /**
   * Connects to the game the record names, when its owner and Player are
   * running and it answers `hello` with its pid. Otherwise says why not.
   */
  static async open(devRoot: string, timeoutMs = 2_000):
    Promise<{client: PlaySessionClient} | {reason: string}> {
    const record = await readPlaySession(devRoot);
    if (record === undefined) return {reason: "no game is open"};
    if (!processAlive(record.ownerPid) || !processAlive(record.playerPid)) {
      await rm(playSessionPath(devRoot), {force: true}).catch(() => undefined);
      return {reason: "the game that was open has closed"};
    }
    let socket: Socket;
    try {
      socket = await new Promise<Socket>((accept, reject) => {
        const opened = connect({host: "127.0.0.1", port: record.port});
        const timer = setTimeout(() => { opened.destroy(); reject(new Error("timed out")); }, timeoutMs);
        opened.once("connect", () => { clearTimeout(timer); accept(opened); });
        opened.once("error", (error) => { clearTimeout(timer); reject(error); });
      });
    } catch (error) {
      return {reason: `the game does not answer (${error instanceof Error ? error.message : String(error)})`};
    }
    const client = new PlaySessionClient(socket, record);
    const hello = await client.request("hello", {}, timeoutMs);
    if (!hello.ok || hello.result.pid !== record.playerPid) {
      client.close();
      return {reason: hello.ok ? "another program answers on the game's port" : hello.error.message};
    }
    return {client};
  }

  request(op: string, body: Readonly<Record<string, unknown>> = {}, timeoutMs = 60_000): Promise<PlaySessionResponse> {
    if (this.closed)
      return Promise.resolve({ok: false, error: {code: "PXCLI1320", message: "the game closed the connection"}});
    const id = this.nextId++;
    return new Promise((accept) => {
      const timer = setTimeout(() => {
        this.waiting.delete(id);
        accept({ok: false, error: {code: "PXCLI1320", message: `the game did not answer ${op} within ${timeoutMs} ms`}});
      }, timeoutMs);
      this.waiting.set(id, (response) => { clearTimeout(timer); accept(response); });
      this.socket.write(`${JSON.stringify({...body, id, op, token: this.record.token})}\n`);
    });
  }

  close(): void {
    this.closed = true;
    this.socket.destroy();
  }
}

/** Waits until a process has exited, up to `timeoutMs`; true when it did. */
export async function waitForExit(pid: number, timeoutMs: number): Promise<boolean> {
  const deadline = Date.now() + timeoutMs;
  while (processAlive(pid)) {
    if (Date.now() > deadline) return false;
    await new Promise((accept) => setTimeout(accept, 50));
  }
  return true;
}
