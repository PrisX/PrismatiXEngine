import assert from "node:assert/strict";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";
import {importedLibraries, playerRuntimeLibraries} from "../src/runtime-libraries.js";
import {syntheticElf, syntheticMachO, syntheticPe} from "./synthetic-image.js";

test("imported libraries are read from PE, ELF and Mach-O images", () => {
  assert.deepEqual(importedLibraries(syntheticPe(["KERNEL32.dll", "SDL3.DLL"], ["Delayed.dll"])),
    {names: ["KERNEL32.dll", "SDL3.DLL", "Delayed.dll"], caseInsensitive: true});
  assert.deepEqual(importedLibraries(syntheticElf(["libSDL3.so.0", "libc.so.6"])),
    {names: ["libSDL3.so.0", "libc.so.6"], caseInsensitive: false});
  assert.deepEqual(importedLibraries(syntheticMachO(["libSDL3.0.dylib"])),
    {names: ["libSDL3.0.dylib"], caseInsensitive: false});
  assert.equal(importedLibraries(Buffer.from("not an executable image")), undefined);
  assert.equal(importedLibraries(syntheticPe(["SDL3.dll"]).subarray(0, 0x300)), undefined);
});

test("a Player ships only the libraries it loads, never the tools beside it", async t => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-runtime-libraries-"));
  t.after(() => rm(root, {recursive: true, force: true}));
  const windows = join(root, "windows");
  await mkdir(windows);
  await writeFile(join(windows, "Player.exe"), syntheticPe(["KERNEL32.dll", "SDL3.DLL"], ["avcodec-62.dll"]));
  await writeFile(join(windows, "SDL3.dll"), syntheticPe(["KERNEL32.dll"]));
  await writeFile(join(windows, "avcodec-62.dll"), syntheticPe(["avutil-60.dll"]));
  await writeFile(join(windows, "avutil-60.dll"), syntheticPe([]));
  await writeFile(join(windows, "SDL3_shadercross.dll"), syntheticPe(["SDL3.dll", "dxcompiler.dll"]));
  await writeFile(join(windows, "dxcompiler.dll"), syntheticPe([]));
  await writeFile(join(windows, "PrismatiXTestNativePlugin.dll"), syntheticPe([]));
  await writeFile(join(windows, "clang_rt.asan_dynamic-x86_64.dll"), "not even an image");
  assert.deepEqual(await playerRuntimeLibraries(join(windows, "Player.exe")),
    ["SDL3.dll", "avcodec-62.dll", "avutil-60.dll"]);
  await writeFile(join(windows, "Broken.exe"), syntheticPe(["clang_rt.asan_dynamic-x86_64.dll"]));
  assert.equal(await playerRuntimeLibraries(join(windows, "Broken.exe")), undefined,
    "an unreadable imported library withholds the set instead of guessing");

  const linux = join(root, "linux");
  await mkdir(linux);
  await writeFile(join(linux, "Player"), syntheticElf(["libSDL3.so.0", "libm.so.6"]));
  await writeFile(join(linux, "libSDL3.so.0"), syntheticElf(["libc.so.6"]));
  await writeFile(join(linux, "LIBSDL3.so.0"), syntheticElf([]));
  await writeFile(join(linux, "libdxcompiler.so"), syntheticElf([]));
  const linuxSet = await playerRuntimeLibraries(join(linux, "Player"));
  assert.ok(linuxSet?.includes("libSDL3.so.0") && !linuxSet.includes("libdxcompiler.so"));
});
