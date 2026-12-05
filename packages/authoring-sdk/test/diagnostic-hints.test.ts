import assert from "node:assert/strict";
import {readdirSync, readFileSync} from "node:fs";
import test from "node:test";

import {authorDiagnostic, compileProject, compileStory, compileStoryProject, diagnosticHints, holdsInternalName,
  parseStory, storyBracketLength} from "../src/index.js";
import type {AuthoringDiagnostic, GameDocument, StoryIndexDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1,
  variables: [{name: "affection", type: "integer", default: 0, scope: "session"},
    {name: "rate", type: "number", default: 0.5, scope: "session"}], gallery: [], unlockables: []};

function diagnostics(source: string): AuthoringDiagnostic[] {
  return [...compileStory(parseStory(source, "Story/hints.pxstory"), {documentId: "hints", game}).diagnostics];
}
function find(source: string, code: string): AuthoringDiagnostic {
  const found = diagnostics(source).find((item) => item.code === code);
  assert.ok(found, `${code} expected for ${JSON.stringify(source)}: ${JSON.stringify(diagnostics(source))}`);
  return found;
}

/**
 * The Story lines a hint shows: each `[command ...]` in it, and the whole
 * hint when it is one line of Story (an option, a label, a speaker line).
 * Templates with <placeholders> or ... are left out.
 */
export function shownStoryLines(hint: string): string[] {
  const lines: string[] = [];
  for (let index = hint.indexOf("["); index >= 0; index = hint.indexOf("[", index + 1)) {
    if (hint[index + 1] === "[" || hint[index - 1] === "[") continue;
    const length = storyBracketLength(hint, index);
    if (length === undefined) continue;
    const shown = hint.slice(index, index + length);
    // A command starts right after its [: `[ ]` in prose names the brackets.
    if (/^\[\S/u.test(shown) && !/<|\.\.\.|…/u.test(shown)) lines.push(shown);
    index += length - 1;
  }
  return lines;
}

/** Whether a line shown in a hint reads as Story: no syntax error of its own. */
function parses(line: string): boolean {
  // Syntax only: a closer such as [endchoice] shown alone has no block, which is not its fault.
  const syntax = new Set(["PXSTORY1011", "PXSTORY1012", "PXSTORY1013", "PXSTORY1015"]);
  return !parseStory(`${line}\n`, "Story/hint.pxstory").diagnostics.some((item) => syntax.has(item.code));
}

function assertWellFormed(code: string, hint: string): void {
  assert.ok(hint.trim().length > 0, `${code} has an empty hint`);
  assert.doesNotMatch(hint, /^\s+at\s|\n\s+at\s|\b[A-Za-z]*Error: |\.[jt]s:\d+/mu, `${code}: a stack trace in ${hint}`);
  assert.equal(holdsInternalName(hint), false, `${code}: an internal name in ${hint}`);
  for (const line of shownStoryLines(hint)) assert.ok(parses(line), `${code}: the hint shows ${line}, which does not parse`);
}

test("every Story and build code the SDK can report has a catalogue hint that is well-formed", () => {
  const sourceRoot = new URL("../../src/", import.meta.url);
  const cliRoot = new URL("../../../cli/src/", import.meta.url);
  const codes = new Set<string>();
  const walk = (root: URL): void => {
    for (const entry of readdirSync(root, {withFileTypes: true})) {
      if (entry.isDirectory()) walk(new URL(`${entry.name}/`, root));
      else if (entry.name.endsWith(".ts"))
        for (const match of readFileSync(new URL(entry.name, root), "utf8").matchAll(/"(PX(?:STORY|BUILD)\d{4})"/gu))
          codes.add(match[1]!);
    }
  };
  walk(sourceRoot);
  walk(cliRoot);
  assert.ok(codes.size > 250, `only ${codes.size} codes found`);
  const missing = [...codes].filter((code) => diagnosticHints[code] === undefined).sort();
  assert.deepEqual(missing, [], "codes without a hint in diagnostic-hints.ts");
  for (const [code, hint] of Object.entries(diagnosticHints)) assertWellFormed(code, hint);
  // A catalogue entry for a code nothing reports any more is stale.
  assert.deepEqual(Object.keys(diagnosticHints).filter((code) => !codes.has(code)), []);
});

test("the diagnostics the audit found without a hint now say what to type", () => {
  const cases: [string, string, RegExp][] = [
    ["[choice]\n- 行く -> a\n", "PXSTORY1241", /\[endchoice\]/u],
    ["[endchoice]\n", "PXSTORY1241", /Delete this line/u],
    ["[choice]\n[endchoice]\n", "PXSTORY1242", /- text -> label/u],
    ["[elseif affection > 1]\n", "PXSTORY1243", /\[if affection > 1\]/u],
    ["[if affection > 1]\n[else]\n[elseif affection > 2]\n[endif]\n", "PXSTORY1244", /above the \[else\]/u],
    ["[bg 公園\n", "PXSTORY1012", /^\[bg 公園\]$/u],
    ["[bg 公園] 夕方\n", "PXSTORY1012", /\[bg 公園\]\n夕方/u],
    ["[bg name=\"公園]\n", "PXSTORY1013", /\[bg name="公園"\]/u],
    ["@「湊」 こんにちは\n", "PXSTORY1015", /@湊 こんにちは/u],
    ["@\n", "PXSTORY1015", /@湊 text/u],
    ["*a\n*a\n", "PXSTORY1101", /already on line 1.*\*a_2/u],
    ["[add affection]\n", "PXSTORY1150", /\[add affection 1\]/u],
    ["[add affection 1.5]\n", "PXSTORY1150", /\[set affection = affection \+ 1\.5\]/u],
    ["[add rate 1]\n", "PXSTORY1151", /\[set rate = rate \+ 1\]/u],
    ["[endmacro]\n", "PXSTORY1190", /Delete this line/u],
    ["[macro greet]\nhi\n", "PXSTORY1190", /\[endmacro\]/u],
    ["[macro m]\n[var x=0]\n[endmacro]\n[m]\n", "PXSTORY1252", /Move \[var x=0\] out of the macro/u],
  ];
  for (const [source, code, expected] of cases) {
    const found = find(source, code);
    assert.match(found.hint ?? "", expected, `${code} for ${JSON.stringify(source)}: ${found.hint}`);
    assertWellFormed(code, found.hint!);
  }
});

test("[endchoice] with more after it is reported at that line, with the line as it should be", () => {
  const found = find("[choice]\n- 行く -> a\n[endchoice] ; done\n*a\n", "PXSTORY1241");
  assert.equal(found.span?.start.line, 3);
  assert.match(found.message, /line 3 has more after \[endchoice\]/u);
  assert.equal(found.hint, "[endchoice]   (put the comment on a line of its own: ; done)");
});

test("[break] and [continue] name both loops; a [for] loop's mistakes name [for]", () => {
  assert.match(find("[break]\n", "PXSTORY1292").message, /\[while\] or \[for\]/u);
  assert.match(find("[continue]\n", "PXSTORY1292").hint ?? "", /\[for item in list\]/u);
  const inFor = find("[var L=[]]\n[if affection > 0]\n[for item in L]\n[endif]\n[endfor]\n", "PXSTORY1290");
  assert.match(inFor.message, /inside a \[for\]/u);
  assert.match(inFor.hint ?? "", /\[endfor\]/u);
});

test("an unknown target never suggests a name holding an invisible character", () => {
  const typed = find("*ending\n[jump ending\u200b]\n", "PXSTORY1118").hint ?? "";
  assert.doesNotMatch(typed, /\u200b/u);
  assert.match(typed, /retype it as ending/u);
  const label = find("*ending\u200b\n[jump ending]\n", "PXSTORY1118").hint ?? "";
  assert.doesNotMatch(label, /\u200b/u);
  assert.match(label, /line 1 holds an invisible character; retype that line as \*ending/u);
});

test("a label named if is a conditional option's target", () => {
  const result = compileStory(parseStory("[choice]\n- 行く -> if if affection > 1\n[endchoice]\n[end]\n*if\n[end]\n"),
    {documentId: "if", game});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const option = result.runtimeIr!.operations.find((operation) => operation.kind === "choiceOption")!;
  assert.equal(option.arguments.target, "if");
  assert.ok(option.arguments.condition !== undefined);
});

test("[var] between [end] and a subroutine is not the story running into it", () => {
  const result = compileStory(parseStory("[call shop]\n[end]\n[var 所持金=0]\n*shop\n[return]\n"),
    {documentId: "var", game});
  assert.deepEqual(result.diagnostics.filter((item) => item.code === "PXSTORY1324"), []);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
});

test("[list.clear] and [table.clear] take only the list or table", () => {
  const list = find("[var L=[]]\n[list.clear L \"a\"]\n", "PXSTORY1310");
  assert.match(list.message, /takes only the list; "a" is left over/u);
  assert.match(list.hint ?? "", /^\[list\.clear L\]/u);
  const table = find("[var T={}]\n[table.clear T x y]\n", "PXSTORY1310");
  assert.match(table.message, /x y is left over/u);
  assert.equal(diagnostics("[var L=[]]\n[list.clear L]\n").length, 0);
});

test("a variable name may not start with a digit; a label may", () => {
  const declared = find("[var 2nd=0]\n", "PXSTORY1250");
  assert.match(declared.hint ?? "", /_2nd/u);
  assert.equal(diagnostics("*1章\n[jump 1章]\n").length, 0);
});

test("colliding labels in a project are named as written, never by the build's name", () => {
  const storyIndex: StoryIndexDocument = {format: "PrismatiXStoryIndex", schemaRevision: 1, id: "s",
    entryScene: "intro", chapters: [{id: "c", title: "C", scenes: ["intro", "other"]}],
    scenes: [{id: "intro", sources: {en: "intro.pxstory"}}, {id: "other", sources: {en: "other.pxstory"}}]};
  const result = compileStoryProject({storyIndex, locale: "en", sourceFiles: {
    "intro.pxstory": "*合流\nA\n*合流\nB\n[jump scene=other]\n", "other.pxstory": "*合流\nC\n[end]\n"}});
  const duplicate = result.diagnostics.find((item) => item.code === "PXSTORY1101");
  assert.ok(duplicate, JSON.stringify(result.diagnostics));
  assert.equal(duplicate.message, "Duplicate label: 合流");
  for (const item of result.diagnostics)
    assert.equal(holdsInternalName(`${item.message} ${item.hint ?? ""} ${item.details ?? ""}`), false, item.message);
});

test("a made-up name left in a message is shown as the author's name or in words", () => {
  const scrubbed = authorDiagnostic({severity: "error", code: "PXSTORY1118",
    message: "Unknown jump target: pxscene.label.b0b25c0123456789 and pxchoice.0123456789abcdef.body"},
  {get: (name) => name === "pxscene.label.b0b25c0123456789" ? "合流" : undefined});
  assert.equal(scrubbed.message, "Unknown jump target: 合流 and an option's body");
  assert.equal(scrubbed.hint, diagnosticHints.PXSTORY1118);
  const project = compileProject({project: "not a project", documents: {}});
  for (const item of project.diagnostics) assert.ok(item.hint !== undefined, `${item.code} without a hint`);
});
