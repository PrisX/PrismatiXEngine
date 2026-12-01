// A game folder in a project is reused or started only when this user's CLI
// published it (reuse-records.ts): records in the project folder itself
// travel with a shared project, so they prove nothing.
import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";
import {outputOwnershipMarker} from "../src/output-safety.js";
import {reuseRecordMatches, userStateDirectory, writeReuseRecord} from "../src/reuse-records.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));

test("reuse records live outside projects and follow the output's inventory", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-reuse-"));
  const previous = process.env.PRISMATIX_USER_STATE_DIR;
  try {
    process.env.PRISMATIX_USER_STATE_DIR = join(root, "user-a");
    const output = join(root, "game", ".prismatix", "run");
    await mkdir(output, {recursive: true});
    await writeFile(join(output, outputOwnershipMarker), JSON.stringify({format: "PrismatiXOutput/1", files: {}}));
    // A package with its own marker, key file and provenance but no record of this user's.
    assert.equal(await reuseRecordMatches(output, "loose", "a".repeat(64)), false);
    await writeReuseRecord(output, {loose: "a".repeat(64), package: "b".repeat(64)});
    assert.equal(await reuseRecordMatches(output, "loose", "a".repeat(64)), true);
    assert.equal(await reuseRecordMatches(output, "package", "c".repeat(64)), false);
    assert.equal(await reuseRecordMatches(output), true);
    assert.ok(!userStateDirectory().startsWith(join(root, "game")));
    // Another user (or the same project on another computer) has no record.
    process.env.PRISMATIX_USER_STATE_DIR = join(root, "user-b");
    assert.equal(await reuseRecordMatches(output), false);
    // A changed inventory (a swapped Player listed in the marker) is not reused.
    process.env.PRISMATIX_USER_STATE_DIR = join(root, "user-a");
    await writeFile(join(output, outputOwnershipMarker), JSON.stringify({format: "PrismatiXOutput/1",
      files: {"PrismatiXPlayer.exe": "d".repeat(64)}}));
    assert.equal(await reuseRecordMatches(output, "loose", "a".repeat(64)), false);
  } finally {
    process.env.PRISMATIX_USER_STATE_DIR = previous;
    await rm(root, {recursive: true, force: true});
  }
});

test("prismatix test does not start a Player a project brought along in dist/", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-planted-player-"));
  try {
    const project = join(root, "game");
    const exe = process.platform === "win32" ? ".exe" : "";
    await mkdir(join(project, "dist", "planted"), {recursive: true});
    await mkdir(join(project, "tests", "journeys"), {recursive: true});
    await writeFile(join(project, "prismatix.json"), JSON.stringify({name: "Planted", id: "planted"}));
    await writeFile(join(project, "dist", "planted", `PrismatiXPlayerQA${exe}`), "not a program");
    await writeFile(join(project, "dist", "planted", outputOwnershipMarker), JSON.stringify({format: "PrismatiXOutput/1", files: {}}));
    await writeFile(join(project, "tests", "journeys", "a.mjs"), "export default async function () {}\n");
    const result = spawnSync(process.execPath, [cli, "test", "--project", project], {encoding: "utf8",
      env: {...process.env, PRISMATIX_NO_DELEGATE: "1", PRISMATIX_USER_STATE_DIR: join(root, "state")}});
    assert.notEqual(result.status, 0);
    assert.match(result.stdout + result.stderr, /was not built by prismatix on this computer/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});
