#!/usr/bin/env node
// Release assembly, run by .github/workflows/release.yml and locally.
//
//   node scripts/assemble-release.mjs strip-runtime --runtime <installed PrismatiXRuntime prefix> --symbols <dir>
//     Strips debug information and symbol tables from the bundle's Linux
//     (ELF) and macOS (Mach-O) binaries in place and writes what it removed to
//     prismatix-native-runtime-<version>-<platform>-<arch>-debug-symbols.tar.gz:
//     a .debug file per ELF binary (linked back with .gnu_debuglink) or the
//     unstripped Mach-O binary (same LC_UUID, for lldb and atos). First it
//     replaces each library's symbolic links with the library under the name
//     it is loaded by. A Windows Release build carries no debug information
//     or links, so it has nothing to do.
//
//   node scripts/assemble-release.mjs archive-runtime --runtime <installed PrismatiXRuntime prefix> --out <dir>
//     Checks one platform's runtime bundle and writes
//     prismatix-native-runtime-<version>-<platform>-<arch>.tar.gz (tar keeps
//     executable bits, which workflow artifacts would drop).
//
//   node scripts/assemble-release.mjs archive-qa-player --build <CMake build dir> --out <dir> [--platform <id>]
//     Installs the PrismatiXQA component of a Release build (PrismatiXPlayerQA:
//     the Player with the test interface `prismatix test` drives, never part
//     of a game) and writes prismatix-qa-player-<version>-<platform>-<arch>.tar.gz
//     holding bin/PrismatiXPlayerQA, stripped on Linux and macOS like the
//     runtime. Unpacked into a runtime folder of the same version and platform
//     it sits beside PrismatiXPlayer and loads the same libraries, which is
//     where `prismatix test` looks for it; extension and game authors play
//     their journeys with it without building the engine.
//
//   node scripts/assemble-release.mjs assemble --runtimes <dir of runtime archives> --out <dir>
//       [--web-player <Web Player package>] [--wasm-preview <dir>] [--commit <sha>] [--allow-partial]
//     Unpacks every platform's runtime archive and packs the npm packages in
//     publish order: @prisx/prismatix-native-<platform>-<arch> for each runtime,
//     @prisx/prismatix-web-player, then @prisx/prismatix-authoring-sdk, @prisx/prismatix-runtime
//     and @prisx/prismatix-cli (whose optionalDependencies name every native
//     package). Checks what each tarball contains, reports each tarball's
//     size, and writes SHA256SUMS over the npm tarballs, the runtime archives,
//     their debug-symbol archives and the QA Player archives (from
//     archive-qa-player, in the same folder as the runtime archives) and the
//     WASM Preview. --wasm-preview is the folder of a built WASM Preview
//     (prismatix-preview.mjs, .wasm, .wasm.map when present, and
//     preview-contract.json, as `build:wasm-preview -- --package` lays them
//     out); its contract must name this version and the commit (--commit,
//     else GITHUB_SHA, else HEAD), and it is packed flat as
//     preview/prismatix-wasm-preview-<version>.tgz, what the Studio installs
//     as its Preview. Without --allow-partial all release platforms, their QA
//     Players, the Web Player and the WASM Preview are required. The official
//     extension packs are not part of an engine release:
//     PrisX/prismatix-extensions builds them against it.
//
//   node scripts/assemble-release.mjs check-wasm-preview --archive <tgz> [--version <v>] [--commit <sha>]
//     Unpacks a WASM Preview archive and checks its files and that its
//     contract names the version (default: the packages' version) and commit.

import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {createReadStream} from "node:fs";
import {copyFile, lstat, mkdir, mkdtemp, open, readFile, readdir, realpath, rename, rm, stat, unlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, relative, resolve} from "node:path";
import {checkPackedContents, checkRuntimeBundle, checkWebPlayer, packPublicPackages, releasePlatforms, releaseVersion,
  runProcess} from "./release-packages.mjs";

const tar = process.platform === "win32" ? join(process.env.SystemRoot ?? "C:\\Windows", "System32", "tar.exe") : "tar";
const runtimeArchive = (version, platformId) => `prismatix-native-runtime-${version}-${platformId}.tar.gz`;
const symbolsArchive = (version, platformId) => `prismatix-native-runtime-${version}-${platformId}-debug-symbols.tar.gz`;
const qaPlayerArchive = (version, platformId) => `prismatix-qa-player-${version}-${platformId}.tar.gz`;
const wasmPreviewArchive = (version) => `prismatix-wasm-preview-${version}.tgz`;
const wasmPreviewFiles = ["prismatix-preview.mjs", "prismatix-preview.wasm", "preview-contract.json"];
const megabytes = (bytes) => `${(bytes / 1e6).toFixed(1)} MB`;

function option(args, name) {
  const index = args.indexOf(`--${name}`);
  if (index >= 0) return args[index + 1];
  return args.find((value) => value.startsWith(`--${name}=`))?.slice(name.length + 3);
}

async function sha256(path) {
  const hash = createHash("sha256");
  for await (const chunk of createReadStream(path)) hash.update(chunk);
  return hash.digest("hex");
}

async function exists(path) {
  return stat(path).then(() => true, () => false);
}

/**
 * "elf", "macho-executable", "macho-library" or undefined, from the file's
 * header; a universal (fat) Mach-O file is what its first architecture is.
 */
async function binaryKind(path) {
  const handle = await open(path, "r");
  const read = async (position, length) => {
    const bytes = Buffer.alloc(length);
    const {bytesRead} = await handle.read(bytes, 0, length, position);
    return bytesRead === length ? bytes : undefined;
  };
  try {
    const header = await read(0, 16);
    if (header === undefined) return undefined;
    if (header.readUInt32BE(0) === 0x7f454c46) return "elf";
    let machHeader = header;
    const fat = header.readUInt32BE(0);
    if (fat === 0xcafebabe || fat === 0xcafebabf) {
      // fat_header, then fat_arch (offset at byte 8) or fat_arch_64 (a 64-bit offset at byte 8).
      if (header.readUInt32BE(4) === 0) return undefined;
      const arch = await read(8, 16);
      if (arch === undefined) return undefined;
      machHeader = await read(fat === 0xcafebabe ? arch.readUInt32BE(8) : Number(arch.readBigUInt64BE(8)), 16);
      if (machHeader === undefined) return undefined;
    }
    const magic = machHeader.readUInt32LE(0);
    if (magic === 0xfeedfacf || magic === 0xfeedface) return machHeader.readUInt32LE(12) === 2 ? "macho-executable" : "macho-library";
    return undefined;
  } finally {
    await handle.close();
  }
}

async function regularFiles(directory) {
  const found = [];
  for (const entry of await readdir(directory, {withFileTypes: true})) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) found.push(...await regularFiles(path));
    else if (entry.isFile()) found.push(path);
  }
  return found;
}

async function symbolicLinks(directory) {
  const found = [];
  for (const entry of await readdir(directory, {withFileTypes: true})) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) found.push(...await symbolicLinks(path));
    else if (entry.isSymbolicLink()) found.push(path);
  }
  return found;
}

/** The file name a shared library is loaded by: its ELF SONAME or its Mach-O install name. */
async function loadName(path, kind) {
  if (kind === "elf") {
    const {stdout} = await runProcess("readelf", ["-d", "-W", path]);
    return /\(SONAME\)\s+Library soname: \[([^\]]+)\]/u.exec(stdout)?.[1];
  }
  const {stdout} = await runProcess("otool", ["-D", path]);
  const installName = stdout.trim().split("\n").filter((line) => !line.endsWith(":")).at(-1)?.trim();
  return installName === undefined || installName === "" ? undefined : basename(installName);
}

/**
 * Leaves every shared library under the one name the binaries load it by, as
 * a regular file: CMake installs a library's symbolic link chain
 * (libavcodec.so.62 -> libavcodec.so.62.28.101), and npm pack leaves symbolic
 * links out of a package, so the native package would lack the loaded name.
 */
async function flattenLibraryLinks(runtime) {
  const byTarget = new Map();
  const root = await realpath(runtime);
  for (const found of await symbolicLinks(root)) {
    // By real paths, so the link and its library compare by folder.
    const link = join(await realpath(dirname(found)), basename(found));
    const target = await realpath(link);
    assert.ok(!relative(root, target).startsWith(".."), `${link} points outside the runtime, to ${target}`);
    byTarget.set(target, [...byTarget.get(target) ?? [], link]);
  }
  for (const [target, links] of byTarget) {
    const kind = await binaryKind(target);
    assert.ok(kind === "elf" || kind === "macho-library", `${links.join(", ")} link to ${target}, which is not a shared library`);
    const name = await loadName(target, kind);
    assert.ok(name !== undefined, `${target} names no SONAME or install name`);
    const loaded = [target, ...links].find((path) => basename(path) === name);
    assert.ok(loaded !== undefined && dirname(loaded) === dirname(target),
      `${target} is loaded as ${name}, which is not beside it in the runtime`);
    for (const link of links) await unlink(link);
    if (loaded !== target) await rename(target, loaded);
    process.stdout.write(`${relative(root, loaded)}: the library itself (was ${[target, ...links]
      .filter((path) => path !== loaded).map((path) => basename(path)).join(", ")})\n`);
  }
}

async function stripRuntime(args) {
  const runtime = resolve(option(args, "runtime") ?? assert.fail("--runtime <prefix> is required"));
  const symbolsOut = resolve(option(args, "symbols") ?? assert.fail("--symbols <dir> is required"));
  const platformId = option(args, "platform") ?? `${process.platform}-${process.arch}`;
  const version = await releaseVersion();
  await checkRuntimeBundle(runtime, platformId, version);
  if (platformId.startsWith("win32-")) {
    process.stdout.write(`${platformId}: a Release build installs no debug information; nothing to strip\n`);
    return;
  }
  await flattenLibraryLinks(runtime);
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-symbols-"));
  try {
    const symbolsRoot = join(scratch, basename(symbolsArchive(version, platformId), ".tar.gz"));
    let before = 0;
    let after = 0;
    for (const path of await regularFiles(runtime)) {
      if ((await lstat(path)).isSymbolicLink()) continue;
      const kind = await binaryKind(path);
      if (kind === undefined) continue;
      const name = relative(runtime, path);
      const size = (await stat(path)).size;
      await mkdir(dirname(join(symbolsRoot, name)), {recursive: true});
      if (kind === "elf") {
        // The .debug file keeps the debug sections and the full symbol table;
        // gdb finds it by the .gnu_debuglink name next to the binary or under
        // /usr/lib/debug.
        const debug = join(symbolsRoot, `${name}.debug`);
        await runProcess("objcopy", ["--only-keep-debug", path, debug]);
        await runProcess("objcopy", ["--strip-debug", "--strip-unneeded", `--add-gnu-debuglink=${debug}`, path]);
      } else {
        // The unstripped binary carries the same LC_UUID; lldb and atos
        // symbolicate a crash report with it.
        await copyFile(path, join(symbolsRoot, name));
        // A library keeps the symbols it exports and imports (-x removes only
        // local ones); strip refuses to remove those from it.
        await runProcess("strip", kind === "macho-executable" ? [path] : ["-x", path]);
        // Stripping invalidates the linker's ad-hoc signature, which arm64 macOS requires.
        await runProcess("codesign", ["--force", "--sign", "-", path]);
      }
      const stripped = (await stat(path)).size;
      before += size;
      after += stripped;
      process.stdout.write(`${name}: ${megabytes(size)} -> ${megabytes(stripped)}\n`);
    }
    await mkdir(symbolsOut, {recursive: true});
    const archive = join(symbolsOut, symbolsArchive(version, platformId));
    await runProcess(tar, ["-czf", archive, "-C", scratch, basename(symbolsRoot)]);
    process.stdout.write(`${platformId} binaries: ${megabytes(before)} -> ${megabytes(after)}; ` +
      `symbols in ${archive} (${megabytes((await stat(archive)).size)})\n`);
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}

async function archiveRuntime(args) {
  const runtime = resolve(option(args, "runtime") ?? assert.fail("--runtime <prefix> is required"));
  const out = resolve(option(args, "out") ?? assert.fail("--out <dir> is required"));
  const platformId = option(args, "platform") ?? `${process.platform}-${process.arch}`;
  const version = await releaseVersion();
  const manifest = await checkRuntimeBundle(runtime, platformId, version);
  const links = await symbolicLinks(runtime);
  assert.deepEqual(links, [], "the runtime holds symbolic links, which npm pack leaves out of the native package " +
    "(strip-runtime replaces a library's links with the library)");
  await mkdir(out, {recursive: true});
  const archive = join(out, runtimeArchive(version, platformId));
  await runProcess(tar, ["-czf", archive, "-C", runtime, "."]);
  process.stdout.write(`${archive} (${manifest.target})\n`);
}

async function archiveQaPlayer(args) {
  const build = resolve(option(args, "build") ?? assert.fail("--build <CMake build dir> is required"));
  const out = resolve(option(args, "out") ?? assert.fail("--out <dir> is required"));
  const platformId = option(args, "platform") ?? `${process.platform}-${process.arch}`;
  const version = await releaseVersion();
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-qa-player-"));
  try {
    await runProcess("cmake", ["--install", build, "--prefix", scratch, "--component", "PrismatiXQA"]);
    const player = join(scratch, "bin", platformId.startsWith("win32-") ? "PrismatiXPlayerQA.exe" : "PrismatiXPlayerQA");
    assert.ok(await exists(player), `the PrismatiXQA component of ${build} holds no ${basename(player)}`);
    for (const path of await regularFiles(scratch)) {
      const kind = await binaryKind(path);
      if (kind === "elf") await runProcess("objcopy", ["--strip-debug", "--strip-unneeded", path]);
      else if (kind !== undefined) {
        await runProcess("strip", kind === "macho-executable" ? [path] : ["-x", path]);
        // Stripping invalidates the linker's ad-hoc signature, which arm64 macOS requires.
        await runProcess("codesign", ["--force", "--sign", "-", path]);
      }
    }
    await mkdir(out, {recursive: true});
    const archive = join(out, qaPlayerArchive(version, platformId));
    await runProcess(tar, ["-czf", archive, "-C", scratch, "."]);
    process.stdout.write(`${archive} (${megabytes((await stat(archive)).size)})\n`);
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}

async function releaseCommit(args) {
  const commit = option(args, "commit") ?? process.env.GITHUB_SHA ??
    (await runProcess("git", ["rev-parse", "HEAD"])).stdout.trim();
  assert.match(commit, /^[0-9a-f]{40}$/u, `not a commit: ${commit}`);
  return commit;
}

/** The WASM Preview in a folder is complete and was built from this version and commit. */
async function checkWasmPreview(directory, version, commit) {
  for (const name of wasmPreviewFiles) {
    const info = await stat(join(directory, name)).catch(() => undefined);
    assert.ok(info?.isFile() === true && info.size > 0, `the WASM Preview has no ${name} in ${directory}`);
  }
  const contract = JSON.parse(await readFile(join(directory, "preview-contract.json"), "utf8"));
  assert.equal(contract.format, "PrismatiXPreviewContract", "preview-contract.json is not a Preview contract");
  assert.equal(contract.engineVersion, version, `the WASM Preview was built for ${contract.engineVersion}, not ${version}`);
  assert.equal(contract.engineCommit, commit, `the WASM Preview was built at ${contract.engineCommit}, not ${commit}`);
  for (const name of contract.artifacts ?? [])
    assert.ok(wasmPreviewFiles.includes(name), `preview-contract.json names ${name}, which the archive does not carry`);
  const module = await readFile(join(directory, "prismatix-preview.mjs"), "utf8");
  assert.ok(module.includes(contract.moduleFactory), `prismatix-preview.mjs has no ${contract.moduleFactory}`);
}

async function packWasmPreview(directory, out, version) {
  await mkdir(out, {recursive: true});
  const names = [...wasmPreviewFiles];
  if (await exists(join(directory, "prismatix-preview.wasm.map"))) names.push("prismatix-preview.wasm.map");
  const archive = join(out, wasmPreviewArchive(version));
  await runProcess(tar, ["-czf", archive, "-C", directory, ...names]);
  return archive;
}

async function checkWasmPreviewArchive(args) {
  const archive = resolve(option(args, "archive") ?? assert.fail("--archive <tgz> is required"));
  const version = option(args, "version") ?? await releaseVersion();
  const commit = await releaseCommit(args);
  assert.equal(basename(archive), wasmPreviewArchive(version), `the WASM Preview archive of ${version} is named ${wasmPreviewArchive(version)}`);
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-wasm-preview-"));
  try {
    await runProcess(tar, ["-xzf", archive, "-C", scratch]);
    await checkWasmPreview(scratch, version, commit);
    const contract = JSON.parse(await readFile(join(scratch, "preview-contract.json"), "utf8"));
    process.stdout.write(`${basename(archive)}: engine ${contract.engineVersion} at ${contract.engineCommit}, ` +
      `protocol ${contract.protocolVersion}, ${(await readdir(scratch)).sort().join(", ")}\n`);
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}

async function assemble(args) {
  const runtimes = resolve(option(args, "runtimes") ?? assert.fail("--runtimes <dir> is required"));
  const out = resolve(option(args, "out") ?? assert.fail("--out <dir> is required"));
  const allowPartial = args.includes("--allow-partial");
  const webPlayer = option(args, "web-player") === undefined ? undefined : resolve(option(args, "web-player"));
  const version = await releaseVersion();
  assert.ok(webPlayer !== undefined || allowPartial, "--web-player <dir> is required (a release publishes @prisx/prismatix-web-player)");
  if (webPlayer !== undefined) await checkWebPlayer(webPlayer, version);
  const wasmPreview = option(args, "wasm-preview") === undefined ? undefined : resolve(option(args, "wasm-preview"));
  assert.ok(wasmPreview !== undefined || allowPartial,
    "--wasm-preview <dir> is required (a release carries the WASM Preview the Studio installs)");
  if (wasmPreview !== undefined) await checkWasmPreview(wasmPreview, version, await releaseCommit(args));
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-release-"));
  try {
    const available = new Set(await readdir(runtimes));
    const included = {};
    for (const {id} of releasePlatforms) {
      const archive = runtimeArchive(version, id);
      if (!available.has(archive)) {
        assert.ok(allowPartial, `missing ${archive} in ${runtimes}`);
        process.stderr.write(`warning: no ${id} runtime; this release would have no @prisx/prismatix-native-${id}\n`);
        continue;
      }
      const unpacked = join(scratch, "runtime", id);
      await mkdir(unpacked, {recursive: true});
      await runProcess(tar, ["-xzf", join(runtimes, archive), "-C", unpacked]);
      await checkRuntimeBundle(unpacked, id, version);
      included[id] = unpacked;
    }
    assert.ok(Object.keys(included).length > 0, "no runtime archives to assemble");
    await rm(out, {recursive: true, force: true});
    const npmDirectory = join(out, "npm");
    const packed = await packPublicPackages(npmDirectory, included, process.env, {webPlayer});
    for (const {name, files, manifest} of packed) checkPackedContents(name, files, manifest);
    for (const {name, size, unpackedSize, files} of packed)
      process.stdout.write(`${name}: ${size} bytes packed (${megabytes(size)}), ${unpackedSize} bytes unpacked ` +
        `(${megabytes(unpackedSize)}), ${files.length} files\n`);
    const runtimeDirectory = join(out, "runtime");
    await mkdir(runtimeDirectory, {recursive: true});
    const archives = [];
    for (const id of Object.keys(included))
      for (const filename of [runtimeArchive(version, id), symbolsArchive(version, id), qaPlayerArchive(version, id)]) {
        if (!(await exists(join(runtimes, filename)))) {
          assert.ok(filename !== qaPlayerArchive(version, id) || allowPartial, `missing ${filename} in ${runtimes}`);
          continue;
        }
        await copyFile(join(runtimes, filename), join(runtimeDirectory, filename));
        archives.push(join(runtimeDirectory, filename));
      }
    const preview = wasmPreview === undefined ? undefined : await packWasmPreview(wasmPreview, join(out, "preview"), version);
    if (preview !== undefined) process.stdout.write(`${basename(preview)}: ${(await stat(preview)).size} bytes\n`);
    const assets = [...packed.map(({tarball}) => tarball), ...archives, ...(preview === undefined ? [] : [preview])];
    const sums = [];
    for (const asset of assets) sums.push(`${await sha256(asset)}  ${basename(asset)}`);
    await writeFile(join(out, "SHA256SUMS"), `${sums.join("\n")}\n`);
    await writeFile(join(out, "release.json"), `${JSON.stringify({
      version, platforms: Object.keys(included), webPlayer: webPlayer !== undefined,
      // Publish order: each package only depends on the ones before it.
      npm: packed.map(({name, tarball, size, unpackedSize}) => ({name, tarball: `npm/${basename(tarball)}`, size, unpackedSize})),
      runtime: archives.map((path) => `runtime/${basename(path)}`),
      ...(preview === undefined ? {} : {wasmPreview: `preview/${basename(preview)}`}),
    }, null, 2)}\n`);
    process.stdout.write(`${sums.join("\n")}\n`);
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}

const [command, ...rest] = process.argv.slice(2);
if (command === "strip-runtime") await stripRuntime(rest);
else if (command === "archive-runtime") await archiveRuntime(rest);
else if (command === "archive-qa-player") await archiveQaPlayer(rest);
else if (command === "assemble") await assemble(rest);
else if (command === "check-wasm-preview") await checkWasmPreviewArchive(rest);
else {
  process.stderr.write("usage: assemble-release.mjs strip-runtime --runtime <prefix> --symbols <dir> | " +
    "archive-runtime --runtime <prefix> --out <dir> | archive-qa-player --build <dir> --out <dir> | " +
    "assemble --runtimes <dir> --out <dir> [--web-player <dir>] [--wasm-preview <dir>] [--commit <sha>] [--allow-partial] | " +
    "check-wasm-preview --archive <tgz> [--version <v>] [--commit <sha>]\n");
  process.exit(2);
}
