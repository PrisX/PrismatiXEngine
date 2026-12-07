// The import tests' temporary folders go even while Windows still holds a
// handle in them for a moment (ENOTEMPTY), and a folder that cannot go
// still fails the test (temporary.ts).
import assert from "node:assert/strict";
import {mkdtemp, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {removeTemporary} from "./temporary.js";

const failure = (code: string) => Object.assign(new Error(`${code}: directory not empty, rmdir 'x'`), {code});

test("a folder Windows briefly reports as not empty is removed on a later try", async () => {
  const codes: string[] = [];
  let calls = 0;
  await removeTemporary("x", {delayMs: 1, remove: async () => {
    calls += 1;
    if (calls <= 2) { codes.push(calls === 1 ? "ENOTEMPTY" : "EBUSY"); throw failure(codes.at(-1)!); }
  }});
  assert.equal(calls, 3, "ENOTEMPTY and EBUSY are retried until the removal succeeds");
});

test("a folder that never goes still fails, with its last error", async () => {
  let calls = 0;
  await assert.rejects(removeTemporary("x", {attempts: 4, delayMs: 1, remove: async () => { calls += 1; throw failure("ENOTEMPTY"); }}),
    (error: NodeJS.ErrnoException) => error.code === "ENOTEMPTY");
  assert.equal(calls, 4, "it gives up after the attempts it was given");
});

test("any other error is a real failure and is not retried", async () => {
  let calls = 0;
  await assert.rejects(removeTemporary("x", {delayMs: 1, remove: async () => { calls += 1; throw failure("EINVAL"); }}),
    (error: NodeJS.ErrnoException) => error.code === "EINVAL");
  assert.equal(calls, 1);
  await assert.rejects(removeTemporary("x", {delayMs: 1, remove: async () => { throw new Error("no code"); }}), /no code/u);
});

test("removeTemporary removes a real folder and everything in it", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-temporary-"));
  await writeFile(join(root, "file.txt"), "x");
  await removeTemporary(root);
  await assert.rejects(stat(root), (error: NodeJS.ErrnoException) => error.code === "ENOENT");
  await removeTemporary(root);  // already gone: nothing to do
});
