// `prismatix publish web` (docs/publishing.md): the web version checked,
// zipped and served as a host serves it. No network: the Web Player and the
// distribution are fixtures.

import assert from "node:assert/strict";
import {spawn, spawnSync} from "node:child_process";
import {createServer, type Server} from "node:http";
import {mkdir, mkdtemp, readFile, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";
import {inflateRawSync} from "node:zlib";
import {checkWebHosting} from "../src/web-publish.js";
import {excludedPortRanges, explainPortProblem, listen, listenWithFallback} from "../src/web-serve.js";
import {webShellText} from "../src/web-shell-text.js";
import {writeDistribution, writePlayer} from "./web-fixture.js";

const cli = resolve("dist/src/cli.js");

interface Run {status: number | null; stdout: string; records: Record<string, unknown>[]; result?: Record<string, unknown>}

function publish(args: readonly string[]): Run {
  const result = spawnSync(process.execPath, [cli, "publish", ...args, "--json"],
    {encoding: "utf8", timeout: 120_000});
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

test("--serve falls back to a free port on any bind failure, unless --port chose the port", async () => {
  const refused = (code: string) => async (server: Server, port: number): Promise<string> => {
    if (port !== 0) throw Object.assign(new Error(`listen ${code}: 127.0.0.1:${port}`), {code});
    return listen(server, port);
  };
  // EACCES is what Windows answers for a port in an excluded range (netsh int ipv4 show excludedportrange).
  for (const code of ["EACCES", "EADDRINUSE", "EADDRNOTAVAIL", "EPERM"]) {
    const moved = await listenWithFallback(() => createServer(), 8080, false, refused(code));
    assert.ok(moved.ok, code);
    try {
      assert.match(moved.url, /^http:\/\/127\.0\.0\.1:\d+\/$/u);
      assert.equal(moved.fallbackFrom?.port, 8080);
      assert.match(moved.fallbackFrom!.problem, /:8080|port 8080/u);
    } finally { moved.server.close(); }
    const chosen = await listenWithFallback(() => createServer(), 8080, true, refused(code));
    assert.equal(chosen.ok, false, code);
    assert.match(chosen.ok ? "" : chosen.problem, /:8080|port 8080/u);
  }
  const reserved = await listenWithFallback(() => createServer(), 8080, true, refused("EACCES"));
  assert.match(reserved.ok ? "" : reserved.problem, /Windows reserves|reserved by Windows|in use by another program/u);
  // EACCES on Windows: a program answering there holds the port; else the excluded ranges say it is reserved.
  const denied = Object.assign(new Error("listen EACCES"), {code: "EACCES"});
  const table = "Start Port    End Port\n----------    --------\n      5357        5357\n     49680       49779\n";
  assert.equal(await explainPortProblem(8080, denied, {answers: async () => true, excluded: async () => table}),
    "port 8080 is in use by another program");
  assert.match(await explainPortProblem(49700, denied, {answers: async () => false, excluded: async () => table}),
    /^port 49700 is reserved by Windows \(excluded range 49680-49779/u);
  assert.match(await explainPortProblem(8080, denied, {answers: async () => false, excluded: async () => table}),
    /may not be used here/u);
  assert.deepEqual(excludedPortRanges(table), [[5357, 5357], [49680, 49779]]);

  // Through the command: a chosen port that is taken fails with PXCLI1828 instead of moving.
  const value = await fixture();
  const blocker = createServer();
  try {
    assert.equal(publish(["web", ...value.build, "--no-zip"]).status, 0);
    const taken = Number(new URL(await listen(blocker, 0)).port);
    const run = publish(["web", "--project", value.project, "--from", join(value.project, "dist", "web"), "--no-zip",
      "--serve", "--port", String(taken)]);
    assert.equal(run.status, 1, run.stdout);
    const failure = run.records.find((record) => record.code === "PXCLI1828");
    assert.ok(failure, run.stdout);
    assert.match(String(failure.message), new RegExp(`port ${taken} is in use by another program`, "u"));
    assert.match(String(failure.hint), /--port/u);
  } finally {
    blocker.close();
    await rm(value.root, {recursive: true, force: true});
  }
});

test("publish has no upload: the author uploads the web version", () => {
  const itch = publish(["itch", "--target", "owen/game:html5"]);
  assert.notEqual(itch.status, 0, itch.stdout);
  assert.doesNotMatch(itch.stdout, /butler/u);
  const option = publish(["web", "--butler", "butler"]);
  assert.notEqual(option.status, 0, option.stdout);
});
