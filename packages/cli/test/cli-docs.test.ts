// docs/cli.md is generated from the command specification.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {fileURLToPath} from "node:url";
import test from "node:test";

import {cliReference} from "../src/cli/docs.js";

const docsPath = fileURLToPath(new URL("../../../../docs/cli.md", import.meta.url));

test("docs/cli.md is generated from the specification", async () => {
  const actual = (await readFile(docsPath, "utf8")).replaceAll("\r\n", "\n");
  assert.equal(actual, cliReference(), "docs/cli.md is stale; run pnpm --filter @prisx/prismatix-cli run docs");
});
