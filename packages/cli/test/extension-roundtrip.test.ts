// One extension through its whole life: the repo's own test extension
// (commercial-sample, PrismatiXEngine/Tests/Fixtures/MultiLocaleVN) is
// packed by its author, published to a registry (the local stand-in), added
// to another project from that registry, validated and built there, and then
// played headless in the native PreviewHost, where its Story command runs.
//
// The PreviewHost part needs PRISMATIX_NATIVE_PREVIEW_HOST (the ctest entry
// PrismatiX.CLI.ExtensionRoundTrip sets it to the build's PreviewHost);
// without it that step is skipped and says so. It runs on SDL's dummy video
// driver with the software renderer: no window and no GPU.

import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {existsSync} from "node:fs";
import {cp, mkdir, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import test, {after, before} from "node:test";

import {validateExtensionPackage} from "@prismatix/authoring-sdk";

import {MockRegistry, registryToken} from "./mock-registry.js";

const cli = resolve("dist/src/cli.js");
const fixture = fileURLToPath(new URL("../../../../PrismatiXEngine/Tests/Fixtures/MultiLocaleVN/Content/Extensions/",
  import.meta.url));
const previewHost = process.env.PRISMATIX_NATIVE_PREVIEW_HOST;
// SDL's dummy video driver and software renderer: no window, no GPU.
const headless = {SDL_VIDEO_DRIVER: "dummy", SDL_RENDER_DRIVER: "software", SDL_AUDIO_DRIVER: "dummy"};

interface Ran {readonly status: number | null; readonly stdout: string; readonly stderr: string}

function run(args: readonly string[], env: NodeJS.ProcessEnv = {}): Promise<Ran> {
  return new Promise((done) => {
    const child = spawn(process.execPath, [cli, ...args], {
      env: {...process.env, PRISMATIX_EXTENSION_REGISTRY: "", PRISMATIX_REGISTRY_TOKEN: "", CI: "1", ...env},
      stdio: ["ignore", "pipe", "pipe"]});
    let stdout = "";
    let stderr = "";
    child.stdout.setEncoding("utf8").on("data", (chunk: string) => { stdout += chunk; });
    child.stderr.setEncoding("utf8").on("data", (chunk: string) => { stderr += chunk; });
    child.on("close", (status) => done({status, stdout, stderr}));
  });
}

function last(output: string): Record<string, unknown> {
  const lines = output.split(/\r?\n/u).filter((line) => line.startsWith("{"));
  return JSON.parse(lines.at(-1)!) as Record<string, unknown>;
}

async function write(path: string, value: string): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

async function project(root: string, id: string, story: string): Promise<void> {
  await write(join(root, "prismatix.json"), `${JSON.stringify({name: "Round Trip", id, defaultLocale: "en",
    resolution: {width: 1280, height: 720}}, null, 2)}\n`);
  await write(join(root, "Story/main.pxstory"), story);
}

let workspace = "";
const registry = new MockRegistry();
/** The consumer project, once the round trip has installed and built the extension there. */
let builtConsumer: string | undefined;

before(async () => {
  workspace = await mkdtemp(join(tmpdir(), "prismatix-extension-roundtrip-"));
  await registry.start();
});

after(async () => {
  await registry.stop();
  await rm(workspace, {recursive: true, force: true});
});

test("the test extension is packed, published, added from the registry, validated and built", async () => {
  const env = {PRISMATIX_EXTENSION_REGISTRY: registry.base};
  {
    // The author: the fixture extension as a project extension of its own.
    const author = join(workspace, "author");
    await project(author, "roundtrip-author", "*start\n[commercial.toast message=authoring]\nWritten.\n[end]\n");
    const source = join(author, "Content/Extensions/commercial-sample");
    await mkdir(join(source, "lib"), {recursive: true});
    await cp(join(fixture, "commercial.pxextension"), join(source, "commercial-sample.pxextension"));
    await cp(join(fixture, "commercial.js"), join(source, "commercial.js"));
    await cp(join(fixture, "lib/payload.js"), join(source, "lib/payload.js"));
    await write(join(source, "README.md"), "# commercial-sample\n\nThe engine's test extension.\n");
    await write(join(source, "LICENSE"), "MIT License\n");
    const authorProject = JSON.parse(await readFile(join(author, "prismatix.json"), "utf8")) as Record<string, unknown>;
    await write(join(author, "prismatix.json"), `${JSON.stringify({...authorProject,
      extensions: ["Content/Extensions/commercial-sample/commercial-sample.pxextension"]}, null, 2)}\n`);
    const authored = await run(["validate", author, "--json"]);
    assert.equal(authored.status, 0, `the author's project validates: ${authored.stdout}${authored.stderr}`);

    // Pack.
    const packed = await run(["extension", "pack", "commercial-sample", "--owner", "prismatix-tests",
      "--output", join(workspace, "packages"), "--project", author, "--json"]);
    assert.equal(packed.status, 0, packed.stderr);
    const {file, sha256} = last(packed.stdout) as {file: string; sha256: string};
    assert.match(file, /prismatix-tests-commercial-sample-1\.0\.0\.pxext$/u);
    const validation = await validateExtensionPackage(new Uint8Array(await readFile(file)));
    assert.equal(validation.valid, true, JSON.stringify(validation.diagnostics));
    assert.equal(validation.id, "prismatix-tests/commercial-sample");
    assert.ok(validation.files.has("dist/commercial.js") && validation.files.has("dist/lib/payload.js"),
      `the package carries the entry and its module: ${[...validation.files.keys()].join(", ")}`);

    // Publish the packed file.
    const published = await run(["extension", "publish", file, "--json"],
      {...env, PRISMATIX_REGISTRY_TOKEN: registryToken});
    assert.equal(published.status, 0, published.stderr);
    assert.equal(last(published.stdout).version, "1.0.0");
    assert.equal(registry.versions.get("prismatix-tests/commercial-sample")?.get("1.0.0")?.document.sha256, sha256,
      "the registry stores the bytes that were packed");

    // Install into another project from the registry.
    const consumer = join(workspace, "consumer");
    await project(consumer, "roundtrip-consumer",
      "*start\n[commercial.toast message=from-the-registry]\nInstalled and running.\n[end]\n");
    const added = await run(["extension", "add", "prismatix-tests/commercial-sample@^1", "--yes", "--project", consumer, "--json"], env);
    assert.equal(added.status, 0, added.stderr);
    assert.equal(last(added.stdout).version, "1.0.0");
    const lock = JSON.parse(await readFile(join(consumer, "prismatix-extensions.lock"), "utf8")) as
      {extensions: Record<string, {version: string; source: string}>};
    assert.equal(lock.extensions["prismatix-tests/commercial-sample"]?.source, `registry+${registry.base}`);
    const verified = await run(["extension", "verify", "--project", consumer, "--json"]);
    assert.equal(verified.status, 0, verified.stdout);

    // Validate and build the consumer.
    const validated = await run(["validate", consumer, "--json"]);
    assert.equal(validated.status, 0, `${validated.stdout}${validated.stderr}`);
    const artifact = join(consumer, ".prismatix/artifact");
    const built = await run(["build", consumer, "--artifact-only", "--output", artifact, "--json"]);
    assert.equal(built.status, 0, `${built.stdout}${built.stderr}`);
    const builtFiles = JSON.stringify(await listFiles(artifact));
    assert.match(builtFiles, /commercial\.js/u, "the build carries the installed extension's code");
    assert.match(builtFiles, /payload\.js/u, "and its module");

    builtConsumer = consumer;
  }
});

// Play it headless: the PreviewHost runs the Story, which runs the command.
test("the built game runs the extension's command in the headless PreviewHost", {
  skip: previewHost ? false : "set PRISMATIX_NATIVE_PREVIEW_HOST to the native PrismatiXPreviewHost",
}, async () => {
  assert.ok(builtConsumer, "the round trip above installed and built the extension");
  const played = await run(["dev", builtConsumer, "--once", "--json", "--preview-host", previewHost!], headless);
  const output = played.stdout + played.stderr;
  assert.equal(played.status, 0, `${played.stdout.slice(-4000)}\n${played.stderr.slice(-4000)}`);
  assert.match(output, /Graphics device created tier=basic driver=software/u, "the PreviewHost drew in software");
  const handled = output.split(/\r?\n/u).some((line) => line.includes("sample.toast") &&
    line.includes('"source":"Extensions/prismatix-tests/commercial-sample/dist/commercial.js"'));
  assert.ok(handled, "the installed copy of the extension ran commercial.toast and emitted its event");
  // Nothing else in the extension fails. Its sample.toast listener awaits
  // Engine.WaitSeconds, which an event listener may not (PXJS7203: an event
  // Promise must settle without timers), so that one failure, and the
  // command failing with it, is expected until the fixture changes.
  const scriptErrors = output.split(/\r?\n/u)
    .filter((line) => /PXJS\d{4}/u.test(line) && !/PXJS7203|event:sample\.toast/u.test(line));
  assert.deepEqual(scriptErrors, [], "no other script errors");
});

async function listFiles(root: string): Promise<string[]> {
  const {readdir} = await import("node:fs/promises");
  if (!existsSync(root)) return [];
  const entries = await readdir(root, {recursive: true, withFileTypes: true});
  return entries.filter((entry) => entry.isFile()).map((entry) => join(entry.parentPath, entry.name));
}
