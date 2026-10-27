// `prismatix doctor`: the JSON a bug report carries.
import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, mkdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import test from "node:test";

const cli = resolve("dist/src/cli.js");

async function write(path: string, value: string): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value, "utf8");
}

/** The smallest project validate accepts: a conventional Story and nothing else. */
async function tinyProject(): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-cli-ux-"));
  await write(join(root, "prismatix.json"), JSON.stringify({name: "UX Sample", id: "ux-sample"}));
  await write(join(root, "Story", "main.pxstory"), "Hello.\n[end]\n");
  return root;
}

test("doctor --json reports every check with a status and a summary", async () => {
  const root = await tinyProject();
  try {
    const result = spawnSync(process.execPath, [cli, "doctor", root, "--json", "--offline"], {encoding: "utf8", timeout: 120_000});
    assert.ok(result.status === 0 || result.status === 1, result.stderr);
    const report = (JSON.parse(result.stdout) as {doctor: {project: string; checks: {id: string; title: string; status: string; summary: string}[];
      summary: Record<string, number>}}).doctor;
    assert.equal(resolve(report.project), resolve(root));
    const ids = report.checks.map((item) => item.id);
    for (const id of ["node", "package-manager", "cli", "runtime.player", "runtime.packager", "runtime.previewHost",
      "runtime.platforms", "disk", "gpu", "project.validate", "registry"]) assert.ok(ids.includes(id), id);
    if (process.platform === "win32") assert.ok(ids.includes("windows.long-paths") && ids.includes("windows.path-length"));
    for (const item of report.checks) {
      assert.ok(["ok", "warn", "fail", "skip"].includes(item.status), item.id);
      assert.ok(item.title.length > 0 && item.summary.length > 0, item.id);
    }
    assert.equal(report.checks.find((item) => item.id === "registry")?.status, "skip");
    assert.equal(report.checks.find((item) => item.id === "project.validate")?.status, "ok");
    assert.equal(Object.values(report.summary).reduce((sum, value) => sum + value, 0), report.checks.length);
    assert.equal(result.status, report.summary.fail! > 0 ? 1 : 0);
  } finally { await rm(root, {recursive: true, force: true}); }
});
