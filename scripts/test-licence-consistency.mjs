// The licence statements the repository makes agree with what it ships:
//   node --test scripts/test-licence-consistency.mjs
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {join, resolve} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

const root = resolve(fileURLToPath(new URL("..", import.meta.url)));
const json = async (path) => JSON.parse(await readFile(join(root, path), "utf8"));
const text = (path) => readFile(join(root, path), "utf8");

test("ASSET_PROVENANCE.json's policy names the samples' pictures by the licence they are recorded with", async () => {
  const provenance = await json("ASSET_PROVENANCE.json");
  const starter = await json("Samples/Starter/SAMPLE_PROVENANCE.json");
  const licences = new Set(starter.files.map((file) => file.license));
  const policy = JSON.stringify(provenance.policy);
  assert.ok(!/sample-only/u.test(policy) || licences.has("sample-only"),
    "the policy calls the owner's pictures sample-only, but the samples record them as " + [...licences].join(", "));
  if (licences.has("CC0-1.0")) assert.match(policy, /CC0-1\.0/u);
});

test("@prisx/prismatix-cli's licence field covers the terms of everything it ships", async () => {
  const manifest = await json("packages/cli/package.json");
  const field = String(manifest.license);
  const provenance = await json("ASSET_PROVENANCE.json");
  const shipped = provenance.assets.filter((asset) => asset.path.startsWith("packages/cli/"));
  const needed = new Set(["MIT", ...shipped.map((asset) => asset.license)]);
  // The SDL Java glue in the Android template is under the zlib licence.
  if ((await text("packages/cli/templates/android/app/src/main/java/org/libsdl/LICENSE.txt")).includes("Sam Lantinga"))
    needed.add("Zlib");
  // The starter's PrismatiX logo is under its own terms (templates/minimal/Content/UI/PrismatiX/NOTICE.md).
  if ((await text("packages/cli/templates/minimal/Content/UI/PrismatiX/NOTICE.md")).includes("logo"))
    needed.add("LicenseRef-PrismatiX-Logo");
  needed.delete("project-branding-restricted");
  for (const licence of needed) assert.ok(field.split(/\s+(?:AND|OR)\s+/u).includes(licence),
    `package.json's license (${field}) leaves out ${licence}`);
});

test("THIRD_PARTY_NOTICES.md says each package carries the notices for what it ships", async () => {
  const notices = await text("THIRD_PARTY_NOTICES.md");
  assert.doesNotMatch(notices, /must include this file and the dependency copyright files/u);
  assert.match(notices, /notices for what it ships/u);
  assert.doesNotMatch(notices, /Linux and macOS still collect every/u);
});

test("the runtime ships no licence for a font no game gets from it", async () => {
  // Games ship their own fonts with their licences (Notices/licenses/project);
  // the Player's fallback font (Resources/Fonts) never ships in a game.
  const script = await text("cmake/PrismatiXRuntimeNotices.cmake");
  assert.doesNotMatch(script, /Resources\/Fonts\/OFL-1\.1\.txt/u);
  assert.doesNotMatch(script, /licenses\/fonts/u);
});

test("check-package-notices fails a packed game without a notice map, or with a stale one", async () => {
  const {mkdtemp, mkdir, writeFile, rm} = await import("node:fs/promises");
  const {tmpdir} = await import("node:os");
  const {checkPackageNotices} = await import("./check-package-notices.mjs");
  const game = await mkdtemp(join(tmpdir(), "px-notices-"));
  try {
    const put = async (path, value) => {
      await mkdir(join(game, path, ".."), {recursive: true});
      await writeFile(join(game, path), value);
    };
    await put("lib/libavcodec.so.62", "ELF");
    await put("lib/libSDL3.so.0", "ELF");
    await assert.rejects(checkPackageNotices(game), /no Notices\/notice-map\.json/u);
    for (const port of ["ffmpeg", "sdl3"]) await put(`Notices/licenses/${port}/copyright`, "licence");
    await put("Notices/LGPL-SOURCE.txt", "- ffmpeg 8.1.1#2: libavcodec.so.62\n");
    await put("Notices/lgpl-source/ffmpeg/ffmpeg-ffmpeg-n8.1.1.tar.gz", "source");
    const map = (libraries, lgpl) => put("Notices/notice-map.json", JSON.stringify({format: "PrismatiXNoticeMap",
      schemaRevision: 1, libraries, player: [], lgpl}));
    await map({"libavcodec.so.62": ["ffmpeg"]}, ["ffmpeg"]);
    await assert.rejects(checkPackageNotices(game), /libSDL3\.so\.0 ships but/u);
    await map({"libavcodec.so.62": ["zlib"], "libSDL3.so.0": ["sdl3"]}, ["ffmpeg"]);
    await assert.rejects(checkPackageNotices(game), /mapped to zlib, not ffmpeg/u);
    await map({"libavcodec.so.62": ["ffmpeg"], "libSDL3.so.0": ["sdl3"]}, []);
    await assert.rejects(checkPackageNotices(game), /does not list it as LGPL/u);
    await map({"libavcodec.so.62": ["ffmpeg"], "libSDL3.so.0": ["sdl3"]}, ["ffmpeg"]);
    assert.deepEqual(await checkPackageNotices(game), {libraries: 2, ports: 2});
  } finally { await rm(game, {recursive: true, force: true}); }
});

test("release-inventory.json names the commit at build time, and whether the tree had changes", async (t) => {
  const {execFileSync, spawnSync} = await import("node:child_process");
  const {mkdtemp, rm} = await import("node:fs/promises");
  const {tmpdir} = await import("node:os");
  if (spawnSync("cmake", ["--version"]).status !== 0) return t.skip("cmake is not on PATH");
  // Written by a build-time target, not at configure time (when it went stale).
  const engine = await text("PrismatiXEngine/CMakeLists.txt");
  assert.doesNotMatch(engine, /configure_file\(\s*"[^"]*PrismatiXReleaseInventory\.json\.in"/u);
  assert.match(engine, /add_custom_target\(PrismatiXReleaseInventory ALL/u);
  const out = await mkdtemp(join(tmpdir(), "px-inventory-"));
  try {
    const output = join(out, "release-inventory.json");
    execFileSync("cmake", [`-DPX_SOURCE_DIR=${root}`, `-DPX_TEMPLATE=${join(root, "PrismatiXEngine/PrismatiXReleaseInventory.json.in")}`,
      `-DPX_OUTPUT=${output}`, "-DPRISMATIX_ENGINE_VERSION=0.0.0", "-DPRISMATIX_TARGET_TRIPLE=test", "-P",
      join(root, "cmake/PrismatiXReleaseInventory.cmake")]);
    const inventory = JSON.parse(await readFile(output, "utf8"));
    const head = execFileSync("git", ["rev-parse", "HEAD"], {cwd: root, encoding: "utf8"}).trim();
    const changed = execFileSync("git", ["status", "--porcelain", "--untracked-files=no"], {cwd: root, encoding: "utf8"}) !== "";
    assert.equal(inventory.engineCommit, head);
    assert.equal(inventory.engineTreeClean, !changed);
  } finally { await rm(out, {recursive: true, force: true}); }
});

test("GCC, Clang and Emscripten builds map the build machine's paths away", async () => {
  const top = await text("CMakeLists.txt");
  assert.match(top, /-ffile-prefix-map=\$\{CMAKE_SOURCE_DIR\}\/=/u);
});
