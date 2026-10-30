import assert from "node:assert/strict";
import {mkdir, mkdtemp, readFile, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {distributionLineage, readReleaseLineage, recordReleaseLineage, releaseLineageFile,
  saveMigrationHint, type ReleaseLineage} from "../src/release-lineage.js";

const f1 = "1".repeat(64);
const f2 = "2".repeat(64);
const lineage: ReleaseLineage = {packageFingerprint: f2, contentVersion: "chapter-1", saveVersion: 1};

async function writeManifest(root: string, manifest: unknown): Promise<void> {
  await mkdir(join(root, "Package"), {recursive: true});
  await writeFile(join(root, "Package", "manifest.json"), JSON.stringify(manifest), "utf8");
}

test("release lineage round-trips through the project and rejects another game", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-lineage-"));
  assert.equal(await readReleaseLineage(root, "game"), undefined);
  assert.equal(await recordReleaseLineage(root, "game", lineage), true);
  assert.equal(await recordReleaseLineage(root, "game", lineage), false,
    "an unchanged lineage leaves the tracked file untouched");
  assert.deepEqual(await readReleaseLineage(root, "game"), lineage);
  await assert.rejects(readReleaseLineage(root, "other-game"), /records game "game"/u);
  const path = join(root, releaseLineageFile);
  const stored = JSON.parse(await readFile(path, "utf8")) as Record<string, unknown>;
  assert.deepEqual(Object.keys(stored).sort(),
    ["contentVersion", "format", "gameId", "packageFingerprint", "saveVersion", "schemaRevision"]);
  // 0.1.0 also wrote these; they are read past.
  await writeFile(path, JSON.stringify({...stored, compatibleSaveFingerprints: [f1],
    legacyReaders: [{keyId: "legacy-archive-v1", secret: "x"}]}), "utf8");
  assert.deepEqual(await readReleaseLineage(root, "game"), lineage);
  await writeFile(path, JSON.stringify({...stored, saveVersion: 0}), "utf8");
  await assert.rejects(readReleaseLineage(root, "game"), /saveVersion/u);
});

test("distribution lineage reads a packaged manifest", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-lineage-dist-"));
  assert.equal(await distributionLineage(root, "game"), undefined);
  await writeManifest(root, {gameId: "game", packageFingerprint: f2.toUpperCase(),
    contentVersion: "chapter-1", saveVersion: 1,
    persistence: {dataId: "game", keyId: "game-data-v1"}});
  assert.deepEqual(await distributionLineage(root, "game"), lineage);
  assert.equal(await distributionLineage(root, "other-game"), undefined);
});

test("pack points out a version change no save migration starts from", () => {
  const project = {id: "game", contentVersion: "chapter-1", saveVersion: 1};
  assert.equal(saveMigrationHint(project, undefined), undefined, "a first release has no predecessor");
  assert.equal(saveMigrationHint(project, lineage), undefined, "the same version needs nothing");
  const bumped = {...project, contentVersion: "chapter-2"};
  assert.match(saveMigrationHint(bumped, lineage) ?? "",
    /"chapter-1".*no saveMigrations entry.*load as they are/su);
  assert.equal(saveMigrationHint({...bumped, saveMigrations: [{
    from: {contentVersion: "chapter-1", saveVersion: 1},
    to: {contentVersion: "chapter-2", saveVersion: 1}}]}, lineage), undefined);
});
