#!/usr/bin/env node
// Launches games packed on another system on their own system (CI,
// cross-pack-launch jobs). Packing for other platforms is checked by reading
// each archive (scripts/check-desktop-layout.mjs --cross); this goes on to run
// them: the host packs Samples/Starter for other platforms with each target's
// QA Player standing in for its Player (a QA runtime: the installed runtime
// with bin/PrismatiXPlayer replaced by the PrismatiXQA component's
// PrismatiXPlayerQA), and the target system unpacks the archive the way a
// player would and drives the game with `prismatix test` until its title
// screen is idle (.github/journeys/title-screen.mjs).
//
//   node scripts/cross-pack-launch.mjs pack --packager <exe> --player <exe>
//       --cross <platform>=<QA runtime .tar.gz or dir> [--cross ...] --out <dir>
//     Writes <out>/StarterGame-<platform>.zip (.tar.gz for Linux) per target.
//
//   node scripts/cross-pack-launch.mjs launch --archive <file> --work <dir>
//     Unpacks the archive (tar for Windows zips and Linux tarballs, ditto on
//     macOS) and runs the title-screen journey against its executable.
//     On Linux run it under xvfb-run with SDL_VIDEO_DRIVER=x11.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {copyFile, mkdir, readdir, readFile, rm, stat, writeFile} from "node:fs/promises";
import {basename, dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";

const repository = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const cli = join(repository, "packages", "cli", "dist", "src", "cli.js");
const journey = join(repository, ".github", "journeys", "title-screen.mjs");
const executableName = "StarterGame";
const argument = (name) => {
  const index = process.argv.indexOf(`--${name}`);
  return index > 0 ? process.argv[index + 1] : undefined;
};

function run(command, args, options = {}) {
  process.stdout.write(`$ ${[command, ...args].map((arg) => /\s/u.test(arg) ? JSON.stringify(arg) : arg).join(" ")}\n`);
  const result = spawnSync(command, args, {encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], ...options});
  process.stdout.write(result.stdout ?? "");
  process.stderr.write(result.stderr ?? "");
  if (result.status !== 0) throw new Error(`${command} exited with ${result.status ?? result.error}`);
  return result.stdout;
}

const exists = async (path) => stat(path).then(() => true, () => false);

/** The executable a player starts in an unpacked distribution of `platform`. */
export function packagedExecutable(root, platform) {
  if (platform.startsWith("darwin-")) return join(root, `${executableName}.app`, "Contents", "MacOS", executableName);
  return join(root, executableName, platform.startsWith("win32-") ? `${executableName}.exe` : executableName);
}

/** The platform an archive was packed for, from its name (StarterGame-<platform>.zip/.tar.gz). */
export function archivePlatform(archive) {
  const match = /^StarterGame-(.+?)\.(?:zip|tar\.gz)$/u.exec(basename(archive));
  assert.ok(match, `${archive} is not named StarterGame-<platform>.zip or .tar.gz`);
  return match[1];
}

async function pack() {
  const packager = resolve(argument("packager") ?? "");
  const player = resolve(argument("player") ?? "");
  const out = resolve(argument("out") ?? "");
  const targets = process.argv.flatMap((value, index) => value === "--cross" ? [process.argv[index + 1] ?? ""] : [])
    .map((value) => ({platform: value.slice(0, value.indexOf("=")), runtime: resolve(value.slice(value.indexOf("=") + 1))}));
  assert.ok(argument("packager") && argument("player") && argument("out") && targets.length > 0,
    "pack needs --packager, --player, --out and at least one --cross <platform>=<QA runtime>");
  const work = join(out, ".work");
  await rm(work, {recursive: true, force: true});
  const project = join(work, "starter");
  run(process.execPath, [join(repository, "scripts", "stage-starter-sample.mjs"), project]);
  await copyFile(join(repository, "Resources", "Branding", "PrismatiXEngine_Logo.png"), join(project, "icon.png"));
  const manifestPath = join(project, "prismatix.json");
  const manifest = JSON.parse(await readFile(manifestPath, "utf8"));
  manifest.distribution = {executableName, icon: "icon.png", productName: "PrismatiX Starter",
    macos: {bundleIdentifier: "dev.prismatix.ci-starter"}};
  await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`);
  // This host's own platform packs with --player (its QA Player), like any pack.
  for (const {platform, runtime} of targets.filter(({platform}) => platform !== `${process.platform}-${process.arch}`))
    run(process.execPath, [cli, "add", "platform", platform, "--from", runtime, "--project", project]);
  const packed = join(work, "packed");
  run(process.execPath, [cli, "pack", project, "--platform", targets.map(({platform}) => platform).join(","),
    "--archive", "--no-sign", "--packager", packager, "--player", player, "--output", packed]);
  await mkdir(out, {recursive: true});
  for (const {platform} of targets) {
    const name = `${executableName}-${platform}${platform.startsWith("linux-") ? ".tar.gz" : ".zip"}`;
    assert.ok(await exists(join(packed, name)), `pack wrote no ${name}`);
    await copyFile(join(packed, name), join(out, name));
    process.stdout.write(`packed ${join(out, name)}\n`);
  }
  await rm(work, {recursive: true, force: true});
}

async function launch() {
  const archive = resolve(argument("archive") ?? "");
  const work = resolve(argument("work") ?? "");
  assert.ok(argument("archive") && argument("work"), "launch needs --archive and --work");
  const platform = archivePlatform(archive);
  const expected = `${process.platform}-${process.arch}`;
  assert.equal(platform, expected, `${basename(archive)} is for ${platform}; launch it on ${platform}, not ${expected}`);
  const unpacked = join(work, "unpacked");
  await rm(unpacked, {recursive: true, force: true});
  await mkdir(unpacked, {recursive: true});
  if (process.platform === "darwin") run("ditto", ["-x", "-k", archive, unpacked]);
  else if (process.platform === "win32") run(join(process.env.SystemRoot ?? "C:\\Windows", "System32", "tar.exe"), ["-xf", archive, "-C", unpacked]);
  else run("tar", ["-xzf", archive, "-C", unpacked]);
  process.stdout.write(`${(await readdir(unpacked)).join("\n")}\n`);
  const executable = packagedExecutable(unpacked, platform);
  assert.ok(await exists(executable), `the archive has no ${executable}`);
  if (process.platform !== "win32")
    assert.ok(((await stat(executable)).mode & 0o111) !== 0, `${executable} lost its executable bit in the archive`);
  if (process.platform === "darwin") {
    // What Gatekeeper and the loader will say, for the log; the launch below is the check.
    spawnSync("codesign", ["--verify", "--verbose=2", join(unpacked, `${executableName}.app`)], {stdio: "inherit"});
    spawnSync("spctl", ["--assess", "--type", "execute", "--verbose=4", join(unpacked, `${executableName}.app`)], {stdio: "inherit"});
  }
  const results = join(work, "results");
  const project = join(work, "project");
  await mkdir(project, {recursive: true});
  run(process.execPath, [cli, "test", journey, "--player", executable, "--project", project,
    "--output", results, "--timeout", "180000"], {stdio: ["ignore", "inherit", "inherit"]});
}

if (process.argv[1] !== undefined && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const command = process.argv[2];
  if (command === "pack") await pack();
  else if (command === "launch") await launch();
  else {
    process.stderr.write("usage: node scripts/cross-pack-launch.mjs pack|launch ... (see the file's header)\n");
    process.exit(2);
  }
}
