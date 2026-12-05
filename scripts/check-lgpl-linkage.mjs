#!/usr/bin/env node
// FFmpeg and FriBidi are LGPL: a shipped Player must load them as shared
// libraries a player can replace, never link them in statically.
//
//   node scripts/check-lgpl-linkage.mjs <runtime-prefix>
//
// Linux: `readelf -d` of bin/PrismatiXPlayer must list libavcodec, libavformat,
// libavutil and libfribidi as NEEDED, and the runtime must carry them.
// macOS: `otool -L` must list them as .dylib. Windows: the Player's imports
// (`dumpbin /dependents`, when available) must name avcodec-*.dll and
// fribidi-*.dll. Exits 1 when one is linked statically or missing.
import {execFileSync} from "node:child_process";
import {existsSync, readdirSync} from "node:fs";
import {join, resolve} from "node:path";

const prefix = resolve(process.argv[2] ?? "");
if (!process.argv[2]) throw new Error("Usage: node scripts/check-lgpl-linkage.mjs <runtime-prefix>");
const exe = process.platform === "win32" ? ".exe" : "";
const libraries = ["avcodec", "avformat", "avutil", "fribidi"];
const problems = [];
for (const tool of ["PrismatiXPlayer", "PrismatiXPackager"]) {
  const binary = join(prefix, "bin", `${tool}${exe}`);
  if (!existsSync(binary)) { problems.push(`${binary} is missing`); continue; }
  let dependencies;
  if (process.platform === "linux")
    dependencies = [...execFileSync("readelf", ["-d", binary], {encoding: "utf8"})
      .matchAll(/\(NEEDED\)\s+Shared library: \[([^\]]+)\]/gu)].map((match) => match[1]);
  else if (process.platform === "darwin")
    dependencies = execFileSync("otool", ["-L", binary], {encoding: "utf8"}).split("\n").slice(1)
      .map((line) => line.trim().split(" ")[0]).filter(Boolean);
  else
    dependencies = execFileSync("dumpbin", ["/dependents", binary], {encoding: "utf8"}).split(/\r?\n/u)
      .map((line) => line.trim()).filter((line) => /\.dll$/iu.test(line));
  // The Packager links FriBidi only through the text stack; FFmpeg only the Player needs.
  const required = tool === "PrismatiXPlayer" ? libraries : [];
  for (const library of required) {
    const pattern = process.platform === "linux" ? new RegExp(`^lib${library}\\.so`, "u")
      : process.platform === "darwin" ? new RegExp(`lib${library}[^/]*\\.dylib$`, "u")
      : new RegExp(`^(lib)?${library}(-\\d+)?\\.dll$`, "iu");
    if (!dependencies.some((dependency) => pattern.test(dependency.split("/").pop() ?? dependency)))
      problems.push(`${tool} does not load ${library} as a shared library (statically linked?): ${dependencies.join(", ")}`);
  }
}
if (process.platform !== "win32") {
  // The runtime install puts its shared libraries beside the tools; a packed game moves them to lib/.
  const present = ["bin", "lib"].flatMap((folder) => existsSync(join(prefix, folder)) ? readdirSync(join(prefix, folder)) : []);
  for (const library of libraries)
    if (!present.some((name) => name.startsWith(`lib${library}.`)))
      problems.push(`the runtime has no lib${library} shared library (bin/ or lib/) for the Player to load`);
}
if (problems.length > 0) {
  for (const problem of problems) console.error(`error: ${problem}`);
  process.exit(1);
}
console.log(`LGPL libraries (${libraries.join(", ")}) are shared and replaceable in ${prefix}`);
