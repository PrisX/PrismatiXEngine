// `prismatix publish` (docs/publishing.md): the web version checked, zipped
// and served as a host serves it, and uploads to itch.io through butler. No
// network: the Web Player and the distribution are fixtures, and butler is a
// stand-in (a copy of Node that runs a script instead of uploading).

import assert from "node:assert/strict";
import {spawn, spawnSync} from "node:child_process";
import {copyFile, link, mkdir, mkdtemp, readFile, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, join, resolve} from "node:path";
import test from "node:test";
import {inflateRawSync} from "node:zlib";
import {checkWebHosting} from "../src/web-publish.js";
import {parseItchTarget} from "../src/itch.js";
import {webShellText} from "../src/web-shell-text.js";
import {writeDistribution, writePlayer} from "./web-fixture.js";

const cli = resolve("dist/src/cli.js");
const exe = process.platform === "win32" ? ".exe" : "";

interface Run {status: number | null; stdout: string; records: Record<string, unknown>[]; result?: Record<string, unknown>}

function publish(args: readonly string[], env: NodeJS.ProcessEnv = {}): Run {
  const result = spawnSync(process.execPath, [cli, "publish", ...args, "--json"],
    {encoding: "utf8", env: {...process.env, ...env}, timeout: 120_000});
  const records = result.stderr.split(/\r?\n/u).filter((line) => line.startsWith("{"))
    .map((line) => JSON.parse(line) as Record<string, unknown>);
  let parsed: Record<string, unknown> | undefined;
  try { parsed = JSON.parse(result.stdout) as Record<string, unknown>; } catch { parsed = undefined; }
  return {status: result.status, stdout: result.stdout + result.stderr, records, ...(parsed === undefined ? {} : {result: parsed})};
}

/** The names a .zip stores, from its central directory. */
async function zipNames(path: string): Promise<string[]> {
  const bytes = await readFile(path);
  const end = bytes.lastIndexOf(Buffer.from([0x50, 0x4b, 0x05, 0x06]));
  const count = bytes.readUInt16LE(end + 10);
  let offset = bytes.readUInt32LE(end + 16);
  const names: string[] = [];
  for (let index = 0; index < count; index++) {
    const nameLength = bytes.readUInt16LE(offset + 28);
    const extra = bytes.readUInt16LE(offset + 30), comment = bytes.readUInt16LE(offset + 32);
    names.push(bytes.subarray(offset + 46, offset + 46 + nameLength).toString("utf8"));
    offset += 46 + nameLength + extra + comment;
  }
  return names;
}

/** One stored file of a .zip, inflated. */
async function zipFile(path: string, name: string): Promise<Buffer> {
  const bytes = await readFile(path);
  for (let offset = 0; offset < bytes.length - 30;) {
    if (bytes.readUInt32LE(offset) !== 0x04034b50) break;
    const method = bytes.readUInt16LE(offset + 8), size = bytes.readUInt32LE(offset + 18);
    const nameLength = bytes.readUInt16LE(offset + 26), extra = bytes.readUInt16LE(offset + 28);
    const stored = bytes.subarray(offset + 30, offset + 30 + nameLength).toString("utf8");
    const data = bytes.subarray(offset + 30 + nameLength + extra, offset + 30 + nameLength + extra + size);
    if (stored === name) return method === 8 ? inflateRawSync(data) : Buffer.from(data);
    offset += 30 + nameLength + extra + size;
  }
  throw new Error(`${name} is not in ${path}`);
}

async function fixture(options: {locale?: string; entries?: {uri: string; size: number}[]} = {}) {
  const root = await mkdtemp(join(tmpdir(), "px-publish-"));
  const player = join(root, "web-player"), project = join(root, "game"), distribution = join(root, "native");
  await mkdir(project, {recursive: true});
  await writePlayer(player);
  await writeDistribution(distribution, {...options.entries === undefined ? {} : {entries: options.entries},
    ...options.locale === undefined ? {} : {defaultLocale: options.locale}});
  await writeFile(join(project, "prismatix.json"), JSON.stringify({id: "fixture", name: "Fixture", version: "1.2.3",
    distribution: {icon: "icon.png"}}));
  await writeFile(join(project, "icon.png"), Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]));
  const build = ["--project", project, "--web-player", player, "--web-package", distribution];
  return {root, player, project, distribution, build};
}

/**
 * butler, played by a copy of Node: a script (loaded with --require before
 * the "push" argument is taken for a program) records its arguments and
 * answers as butler's --json output does, then exits. Never the network.
 */
async function standInButler(root: string, behaviour: string): Promise<{path: string; env: NodeJS.ProcessEnv; calls: string}> {
  const bin = join(root, "bin");
  await mkdir(bin, {recursive: true});
  const path = join(bin, `butler${exe}`);
  try { await link(process.execPath, path); }
  catch { await copyFile(process.execPath, path); }
  const calls = join(root, "butler-calls.ndjson");
  const script = join(root, "fake-butler.cjs");
  await writeFile(script, `
    const fs = require("node:fs"), path = require("node:path");
    if (path.basename(process.execPath).toLowerCase().startsWith("butler")) {
      const args = process.argv.slice(1).map((value, index) => index === 0 ? path.basename(value) : value);
      fs.appendFileSync(${JSON.stringify(calls)}, JSON.stringify({args, apiKey: process.env.BUTLER_API_KEY ?? null}) + "\\n");
      const line = (value) => fs.writeSync(1, JSON.stringify(value) + "\\n");
      const behaviour = ${JSON.stringify(behaviour)};
      if (behaviour === "login") {
        line({type: "log", level: "info", message: "No saved credentials at /home/user/.config/itch/butler_creds"});
        line({type: "error", message: "Authenticate via browser to continue"});
        process.exit(1);
      }
      if (behaviour === "fail") {
        line({type: "error", message: "itch.io API error (400): /wharf/builds: invalid target (bad user or game)"});
        process.exit(1);
      }
      line({type: "log", level: "info", message: "> For channel html5: last build is 41, downloading its signature"});
      for (const progress of [0, 0.25, 0.5, 1]) line({type: "progress", progress, bps: 1048576, eta: 3});
      line({type: "log", level: "info", message: "Build is now processing, should be up in a bit."});
      line({type: "result", value: {buildId: 42}});
      process.exit(0);
    }
  `);
  return {path, env: {NODE_OPTIONS: `--require=${script}`}, calls};
}

test("publish web builds the web version, checks it for hosting and zips it with index.html at the root", async () => {
  const value = await fixture({entries: [{uri: "Content/Fonts/NotoSansTC.ttf", size: 12 * 1024 * 1024},
    {uri: "Content/Images/bg.png", size: 2 * 1024 * 1024}, {uri: "Content/Audio/theme.ogg", size: 1024 * 1024}]});
  try {
    const run = publish(["web", ...value.build]);
    assert.equal(run.status, 0, run.stdout);
    const result = run.result!;
    const output = join(value.project, "dist", "web");
    assert.equal(result.output, output);
    assert.equal(result.zip, join(value.project, "dist", "fixture-web.zip"));
    assert.equal((result.hosts as {itch: {ok: boolean}}).itch.ok, true);
    assert.equal((result.notices as {ok: boolean}).ok, true);
    // Fonts are most of this game: a warning says so and what to do.
    const fonts = (result.content as {fonts: {bytes: number; share: number}}).fonts;
    assert.equal(fonts.bytes, 12 * 1024 * 1024);
    assert.ok(fonts.share > 0.7);
    assert.ok(run.records.some((record) => record.code === "PXCLI1824" && record.severity === "warning" &&
      /Fonts are 12\.0 MiB/u.test(String(record.message)) && /subset/u.test(String(record.hint))), run.stdout);
    for (const phase of ["web-check", "web-zip"])
      assert.ok(run.records.some((record) => record.phase === phase), phase);
    const zipping = run.records.filter((record) => record.phase === "web-zip");
    assert.equal(zipping.at(-1)?.done, true);
    assert.equal(zipping.at(-1)?.current, zipping.at(-1)?.total);
    // The .zip: index.html at its root, no folder around it, the whole folder.
    const names = await zipNames(String(result.zip));
    assert.ok(names.includes("index.html") && names.includes("web-export.json") && names.includes(".nojekyll"), names.join());
    assert.ok(names.includes("Notices/license.txt") && names.includes("RuntimeSource.tar.gz"));
    assert.ok(names.some((name) => name.startsWith("_data/")));
    assert.ok(!names.some((name) => name.startsWith("web/")));
    // The page is the game's: title, language, icon and words in the HTML.
    const page = (await zipFile(String(result.zip), "index.html")).toString("utf8");
    assert.match(page, /<title>Fixture<\/title>/u);
    assert.match(page, /<html lang="en">/u);
    assert.match(page, /<link rel="icon" href="\.\/icon\.png">/u);
    assert.match(page, />Play</u);
    assert.doesNotMatch(page, /\{\{/u);
    assert.ok(names.includes("icon.png"));
    const manifest = JSON.parse(await readFile(join(output, "web-export.json"), "utf8")) as
      {text: {start: string}; shell: string[]};
    assert.equal(manifest.text.start, "Play");
    assert.ok(manifest.shell.includes("icon.png"), "the service worker keeps the icon offline");
    // --from: the same folder checked and zipped again without building.
    const again = publish(["web", "--project", value.project, "--from", output, "--zip", join(value.root, "upload.zip")]);
    assert.equal(again.status, 0, again.stdout);
    assert.equal(again.result!.built, false);
    assert.ok((await stat(join(value.root, "upload.zip"))).size > 0);
    // A notice taken out of the folder stops the publish.
    await rm(join(output, "Notices", "license.txt"));
    const missing = publish(["web", "--project", value.project, "--from", output, "--no-zip"]);
    assert.equal(missing.status, 1);
    assert.match(missing.stdout, /PXCLI1827[\s\S]*Notices\/license\.txt/u);
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("publish web --json keeps stdout to its one result while the Packager reports progress", async () => {
  // Packing for the web (no --web-package): the Packager's own records must
  // become progress on stderr, not lines before the result on stdout.
  const value = await fixture();
  try {
    const game = join(value.root, "packed-game");
    const id = "11111111-1111-4111-8111-111111111111";
    const files: Record<string, unknown> = {
      "project.pxproject": {format: "PrismatiXProject", schemaRevision: 1, id: "fixture", name: "Fixture",
        version: "1.2.3", contentVersion: "chapter-1", saveVersion: 1, resolution: {width: 1280, height: 720},
        entry: {story: "main", ui: "title"}, defaultLocale: "en", supportedLocales: ["en"],
        storyIndex: "Story/story.pxindex", gameCatalog: "Content/game.pxgame", extensions: [],
        uiEntryPoints: {title: "Content/UI/Title.pxui"}, assets: []},
      "Story/story.pxindex": {format: "PrismatiXStoryIndex", schemaRevision: 1, id: "main", entryScene: "main",
        chapters: [{id: "chapter", title: "Chapter", scenes: ["main"]}],
        scenes: [{id: "main", sources: {en: "Story/main.pxstory"}}]},
      "Content/game.pxgame": {format: "PrismatiXGame", schemaRevision: 1, variables: [], gallery: [], unlockables: []},
      "Content/UI/Title.pxui": {format: "PrismatiXUIScene", schemaRevision: 1, id, revision: 1, name: "Title",
        width: 1280, height: 720, rootId: id, nodes: [{id, parentId: null, order: 0, kind: "control",
          runtimeType: "Control", name: "Root", visible: true, locked: false,
          layout: {mode: "free", x: 0, y: 0, width: 1280, height: 720, anchorX: 0, anchorY: 0, anchorRight: 0,
            anchorBottom: 0, pivotX: 0, pivotY: 0, margin: 0, alignment: "start", sizeRule: "fixed"},
          runtimeProperties: {}, bindings: {}}], theme: [],
        behaviorGraph: {nodes: [], links: [], groups: []}, behaviorTriggers: [], visualStateGroups: []},
      "Content/Localization/en.json": {format: "PrismatiXLocale", schemaRevision: 1, locale: "en", strings: {}},
    };
    for (const [path, content] of Object.entries(files)) {
      await mkdir(join(game, path, ".."), {recursive: true});
      await writeFile(join(game, path), JSON.stringify(content));
    }
    await writeFile(join(game, "Story/main.pxstory"), "Hello.\n[end]\n");
    // A stand-in Packager: progress records on stdout, as the native one
    // writes them, then the fixture distribution as its output.
    const packager = join(value.root, "mock-packager.mjs");
    await writeFile(packager, `
      import {cp, readFile} from "node:fs/promises";
      const [flag, path] = process.argv.slice(2);
      if (flag !== "--request") process.exit(43);
      const request = JSON.parse(await readFile(path, "utf8"));
      const line = (value) => process.stdout.write(JSON.stringify({protocolVersion: 1, requestId: request.requestId, ...value}) + "\\n");
      line({event: "progress", phase: "validate", current: 0, total: 1, message: "Validating package request"});
      await cp(${JSON.stringify(value.distribution)}, request.outputDir, {recursive: true});
      line({event: "progress", phase: "validate", current: 1, total: 1, message: "Checked package inputs"});
      line({event: "completed"});
    `);
    const player = join(value.root, process.platform === "win32" ? "Player.exe" : "Player");
    await writeFile(player, "fixture", {mode: 0o755});
    const run = publish(["web", "--project", join(game, "project.pxproject"), "--web-player", value.player,
      "--packager", packager, "--player", player, "--output", join(value.root, "web"), "--no-zip"]);
    assert.equal(run.status, 0, run.stdout);
    assert.ok(run.result !== undefined, `stdout is one JSON object: ${run.stdout}`);
    assert.equal(run.result.target, "web");
    assert.ok(run.records.some((record) => record.code === "PXCLI1210" && record.phase === "validate"), run.stdout);
    assert.ok(!run.records.some((record) => "requestId" in record), "Packager records are passed on as progress");
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("the web page speaks the game's language", async () => {
  for (const [locale, start] of [["zh-TW", "開始遊玩"], ["zh-CN", "开始游戏"], ["ja", "プレイ"], ["fr", "Play"]] as const) {
    const value = await fixture({locale});
    try {
      const run = publish(["web", ...value.build, "--no-zip"]);
      assert.equal(run.status, 0, run.stdout);
      const page = await readFile(join(value.project, "dist", "web", "index.html"), "utf8");
      assert.match(page, new RegExp(`<html lang="${locale}">`, "u"));
      assert.ok(page.includes(`>${start}<`), `${locale}: ${start}`);
      assert.equal(webShellText(locale).text.start, start);
    } finally { await rm(value.root, {recursive: true, force: true}); }
  }
});

test("itch.io's HTML5 limits are checked before an upload, naming what is too big", async () => {
  const value = await fixture({entries: [{uri: "Content/Images/huge.png", size: 300 * 1024 * 1024}]});
  try {
    assert.equal(publish(["web", ...value.build, "--no-zip"]).status, 0);
    const output = join(value.project, "dist", "web");
    const fits = await checkWebHosting(output);
    assert.equal(fits.hosts.itch.ok, true);
    const tight = await checkWebHosting(output, {files: 5, totalBytes: 1024 * 1024, fileBytes: 512 * 1024});
    assert.equal(tight.hosts.itch.ok, false);
    const messages = tight.hosts.itch.problems.map((problem) => problem.message).join("\n");
    assert.match(messages, /files; itch\.io takes at most 5/u);
    assert.match(messages, /itch\.io takes at most 1\.0 MiB[\s\S]*Content\/Images\/huge\.png 300\.0 MiB/u);
    assert.match(messages, /_data\/[0-9a-f]{64} is 1\.0 MiB; itch\.io takes no single file over 0\.5 MiB/u);
    assert.ok(tight.hosts.itch.problems.every((problem) => problem.code === "PXCLI1825" && problem.hint.length > 0));
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("publish web --serve serves the exact folder, with its _headers or as GitHub Pages does", async () => {
  const value = await fixture();
  try {
    assert.equal(publish(["web", ...value.build, "--no-zip"]).status, 0);
    const output = join(value.project, "dist", "web");
    for (const plain of [false, true]) {
      const child = spawn(process.execPath, [cli, "publish", "web", "--project", value.project, "--from", output,
        "--no-zip", "--serve", "--port", "0", ...(plain ? ["--no-headers"] : []), "--json"], {stdio: ["ignore", "pipe", "pipe"]});
      try {
        const url = await new Promise<string>((accept, reject) => {
          let buffer = "";
          child.stderr.setEncoding("utf8").on("data", (chunk: string) => {
            buffer += chunk;
            const record = buffer.split(/\r?\n/u).filter((line) => line.startsWith("{"))
              .map((line) => JSON.parse(line) as Record<string, unknown>).find((entry) => entry.phase === "serve");
            if (record !== undefined) accept(String(record.url));
          });
          child.once("exit", () => reject(new Error(`publish web --serve exited: ${buffer}`)));
        });
        assert.match(url, /^http:\/\/127\.0\.0\.1:\d+\/$/u);
        const page = await fetch(url);
        assert.equal(page.status, 200);
        assert.match(await page.text(), /<title>Fixture<\/title>/u);
        assert.equal(page.headers.get("cross-origin-opener-policy"), plain ? null : "same-origin");
        const manifest = await (await fetch(new URL("web-export.json", url))).json() as {files: {chunks: {url: string}[]}[]};
        const chunk = await fetch(new URL(manifest.files[0]!.chunks[0]!.url, url));
        assert.equal(chunk.status, 200);
        assert.equal(chunk.headers.get("cache-control"), plain ? null : "public, max-age=31536000, immutable");
        assert.equal((await fetch(new URL("_headers", url))).status, 404);
        assert.equal((await fetch(new URL("../outside", url))).status, 404);
      } finally {
        child.kill();
        await new Promise((accept) => child.exitCode !== null ? accept(undefined) : child.once("exit", accept));
      }
    }
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("publish itch uploads with butler, reports its progress and never reads an API key", async () => {
  const value = await fixture();
  try {
    const butler = await standInButler(value.root, "upload");
    const target = ["--target", "owen/fixture-game:html5"];
    // --dry-run: the build, the checks and the command, without butler.
    const dry = publish(["itch", ...value.build, ...target, "--butler", butler.path, "--dry-run"], butler.env);
    assert.equal(dry.status, 0, dry.stdout);
    const plan = dry.result!;
    assert.equal(plan.dryRun, true);
    assert.equal(plan.source, join(value.project, "dist", "web"));
    assert.equal(plan.userVersion, "1.2.3");
    assert.deepEqual(plan.command, [butler.path, "push", "--json", join(value.project, "dist", "web"),
      "owen/fixture-game:html5", "--userversion", "1.2.3"]);
    assert.equal((plan.butler as {found: boolean}).found, true);
    assert.equal(await readFile(butler.calls, "utf8").catch(() => ""), "", "a dry run starts no butler");

    const pushed = publish(["itch", ...value.build, ...target, "--butler", butler.path],
      {...butler.env, BUTLER_API_KEY: "butler's own secret"});
    assert.equal(pushed.status, 0, pushed.stdout);
    assert.equal(pushed.result!.published, true);
    assert.equal(pushed.result!.build, 42);
    assert.equal(pushed.result!.page, "https://owen.itch.io/fixture-game");
    const uploads = pushed.records.filter((record) => record.phase === "itch-upload");
    assert.ok(uploads.length >= 2, JSON.stringify(pushed.records));
    assert.equal(uploads.at(-1)?.done, true);
    assert.equal(uploads.at(-1)?.current, uploads.at(-1)?.total);
    // butler's progress (at most ten records a second): bytes of the total, speed and time left.
    assert.ok(uploads.some((record) => typeof record.progress === "number" && record.bytesPerSecond === 1048576 &&
      record.etaSeconds === 3 && record.current === Math.round(Number(record.progress) * Number(record.total))),
    JSON.stringify(uploads));
    assert.ok(pushed.records.some((record) => record.phase === "itch-butler" &&
      /processing/u.test(String(record.message))));
    const calls = (await readFile(butler.calls, "utf8")).trim().split("\n").map((line) =>
      JSON.parse(line) as {args: string[]; apiKey: string | null});
    assert.equal(calls.length, 1);
    assert.deepEqual(calls[0]!.args, ["push", "--json", join(value.project, "dist", "web"), "owen/fixture-game:html5",
      "--userversion", "1.2.3"]);
    // butler's own login reaches butler, untouched; the CLI never asks for one.
    assert.equal(calls[0]!.apiKey, "butler's own secret");
    assert.doesNotMatch(pushed.stdout, /butler's own secret/u);
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("publish itch says what is wrong: no butler, no login, a failed upload, a bad target, no desktop build", async () => {
  const value = await fixture();
  try {
    const target = ["--target", "owen/fixture-game:html5"];
    const absent = publish(["itch", ...value.build, ...target, "--butler", join(value.root, `no-butler${exe}`)],
      {PATH: ""});
    assert.equal(absent.status, 1);
    assert.match(absent.stdout, /PXCLI1841/u);
    const missing = absent.result!.butler as {found: boolean; install: string};
    assert.equal(missing.found, false);
    assert.match(missing.install, /https:\/\/itch\.io\/docs\/butler/u);
    // Not on PATH either: a dry run still says what it would do, and that butler is missing.
    const noPath = publish(["itch", ...value.build, ...target, "--dry-run"], {PATH: "", PRISMATIX_BUTLER: ""});
    assert.equal(noPath.status, 0, noPath.stdout);
    assert.equal((noPath.result!.butler as {found: boolean}).found, false);
    assert.ok(noPath.records.some((record) => record.code === "PXCLI1841" && record.severity === "warning"));

    const login = await standInButler(join(value.root, "login"), "login");
    const loggedOut = publish(["itch", ...value.build, ...target, "--butler", login.path], login.env);
    assert.equal(loggedOut.status, 1);
    assert.match(loggedOut.stdout, /PXCLI1845[\s\S]*butler login/u);
    const failing = await standInButler(join(value.root, "fail"), "fail");
    const failed = publish(["itch", ...value.build, ...target, "--butler", failing.path], failing.env);
    assert.equal(failed.status, 1);
    assert.match(failed.stdout, /PXCLI1844[\s\S]*invalid target/u);

    const bad = publish(["itch", "--project", value.project, "--target", "owen/Fixture Game", "--dry-run"]);
    assert.equal(bad.status, 1);
    assert.match(bad.stdout, /PXCLI1842/u);
    assert.throws(() => parseItchTarget("owen/game:android"), /does not say what it carries/u);
    assert.equal(parseItchTarget("owen/game:windows-beta").kind, "windows");
    assert.equal(parseItchTarget("owen/game:osx").kind, "mac");
    assert.equal(parseItchTarget("owen/game:web").kind, "html5");

    // Desktop channels upload what pack wrote; none yet, then one, then two.
    const windows = ["itch", "--project", value.project, "--target", "owen/fixture-game:windows", "--dry-run"];
    const none = publish(windows);
    assert.equal(none.status, 1);
    assert.match(none.stdout, /PXCLI1843[\s\S]*pack --platform win32-x64/u);
    for (const platform of ["win32-x64", "win32-arm64"]) {
      await mkdir(join(value.project, "dist", platform), {recursive: true});
      await writeFile(join(value.project, "dist", platform, ".prismatix-output.json"), "{}");
      await writeFile(join(value.project, "dist", platform, "Fixture.exe"), "game");
      if (platform === "win32-x64") {
        const one = publish(windows);
        assert.equal(one.status, 0, one.stdout);
        assert.equal(one.result!.source, join(value.project, "dist", "win32-x64"));
        assert.equal(one.result!.platform, "win32-x64");
      }
    }
    const two = publish(windows);
    assert.equal(two.status, 1);
    assert.match(two.stdout, /PXCLI1843[\s\S]*--platform/u);
    const picked = publish([...windows, "--platform", "win32-arm64"]);
    assert.equal(picked.status, 0, picked.stdout);
    assert.equal(picked.result!.source, join(value.project, "dist", "win32-arm64"));
    // A Linux build packed on Windows goes up as a .zip keeping executables executable.
    await mkdir(join(value.project, "dist", "linux-x64"), {recursive: true});
    await writeFile(join(value.project, "dist", "linux-x64", ".prismatix-output.json"), "{}");
    await writeFile(join(value.project, "dist", "linux-x64", "Fixture"), Buffer.from([0x7f, 0x45, 0x4c, 0x46, 2, 1]));
    const linux = publish(["itch", "--project", value.project, "--target", "owen/fixture-game:linux", "--dry-run"]);
    assert.equal(linux.status, 0, linux.stdout);
    if (process.platform === "win32") {
      assert.match(String(linux.result!.source), /linux-x64\.zip$/u);
      assert.ok(linux.records.some((record) => record.phase === "itch-archive" && record.executables === 1));
    } else assert.equal(linux.result!.source, join(value.project, "dist", "linux-x64"));
  } finally { await rm(value.root, {recursive: true, force: true}); }
});

test("publish refuses options of the other subcommand", () => {
  const wrong = publish(["web", "--target", "owen/game:html5"]);
  assert.equal(wrong.status, 2, wrong.stdout);
  assert.match(wrong.stdout, /--target only applies to publish itch/u);
  const needs = publish(["itch"]);
  assert.notEqual(needs.status, 0);
  assert.match(needs.stdout, /needs --target/u);
  assert.match(basename(cli), /cli\.js$/u);
});
