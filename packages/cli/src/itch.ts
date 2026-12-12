// Uploading to itch.io (`prismatix publish itch`) through itch's own upload
// tool, butler (https://itch.io/docs/butler/). The CLI never downloads or
// installs butler and never handles an itch.io API key: butler keeps its own
// login (`butler login`, or BUTLER_API_KEY in its environment), and the CLI
// only finds the program, starts `butler push` and reads its --json output.

import {spawn} from "node:child_process";
import {stat} from "node:fs/promises";
import {isAbsolute} from "node:path";
import {resolvePath as resolve} from "./cli/io.js";
import {programOnPath} from "./web-export.js";

/** Where to get butler; the CLI only points there. */
export const butlerInstallHint = "Install butler, itch.io's upload tool, from https://itch.io/docs/butler/installing.html " +
  "(or the itch app's Manage > butler), log in once with `butler login`, and run this again; or pass its path with " +
  "--butler (or PRISMATIX_BUTLER)";

export type ItchChannelKind = "html5" | "windows" | "mac" | "linux";

export interface ItchTarget {
  readonly user: string;
  readonly game: string;
  readonly channel: string;
  /** What the channel carries, from its name: itch.io tags channels the same way. */
  readonly kind: ItchChannelKind;
  /** user/game:channel, as butler takes it. */
  readonly spec: string;
}

/**
 * Reads `user/game:channel`. The channel says what is uploaded, as itch.io
 * reads it: html5 (or web) the web build, windows/win, mac/osx/macos, linux
 * a desktop build; a suffix such as windows-beta is allowed.
 */
export function parseItchTarget(value: string): ItchTarget {
  const match = /^([A-Za-z0-9_-]{1,64})\/([a-z0-9_-]{1,128}):([a-z0-9][a-z0-9._-]{0,63})$/u.exec(value.trim());
  if (match === null)
    throw new ItchTargetError(`--target ${value} is not user/game:channel`,
      "Write the itch.io account, the game's address name and a channel, such as --target owen/my-novel:html5 " +
      "(channels: html5, windows, mac, linux)");
  const channel = match[3]!;
  const kind: ItchChannelKind | undefined = /^(?:html5|html|web)(?:[-._]|$)/u.test(channel) ? "html5"
    : /^(?:windows|win(?:32|64)?)(?:[-._]|$)/u.test(channel) ? "windows"
    : /^(?:mac|macos|osx)(?:[-._]|$)/u.test(channel) ? "mac"
    : /^linux(?:[-._]|$)/u.test(channel) ? "linux" : undefined;
  if (kind === undefined)
    throw new ItchTargetError(`The channel ${channel} does not say what it carries`,
      "Name the channel html5, windows, mac or linux (a suffix such as windows-beta is fine): itch.io tags the " +
      "upload's platform from the channel name");
  return {user: match[1]!, game: match[2]!, channel, kind, spec: `${match[1]}/${match[2]}:${channel}`};
}

export class ItchTargetError extends Error {
  constructor(message: string, readonly hint: string) { super(message); }
}

/** butler: the path given (--butler, PRISMATIX_BUTLER), else on PATH; undefined when there is none. */
export async function findButler(configured: string | undefined, projectRoot: string | undefined):
  Promise<{readonly path?: string; readonly checked: readonly string[]}> {
  if (configured !== undefined && configured !== "") {
    const path = resolve(configured);
    const found = await stat(path).then((info) => info.isFile(), () => false);
    return found ? {path, checked: [path]} : {checked: [path]};
  }
  const path = await programOnPath("butler", projectRoot);
  return path === undefined ? {checked: ["PATH"]} : {path, checked: ["PATH"]};
}

export interface ButlerProgress {
  /** 0..1 of the upload. */
  readonly progress: number;
  readonly bytesPerSecond?: number;
  readonly etaSeconds?: number;
}

export interface ButlerOutcome {
  readonly exitCode: number | null;
  /** The last messages butler logged, for a failure. */
  readonly messages: readonly string[];
  /** butler asked for a login instead of uploading. */
  readonly notLoggedIn: boolean;
  /** The build butler reported, when it said. */
  readonly build?: number;
}

/** The arguments of `butler push` for a source (folder or .zip) and a target. */
export function butlerPushArguments(source: string, target: ItchTarget, userVersion: string | undefined): string[] {
  if (!isAbsolute(source)) throw new Error(`butler pushes an absolute path, not ${source}`);
  return ["push", "--json", source, target.spec, ...(userVersion === undefined ? [] : ["--userversion", userVersion])];
}

const loginPattern = /(?:credentials|api key|not logged in|log in|login|authenticate|oauth)/iu;

/**
 * Runs `butler push` and reads its --json lines: {"type": "progress",
 * "progress": 0..1, "bps", "eta"}, {"type": "log", "level", "message"},
 * {"type": "error", "message"}. Its standard input is closed, so a butler
 * that would ask to log in fails instead of waiting.
 */
export async function runButlerPush(butler: string, args: readonly string[],
  onProgress: (progress: ButlerProgress) => void, onLog: (level: string, message: string) => void): Promise<ButlerOutcome> {
  return new Promise((accept, reject) => {
    const child = spawn(butler, [...args], {stdio: ["ignore", "pipe", "pipe"], windowsHide: true});
    const messages: string[] = [];
    let notLoggedIn = false;
    let build: number | undefined;
    const remember = (message: string) => {
      messages.push(message);
      if (messages.length > 12) messages.shift();
      if (loginPattern.test(message)) notLoggedIn = true;
    };
    const read = (stream: NodeJS.ReadableStream) => {
      let buffer = "";
      stream.setEncoding("utf8");
      stream.on("data", (chunk: string) => {
        buffer += chunk;
        for (let newline = buffer.indexOf("\n"); newline >= 0; newline = buffer.indexOf("\n")) {
          const line = buffer.slice(0, newline).trim();
          buffer = buffer.slice(newline + 1);
          if (line === "") continue;
          let record: Record<string, unknown> | undefined;
          try {
            const value = JSON.parse(line) as unknown;
            if (value !== null && typeof value === "object" && !Array.isArray(value)) record = value as Record<string, unknown>;
          } catch { /* plain text */ }
          if (record === undefined) { remember(line); onLog("info", line); continue; }
          if (record.type === "progress" && typeof record.progress === "number") {
            onProgress({progress: Math.min(Math.max(record.progress, 0), 1),
              ...(typeof record.bps === "number" ? {bytesPerSecond: record.bps} : {}),
              ...(typeof record.eta === "number" ? {etaSeconds: record.eta} : {})});
            continue;
          }
          const message = typeof record.message === "string" ? record.message : JSON.stringify(record);
          const level = record.type === "error" ? "error" : typeof record.level === "string" ? record.level : "info";
          const value = record.value as Record<string, unknown> | undefined;
          const buildId = typeof record.build === "number" ? record.build : typeof value?.buildId === "number"
            ? value.buildId : undefined;
          if (buildId !== undefined) build = buildId;
          remember(message);
          onLog(level, message);
        }
      });
    };
    read(child.stdout);
    read(child.stderr);
    child.once("error", reject);
    child.once("close", (exitCode) => accept({exitCode, messages, notLoggedIn: exitCode !== 0 && notLoggedIn,
      ...(build === undefined ? {} : {build})}));
  });
}
