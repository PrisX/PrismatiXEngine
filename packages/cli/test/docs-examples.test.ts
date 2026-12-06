// The shell examples in the docs run against the CLI, so a doc that drifts
// from what the CLI accepts and does fails here.
//
// Every ```bash / ```sh block of the documents below is run line by line in
// a workspace of its document: a folder holding `my-game` (and `game`, the
// name some examples use), the starter project `prismatix create` makes,
// plus the portrait folders the `add character` examples name. A document's
// blocks run in order in the same workspace, as a reader following it would.
// Rules:
//
// - `prismatix ...` runs this CLI. Without a project argument it runs in
//   my-game (the project in this folder); a command naming a folder of the
//   workspace runs in the workspace; `prismatix create` runs in a new empty
//   folder. `prismatix dev` is long-running, so it runs with --once.
//   `extension add` and `extension update` ask before installing; the test
//   answers yes, as --yes does for scripts.
// - `export NAME=value` sets a variable for later lines. The extension
//   registry and its token are a local stand-in (test/mock-registry.ts).
// - Anything else (another tool, a placeholder such as <dir>, an example of
//   another operating system or of the network) must carry an annotation.
//
// Annotations are HTML comments directly above the block, invisible in the
// rendered page:
//
//   <!-- doc-test: skip — reason -->                  the whole block
//   <!-- doc-test: skip "prismatix pack -t" — reason -->   lines starting so
//   <!-- doc-test: setup prismatix build my-game -->  a hidden step first
//   <!-- doc-test: exit 1 "prismatix extension publish dist/" — reason -->
//   <!-- doc-test: cwd game — reason -->               the project in this folder
//
// An annotation that matches no line fails, so annotations cannot go stale.
// Every `prismatix` line, run or not (skipped, or waiting for the native
// tools), must also parse with the CLI's own command line parser, so a
// renamed command or option fails even where the command cannot run.
// docs/cli.md is generated: its annotations come from the third element of
// a spec example (packages/cli/src/cli/spec.ts).
//
// Lines that need the native tools (dev: the PreviewHost; build without
// --artifact-only, pack, release: the Packager and Player; patches and
// overlays: distributions the Packager packed; eject and create --template
// adv: the Player's built-in screens; doctor: all three) run when
// PRISMATIX_NATIVE_PACKAGER, PRISMATIX_NATIVE_PLAYER and
// PRISMATIX_NATIVE_PREVIEW_HOST name them (ctest's PrismatiX.Docs.Examples
// does) and are listed as not run otherwise. Native tools run on SDL's dummy
// video driver and software renderer with SDL_GPU turned off: no window, no
// GPU. Commands that start the game (run, play, test) never run.

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdir, mkdtemp, readFile, readdir, rm, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import test, {after} from "node:test";

import {parseCommandLine} from "../src/cli/parse.js";
import {encodePng} from "../src/importers/images.js";
import {createStarter} from "../src/starter.js";
import {MockRegistry, registryToken} from "./mock-registry.js";

const cli = resolve("dist/src/cli.js");
const repository = fileURLToPath(new URL("../../../../", import.meta.url));
const documents = ["docs/getting-started.md", "docs/cli.md", "docs/extensions-sharing.md", "docs/shipping.md"];

const native = {
  packager: process.env.PRISMATIX_NATIVE_PACKAGER,
  player: process.env.PRISMATIX_NATIVE_PLAYER,
  previewHost: process.env.PRISMATIX_NATIVE_PREVIEW_HOST,
};
// No window and no GPU for any native tool a command starts.
const headless = {SDL_VIDEO_DRIVER: "dummy", SDL_RENDER_DRIVER: "software", SDL_AUDIO_DRIVER: "dummy",
  SDL_GPU_DRIVER: "none"};

// Parsing ---------------------------------------------------------------------

interface Annotation {
  readonly kind: "skip" | "setup" | "exit" | "cwd";
  readonly prefix?: string;
  readonly value: string;
  readonly line: number;
  used: boolean;
}

interface Block {
  readonly document: string;
  readonly line: number;
  readonly commands: readonly {readonly text: string; readonly line: number}[];
  readonly annotations: Annotation[];
}

const annotationPattern = /^<!--\s*doc-test:\s*(skip|setup|exit|cwd)\b\s*(.*?)\s*-->$/u;

function parseAnnotation(text: string, line: number): Annotation | undefined {
  const match = annotationPattern.exec(text.trim());
  if (match === null) return undefined;
  const kind = match[1] as Annotation["kind"];
  let rest = match[2]!;
  if (kind === "setup") return {kind, value: rest, line, used: false};
  if (kind === "cwd") {
    const folder = /^(\S+)\s*[—:-]\s*\S/u.exec(rest);
    assert.ok(folder, `doc-test: cwd needs a folder and a reason at line ${line}`);
    return {kind, value: folder[1]!, line, used: false};
  }
  let code = "";
  if (kind === "exit") {
    const number = /^(\d+)\s*/u.exec(rest);
    assert.ok(number, `doc-test: exit needs a status at line ${line}`);
    code = number[1]!;
    rest = rest.slice(number[0].length);
  }
  const quoted = /^"([^"]+)"\s*/u.exec(rest);
  const prefix = quoted?.[1];
  if (quoted) rest = rest.slice(quoted[0].length);
  const reason = rest.replace(/^[—:-]\s*/u, "").trim();
  assert.ok(kind === "exit" || reason.length > 0, `doc-test: skip needs a reason at line ${line}`);
  return {kind, ...(prefix === undefined ? {} : {prefix}), value: kind === "exit" ? code : reason, line, used: false};
}

function parseBlocks(document: string, text: string): Block[] {
  const lines = text.split(/\r?\n/u);
  const blocks: Block[] = [];
  for (let index = 0; index < lines.length; index += 1) {
    const fence = /^(\s*)(```+|~~~+)\s*(\S*)/u.exec(lines[index]!);
    if (fence === null) continue;
    const close = fence[2]!;
    const language = fence[3]!;
    const start = index;
    const body: {text: string; line: number}[] = [];
    for (index += 1; index < lines.length && !lines[index]!.trimStart().startsWith(close); index += 1)
      body.push({text: lines[index]!, line: index + 1});
    if (!["bash", "sh", "shell"].includes(language)) continue;
    const annotations: Annotation[] = [];
    for (let above = start - 1; above >= 0; above -= 1) {
      const annotation = parseAnnotation(lines[above]!, above + 1);
      if (annotation === undefined) {
        assert.doesNotMatch(lines[above]!, /doc-test/u, `${document}:${above + 1}: unreadable doc-test annotation`);
        break;
      }
      annotations.unshift(annotation);
    }
    // Join continued lines.
    const commands: {text: string; line: number}[] = [];
    let pending: {text: string; line: number} | undefined;
    for (const item of body) {
      const piece = item.text.replace(/\s+$/u, "");
      const joined = pending ? {text: `${pending.text} ${piece.trim()}`, line: pending.line} : {text: piece, line: item.line};
      if (joined.text.endsWith("\\")) pending = {text: joined.text.slice(0, -1).trimEnd(), line: joined.line};
      else {
        pending = undefined;
        if (joined.text.trim() !== "") commands.push({text: joined.text.trim(), line: joined.line});
      }
    }
    blocks.push({document, line: start + 1, commands, annotations});
  }
  return blocks;
}

/** Shell words of one line, without a trailing `# comment`; `>` and `>>` are words of their own. */
function words(line: string): string[] {
  const result: string[] = [];
  let current: string | undefined;
  for (let index = 0; index < line.length; index += 1) {
    const character = line[index]!;
    if (character === "'" || character === "\"") {
      const end = line.indexOf(character, index + 1);
      assert.ok(end > index, `unterminated quote in: ${line}`);
      current = (current ?? "") + line.slice(index + 1, end);
      index = end;
    } else if (/\s/u.test(character)) {
      if (current !== undefined) result.push(current);
      current = undefined;
    } else if (character === "#" && current === undefined) {
      break;
    } else if (character === ">" && current === undefined) {
      const append = line[index + 1] === ">";
      result.push(append ? ">>" : ">");
      if (append) index += 1;
    } else current = (current ?? "") + character;
  }
  if (current !== undefined) result.push(current);
  return result;
}

const placeholder = /^<.*>$|^\[.*\]?$|^\.\.\.$/u;

/** The CLI arguments of a `prismatix` line, without assignments and redirection. */
function cliArguments(text: string): string[] | undefined {
  let parts = words(text);
  while (parts.length > 0 && /^[A-Z_][A-Z0-9_]*=/u.test(parts[0]!)) parts = parts.slice(1);
  if (parts[0] !== "prismatix") return undefined;
  const args = parts.slice(1);
  const redirect = args.findIndex((part) => part === ">" || part === ">>");
  return redirect >= 0 ? args.slice(0, redirect) : args;
}

/** Fails when the CLI's parser refuses the line (an unknown command or option). */
function assertParses(where: string, args: readonly string[]): void {
  try { parseCommandLine(args); } catch (error) {
    assert.fail(`${where}\n  The CLI does not accept this command line: ${error instanceof Error ? error.message : String(error)}`);
  }
}

// Running ---------------------------------------------------------------------

interface Ran {readonly status: number | null; readonly stdout: string; readonly stderr: string}

const commandTimeoutMs = 300_000;

function spawnCli(args: readonly string[], cwd: string, env: NodeJS.ProcessEnv): Promise<Ran> {
  return new Promise((done) => {
    const child = spawn(process.execPath, [cli, ...args], {cwd,
      env: {...process.env, CI: "1", PRISMATIX_EXTENSION_REGISTRY: "", PRISMATIX_REGISTRY_TOKEN: "", ...headless, ...env},
      stdio: ["ignore", "pipe", "pipe"]});
    let stdout = "";
    let stderr = "";
    const timer = setTimeout(() => {
      stderr += `\n[doc-test] killed after ${commandTimeoutMs / 1000} s`;
      child.kill();
    }, commandTimeoutMs);
    child.stdout.setEncoding("utf8").on("data", (chunk: string) => { stdout += chunk; });
    child.stderr.setEncoding("utf8").on("data", (chunk: string) => { stderr += chunk; });
    child.on("exit", () => clearTimeout(timer));
    child.on("close", (status) => done({status, stdout, stderr}));
  });
}

// Commands that start the game (a window) never run here; their examples
// need a skip annotation.
const startsTheGame = new Set(["run", "test"]);

/** The native tools a CLI command needs, or nothing. */
function nativeNeeds(args: readonly string[]): ("packager" | "player" | "previewHost")[] {
  const command = args[0];
  if (args.includes("--help") || args.includes("-h")) return [];
  if (command === "dev") return ["previewHost"];
  // doctor fails while any Runtime tool is missing.
  if (command === "doctor") return ["packager", "player", "previewHost"];
  // The built-in screens are copied from beside the Player (eject.ts), as
  // the adv template's are.
  if (command === "eject") return ["player"];
  if (command === "create" &&
      (args[args.indexOf("--template") + 1] === "adv" || args.includes("--template=adv")))
    return ["player"];
  if (command === "build" && !args.includes("--artifact-only")) return ["packager", "player"];
  if (command === "pack" && args.includes("--check")) return ["packager"];
  if (command === "pack" || command === "release") return ["packager", "player"];
  // Patches and overlays work on distributions the Packager packed.
  if (["plan-patch", "create-overlay", "verify-overlay"].includes(command ?? ""))
    return ["packager"];
  return [];
}

interface Workspace {
  readonly root: string;
  readonly env: Record<string, string>;
  readonly registry: MockRegistry;
  readonly notRun: string[];
  /** Every line that failed, reported together. */
  readonly failures: string[];
  /** Lines run and lines an annotation skips. */
  readonly counts: {ran: number; skipped: number};
}

/**
 * A document's workspace: the starter project as `my-game` and `game`, its
 * tools linked to this checkout as `create` links them (without installing
 * anything), and the portrait folders the `add character` examples import.
 */
async function prepareWorkspace(): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-docs-"));
  for (const name of ["my-game", "game"]) {
    const project = join(root, name);
    await createStarter(project, {name: "First Light", id: name === "game" ? "game" : "first-light",
      locale: "zh-TW", packageManager: "pnpm", toolSource: "checkout", install: async () => {}});
    for (const [tool, source] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"],
      ["runtime", "runtime-sdk"]] as const) {
      const link = join(project, "node_modules", "@prisx", `prismatix-${tool}`);
      if (existsSync(link)) continue;  // pnpm's link repair already made it
      await mkdir(dirname(link), {recursive: true});
      await symlink(join(repository, source), link, "junction");
    }
  }
  for (const folder of ["my-game/Assets/Portraits/kei", "my-game/art/hero"]) {
    await mkdir(join(root, folder), {recursive: true});
    for (const expression of ["normal", "smile"])
      await writeFile(join(root, folder, `${expression}.png`),
        encodePng({width: 64, height: 96, pixels: new Uint8Array(64 * 96 * 4).fill(200)}));
  }
  return root;
}

/** Runs one line; false when it needs native tools this run does not have. */
async function runLine(workspace: Workspace, block: Block, text: string, line: number,
  expectedExit: number, folder: string): Promise<boolean> {
  const where = `${block.document}:${line}: ${text}`;
  let parts = words(text);
  // Leading NAME=value assignments apply to this command only.
  const env: Record<string, string> = {...workspace.env};
  while (parts.length > 0 && /^[A-Z_][A-Z0-9_]*=/u.test(parts[0]!)) {
    const [name, ...value] = parts[0]!.split("=");
    env[name!] = value.join("=");
    parts = parts.slice(1);
  }
  if (parts[0] === "export") {
    for (const assignment of parts.slice(1)) {
      const [name, ...value] = assignment.split("=");
      // The registry and its token are the local stand-in.
      workspace.env[name!] = name === "PRISMATIX_EXTENSION_REGISTRY" ? workspace.registry.base
        : name === "PRISMATIX_REGISTRY_TOKEN" ? registryToken : value.join("=");
    }
    return true;
  }
  assert.equal(parts[0], "prismatix", `${where}\n  Only prismatix commands run; annotate this line (doc-test: skip "...") with why it cannot.`);
  for (const part of parts)
    assert.doesNotMatch(part, placeholder, `${where}\n  Placeholder "${part}": annotate the line with why it cannot run.`);
  let args = parts.slice(1);
  let output: string | undefined;
  const redirect = args.findIndex((part) => part === ">" || part === ">>");
  if (redirect >= 0) {
    output = args[redirect + 1];
    args = args.slice(0, redirect);
  }
  assert.ok(!startsTheGame.has(args[0] ?? ""),
    `${where}
  prismatix ${args[0]} starts the game; annotate the line (doc-test: skip "...") instead.`);
  assertParses(where, args);
  const needs = nativeNeeds(args);
  const missing = needs.filter((tool) => native[tool] === undefined);
  if (missing.length > 0) {
    workspace.notRun.push(`${where} (needs ${missing.join(", ")})`);
    return false;
  }
  if (native.packager) env.PRISMATIX_PACKAGER = native.packager;
  if (native.player) env.PRISMATIX_PLAYER = native.player;
  if (native.previewHost) env.PRISMATIX_PREVIEW_HOST = native.previewHost;
  if (args[0] === "dev" && !args.includes("--once")) args = [...args, "--once"];
  if (args[0] === "extension" && (args[1] === "add" || args[1] === "update") && !args.includes("--yes"))
    args = [...args, "--yes"];

  let cwd = join(workspace.root, folder);
  if (args[0] === "create") cwd = await mkdtemp(join(workspace.root, "create-"));
  else if (args.slice(1).some((part) => part !== "." && existsSync(join(workspace.root, part)) &&
    !existsSync(join(cwd, part)))) cwd = workspace.root;
  workspace.counts.ran += 1;
  const ran = await spawnCli(args, cwd, env);
  if (output !== undefined) await writeFile(join(cwd, output), ran.stdout);
  assert.equal(ran.status, expectedExit,
    `${where}\n  exited ${ran.status} in ${cwd}\n${ran.stdout.slice(-3000)}\n${ran.stderr.slice(-3000)}`);
  return true;
}

async function attempt(workspace: Workspace, step: () => Promise<boolean>): Promise<boolean> {
  try { return await step(); } catch (error) {
    workspace.failures.push(error instanceof Error ? error.message : String(error));
    return true;
  }
}

async function runBlock(workspace: Workspace, block: Block): Promise<void> {
  const skipAll = block.annotations.find((annotation) => annotation.kind === "skip" && annotation.prefix === undefined);
  if (skipAll) {
    skipAll.used = true;
    workspace.counts.skipped += block.commands.length;
    return;
  }
  const cwd = block.annotations.find((annotation) => annotation.kind === "cwd");
  if (cwd) cwd.used = true;
  const folder = cwd?.value ?? "my-game";
  for (const setup of block.annotations.filter((annotation) => annotation.kind === "setup")) {
    setup.used = true;
    if (!await attempt(workspace, () => runLine(workspace, block, setup.value, setup.line, 0, folder))) {
      // Without its setup the block cannot run either.
      for (const command of block.commands)
        workspace.notRun.push(`${block.document}:${command.line}: ${command.text} (its setup needs the native tools)`);
      for (const annotation of block.annotations) annotation.used = true;
      return;
    }
  }
  for (const command of block.commands) {
    const skips = block.annotations.filter((annotation) => annotation.kind === "skip" &&
      annotation.prefix !== undefined && command.text.startsWith(annotation.prefix));
    for (const skip of skips) skip.used = true;
    if (skips.length > 0) {
      workspace.counts.skipped += 1;
      const args = cliArguments(command.text);
      if (args !== undefined && !args.some((part) => placeholder.test(part)))
        await attempt(workspace, async () => { assertParses(`${block.document}:${command.line}: ${command.text}`, args); return true; });
      continue;
    }
    const exit = block.annotations.find((annotation) => annotation.kind === "exit" &&
      annotation.prefix !== undefined && command.text.startsWith(annotation.prefix));
    if (exit) exit.used = true;
    await attempt(workspace, () => runLine(workspace, block, command.text, command.line, exit ? Number(exit.value) : 0, folder));
  }
  for (const annotation of block.annotations)
    if (!annotation.used)
      workspace.failures.push(`${block.document}:${annotation.line}: doc-test annotation matches no line of the block below it`);
}

const workspaces: string[] = [];

after(async () => {
  for (const root of workspaces) await rm(root, {recursive: true, force: true});
});

for (const document of documents) {
  test(`${document}: shell examples run against the CLI`, async (t) => {
    const blocks = parseBlocks(document, await readFile(join(repository, document), "utf8"));
    assert.ok(blocks.length > 0, `${document} has shell examples`);
    const root = await prepareWorkspace();
    workspaces.push(root);
    const registry = new MockRegistry();
    await registry.start();
    const workspace: Workspace = {root, env: {PRISMATIX_EXTENSION_REGISTRY: registry.base}, registry, notRun: [], failures: [],
      counts: {ran: 0, skipped: 0}};
    try {
      for (const block of blocks) await runBlock(workspace, block);
    } finally {
      await registry.stop();
    }
    assert.deepEqual(workspace.failures, [], workspace.failures.join("\n\n"));
    t.diagnostic(`${blocks.length} blocks: ${workspace.counts.ran} commands run, ${workspace.counts.skipped} lines ` +
      `skipped by annotation, ${workspace.notRun.length} need the native tools`);
    for (const line of workspace.notRun) t.diagnostic(`not run without the native tools: ${line}`);
  });
}

test("annotations stay invisible: every doc-test line is a complete HTML comment", async () => {
  for (const document of [...documents, ...(await readdir(join(repository, "docs"))).filter((name) => name.endsWith(".md"))
    .map((name) => `docs/${name}`)]) {
    const text = await readFile(join(repository, document), "utf8");
    for (const [index, line] of text.split(/\r?\n/u).entries())
      if (line.includes("doc-test"))
        assert.match(line.trim(), annotationPattern, `${document}:${index + 1}: a doc-test annotation must be a one-line HTML comment`);
  }
});

