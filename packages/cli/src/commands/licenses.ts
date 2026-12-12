// `prismatix licenses`: what the project ships with licence obligations, and
// whether the game's Licenses screen covers each (licence-inventory.ts).

import {readFile} from "node:fs/promises";
import {join} from "node:path";

import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {licenceInventory, type LicenceItem} from "../licence-inventory.js";

const marks: Readonly<Record<LicenceItem["coverage"], string>> = {
  shown: "on screen", missing: "MISSING", author: "check", free: "free",
};

function describe(item: LicenceItem): string {
  switch (item.kind) {
    case "engine": return "PrismatiX and its libraries (Notices/)";
    case "starterArt": return `Starter art, CC0 (${item.paths.length} picture${item.paths.length === 1 ? "" : "s"})`;
    case "logo": return `${item.path}${item.notice === null ? "" : ` (notice ${item.notice})`}`;
    case "font": return `${item.path}${item.licence === null ? "" : ` <- ${item.licence}`}`;
    case "movie": case "sound":
      return `${item.path}: ${item.codecs.length === 0 ? "codecs not recognised" : item.codecs.map((codec) =>
        codec.patents ? `${codec.name} (patents: the author's responsibility)` : codec.name).join(", ")}`;
    case "extension":
      return `${item.id} (${item.native ? "native" : "script"})${item.licenceFiles.length === 0 ? "" : ` <- ${item.licenceFiles.join(", ")}`}`;
    case "licence": return item.name === undefined ? item.path : `${item.path} (${item.name})`;
  }
}

export async function licensesCommand(options: Options): Promise<number> {
  const target = options.values.get("project") ?? options.positional[0];
  try {
    const location = await resolveProjectPath(target);
    const manifest = JSON.parse((await readFile(join(location.root, "prismatix.json"), "utf8")).replace(/^﻿/u, "")) as
      Parameters<typeof licenceInventory>[1];
    const inventory = await licenceInventory(location.root, manifest);
    if (machineOutput()) {
      writeStdout(`${JSON.stringify(inventory)}\n`);
      return 0;
    }
    const lines = inventory.items.map((item) => `${marks[item.coverage].padEnd(9)}  ${item.kind.padEnd(10)}  ${describe(item)}`);
    for (const item of inventory.items)
      if ("diagnostic" in item && item.diagnostic !== undefined) lines.push(`  ${item.diagnostic.code}: ${item.diagnostic.message}`);
    lines.push(inventory.screen.reachable
      ? `Licenses screen: reachable (${inventory.screen.via === "stock" ? "the stock title and settings" : "a screen of the project's own"})`
      : `Licenses screen: NOT reachable. ${inventory.screen.diagnostic?.message ?? ""}`);
    lines.push(inventory.attention === 0 ? "Nothing is missing from the Licenses screen." :
      `${inventory.attention} thing${inventory.attention === 1 ? "" : "s"} to settle before selling.`);
    if (inventory.authorChecks > 0)
      lines.push(`${inventory.authorChecks} media file${inventory.authorChecks === 1 ? "" : "s"} use codecs that may need ` +
        "patent licences in some countries; that is the game author's responsibility (docs/shipping.md).");
    writeStdout(`${lines.join("\n")}\n`);
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1236", "The licence inventory could not be made", target, String(error))]);
    return 1;
  }
}
