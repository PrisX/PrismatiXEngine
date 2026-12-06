// A project pins the exact CLI it builds with (package.json devDependencies).
// The global `prismatix` hands a project command to that pinned CLI, so the
// project always builds with the SDK it locked. This decides as early as
// possible, from the parsed command line and a few file reads, before any
// heavy module is loaded.
import {spawn} from "node:child_process";
import {readFile, realpath, stat} from "node:fs/promises";
import {join} from "node:path";
import {fileURLToPath} from "node:url";

import {regularFile, resolveProjectPath, uiProject} from "./project-path.js";
import type {Options} from "./parse.js";
import {projectlessSubcommands, type CommandSpec} from "./spec.js";

const selfEntry = fileURLToPath(new URL("../cli.js", import.meta.url));

function object(value: unknown): Record<string, unknown> | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;
}

async function readManifest(path: string): Promise<Record<string, unknown> | undefined> {
  const info = await stat(path);
  if (info.size > 16 * 1024 * 1024) throw new Error(`package.json is too large: ${path}`);
  const text = await readFile(path, "utf8");
  if (text.startsWith("﻿")) throw new Error(`Canonical JSON contains a BOM: ${path}`);
  return object(JSON.parse(text) as unknown);
}

/** The project folder a command works in, as the pinned-CLI handoff sees it; undefined when it has none. */
export async function commandProject(spec: CommandSpec, options: Options): Promise<string | undefined> {
  switch (spec.project) {
    case "none": return undefined;
    case "ui": return (await uiProject(options)).root;
    case "import": return (await resolveProjectPath(options.positional[2])).root;
    case "option": return (await resolveProjectPath(options.values.get("project"))).root;
    case "extension":
      // search, info, publish... also work outside a project.
      if (projectlessSubcommands.has(options.positional[0] ?? "") && !options.values.has("project"))
        return (await resolveProjectPath(undefined).catch(() => undefined))?.root;
      return (await resolveProjectPath(options.values.get("project"))).root;
    case "positional": return (await resolveProjectPath(options.positional[0])).root;
  }
}

/**
 * Whether a `PRISMATIX_NO_DELEGATE` value turns delegation off. It fails
 * closed: unset or empty leaves delegation on, `0`, `false`, `no` and `off`
 * (any case, surrounding spaces ignored) leave it on, and every other value,
 * `1`, `true`, `yes` or a typo alike, turns it off.
 */
export function parseNoDelegate(value: string | undefined): boolean {
  if (value === undefined) return false;
  const text = value.trim().toLowerCase();
  return text !== "" && !["0", "false", "no", "off"].includes(text);
}

// Read once, when the CLI is loaded: code that runs later in this process
// (a project's TSX screen in the in-process mode, for example) cannot turn
// delegation back on by changing process.env.
const noDelegateAtStart = parseNoDelegate(process.env.PRISMATIX_NO_DELEGATE);

/**
 * `PRISMATIX_NO_DELEGATE`: this CLI runs every command itself. It never
 * hands a command to the project's pinned `node_modules/@prisx/prismatix-cli` and
 * never creates or follows the `link:`/`file:` junction a project's
 * package.json names. A host such as PrismatiX Studio sets it so a project it
 * trusts builds with the host's own engine. It is not a sandbox: a project's
 * TSX screens and journey tests are code that runs when the project is
 * checked, built or played, so only open projects you trust
 * (docs/security.md).
 */
export function delegationDisabled(): boolean {
  return noDelegateAtStart;
}

export interface PinnedCli {
  /** The pinned CLI's entry script. */
  readonly entry: string;
  /** The pinned version, or the `file:`/`link:` dependency. */
  readonly pinned: string;
  /** This process is that CLI. */
  readonly isSelf: boolean;
}

/**
 * The CLI `root`'s package.json pins, checked against what is installed;
 * undefined for a project without a pin (older projects keep the CLI that runs them).
 */
export async function pinnedCli(root: string): Promise<PinnedCli | undefined> {
  // Not even read: a pinned CLI (or the link to it) is not followed.
  if (delegationDisabled()) return undefined;
  const manifestPath = join(root, "package.json");
  if (!await regularFile(manifestPath)) return undefined;
  const manifest = await readManifest(manifestPath);
  const pinned = object(manifest?.devDependencies)?.["@prisx/prismatix-cli"] ?? object(manifest?.dependencies)?.["@prisx/prismatix-cli"];
  if (pinned === undefined) return undefined;
  // MAJOR.MINOR.PATCH, or a pre-release of it such as 0.1.0-rc.1.
  const exactVersion = typeof pinned === "string" && /^\d+\.\d+\.\d+(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/u.test(pinned);
  const localPackage = typeof pinned === "string" && /^(?:file|link):/u.test(pinned);
  if (!exactVersion && !localPackage)
    throw new Error("Project @prisx/prismatix-cli must use an exact version or a local file:/link: dependency, not a range");
  const localRoot = join(root, "node_modules", "@prisx", "prismatix-cli");
  const entry = join(localRoot, "dist", "src", "cli.js");
  // pnpm projects restore from pnpm-lock.yaml, npm projects from package-lock.json.
  const restore = await regularFile(join(root, "pnpm-lock.yaml")) ? "pnpm install --frozen-lockfile" : "npm ci";
  // pnpm breaks links to an engine checkout on another drive on every install.
  if (!await regularFile(entry) && localPackage) {
    const {repairLocalLinks} = await import("../starter.js");
    await repairLocalLinks(root, "pinned");
  }
  if (!await regularFile(entry)) throw new Error(`The project's pinned CLI is missing. Restore dependencies with ${restore} in the project directory.`);
  const installed = await readManifest(join(localRoot, "package.json"));
  if (exactVersion && installed?.version !== pinned)
    throw new Error(`Project requires CLI ${pinned}; installed version is ${String(installed?.version)}. Restore the lock with ${restore}.`);
  return {entry, pinned: pinned as string, isSelf: await realpath(entry) === await realpath(selfEntry)};
}

/**
 * Runs the pinned CLI with this command line and the same stdio; resolves
 * with its exit code. Ctrl+C asks it to shut down through IPC first, since
 * kill() on Windows ends Node without its cleanup.
 */
export function runPinnedCli(entry: string, args: readonly string[]): Promise<number> {
  return new Promise<number>((accept, reject) => {
    const child = spawn(process.execPath, [entry, ...args], {
      stdio: ["inherit", "inherit", "inherit", "ipc"], windowsHide: true});
    let stopping = false;
    let escalation: NodeJS.Timeout | undefined;
    const stop = (): void => {
      if (stopping) return;
      stopping = true;
      // Let the pinned CLI shut down its PreviewHost first through IPC.
      if (child.connected) child.send({type: "prismatix-launcher-shutdown"}, () => {});
      escalation = setTimeout(() => { child.kill(); }, 35_000);
    };
    process.once("SIGINT", stop); process.once("SIGTERM", stop);
    const cleanup = (): void => {
      if (escalation) clearTimeout(escalation);
      process.removeListener("SIGINT", stop); process.removeListener("SIGTERM", stop);
    };
    child.once("error", (error) => { cleanup(); reject(error); });
    child.once("close", (code) => { cleanup(); accept(code ?? 1); });
  });
}
