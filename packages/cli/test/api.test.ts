// `@prisx/prismatix-cli/api`: several commands in one process.
import assert from "node:assert/strict";
import {mkdtemp, mkdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import test from "node:test";

import {locateProjectCli, runCommand} from "../src/api.js";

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

test("the API runs several commands in one process without leaking state between them", async () => {
  const first = await tinyProject();
  const second = await tinyProject();
  try {
    const records: unknown[] = [];
    const validated = await runCommand(["validate", "--json"], {cwd: first, onRecord: (record) => records.push(record)});
    assert.equal(validated.exitCode, 0, validated.stderr);
    const result = validated.records.find((item) => item.stream === "stdout")?.record as {valid?: boolean; project?: string};
    assert.equal(result.valid, true);
    assert.equal(resolve(result.project!), join(first, "prismatix.json"));
    assert.equal(records.length, validated.records.length);

    // A usage error is exit code 2 with a PXCLI0001 record, not an exit.
    const invalid = await runCommand(["build", "--ouptut", "x", "--json"]);
    assert.equal(invalid.exitCode, 2);
    assert.equal(invalid.records[0]?.record.code, "PXCLI0001");

    // Human output for one call does not make the next one human, or the other way round.
    const human = await runCommand(["validate"], {cwd: second});
    assert.equal(human.exitCode, 0, human.stderr);
    const machine = await runCommand(["--version", "--json"]);
    assert.equal(machine.exitCode, 0);
    assert.ok((machine.records[0]?.record as {version?: unknown}).version !== undefined);

    // Two calls at once keep their own working directory and output.
    const [a, b] = await Promise.all([runCommand(["validate", "--json"], {cwd: first}),
      runCommand(["validate", "--json"], {cwd: second})]);
    assert.equal(resolve((JSON.parse(a.stdout) as {project: string}).project), join(first, "prismatix.json"));
    assert.equal(resolve((JSON.parse(b.stdout) as {project: string}).project), join(second, "prismatix.json"));
    assert.equal(process.exitCode ?? 0, 0, "the API never sets the process exit code");
    assert.equal(await locateProjectCli(first), undefined, "a project without a pin has no pinned CLI");

    const aborted = new AbortController();
    aborted.abort();
    assert.equal((await runCommand(["validate"], {cwd: first, signal: aborted.signal})).exitCode, 130);
  } finally {
    await rm(first, {recursive: true, force: true});
    await rm(second, {recursive: true, force: true});
  }
});
