import assert from "node:assert/strict";
import test from "node:test";

import {
  characterNameKey, characterTranslationUnits, compileStory, compileTranslation, isLineTranslationKey, operationTexts, displayTranslation, emptyTranslationRecord, joinStoryText, localeStatus,
  localeUnits, parseStory, parseXml, pseudoLocalize, readTranslationCsv, readXliff, splitStoryText,
  storyTranslationUnits, stringTranslationUnits, translationSourceHash, visibleText, writeTranslationCsv,
  writeXliff12, writeXliff2,
} from "../src/index.js";
import type {GameDocument, LocaleUnit, TranslationRecord, TranslationUnit} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1,
  variables: [{name: "gold", type: "integer", default: 3, scope: "session"},
    {name: "name", type: "string", default: "Aki", scope: "session"}], gallery: [], unlockables: []};

const story = [
  "*start",
  "Hello {name}, you have {gold * 2} coins.[w] Really [b]bold[/b] and [ruby=yomi]読[/ruby].",
  "@Mika Hi there [if gold > 2]rich[else]poor[/if] friend, 100% [[sure]].[nw]",
  "[choice]",
  "- Go left",
  "Left it is.",
  "- Go right with {gold} coins",
  "Right it is.",
  "[endchoice]",
  "[end]",
  ""].join("\n");

function units(): TranslationUnit[] {
  const compiled = compileStory(parseStory(story, "Story/main.pxstory"), {documentId: "l10n", game});
  assert.ok(compiled.valid, JSON.stringify(compiled.diagnostics));
  return storyTranslationUnits({runtimeIr: compiled.runtimeIr!, sourceMap: compiled.sourceMap!},
    {maxCharacters: {choice: 24}});
}

const byText = (list: readonly TranslationUnit[], start: string): TranslationUnit => {
  const found = list.find((unit) => visibleText(unit.pieces).startsWith(start));
  assert.ok(found, `a unit starting ${start}: ${list.map((unit) => visibleText(unit.pieces)).join(" | ")}`);
  return found;
};

test("Story text splits into text and codes and joins back unchanged", () => {
  for (const text of ["Hello {name}, [b]x[/b] [[literal]] {{brace}}", "[if=0]a[else]b[/if][w 500ms][nw]",
    "100% [ruby=よみ]読[/ruby]"]) assert.equal(joinStoryText(splitStoryText(text)), text);
  // A bracket that opens nothing is plain text, written back escaped.
  assert.equal(joinStoryText(splitStoryText("an [ unclosed and { open")), "an [[ unclosed and {{ open");
  const pieces = splitStoryText("a [b]x[/b] {=0} [[y]");
  assert.deepEqual(pieces.map((piece) => typeof piece === "string" ? piece : `${piece.role}:${piece.name}`),
    ["a ", "open:b", "x", "close:b", " ", "standalone:{}", " [y]"]);
});

test("one unit per line and option, by line ID, with speaker, context, choice group and authored tags", () => {
  const list = units();
  assert.deepEqual(list.map((unit) => unit.kind), ["narration", "dialogue", "choice", "choice", "narration", "narration"]);
  for (const unit of list) assert.match(unit.id, /^story-[0-9a-f]{16}$/u);
  const hello = byText(list, "Hello");
  assert.equal(joinStoryText(hello.pieces, "display"),
    "Hello {name}, you have {gold * 2} coins.[w] Really [b]bold[/b] and [ruby=yomi]読[/ruby].");
  assert.match(hello.source, /\{=0\}/u, "the source is as the Runtime reads it");
  const mika = byText(list, "Hi there");
  assert.equal(mika.speaker, "Mika");
  assert.equal(joinStoryText(mika.pieces, "display"), "Hi there [if gold > 2]rich[else]poor[/if] friend, 100% [[sure]].[nw]");
  assert.match(mika.before ?? "", /^Hello/u);
  const left = byText(list, "Go left");
  const right = byText(list, "Go right");
  assert.equal(left.group, left.id, "a menu is grouped under its first option");
  assert.equal(right.group, left.id);
  assert.equal(left.maxCharacters, 24);
  assert.equal(byText(list, "Left it").group, undefined);
});

test("a translation keeps every placeholder and condition, adds no tag and closes in order", () => {
  const list = units();
  const hello = byText(list, "Hello");
  const good = compileTranslation(hello, "{name}さん、{gold * 2}枚です。[w]本当に[b]太字[/b]と[ruby=yomi]読[/ruby]。");
  assert.deepEqual(good.issues, []);
  assert.equal(good.text, "{name}さん、{=0}枚です。[w]本当に[b]太字[/b]と[ruby=yomi]読[/ruby]。");
  assert.equal(displayTranslation(hello, good.text!), "{name}さん、{gold * 2}枚です。[w]本当に[b]太字[/b]と[ruby=yomi]読[/ruby]。");
  const lost = compileTranslation(hello, "{name}さん、枚です。本当に[b]太字[/b]。");
  assert.equal(lost.text, undefined);
  assert.ok(lost.issues.some((issue) => issue.code === "PXL10N1102" && issue.message.includes("{gold * 2}")));
  assert.ok(lost.issues.some((issue) => issue.code === "PXL10N1103" && issue.severity === "warning"));
  const extra = compileTranslation(hello, "{name} {gold * 2} [color=#ff0000]x[/color] [w] [b]y[/b] [ruby=yomi]z[/ruby]");
  assert.ok(extra.issues.some((issue) => issue.code === "PXL10N1101" && issue.message.includes("[color=#ff0000]")));
  const crossed = compileTranslation(hello, "{name} {gold * 2} [w] [b] [ruby=yomi] [/b] [/ruby]");
  assert.ok(crossed.issues.some((issue) => issue.code === "PXL10N1104"));
  const mika = byText(list, "Hi there");
  const conditions = compileTranslation(mika, "[if gold > 2]お金持ち[else]貧乏[/if]な友よ、[[本当]]。[nw]");
  assert.deepEqual(conditions.issues, []);
  assert.equal(conditions.text, "[if=0]お金持ち[else]貧乏[/if]な友よ、[[本当]]。[nw]");
  assert.ok(compileTranslation(mika, "[else]貧乏[if gold > 2]お金[/if][nw]").issues.some((issue) => issue.code === "PXL10N1104"));
  const left = byText(list, "Go left");
  const long = compileTranslation(left, "ひだりへ行く、ずっとずっと遠くまでひだりへ行く、ずっとずっと");
  assert.ok(long.text !== undefined && long.issues.some((issue) => issue.code === "PXL10N1105"));
  assert.deepEqual(compileTranslation(left, "  ").issues, [], "an empty translation is no translation");
});

function japanese(list: readonly TranslationUnit[]): {strings: Record<string, string>; record: TranslationRecord} {
  const hello = byText(list, "Hello");
  const left = byText(list, "Go left");
  const strings: Record<string, string> = {
    [hello.id]: compileTranslation(hello, "{name}さん、{gold * 2}枚。[w][b]太[/b][ruby=yomi]読[/ruby]").text!,
    [left.id]: "左へ"};
  const record: TranslationRecord = {...emptyTranslationRecord("ja"), units: {
    [hello.id]: {sourceHash: hello.sourceHash, source: hello.source},
    // Made for an older source: stale.
    [left.id]: {sourceHash: translationSourceHash("Go to the left"), source: "Go to the left"}}};
  return {strings, record};
}

test("status per locale and file: translated, stale (old source kept), missing; a moved line keeps its translation", () => {
  const list = units();
  const {strings, record} = japanese(list);
  const entries = localeUnits(list, {strings, record});
  const status = localeStatus("ja", entries, strings, record);
  assert.deepEqual({total: status.total, translated: status.translated, stale: status.stale, missing: status.missing,
    orphaned: status.orphaned}, {total: 6, translated: 1, stale: 1, missing: 4, orphaned: 0});
  assert.deepEqual(status.files, [{file: "Story/main.pxstory", total: 6, translated: 1, stale: 1, missing: 4}]);
  const stale = entries.find((entry) => entry.state === "stale")!;
  assert.equal(stale.previousSource, "Go to the left");
  assert.equal(stale.translation, "左へ", "the old translation is kept for reference");
  // The line got a new ID (no stable IDs, the line moved): found by its source.
  const hello = byText(list, "Hello");
  const moved = list.map((unit) => unit.id === hello.id ? {...unit, id: "story-00000000000000aa"} : unit);
  const after = localeUnits(moved, {strings, record});
  const found = after.find((entry) => entry.unit.id === "story-00000000000000aa")!;
  assert.equal(found.state, "translated");
  assert.equal(found.movedFrom, hello.id);
  assert.equal(localeStatus("ja", after, strings, record).orphaned, 0);
});

function roundTrip(entries: readonly LocaleUnit[], read: (entries: readonly LocaleUnit[]) => readonly {id: string; target: string}[]): void {
  const list = entries.map((entry) => entry.unit);
  const back = read(entries);
  assert.equal(back.length, entries.length);
  for (const entry of entries) {
    const row = back.find((item) => item.id === entry.unit.id);
    assert.ok(row, `row ${entry.unit.id}`);
    if (entry.translation === undefined) {
      assert.equal(row.target, "");
      continue;
    }
    const unit = list.find((item) => item.id === entry.unit.id)!;
    const compiled = compileTranslation(unit, row.target);
    assert.equal(compiled.text, entry.translation, `${entry.unit.id}: ${row.target}`);
  }
}

test("CSV round trip: tags in written form, choices, quotes and line breaks", () => {
  const list = units();
  const {strings, record} = japanese(list);
  const mika = byText(list, "Hi there");
  strings[mika.id] = compileTranslation(mika, "「[if gold > 2]金持ち[else]貧乏[/if]」, \"quoted\",\nnext[nw]").text!;
  const entries = localeUnits(list, {strings, record});
  const csv = writeTranslationCsv(entries);
  assert.ok(csv.startsWith("﻿id,file,line,kind,group,speaker,before,source,target,after,state,changed"));
  assert.match(csv, /\{gold \* 2\}/u, "placeholders as written");
  assert.match(csv, /previous_source/u);
  roundTrip(entries, () => readTranslationCsv(csv));
  const rows = readTranslationCsv(csv);
  assert.equal(rows.find((row) => row.id === byText(list, "Go left").id)?.state, "stale");
});

test("XLIFF 2.0 round trip: codes protected, choice groups, size restriction, stale state", () => {
  const list = units();
  const {strings, record} = japanese(list);
  const entries = localeUnits(list, {strings, record});
  const xliff = writeXliff2(entries, {sourceLocale: "en", targetLocale: "ja"});
  assert.match(xliff, /<xliff xmlns="urn:oasis:names:tc:xliff:document:2\.0"[^>]* version="2\.0" srcLang="en" trgLang="ja">/u);
  assert.match(xliff, /<group id="choice-story-[0-9a-f]{16}" name="choice">/u);
  assert.match(xliff, /slr:sizeRestriction="24"/u);
  assert.match(xliff, /<pc id="\d+" dataRefStart="d\d+" dataRefEnd="d\d+" dispStart="\[b\]" dispEnd="\[\/b\]">bold<\/pc>/u);
  assert.match(xliff, /<ph id="\d+" dataRef="d\d+" disp="\{gold \* 2\}"\/>/u);
  assert.match(xliff, /subState="prismatix:stale"/u);
  assert.match(xliff, /<note category="speaker">Mika<\/note>/u);
  parseXml(xliff);
  const read = readXliff(xliff);
  assert.equal(read.version, "2");
  assert.equal(read.targetLocale, "ja");
  roundTrip(entries, () => read.entries);
  // A tool that writes the target with <ph> only (no dataRef) still reads back.
  const hello = byText(list, "Hello");
  const edited = xliff.replace(/(<unit id="[^"]+"[^>]*>[\s\S]*?<target xml:space="preserve">)[\s\S]*?(<\/target>)/u,
    `$1訳<ph id="1" disp="{name}"/><ph id="2" disp="{gold * 2}"/><ph id="3" disp="[w]"/><pc id="4" dispStart="[b]" dispEnd="[/b]">太</pc>` +
    `<ph id="5" disp="[ruby=yomi]"/>読<ph id="6" disp="[/ruby]"/>$2`);
  const row = readXliff(edited).entries.find((entry) => entry.id === hello.id)!;
  assert.deepEqual(compileTranslation(hello, row.target).issues, []);
});

test("XLIFF 1.2 round trip: bpt/ept/ph carry the written tags, maxwidth and needs-review for stale", () => {
  const list = units();
  const {strings, record} = japanese(list);
  const entries = localeUnits(list, {strings, record});
  const xliff = writeXliff12(entries, {sourceLocale: "en", targetLocale: "ja", tool: "prismatix test"});
  assert.match(xliff, /<xliff version="1\.2" xmlns="urn:oasis:names:tc:xliff:document:1\.2">/u);
  assert.match(xliff, /<bpt id="\d+">\[b\]<\/bpt>bold<ept id="\d+">\[\/b\]<\/ept>/u);
  assert.match(xliff, /maxwidth="24" size-unit="char"/u);
  assert.match(xliff, /state="needs-review-translation"/u);
  assert.match(xliff, /<group id="choice-story-[0-9a-f]{16}" restype="x-choice">/u);
  const read = readXliff(xliff);
  assert.equal(read.version, "1.2");
  roundTrip(entries, () => read.entries);
  // A tool that turned the codes into <x/> and <g> references resolves them from the source.
  const hello = byText(list, "Hello");
  const pattern = new RegExp(`(<trans-unit id="${hello.id}"[\\s\\S]*?<target state="translated">)[\\s\\S]*?(</target>)`, "u");
  const sourceIds = [...(/<trans-unit id="[^"]+"[^>]*>\s*<source>([\s\S]*?)<\/source>/u.exec(xliff.slice(xliff.lastIndexOf("<trans-unit", xliff.indexOf(hello.id))))?.[1] ?? "")
    .matchAll(/<(ph|bpt) id="(\d+)">([^<]*)</gu)].map((match) => [match[1], match[2], match[3]]);
  const ph = (display: string) => sourceIds.find((item) => item[2] === display)![1];
  const edited = xliff.replace(pattern, `$1訳<x id="${ph("{name}")}"/><x id="${ph("{gold * 2}")}"/><x id="${ph("[w]")}"/>` +
    `<g id="${ph("[b]")}">太</g><g id="${ph("[ruby=yomi]")}">読</g>$2`);
  const row = readXliff(edited).entries.find((entry) => entry.id === hello.id)!;
  assert.deepEqual(compileTranslation(hello, row.target).issues, [], row.target);
});

test("captions, notices, a greyed-out option's reason and character names are units", () => {
  const source = ["*start", "[caption Three years ago]", "@Mika Hello.", "[notice Got the key]", "[choice]",
    "- Stay", "- Open -> if false else disabled \"Needs the key\"", "[endchoice]", "[end]", ""].join("\n");
  const compiled = compileStory(parseStory(source, "Story/main.pxstory"), {documentId: "l10n", game});
  assert.ok(compiled.valid, JSON.stringify(compiled.diagnostics));
  const list = storyTranslationUnits({runtimeIr: compiled.runtimeIr!, sourceMap: compiled.sourceMap!});
  assert.deepEqual(list.map((unit) => [unit.kind, unit.source]), [["caption", "Three years ago"], ["dialogue", "Hello."],
    ["notice", "Got the key"], ["choice", "Stay"], ["choice", "Open"], ["reason", "Needs the key"]]);
  const open = list.find((unit) => unit.source === "Open")!;
  const reason = list.find((unit) => unit.kind === "reason")!;
  assert.equal(reason.id, `${open.id}.reason`);
  assert.equal(reason.group, open.group, "a reason is in its option's menu");
  assert.ok(isLineTranslationKey(reason.id) && isLineTranslationKey(open.id) && !isLineTranslationKey("character.mika"));
  const caption = compiled.runtimeIr!.operations.find((operation) => operation.kind === "timeline")!;
  assert.deepEqual(operationTexts(caption), {[list[0]!.id]: "Three years ago"});
  // A character's name by its first plain alias, from its file in the source language.
  assert.equal(characterNameKey({id: "c1", aliases: ["美香", "mika"]}), "character.mika");
  assert.equal(characterNameKey({id: "c1", aliases: ["美香"]}), "character.c1");
  const names = characterTranslationUnits([{file: "Characters/mika.pxcharacter",
    character: {aliases: ["mika"], displayName: "Mika", displayNames: {ja: "ミカ"}}}], "ja");
  assert.deepEqual(names.map((unit) => [unit.id, unit.kind, unit.source]), [["character.mika", "name", "ミカ"]]);
  // A name key in the strings is not a UI string unit.
  assert.deepEqual(stringTranslationUnits({"character.mika": "Mika"}, "Content/Localization/en.json"), []);
});

test("UI strings are units too; Story line IDs in strings are not", () => {
  const list = stringTranslationUnits({"title.start": "Start", "menu.hint": "{count} left", "story-0123456789abcdef": "x"},
    "Content/Localization/en.json", {maxCharacters: {"title.start": 8}});
  assert.deepEqual(list.map((unit) => [unit.id, unit.kind, unit.maxCharacters]), [
    ["title.start", "string", 8], ["menu.hint", "string", undefined]]);
  assert.equal(compileTranslation(list[1]!, "残り{count}").text, "残り{count}");
});

test("pseudo-localisation lengthens and accents the text and keeps every code", () => {
  const text = "Hello {name}, [b]bold[/b] [if=0]rich[else]poor[/if].[w]";
  const pseudo = pseudoLocalize(text);
  assert.match(pseudo, /^［Hélló \{name\}, \[b\]bólđ\[\/b\] \[if=0\]ríçh\[else\]þóór\[\/if\]\.\[w\]·+］$/u);
  const codes = (value: string) => splitStoryText(value).filter((piece) => typeof piece !== "string")
    .map((piece) => typeof piece === "string" ? "" : piece.raw);
  assert.deepEqual(codes(pseudo), codes(text));
  assert.ok([...visibleText(splitStoryText(pseudo))].length >= [...visibleText(splitStoryText(text))].length * 1.4);
});
