import assert from "node:assert/strict";
import {cp, mkdir, mkdtemp, readdir, readFile, rm, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {runCommand} from "../src/api.js";
import {parseRenpyImportConfig} from "../src/importers/renpy/config.js";
import {parseSay} from "../src/importers/renpy/converter.js";
import {emptyStory} from "../src/empty-story.js";
import {parseForeignExpression} from "../src/importers/foreign/expression.js";
import {importRenpy} from "../src/importers/renpy/index.js";
import {parseRpy, pythonLiteral} from "../src/importers/renpy/parser.js";
import {renpyText} from "../src/importers/renpy/text.js";

// An original fixture game: a main script with characters, a menu with a
// condition, NVL text, transitions and audio; an ending with a loop,
// conditions and Python/screens/ATL left for the author; a layered image;
// a Japanese translation in tl/japanese; and flow.rpy with the review's
// findings 22-30: label parameters and call arguments (positional ones
// too), a return value read as _return, jumps into and out of called
// labels, names in any script (full-width ones read in NFKC), a copy of a
// variable, `or` used as a value, {nw} mid-line and {a=} holding =.
const fixture = fileURLToPath(new URL("../../test/fixtures/import-renpy/", import.meta.url));
const scenes = ["script", "ending", "layered", "flow"];
const update = process.env.PRISMATIX_UPDATE_GOLDENS === "1";

async function project(): Promise<{root: string; game: string; project: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  const game = join(root, "source", "game");
  await cp(join(fixture, "game"), game, {recursive: true});
  const target = join(root, "project");
  await mkdir(target);
  await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "Ren'Py Fixture", id: "renpy-fixture",
    defaultLocale: "en-US", resolution: {width: 1280, height: 720}}));
  await writeFile(join(target, "renpy-import.json"), await readFile(join(fixture, "renpy-import.json")));
  return {root, game, project: target};
}

const read = (root: string, path: string) => readFile(join(root, path), "utf8").then((text) => text.replace(/\r\n/gu, "\n"));

test("Ren'Py source reads into an indentation tree with joined lines and kept comments", () => {
  const nodes = parseRpy([
    "# game/script.rpy:3",
    "label start:",
    "    e \"A line that",
    "       goes on.\"  # trailing comment",
    "    $ x = (1 +",
    "           2)",
    "    menu:",
    "        \"Go\" if x > 1:",
    "            jump away",
  ].join("\n"), "a.rpy");
  assert.equal(nodes.length, 1);
  assert.deepEqual(nodes[0]!.comments, ["game/script.rpy:3"]);
  const [say, python, menu] = nodes[0]!.children;
  assert.equal(say!.text, "e \"A line that\n       goes on.\"");
  assert.deepEqual([say!.line, say!.endLine], [3, 4]);
  assert.equal(python!.text, "$ x = (1 + 2)");
  assert.equal(menu!.children[0]!.children[0]!.text, "jump away");
  assert.deepEqual(parseSay("e happy \"Hi\" with dissolve"), {who: {variable: "e"}, attributes: ["happy"], what: "Hi", rest: "with dissolve"});
  assert.deepEqual(parseSay("\"Ann\" \"Hello\""), {who: {literal: "Ann"}, attributes: [], what: "Hello", rest: ""});
  assert.equal(parseSay("jump start"), undefined);
  assert.equal(pythonLiteral("_(\"Name\")"), "Name");
  assert.equal(pythonLiteral("False"), false);
});

test("Ren'Py text tags become inline Story tags; click waits stay inside the line", () => {
  const variable = (name: string) => name === "player" ? "player" : undefined;
  const text = renpyText("{b}Bold{/b} {i}it{/i} {color=#f80}c{/color} {size=*1.5}big{/size} [player] [[x] {{y} " +
    "{rb}漢{/rb}{rt}かん{/rt}【字｜じ】 wait{w=1.5}{cps=*2}fast{/cps}{w}next {p}para {u}under{/u}{s}x{/s}{nw} " +
    "{a=https://example.com}site{/a} {a=jump:park}park{/a}", {variable, textSize: 33});
  assert.deepEqual(text.segments, ["[b]Bold[/b] [i]it[/i] [color=#FF8800]c[/color] [size=150%]big[/size] {player} [[x] {{y} " +
    "[ruby=かん]漢[/ruby][ruby=じ]字[/ruby] wait[w 1500ms][speed 200%]fast[/speed][w]next [w][br]para [u]under[/u][s]x[/s] " +
    "[link=https://example.com]site[/link] [link=jump:park]park[/link][nw]"]);
  assert.deepEqual(text.notes.map((item) => item[0]), ["text.a", "text.nw"]);
  // An address keeps every = and gets its spaces and brackets escaped; [[ is a bracket.
  assert.deepEqual(renpyText("{a=https://x.com/?a=1&b=[[2] c}l{/a}", {variable, textSize: 33}).segments,
    ["[link=https://x.com/?a=1&b=%5B2%5D%20c]l[/link]"]);
});

test("import config is validated", () => {
  assert.throws(() => parseRenpyImportConfig({channels: {amb: "radio"}}), /channels\.amb/u);
  assert.throws(() => parseRenpyImportConfig({assets: "../x"}), /project-relative/u);
  assert.equal(parseRenpyImportConfig({}).languages.get("japanese"), "ja-JP");
  assert.equal(parseRenpyImportConfig({languages: {klingon: "tlh"}}).languages.get("klingon"), "tlh");
});

test("import renpy writes golden Story for every locale, characters and a layered portrait, and the project validates", async () => {
  const {root, game, project: target} = await project();
  try {
    const summary = await importRenpy({game: join(game, ".."), project: target});
    assert.deepEqual(summary.locales, ["en-US", "ja-JP"]);
    for (const locale of summary.locales) for (const scene of scenes) {
      const actual = await read(target, `Story/${locale}/${scene}.pxstory`);
      const golden = join(fixture, "expected", locale, `${scene}.pxstory`);
      if (update) { await mkdir(dirname(golden), {recursive: true}); await writeFile(golden, actual); }
      assert.equal(actual, (await readFile(golden, "utf8")).replace(/\r\n/gu, "\n"), `${locale}/${scene}.pxstory differs from its golden`);
    }
    const emi = JSON.parse(await read(target, "Characters/emi.pxcharacter")) as
      {displayName: string; displayNames: Record<string, string>; aliases: string[]; nameColor: string};
    assert.deepEqual([emi.displayName, emi.displayNames, emi.aliases, emi.nameColor], ["Emi", {"ja-JP": "エミ"}, ["emi", "e"], "#C8FFC8"]);
    const portrait = JSON.parse(await read(target, "Assets/RenPy/_portraits/kai/grin.pxportrait")) as {layers: {path: string; role: string}[]};
    assert.deepEqual(portrait.layers.map((layer) => [layer.path, layer.role]),
      [["Assets/RenPy/images/kai_base.png", "base"], ["Assets/RenPy/images/kai_face_grin.png", "expression"]]);
    const manifest = JSON.parse(await read(target, "prismatix.json")) as {supportedLocales: string[]};
    assert.deepEqual(manifest.supportedLocales, ["en-US", "ja-JP"]);
    const report = JSON.parse(await read(target, "docs/conversion-report.json")) as {
      untranslated: {byKind: Record<string, number>; blocks: {kind: string; at: string}[]}; approximated: Record<string, unknown>;
      missingAssets: Record<string, unknown>; assetsToConvert: Record<string, {files: string[]}>;
      translations: Record<string, {translatedLines: number}>};
    assert.deepEqual(report.untranslated.byKind, {python: 3, define: 1, screen: 2, transform: 1});
    for (const key of ["with.fade", "translation.ja-JP.structure", "translation.ja-JP.missing", "with.moveoutright",
      "jump.subroutine", "text.nw"])
      assert.ok(report.approximated[key] !== undefined, `approximation ${key} is reported`);
    assert.deepEqual(Object.keys(report.missingAssets).sort(), ["emi angry", "kai grin happy"]);
    assert.deepEqual(report.assetsToConvert[".avif"]?.files, ["images/bg old.avif"]);
    assert.equal(report.translations["ja-JP"]?.translatedLines, 6);

    // Leaving a line untranslated, not changing its meaning: `or` as a value.
    assert.ok(report.untranslated.blocks.some((block) => block.kind === "python" && block.at === "flow.rpy:12"),
      JSON.stringify(report.untranslated.blocks));
    const validated = await runCommand(["validate", "--json"], {cwd: target});
    assert.equal(validated.exitCode, 0, validated.stderr);
    const built = await runCommand(["build", "--artifact-only", "--json"], {cwd: target});
    assert.equal(built.exitCode, 0, built.stderr);

    // Re-import after an edit: unchanged lines keep their identities in every locale.
    const again = await importRenpy({game, project: target});
    assert.equal(again.storyFilesWritten, 0);
    const mapPath = "Story/en-US/ending.pxstory.pxids.json";
    const before = JSON.parse(await read(target, mapPath)) as {entries: {sourceId: string}[]};
    const ending = join(game, "ending.rpy");
    await writeFile(ending, (await readFile(ending, "utf8")).replace("        \"A good ending.\"\n",
      "        \"A good ending.\"\n        \"With a new line after it.\"\n"));
    const edited = await importRenpy({game, project: target});
    assert.deepEqual(edited.regeneratedIdentities, []);
    const after = JSON.parse(await read(target, mapPath)) as {entries: {sourceId: string}[]};
    assert.equal(after.entries.length, before.entries.length + 1);
    const kept = new Set(after.entries.map((entry) => entry.sourceId));
    assert.ok(before.entries.every((entry) => kept.has(entry.sourceId)));
    assert.equal((await runCommand(["validate", "--json"], {cwd: target})).exitCode, 0);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("import renpy refuses a folder with only compiled scripts", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    await mkdir(join(root, "game"));
    await writeFile(join(root, "game", "script.rpyc"), "compiled");
    await writeFile(join(root, "prismatix.json"), JSON.stringify({name: "X", id: "x"}));
    const result = await runCommand(["import", "renpy", join(root, "game"), root, "--json"]);
    assert.equal(result.exitCode, 1);
    assert.match(result.stderr, /only compiled \.rpyc or \.rpa/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("import renpy into a `create --empty` project: no story left behind, image tags get a display name, it validates", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    const game = join(root, "source", "game");
    await cp(join(fixture, "game"), game, {recursive: true});
    const target = join(root, "project");
    await mkdir(join(target, "Story"), {recursive: true});
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "匯入", id: "imported",
      defaultLocale: "zh-TW", resolution: {width: 1280, height: 720}}));
    // What `create --empty` writes, after a check has given its lines identities.
    await writeFile(join(target, "Story", "main.pxstory"), `; @prismatix-ids\n${emptyStory.zh!}`);
    await writeFile(join(target, "Story", "main.pxstory.pxids.json"), "{}");
    // No renpy-import.json: `cg` is shown as a character, not a picture layer.
    await importRenpy({game, project: target});
    await assert.rejects(readFile(join(target, "Story", "main.pxstory")), "the empty starter story goes");
    await assert.rejects(readFile(join(target, "Story", "main.pxstory.pxids.json")));
    // An image tag that never speaks still has an alias besides its display name (PXCHAR1027).
    const cg = JSON.parse(await read(target, "Characters/cg.pxcharacter")) as {displayName: string; aliases: string[]};
    assert.deepEqual([cg.displayName, cg.aliases], ["Cg", ["cg"]]);
    const validated = await runCommand(["validate", "--json"], {cwd: target});
    assert.equal(validated.exitCode, 0, validated.stderr);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("import renpy: a character whose only alias is its name validates and keeps that name", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    const game = join(root, "source", "game");
    await mkdir(game, {recursive: true});
    await writeFile(join(game, "script.rpy"),
      "define 小春 = Character(\"小春\")\n\nlabel start:\n    小春 \"今天也一起加油吧。\"\n    return\n");
    const target = join(root, "project");
    await mkdir(target, {recursive: true});
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "匯入", id: "imported",
      defaultLocale: "zh-TW", resolution: {width: 1280, height: 720}}));
    await importRenpy({game, project: target});
    const manifest = JSON.parse(await read(target, "prismatix.json")) as {characters: {alias: string; displayName: string; source: string}[]};
    const entry = manifest.characters.find((character) => character.alias === "小春")!;
    assert.equal(entry.displayName, "小春", "the name plate shows the name as written");
    const character = JSON.parse(await read(target, entry.source)) as {displayName: string; aliases: string[]};
    assert.equal(character.displayName, "小春");
    assert.deepEqual(character.aliases, ["小春"], "its alias may be its name (PXSDKRES2014 refused that)");
    const validated = await runCommand(["validate", "--json"], {cwd: target});
    assert.equal(validated.exitCode, 0, validated.stdout + validated.stderr);
    assert.doesNotMatch(validated.stdout + validated.stderr, /PXSDKRES2014|PXCHAR1027/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("import renpy follows no link in the source game and reports each", async (t) => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    const game = join(root, "source", "game");
    const outside = join(root, "outside");
    await mkdir(join(game, "images"), {recursive: true});
    await mkdir(outside, {recursive: true});
    const secret = Buffer.from("an outside file that must not be copied");
    await writeFile(join(outside, "bg secret.png"), secret);
    await writeFile(join(outside, "bg other.png"), secret);
    await writeFile(join(game, "script.rpy"), "label start:\n    scene bg secret\n    scene bg other\n    \"雨。\"\n    return\n");
    try {
      await symlink(outside, join(game, "images", "linked"), process.platform === "win32" ? "junction" : "dir");
    } catch { t.skip("this platform cannot create directory links here"); return; }
    let fileLink = true;
    try { await symlink(join(outside, "bg other.png"), join(game, "images", "bg other.png")); }
    catch { fileLink = false; }
    const target = join(root, "project");
    await mkdir(target, {recursive: true});
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "連結", id: "links",
      defaultLocale: "zh-TW", resolution: {width: 1280, height: 720}}));
    await importRenpy({game, project: target});
    const copied: string[] = [];
    const visit = async (directory: string): Promise<void> => {
      for (const entry of await readdir(directory, {withFileTypes: true})) {
        const path = join(directory, entry.name);
        if (entry.isDirectory()) await visit(path);
        else if ((await readFile(path)).equals(secret)) copied.push(path);
      }
    };
    await visit(target);
    assert.deepEqual(copied, [], "no file reached through a link is in the project");
    const text = await readFile(join(target, "docs", "conversion-report.json"), "utf8");
    assert.match(text, /images\/linked/u);
    if (fileLink) assert.match(text, /images\/bg other\.png/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

interface MiniReport {
  approximated: Record<string, {at: string[]}>;
  untranslated: {blocks: {kind: string; at: string}[]};
  unsupported: Record<string, unknown>;
  renamed?: Record<string, string>;
  translations?: Record<string, {translatedLines: number}>;
}

/**
 * Imports one script.rpy (and any other game files) into a new project: its
 * Story in a locale (without comments and the identity marker), report, and
 * whether it validates.
 */
async function importScript(script: string, options: {files?: Record<string, string>; config?: unknown; locale?: string} = {}):
  Promise<{story: string; report: MiniReport; validated: {exitCode: number; output: string}}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    const game = join(root, "source", "game");
    await mkdir(game, {recursive: true});
    await writeFile(join(game, "script.rpy"), script);
    for (const [path, text] of Object.entries(options.files ?? {})) {
      await mkdir(dirname(join(game, path)), {recursive: true});
      await writeFile(join(game, path), text);
    }
    const target = join(root, "project");
    await mkdir(target, {recursive: true});
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "Mini", id: "mini",
      defaultLocale: "en-US", resolution: {width: 1280, height: 720}}));
    if (options.config !== undefined) await writeFile(join(target, "renpy-import.json"), JSON.stringify(options.config));
    await importRenpy({game, project: target});
    const story = (await read(target, `Story/${options.locale ?? "en-US"}/script.pxstory`)).split("\n")
      .filter((line) => !line.startsWith(";")).join("\n");
    const report = JSON.parse(await read(target, "docs/conversion-report.json")) as MiniReport;
    const result = await runCommand(["validate", "--json"], {cwd: target});
    return {story, report, validated: {exitCode: result.exitCode, output: result.stdout + result.stderr}};
  } finally { await rm(root, {recursive: true, force: true}); }
}

test("import renpy: a menu with no choices goes on past it instead of aborting the import (finding 19a)", async () => {
  const {story, report, validated} = await importScript([
    "label start:",
    "    menu:",
    "        \"Only a caption.\"",
    "    \"After the menu.\"",
    "    return",
    ""].join("\n"));
  assert.doesNotMatch(story, /\[choice\]|\[endchoice\]/u);
  assert.match(story, /Only a caption\.\nAfter the menu\./u);
  assert.deepEqual(report.approximated["menu.empty"]?.at, ["script.rpy:2"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("Python chained comparisons read as and; TJS ones stay left to right (finding 19b)", async () => {
  const names = (name: string) => ({name});
  const chained = parseForeignExpression("1 < x <= y == 3", "python", names);
  assert.deepEqual(chained, {kind: "binary", op: "and",
    left: {kind: "binary", op: "and",
      left: {kind: "binary", op: "<", left: {kind: "literal", value: 1}, right: {kind: "variable", name: "x"}},
      right: {kind: "binary", op: "<=", left: {kind: "variable", name: "x"}, right: {kind: "variable", name: "y"}}},
    right: {kind: "binary", op: "==", left: {kind: "variable", name: "y"}, right: {kind: "literal", value: 3}}});
  const tjs = parseForeignExpression("1 < x < 5", "tjs", names);
  assert.equal(tjs.kind === "binary" ? tjs.op : "", "<");
  const {story, validated} = await importScript([
    "default x = 7",
    "label start:",
    "    if 1 < x < 5:",
    "        \"In range.\"",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\[if 1 < x && x < 5\]$/mu);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: None is never read as 0; comparing with it stays untranslated (finding 19c)", async () => {
  assert.throws(() => parseForeignExpression("y is None", "python", (name) => ({name})), /None/u);
  assert.throws(() => parseForeignExpression("y is not None", "python", (name) => ({name})), /None/u);
  const {story, report, validated} = await importScript([
    "default y = None",
    "label start:",
    "    if y is None:",
    "        \"Unset.\"",
    "    $ y = 0",
    "    $ y = None",
    "    if y:",
    "        \"Set.\"",
    "    return",
    ""].join("\n"));
  assert.doesNotMatch(story, /\[if y == 0\]/u);
  assert.match(story, /^\[if false\]\nUnset\.$/mu);
  assert.match(story, /^\[if y != 0\]$/mu, "None tests false like 0");
  assert.ok(report.untranslated.blocks.some((block) => block.kind === "condition" && block.at === "script.rpy:3"),
    JSON.stringify(report.untranslated.blocks));
  assert.deepEqual(report.approximated["value.none"]?.at, ["script.rpy:1", "script.rpy:6"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: hub loops are jumps, not calls that pile up (finding 19d)", async () => {
  // A called label ending in a menu every option of which leaves does not
  // run into the next label; the hub after it loops by [jump].
  const top = await importScript([
    "default hops = 0",
    "label start:",
    "    call shop_loop",
    "    jump hub_a",
    "label shop_loop:",
    "    menu:",
    "        \"Buy again\":",
    "            $ hops += 1",
    "            jump shop_loop",
    "        \"Leave\":",
    "            return",
    "label hub_a:",
    "    $ hops += 1",
    "    if hops >= 300:",
    "        return",
    "    jump hub_b",
    "label hub_b:",
    "    jump hub_a",
    ""].join("\n"));
  assert.doesNotMatch(top.story, /\[call hub_/u);
  assert.match(top.story, /^\*hub_b\n\[jump hub_a\]$/mu);
  assert.equal(top.validated.exitCode, 0, top.validated.output);
  // A called hub whose options jump to labels that jump back to it: they
  // run inside its call, so the loop adds nothing to the call stack.
  const called = await importScript([
    "default rounds = 0",
    "label start:",
    "    call town",
    "    \"Back home.\"",
    "    jump epilogue",
    "label town:",
    "    menu:",
    "        \"Shop\":",
    "            jump shop",
    "        \"Leave\":",
    "            return",
    "label shop:",
    "    $ rounds += 1",
    "    jump town",
    "label epilogue:",
    "    \"The end.\"",
    "    return",
    ""].join("\n"));
  assert.doesNotMatch(called.story, /\[call (?:town|shop)\]\n\[return\]/u);
  assert.match(called.story, /^- Shop -> shop$/mu);
  assert.match(called.story, /^\*shop\n\[add rounds 1\]\n\[jump town\]$/mu);
  assert.equal(called.report.approximated["jump.subroutine"], undefined);
  assert.equal(called.validated.exitCode, 0, called.validated.output);
});

test("import renpy: jumps to a `menu name:` label are kept (finding 19e)", async () => {
  const {story, report, validated} = await importScript([
    "label start:",
    "    menu choose:",
    "        \"Again\":",
    "            jump choose",
    "        \"Done\":",
    "            pass",
    "    call sub",
    "    jump later",
    "label later:",
    "    jump choose",
    "label sub:",
    "    menu pick:",
    "        \"Ok\":",
    "            return",
    "label elsewhere:",
    "    jump pick",
    ""].join("\n"));
  assert.match(story, /^\*choose\n\[choice\]\n- Again -> choose$/mu);
  assert.match(story, /^\*later\n\[jump choose\]$/mu);
  assert.equal(report.unsupported["jump.unknownLabel"], undefined);
  // Into the middle of a label Story runs as a subroutine: left untranslated, with where.
  assert.ok(report.untranslated.blocks.some((block) => block.kind === "jump" && block.at === "script.rpy:16"),
    JSON.stringify(report.untranslated.blocks));
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: a parameter renamed after a game variable keeps its own type (finding 19f)", async () => {
  const {story, validated} = await importScript([
    "label start:",
    "    call greet(\"Bob\")",
    "    call scale(1.5)",
    "    return",
    "label greet(who=\"nobody\"):",
    "    \"Hi [who].\"",
    "    return",
    "label scale(r=0.5):",
    "    \"Ratio [r].\"",
    "    return",
    "label other:",
    "    $ who = \"someone\"",
    "    $ r = 2",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\[call greet who_="Bob"\]$/mu);
  assert.match(story, /^\[call scale r_=1\.5\]$/mu);
  assert.match(story, /^\[var who=""\]$/mu, "the game variable does not take the parameter's default");
  assert.match(story, /^\[var r=0\]$/mu);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: Python's not binds looser than comparisons and tighter than and/or (review 11, item 1)", async () => {
  const names = (name: string) => ({name});
  const x = {kind: "variable", name: "x"} as const;
  const one = {kind: "literal", value: 1} as const;
  assert.deepEqual(parseForeignExpression("not x == 1", "python", names),
    {kind: "unary", op: "not", operand: {kind: "binary", op: "==", left: x, right: one}});
  assert.deepEqual(parseForeignExpression("not x and y", "python", names),
    {kind: "binary", op: "and", left: {kind: "unary", op: "not", operand: x}, right: {kind: "variable", name: "y"}});
  assert.deepEqual(parseForeignExpression("x or y and not z", "python", names), {kind: "binary", op: "or", left: x,
    right: {kind: "binary", op: "and", left: {kind: "variable", name: "y"}, right: {kind: "unary", op: "not", operand: {kind: "variable", name: "z"}}}});
  // TJS `!` still binds to its operand alone.
  const tjs = parseForeignExpression("!x == 1", "tjs", names);
  assert.equal(tjs.kind === "binary" ? tjs.op : "", "==");
  const {story, validated} = await importScript([
    "default x = 1",
    "default seen = False",
    "label start:",
    "    if not x == 1 and not seen:",
    "        \"Never.\"",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\[if !\(x == 1\) && !seen\]$/mu);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: parameters and returned values are typed per label (review 11, item 2)", async () => {
  const {story, report, validated} = await importScript([
    "default price = 0",
    "default res = \"\"",
    "label start:",
    "    call twice(5)",
    "    $ price = _return",
    "    call echo(\"five\")",
    "    $ res = _return",
    "    jump later",
    "label later:",
    "    $ res = _return",
    "    return",
    "label twice(n=1):",
    "    return n * 2",
    "label echo(n=\"x\"):",
    "    return n",
    "label mixed(n=1):",
    "    return n * 2",
    "label other:",
    "    call mixed(\"x\")",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\*twice n=1$/mu);
  assert.match(story, /^\*echo n="x"$/mu);
  assert.match(story, /^\[call twice n=5\]\n\[set price = _return\]$/mu);
  assert.match(story, /^\[call echo n="five"\]\n\[set res = _return_text\]$/mu);
  assert.match(story, /^\[set _return_text = n\]$/mu);
  // Where it cannot be told which label returned: _return, reported.
  assert.deepEqual(report.approximated["return.unknown"]?.at, ["script.rpy:10"]);
  // Called with text: n * 2 would not compile, so it stays untranslated, with why.
  assert.ok(report.untranslated.blocks.some((block) => block.kind === "return" && block.at === "script.rpy:17"),
    JSON.stringify(report.untranslated.blocks));
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: parameters without a literal default are passed; a default Story cannot compute leaves the call untranslated (review 11, item 3)", async () => {
  const {story, report, validated} = await importScript([
    "default bonus = 3",
    "default items = []",
    "label start:",
    "    call needs(1)",
    "    call needs(2, b=5, c=7)",
    "    call needs",
    "    call bag",
    "    call pace(0.5)",
    "    return",
    "label pace(rate):",
    "    \"[rate]\"",
    "    return",
    "label needs(a, b=2, c=bonus + 1):",
    "    \"[a] [b] [c]\"",
    "    return",
    "label bag(stuff=[]):",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\*needs a=0 b=2 c=0$/mu);
  assert.match(story, /^\[call needs a=1 c=bonus \+ 1\]$/mu);
  assert.match(story, /^\[call needs a=2 b=5 c=7\]$/mu);
  assert.match(story, /^\[call needs c=bonus \+ 1\]$/mu);
  assert.deepEqual(report.approximated["call.missingValue"]?.at, ["script.rpy:6"]);
  assert.ok(report.untranslated.blocks.some((block) => block.kind === "call" && block.at === "script.rpy:7"),
    JSON.stringify(report.untranslated.blocks));
  assert.doesNotMatch(story, /^\[call bag/mu);
  // A number parameter starts as 0.0, which Story reads as a number.
  assert.match(story, /^\*pace rate=0\.0$/mu);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: a called label first in its file, and a called start, validate (review 11, item 4)", async () => {
  const first = await importScript([
    "label helper:",
    "    \"Help.\"",
    "    return",
    "label start:",
    "    call helper",
    "    return",
    ""].join("\n"));
  assert.match(first.story, /^\[jump start\]\n\[end\]\n\*helper$/mu);
  assert.equal(first.validated.exitCode, 0, first.validated.output);
  const start = await importScript([
    "label start:",
    "    \"Hi.\"",
    "    return 1",
    "label again:",
    "    call start",
    "    return",
    ""].join("\n"));
  assert.match(start.story, /^\[call start\]\n\[end\]\n(?:\[end\]\n)?\*start$/mu);
  assert.equal(start.validated.exitCode, 0, start.validated.output);
});

test("import renpy: labels Story reads as one name, and a label defined twice, get names of their own (review 11, item 5)", async () => {
  const {story, report, validated} = await importScript([
    "default ＨＰ = 5",
    "label start:",
    "    $ HP += 1",
    "    jump ｓｔａｒｔ２",
    "label start2:",
    "    \"ASCII.\"",
    "    return",
    "label ｓｔａｒｔ２:",
    "    \"Wide.\"",
    "    jump start2",
    "label start2:",
    "    \"Again.\"",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\[jump start2-2\]\n\*start2\nASCII\.$/mu);
  assert.match(story, /^\*start2-2\nWide\.\n\[jump start2\]\n\*start2-3\nAgain\.$/mu);
  assert.deepEqual(report.renamed, {"script.rpy:8*ｓｔａｒｔ２": "start2-2", "script.rpy:11*start2": "start2-3"});
  assert.deepEqual(report.approximated["label.sameStoryName"]?.at, ["script.rpy:8"]);
  assert.deepEqual(report.approximated["label.duplicate"]?.at, ["script.rpy:11"]);
  assert.deepEqual(report.approximated["variable.sameStoryName"]?.at, ["script.rpy:1", "script.rpy:3"]);
  assert.doesNotMatch(story, /pxscene|pxchoice/u);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: tl/ translation ids in any script are read (review 11, item 6)", async () => {
  const {story, report, validated} = await importScript([
    "define 葵 = Character(\"葵\")",
    "label start:",
    "    jump 公園",
    "label 公園:",
    "    葵 \"公園です。\"",
    "    return",
    ""].join("\n"), {config: {format: "PrismatiXRenpyImport", schemaRevision: 1, languages: {english: "ja-JP"}}, locale: "ja-JP",
    files: {"tl/english/script.rpy": ["# game/script.rpy:5", "translate english 公園_5e6f7a8b:", "", "    # 葵 \"公園です。\"",
      "    葵 \"It's the park.\"", ""].join("\n")}});
  assert.match(story, /^@葵 It's the park\.$/mu);
  assert.equal(report.translations?.["ja-JP"]?.translatedLines, 1);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy: a label inside a called label's lines sees its parameters; one reached by a jump that reads them is reported (review 11, item 7)", async () => {
  const {story, report, validated} = await importScript([
    "default who = \"global\"",
    "label start:",
    "    call greet(\"Bob\")",
    "    call farewell",
    "    return",
    "label greet(who=\"nobody\"):",
    "    \"Hi [who].\"",
    "    jump .more",
    "label .more:",
    "    \"Still [who].\"",
    "    jump farewell",
    "label farewell:",
    "    \"Bye [who].\"",
    "    return",
    ""].join("\n"));
  assert.match(story, /^\*greet\.more\nStill \{who_\}\.\n\[call farewell\]\n\[return\]\n\[end\]$/mu);
  assert.match(story, /^\*farewell\nBye \{who\}\.$/mu);
  assert.deepEqual(report.approximated["label.dynamicParameter"]?.at, ["script.rpy:11"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import renpy keeps a story the author wrote in Story/main.pxstory as a scene", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-renpy-"));
  try {
    const game = join(root, "source", "game");
    await cp(join(fixture, "game"), game, {recursive: true});
    const target = join(root, "project");
    await mkdir(join(target, "Story"), {recursive: true});
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "X", id: "x",
      defaultLocale: "zh-TW", resolution: {width: 1280, height: 720}}));
    await writeFile(join(target, "Story", "main.pxstory"), "*start\n我自己寫的開場。\n[end]\n");
    await importRenpy({game, project: target});
    assert.match(await read(target, "Story/main.pxstory"), /我自己寫的開場/u);
    const index = JSON.parse(await read(target, "Story/story.pxindex")) as {scenes: {id: string; sources: Record<string, string>}[]};
    assert.deepEqual(index.scenes.find((scene) => scene.id === "main")?.sources, {"zh-TW": "Story/main.pxstory"});
  } finally { await rm(root, {recursive: true, force: true}); }
});
