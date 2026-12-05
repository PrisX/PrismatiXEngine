// Checks a packed game's notices against the libraries it really ships, the
// way the Packager's audit does (PrismatiXEngine/Engine/SDK/PackagerNoticeAudit.cpp)
// but from outside it, on every platform CI packs for:
//   node scripts/check-package-notices.mjs <packed game folder>
// The shipped libraries are the .dll/.so/.dylib files in the package (native
// extensions' Plugins/ aside); the game must carry Notices/notice-map.json,
// map each of them (FFmpeg's and FriBidi's to their own ports), the licence of
// every port, and for each LGPL library LGPL-SOURCE.txt naming it and its
// source in Notices/lgpl-source/<port>/.
import assert from "node:assert/strict";
import {readdir, readFile, stat} from "node:fs/promises";
import {basename, join, relative, resolve} from "node:path";
import {pathToFileURL} from "node:url";

const lgplLibraries = [[/^(?:lib)?(?:avcodec|avformat|avutil|avfilter|avdevice|swresample|swscale|postproc)\b/iu, "ffmpeg"],
  [/^(?:lib)?fribidi\b/iu, "fribidi"]];

async function files(directory) {
  const result = [];
  for (const entry of await readdir(directory, {withFileTypes: true})) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) result.push(...await files(path));
    else if (entry.isFile()) result.push(path);
  }
  return result;
}

const isLibrary = (name) => /\.(?:dll|dylib)$/iu.test(name) || /\.so(?:\.\d+)*$/u.test(name);
const exists = (path) => stat(path).then(() => true, () => false);

/** Throws (an AssertionError naming what is wrong) unless the notices match. */
export async function checkPackageNotices(packageRoot) {
  const all = await files(resolve(packageRoot));
  const maps = all.filter((path) => basename(path) === "notice-map.json" && basename(join(path, "..")) === "Notices");
  assert.equal(maps.length, 1, `${packageRoot} has no Notices/notice-map.json: the runtime it was packed with wrote no notice map`);
  const notices = join(maps[0], "..");
  const map = JSON.parse(await readFile(maps[0], "utf8"));
  const mapped = new Map(Object.entries(map.libraries ?? {}).map(([name, ports]) => [name.toLowerCase(), ports]));
  const lgpl = new Set(map.lgpl ?? []);
  const offer = await readFile(join(notices, "LGPL-SOURCE.txt"), "utf8").catch(() => "");
  const shipped = all.filter((path) => isLibrary(basename(path)) && !relative(packageRoot, path).split(/[\\/]/u).includes("Plugins"));
  const ports = new Set(map.player ?? []);
  for (const library of shipped) {
    const name = basename(library);
    const carried = mapped.get(name.toLowerCase());
    assert.ok(Array.isArray(carried) && carried.length > 0, `${name} ships but Notices/notice-map.json does not list it`);
    for (const port of carried) ports.add(port);
    for (const [pattern, port] of lgplLibraries) {
      if (!pattern.test(name)) continue;
      assert.ok(carried.includes(port), `${name} is mapped to ${carried.join(", ")}, not ${port}`);
      assert.ok(lgpl.has(port), `${name} is LGPL (${port}) but notice-map.json does not list it as LGPL`);
    }
  }
  for (const port of ports) {
    assert.ok(await exists(join(notices, "licenses", port)), `Notices/licenses/${port} is missing`);
    if (!lgpl.has(port)) continue;
    assert.ok(offer.includes(`- ${port} `), `LGPL-SOURCE.txt does not name ${port}`);
    assert.ok((await readdir(join(notices, "lgpl-source", port)).catch(() => [])).length > 0,
      `the source of the LGPL library ${port} (Notices/lgpl-source/${port}) is missing`);
  }
  return {libraries: shipped.length, ports: ports.size};
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? "").href) {
  if (!process.argv[2]) throw new Error("Usage: node scripts/check-package-notices.mjs <packed game folder>");
  const result = await checkPackageNotices(resolve(process.argv[2]));
  process.stdout.write(`Notices match the ${result.libraries} shipped libraries (${result.ports} licences)\n`);
}
