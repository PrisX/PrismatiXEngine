// A project switches off what an extension puts in a slot:
// `{"slot": "hud.corner", "extension": "<manifest id>", "off": true}` in
// prismatix.json's uiSlots. The built game the Player reads has no route for
// it, the project's own slot controls stay, and validate refuses an entry for
// an extension the project does not list or a slot that extension does not fill.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, mkdir, readFile, readdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

const cli = resolve("dist/src/cli.js");
const run = (args: readonly string[]) => spawnSync(process.execPath, [cli, ...args], {encoding: "utf8"});

async function find(folder: string, name: string): Promise<string | undefined> {
  for (const entry of await readdir(folder, {withFileTypes: true})) {
    const path = join(folder, entry.name);
    if (entry.isDirectory()) {
      const found = await find(path, name);
      if (found) return found;
    } else if (entry.name === name) return path;
  }
  return undefined;
}

test("uiSlots {slot, extension, off: true} leaves an extension's slot controls out of the built game", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-slots-off-"));
  try {
    await writeFile(join(root, "prismatix.json"), `${JSON.stringify({name: "Slots off", id: "slots-off",
      defaultLocale: "en", resolution: {width: 1280, height: 720}}, null, 2)}\n`);
    await mkdir(join(root, "Story"), {recursive: true});
    await writeFile(join(root, "Story", "main.pxstory"), "*start\nHello.\n[end]\n");
    const created = run(["extension", "create", "badge", "--template", "hud", "--project", root, "--json"]);
    assert.equal(created.status, 0, created.stderr);
    const manifest = JSON.parse(await readFile(join(root, "Content/Extensions/badge/badge.pxextension"), "utf8")) as
      {id: string; slots: {slot: string}[]};
    assert.deepEqual(manifest.slots.map((slot) => slot.slot), ["hud.corner"]);
    await mkdir(join(root, "Content/UI"), {recursive: true});
    await writeFile(join(root, "Content/UI/Gold.tsx"), [
      `import {Scene, Text} from "@prisx/prismatix-authoring-sdk";`,
      `export default <Scene name="Gold" width={1280} height={720}>`,
      `  <Text name="GoldLabel" size={[120, 40]} text="Gold" />`,
      `</Scene>;`, ""].join("\n"));
    const project = JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as Record<string, unknown>;
    const withSlots = async (uiSlots: unknown[]) =>
      writeFile(join(root, "prismatix.json"), `${JSON.stringify({...project, uiSlots}, null, 2)}\n`);
    const built = async (): Promise<string[]> => {
      const output = join(root, ".prismatix", "slots-artifact");
      await rm(output, {recursive: true, force: true});
      const build = run(["build", root, "--artifact-only", "--output", output, "--json"]);
      assert.equal(build.status, 0, `${build.stdout}${build.stderr}`);
      const document = await find(output, "project.pxproject");
      assert.ok(document, "the build writes project.pxproject");
      const entryPoints = (JSON.parse(await readFile(document, "utf8")) as {uiEntryPoints?: Record<string, string>})
        .uiEntryPoints ?? {};
      return Object.keys(entryPoints).filter((route) => route.startsWith("slot.")).sort();
    };

    // Both: the extension's badge and the project's own label.
    await withSlots([{slot: "hud.corner", screen: "Content/UI/Gold.tsx"}]);
    assert.deepEqual(await built(), ["slot.hud.corner.0", "slot.hud.corner.1"]);

    // The extension's switched off: only the project's own is left.
    await withSlots([{slot: "hud.corner", extension: manifest.id, off: true},
      {slot: "hud.corner", screen: "Content/UI/Gold.tsx"}]);
    const validated = run(["validate", root, "--json"]);
    assert.equal(validated.status, 0, validated.stdout);
    assert.deepEqual(await built(), ["slot.hud.corner.0"]);
    const output = join(root, ".prismatix", "slots-artifact");
    const routes = JSON.parse(await readFile((await find(output, "project.pxproject"))!, "utf8")) as
      {uiEntryPoints: Record<string, string>; uiSlots?: unknown};
    assert.equal(routes.uiSlots, undefined, "the Player gets routes, not the authored list");
    const slotScreen = JSON.parse(await readFile(join(output, routes.uiEntryPoints["slot.hud.corner.0"]!), "utf8")) as
      {nodes: {name: string}[]};
    assert.ok(slotScreen.nodes.some((node) => node.name === "GoldLabel") &&
      !slotScreen.nodes.some((node) => node.name === "BadgeBox"), "the slot route left is the project's label");

    // An extension the project does not list, and a slot the extension does not fill.
    for (const [entry, words] of [[{slot: "hud.corner", extension: "nosuch", off: true}, /not one of the project's extensions/u],
      [{slot: "hud.quick-menu", extension: manifest.id, off: true}, /puts nothing in that slot/u]] as const) {
      await withSlots([entry]);
      const refused = run(["validate", root, "--json"]);
      assert.notEqual(refused.status, 0, `${JSON.stringify(entry)} is refused`);
      assert.match(refused.stdout + refused.stderr, /PXBUILD1147/u);
      assert.match(refused.stdout + refused.stderr, words);
    }
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
