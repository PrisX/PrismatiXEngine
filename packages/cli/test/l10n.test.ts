// The translation and voice workflow by line ID, as an author, a translator
// and a voice director use it (docs/localization.md): l10n add, export (CSV,
// XLIFF 2.0, XLIFF 1.2), import with its checks, status, a source line that
// changes after translation, voice script and voice check, and a
// pseudo-localised build.
import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, mkdir, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import test, {after, before} from "node:test";

const cli = resolve("dist/src/cli.js");

function run(args: readonly string[], cwd?: string) {
  const result = spawnSync(process.execPath, [cli, ...args, "--json"], {encoding: "utf8", ...(cwd === undefined ? {} : {cwd})});
  const lines = result.stdout.split(/\r?\n/u).filter((line) => line.startsWith("{"));
  const diagnostics = result.stderr.split(/\r?\n/u).filter((line) => line.startsWith("{"))
    .map((line) => JSON.parse(line) as {severity: string; code: string; message: string; hint?: string})
    .filter((item) => item.code !== undefined && !/^PXCLI110[23]$/u.test(item.code));
  let output: Record<string, unknown> | undefined;
  try { output = JSON.parse(result.stdout) as Record<string, unknown>; }
  catch { output = lines.length === 0 ? undefined : JSON.parse(lines.at(-1)!) as Record<string, unknown>; }
  return {status: result.status, output,
    diagnostics, stderr: result.stderr};
}

async function write(path: string, text: string): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, text, "utf8");
}

const story = [
  "*start",
  "[var gold=3]",
  "Hello {name}, you have {gold * 2} coins.[w] Really [b]bold[/b].",
  "@Mika Hi there [if gold > 2]rich[else]poor[/if] friend.",
  "[choice]",
  "- Go left",
  "  Left it is.",
  "- Go right",
  "  Right it is.",
  "[endchoice]",
  "[end]",
  ""].join("\n");

let root = "";
let project = "";

before(async () => {
  root = await mkdtemp(join(tmpdir(), "prismatix-l10n-"));
  project = join(root, "game");
  await write(join(project, "prismatix.json"), `${JSON.stringify({name: "Translated", id: "translated", defaultLocale: "en",
    supportedLocales: ["en"], resolution: {width: 1280, height: 720},
    localization: {maxCharacters: {choice: 12}}}, null, 2)}\n`);
  await write(join(project, "Story/main.pxstory"), story);
  await write(join(project, "Content/game.pxgame"), JSON.stringify({format: "PrismatiXGame", schemaRevision: 1,
    variables: [{name: "name", type: "string", default: "Aki", scope: "session"}], gallery: [], unlockables: []}));
  await write(join(project, "Content/Localization/en.json"), JSON.stringify({format: "PrismatiXLocale", schemaRevision: 1,
    locale: "en", strings: {"menu.start": "Start", "menu.left": "{count} left"}}));
  const ids = run(["ids", project, "--write"]);
  assert.equal(ids.status, 0, ids.stderr);
});

after(async () => { await rm(root, {recursive: true, force: true}); });

const csvRows = (text: string): string[][] => {
  const rows: string[][] = [];
  let row: string[] = [];
  let field = "";
  let quoted = false;
  for (let index = text.startsWith("﻿") ? 1 : 0; index < text.length; index += 1) {
    const character = text[index]!;
    if (quoted) {
      if (character === "\"" && text[index + 1] === "\"") { field += "\""; index += 1; }
      else if (character === "\"") quoted = false;
      else field += character;
    } else if (character === "\"") quoted = true;
    else if (character === ",") { row.push(field); field = ""; }
    else if (character === "\n") { row.push(field); rows.push(row); row = []; field = ""; }
    else if (character !== "\r") field += character;
  }
  return rows;
};
const csvText = (rows: readonly string[][]): string =>
  `﻿${rows.map((row) => row.map((cell) => /[",\n]/u.test(cell) ? `"${cell.replaceAll("\"", "\"\"")}"` : cell).join(","))
    .join("\r\n")}\r\n`;

const japanese: Readonly<Record<string, string>> = {
  "Hello {name}, you have {gold * 2} coins.[w] Really [b]bold[/b].": "{name}さん、{gold * 2}枚です。[w]本当に[b]太字[/b]。",
  "Hi there [if gold > 2]rich[else]poor[/if] friend.": "やあ、[if gold > 2]金持ち[else]貧乏[/if]な友よ。",
  "Go left": "左へ",
  "Go right": "右へ",
  "Left it is.": "左だ。",
  "Start": "はじめる",
  "{count} left": "残り{count}",
};

test("an author adds a language, exports for a translator, imports the translation and reads the status", async () => {
  const added = run(["l10n", "add", "ja", "--project", project]);
  assert.equal(added.status, 0, added.stderr);
  assert.deepEqual(added.output?.written, ["prismatix.json", "Content/Localization/ja.json"]);
  const empty = run(["l10n", "status", "--project", project]);
  assert.equal(empty.status, 0, empty.stderr);
  const [before] = empty.output?.locales as {locale: string; total: number; missing: number}[];
  assert.deepEqual([before!.locale, before!.total, before!.missing], ["ja", 8, 8]);
  // A playtest says the language shows lines in English.
  const validated = run(["validate", project]);
  assert.ok(validated.diagnostics.some((item) => item.code === "PXCLI1710" && item.message.includes("ja: 8 of 8")),
    validated.stderr);

  const csvPath = join(root, "ja.csv");
  const exported = run(["l10n", "export", "--locale", "ja", "--output", csvPath, "--project", project]);
  assert.equal(exported.status, 0, exported.stderr);
  assert.deepEqual([exported.output?.format, exported.output?.units, exported.output?.missing,
    exported.output?.changedSinceLastExport], ["csv", 8, 8, 8]);
  const rows = csvRows(await readFile(csvPath, "utf8"));
  const header = rows[0]!;
  assert.deepEqual(header.slice(0, 9), ["id", "file", "line", "kind", "group", "speaker", "before", "source", "target"]);
  const column = (name: string): number => header.indexOf(name);
  const mika = rows.find((row) => row[column("speaker")] === "Mika")!;
  assert.match(mika[column("before")]!, /^Hello \{name\}/u, "the line before is context");
  const options = rows.filter((row) => row[column("kind")] === "choice");
  assert.equal(options.length, 2);
  assert.equal(options[0]![column("group")], options[1]![column("group")], "one menu's options share a group");
  assert.equal(options[0]![column("max_characters")], "12");
  // The translator fills the target column; one line is left for later.
  for (const row of rows.slice(1)) row[column("target")] = japanese[row[column("source")]!] ?? "";
  await writeFile(csvPath, csvText(rows), "utf8");

  const imported = run(["l10n", "import", csvPath, "--project", project]);
  assert.equal(imported.status, 0, imported.stderr);
  assert.deepEqual([imported.output?.imported, imported.output?.empty, imported.output?.errors], [7, 1, 0]);
  const document = JSON.parse(await readFile(join(project, "Content/Localization/ja.json"), "utf8")) as
    {strings: Record<string, string>};
  const hello = rows.find((row) => row[column("source")]!.startsWith("Hello"))![column("id")]!;
  assert.equal(document.strings[hello], "{name}さん、{=0}枚です。[w]本当に[b]太字[/b]。", "stored as the Player reads it");
  assert.equal(document.strings[mika[column("id")]!], "やあ、[if=0]金持ち[else]貧乏[/if]な友よ。");
  assert.equal(document.strings["menu.start"], "はじめる");
  const status = run(["l10n", "status", "--locale", "ja", "--project", project]);
  assert.deepEqual(status.output, {sourceLocale: "en", units: 8, provisionalIds: 0, locales: [{locale: "ja", total: 8,
    translated: 7, stale: 0, missing: 1, orphaned: 0, files: [
      {file: "Story/main.pxstory", total: 6, translated: 5, stale: 0, missing: 1},
      {file: "Content/Localization/en.json", total: 2, translated: 2, stale: 0, missing: 0}]}]});
  // Importing the same file again changes nothing.
  const again = run(["l10n", "import", csvPath, "--project", project]);
  assert.deepEqual([again.output?.imported, again.output?.unchanged], [0, 7]);
});

test("import checks every line: placeholders, conditions, tags, IDs, limits; good lines are kept", async () => {
  const csvPath = join(root, "ja-bad.csv");
  assert.equal(run(["l10n", "export", "--locale", "ja", "--output", csvPath, "--project", project]).status, 0);
  const rows = csvRows(await readFile(csvPath, "utf8"));
  const column = (name: string): number => rows[0]!.indexOf(name);
  const bySource = (start: string) => rows.find((row) => row[column("source")]!.startsWith(start))!;
  bySource("Hello")[column("target")] = "{name}さん、枚です。[b]太字[/b]";          // lost {gold * 2}
  bySource("Hi there")[column("target")] = "[if gold > 2]金[/if][else]貧[b]";       // [else] outside, [b] new
  bySource("Go left")[column("target")] = "ずっとずっと左のほうへ行く";              // over 12 characters
  bySource("Right it is.")[column("target")] = "右だ。";                            // new, fine
  rows.push(["story-00000000000000ff", "", "", "", "", "", "", "Gone", "消えた"]);
  const before = await readFile(join(project, "Content/Localization/ja.json"), "utf8");
  await writeFile(csvPath, csvText(rows), "utf8");
  const checked = run(["l10n", "import", csvPath, "--check", "--project", project]);
  assert.equal(checked.status, 1);
  assert.equal(await readFile(join(project, "Content/Localization/ja.json"), "utf8"), before, "--check writes nothing");
  const imported = run(["l10n", "import", csvPath, "--project", project]);
  assert.equal(imported.status, 1, "errors fail the import");
  const codes = imported.diagnostics.map((item) => item.code);
  for (const code of ["PXL10N1102", "PXL10N1104", "PXL10N1101", "PXL10N1105", "PXCLI1707"])
    assert.ok(codes.includes(code), `${code} in ${codes.join(", ")}`);
  const lost = imported.diagnostics.find((item) => item.code === "PXL10N1102")!;
  assert.match(lost.message, /lost \{gold \* 2\}/u);
  assert.ok(lost.hint !== undefined && lost.hint.length > 0, "each problem says what to do");
  const document = JSON.parse(await readFile(join(project, "Content/Localization/ja.json"), "utf8")) as
    {strings: Record<string, string>};
  assert.equal(document.strings[bySource("Right it is.")[column("id")]!], "右だ。", "good lines are imported");
  assert.equal(document.strings[bySource("Go left")[column("id")]!], "ずっとずっと左のほうへ行く", "a long line is a warning");
  assert.equal(document.strings[bySource("Hello")[column("id")]!], "{name}さん、{=0}枚です。[w]本当に[b]太字[/b]。",
    "a rejected line keeps its translation");
});

test("an editor reads the units without a side effect, problems name their line, and a translation can be cleared", async () => {
  const recordPath = join(project, "Content/Localization/ja.l10n.json");
  const recordBefore = await readFile(recordPath, "utf8").catch(() => "");
  const units = run(["l10n", "units", "--locale", "ja", "--project", project]);
  assert.equal(units.status, 0, units.stderr);
  const listed = units.output?.units as {id: string; source: string; state: string; translation?: string}[];
  assert.equal(listed.length, 8);
  const start = listed.find((unit) => unit.id === "menu.start")!;
  assert.deepEqual([start.source, start.state, start.translation], ["Start", "translated", "はじめる"]);
  const csvPath = join(root, "ja-editor.csv");
  const exported = run(["l10n", "export", "--locale", "ja", "--output", csvPath, "--no-record", "--project", project]);
  assert.equal(exported.output?.recorded, false);
  assert.equal(await readFile(recordPath, "utf8").catch(() => ""), recordBefore, "units and export --no-record keep the record");
  // A problem's JSON names the line it is about.
  const rows = csvRows(await readFile(csvPath, "utf8"));
  const column = (name: string): number => rows[0]!.indexOf(name);
  const hello = rows.find((row) => row[column("source")]!.startsWith("Hello"))!;
  hello[column("target")] = "{name}さん";
  const startRow = rows.find((row) => row[column("id")] === "menu.start")!;
  startRow[column("target")] = "";
  await writeFile(csvPath, csvText(rows), "utf8");
  const checked = run(["l10n", "import", csvPath, "--check", "--project", project]);
  const lost = checked.diagnostics.find((item) => item.code === "PXL10N1102") as {id?: string} | undefined;
  assert.equal(lost?.id, hello[column("id")], "the diagnostic carries the line ID");
  assert.ok((checked.output?.problems as {id?: string; code: string}[]).some((problem) =>
    problem.id === hello[column("id")] && problem.code === "PXL10N1102"));
  // Without --clear-empty an empty cell leaves the translation; with it the translation goes.
  hello[column("target")] = "";
  await writeFile(csvPath, csvText(rows), "utf8");
  assert.equal(run(["l10n", "import", csvPath, "--project", project]).output?.cleared, 0);
  const strings = async () => (JSON.parse(await readFile(join(project, "Content/Localization/ja.json"), "utf8")) as
    {strings: Record<string, string>}).strings;
  assert.equal((await strings())["menu.start"], "はじめる");
  const cleared = run(["l10n", "import", csvPath, "--clear-empty", "--project", project]);
  assert.equal(cleared.status, 0, cleared.stderr);
  assert.ok((cleared.output?.cleared as number) >= 1);
  assert.equal((await strings())["menu.start"], undefined, "the line shows the source again");
  // Put it back for the tests after this one.
  startRow[column("target")] = "はじめる";
  hello[column("target")] = "{name}さん、{gold * 2}枚です。[w]本当に[b]太字[/b]。";
  await writeFile(csvPath, csvText(rows), "utf8");
  assert.equal(run(["l10n", "import", csvPath, "--project", project]).status, 0);
});

test("a source line edited after translation is stale: its old text is kept, export and XLIFF say so", async () => {
  await write(join(project, "Story/main.pxstory"),
    (await readFile(join(project, "Story/main.pxstory"), "utf8")).replace("- Go left", "- Go left quietly"));
  const synced = run(["ids", project, "--sync", "--write"]);
  assert.equal(synced.status, 0, synced.stderr);
  const status = run(["l10n", "status", "--locale", "ja", "--project", project]);
  const [ja] = status.output?.locales as {stale: number; translated: number}[];
  assert.equal(ja!.stale, 1);
  const xliffPath = join(root, "ja.xlf");
  const exported = run(["l10n", "export", "--locale", "ja", "--format", "xliff2", "--output", xliffPath, "--project", project]);
  assert.equal(exported.status, 0, exported.stderr);
  const xliff = await readFile(xliffPath, "utf8");
  assert.match(xliff, /version="2\.0" srcLang="en" trgLang="ja"/u);
  assert.match(xliff, /subState="prismatix:stale"/u);
  assert.match(xliff, /the translation was made for: Go left</u);
  assert.match(xliff, /<group id="choice-story-[0-9a-f]{16}" name="choice">/u);
  assert.match(xliff, /<ph id="\d+" dataRef="d\d+" disp="\{gold \* 2\}"\/>/u);
  assert.match(xliff, /<note category="changed">/u, "the changed line is marked changed since the last export");
  // The translator updates the stale line in the XLIFF; the rest comes back as it went.
  const updated = xliff.replace(/(<unit id="(story-[0-9a-f]{16})" name="choice"[^>]*>(?:(?!<\/unit>)[\s\S])*?Go left quietly(?:(?!<\/unit>)[\s\S])*?<target xml:space="preserve">)[^<]*(<\/target>)/u,
    "$1そっと左へ$3").replace(/(<segment state=")initial(" subState="prismatix:stale">(?:(?!<\/segment>)[\s\S])*?そっと左へ)/u,
    "$1translated$2");
  assert.notEqual(updated, xliff);
  const imported = run(["l10n", "import", xliffPath, "--project", project]);
  assert.equal(imported.status, 0, imported.stderr);
  const after = run(["l10n", "status", "--locale", "ja", "--project", project]);
  const [now] = after.output?.locales as {stale: number}[];
  assert.equal(now!.stale, 0);
});

test("XLIFF 1.2 goes out and back with its tags, and a line under a lost ID is found by its text", async () => {
  const path = join(root, "ja12.xlf");
  const exported = run(["l10n", "export", "--locale", "ja", "--output", path, "--project", project]);
  assert.equal(exported.output?.format, "xliff", "an .xlf output is XLIFF 1.2");
  const xliff = await readFile(path, "utf8");
  assert.match(xliff, /<xliff version="1\.2" xmlns="urn:oasis:names:tc:xliff:document:1\.2">/u);
  assert.match(xliff, /<bpt id="\d+">\[b\]<\/bpt>bold<ept id="\d+">\[\/b\]<\/ept>/u);
  assert.match(xliff, /maxwidth="12" size-unit="char"/u);
  // A tool wrote the first line back under another ID: its source finds the line.
  const hello = /<trans-unit id="(story-[0-9a-f]{16})"[^>]*restype="x-narration"[^>]*>\s*<source>Hello/u.exec(xliff)![1]!;
  const renamed = xliff.replaceAll(`"${hello}"`, "\"story-0000000000000abc\"");
  await writeFile(path, renamed, "utf8");
  const imported = run(["l10n", "import", path, "--project", project]);
  assert.equal(imported.status, 0, imported.stderr);
  assert.ok(imported.diagnostics.some((item) => item.code === "PXCLI1708"), imported.stderr);
  const document = JSON.parse(await readFile(join(project, "Content/Localization/ja.json"), "utf8")) as
    {strings: Record<string, string>};
  assert.equal(document.strings[hello], "{name}さん、{=0}枚です。[w]本当に[b]太字[/b]。");
  assert.equal(document.strings["story-0000000000000abc"], undefined);
});

/** A 16-bit PCM WAV: `seconds` of a sine at `level` (1 = full scale) after `silence` seconds. */
function wav(seconds: number, level: number, rate = 44100, silence = 0): Buffer {
  const frames = Math.round((seconds + silence) * rate);
  const data = Buffer.alloc(frames * 2);
  for (let frame = 0; frame < frames; frame += 1) {
    const t = frame / rate - silence;
    const value = t < 0 ? 0 : Math.max(-1, Math.min(1, level * 1.2 * Math.sin(2 * Math.PI * 220 * t)));
    data.writeInt16LE(Math.round(value * 32767), frame * 2);
  }
  const header = Buffer.alloc(44);
  header.write("RIFF", 0);
  header.writeUInt32LE(36 + data.length, 4);
  header.write("WAVEfmt ", 8);
  header.writeUInt32LE(16, 16);
  header.writeUInt16LE(1, 20);
  header.writeUInt16LE(1, 22);
  header.writeUInt32LE(rate, 24);
  header.writeUInt32LE(rate * 2, 28);
  header.writeUInt16LE(2, 32);
  header.writeUInt16LE(16, 34);
  header.write("data", 36);
  header.writeUInt32LE(data.length, 40);
  return Buffer.concat([header, data]);
}

test("voice script per character, and voice check: missing, orphaned, duplicate, silent, clipping, sample rate", async () => {
  const csvPath = join(root, "voice.csv");
  const script = run(["voice", "script", "--output", csvPath, "--project", project]);
  assert.equal(script.status, 0, script.stderr);
  assert.deepEqual([script.output?.lines, script.output?.characters], [1, ["Mika"]]);
  const rows = csvRows(await readFile(csvPath, "utf8"));
  assert.deepEqual(rows[0], ["character", "speaker", "id", "file", "line", "text", "notes", "before", "voice_file", "recorded"]);
  const mikaId = rows[1]![2]!;
  assert.equal(rows[1]![8], `Content/Audio/Voice/${mikaId}.ogg`);
  assert.equal(rows[1]![5], "Hi there rich/poor friend.");
  const html = run(["voice", "script", "--format", "html", "--narration", "--output", join(root, "voice.html"), "--project", project]);
  assert.equal(html.status, 0, html.stderr);
  const page = await readFile(join(root, "voice.html"), "utf8");
  assert.match(page, /<h2>Mika <small>1 line\(s\)<\/small><\/h2>/u);
  assert.match(page, /<h2>Narration <small>\d+ line\(s\)<\/small><\/h2>/u);

  const voice = join(project, "Content/Audio/Voice");
  await mkdir(join(voice, "ja"), {recursive: true});
  const narrationId = (await readFile(join(root, "ja.csv"), "utf8")).match(/story-[0-9a-f]{16}(?=,Story\/main\.pxstory,\d+,narration)/u)![0];
  await writeFile(join(voice, `${mikaId}.wav`), wav(1, 0.5));
  await writeFile(join(voice, `${mikaId}.ogg`), Buffer.from("OggS"));           // a second (and unreadable) file
  await writeFile(join(voice, `${narrationId}.wav`), wav(1, 1.5));               // clips
  await writeFile(join(voice, "take-07.wav"), wav(1, 0.5, 22050));                // no line, low rate
  await writeFile(join(voice, "ja", `${mikaId}.wav`), wav(1, 0.0001, 44100, 2)); // silent
  const checked = run(["voice", "check", "--project", project]);
  assert.equal(checked.status, 1, "problems fail the check");
  const sets = checked.output?.sets as {locale: string; missing: unknown[]; orphaned: string[];
    duplicates: {id: string}[]; problems: {file: string; kind: string}[]}[];
  const english = sets.find((set) => set.locale === "en")!;
  assert.deepEqual(english.orphaned, ["Content/Audio/Voice/take-07.wav"]);
  assert.deepEqual(english.duplicates.map((item) => item.id), [mikaId]);
  const kinds = english.problems.map((problem) => `${problem.file.slice(problem.file.lastIndexOf("/") + 1)}:${problem.kind}`);
  assert.ok(kinds.includes(`${narrationId}.wav:clipping`), kinds.join(" "));
  assert.ok(kinds.includes("take-07.wav:sampleRate"), kinds.join(" "));
  assert.ok(kinds.includes(`${mikaId}.ogg:unreadable`), kinds.join(" "));
  const japaneseSet = sets.find((set) => set.locale === "ja")!;
  assert.ok(japaneseSet.problems.some((problem) => problem.kind === "silent"), JSON.stringify(japaneseSet.problems));
  assert.ok(checked.diagnostics.some((item) => item.code === "PXCLI1711"));
  // Recorded lines ship: the voice folder is part of the build.
  const artifact = join(root, "artifact");
  const built = run(["build", project, "--artifact-only", "--output", artifact]);
  assert.equal(built.status, 0, built.stderr);
  const output = JSON.parse(await readFile(join(artifact, ".prismatix-output.json"), "utf8")) as {files: Record<string, string>};
  assert.ok(Object.hasOwn(output.files, `Content/Audio/Voice/${mikaId}.wav`), Object.keys(output.files).join(" "));
});

test("a pseudo-localised build shows every line accented and longer in every language", async () => {
  const artifact = join(root, "pseudo");
  const built = run(["build", project, "--artifact-only", "--pseudo-localize", "--output", artifact]);
  assert.equal(built.status, 0, built.stderr);
  for (const locale of ["en", "ja"]) {
    const document = JSON.parse(await readFile(join(artifact, `Content/Localization/${locale}.json`), "utf8")) as
      {strings: Record<string, string>};
    const lines = Object.entries(document.strings).filter(([key]) => key.startsWith("story-"));
    assert.ok(lines.length >= 6, `${locale}: ${lines.length} lines`);
    for (const [, text] of lines) assert.match(text, /^［.*·+］$/u);
    assert.match(document.strings["menu.left"] ?? "", /\{count\}/u, "placeholders stay");
    // The Player's own screen words too, from the language it shows them in.
    assert.match(document.strings["ui.title.start"] ?? "", /^［.*·+］$/u, `${locale}: stock text`);
  }
  const english = JSON.parse(await readFile(join(artifact, "Content/Localization/en.json"), "utf8")) as
    {strings: Record<string, string>};
  assert.ok(Object.values(english.strings).some((text) => text.includes("Hélló {name}") && text.includes("{=0}") &&
    text.includes("[b]bólđ[/b]")), JSON.stringify(english.strings));
  assert.match(english.strings["ui.title.start"]!, /Ñéw/u, "English stock words, accented");
});

test("an extension's own UI text is translated with the game and built into each language", async () => {
  const game = join(root, "with-extension");
  await write(join(game, "prismatix.json"), `${JSON.stringify({name: "Talk", id: "talk-game", defaultLocale: "en",
    supportedLocales: ["en", "ja"], resolution: {width: 1280, height: 720},
    extensions: ["Content/Extensions/talk/talk.pxextension"]}, null, 2)}\n`);
  await write(join(game, "Story/main.pxstory"), "*start\nHello.\n[end]\n");
  await write(join(game, "Content/Localization/en.json"), JSON.stringify({format: "PrismatiXLocale", schemaRevision: 1,
    locale: "en", strings: {}}));
  await write(join(game, "Content/Localization/ja.json"), JSON.stringify({format: "PrismatiXLocale", schemaRevision: 1,
    locale: "ja", strings: {}}));
  await write(join(game, "Content/Extensions/talk/talk.pxextension"), JSON.stringify({format: "PrismatiXExtension",
    schemaRevision: 1, language: "javascript", id: "talk", version: "1.0.0", requiredEngineVersion: ">=0.1.0 <0.2.0",
    entry: "main.js", capabilities: ["ui"], commands: [], actions: [],
    strings: {"ext.talk.hello": {en: "Hi from the extension", ja: "拡張から"}, "ext.talk.bye": {en: "Bye for now"}}}));
  await write(join(game, "Content/Extensions/talk/main.js"), "void Engine.GetUiData;\n");
  assert.equal(run(["ids", game, "--write"]).status, 0);
  const status = run(["l10n", "status", "--project", game]);
  assert.equal(status.status, 0, status.stderr);
  const [ja] = status.output?.locales as {total: number; translated: number; missing: number;
    files: {file: string; total: number; translated: number}[]}[];
  assert.deepEqual([ja!.total, ja!.translated, ja!.missing], [3, 1, 2]);
  assert.deepEqual(ja!.files.find((file) => file.file === "Content/Extensions/talk/talk.pxextension"),
    {file: "Content/Extensions/talk/talk.pxextension", total: 2, translated: 1, stale: 0, missing: 1});
  const csvPath = join(root, "talk-ja.csv");
  assert.equal(run(["l10n", "export", "--locale", "ja", "--only", "missing", "--output", csvPath, "--project", game]).status, 0);
  const rows = csvRows(await readFile(csvPath, "utf8"));
  const column = (name: string): number => rows[0]!.indexOf(name);
  assert.deepEqual(rows.slice(1).map((row) => row[column("id")]).sort(), ["ext.talk.bye", rows[1]![0]!].sort());
  for (const row of rows.slice(1)) row[column("target")] = row[column("id")] === "ext.talk.bye" ? "またね" : "こんにちは。";
  await writeFile(csvPath, csvText(rows), "utf8");
  const imported = run(["l10n", "import", csvPath, "--project", game]);
  assert.equal(imported.status, 0, imported.stderr);
  const artifact = join(root, "talk-artifact");
  assert.equal(run(["build", game, "--artifact-only", "--output", artifact]).status, 0);
  const read = async (locale: string) => (JSON.parse(await readFile(join(artifact, `Content/Localization/${locale}.json`),
    "utf8")) as {strings: Record<string, string>}).strings;
  const english = await read("en");
  const japaneseStrings = await read("ja");
  assert.deepEqual([english["ext.talk.hello"], english["ext.talk.bye"]], ["Hi from the extension", "Bye for now"]);
  assert.deepEqual([japaneseStrings["ext.talk.hello"], japaneseStrings["ext.talk.bye"]], ["拡張から", "またね"]);
});
