// `prismatix extension create --template`: each purpose template is written,
// registered, validated and packed here; scripts/test-extension-templates.mjs
// (ctest PrismatiX.Player.ExtensionTemplates) plays them all in the QA
// Player, the native one with its library built by CMake.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdtemp, mkdir, readFile, readdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

import {EXTENSION_TEMPLATES, NATIVE_TEMPLATE_PLATFORMS, extensionSlug, nativeTemplateLibrary} from "../src/extension-templates.js";
import {nativeExtensions} from "../src/commands/dev.js";

const cli = resolve("dist/src/cli.js");

function run(args: readonly string[]) {
  return spawnSync(process.execPath, [cli, ...args], {encoding: "utf8"});
}

async function project(): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-templates-"));
  await writeFile(join(root, "prismatix.json"), `${JSON.stringify({name: "Templates", id: "templates",
    defaultLocale: "zh-TW", resolution: {width: 1280, height: 720},
    graphicsTier: "gpu-effects"}, null, 2)}\n`);
  await mkdir(join(root, "Story"), {recursive: true});
  await writeFile(join(root, "Story", "main.pxstory"), "*start\n你好。\n[end]\n");
  return root;
}

test("the native template's PxPluginAbi.h is the engine's, byte for byte", async () => {
  const shipped = await readFile(resolve("templates/extension/native/PxPluginAbi.h"));
  const engine = await readFile(resolve("../../PrismatiXEngine/Engine/Native/PxPluginAbi.h"));
  assert.ok(shipped.equals(engine), "copy PrismatiXEngine/Engine/Native/PxPluginAbi.h to packages/cli/templates/extension/native/");
});

test("every purpose template is created, registered, validated and packed", async () => {
  const root = await project();
  try {
    for (const template of EXTENSION_TEMPLATES) {
      const created = run(["extension", "create", `my-${template}`, "--project", root, "--json",
        ...(template === "native" ? ["--native"] : ["--template", template])]);
      assert.equal(created.status, 0, `${template}: ${created.stderr}`);
      const result = JSON.parse(created.stdout) as {created: string[]; manifest: string; notes: string[];
        extension: Record<string, unknown>};
      assert.ok(result.notes.some((note) => note.startsWith("Try it") || note.startsWith("Build the library")),
        `${template} says how to try it: ${result.notes.join(" | ")}`);
      const commands = (result.extension.commands ?? []) as {labels?: Record<string, string>}[];
      for (const command of commands)
        assert.deepEqual(Object.keys(command.labels ?? {}).sort(), ["en", "ja", "zh-CN", "zh-TW"],
          `${template}: each command is labelled in the four editor languages`);
      const expected: Record<string, readonly string[]> = {
        command: [], screen: ["ui/Ask.tsx"], hud: ["ui/Badge.tsx"],
        effect: ["effects/my-effect-sepia.pxeffect", "effects/my-effect-sepia.frag.hlsl"], "text-tag": [],
        native: ["PxPluginAbi.h", "src/my_native.c", "CMakeLists.txt"],
      };
      for (const file of expected[template]!)
        assert.ok(result.created.includes(`Content/Extensions/my-${template}/${file}`), `${template} writes ${file}`);
    }
    const settings = JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as {extensions: string[]};
    assert.deepEqual(settings.extensions, EXTENSION_TEMPLATES.map((template) =>
      `Content/Extensions/my-${template}/my-${template}.pxextension`));
    const native = JSON.parse(await readFile(join(root, "Content/Extensions/my-native/my-native.pxextension"), "utf8")) as
      {native: {services: string[]; libraries: Record<string, {path: string}>}; platforms: string[]};
    assert.deepEqual(native.native.services, ["my-native.greet"]);
    assert.deepEqual(Object.keys(native.native.libraries), [...NATIVE_TEMPLATE_PLATFORMS]);
    assert.equal(native.native.libraries["darwin-arm64"]!.path, nativeTemplateLibrary("my-native", "darwin-arm64"));
    assert.equal(nativeTemplateLibrary("my-native", "win32-x64"), "native/win32-x64/my_native.dll");
    assert.equal(nativeTemplateLibrary("my-native", "linux-arm64"), "native/linux-arm64/libmy_native.so");

    // validate: no template uses an experimental call (PXCLIEXT2005); nothing
    // is reported but that screens were not checked against a Player where
    // no built Runtime is found (PXCLI1042, as on CI).
    const validated = run(["validate", root]);
    assert.equal(validated.status, 0, validated.stderr);
    const warnings = [...validated.stderr.matchAll(/^warning (PX[A-Z]+\d+)/gmu)].map((match) => match[1]);
    assert.deepEqual(warnings.filter((code) => code !== "PXCLI1042"), [], validated.stderr);

    const packs = join(root, "packs");
    for (const template of EXTENSION_TEMPLATES.filter((name) => name !== "native")) {
      const packed = run(["extension", "pack", `my-${template}`, "--project", root, "--owner", "me", "--output", packs]);
      assert.equal(packed.status, 0, `${template}: ${packed.stderr}`);
    }
    // The native one packs once its library is built (the ctest builds it
    // with CMake and packs it); before that pack says what to do.
    const key = join(root, "keys", "native.pem");
    assert.equal(run(["extension", "keygen", key]).status, 0);
    const packed = run(["extension", "pack", "my-native", "--project", root, "--owner", "me", "--output", packs,
      "--signing-key", key]);
    assert.notEqual(packed.status, 0);
    assert.match(packed.stderr, /none of their files exist; build them first/u);
    assert.deepEqual((await readdir(packs)).filter((name) => name.endsWith(".pxext")).sort(),
      EXTENSION_TEMPLATES.filter((name) => name !== "native").map((template) => `me-my-${template}-1.0.0.pxext`).sort());
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("the effect template sets the GPU-effects tier a project has not chosen, and names one it has", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-templates-"));
  try {
    const manifest = (tier?: string) => `${JSON.stringify({name: "Fx", id: "fx", defaultLocale: "en",
      resolution: {width: 1280, height: 720}, ...(tier === undefined ? {} : {graphicsTier: tier})}, null, 2)}\n`;
    await writeFile(join(root, "prismatix.json"), manifest());
    await mkdir(join(root, "Story"), {recursive: true});
    await writeFile(join(root, "Story", "main.pxstory"), "*start\nHello.\n[effect fx-one-sepia 1s amount=0.8]\n[end]\n");
    const created = run(["extension", "create", "fx-one", "--template", "effect", "--project", root, "--json"]);
    assert.equal(created.status, 0, created.stderr);
    const result = JSON.parse(created.stdout) as {updated: string[]; notes: string[]};
    assert.ok(result.updated.includes("prismatix.json"));
    assert.match(result.notes[0]!, /Set "graphicsTier": "gpu-effects"/u);
    const settings = JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as Record<string, unknown>;
    assert.equal(settings.graphicsTier, "gpu-effects");
    assert.equal(settings.name, "Fx");
    const validated = run(["validate", root]);
    assert.equal(validated.status, 0, validated.stderr);
    assert.doesNotMatch(validated.stderr, /PXBUILD1020/u);
    // A tier the author chose is theirs: the note says what to change.
    await writeFile(join(root, "prismatix.json"), manifest("basic"));
    const basic = run(["extension", "create", "fx-two", "--template", "effect", "--project", root, "--json"]);
    assert.equal(basic.status, 0, basic.stderr);
    assert.match((JSON.parse(basic.stdout) as {notes: string[]}).notes[0]!, /"basic": change it to "gpu-effects".*PXBUILD1020/u);
    assert.equal((JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as Record<string, unknown>).graphicsTier,
      "basic");
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("a template is TypeScript with its own commands; an unknown one is named", async () => {
  const root = await project();
  try {
    for (const extra of [["--lang", "js"], ["--side", "both"], ["--command", "greet"]]) {
      const refused = run(["extension", "create", "x", "--template", "hud", "--project", root, ...extra]);
      assert.notEqual(refused.status, 0, extra.join(" "));
      assert.match(refused.stderr, /--template makes a TypeScript game extension/u);
    }
    const unknown = run(["extension", "create", "x", "--template", "widget", "--project", root]);
    assert.notEqual(unknown.status, 0);
    assert.match(unknown.stderr, /widget/u);
    assert.equal(existsSync(join(root, "Content")), false, "nothing is written");
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("names templates derive from an extension id", () => {
  assert.equal(extensionSlug("my-fx"), "my-fx");
  assert.equal(extensionSlug("My_FX.v2"), "my-fx-v2");
  assert.equal(extensionSlug("3d-cards"), "x3d-cards");
});

test("prismatix dev names the extensions whose native libraries the Preview does not load", () => {
  const manifest = (id: string, native: boolean) => JSON.stringify({id, ...(native ? {native: {abi: 1}} : {})});
  const files = {"Content/Extensions/b/b.pxextension": manifest("b", true), "Content/Extensions/a/a.pxextension": manifest("a", false),
    "Content/Extensions/c/c.pxextension": manifest("c", true), "Story/main.pxstory": "{"};
  assert.deepEqual(nativeExtensions({files} as never), ["b", "c"]);
});

