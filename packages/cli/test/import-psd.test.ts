import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, readFile, readdir, rm, writeFile, copyFile, mkdir} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

import {validateDocument} from "@prisx/prismatix-authoring-sdk";

const cli = resolve("dist/src/cli.js");
const sample = resolve("../../extensions/official/psd-sprites/sample/Art/yuki.psd");

function run(args: readonly string[], cwd: string) {
  return spawnSync(process.execPath, [cli, ...args], {cwd, encoding: "utf8"});
}

test("import psd writes the layers, one portrait per outfit and face, and the character; again it changes nothing", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-import-psd-"));
  try {
    await writeFile(join(root, "prismatix.json"), `${JSON.stringify({name: "PSD", id: "psd", defaultLocale: "zh-TW",
      resolution: {width: 1280, height: 720}, characters: [{alias: "other", displayName: "Other", source: "Characters/other.pxcharacter"}]}, null, 2)}\n`);
    await mkdir(join(root, "Art"));
    await copyFile(sample, join(root, "Art", "yuki.psd"));
    const first = run(["import", "psd", "Art/yuki.psd", ".", "--character", "yuki", "--name", "由紀", "--json"], root);
    assert.equal(first.status, 0, first.stderr);
    const summary = JSON.parse(first.stdout) as {imported: string; portraits: string[]; defaultPortrait: string;
      created: string[]; updated: string[]; layers: number};
    assert.equal(summary.imported, "psd");
    assert.equal(summary.defaultPortrait, "school_normal");
    assert.deepEqual([...summary.portraits].sort(), ["casual_normal", "casual_smile", "casual_surprised",
      "school_normal", "school_smile", "school_surprised"]);
    const folder = join(root, "Assets", "Characters", "yuki");
    const pngs = await readdir(join(folder, "layers"));
    assert.equal(pngs.length, summary.layers);
    assert.ok(pngs.includes("smile.png") && pngs.includes("outfit-casual.png"), pngs.join(", "));
    const portrait = JSON.parse(await readFile(join(folder, "school_smile.pxportrait"), "utf8")) as unknown;
    assert.equal(validateDocument("portrait", portrait).valid, true);
    const character = JSON.parse(await readFile(join(root, "Characters", "yuki.pxcharacter"), "utf8")) as
      {displayName: string; defaultExpressionId: string; expressions: {name: string; aliases: string[]; assetPath: string}[]};
    assert.equal(character.displayName, "由紀");
    assert.equal(character.defaultExpressionId, "school_normal");
    assert.equal(character.expressions.length, 6);
    assert.deepEqual(character.expressions.find((item) => item.name === "school_normal")?.aliases, ["default"]);
    const manifest = JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as {characters: {alias: string}[]};
    assert.deepEqual(manifest.characters.map((item) => item.alias), ["other", "yuki"]);
    // Kept across a re-import: the author's own fields and expressions.
    await writeFile(join(root, "Characters", "yuki.pxcharacter"), JSON.stringify({...character, nameColor: "#8FD6DC",
      expressions: [...character.expressions, {name: "sketch", aliases: [], assetPath: "Assets/sketch.png"}]}, null, 2));
    const again = run(["import", "psd", "Art/yuki.psd", ".", "--character", "yuki", "--json"], root);
    assert.equal(again.status, 0, again.stderr);
    const second = JSON.parse(again.stdout) as {created: string[]; updated: string[]};
    assert.deepEqual(second.created, []);
    const kept = JSON.parse(await readFile(join(root, "Characters", "yuki.pxcharacter"), "utf8")) as
      {nameColor?: string; expressions: {name: string}[]};
    assert.equal(kept.nameColor, "#8FD6DC");
    assert.equal(kept.expressions.length, 7);
    assert.ok(kept.expressions.some((item) => item.name === "sketch"));
    // A file that is no PSD, and a missing --character, say so.
    await writeFile(join(root, "Art", "not.psd"), "hello");
    const broken = run(["import", "psd", "Art/not.psd", ".", "--character", "x"], root);
    assert.notEqual(broken.status, 0);
    assert.match(broken.stderr, /PXCLI1904/u);
    assert.match(broken.stderr, /not a Photoshop document/u);
    const unnamed = run(["import", "psd", "Art/yuki.psd", "."], root);
    assert.notEqual(unnamed.status, 0);
    assert.match(unnamed.stderr, /--character/u);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
