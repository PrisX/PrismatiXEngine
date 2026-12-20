import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync, readFileSync} from "node:fs";
import {mkdtemp, mkdir, readFile, rm, rmdir, symlink, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import test from "node:test";

import {ENGINE_HOST_BINDINGS} from "@prisx/prismatix-runtime";
import {validateExtensionPackage} from "@prisx/prismatix-authoring-sdk";

import {buildTypeScriptExtensions, extensionRemapper, remapExtensionStack} from "../src/extension-build.js";
import {PlayerOutput, type ExtensionLogRecord} from "../src/player-output.js";
import {createExtension} from "../src/extension-scaffold.js";

const cli = resolve("dist/src/cli.js");

function run(args: readonly string[], json = true) {
  return spawnSync(process.execPath, [cli, ...args, ...(json ? ["--json"] : [])], {encoding: "utf8"});
}

function records(output: string): Record<string, unknown>[] {
  return output.split(/\r?\n/u).filter((line) => line.startsWith("{"))
    .map((line) => JSON.parse(line) as Record<string, unknown>);
}

async function write(path: string, value: string): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value, "utf8");
}

/** A beginner project: prismatix.json and one Story file. */
async function project(story = "*start\nHello.\n[end]\n"): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-extension-"));
  await write(join(root, "prismatix.json"), `{
  "name": "Extension Test",
  "id": "extension-test",
  "defaultLocale": "en",
  "resolution": {"width": 1280, "height": 720}
}
`);
  await write(join(root, "Story/main.pxstory"), story);
  return root;
}

test("extension create scaffolds a typed TypeScript extension and registers it", async () => {
  const root = await project();
  try {
    const created = run(["extension", "create", "fx-kit", "--command", "greet,other.shout", "--action", "open",
      "--project", root]);
    assert.equal(created.status, 0, created.stderr);
    const result = JSON.parse(created.stdout) as {created: string[]; updated: string[]; manifest: string; entry: string};
    assert.deepEqual(result.created, ["Content/Extensions/fx-kit/fx-kit.pxextension",
      "Content/Extensions/fx-kit/main.ts", "Content/Extensions/fx-kit/tsconfig.json",
      "Content/Extensions/fx-kit/prismatix-extension.d.ts"]);
    assert.deepEqual(result.updated, ["prismatix.json"]);
    const manifest = JSON.parse(await readFile(join(root, result.manifest), "utf8")) as Record<string, unknown>;
    assert.equal(manifest.language, "typescript");
    assert.equal(manifest.entry, "main.ts");
    assert.deepEqual(manifest.capabilities, ["runtime", "ui"]);
    assert.deepEqual((manifest.commands as {id: string}[]).map((command) => command.id), ["fxKit.greet", "other.shout"]);
    assert.deepEqual((manifest.actions as {id: string}[]).map((action) => action.id), ["fxKit.open"]);
    const entry = await readFile(join(root, result.entry), "utf8");
    assert.match(entry, /import \{createPrismatiXContext, defineAction, defineCommand\} from "@prisx\/prismatix-runtime";/u);
    assert.match(entry, /defineCommand\("fxKit\.greet", \(\) => \{/u);
    assert.match(entry, /defineAction\("fxKit\.open", \(_args, context\) => \{/u);
    // The project text keeps its own layout; only the registration is added.
    assert.equal(await readFile(join(root, "prismatix.json"), "utf8"), `{
  "name": "Extension Test",
  "id": "extension-test",
  "defaultLocale": "en",
  "resolution": {"width": 1280, "height": 720},
  "extensions": ["Content/Extensions/fx-kit/fx-kit.pxextension"]
}
`);

    // Never overwrites: a second create fails and leaves every file alone.
    const before = await readFile(join(root, result.entry), "utf8");
    const again = run(["extension", "create", "fx-kit", "--project", root]);
    assert.equal(again.status, 1);
    assert.match(again.stderr, /already exists/u);
    const clash = run(["extension", "create", "fx-kit2", "--dir", "Content/Extensions/fx-kit", "--project", root]);
    assert.equal(clash.status, 1);
    assert.match(clash.stderr, /own folder/u);
    assert.equal(await readFile(join(root, result.entry), "utf8"), before);

    const added = run(["extension", "add-command", "fx-kit", "wait", "--await", "--project", root]);
    assert.equal(added.status, 0, added.stderr);
    assert.match(await readFile(join(root, result.entry), "utf8"),
      /defineCommand\("fxKit\.wait", async \(\) => \{\n {2}ctx\.log\.info\("fxKit\.wait"\);\n {2}await ctx\.time\.wait\(0\);/u);
    assert.match(await readFile(join(root, "Content/Extensions/fx-kit/prismatix-extension.d.ts"), "utf8"),
      /"fxKit\.wait": \{\n[^}]*readonly args: \{\};\n {6}readonly await: true;/u);
    const listed = JSON.parse(run(["extension", "list", "--project", root]).stdout) as {extensions: {id: string; commands: string[]}[]};
    assert.deepEqual(listed.extensions.map((item) => [item.id, item.commands]),
      [["fx-kit", ["fxKit.greet", "other.shout", "fxKit.wait"]]]);
    const types = JSON.parse(run(["extension", "types", "--project", root]).stdout) as {updated: string[]};
    assert.deepEqual(types.updated, [], "add-command already refreshed the declarations");

    const validated = run(["validate", root]);
    assert.equal(validated.status, 0, validated.stderr);
    assert.deepEqual(records(validated.stderr).filter((item) => item.severity !== "information" && item.code !== undefined &&
      String(item.code).startsWith("PXCLIEXT")), [], "the scaffold type-checks cleanly");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("two extensions that bring one screen route are PXBUILD1143; the project's own screen for it wins", async () => {
  const root = await project();
  try {
    const screen = `import {Group, Scene} from "@prisx/prismatix-authoring-sdk";
export default <Scene name="Shared" width={1280} height={720}><Group name="Root" fill /></Scene>;
`;
    for (const id of ["first", "second"]) {
      await write(join(root, `Content/Extensions/${id}/main.js`), "true;\n");
      await write(join(root, `Content/Extensions/${id}/ui/Shared.tsx`), screen);
      await write(join(root, `Content/Extensions/${id}/${id}.pxextension`), JSON.stringify({
        format: "PrismatiXExtension", schemaRevision: 1, language: "javascript", id, version: "1.0.0",
        requiredEngineVersion: ">=0.1.0 <0.2.0", entry: "main.js", capabilities: ["runtime", "ui"],
        safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
        commands: [], actions: [], ui: {routes: {shared: "ui/Shared.tsx"}}}, null, 2));
    }
    const manifestPath = join(root, "prismatix.json");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    manifest.extensions = ["Content/Extensions/first/first.pxextension", "Content/Extensions/second/second.pxextension"];
    await write(manifestPath, JSON.stringify(manifest, null, 2));
    const clash = run(["validate", root]);
    assert.notEqual(clash.status, 0);
    assert.match(clash.stdout + clash.stderr, /PXBUILD1143/u);
    assert.doesNotMatch(clash.stdout + clash.stderr, /PXBUILD1058/u, "routeOverrides keep their own code");
    // The project names its own screen for the route: no clash.
    await write(join(root, "Content/UI/Shared.tsx"), screen);
    manifest.uiEntryPoints = {shared: "Content/UI/Shared.tsx"};
    await write(manifestPath, JSON.stringify(manifest, null, 2));
    const own = run(["validate", root]);
    assert.doesNotMatch(own.stdout + own.stderr, /PXBUILD1143/u, own.stderr);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("a screen binds an extension's own strings by textKey, in a list item through a template", async () => {
  const root = await project();
  try {
    await write(join(root, "Content/Extensions/talk/main.js"), "true;\n");
    await write(join(root, "Content/Extensions/talk/ui/Talk.tsx"), `import {Group, ItemsPlaced, Scene, Text} from "@prisx/prismatix-authoring-sdk";
export default <Scene name="Talk" width={1280} height={720}>
  <Text name="Hello" size={[300, 40]} text="Hello" textKey="ext.talk.hello" />
  <ItemsPlaced name="Rows" size={[300, 400]} items={{path: "ext.talk.rows", key: "key", placement: "rect"}}>
    <Group name="Row" size={[300, 40]}>
      <Text name="New" size={[80, 40]} template="NEW" textKey="ext.talk.new" />
      <Text name="Count" size={[80, 40]} template="{item.read} / {item.total}" />
    </Group>
  </ItemsPlaced>
</Scene>;
`);
    await write(join(root, "Content/Extensions/talk/talk.pxextension"), JSON.stringify({
      format: "PrismatiXExtension", schemaRevision: 1, language: "javascript", id: "talk", version: "1.0.0",
      requiredEngineVersion: ">=0.1.0 <0.2.0", entry: "main.js", capabilities: ["runtime", "ui"],
      safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
      commands: [], actions: [], ui: {routes: {talk: "ui/Talk.tsx"}},
      strings: {"ext.talk.hello": {en: "Hello", ja: "こんにちは"}, "ext.talk.new": {en: "NEW"}},
      uiData: {"ext.talk.rows": {type: "list", fields: ["key", "read", "total", "rect"]}}}, null, 2));
    const manifestPath = join(root, "prismatix.json");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    manifest.extensions = ["Content/Extensions/talk/talk.pxextension"];
    await write(manifestPath, JSON.stringify(manifest, null, 2));
    const validated = run(["validate", root]);
    assert.equal(validated.status, 0, validated.stdout + validated.stderr);
    assert.doesNotMatch(validated.stderr, /PXBUILD1100|PXSDKUI1193/u, validated.stderr);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("extension create --lang js writes an Engine-global script and can skip registration", async () => {
  const root = await project();
  try {
    const result = await createExtension(root, "plain", {language: "js", directory: "Content/Extensions", register: false});
    assert.deepEqual(result.created, ["Content/Extensions/plain.pxextension", "Content/Extensions/main.js"]);
    assert.deepEqual(result.updated, []);
    const entry = await readFile(join(root, "Content/Extensions/main.js"), "utf8");
    assert.match(entry, /Engine\.RegisterCommand\("plain\.notify", async \(\{message\}\) => \{/u);
    assert.match(entry, /Engine\.RegisterAction\("plain\.openScreen", \(\{route\}, context\) => \{\n {2}if \(!context\.preview\) Engine\.ShowModal\(route\);/u);
    assert.doesNotMatch(entry, /import /u);
    assert.equal(JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")).extensions, undefined);
    await assert.rejects(createExtension(root, "bad id"), /Extension id/u);
    await assert.rejects(createExtension(root, "ok", {language: "rust"}), /--lang/u);
    await assert.rejects(createExtension(root, "ok", {directory: "../outside"}), /--dir/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("an extension's imports cannot read a file outside the project through a link", async (t) => {
  const root = await project("*start\nHello.\n[end]\n");
  const outside = await mkdtemp(join(tmpdir(), "prismatix-outside-"));
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const directory = join(root, "Content/Extensions/fx-kit");
    await write(join(outside, "secret.ts"), "export const secret = \"outside the project\";\n");
    await write(join(outside, "pkg/package.json"), JSON.stringify({name: "far-away", version: "1.0.0", main: "index.js"}));
    await write(join(outside, "pkg/index.js"), "exports.far = \"outside the project\";\n");
    try {
      await symlink(outside, join(directory, "linked"), "junction");
      await mkdir(join(root, "node_modules"), {recursive: true});
      await symlink(join(outside, "pkg"), join(root, "node_modules/far-away"), "junction");
    } catch (error) {
      t.skip(`links cannot be made here: ${String(error)}`);
      return;
    }
    const manifest = {"Content/Extensions/fx-kit/fx-kit.pxextension": runtimeManifestSource(root)};
    for (const [importLine, use] of [["import {secret} from \"./linked/secret\";", "secret"],
      ["// @ts-expect-error -- untyped\nimport {far} from \"far-away\";", "far"]] as const) {
      await write(join(directory, "main.ts"), [
        "import {createPrismatiXContext} from \"@prisx/prismatix-runtime\";", importLine,
        "const ctx = createPrismatiXContext();", `ctx.variables.set("x", ${use});`, ""].join("\n"));
      const result = await buildTypeScriptExtensions(root, manifest, {cache: false});
      assert.equal(result.builds["Content/Extensions/fx-kit/fx-kit.pxextension"], undefined, importLine);
      const refused = result.diagnostics.find(({code}) => code === "PXCLIEXT1001");
      // esbuild follows the link before loading, so the refusal names the real file outside.
      assert.match(refused?.message ?? "", /is not read, which (?:is|leads) outside the project/u, importLine);
      assert.ok(![...result.sources.values()].some((text) => text.includes("outside the project")));
    }
  } finally {
    // The links go first, by themselves, so no removal walks through them.
    for (const link of [join(root, "Content/Extensions/fx-kit/linked"), join(root, "node_modules/far-away")])
      await unlink(link).catch(() => rmdir(link)).catch(() => {});
    await rm(root, {recursive: true, force: true});
    await rm(outside, {recursive: true, force: true});
  }
});

test("build bundles a TypeScript extension into deterministic JavaScript the Player loads", async () => {
  const root = await project("*start\n[fxKit.greet name=\"Aoi\"]\nHello.\n[end]\n");
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const directory = join(root, "Content/Extensions/fx-kit");
    const manifestPath = join(directory, "fx-kit.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as {commands: {parameters: unknown[]}[]};
    manifest.commands[0]!.parameters = [{name: "name", type: "string", required: true}];
    await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`);
    await write(join(directory, "lib/format.ts"), "export const greeting = (name: string): string => `Hello, ${name}`;\n");
    await write(join(root, "node_modules/tiny-case/package.json"), JSON.stringify({name: "tiny-case", version: "1.0.0", main: "index.js"}));
    await write(join(root, "node_modules/tiny-case/index.js"), "exports.upper = (value) => String(value).toUpperCase();\n");
    await write(join(directory, "main.ts"), [
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "import {greeting} from \"./lib/format\";",
      "// @ts-expect-error -- an untyped CommonJS package still bundles",
      "import {upper} from \"tiny-case\";",
      "const ctx = createPrismatiXContext();",
      "defineCommand(\"fxKit.greet\", ({name}) => {",
      "  ctx.variables.set(\"greeting\", upper(greeting(name)));",
      "});",
      ""].join("\n"));
    const output = join(root, "artifact");
    const built = run(["build", root, "--artifact-only", "--output", output]);
    assert.equal(built.status, 0, built.stderr);
    const bundle = await readFile(join(output, "Content/Extensions/fx-kit/main.js"), "utf8");
    assert.match(bundle, /RegisterCommand/u, "the @prisx/prismatix-runtime facade is inside the bundle");
    assert.match(bundle, /Hello, \$\{name\}/u);
    assert.match(bundle, /toUpperCase/u);
    assert.doesNotMatch(bundle, /^\s*import\s/mu, "no import is left for the Player to resolve");
    assert.doesNotMatch(bundle, /sourceMappingURL/u);
    assert.doesNotMatch(bundle, new RegExp(root.replaceAll("\\", "\\\\").replace(/[.*+?^${}()|[\]]/gu, "\\$&"), "u"),
      "no machine path leaks into the bundle");
    const runtimeManifest = JSON.parse(await readFile(join(output, "Content/Extensions/fx-kit/fx-kit.pxextension"), "utf8")) as Record<string, unknown>;
    assert.equal(runtimeManifest.entry, "main.js");
    assert.equal(runtimeManifest.language, "javascript");
    assert.equal(existsSync(join(output, "Content/Extensions/fx-kit/main.ts")), false);
    assert.equal(existsSync(join(output, "Content/Extensions/fx-kit/lib/format.ts")), false);

    // The cache returns the same bytes; a cold build produces them again.
    const cached = await buildTypeScriptExtensions(root, {"Content/Extensions/fx-kit/fx-kit.pxextension": runtimeManifestSource(root)});
    const cold = await buildTypeScriptExtensions(root, {"Content/Extensions/fx-kit/fx-kit.pxextension": runtimeManifestSource(root)}, {cache: false});
    assert.equal(cached.builds["Content/Extensions/fx-kit/fx-kit.pxextension"]?.code, bundle);
    assert.equal(cold.builds["Content/Extensions/fx-kit/fx-kit.pxextension"]?.code, bundle);
    assert.deepEqual([...cold.sources.keys()].sort(), ["Content/Extensions/fx-kit/lib/format.ts",
      "Content/Extensions/fx-kit/main.ts", "node_modules/tiny-case/index.js"]);

    // A changed import invalidates the cache.
    await write(join(directory, "lib/format.ts"), "export const greeting = (name: string): string => `Hi, ${name}`;\n");
    const changed = await buildTypeScriptExtensions(root, {"Content/Extensions/fx-kit/fx-kit.pxextension": runtimeManifestSource(root)});
    assert.match(changed.builds["Content/Extensions/fx-kit/fx-kit.pxextension"]!.code, /Hi, \$\{name\}/u);

    // Player positions map back to the TypeScript line.
    const line = changed.builds["Content/Extensions/fx-kit/fx-kit.pxextension"]!.code.split("\n")
      .findIndex((text) => text.includes("Hi, ${name}")) + 1;
    assert.match(remapExtensionStack(`at greeting (Content/Extensions/fx-kit/main.js:${line}:30)`, root,
      ["Content/Extensions/fx-kit/fx-kit.pxextension"]), /at greeting \(Content\/Extensions\/fx-kit\/lib\/format\.ts:1:\d+\)/u);

    // While `run` plays, the Player's extension log lines become records at
    // their TypeScript source; terminal lines are remapped as they pass.
    const printed: string[] = [];
    const logged: ExtensionLogRecord[] = [];
    const playerOutput = new PlayerOutput(extensionRemapper(root, ["Content/Extensions/fx-kit/fx-kit.pxextension"]),
      (text) => printed.push(text), (record) => logged.push(record));
    playerOutput.push("[09:10:02.124] [error] [4242] [javascript] Error: boom\n    at greeting (Content/Extensions/fx-");
    playerOutput.push(`kit/main.js:${line}:30)\r\n    at <anonymous> (<prismatix-sandbox>:3:73)\n`);
    playerOutput.push("[09:10:02.125] [error] [4242] [diagnostic] PXJS7001 [Script.JavaScript] JavaScript execution failed\n");
    playerOutput.push("[09:10:02.126] [info] [4242] [javascript] hello 2\n[09:10:02.127] [warning] [4242] [javascript] careful");
    playerOutput.end();
    assert.equal(logged.length, 3);
    assert.equal(logged[0]!.severity, "error");
    assert.equal(logged[0]!.message, "Error: boom");
    assert.equal(logged[0]!.path, "Content/Extensions/fx-kit/lib/format.ts");
    assert.equal(logged[0]!.line, 1);
    assert.match(logged[0]!.details ?? "", /at greeting \(Content\/Extensions\/fx-kit\/lib\/format\.ts:1:\d+\)/u);
    assert.deepEqual(logged.slice(1).map((record) => [record.severity, record.message, record.path]),
      [["information", "hello 2", undefined], ["warning", "careful", undefined]]);
    assert.ok(printed.some((text) => /lib\/format\.ts:1:\d+/u.test(text)), "terminal lines are remapped");
    assert.equal(printed.length, 6);
  } finally { await rm(root, {recursive: true, force: true}); }
});

function runtimeManifestSource(root: string): unknown {
  return JSON.parse(readFileSync(join(root, "Content/Extensions/fx-kit/fx-kit.pxextension"), "utf8")) as unknown;
}

test("an extension brings its own effects and assets: Story names the effect, the package carries both", async () => {
  const root = await project("*start\nHello.\n[transition 1s effect=fx-wipe softness=0.3]\nAfter.\n[end]\n");
  try {
    const manifestPath = join(root, "prismatix.json");
    await writeFile(manifestPath, JSON.stringify({...JSON.parse(await readFile(manifestPath, "utf8")) as object,
      graphicsTier: "gpu-effects"}, null, 2));
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const folder = join(root, "Content/Extensions/fx-kit");
    const extensionManifest = join(folder, "fx-kit.pxextension");
    await writeFile(extensionManifest, JSON.stringify({...JSON.parse(await readFile(extensionManifest, "utf8")) as object,
      effects: [{id: "fx-wipe", source: "effects/fx-wipe.pxeffect"}]}, null, 2));
    await write(join(folder, "effects/fx-wipe.pxeffect"), JSON.stringify({format: "PrismatiXEffect", schemaRevision: 1,
      id: "fx-wipe", targetLayer: "transition", shader: "fx-wipe.frag.hlsl",
      uniforms: [{name: "softness", type: "number", slot: 0, default: 0.2, minimum: 0, maximum: 1}]}));
    await write(join(folder, "effects/fx-wipe.frag.hlsl"), "// a wipe\n");
    await write(join(folder, "assets/click.ogg"), "OggS");
    const validated = records(run(["validate", root]).stderr);
    assert.ok(!validated.some((item) => item.code === "PXBUILD1026" || item.severity === "error"), JSON.stringify(validated));
    // Without the extension's effect the same Story is refused.
    await writeFile(extensionManifest, JSON.stringify({...JSON.parse(await readFile(extensionManifest, "utf8")) as object,
      effects: []}, null, 2));
    assert.ok(records(run(["validate", root]).stderr).some((item) => item.code === "PXBUILD1026"));
    await writeFile(extensionManifest, JSON.stringify({...JSON.parse(await readFile(extensionManifest, "utf8")) as object,
      effects: [{id: "fx-wipe", source: "effects/fx-wipe.pxeffect"}]}, null, 2));
    const packed = records(run(["extension", "pack", "fx-kit", "--owner", "tests", "--output", join(root, "out"),
      "--project", root]).stdout).at(-1) as {file: string};
    const validation = await validateExtensionPackage(new Uint8Array(await readFile(packed.file)));
    assert.equal(validation.valid, true, JSON.stringify(validation.diagnostics));
    for (const file of ["effects/fx-wipe.pxeffect", "effects/fx-wipe.frag.hlsl", "assets/click.ogg"])
      assert.ok(validation.files.has(file), file);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a declared data file is reported missing, and extension data --init writes its default once", async () => {
  const root = await project();
  try {
    await createExtension(root, "talk", {commands: ["greet"]});
    const manifestPath = join(root, "Content/Extensions/talk/talk.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    await writeFile(manifestPath, JSON.stringify({...manifest, data: [{path: "Content/Talk/talk.json", include: "Content/Talk",
      displayName: "Who talks", schema: {type: "object", required: ["format"]}, default: {format: "Talk", people: []}}]}, null, 2));
    const validated = records(run(["validate", root]).stderr);
    assert.ok(validated.some((item) => item.code === "PXBUILD1145" && String(item.message).includes("Content/Talk/talk.json")),
      JSON.stringify(validated));
    const listed = records(run(["extension", "data", "--project", root]).stdout)[0] as
      {files: {path: string; exists: boolean; included: boolean; schema: boolean}[]};
    assert.deepEqual(listed.files.map((file) => [file.path, file.exists, file.included, file.schema]),
      [["Content/Talk/talk.json", false, true, true]]);
    const init = records(run(["extension", "data", "--init", "--project", root]).stdout)[0] as
      {created: string[]; updated: string[]};
    assert.deepEqual([init.created, init.updated], [["Content/Talk/talk.json"], []]);
    assert.deepEqual(JSON.parse(await readFile(join(root, "Content/Talk/talk.json"), "utf8")), {format: "Talk", people: []});
    // The build ships the declared folder without a resourceIncludes entry.
    assert.equal((JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as {resourceIncludes?: string[]})
      .resourceIncludes, undefined);
    await write(join(root, "Content/Talk/aoi.png"), "png");
    const artifact = join(root, "out-artifact");
    assert.equal(run(["build", root, "--artifact-only", "--output", artifact]).status, 0);
    for (const file of ["Content/Talk/talk.json", "Content/Talk/aoi.png"])
      assert.ok(existsSync(join(artifact, ...file.split("/"))), `${file} ships with the game`);
    await writeFile(join(root, "Content/Talk/talk.json"), "{\"format\": \"Talk\", \"people\": [\"Aoi\"]}\n");
    const again = records(run(["extension", "data", "--init", "--project", root]).stdout)[0] as {created: string[]};
    assert.deepEqual(again.created, [], "an existing file is never overwritten");
    assert.match(await readFile(join(root, "Content/Talk/talk.json"), "utf8"), /Aoi/u);
    assert.ok(!records(run(["validate", root]).stderr).some((item) => item.code === "PXBUILD1145"));
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a picture a data file names ships when its schema field has resourceFilter; otherwise the build warns", async () => {
  const root = await project();
  try {
    await createExtension(root, "talk", {commands: ["greet"]});
    const manifestPath = join(root, "Content/Extensions/talk/talk.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    await writeFile(manifestPath, JSON.stringify({...manifest, data: [{path: "Content/Talk/talk.json",
      schema: {type: "object", properties: {people: {type: "array", items: {type: "object", properties: {
        name: {type: "string"}, portrait: {type: "string", resourceFilter: "image/*"}}}}, banner: {type: "string"}}},
      default: {people: []}}]}, null, 2));
    await write(join(root, "Assets/People/aoi.png"), "png");
    await write(join(root, "Assets/People/banner.png"), "png");
    await write(join(root, "Content/Talk/talk.json"), JSON.stringify({people: [{name: "Aoi", portrait: "Assets/People/aoi.png"}],
      banner: "Assets/People/banner.png"}));
    const validated = records(run(["validate", root]).stderr);
    const warned = validated.filter((item) => item.code === "PXBUILD1148");
    assert.deepEqual(warned.map((item) => String(item.message)),
      ["Content/Talk/talk.json names Assets/People/banner.png (/banner), which does not ship with the game"], JSON.stringify(validated));
    const artifact = join(root, "out-artifact");
    assert.equal(run(["build", root, "--artifact-only", "--output", artifact]).status, 0);
    assert.ok(existsSync(join(artifact, "Assets/People/aoi.png")), "the marked picture ships");
    assert.ok(!existsSync(join(artifact, "Assets/People/banner.png")), "the unmarked one does not");
    // A resourceFilter that is not a media kind or a file-name glob is refused.
    await writeFile(manifestPath, JSON.stringify({...manifest, data: [{path: "Content/Talk/talk.json",
      schema: {type: "object", properties: {banner: {type: "string", resourceFilter: "pictures/"}}}, default: {}}]}, null, 2));
    assert.ok(records(run(["validate", root]).stderr).some((item) => item.code === "PXSDKSEM1138"));
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a build rewrites stale manifest types; a check only warns about them", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const manifestPath = "Content/Extensions/fx-kit/fx-kit.pxextension";
    const typesPath = join(root, "Content/Extensions/fx-kit/prismatix-extension.d.ts");
    const manifest = runtimeManifestSource(root) as {commands: {id: string; parameters: unknown[]}[]};
    // The manifest gains a command by hand: the declarations on disk are stale.
    const edited = {...manifest, commands: [...manifest.commands, {id: "fxKit.wave", parameters: []}]};
    await writeFile(join(root, manifestPath), JSON.stringify(edited, null, 2));
    const checked = await buildTypeScriptExtensions(root, {[manifestPath]: edited}, {cache: false});
    assert.ok(checked.diagnostics.some((item) => item.code === "PXCLIEXT2003"));
    assert.doesNotMatch(await readFile(typesPath, "utf8"), /fxKit\.wave/u);
    const built = await buildTypeScriptExtensions(root, {[manifestPath]: edited}, {cache: false, refreshDeclarations: true});
    assert.ok(!built.diagnostics.some((item) => item.code === "PXCLIEXT2003"));
    assert.match(await readFile(typesPath, "utf8"), /"fxKit\.wave"/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("validate reports TypeScript errors as located warnings and sandbox misuse", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    await write(join(root, "Content/Extensions/fx-kit/main.ts"), [
      "import {defineCommand} from \"@prisx/prismatix-runtime\";",
      "defineCommand(\"fxKit.greet\", ({name}) => {",
      "  const count: number = \"three\";",
      "  console.log(name, count, Date.now(), Math.random());",
      "});",
      "defineCommand(\"fxKit.undeclared\", () => {});",
      ""].join("\n"));
    const validated = run(["validate", root]);
    assert.equal(validated.status, 0, "type errors are warnings: the build still runs");
    const warnings = records(validated.stderr).filter((item) => String(item.code).startsWith("PXCLIEXT"));
    const at = (code: string) => warnings.filter((item) => item.code === code).map((item) => {
      const span = item.span as {path: string; start: {line: number; column: number}};
      return `${span.path}:${span.start.line}:${span.start.column}`;
    });
    assert.deepEqual(at("PXCLIEXT2001"), [
      "Content/Extensions/fx-kit/main.ts:2:32",
      "Content/Extensions/fx-kit/main.ts:3:9",
      "Content/Extensions/fx-kit/main.ts:6:15",
    ], JSON.stringify(warnings, null, 2));
    assert.deepEqual(at("PXCLIEXT2002"), [
      "Content/Extensions/fx-kit/main.ts:4:28",
      "Content/Extensions/fx-kit/main.ts:4:40",
    ]);
    assert.ok(warnings.every((item) => item.severity === "warning"));
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a Node.js import or a syntax error stops the build with the source position", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const entry = join(root, "Content/Extensions/fx-kit/main.ts");
    await write(entry, "import {readFileSync} from \"node:fs\";\nreadFileSync(\"x\");\n");
    const nodeImport = run(["validate", root]);
    assert.equal(nodeImport.status, 1);
    const error = records(nodeImport.stderr).find((item) => item.code === "PXCLIEXT1001");
    assert.match(String(error?.message), /"node:fs" is a Node\.js module/u);
    assert.equal((error?.span as {start: {line: number}} | undefined)?.start.line, 1);
    await write(entry, "const broken = ;\n");
    const syntax = run(["validate", root]);
    assert.equal(syntax.status, 1);
    assert.equal(records(syntax.stderr).find((item) => item.code === "PXCLIEXT1001")?.path,
      "Content/Extensions/fx-kit/main.ts");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("every Engine binding of the native JavaScriptHost is typed by @prisx/prismatix-runtime", (context) => {
  const source = fileURLToPath(new URL("../../../../PrismatiXEngine/Engine/Script/JavaScriptHostBindings.cpp", import.meta.url));
  if (!existsSync(source)) { context.skip("engine sources are not beside this package"); return; }
  const text = readFileSync(source, "utf8");
  const sandbox = text.slice(text.indexOf("::BindEngine()"), text.indexOf("delete Engine.__runtimeCall"));
  const native = new Set([
    ...[...sandbox.matchAll(/JS_SetPropertyStr\(\s*context, engine, "(\w+)"/gu)].map((match) => match[1]!),
    ...[...sandbox.matchAll(/^\s*(\w+): \{ value:/gmu)].map((match) => match[1]!),
  ].filter((name) => name !== "__runtimeCall"));
  assert.ok(native.size > 100, "the binding list was not found in JavaScriptHostBindings.cpp");
  const typed: readonly string[] = ENGINE_HOST_BINDINGS;
  assert.deepEqual([...native].filter((name) => !typed.includes(name)), [],
    "native Engine bindings missing from @prisx/prismatix-runtime");
  assert.deepEqual(typed.filter((name) => !native.has(name)), [],
    "@prisx/prismatix-runtime declares Engine bindings the native host does not install");
});

test("validate warns when code uses a host capability the manifest does not declare", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    await write(join(root, "Content/Extensions/fx-kit/main.ts"), [
      "import {createPrismatiXContext, defineAction, defineCommand} from \"@prisx/prismatix-runtime\";",
      "const ctx = createPrismatiXContext();",
      "const saved = ctx.state.define(\"fx.saved\", {initial: 0});",
      "defineCommand(\"fxKit.greet\", () => { ctx.audio.playSE(\"a.ogg\"); Engine.Save(1); saved.set(1); });",
      ""].join("\n"));
    const validated = run(["validate", root]);
    const findings = records(validated.stderr).filter((item) => item.code === "PXCLIEXT2004")
      .map((item) => String(item.message).split(" needs ")[0] + ":" + String(item.message).match(/"(\w+)"/u)?.[1]);
    assert.deepEqual(findings, ["ctx.state:persistence", "ctx.audio:audio", "Engine.Save:persistence"],
      validated.stderr);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("validate warns once per member when code uses an experimental part of the runtime API", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const manifestPath = join(root, "Content/Extensions/fx-kit/fx-kit.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as {apiVersion?: string};
    assert.equal(manifest.apiVersion, "0.1", "extension create writes the API line");
    await write(join(root, "Content/Extensions/fx-kit/main.ts"), [
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "import {createPrismatiXRaw} from \"@prisx/prismatix-runtime/raw\";",
      "const ctx = createPrismatiXContext();",
      "defineCommand(\"fxKit.greet\", () => {",
      "  ctx.session.filterLines((line) => line.text);",
      "  ctx.session.filterLines((line) => line.text.trim());",
      "  ctx.ui.setData(\"ext.fx.ready\", true);",
      "  void createPrismatiXRaw;",
      "});",
      ""].join("\n"));
    const validated = run(["validate", root]);
    const findings = records(validated.stderr).filter((item) => item.code === "PXCLIEXT2005")
      .map((item) => String(item.message).split(" is experimental")[0]);
    // line.text: a member of LineFilterInput, which is experimental too.
    assert.deepEqual(findings.sort(), ["@prisx/prismatix-runtime/raw", "ctx.session.filterLines", "line.text"], validated.stderr);
    // pack records them in the package; inspect --json says so, and which API lines this engine runs.
    const output = join(root, "packed");
    const packed = run(["extension", "pack", "fx-kit", "--owner", "owen", "--output", output, "--project", root]);
    assert.equal(packed.status, 0, packed.stderr);
    const file = (JSON.parse(packed.stdout) as {file: string}).file;
    const inspect = (args: readonly string[] = []) => {
      const result = run(["extension", "inspect", file, ...args]);
      assert.equal(result.status, 0, result.stderr);
      return JSON.parse(result.stdout) as {api: {status: string; apiVersion?: string; oldest: string; newest: string};
        experimental?: {member: string; path: string; line?: number}[]};
    };
    for (const inspected of [inspect(), inspect(["--project", root])]) {
      assert.equal(inspected.api.status, "accepted");
      assert.equal(inspected.api.apiVersion, "0.1");
      assert.equal(inspected.api.oldest, "0.1");
      assert.deepEqual(inspected.experimental?.map((use) => `${use.member}@${use.path}:${use.line}`).sort(),
        ["@prisx/prismatix-runtime/raw@main.ts:2", "ctx.session.filterLines@main.ts:5", "line.text@main.ts:5"]);
    }
    await writeFile(manifestPath, JSON.stringify({...manifest, apiVersion: "9.0"}), "utf8");
    const later = run(["extension", "pack", "fx-kit", "--owner", "owen", "--output", join(root, "later"), "--project", root]);
    assert.equal(later.status, 0, later.stderr);
    const tooNew = JSON.parse(run(["extension", "inspect", (JSON.parse(later.stdout) as {file: string}).file]).stdout) as
      {api: {status: string}};
    assert.equal(tooNew.api.status, "tooNew");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("inspect --json gives the UI data and data file texts in each editor language", async () => {
  const root = await project();
  try {
    await createExtension(root, "fx-kit", {commands: ["greet"]});
    const manifestPath = join(root, "Content/Extensions/fx-kit/fx-kit.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
    const unread = {"zh-TW": "未讀訊息", "zh-CN": "未读消息", ja: "未読メッセージ", en: "Unread messages"};
    const contacts = {"zh-TW": "聯絡人", "zh-CN": "联系人", ja: "連絡先", en: "Contacts"};
    await writeFile(manifestPath, JSON.stringify({...manifest,
      capabilities: [...manifest.capabilities as string[], "ui"],
      uiData: {"ext.fx.unread": {type: "integer", description: "Unread messages", descriptions: unread}},
      data: [{path: "Content/Fx/fx.json", displayName: "Contacts", labels: contacts, default: {contacts: []},
        schema: {type: "object", properties: {contacts: {type: "array", title: "Contacts", labels: contacts,
          items: {type: "object", properties: {name: {type: "string", descriptions: {ja: "名前", en: "Name"}}}}}}}}]}), "utf8");
    await write(join(root, "Content/Fx/fx.json"), JSON.stringify({contacts: []}));
    const packed = run(["extension", "pack", "fx-kit", "--owner", "owen", "--output", join(root, "packed"), "--project", root]);
    assert.equal(packed.status, 0, packed.stderr);
    // Outside a project and inside one (the summary an install shows).
    for (const args of [[], ["--project", root]]) {
      const inspected = run(["extension", "inspect", (JSON.parse(packed.stdout) as {file: string}).file, ...args]);
      assert.equal(inspected.status, 0, inspected.stderr);
      const summary = JSON.parse(inspected.stdout) as {uiData?: Record<string, {descriptions?: unknown}>;
        data?: {path: string; labels?: unknown; fields: unknown[]}[]};
      assert.deepEqual(summary.uiData?.["ext.fx.unread"]?.descriptions, unread, inspected.stdout);
      assert.deepEqual(summary.data, [{path: "Content/Fx/fx.json", displayName: "Contacts", labels: contacts, fields: [
        {pointer: "/properties/contacts", title: "Contacts", labels: contacts},
        {pointer: "/properties/contacts/items/properties/name", descriptions: {ja: "名前", en: "Name"}}]}]);
    }
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("every export of @prisx/prismatix-runtime says @since which API line it is in", async () => {
  const {ts} = await import("../src/typescript.js");
  const folder = dirname(fileURLToPath(import.meta.resolve("@prisx/prismatix-runtime")));
  const missing: string[] = [];
  for (const name of ["index", "raw", "native", "text"]) {
    const file = join(folder, `${name}.d.ts`);
    const source = ts.createSourceFile(file, readFileSync(file, "utf8"), ts.ScriptTarget.Latest, true);
    for (const statement of source.statements) {
      if ((ts.getCombinedModifierFlags(statement as never) & ts.ModifierFlags.Export) === 0) continue;
      const declared = ts.isVariableStatement(statement) ? statement.declarationList.declarations[0]?.name.getText(source)
        : (statement as {name?: {getText(source: unknown): string}}).name?.getText(source);
      if (declared === undefined) continue;
      if (!ts.getJSDocTags(statement).some((tag) => tag.tagName.text === "since") &&
          !(ts.isVariableStatement(statement) && ts.getJSDocTags(statement.declarationList.declarations[0]!)
            .some((tag) => tag.tagName.text === "since")))
        missing.push(`${name}: ${declared}`);
    }
  }
  assert.deepEqual(missing, []);
});
