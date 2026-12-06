// Writes docs/cli.md from the command specification (run after `pnpm run build`);
// with --check it only fails when the file is stale.
import {readFile, writeFile} from "node:fs/promises";
import {fileURLToPath} from "node:url";

import {cliReference} from "../dist/src/cli/docs.js";

const target = fileURLToPath(new URL("../../../docs/cli.md", import.meta.url));
const expected = cliReference();
if (process.argv.includes("--check")) {
  const actual = (await readFile(target, "utf8").catch(() => "")).replaceAll("\r\n", "\n");
  if (actual !== expected) {
    console.error(`${target} is stale; run pnpm --filter @prisx/prismatix-cli run docs`);
    process.exitCode = 1;
  }
} else {
  await writeFile(target, expected, "utf8");
  console.log(`Wrote ${target}`);
}
