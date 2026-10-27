#!/usr/bin/env node
// Builds the Studio-only WASM Preview (PrismatiXPreviewWasm) and checks it:
//
//   pnpm run build:wasm-preview [-- --package <dir>] [-- --jobs <n>]
//
// Needs an active Emscripten SDK (emsdk_env), CMake and Ninja. Configures
// out/build/wasm-preview once (the wasm-preview preset), builds the target,
// runs the module's protocol, Unicode and memory-surface checks in Node
// (scripts/test-wasm-preview.mjs) and, with --package, copies
// prismatix-preview.{mjs,wasm,wasm.map} and preview-contract.json to <dir>.
// PrismatiX Studio picks the build output up from an engine checkout by
// itself; see docs/studio-preview.md.

import {spawnSync} from "node:child_process";
import {copyFileSync, existsSync, mkdirSync} from "node:fs";
import path from "node:path";

const root = path.resolve(import.meta.dirname, "..");
const build = path.join(root, "out", "build", "wasm-preview");
const output = path.join(build, "PrismatiXEngine");
const option = (name) => {
  const index = process.argv.indexOf(`--${name}`);
  return index >= 0 ? process.argv[index + 1] : undefined;
};
const windows = process.platform === "win32";

function run(command, args) {
  const result = spawnSync(command, args, {cwd: root, stdio: "inherit", shell: windows && /\.(bat|cmd)$/iu.test(command)});
  if (result.status !== 0) {
    console.error(`${command} ${args.join(" ")} failed (${result.status ?? result.signal ?? result.error?.message})`);
    process.exit(1);
  }
}

if (!existsSync(path.join(build, "build.ninja"))) {
  const emcmake = windows ? "emcmake.bat" : "emcmake";
  run(emcmake, ["cmake", "--preset", "wasm-preview"]);
}
run("cmake", ["--build", build, "--target", "PrismatiXPreviewWasm", "--parallel", option("jobs") ?? "6"]);
const module = path.join(output, "prismatix-preview.mjs");
run(process.execPath, [path.join(root, "scripts", "test-wasm-preview.mjs"), module]);

const destination = option("package");
if (destination) {
  mkdirSync(destination, {recursive: true});
  for (const name of ["prismatix-preview.mjs", "prismatix-preview.wasm", "prismatix-preview.wasm.map", "preview-contract.json"]) {
    const source = path.join(output, name);
    if (existsSync(source)) copyFileSync(source, path.join(destination, name));
    else if (name !== "prismatix-preview.wasm.map") {
      console.error(`${source} is missing`);
      process.exit(1);
    }
  }
  console.log(`Packaged the WASM Preview in ${destination}`);
}
console.log(`WASM Preview: ${module}`);
