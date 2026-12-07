import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {createHash} from "node:crypto";
import {mkdtemp, mkdir, readFile, readdir, realpath, rm, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";
import {ENGINE_VERSION, formatStory} from "@prisx/prismatix-authoring-sdk";
import {createProgressRecord} from "../src/commands/create.js";
import {createStarter, type CreateStep, detectPackageManager, repairLocalLinks, shippedTools} from "../src/starter.js";
import {hostPlatform} from "../src/platform-runtime.js";
const packageRoot = fileURLToPath(new URL("../../", import.meta.url));

const prepared = async (directory: string): Promise<void> => {
  const pkg = JSON.parse(await readFile(join(directory, "package.json"), "utf8"));
  assert.equal(pkg.devDependencies["@prisx/prismatix-cli"], ENGINE_VERSION);
  assert.equal(pkg.devDependencies["@prisx/prismatix-authoring-sdk"], ENGINE_VERSION);
  assert.equal(pkg.devDependencies["@prisx/prismatix-runtime"], ENGINE_VERSION);
  await writeFile(join(directory, "package-lock.json"), JSON.stringify({lockfileVersion: 3}));
  await mkdir(join(directory, "node_modules", "@prisx"), {recursive: true});
  await symlink(packageRoot, join(directory, "node_modules", "@prisx", "prismatix-cli"), process.platform === "win32" ? "junction" : "dir");
};

test("create --placeholder-art stages a story with the built-in placeholder art", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-placeholder-"));
  try {
    const target = join(root, "還沒有圖");
    const result = await createStarter(target, {name: "還沒有圖", placeholderArt: true, install: prepared,
      toolSource: "registry", height: 1080, width: 1920});
    const manifest = JSON.parse(await readFile(result.project, "utf8")) as {characters: {alias: string; displayName: string}[]};
    assert.deepEqual(manifest.characters.map(({alias, displayName}) => [alias, displayName]),
      [["mannequin_a", "人偶甲"], ["mannequin_b", "人偶乙"]]);
    for (const file of ["Assets/Placeholders/Backgrounds/room.png", "Assets/Placeholders/Backgrounds/street.png",
      "Assets/Placeholders/Backgrounds/sky.png", "Assets/Placeholders/Characters/mannequin_b/angry.png"])
      assert.deepEqual(await readFile(join(target, file)), await readFile(join(packageRoot, "templates/placeholder", file)));
    // No sample art comes along, and the provenance says what the placeholders are.
    await assert.rejects(readFile(join(target, "Assets/Backgrounds/street.jpg")));
    assert.match(await readFile(join(target, "ASSET_PROVENANCE.md"), "utf8"), /CC0 1\.0/u);
    const story = await readFile(join(target, "Story/main.pxstory"), "utf8");
    assert.match(story, /\[show 人偶甲 neutral\]/u);
    const built = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(built.status, 0, built.stdout + built.stderr);
    // Every placeholder is staged, so a fresh project has nothing to warn about (PXBUILD1140 unused file).
    assert.doesNotMatch(built.stdout + built.stderr, /PXBUILD1140/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("create --locale ja-JP: Noto Sans JP, a Japanese sample and title menu, and every character has a glyph", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-ja-"));
  try {
    const target = join(root, "雨上がり");
    await createStarter(target, {name: "雨上がりの帰り道", locale: "ja-JP", install: prepared, toolSource: "registry"});
    const localeFile = JSON.parse(await readFile(join(target, "Content/Localization/ja-JP.json"), "utf8")) as {fontChain: string[]};
    assert.deepEqual(localeFile.fontChain, ["Content/Fonts/NotoSansJP-VF.ttf"]);
    await assert.rejects(readFile(join(target, "Content/Fonts/NotoSansTC-VF.ttf")), "only the language's own font is copied");
    assert.match(await readFile(join(target, "Story/main.pxstory"), "utf8"), /\*はじまり/u);
    assert.match(await readFile(join(target, "Content/UI/Title.tsx"), "utf8"), /はじめから/u);
    const checked = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(checked.status, 0, checked.stdout + checked.stderr);
    // The release refused this before (PXPKG1268: 帰 and Chinese sample text in a Chinese font).
    assert.doesNotMatch(checked.stdout + checked.stderr, /PXCLI1060/u);
    // The title menu follows the player's language: each label is bound to
    // the Player's words for it (a game made in Japanese, played in English,
    // shows English), the Japanese written only until they load.
    const out = join(root, "artifact");
    const built = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "build", target, "--artifact-only",
      "--output", out], {encoding: "utf8"});
    assert.equal(built.status, 0, built.stdout + built.stderr);
    const files = (await readdir(out, {recursive: true})).map(String).filter((name) => /Title.*\.pxui$/u.test(name));
    assert.ok(files.length > 0, "the title screen is compiled");
    const title = await readFile(join(out, files[0]!), "utf8");
    for (const key of ["title.start", "title.continue", "title.load", "title.settings", "title.quit", "licenses.title"])
      assert.match(title, new RegExp(`"stockText\\.${key.replace(".", "\\.")}"`, "u"), key);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("the stock fonts are the recorded upstream bytes, with the OFL beside them; Korean gets Noto Sans KR", async () => {
  const folder = join(packageRoot, "templates/fonts");
  const provenance = JSON.parse(await readFile(join(folder, "PROVENANCE.json"), "utf8")) as
    {version: string; licenseFile: string; files: {file: string; url: string; bytes: number; sha256: string}[]};
  assert.equal(provenance.version, "2.004");
  const fonts = (await readdir(folder)).filter((name) => name.endsWith(".ttf")).sort();
  assert.deepEqual(provenance.files.map((entry) => entry.file).sort(), fonts, "every font is recorded and every record is a font");
  for (const entry of provenance.files) {
    const bytes = await readFile(join(folder, entry.file));
    assert.equal(bytes.length, entry.bytes, entry.file);
    assert.equal(createHash("sha256").update(bytes).digest("hex"), entry.sha256, entry.file);
    assert.match(entry.url, /^https:\/\/github\.com\/notofonts\/noto-cjk\/raw\/Sans2\.004\//u);
  }
  const license = await readFile(join(folder, provenance.licenseFile), "utf8");
  assert.match(license, /SIL Open Font License,\s+Version 1\.1/u);
  assert.match(license, /Copyright © 2014-2021 Adobe/u);
  assert.equal(await readFile(join(packageRoot, "templates/minimal/Content/Fonts/OFL-1.1.txt"), "utf8"), license);
  const {stockFontFor} = await import("../src/locale-fonts.js");
  assert.equal(stockFontFor("ko-KR")?.file, "NotoSansKR-VF.ttf");
  assert.equal(stockFontFor("ko")?.file, "NotoSansKR-VF.ttf");
  assert.equal(stockFontFor("zh-Hant-HK")?.file, "NotoSansTC-VF.ttf");
});

test("add fonts gives a stock font its own asset id when an older font holds the stock one", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-fonts-ids-"));
  try {
    await mkdir(join(root, "Content", "Localization"), {recursive: true});
    await writeFile(join(root, "prismatix.json"), JSON.stringify({name: "x", id: "x", defaultLocale: "zh-TW",
      assets: [{id: "30000000-0000-4000-8000-000000000001", name: "Old", kind: "font", source: "Content/Fonts/Old.ttf"}]}));
    await writeFile(join(root, "Content", "Localization", "zh-TW.json"), JSON.stringify({fontChain: []}));
    const {ensureLocaleFonts} = await import("../src/locale-fonts.js");
    await ensureLocaleFonts(root, ["zh-TW"]);
    const assets = (JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as {assets: {id: string; source: string}[]}).assets;
    const ids = assets.map((asset) => asset.id);
    assert.equal(new Set(ids).size, ids.length, JSON.stringify(assets));
    assert.ok(assets.some((asset) => asset.source === "Content/Fonts/NotoSansTC-VF.ttf"));
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("create --locale ko-KR: Noto Sans KR leads the Korean font chain", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-ko-"));
  try {
    const target = join(root, "비 온 뒤");
    await createStarter(target, {name: "비 온 뒤", locale: "ko-KR", install: prepared, toolSource: "registry"});
    const localeFile = JSON.parse(await readFile(join(target, "Content/Localization/ko-KR.json"), "utf8")) as {fontChain: string[]};
    assert.deepEqual(localeFile.fontChain, ["Content/Fonts/NotoSansKR-VF.ttf"]);
    assert.deepEqual(await readFile(join(target, "Content/Fonts/NotoSansKR-VF.ttf")),
      await readFile(join(packageRoot, "templates/fonts/NotoSansKR-VF.ttf")));
    assert.match(await readFile(join(target, "ASSET_PROVENANCE.md"), "utf8"), /NotoSansKR-VF\.ttf/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("starter prepares a compilable branch story and preserves binary font/image bytes", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-"));
  try {
    const target = join(root, "繁中 story");
    const result = await createStarter(target, {name: 'My "story"', install: prepared, toolSource: "registry"});
    assert.equal(result.project, join(target, "prismatix.json"));
    const manifest = JSON.parse(await readFile(result.project, "utf8"));
    assert.equal(manifest.name, 'My "story"');
    assert.equal(manifest.defaultLocale, "zh-TW");
    for (const file of ["Assets/Backgrounds/street.jpg",
      "Assets/Characters/shirone/normal.png", "Assets/Characters/koharu/normal.png"]) {
      const actual = await readFile(join(target, file));
      const expected = await readFile(join(packageRoot, "templates/minimal", file));
      assert.deepEqual(actual, expected);
    }
    // zh-TW gets Noto Sans TC (variable: its Regular for text, its Bold for names and buttons), first in its fontChain.
    const font = await readFile(join(target, "Content/Fonts/NotoSansTC-VF.ttf"));
    assert.equal(createHash("sha256").update(font).digest("hex"), "ac091cc8cd19e848202afc8fe6d3809b4526c8fdbdb4be82da20c4f785949591");
    const localeFile = JSON.parse(await readFile(join(target, "Content/Localization/zh-TW.json"), "utf8")) as {fontChain: string[]};
    assert.deepEqual(localeFile.fontChain, ["Content/Fonts/NotoSansTC-VF.ttf"]);
    const built = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(built.status, 0, built.stdout + built.stderr);
    const storyPath = join(target, "Story/main.pxstory");
    const story = await readFile(storyPath, "utf8");
    const identities = JSON.parse(await readFile(`${storyPath}.pxids.json`, "utf8"));
    assert.match(story, /^; @prismatix-ids\r?\n/u);
    assert.doesNotMatch(story, /\[id\s/u);
    // The starter shows the shortest forms: storyAssets names, a choice
    // whose options carry their branch, one long branch as a label, and
    // positional jump targets; names are Chinese, like the story.
    assert.match(story, /\[bg street duration=1s\]/u);
    assert.match(story, /\[choice\]\r?\n- 在樹蔭下歇一會兒\r?\n {2}\[bg street /u);
    assert.match(story, /\r?\n- 去轉角的麵包店 -> 麵包店\r?\n/u);
    assert.match(story, /\[choice\]\r?\n- 好啊\r?\n {2}@小春 /u);
    assert.match(story, /\[jump 回家路上\]/u);
    assert.match(story, /\[var 買了麵包=false\]/u);
    // No developer notes in English in the author's Story; the identity marker stays.
    assert.doesNotMatch(story, /Edit dialogue|Preview update|save IDs/u);
    assert.equal(formatStory(story), story, "the starter is laid out as prismatix format writes it");
    // Its two characters have one expression each, and the story names no other.
    assert.match(story, /\[show 白音 normal\][\s\S]*\[show 小春 normal\]/u);
    assert.doesNotMatch(story, /\[show [^\s\]]+ (?!normal )[^\s\]]+ /u);
    assert.equal(identities.format, "PrismatiXStoryIdentityMap");
    assert.ok(identities.entries.length > 5);
    await writeFile(storyPath, story.replace("啊，你來了。我是白音，在這附近的宅邸做女僕。",
      "啊，你來了。我是白音。故事從這裡開始。"), "utf8");
    const revised = spawnSync(process.execPath,
      [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(revised.status, 0, revised.stdout + revised.stderr);
    const rewritten = spawnSync(process.execPath,
      [join(packageRoot, "dist/src/cli.js"), "ids", target, "--sync", "--write"], {encoding: "utf8"});
    assert.equal(rewritten.status, 0, rewritten.stdout + rewritten.stderr);
    await writeFile(storyPath, (await readFile(storyPath, "utf8")).replace(
      "故事從這裡開始。", "故事從這裡開始。\n這是新增的一句。"), "utf8");
    // A beginner's new line is only a warning while writing...
    const unsynced = spawnSync(process.execPath,
      [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(unsynced.status, 0, unsynced.stdout + unsynced.stderr);
    assert.match(unsynced.stderr, /warning PXSTORY1405/u);
    assert.match(unsynced.stderr, /prismatix ids --sync --write/u);
    // ...but anything that ships still needs every save ID written.
    const shipped = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "build", target,
      "--artifact-only", "--output", join(target, ".prismatix", "strict-artifact")], {encoding: "utf8"});
    assert.equal(shipped.status, 1, shipped.stdout + shipped.stderr);
    assert.match(shipped.stderr, /error PXSTORY1405/u);
    const synced = spawnSync(process.execPath,
      [join(packageRoot, "dist/src/cli.js"), "ids", target, "--sync", "--write"], {encoding: "utf8"});
    assert.equal(synced.status, 0, synced.stdout + synced.stderr);
    const expanded = spawnSync(process.execPath,
      [join(packageRoot, "dist/src/cli.js"), "validate", target], {encoding: "utf8"});
    assert.equal(expanded.status, 0, expanded.stdout + expanded.stderr);
    assert.ok(await readFile(join(target, "package-lock.json"), "utf8"));
    const ignored = await readFile(join(target, ".gitignore"), "utf8");
    assert.match(ignored, /node_modules\//u);
    // PrismatiX Studio keeps deleted assets and temporary files there.
    assert.match(ignored, /^\.prismatix-studio\/$/mu);
    assert.deepEqual(await readdir(root), ["繁中 story"]);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("create reports its steps in order: template copied, install started, install finished", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-steps-"));
  try {
    const steps: CreateStep[] = [];
    let copiedBeforeInstall = false;
    await createStarter(join(root, "game"), {name: "Steps", packageManager: "npm", toolSource: "registry",
      onStep: (step) => steps.push(step),
      install: async (directory) => {
        copiedBeforeInstall = steps.map((step) => step.step).join() === "template-copied,install-started";
        await prepared(directory);
      }});
    assert.ok(copiedBeforeInstall, "the template is copied and the install announced before the install runs");
    assert.deepEqual(steps, [{step: "template-copied"}, {step: "install-started", packageManager: "npm"},
      {step: "install-finished", packageManager: "npm"}]);
    // As `create --json` writes them (docs/cli.md, Progress records).
    assert.deepEqual(steps.map(createProgressRecord).map(({phase, done, packageManager, code, event}) =>
      ({phase, done, packageManager, code, event})), [
      {phase: "create-template", done: true, packageManager: undefined, code: "PXCLI1505", event: "progress"},
      {phase: "create-install", done: false, packageManager: "npm", code: "PXCLI1505", event: "progress"},
      {phase: "create-install", done: true, packageManager: "npm", code: "PXCLI1505", event: "progress"}]);
    // A failed install reports no finish.
    const failed: CreateStep[] = [];
    await assert.rejects(createStarter(join(root, "other"), {packageManager: "npm", toolSource: "registry",
      onStep: (step) => failed.push(step), install: async () => { throw new Error("registry unavailable"); }}));
    assert.deepEqual(failed.map((step) => step.step), ["template-copied", "install-started"]);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("failed preparation leaves an existing empty destination intact and removes only staging", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-fail-"));
  try {
    const target = join(root, "game");
    await mkdir(target);
    await assert.rejects(createStarter(target, {install: async () => { throw new Error("registry unavailable"); }}), /registry unavailable/u);
    assert.deepEqual(await readdir(target), []);
    assert.deepEqual(await readdir(root), ["game"]);
    await writeFile(join(target, "author.txt"), "keep me");
    await assert.rejects(createStarter(target, {install: prepared}), /empty directory/u);
    assert.equal(await readFile(join(target, "author.txt"), "utf8"), "keep me");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a file appearing at destination during install is never removed", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-race-"));
  try {
    const target = join(root, "game");
    await mkdir(target);
    await assert.rejects(createStarter(target, {install: async () => {
      await writeFile(join(target, "author.txt"), "concurrent edit");
    }}), /empty directory/u);
    assert.equal(await readFile(join(target, "author.txt"), "utf8"), "concurrent edit");
    assert.deepEqual(await readdir(root), ["game"]);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("create detects the package manager that launched it", () => {
  assert.equal(detectPackageManager({npm_config_user_agent: "pnpm/10.6.5 npm/? node/v24.2.0 win32 x64"}), "pnpm");
  assert.equal(detectPackageManager({npm_config_user_agent: "npm/11.3.0 node/v24.2.0 win32 x64 workspaces/false"}), "npm");
  assert.equal(detectPackageManager({}), "npm");
  // A global shim has no launcher: pnpm, the documented tool, when it is installed.
  assert.equal(detectPackageManager({}, true), "pnpm");
  assert.equal(detectPackageManager({npm_config_user_agent: "npm/11.3.0 node/v24.2.0 win32 x64"}, true), "npm");
  assert.equal(detectPackageManager({npm_config_user_agent: "yarn/1.22.22 npm/? node/v24.2.0 win32 x64"}, true), "pnpm");
});

test("checkout tools link with file: for npm and link: for pnpm", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-links-"));
  try {
    const pins: Record<string, Record<string, string>> = {};
    for (const manager of ["npm", "pnpm"] as const) {
      await createStarter(join(root, manager), {packageManager: manager, toolSource: "checkout",
        install: async (directory) => {
          pins[manager] = JSON.parse(await readFile(join(directory, "package.json"), "utf8")).devDependencies;
        }});
    }
    const checkout = (name: string) => resolve(packageRoot, "..", name).split("\\").join("/");
    const runtime = resolve(packageRoot, "..", "..", "runtime-sdk").split("\\").join("/");
    assert.deepEqual(pins.npm, {"@prisx/prismatix-cli": `file:${checkout("cli")}`,
      "@prisx/prismatix-authoring-sdk": `file:${checkout("authoring-sdk")}`, "@prisx/prismatix-runtime": `file:${runtime}`});
    assert.deepEqual(pins.pnpm, {"@prisx/prismatix-cli": `link:${checkout("cli")}`,
      "@prisx/prismatix-authoring-sdk": `link:${checkout("authoring-sdk")}`, "@prisx/prismatix-runtime": `link:${runtime}`});
  } finally { await rm(root, {recursive: true, force: true}); }
});

// A real pnpm install, offline because checkout tools are links. Runs where
// pnpm is on PATH (CI installs it for the workspace).
const pnpmAvailable = spawnSync("pnpm", ["--version"], {shell: true, encoding: "utf8"}).status === 0;
test("create --package-manager pnpm writes pnpm-lock.yaml and a working node_modules",
  {skip: pnpmAvailable ? false : "pnpm is not on PATH"}, async () => {
    const root = await mkdtemp(join(tmpdir(), "px-starter-pnpm-"));
    try {
      const target = join(root, "pnpm game");
      await createStarter(target, {packageManager: "pnpm", toolSource: "checkout"});
      const files = await readdir(target);
      assert.ok(files.includes("pnpm-lock.yaml"), files.join(", "));
      assert.ok(!files.includes("package-lock.json"));
      const manifest = JSON.parse(await readFile(join(target, "package.json"), "utf8"));
      assert.match(manifest.packageManager, /^pnpm@\d+\.\d+\.\d+$/u);
      // The links survive the move out of the staging directory.
      const validated = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "validate", target],
        {encoding: "utf8"});
      assert.equal(validated.status, 0, validated.stdout + validated.stderr);
      const sdk = await readFile(join(target, "node_modules", "@prisx", "prismatix-authoring-sdk", "package.json"), "utf8");
      assert.equal(JSON.parse(sdk).name, "@prisx/prismatix-authoring-sdk");
    } finally { await rm(root, {recursive: true, force: true, maxRetries: 5, retryDelay: 100}); }
  });

test("repairLocalLinks points link: dependencies back at their absolute paths", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-links-"));
  try {
    const engine = join(root, "engine", "cli");
    await mkdir(engine, {recursive: true});
    await writeFile(join(engine, "package.json"), JSON.stringify({name: "@prisx/prismatix-cli"}));
    const project = join(root, "game");
    const kept = join(project, "node_modules", "@prisx", "prismatix-authoring-sdk");
    await mkdir(kept, {recursive: true});
    await writeFile(join(project, "package.json"), JSON.stringify({devDependencies: {
      "@prisx/prismatix-cli": `link:${engine.split("\\").join("/")}`,
      "@prisx/prismatix-authoring-sdk": `link:${engine.split("\\").join("/")}`,
      "@prisx/prismatix-runtime": "link:../relative/runtime",
    }}));
    // What pnpm leaves for a checkout on another drive: a link joined onto the project folder.
    const link = join(project, "node_modules", "@prisx", "prismatix-cli");
    await symlink(join(project, "C-drive", "engine", "cli"), link, process.platform === "win32" ? "junction" : "dir");
    assert.deepEqual(await repairLocalLinks(project, "pinned"), ["@prisx/prismatix-cli"]);
    assert.equal(await realpath(link), await realpath(engine));
    assert.deepEqual(await repairLocalLinks(project, "pinned"), [], "a right link is left alone");
    assert.deepEqual(await readdir(kept), [], "a real folder is never replaced");
  } finally { await rm(root, {recursive: true, force: true, maxRetries: 5, retryDelay: 100}); }
});

test("shipped tool tarballs (PRISMATIX_PACKAGES) pin a version the registry does not have", async () => {
  const directory = await mkdtemp(join(tmpdir(), "prismatix-shipped-"));
  const previous = process.env.PRISMATIX_PACKAGES;
  try {
    process.env.PRISMATIX_PACKAGES = directory;
    assert.equal(await shippedTools("9.9.9"), undefined, "no CLI tarball, no shipped tools");
    for (const name of ["cli", "authoring-sdk", "runtime", `native-${hostPlatform}`])
      await writeFile(join(directory, `prisx-prismatix-${name}-9.9.9.tgz`), "");
    const tools = await shippedTools("9.9.9");
    const file = (name: string) => `file:${resolve(directory, `prisx-prismatix-${name}-9.9.9.tgz`).split("\\").join("/")}`;
    assert.deepEqual(tools, {"@prisx/prismatix-cli": file("cli"), "@prisx/prismatix-authoring-sdk": file("authoring-sdk"),
      "@prisx/prismatix-runtime": file("runtime"), [`@prisx/prismatix-native-${hostPlatform}`]: file(`native-${hostPlatform}`)});
    delete process.env.PRISMATIX_PACKAGES;
    assert.equal(await shippedTools("9.9.9"), undefined);
  } finally {
    if (previous === undefined) delete process.env.PRISMATIX_PACKAGES;
    else process.env.PRISMATIX_PACKAGES = previous;
    await rm(directory, {recursive: true, force: true});
  }
});

// A new project starts clean: whatever create copies, the project uses.
test("every kind of new project validates without a warning", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-starter-clean-"));
  try {
    for (const [label, options] of [["sample", {}], ["empty", {empty: true}], ["placeholder art", {placeholderArt: true}]] as const) {
      const target = join(root, label.replace(/ /gu, "-"));
      await createStarter(target, {name: "Clean", ...options, install: prepared, toolSource: "registry"});
      const checked = spawnSync(process.execPath, [join(packageRoot, "dist/src/cli.js"), "validate", target, "--json"],
        {encoding: "utf8"});
      assert.equal(checked.status, 0, `${label}: ${checked.stdout}${checked.stderr}`);
      // About the project only: PXCLI1042 says this machine has no native
      // runtime to check screens against (a CI job without one), not that the
      // project is wrong.
      const warnings = `${checked.stdout}\n${checked.stderr}`.split(/\r?\n/u).filter((line) => line.startsWith("{"))
        .map((line) => JSON.parse(line) as {severity?: string; code?: string})
        .filter((record) => record.severity === "warning" && record.code !== "PXCLI1042");
      assert.deepEqual(warnings, [], label);
    }
  } finally { await rm(root, {recursive: true, force: true}); }
});
