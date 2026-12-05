import assert from "node:assert/strict";
import {cp, mkdir, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {runCommand} from "../src/api.js";
import {ExpressionWriter, parseForeignAssignment, parseForeignExpression, VariableTable} from "../src/importers/foreign/expression.js";
import {decodeScript} from "../src/importers/foreign/text-decode.js";
import {parseKagImportConfig} from "../src/importers/kag/config.js";
import {importKag} from "../src/importers/kag/index.js";
import {parseKag} from "../src/importers/kag/parser.js";

// An original fixture game (no other game's script or assets): four
// scenarios in four encodings covering text, macros, layers, sound,
// choices, conditions, script blocks and media problems.
const fixture = fileURLToPath(new URL("../../test/fixtures/import-kag/", import.meta.url));
const scenes = ["first", "macro", "prologue", "ending", "flow"];
const update = process.env.PRISMATIX_UPDATE_GOLDENS === "1";

async function project(): Promise<{root: string; data: string; project: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-kag-"));
  const data = join(root, "data");
  await cp(join(fixture, "data"), data, {recursive: true});
  const target = join(root, "game");
  await mkdir(target);
  await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "KAG Fixture", id: "kag-fixture",
    defaultLocale: "ja-JP", resolution: {width: 1280, height: 720}}));
  await writeFile(join(target, "kag-import.json"), await readFile(join(fixture, "kag-import.json")));
  return {root, data, project: target};
}

const read = (root: string, path: string) => readFile(join(root, path), "utf8").then((text) => text.replace(/\r\n/gu, "\n"));

test("KAG scenarios parse into tags, text, labels, macros and kept script blocks", () => {
  const parsed = parseKag([
    "; a comment",
    "*top|The title",
    "\t@image storage=bg01 layer=base",
    "Hello [[world][r]next[font size=30 color=\"0xff0000\"][l]",
    "[macro name=greet][ch text=%who|you][endmacro]",
    "[iscript]",
    "var x = [1, 2];",
    "[endscript]",
    "[link target=*a exp=\"f.x = 1\"]Go[endlink]",
  ].join("\r\n"), "a.ks");
  assert.deepEqual(parsed.macros.map((macro) => [macro.name, macro.body.map((token) => token.kind)]), [["greet", ["tag"]]]);
  const shape = parsed.tokens.filter((token) => token.kind !== "eol").map((token) =>
    token.kind === "tag" ? `[${token.name} ${token.attributes.map((item) => `${item.name}=${String(item.value)}`).join(" ")}]`
      : token.kind === "text" ? token.text : token.kind === "label" ? `*${token.name}|${token.title}`
        : token.kind === "script" ? `script:${token.lines.join("/")}` : token.kind === "speaker" ? `#${token.name}` : `;${token.text}`);
  assert.deepEqual(shape, ["; a comment", "*top|The title", "[image storage=bg01 layer=base]", "Hello [world]",
    "[r ]", "next", "[font size=30 color=0xff0000]", "[l ]", "[iscript ]", "script:var x = [1, 2];",
    "[link target=*a exp=f.x = 1]", "Go", "[endlink ]"]);
  assert.throws(() => parseKag("[macro name=x]\nnever closed\n", "b.ks"), /without \[endmacro\]/u);
});

test("script encodings are detected, and an explicit one wins", () => {
  const text = "こんにちは[p]";
  assert.equal(decodeScript(Buffer.from(`﻿${text}`, "utf8")).encoding, "utf-8");
  assert.deepEqual(decodeScript(Buffer.concat([Buffer.from([0xff, 0xfe]), Buffer.from(text, "utf16le")])),
    {text, encoding: "utf-16le"});
  assert.equal(decodeScript(Buffer.from(text, "utf16le")).encoding, "utf-16le");
  // こんにちは in Shift_JIS.
  const sjis = Buffer.from([0x82, 0xb1, 0x82, 0xf1, 0x82, 0xc9, 0x82, 0xbf, 0x82, 0xcd]);
  assert.deepEqual(decodeScript(sjis), {text: "こんにちは", encoding: "shift_jis"});
  assert.equal(decodeScript(Buffer.from("plain ascii", "utf8"), "sjis").encoding, "shift_jis");
  assert.throws(() => decodeScript(sjis, "klingon"), /Unknown text encoding/u);
});

test("TJS conditions and assignments translate with settled types or are refused", () => {
  const table = new VariableTable();
  const names = (name: string) => /^f\.(\w+)$/u.test(name) ? {name: `f_${name.slice(2)}`} : {error: `${name} is engine state`};
  const flag = parseForeignAssignment("f.flag = true", "tjs", names);
  table.noteAssignment(flag);
  const count = parseForeignAssignment("f.count++", "tjs", names);
  table.noteAssignment(count);
  const condition = parseForeignExpression("f.count === 2 && !f.flag || f.other", "tjs", names);
  table.noteExpression(condition);
  table.freeze();
  const writer = new ExpressionWriter(table);
  assert.equal(writer.condition(condition), "f_count == 2 && !f_flag || f_other != 0");
  assert.equal(table.declaration("f_flag"), "[var f_flag=false]");
  assert.deepEqual([count.op, count.value], ["+=", {kind: "literal", value: 1}]);
  assert.throws(() => parseForeignExpression("kag.fore.base", "tjs", names), /engine state/u);
  assert.throws(() => parseForeignExpression("Math.random() > 0.5", "tjs", names), /engine state|call/u);
  assert.throws(() => parseForeignExpression("f.a ? 1 : 2", "tjs", names), /no Story equivalent/u);
});

test("import config is validated", () => {
  assert.throws(() => parseKagImportConfig({lineBreaks: "keep"}), /lineBreaks/u);
  assert.throws(() => parseKagImportConfig({speakers: {"太郎": "not an alias!"}}), /stable identifier/u);
  assert.throws(() => parseKagImportConfig({bogus: 1}), /bogus is not a known setting/u);
  assert.throws(() => parseKagImportConfig({voiceBuffers: [-1]}), /voiceBuffers/u);
  const config = parseKagImportConfig({nameTags: {NM: "T"}});
  assert.equal(config.nameTags.get("nm"), "t");
  assert.equal(config.assets, "Assets/KAG");
});

test("import kag writes the golden Story, characters, media and report, and the project validates", async () => {
  const {root, data, project: target} = await project();
  try {
    const summary = await importKag({data, project: target});
    assert.deepEqual(summary.encodings, {"utf-8": 3, "utf-16le": 1, "shift_jis": 1});
    assert.equal(summary.scenes, 5);
    for (const scene of scenes) {
      const actual = await read(target, `Story/ja-JP/${scene}.pxstory`);
      const golden = join(fixture, "expected", `${scene}.pxstory`);
      if (update) { await mkdir(dirname(golden), {recursive: true}); await writeFile(golden, actual); }
      assert.equal(actual, (await readFile(golden, "utf8")).replace(/\r\n/gu, "\n"), `${scene}.pxstory differs from its golden`);
    }
    const manifest = JSON.parse(await read(target, "prismatix.json")) as
      {characters: {alias: string; displayName: string}[]; storyAssets: Record<string, string[]>};
    assert.deepEqual(manifest.characters.map((entry) => [entry.alias, entry.displayName]), [["aoi", "葵"], ["hinata", "陽太"]]);
    assert.deepEqual(manifest.storyAssets.rule, ["Assets/KAG/_rules", "Assets/KAG/rule"]);
    const aoi = JSON.parse(await read(target, "Characters/aoi.pxcharacter")) as {expressions: {aliases: string[]; assetPath: string}[]};
    assert.deepEqual(aoi.expressions.map((item) => [item.aliases[0], item.assetPath]),
      [["sad", "Assets/KAG/fgimage/ch_aoi_sad.png"], ["smile", "Assets/KAG/fgimage/ch_aoi_smile.png"]]);
    const report = JSON.parse(await read(target, "docs/conversion-report.json")) as {
      untranslated: {total: number; blocks: {kind: string; at: string}[]}; unsupported: Record<string, {count: number}>;
      missingAssets: Record<string, unknown>; assetsToConvert: Record<string, {count: number; files: string[]}>;
      approximated: Record<string, {at: string[]}>; converted: Record<string, number>};
    assert.deepEqual(report.untranslated.blocks.map((block) => [block.kind, block.at]), [["eval", "scenario/flow.ks:6"], ["iscript", "scenario/prologue.ks:45"]]);
    assert.deepEqual(Object.keys(report.unsupported), ["sparkle"]);
    assert.deepEqual(Object.keys(report.missingAssets), ["missingbg"]);
    assert.deepEqual(report.assetsToConvert[".tlg"]?.files, ["bgimage/old.tlg"]);
    for (const key of ["trans.scroll", "move.path", "variable.tf"])
      assert.ok(report.approximated[key] !== undefined, `approximation ${key} is reported`);
    // [l] inside a page: text right after it goes on in the line ([w]); text
    // after a command, in the same message ([extend]). Neither is approximated.
    assert.equal(report.approximated["text.clickWaitInPage"], undefined);
    assert.equal(report.converted["text.clickWaitInPage"], 1);
    assert.equal(report.converted["text.clickWait"], 2);
    // flow.ks (findings 22-30): or as a value stays untranslated; the
    // branches of an [if] each go on from the message as it stood; a choice
    // whose links all have cond= ends with [end].
    assert.ok(report.untranslated.blocks.some((block) => block.kind === "eval" && block.at === "scenario/flow.ks:6"),
      JSON.stringify(report.untranslated.blocks));
    for (const key of ["l.branches", "s.allHidden"])
      assert.ok(report.approximated[key] !== undefined, `approximation ${key} is reported`);
    assert.equal(report.unsupported.waitclick, undefined);
    assert.equal(report.converted.macroCall, 2);

    const validated = await runCommand(["validate", "--json"], {cwd: target});
    assert.equal(validated.exitCode, 0, validated.stderr);
    const built = await runCommand(["build", "--artifact-only", "--json"], {cwd: target});
    assert.equal(built.exitCode, 0, built.stderr);

    // A second import changes nothing; an edited scenario keeps the IDs of its unchanged lines.
    const again = await importKag({data, project: target});
    assert.equal(again.storyFilesWritten, 0);
    const mapPath = "Story/ja-JP/ending.pxstory.pxids.json";
    const before = JSON.parse(await read(target, mapPath)) as {entries: {sourceId: string}[]};
    const ending = join(data, "scenario", "ending.ks");
    await writeFile(ending, (await readFile(ending, "utf8")).replace("The end.[p]", "A new line.[p]\nThe end.[p]"));
    const edited = await importKag({data, project: target});
    assert.deepEqual(edited.regeneratedIdentities, []);
    const after = JSON.parse(await read(target, mapPath)) as {entries: {sourceId: string}[]};
    assert.equal(after.entries.length, before.entries.length + 1);
    const kept = new Set(after.entries.map((entry) => entry.sourceId));
    assert.ok(before.entries.every((entry) => kept.has(entry.sourceId)));
  } finally { await rm(root, {recursive: true, force: true}); }
});

/** Imports one scenario/first.ks into a new project: its Story (without comments), report, and whether it validates. */
interface MiniReport {
  renamed?: Record<string, string>;
  approximated: Record<string, {at: string[]}>;
  untranslated: {blocks: {kind: string; at: string; reason?: string}[]};
}

async function importScenario(scenario: string): Promise<{story: string; report: MiniReport; validated: {exitCode: number; output: string}}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-kag-"));
  try {
    const data = join(root, "data");
    await mkdir(join(data, "scenario"), {recursive: true});
    await writeFile(join(data, "scenario", "first.ks"), scenario);
    const target = join(root, "game");
    await mkdir(target);
    await writeFile(join(target, "prismatix.json"), JSON.stringify({name: "Mini", id: "mini",
      defaultLocale: "ja-JP", resolution: {width: 1280, height: 720}}));
    await importKag({data, project: target});
    const story = (await read(target, "Story/ja-JP/first.pxstory")).split("\n").filter((line) => !line.startsWith(";")).join("\n");
    const report = JSON.parse(await read(target, "docs/conversion-report.json")) as MiniReport;
    const result = await runCommand(["validate", "--json"], {cwd: target});
    return {story, report, validated: {exitCode: result.exitCode, output: result.stdout + result.stderr}};
  } finally { await rm(root, {recursive: true, force: true}); }
}

test("import kag: cond= on [jump], [call], [return] and [s] runs them only while it holds (finding 18)", async () => {
  const {story, validated} = await importScenario([
    "*start",
    "[eval exp=\"f.x = 0\"]",
    "Start.[p]",
    "[jump target=*skipped cond=\"f.x == 1\"]",
    "[call target=*sub cond=\"f.x == 1\"]",
    "[s cond=\"f.x == 1\"]",
    "[link target=*a]A[endlink]",
    "[s cond=\"f.x == 2\"]",
    "Not stopped.[p]",
    "[s]",
    "*a",
    "In a.[p]",
    "[s]",
    "*skipped",
    "Skipped.[p]",
    "[s]",
    "*sub",
    "[return cond=\"f.x == 0\"]",
    "Not returned.[p]",
    "[return]",
    ""].join("\n"));
  assert.match(story, /^\[if f_x == 1\]\n\[jump skipped\]\n\[endif\]$/mu);
  assert.match(story, /^\[if f_x == 1\]\n\[call sub\]\n\[endif\]$/mu);
  assert.match(story, /^\[if f_x == 1\]\n\[end\]\n\[endif\]$/mu);
  assert.match(story, /^\[if f_x == 0\]\n\[return\]\n\[endif\]\nNot returned\.$/mu);
  // A skipped [s] leaves its links for the next one, as in KAG.
  assert.match(story, /^\[if f_x == 2\]\n\[choice\]\n- A -> a\n\[endchoice\]\n\[endif\]\nNot stopped\.\n\[choice\]\n- A -> a\n\[endchoice\]$/mu);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: a link inside [if]/[elsif]/[else] shows only in its branch (finding 18)", async () => {
  const {story, validated} = await importScenario([
    "*start",
    "[eval exp=\"f.x = 1\"]",
    "[if exp=\"f.x == 0\"]",
    "[link target=*a]A[endlink]",
    "[elsif exp=\"f.x == 1\"]",
    "[link target=*b]B[endlink]",
    "[else]",
    "[link target=*c cond=\"f.y || f.z\"]C[endlink]",
    "[endif]",
    "[link target=*d]D[endlink]",
    "[s]",
    "*a",
    "[s]",
    "*b",
    "[s]",
    "*c",
    "[s]",
    "*d",
    "[s]",
    ""].join("\n"));
  const options = story.split("\n").filter((line) => line.startsWith("- "));
  assert.deepEqual(options, ["- A -> a if f_x == 0", "- B -> b if !(f_x == 0) && f_x == 1",
    "- C -> c if !(f_x == 0) && !(f_x == 1) && (f_y != 0 || f_z != 0)", "- D -> d"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: f.ＨＰ and f.HP stay two variables, the rename reported (finding 18)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "[eval exp=\"f.ＨＰ = 10\"]",
    "[eval exp=\"f.HP = 3\"]",
    "[emb exp=\"f.ＨＰ\"]/[emb exp=\"f.HP\"][p]",
    "[s]",
    ""].join("\n"));
  const renamed = report.renamed?.["f.ＨＰ"];
  assert.match(renamed ?? "", /^f_HP_[0-9a-f]{6}$/u);
  assert.equal(report.renamed?.["f.HP"], undefined, "the name written as Story spells it keeps it");
  assert.match(story, new RegExp(`^\\[set ${renamed}=10\\]\\n\\[set f_HP=3\\]\\n\\{${renamed}\\}/\\{f_HP\\}$`, "mu"));
  assert.deepEqual(report.approximated["variable.sameStoryName"]?.at, ["scenario/first.ks:2"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: an [s] whose links all go nowhere ends the story instead of aborting the import (review 11, item 8)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "Pick.[r]",
    "[link target=*nope]Dead link[endlink]",
    "[s]",
    ""].join("\n"));
  assert.doesNotMatch(story, /\[choice\]/u);
  assert.match(story, /^Pick\.\n\[end\]$/mu);
  assert.deepEqual(report.approximated["s.noOptions"]?.at, ["scenario/first.ks:3"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: [cm], [er] and [ct] erase the links collected so far (review 11, item 9)", async () => {
  const {story, validated} = await importScenario([
    "*start",
    "[link target=*a]Gone A[endlink]",
    "[cm]",
    "[link target=*b]Gone B[endlink]",
    "[er]",
    "[link target=*c]Gone C[endlink]",
    "[ct]",
    "[link target=*d]Kept[endlink]",
    "[s]",
    "*a", "A.[p]", "[s]", "*b", "B.[p]", "[s]", "*c", "C.[p]", "[s]", "*d", "D.[p]", "[s]",
    ""].join("\n"));
  assert.deepEqual(story.split("\n").filter((line) => line.startsWith("- ")), ["- Kept -> d"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: a jump to a called label calls it and returns (review 11, item 10)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "[call target=*sub]",
    "Back.[p]",
    "[jump target=*sub]",
    "*sub",
    "In sub.[p]",
    "[return]",
    ""].join("\n"));
  assert.match(story, /^\[call sub\]\nBack\.\n\[call sub\]\n\[return\]\n\[end\]\n\*sub$/mu);
  assert.deepEqual(report.approximated["jump.subroutine"]?.at, ["scenario/first.ks:4"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: two called labels jumping to one shared tail build (review 11, item 11)", async () => {
  const {story, validated} = await importScenario([
    "*start",
    "[call target=*sub_a]",
    "[call target=*sub_b]",
    "[s]",
    "*sub_a",
    "Sub A.[p]",
    "[jump target=*shared]",
    "*sub_b",
    "Sub B.[p]",
    "[jump target=*shared]",
    "*shared",
    "Shared tail.[p]",
    "[return]",
    ""].join("\n"));
  assert.match(story, /^\*sub_a\nSub A\.\n\[call shared\]\n\[return\]\n\[end\]\n\*sub_b\nSub B\.\n\[call shared\]\n\[return\]\n\[end\]\n\*shared$/mu);
  assert.doesNotMatch(validated.output, /pxscene|pxchoice/u);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: void and null read as the empty value and are reported; === void stays untranslated (review 11, item 12)", async () => {
  assert.throws(() => parseForeignExpression("f.x === void", "tjs", (name) => ({name})), /ever set/u);
  const {story, report, validated} = await importScenario([
    "*start",
    "[eval exp=\"f.x = 1\"]",
    "[eval exp=\"f.x = void\"]",
    "[if exp=\"f.x == null\"]",
    "Empty.[p]",
    "[endif]",
    "[if exp=\"f.x === void\"]",
    "Never set.[p]",
    "[endif]",
    "[s]",
    ""].join("\n"));
  assert.match(story, /^\[set f_x=0\]$/mu);
  assert.match(story, /^\[if f_x == 0\]$/mu);
  assert.match(story, /^\[if false\]\nNever set\.$/mu);
  assert.deepEqual(report.approximated["value.void"]?.at, ["scenario/first.ks:3", "scenario/first.ks:4"]);
  assert.ok(report.untranslated.blocks.some((block) => block.kind === "condition" && block.at === "scenario/first.ks:7" &&
    /ever set/u.test(block.reason ?? "")), JSON.stringify(report.untranslated.blocks));
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: after a jump the import cannot follow, the story stops instead of running on (review 11, item 13)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "[jump target=&f.dest]",
    "Not after a computed jump.[p]",
    "[jump target=*nowhere]",
    "Not after a jump to no label.[p]",
    "[s]",
    ""].join("\n"));
  assert.match(story, /^\*start\n\[end\]\nNot after a computed jump\.\n\[end\]\nNot after a jump to no label\.$/mu);
  const block = report.untranslated.blocks.find((item) => item.kind === "jump" && item.at === "scenario/first.ks:2");
  assert.match(block?.reason ?? "", /stops here/u);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: TyranoScript [glink] becomes a choice option (review 11, item 14)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "どうする？[p]",
    "[glink text=\"はい\" target=*yes color=blue]",
    "[glink text=\"いいえ\" target=*no cond=\"f.ok\"]",
    "[s]",
    "*yes", "はい。[p]", "[s]",
    "*no", "いいえ。[p]", "[s]",
    ""].join("\n"));
  assert.deepEqual(story.split("\n").filter((line) => line.startsWith("- ")), ["- はい -> yes", "- いいえ -> no if f_ok != 0"]);
  assert.deepEqual(report.approximated.glink?.at, ["scenario/first.ks:3", "scenario/first.ks:4"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("import kag: TyranoScript #name sets the speaker until the next # line (review 11, item 15)", async () => {
  const {story, report, validated} = await importScenario([
    "*start",
    "#あかね",
    "こんにちは。[p]",
    "まだあかね。[p]",
    "#",
    "地の文。[p]",
    "#やまと:smile",
    "やあ。[p]",
    "[s]",
    ""].join("\n"));
  assert.match(story, /^@あかね こんにちは。\n@あかね まだあかね。\n地の文。\n@やまと やあ。$/mu);
  assert.deepEqual(report.approximated["speaker.face"]?.at, ["scenario/first.ks:7"]);
  assert.equal(validated.exitCode, 0, validated.output);
});

test("prismatix import kag runs from the command line and refuses an unknown encoding", async () => {
  const {root, data, project: target} = await project();
  try {
    const result = await runCommand(["import", "kag", data, target, "--json"]);
    assert.equal(result.exitCode, 0, result.stderr);
    assert.equal((JSON.parse(result.stdout) as {imported: string; scenes: number}).scenes, 5);
    const refused = await runCommand(["import", "kag", data, target, "--encoding", "klingon", "--json"]);
    assert.equal(refused.exitCode, 1);
    assert.match(refused.stderr, /Unknown text encoding/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});
