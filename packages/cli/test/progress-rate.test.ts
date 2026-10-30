import assert from "node:assert/strict";
import test from "node:test";
import {buildProgress, progressDue} from "../src/cli/diagnostics.js";
import {processInvocation, runInvocation} from "../src/cli/io.js";

// Runs `body` with --json, collecting the NDJSON records written to stderr.
async function machineRecords(body: () => void | Promise<void>): Promise<Array<Record<string, unknown>>> {
  const records: Array<Record<string, unknown>> = [];
  await runInvocation({...processInvocation(true), write: (stream, text) => {
    if (stream === "stderr")
      for (const line of String(text).split("\n").filter(Boolean)) records.push(JSON.parse(line) as Record<string, unknown>);
    return true;
  }}, async () => { await body(); });
  return records;
}

test("--json progress names every input at no more than ten records a second per phase", async () => {
  const records = await machineRecords(() => {
    buildProgress("copy-rate", 0, 1000);
    for (let current = 1; current <= 1000; current++)
      buildProgress("copy-rate", current, 1000, current * 10, current === 1000, undefined, `Assets/${current}.png`);
  });
  // A tight loop finishes well inside 100 ms: the first and last only.
  assert.deepEqual(records.map(record => record.current), [0, 1000]);
  assert.equal(records.at(-1)!.input, "Assets/1000.png");
  assert.equal(records.at(-1)!.done, true);
  for (const record of records) assert.equal(record.phase, "copy-rate");
});

test("a phase's records are due every 100 ms, with its first and last always", async () => {
  await machineRecords(() => {
    const start = 1_000_000;
    assert.equal(progressDue("rate-clock", 0, 50, false, start), true, "first record");
    assert.equal(progressDue("rate-clock", 1, 50, false, start + 10), false);
    assert.equal(progressDue("rate-clock", 2, 50, false, start + 99), false);
    assert.equal(progressDue("rate-clock", 3, 50, false, start + 100), true, "100 ms later");
    assert.equal(progressDue("other-phase", 1, 50, false, start + 101), true, "phases are limited apart");
    assert.equal(progressDue("rate-clock", 4, 50, false, start + 150), false);
    assert.equal(progressDue("rate-clock", 50, 50, true, start + 151), true, "last record");
    assert.equal(progressDue("rate-clock", 0, 10, false, start + 152), true, "a phase that starts again");
    // Over a simulated 2 s of one input a millisecond: about ten a second.
    let due = 0;
    for (let index = 1; index < 2000; index++)
      if (progressDue("rate-steady", index, 5000, false, start + index)) due++;
    assert.ok(due >= 19 && due <= 21, `${due} records in 2 s`);
  });
});

test("a terminal still gets a line every 512 inputs or 2 s", async () => {
  const lines: string[] = [];
  await runInvocation({...processInvocation(false), write: (stream, text) => {
    if (stream === "stderr") lines.push(String(text));
    return true;
  }}, async () => {
    const start = 2_000_000;
    assert.equal(progressDue("human-rate", 0, 5000, false, start), true);
    assert.equal(progressDue("human-rate", 200, 5000, false, start + 500), false);
    assert.equal(progressDue("human-rate", 512, 5000, false, start + 600), true);
    assert.equal(progressDue("human-rate", 600, 5000, false, start + 2700), true);
  });
  assert.deepEqual(lines, []);
});
