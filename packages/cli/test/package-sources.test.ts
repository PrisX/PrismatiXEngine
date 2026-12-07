// Where `add web-player` and `add platform` find an engine package of this
// CLI's version (package-sources.ts): a tarball beside the project's own or
// --from, the npm registry, then the engine's GitHub Release checked against
// its SHA256SUMS. The release is a local folder (PRISMATIX_RELEASE_BASE) and
// the registry a stub: nothing here reaches the network.

import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {mkdir, mkdtemp, readdir, readFile, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";

import {archiveTree, writeTarGz} from "../src/archive.js";
import {runCommand} from "../src/api.js";
import {packTarballName, type PackageSourceEvent, PackageUnavailable, referencedTarballFolders} from "../src/package-sources.js";
import {addPlatformRuntime, hostPlatform, nativePackageNameOf, platformCacheDirectory} from "../src/platform-runtime.js";
import {webPlayerPackageName, webPlayerSource} from "../src/web-export.js";

const version = (JSON.parse(await readFile(new URL("../../package.json", import.meta.url), "utf8")) as {version: string}).version;
const webTarball = packTarballName(webPlayerPackageName, version);

async function write(path: string, value: string | Buffer): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

const sha256 = (bytes: Buffer | string) => createHash("sha256").update(bytes).digest("hex");

/** A registry that has nothing, and one nobody can reach. */
const emptyRegistry = (async () => new Response(null, {status: 404})) as unknown as typeof fetch;
const unreachable = (async () => { throw new TypeError("fetch failed", {cause: new Error("getaddrinfo ENOTFOUND")}); }) as
  unknown as typeof fetch;

/** A release folder laid out as GitHub serves it: <base>/v<version>/<file>, with SHA256SUMS. */
async function release(files: Record<string, Buffer>, listed: Record<string, Buffer> = files): Promise<string> {
  const base = await mkdtemp(join(tmpdir(), "prismatix-release-"));
  for (const [name, bytes] of Object.entries(files)) await write(join(base, `v${version}`, name), bytes);
  await write(join(base, `v${version}`, "SHA256SUMS"),
    Object.entries(listed).map(([name, bytes]) => `${sha256(bytes)}  ${name}\n`).join(""));
  return base;
}

async function project(dependencies: Record<string, string> = {}): Promise<string> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-sources-project-"));
  await write(join(root, "package.json"), JSON.stringify({name: "game", devDependencies: dependencies}, null, 2));
  return root;
}

test("a package's tarball has the name npm pack gives it", () => {
  assert.equal(packTarballName("@prisx/prismatix-web-player", "0.1.0-rc.1"), "prisx-prismatix-web-player-0.1.0-rc.1.tgz");
  assert.equal(packTarballName("@prisx/prismatix-native-linux-x64", "1.2.3"), "prisx-prismatix-native-linux-x64-1.2.3.tgz");
});

test("add web-player takes the tarball beside the project's own, or --from", async () => {
  const shipped = await mkdtemp(join(tmpdir(), "prismatix-shipped-"));
  await write(join(shipped, `prisx-prismatix-cli-${version}.tgz`), "cli");
  await write(join(shipped, webTarball), "web");
  const root = await project({"@prisx/prismatix-cli": `file:${join(shipped, `prisx-prismatix-cli-${version}.tgz`).split("\\").join("/")}`,
    "@prisx/prismatix-runtime": version});
  assert.deepEqual(await referencedTarballFolders(root), [shipped]);
  const environment = {PRISMATIX_RELEASE_BASE: join(shipped, "no-release")};
  const beside = await webPlayerSource(root, undefined, {environment, fetch: unreachable});
  assert.equal(beside.spec, `file:${join(shipped, webTarball).split("\\").join("/")}`);
  // --from: the tarball itself or its folder; a folder without it is an error, not a reason to look further.
  const other = await mkdtemp(join(tmpdir(), "prismatix-from-"));
  await write(join(other, webTarball), "web");
  assert.match((await webPlayerSource(root, other, {environment, fetch: unreachable})).spec, /prismatix-from-/u);
  assert.match((await webPlayerSource(root, join(other, webTarball), {environment, fetch: unreachable})).spec, /prismatix-from-/u);
  await assert.rejects(webPlayerSource(root, shipped + "-missing", {environment, fetch: unreachable}), /does not exist/u);
  await assert.rejects(webPlayerSource(root, tmpdir(), {environment, fetch: unreachable}), new RegExp(`has no ${webTarball}`, "u"));
});

test("add web-player uses the registry's package when the registry has it", async () => {
  const root = await project();
  const requests: string[] = [];
  const registry = (async (url: URL) => {
    requests.push(url.href);
    return Response.json({name: webPlayerPackageName, versions: {[version]: {name: webPlayerPackageName, version,
      dist: {tarball: `https://registry.example/web.tgz`, integrity: "sha512-x"}}}});
  }) as unknown as typeof fetch;
  const chosen = await webPlayerSource(root, undefined, {environment: {PRISMATIX_NPM_REGISTRY: "https://registry.example/"}, fetch: registry});
  assert.equal(chosen.spec, `${webPlayerPackageName}@${version}`);
  assert.deepEqual(requests, [`https://registry.example/@prisx%2fprismatix-web-player`]);
  // A registry that has the package but not this version: on to the next source.
  const older = (async () => Response.json({name: webPlayerPackageName, versions: {"0.0.1": {dist: {tarball: "x", integrity: "sha512-x"}}}})) as
    unknown as typeof fetch;
  await assert.rejects(webPlayerSource(root, undefined, {environment: {PRISMATIX_NPM_REGISTRY: "https://registry.example/",
    PRISMATIX_RELEASE_BASE: join(root, "no-release")}, fetch: older}), /is not on the npm registry https:\/\/registry\.example\//u);
});

test("add web-player asks the registry the package manager installs the scope from", async () => {
  const asked: string[] = [];
  const registry = (async (url: URL) => {
    asked.push(url.href);
    return Response.json({name: webPlayerPackageName, versions: {[version]: {dist: {tarball: "https://mirror.example/web.tgz", integrity: "sha512-x"}}}});
  }) as unknown as typeof fetch;
  const home = await mkdtemp(join(tmpdir(), "prismatix-npmrc-home-"));
  await write(join(home, "user.npmrc"), "registry=https://everything.example/\n@prisx:registry = ${MIRROR}\n");
  const environment = {HOME: home, USERPROFILE: home, npm_config_userconfig: join(home, "user.npmrc"), MIRROR: "http://127.0.0.1:4873"};
  // The user's .npmrc names a registry for @prisx (with a variable in it).
  await webPlayerSource(await project(), undefined, {environment, fetch: registry});
  // The project's .npmrc comes before the user's; a variable comes before both.
  const root = await project();
  await write(join(root, ".npmrc"), "; the team's mirror\n@PrisX:registry=\"https://team.example/npm\"\n");
  await webPlayerSource(root, undefined, {environment, fetch: registry});
  await webPlayerSource(root, undefined, {environment: {...environment, "npm_config_@prisx:registry": "https://variable.example/"}, fetch: registry});
  // Without a scope setting, the plain registry setting.
  await write(join(root, ".npmrc"), "");
  await writeFile(join(home, "user.npmrc"), "registry=https://everything.example/\n");
  await webPlayerSource(root, undefined, {environment, fetch: registry});
  const path = "@prisx%2fprismatix-web-player";
  assert.deepEqual(asked, [`http://127.0.0.1:4873/${path}`, `https://team.example/npm/${path}`,
    `https://variable.example/${path}`, `https://everything.example/${path}`]);
});

test("add web-player falls back to the GitHub Release, checked against its SHA256SUMS", async () => {
  const bytes = Buffer.from("the web player");
  const base = await release({[webTarball]: bytes, "other.tgz": Buffer.from("x")});
  for (const registry of [emptyRegistry, unreachable]) {
    const root = await project();
    const chosen = await webPlayerSource(root, undefined, {environment: {PRISMATIX_RELEASE_BASE: base}, fetch: registry});
    assert.equal(chosen.spec, `file:vendor/prismatix/${webTarball}`, "kept with the project, so it installs anywhere");
    assert.match(chosen.source, /checked against its SHA256SUMS/u);
    assert.deepEqual(await readFile(join(root, "vendor", "prismatix", webTarball)), bytes);
  }
  // A file that does not match the release's list installs nothing.
  const tampered = await release({[webTarball]: Buffer.from("something else")}, {[webTarball]: bytes});
  const root = await project();
  await assert.rejects(webPlayerSource(root, undefined, {environment: {PRISMATIX_RELEASE_BASE: tampered}, fetch: emptyRegistry}),
    /does not match its SHA256SUMS (.*); nothing was installed/u);
  assert.deepEqual(await readdir(join(root, "vendor", "prismatix")), [], "no tarball or partial download is left");
});

test("add web-player found nowhere says where it looked and what to do, in a sentence", async () => {
  const root = await project();
  const base = await release({"unrelated.tgz": Buffer.from("x")});
  const error = await webPlayerSource(root, undefined, {environment: {PRISMATIX_RELEASE_BASE: base, PRISMATIX_NPM_REGISTRY: "https://registry.example/"},
    fetch: emptyRegistry}).then(() => undefined, (problem: unknown) => problem);
  assert.ok(error instanceof PackageUnavailable);
  assert.match(error.message, new RegExp(`^${webPlayerPackageName.replace("/", "\\/")}@${version.replaceAll(".", "\\.")} was not found\\.`, "u"));
  assert.match(error.message, /references no package tarballs/u);
  assert.match(error.message, /is not on the npm registry https:\/\/registry\.example\//u);
  assert.match(error.message, new RegExp(`does not list ${webTarball.replaceAll(".", "\\.")}`, "u"));
  assert.match(error.message, /prismatix add web-player --from/u);
  assert.doesNotMatch(error.message, /npm (ERR|error)|E404/u);
  // No release at all (a version never released) reads the same way.
  const none = await webPlayerSource(root, undefined, {environment: {PRISMATIX_RELEASE_BASE: join(base, "missing")}, fetch: emptyRegistry})
    .then(() => undefined, (problem: unknown) => problem as Error);
  assert.match(none!.message, /has no SHA256SUMS/u);
});

/** Another platform's native package as `npm pack` writes it (a Player that passes the format check, and its manifest). */
async function nativePackage(): Promise<{platform: "linux-x64" | "win32-x64"; name: string; bytes: Buffer}> {
  const platform = (["linux-x64", "win32-x64"] as const).find((item) => item !== hostPlatform)!;
  const name = nativePackageNameOf(platform);
  const staging = await mkdtemp(join(tmpdir(), "prismatix-native-package-"));
  const runtime = join(staging, "package");
  const suffix = platform.startsWith("win32") ? ".exe" : "";
  await write(join(runtime, "share", "PrismatiX", "runtime-manifest.json"), JSON.stringify({
    format: "PrismatiXRuntimeManifest", schemaRevision: 1, version, contentFormat: 2,
    target: platform === "linux-x64" ? "x86_64-unknown-linux-gnu" : "x86_64-pc-windows-msvc",
    binDir: "../../bin", tools: {previewHost: `PrismatiXPreviewHost${suffix}`, packager: `PrismatiXPackager${suffix}`,
      player: `PrismatiXPlayer${suffix}`}}));
  const player = Buffer.alloc(64);
  if (platform === "linux-x64") { player.write("\x7fELF", 0, "latin1"); player[4] = 2; player[5] = 1; player.writeUInt16LE(0x3e, 18); }
  else player.write("MZ");
  await write(join(runtime, "bin", `PrismatiXPlayer${suffix}`), player);
  await write(join(runtime, "package.json"), JSON.stringify({name, version}));
  const packed = join(await mkdtemp(join(tmpdir(), "prismatix-packed-")), packTarballName(name, version));
  await writeTarGz(packed, {entries: await archiveTree(staging), fileOf: (entry) => join(staging, ...entry.path.split("/"))});
  return {platform, name, bytes: await readFile(packed)};
}

test("add platform takes the package beside the project's own tarballs, else the GitHub Release", async () => {
  const {platform, name, bytes} = await nativePackage();

  // From the GitHub Release when the registry has nothing.
  const base = await release({[packTarballName(name, version)]: bytes});
  const fromRelease = await project();
  const added = await addPlatformRuntime(fromRelease, platform, {environment: {PRISMATIX_RELEASE_BASE: base}, fetch: emptyRegistry});
  assert.equal(added.version, version);
  assert.equal(added.source, `file ${join(base, `v${version}`, packTarballName(name, version))}`);
  assert.equal(added.integrity, `sha256-${Buffer.from(sha256(bytes), "hex").toString("base64")}`);
  assert.ok((await stat(platformCacheDirectory(fromRelease, platform))).isDirectory());

  // Beside the tarballs the project references: neither registry nor release is asked.
  const shipped = await mkdtemp(join(tmpdir(), "prismatix-shipped-native-"));
  await write(join(shipped, packTarballName(name, version)), bytes);
  await write(join(shipped, `prisx-prismatix-cli-${version}.tgz`), "cli");
  const beside = await project({"@prisx/prismatix-cli": `file:${join(shipped, `prisx-prismatix-cli-${version}.tgz`)}`});
  const asked: string[] = [];
  const watched = (async (url: URL) => { asked.push(String(url)); return new Response(null, {status: 404}); }) as unknown as typeof fetch;
  const local = await addPlatformRuntime(beside, platform, {environment: {PRISMATIX_RELEASE_BASE: join(base, "none")}, fetch: watched});
  assert.equal(local.source, `file ${join(shipped, packTarballName(name, version))}`);
  assert.deepEqual(asked, []);
  // --from a folder of downloads holding the package.
  const fromFolder = await addPlatformRuntime(await project(), platform, {from: shipped, fetch: watched});
  assert.equal(fromFolder.source, local.source);

  // Nowhere: one message that says where it looked and what to do.
  await assert.rejects(addPlatformRuntime(await project(), platform,
    {environment: {PRISMATIX_RELEASE_BASE: join(base, "none")}, fetch: emptyRegistry}),
  (error: Error) => error instanceof PackageUnavailable && /has no SHA256SUMS/u.test(error.message) &&
    new RegExp(`prismatix add platform ${platform} --from`, "u").test(error.message));
});

test("add reports the source it chose and, from the GitHub Release, the download in bytes", async () => {
  const {platform, name, bytes} = await nativePackage();
  const base = await release({[packTarballName(name, version)]: bytes});
  const events: PackageSourceEvent[] = [];
  await addPlatformRuntime(await project(), platform, {environment: {PRISMATIX_RELEASE_BASE: base}, fetch: emptyRegistry,
    onEvent: (event) => events.push(event)});
  const location = join(base, `v${version}`, packTarballName(name, version));
  assert.deepEqual(events[0], {kind: "source", source: "release", location, totalBytes: bytes.length});
  const downloads = events.filter((event) => event.kind === "download");
  assert.deepEqual(downloads[0], {kind: "download", source: "release", location, receivedBytes: 0, totalBytes: bytes.length, done: false});
  assert.deepEqual(downloads.at(-1), {kind: "download", source: "release", location, receivedBytes: bytes.length,
    totalBytes: bytes.length, done: true});
  assert.ok(downloads.every((event, index) => index === 0 || event.receivedBytes >= downloads[index - 1]!.receivedBytes),
    "the byte count only grows");

  // A tarball beside the project's own: the local source and its size, nothing downloaded.
  const shipped = await mkdtemp(join(tmpdir(), "prismatix-shipped-events-"));
  await write(join(shipped, packTarballName(name, version)), bytes);
  await write(join(shipped, `prisx-prismatix-cli-${version}.tgz`), "cli");
  const local: PackageSourceEvent[] = [];
  await addPlatformRuntime(await project({"@prisx/prismatix-cli": `file:${join(shipped, `prisx-prismatix-cli-${version}.tgz`)}`}),
    platform, {fetch: unreachable, onEvent: (event) => local.push(event)});
  assert.deepEqual(local, [{kind: "source", source: "local", location: join(shipped, packTarballName(name, version)),
    totalBytes: bytes.length}]);

  // The Web Player: a tarball beside the project's (its size), or the registry (the package manager downloads it).
  await write(join(shipped, webTarball), "web");
  const web: PackageSourceEvent[] = [];
  await webPlayerSource(await project({"@prisx/prismatix-cli": `file:${join(shipped, `prisx-prismatix-cli-${version}.tgz`)}`}),
    undefined, {fetch: unreachable, onEvent: (event) => web.push(event)});
  const registry = (async () => Response.json({name: webPlayerPackageName, versions: {[version]: {
    dist: {tarball: "https://registry.example/web.tgz", integrity: "sha512-x"}}}})) as unknown as typeof fetch;
  await webPlayerSource(await project(), undefined, {environment: {PRISMATIX_NPM_REGISTRY: "https://registry.example/"},
    fetch: registry, onEvent: (event) => web.push(event)});
  assert.deepEqual(web, [{kind: "source", source: "local", location: join(shipped, webTarball), totalBytes: 3},
    {kind: "source", source: "registry", location: "https://registry.example/web.tgz"}]);
});

test("add --json writes add-source and add-download progress records; the readable output is unchanged", async () => {
  const {platform, name, bytes} = await nativePackage();
  const base = await release({[packTarballName(name, version)]: bytes});
  const run = async (json: boolean) => {
    const root = await project();
    await write(join(root, "prismatix.json"), JSON.stringify({name: "Game", id: "game", defaultLocale: "en-US"}));
    const saved = {release: process.env.PRISMATIX_RELEASE_BASE, registry: process.env.PRISMATIX_NPM_REGISTRY};
    // The release is a folder; the registry a closed local port, so nothing reaches the network.
    process.env.PRISMATIX_RELEASE_BASE = base;
    process.env.PRISMATIX_NPM_REGISTRY = "http://127.0.0.1:9/";
    try {
      return await runCommand(["add", "platform", platform, "--project", root, ...(json ? ["--json"] : [])]);
    } finally {
      for (const [key, value] of [["PRISMATIX_RELEASE_BASE", saved.release], ["PRISMATIX_NPM_REGISTRY", saved.registry]] as const)
        if (value === undefined) delete process.env[key]; else process.env[key] = value;
    }
  };
  const result = await run(true);
  const records = result.records.filter((item) => item.stream === "stderr").map((item) => item.record);
  const source = records.find((record) => record.phase === "add-source");
  assert.equal(source?.event, "progress");
  assert.equal(source?.code, "PXCLI1274");
  assert.equal(source?.platform, platform);
  assert.equal(source?.package, name);
  assert.equal(source?.version, version);
  assert.equal(source?.source, "release");
  assert.equal(source?.totalBytes, bytes.length);
  const downloads = records.filter((record) => record.phase === "add-download");
  assert.ok(downloads.length >= 2, JSON.stringify(records));
  assert.deepEqual([downloads[0]!.current, downloads[0]!.done], [0, false]);
  assert.deepEqual([downloads.at(-1)!.current, downloads.at(-1)!.bytes, downloads.at(-1)!.total, downloads.at(-1)!.done],
    [bytes.length, bytes.length, bytes.length, true]);
  // The records that were there before keep their shape.
  assert.ok(records.some((record) => record.code === "PXCLI1274" && record.phase === undefined && typeof record.message === "string"));
  const readable = await run(false);
  assert.doesNotMatch(readable.stderr, /add-source|add-download|"phase"/u, "no new lines without --json");
});
