// The lossless Story syntax (story-syntax-*.ts): every source comes back byte
// for byte, the blocks are what an editor shows, parseStory built on them
// reads exactly what it read before, edits touch only their block, and an
// incremental re-parse equals a full one.
//
// Corpus: test/fixtures/story-syntax (hand-written edge cases, recovery from
// invalid Story, mixed line endings, and the sources the SDK's own tests
// parse), the engine's .pxstory files, and every ```pxstory block of the docs.

import assert from "node:assert/strict";
import {readdirSync, readFileSync} from "node:fs";
import test from "node:test";

import {
  decodeStoryArgValue, isMalformedSpeakerLine, isStoryName, parseStory, parseStoryArgs, parseStoryCst, printStoryCst, readStoryParam,
  renderStoryBlock, reparseStoryCst, storyBlockLines, storySpeakerScopes, storySyntaxRevision, storySyntaxSdkVersion,
  unknownStoryArgs, withStoryBlockChanges, writeStoryParam,
} from "../src/index.js";
import type {StoryArg, StoryBlock, StoryBlockKind, StoryCommandBlock, StoryCommandLayout, StoryNode,
  StorySyntaxDocument} from "../src/index.js";
import * as syntaxEntry from "../src/story-syntax.js";
import {referenceParseStory} from "./story-parse-reference.js";

interface Fixture {
  readonly name: string;
  readonly source: string;
}

const repository = new URL("../../../../", import.meta.url);
const fixtures = new URL("../../test/fixtures/story-syntax/", import.meta.url);

function folder(name: string): Fixture[] {
  const directory = new URL(`${name}/`, fixtures);
  return readdirSync(directory).filter((file) => file.endsWith(".pxstory")).sort()
    .map((file) => ({name: `${name}/${file}`, source: readFileSync(new URL(file, directory), "utf8")}));
}

function snippets(): Fixture[] {
  const byFile = JSON.parse(readFileSync(new URL("sdk-test-snippets.json", fixtures), "utf8")) as Record<string, string[]>;
  return Object.entries(byFile).flatMap(([file, sources]) => sources.map((source, index) => ({name: `${file}#${index}`, source})));
}

/** The engine's own Story files: samples, templates, test fixtures and golden inputs. */
function engineFiles(): Fixture[] {
  const found: Fixture[] = [];
  const visit = (relative: string): void => {
    for (const entry of readdirSync(new URL(relative, repository), {withFileTypes: true})) {
      if (entry.isDirectory()) {
        if (!["node_modules", "dist", "out", ".git"].includes(entry.name)) visit(`${relative}${entry.name}/`);
      } else if (entry.name.endsWith(".pxstory")) {
        found.push({name: `${relative}${entry.name}`, source: readFileSync(new URL(`${relative}${entry.name}`, repository), "utf8")});
      }
    }
  };
  for (const root of ["Contracts/fixtures/", "PrismatiXEngine/Tests/Fixtures/", "Samples/", "packages/cli/templates/",
    "packages/vscode-pxstory/test/"]) visit(root);
  return found.sort((a, b) => a.name.localeCompare(b.name));
}

/** Every ```pxstory block of the docs and READMEs. */
function docExamples(): Fixture[] {
  const files = ["README.md", "packages/authoring-sdk/README.md",
    ...readdirSync(new URL("docs/", repository)).filter((file) => file.endsWith(".md")).map((file) => `docs/${file}`)];
  return files.flatMap((file) => [...readFileSync(new URL(file, repository), "utf8").replace(/\r\n/gu, "\n")
    .matchAll(/```pxstory\n([\s\S]*?)```/gu)].map((match, index) => ({name: `${file}#${index + 1}`, source: match[1]!})));
}

/** Large inputs, generated: very long lines, a long continuation chain, many lines. */
function generated(): Fixture[] {
  const words = (count: number) => Array.from({length: count}, (_, at) => `word${at}`).join(" ");
  return [
    {name: "long narration", source: `${words(3000)}\n`},
    {name: "long dialogue", source: `@mira ${words(3000)}\n`},
    {name: "long command", source: `[bg room ${Array.from({length: 2000}, (_, at) => `k${at}=v${at}`).join(" ")}]\n`},
    {name: "long continuation", source: `${Array.from({length: 2000}, (_, at) => `line ${at}\\`).join("\n")}\nend\n`},
    {name: "many lines", source: Array.from({length: 3000}, (_, at) =>
      at % 7 === 0 ? "" : at % 7 === 1 ? "@guide" : at % 11 === 0 ? "[bg room]" : `第 ${at} 行。`).join("\n")},
  ];
}

const corpus = (): Fixture[] => [...folder("edge"), ...folder("recovery"), ...folder("mixed-eol"), ...snippets(),
  ...engineFiles(), ...docExamples(), ...generated()];

const withCrlf = (source: string): string => (source.includes("\r") ? source : source.replace(/\n/gu, "\r\n"));
const withBom = (source: string): string => (source.startsWith("﻿") ? source : `﻿${source}`);
const withoutFinalNewline = (source: string): string => source.replace(/\r?\n$/u, "");

function variants(fixture: Fixture): Fixture[] {
  const list: Fixture[] = [];
  const add = (label: string, source: string): void => {
    if (source !== fixture.source) list.push({name: `${fixture.name} (${label})`, source});
  };
  add("crlf", withCrlf(fixture.source));
  add("bom", withBom(fixture.source));
  add("no final newline", withoutFinalNewline(fixture.source));
  add("crlf, bom, no final newline", withoutFinalNewline(withBom(withCrlf(fixture.source))));
  return list;
}

const roundTrip = (source: string): string => printStoryCst(parseStoryCst(source));
const kinds = (source: string): StoryBlockKind[] => parseStoryCst(source).blocks.map((block) => block.kind);
const preview = (source: string): string => JSON.stringify(source.length > 80 ? `${source.slice(0, 80)}…` : source);
const fixture = (name: string): string => {
  const found = [...folder("edge"), ...folder("recovery"), ...folder("mixed-eol")].find((item) => item.name.endsWith(`/${name}.pxstory`));
  assert.ok(found, name);
  return found.source;
};

/** A small deterministic random generator, so a failure can be replayed. */
function random(seed: number): () => number {
  let state = seed >>> 0;
  return () => {
    state = (state * 1664525 + 1013904223) >>> 0;
    return state / 2 ** 32;
  };
}

/** Random sources made of the corpus' own lines, damaged here and there, with mixed endings. */
function soups(seed: number, count: number): string[] {
  const next = random(seed);
  const pick = <T>(list: readonly T[]): T => list[Math.floor(next() * list.length)]!;
  const lines = [...new Set(corpus().flatMap((item) => item.source.replace(/\r/gu, "").split("\n")).filter((line) => line.length < 100))];
  const glyphs = ["[", "]", "\"", "'", "\\", "@", "*", ";", "-", ">", " ", "{", "}", "=", "\t", "「", "(", "　", "if ", "->",
    "﻿", "\r", "\u0001"];
  const damage = (line: string): string => {
    let result = line;
    for (let times = 1 + Math.floor(next() * 3); times > 0; times -= 1) {
      const at = Math.floor(next() * (result.length + 1));
      result = next() < 0.6 ? result.slice(0, at) + pick(glyphs) + result.slice(at) : result.slice(0, at) + result.slice(at + 1);
    }
    return result;
  };
  return Array.from({length: count}, () => {
    const mixed = next() < 0.3;
    const eol = next() < 0.3 ? "\r\n" : "\n";
    const body = Array.from({length: 1 + Math.floor(next() * 8)}, () => (next() < 0.6 ? damage(pick(lines)) : pick(lines)))
      .map((line, at, all) => `${line}${at < all.length - 1 ? (mixed ? pick(["\n", "\r\n"]) : eol) : ""}`).join("");
    return (next() < 0.1 ? "﻿" : "") + body + (next() < 0.7 ? eol : "");
  });
}

// Round trip ---------------------------------------------------------------------

test("the corpus is there", () => {
  assert.ok(folder("edge").length >= 100, "edge fixtures");
  assert.ok(folder("recovery").length >= 10, "recovery fixtures");
  assert.ok(folder("mixed-eol").length >= 3, "mixed line ending fixtures");
  assert.ok(snippets().length >= 600, "SDK test sources");
  assert.ok(engineFiles().length >= 10, "engine Story files");
  assert.ok(docExamples().length >= 20, "docs examples");
});

test("printStoryCst(parseStoryCst(x)) === x over the corpus and its CRLF, BOM and no-final-newline variants", () => {
  const failed = corpus().flatMap((item) => [item, ...variants(item)])
    .filter((item) => roundTrip(item.source) !== item.source).map((item) => item.name);
  assert.deepEqual(failed, []);
});

test("random line soups with mixed line endings round-trip", () => {
  const failed = soups(20241028, 4000).filter((source) => roundTrip(source) !== source).map(preview);
  assert.deepEqual(failed, []);
});

test("mixed line endings keep each line's ending", () => {
  for (const item of folder("mixed-eol")) {
    const document = parseStoryCst(item.source);
    assert.equal(printStoryCst(document), item.source, item.name);
    assert.ok(document.blocks.some((block) => block.eols !== undefined), `${item.name} records the odd endings`);
  }
  const document = parseStoryCst("a\r\nb\nc\r\nd\r\n");
  assert.equal(document.eol, "\r\n");
  assert.deepEqual(document.blocks.map((block) => block.eols ?? null), [null, ["\n"], null, null]);
});

test("the document remembers the file's shape", () => {
  const shape = (source: string): Pick<StorySyntaxDocument, "eol" | "bom" | "finalNewline"> => {
    const {eol, bom, finalNewline} = parseStoryCst(source);
    return {eol, bom, finalNewline};
  };
  assert.deepEqual(shape("a\nb\n"), {eol: "\n", bom: false, finalNewline: true});
  assert.deepEqual(shape("a\r\nb"), {eol: "\r\n", bom: false, finalNewline: false});
  assert.deepEqual(shape("﻿a\r\n"), {eol: "\r\n", bom: true, finalNewline: true});
  assert.deepEqual(shape(""), {eol: "\n", bom: false, finalNewline: false});
  assert.deepEqual(shape("﻿"), {eol: "\n", bom: true, finalNewline: false});
  assert.deepEqual(shape("\n"), {eol: "\n", bom: false, finalNewline: true});
  // Mostly CRLF: new lines get CRLF.
  assert.equal(shape("a\r\nb\r\nc\n").eol, "\r\n");
  assert.equal(shape("a\nb\nc\r\n").eol, "\n");
});

test("an empty file and a lone line break are one blank line each; n line breaks are n blank lines", () => {
  assert.deepEqual(kinds(""), ["blank"]);
  assert.deepEqual(kinds("\n"), ["blank"]);
  assert.deepEqual(kinds("\r\n"), ["blank"]);
  assert.deepEqual(kinds("\n\n"), ["blank", "blank"]);
});

// One grammar: parseStory reads its nodes from the blocks ---------------------

/** Nodes compared field by field, with their spans. */
const comparable = (nodes: readonly StoryNode[]) => JSON.stringify(nodes);

test("parseStory equals the parser it replaced over the corpus, its variants and random soups", () => {
  const failed: string[] = [];
  // Grammar added after the freeze, which the old parser cannot read: timed
  // choice blocks ([choice duration=5s default=1]) and greyed-out options
  // (`- a -> b if x else disabled`). story-choice-timing.test.ts covers them.
  const newerGrammar = (source: string): boolean =>
    /^\s*\[choice\s+[A-Za-z]+=/mu.test(source) && !/^\s*\[choice\s+text=/mu.test(source) ||
    /^\s*-.*->.*\sif\s.*\selse\s+(?:disabled|hide)\b/mu.test(source) ||
    // [while] takes an expression like [if], not name=value arguments.
    /^\s*\[while\s.*=/mu.test(source) ||
    // A line opening with [w], [nw] or [extend] is prose now.
    /^\s*\[(?:w|nw|extend)\]/mu.test(source) ||
    // Choice blocks read options' bodies up to the next option or [endchoice].
    /^\s*\[choice\s*\]\s*$/mu.test(source) ||
    // Generated identities leave every line's leading whitespace out (formatStory never changes them).
    /^[^\S\n]+/mu.test(source) ||
    // Options without a target and [set]/[add] lines under an option.
    /^\s*-(?!.*->).*\S/mu.test(source) || /^\s*\[(?:set|add)\s/mu.test(source) ||
    // Any tag closed on its own line is text; `[shake]text` (or `[shake] text`) says how to write it.
    /^\s*\[([a-z][a-z0-9-]*)(?:\s[^\]\n]*)?\].*\[\/\1\]/mu.test(source) ||
    /^\s*\[shake(?:\s[^\]\n]*)?\][^\S\r\n]*[^[\s]/mu.test(source) ||
    // A line opening with [[, [u], [s], [link=...] or an inline [if]...[/if] is text.
    /^\s*\[(?:\[|\/?[us]\]|\/?link|if\s[^\]]*\].*\[\/if\])/mu.test(source) ||
    // `*name x=1` is a subroutine label with parameters; [return value].
    /^[^\S\n]*\*[ \t]*[^ \t\n]+[ \t]+[^ \t\n]/mu.test(source) || /^\s*\[return\s+\S/mu.test(source) ||
    // Names are read in NFKC now (`…` is `...`, `ＡＢＣ` is `ABC`).
    source.split("\n").some((line) => /^\s*[*@]/u.test(line) && line.normalize("NFKC") !== line.normalize("NFC")) ||
    // Identities no longer depend on line endings or trailing spaces, and a
    // BOM is read past (the identity normalization test covers them).
    /[^\S\n](?:\n|$)/u.test(source) || source.startsWith("﻿") ||
    // Input-method slips are warned (PXSTORY1294): full-width brackets and dashes.
    /^\s*［|^\s*[－‐‑‒–—―−][\s　]/mu.test(source) ||
    // `-- text` is the escape for text that starts with `- `, on a first or
    // a continued line, shown with one hyphen fewer (isStoryOptionEscape).
    /^\s*--/mu.test(source) ||
    // Words after an option's label are an error, not ignored.
    /^\s*-[^\n]*->[ \t]*[^\s=]+[ \t]+(?!if\b|scene=)\S/mu.test(source) ||
    // A quoted argument holds `=` as text ([caption "1 = 2"]), not a name.
    /^\s*\[[^\]\n]*\s"[^"\n]*=/mu.test(source);
  // Labels became names in any language after the freeze (PXSTORY1010 now
  // reports what isStoryName refuses, with a hint): compared on their own.
  // Every diagnostic carries a hint now (diagnostic-hints.ts): compared without them.
  const withoutLabelRule = (diagnostics: readonly {code: string; hint?: string}[]) =>
    JSON.stringify(diagnostics.filter((item) => item.code !== "PXSTORY1010").map(({hint: _hint, ...item}) => item));
  const check = (name: string, source: string, path?: string): void => {
    if (newerGrammar(source)) return;
    const now = parseStory(source, path);
    const before = referenceParseStory(source, path);
    const badLabels = now.nodes.filter((node) => node.kind === "label" && !isStoryName(node.name ?? "")).length;
    if (comparable(now.nodes) !== comparable(before.nodes) ||
        withoutLabelRule(now.diagnostics) !== withoutLabelRule(before.diagnostics) ||
        now.diagnostics.filter((item) => item.code === "PXSTORY1010").length !== badLabels)
      failed.push(`${name}: ${preview(source)}`);
  };
  for (const item of corpus()) for (const variant of [item, ...variants(item)]) check(variant.name, variant.source, "Story/x.pxstory");
  soups(7, 4000).forEach((source, index) => check(`soup #${index}`, source));
  assert.deepEqual(failed, []);
});

interface ViewNode {
  kind: string;
  line: number;
  name?: string;
  text?: string;
  args?: [string | null, string][];
}

const pairs = (args: readonly StoryArg[] | readonly {name?: string; raw: string}[] | null | undefined): [string | null, string][] =>
  (args ?? []).map((arg) => [arg.name ?? null, arg.raw]);
const speakerName = (written: string): string => (written.startsWith("\"") ? decodeStoryArgValue(written) : written);

/** Blocks without their (per-parse) identities, an option's body's blocks too. */
function withoutIds(blocks: readonly StoryBlock[]): unknown[] {
  return blocks.map(({id: _id, ...rest}) => rest.kind !== "choice" ? rest
    : {...rest, items: rest.items.map((item) => item.body === undefined ? item : {...item, body: withoutIds(item.body)})});
}

/** The nodes parseStory reports, read from the blocks an editor shows. */
function blockView(source: string): ViewNode[] {
  return blocksView(parseStoryCst(source).blocks, 1);
}

/** The view of `blocks`, whose first line is `first` (an option's body is read the same way). */
function blocksView(blocks: readonly StoryBlock[], first: number): ViewNode[] {
  const scopes = storySpeakerScopes(blocks);
  const lines: number[] = [];
  for (let at = first, index = 0; index < blocks.length; at += blocks[index]!.lines.length, index += 1) lines.push(at);
  return blocks.flatMap((block, index): ViewNode[] => {
    const line = lines[index]!;
    switch (block.kind) {
      case "blank":
        return [];
      case "comment":
        return [{kind: "comment", line, text: block.text}];
      case "label":
        // `*name x=1`: parseStory reads the parameters as the label's arguments.
        return [{kind: "label", line, name: block.name.split(/[ \t]/u, 1)[0]!}];
      case "narration": {
        const speaker = scopes[index];
        return [speaker === null || speaker === undefined || isMalformedSpeakerLine(block)
          ? {kind: "narration", line, text: block.text}
          : {kind: "dialogue", line, name: speakerName(speaker), text: block.text}];
      }
      case "dialogue":
        return [{kind: block.text === "" ? "speaker" : "dialogue", line, name: speakerName(block.speaker),
          ...(block.text === "" ? {} : {text: block.text}), ...(block.options && block.text !== "" ? {args: pairs(block.options)} : {})}];
      case "speaker": {
        const result: ViewNode[] = [{kind: "speaker", line, name: speakerName(block.speaker)}];
        let at = line + 1;
        for (const text of block.texts) {
          result.push({kind: "dialogue", line: at, name: speakerName(block.speaker), text});
          at += text.split("\n").length;
        }
        return result;
      }
      case "command":
        return [{kind: "command", line, name: block.name, args: pairs(block.args)}];
      case "macro":
      case "credits":
        return [{kind: "command", line, name: block.kind, args: pairs(block.args), text: block.body.join("\n")}];
      case "choice": {
        // The block's settings travel on its first option.
        // An option's body follows it.
        let firstOption = true;
        return block.items.flatMap((item) => {
          // A line that does not read as an option is reported; its body is still read.
          if (!item.option) return blocksView(item.body ?? [], line + item.line! + 1);
          const flow = pairs(parseStoryArgs(item.option.target));
          const settings = firstOption ? pairs(block.args).filter(([name]) => name === "duration" || name === "default") : [];
          firstOption = false;
          return [{kind: "command", line: line + item.line!, name: "choice", args: [["text", item.option.text] as [string, string],
            ...flow, ...(item.option.condition === null ? [] : [["if", item.option.condition] as [string, string]]),
            ...(item.option.disabled === true ? [["else", "disabled"] as [string, string]] : []),
            ...(typeof item.option.reason === "string" ? [["reason", JSON.stringify(item.option.reason)] as [string, string]] : []),
            ...settings]}, ...blocksView(item.body ?? [], line + item.line! + 1)];
        });
      }
    }
  });
}

function nodeView(source: string): {nodes: ViewNode[]; errorLines: Set<number>} {
  const document = parseStory(source);
  const errorLines = new Set<number>();
  for (const item of document.diagnostics)
    if (item.severity === "error" && item.span) for (let at = item.span.start.line; at <= item.span.end.line; at += 1) errorLines.add(at);
  const nodes = document.nodes.map((node): ViewNode => {
    const line = node.span.start.line;
    switch (node.kind) {
      case "comment":
      case "narration":
        return {kind: node.kind, line, text: node.text ?? ""};
      case "label":
      case "speaker":
        return {kind: node.kind, line, name: node.name ?? ""};
      case "dialogue":
        return {kind: node.kind, line, name: node.name ?? "", text: node.text ?? "", ...(node.options ? {args: pairs(node.options)} : {})};
      default:
        return {kind: "command", line, name: node.name ?? "", args: pairs(node.arguments),
          ...(node.text === undefined ? {} : {text: node.text})};
    }
  });
  return {nodes, errorLines};
}

/** Where the blocks and parseStory disagree, outside lines with an error. */
function viewDivergence(item: Fixture): string | undefined {
  const theirs = nodeView(item.source);
  const ours = blockView(item.source).filter((node) => !theirs.errorLines.has(node.line));
  const expected = theirs.nodes.filter((node) => !theirs.errorLines.has(node.line));
  for (let index = 0; index < Math.max(ours.length, expected.length); index += 1) {
    if (JSON.stringify(ours[index]) !== JSON.stringify(expected[index]))
      return `${item.name}, node ${index + 1}\n    blocks:     ${JSON.stringify(ours[index])}\n    parseStory: ${JSON.stringify(expected[index])}`;
  }
  return undefined;
}

test("the blocks an editor shows read as the nodes parseStory reports", () => {
  const failed = corpus().flatMap((item) => [item, ...variants(item)]).flatMap((item) => viewDivergence(item) ?? []);
  assert.deepEqual(failed, []);
});

// Blocks -------------------------------------------------------------------------

test("a scene reads as the blocks an editor shows", () => {
  const scene = fixture("scene-lf");
  assert.deepEqual(kinds(scene), [
    "comment", "label", "command", "command", "dialogue", "narration", "blank", "speaker", "blank", "choice", "label", "command",
  ]);
  const blocks = parseStoryCst(scene).blocks;
  const find = <K extends StoryBlockKind>(kind: K): Extract<StoryBlock, {kind: K}> =>
    blocks.find((block): block is Extract<StoryBlock, {kind: K}> => block.kind === kind)!;
  assert.equal(find("comment").text, "A small scene used to compare line endings.");
  assert.equal(find("label").name, "start");
  const dialogue = find("dialogue");
  assert.deepEqual([dialogue.speaker, dialogue.text, dialogue.options], ["mira", "Good morning!", null]);
  assert.deepEqual(find("speaker").texts, ["Did you finish it?", "I stayed up all night."]);
  assert.deepEqual(find("choice").items.map((item) => item.option), [
    {text: "Yes", target: "done", condition: null},
    {text: "Not yet", target: "later", condition: null},
  ]);
  assert.deepEqual(storyBlockLines(parseStoryCst(scene)).slice(0, 3), [1, 2, 3]);
});

test("the same scene with CRLF, a BOM or no final newline has the same blocks", () => {
  const scene = fixture("scene-lf");
  const shape = (source: string): unknown[] => withoutIds(parseStoryCst(source).blocks);
  assert.deepEqual(shape(withCrlf(scene)), shape(scene));
  assert.deepEqual(shape(withBom(scene)), shape(scene));
  assert.deepEqual(shape(withoutFinalNewline(scene)), shape(scene));
});

test("a quoted speaker name keeps its quotes; a backslash continues prose only after an odd run", () => {
  const dialogue = parseStoryCst("@\"Old Man\" Hello.\n@\"a\\\"b\"「x」\n").blocks;
  assert.deepEqual(dialogue.map((block) => block.kind === "dialogue" && block.speaker), ["\"Old Man\"", "\"a\\\"b\""]);
  const blocks = parseStoryCst(fixture("continuation-odd-even")).blocks;
  assert.deepEqual(blocks.map((block) => block.lines.length), [2, 1, 1, 2, 1, 1, 2]);
});

test("a choice block holds its options and keeps lines it cannot read as raw items", () => {
  const [choice] = parseStoryCst(fixture("choice-malformed-options")).blocks;
  assert.equal(choice!.kind, "choice");
  const items = choice!.kind === "choice" ? choice!.items : [];
  // `- no arrow here` is an option without a target (it goes on after the block);
  // `- text ->` is an arrow missing its label (L6), not an option; a line
  // that does not start with `- ` is the body of the option above it.
  assert.deepEqual(items.map((item) => (item.option ? "option" : "raw")), ["option", "raw", "raw", "raw", "option"]);
  // `- text -> a b c`: words after the label are a mistake, not an option.
  assert.deepEqual(items[3]!.body?.map(({kind}) => kind), ["narration"]);
  assert.deepEqual(kinds(fixture("choice-unclosed")), ["choice"]);
  assert.deepEqual(kinds(fixture("choice-not-a-block")), ["command", "narration", "command", "command"]);
});

test("a macro and a credits block keep their body as raw lines", () => {
  const [macro] = parseStoryCst(fixture("macro-basic")).blocks;
  assert.equal(macro!.kind === "macro" && macro!.closed, true);
  assert.deepEqual(macro!.kind === "macro" && macro!.body, ["@{who} [speed 2]{line}[/speed]", "[se shout volume={volume}]"]);
  assert.equal(parseStoryCst(fixture("macro-unclosed")).blocks[0]!.kind === "macro" &&
    (parseStoryCst(fixture("macro-unclosed")).blocks[0] as {closed: boolean}).closed, false);
});

// Recovery from invalid Story, as parseStory recovers ---------------------------

test("after @alias, prose is the speaker's up to a blank line, across [id] lines, commands, comments and labels", () => {
  for (const name of ["speaker-continues-past-id", "sdk-generated-id-before-dialogue", "speaker-continues-past-command",
    "speaker-continues-past-comment", "speaker-continues-past-label", "speaker-then-id-then-choice-wait"]) {
    const source = fixture(name);
    assert.equal(viewDivergence({name, source}), undefined);
    const document = parseStoryCst(source);
    const scopes = storySpeakerScopes(document.blocks);
    const spoken = document.blocks.filter((block, at) => block.kind === "narration" && scopes[at] !== null);
    assert.ok(spoken.length > 0, `${name}: prose after the speaker reads as the speaker's`);
  }
  const document = parseStoryCst("@mira\n[id a]\nOne.\n\nTwo.\n");
  assert.deepEqual(storySpeakerScopes(document.blocks), [null, "mira", "mira", "mira", null]);
});

test("a speaker line that names no speaker stays editable text and ends the speaker scope", () => {
  for (const name of ["speaker-invalid-literal-name", "speaker-unterminated-quote", "speaker-options-without-text"]) {
    const source = fixture(name);
    assert.equal(viewDivergence({name, source}), undefined);
    assert.equal(roundTrip(source), source);
  }
  const blocks = parseStoryCst("@\"Mira\nHello.\n").blocks;
  assert.deepEqual(blocks.map((block) => block.kind), ["narration", "narration"]);
  assert.ok(isMalformedSpeakerLine(blocks[0]!));
  assert.deepEqual(storySpeakerScopes(blocks), [null, null]);
  // `@alias[options]` without text: one line of dialogue to finish; the lines under it are the speaker's.
  const options = parseStoryCst("@mira[face=smile]\nSecond line.\n").blocks;
  assert.deepEqual(options.map((block) => block.kind), ["dialogue", "narration"]);
  assert.deepEqual(storySpeakerScopes(options), [null, "mira"]);
});

test("a [macro] or [credits] header that does not parse opens no block", () => {
  const source = fixture("macro-malformed-header");
  assert.deepEqual(kinds(source), ["command", "narration", "command"]);
  assert.equal(viewDivergence({name: "macro-malformed-header", source}), undefined);
  assert.deepEqual(kinds("[credits size='1]\nAlice\n[endcredits]\n"), ["command", "narration", "command"]);
  assert.deepEqual(kinds("[choice\n- a -> b\n[endchoice]\n"), ["command", "narration", "command"]);
});

// Editing ------------------------------------------------------------------------

const layouts: Record<string, StoryCommandLayout> = {
  show: {name: "show", params: [{name: "character", positional: 0}, {name: "expression", positional: 1},
    {name: "position", positional: 2}, {name: "x"}, {name: "y"}]},
  bg: {name: "bg", params: [{name: "asset", positional: 0}, {name: "duration"}]},
  set: {name: "set", params: [{name: "name"}, {name: "value"}], assignment: true},
};

function edited(document: StorySyntaxDocument, target: StoryBlock, next: StoryBlock): string {
  return printStoryCst({...document, blocks: document.blocks.map((block) => (block === target ? next : block))});
}

test("writing one argument changes it in place and leaves the others as written", () => {
  const document = parseStoryCst("[show mira smile left x=-120 y=40]\n[bg classroom  duration=1s]\n[set coins='5']\n");
  const [show, background, set] = document.blocks as [StoryCommandBlock, StoryCommandBlock, StoryCommandBlock];
  assert.equal(readStoryParam(show, "expression", layouts.show), "smile");
  assert.equal(readStoryParam(show, "position", layouts.show), "left");
  assert.equal(readStoryParam(set, "value", layouts.set), "5");
  assert.equal(edited(document, show, withStoryBlockChanges(show, {args: writeStoryParam(show, "x", "-80", layouts.show)})),
    "[show mira smile left x=-80 y=40]\n[bg classroom  duration=1s]\n[set coins='5']\n");
  assert.equal(edited(document, background, withStoryBlockChanges(background,
    {args: writeStoryParam(background, "duration", "2s", layouts.bg)})),
  "[show mira smile left x=-120 y=40]\n[bg classroom duration=2s]\n[set coins='5']\n");
  assert.equal(edited(document, show, withStoryBlockChanges(show, {args: writeStoryParam(show, "y", undefined, layouts.show)})),
    "[show mira smile left x=-120]\n[bg classroom  duration=1s]\n[set coins='5']\n");
  assert.deepEqual(writeStoryParam(background, "asset", "night sky", layouts.bg), [{raw: "\"night sky\""}, {name: "duration", raw: "1s"}]);
  assert.deepEqual(unknownStoryArgs(parseStoryCst("[bg a odd=1]\n").blocks[0] as StoryCommandBlock, layouts.bg), [{name: "odd", raw: "1"}]);
});

test("editing one block keeps every other line, its indentation and the other lines' endings", () => {
  const source = "\t[show mira smile left]\r\n\t  @mira Hello there.\n  *start\r\nOne\\\ntwo\n";
  const document = parseStoryCst(source);
  const [show, dialogue, label, narration] = document.blocks;
  assert.equal(show!.kind === "command" &&
    edited(document, show!, withStoryBlockChanges(show!, {args: writeStoryParam(show!, "position", "right", layouts.show)})),
  "\t[show mira smile right]\r\n\t  @mira Hello there.\n  *start\r\nOne\\\ntwo\n");
  assert.equal(dialogue!.kind === "dialogue" && edited(document, dialogue!, withStoryBlockChanges(dialogue!, {text: "Goodbye."})),
    "\t[show mira smile left]\r\n\t  @mira Goodbye.\n  *start\r\nOne\\\ntwo\n");
  assert.equal(label!.kind === "label" && edited(document, label!, withStoryBlockChanges(label!, {name: "end"})),
    "\t[show mira smile left]\r\n\t  @mira Hello there.\n  *end\r\nOne\\\ntwo\n");
  assert.equal(narration!.kind === "narration" && edited(document, narration!, withStoryBlockChanges(narration!, {text: "One\nTwo\nThree"})),
    "\t[show mira smile left]\r\n\t  @mira Hello there.\n  *start\r\nOne\\\nTwo\\\nThree\n");
});

test("writing every block back unchanged reproduces the engine's own files", () => {
  for (const item of engineFiles()) {
    const document = parseStoryCst(item.source);
    const rendered = printStoryCst({...document, blocks: document.blocks.map((block) => ({...block, lines: renderStoryBlock(block)}))});
    assert.equal(rendered, item.source, item.name);
  }
});

// Incremental parsing -----------------------------------------------------------

const vocabulary = [
  "", "", "", "; a comment", "*label", "@guide", "@guide 你好。", "@guide[happy] 嗨", "@\"A B\" quoted", "@ broken", "@\"open",
  "窗外的天空正在變色。", "continued \\", "more prose", "[b]bold[/b] text", "[bg room-dusk]", "[show guide smile center]",
  "[choice]", "- 留下 -> stay", "- \"A -> B\" -> b if x > 1", "[endchoice]", "[choice text=a goto=b]", "[id auto.1]",
  "[macro shout who]", "@%who !", "[endmacro]", "[macro bad']", "[credits]", "# 原畫", "[endcredits]", "[if affection > 2]",
  "[endif]", "  [jump scene=next]", "  @guide 傘を。", "    [set x = 1]", "  [choice]", "  - 内側", "\t- tab", "  [endchoice]",
  "　全角", " one space",
];

const shape = (document: StorySyntaxDocument) => ({...document, blocks: withoutIds(document.blocks)});

test("an edited Story re-parses exactly as a full parse would, with mixed line endings too", () => {
  let checked = 0;
  for (let seed = 1; seed <= 300; seed += 1) {
    const next = random(seed);
    const pickEol = (): string => (seed % 4 === 0 ? (next() < 0.5 ? "\r\n" : "\n") : seed % 5 === 0 ? "\r\n" : "\n");
    const line = () => vocabulary[Math.floor(next() * vocabulary.length)]!;
    let lines = Array.from({length: 20 + Math.floor(next() * 220)}, () => `${line()}${pickEol()}`);
    if (seed % 3 === 0) lines[lines.length - 1] = lines[lines.length - 1]!.replace(/\r?\n$/u, "");
    let source = (seed % 7 === 0 ? "﻿" : "") + lines.join("");
    let document = parseStoryCst(source);
    for (let step = 0; step < 12; step += 1) {
      const kind = next();
      let changed: string;
      if (kind < 0.3) {
        // Type or delete one character somewhere.
        const at = Math.floor(next() * (source.length + 1));
        changed = next() < 0.5 ? source.slice(0, at) + "字" + source.slice(at) : source.slice(0, at) + source.slice(at + 1);
      } else {
        lines = source.split(/(?<=\n)/u);
        const at = Math.floor(next() * (lines.length + 1));
        if (kind < 0.6) lines.splice(at, 0, ...Array.from({length: 1 + Math.floor(next() * 3)}, () => `${line()}${pickEol()}`));
        else if (kind < 0.85) lines.splice(at, 1 + Math.floor(next() * 3));
        else lines.splice(at, 2, `${line()}${pickEol()}`);
        changed = lines.join("");
      }
      const incremental = reparseStoryCst({text: source, document}, changed);
      assert.deepEqual(shape(incremental), shape(parseStoryCst(changed)), `seed ${seed}, step ${step}`);
      assert.equal(printStoryCst(incremental), changed, `printed, seed ${seed}, step ${step}`);
      assert.equal(new Set(incremental.blocks.map((block) => block.id)).size, incremental.blocks.length, `unique ids, seed ${seed}`);
      source = changed;
      document = incremental;
      checked += 1;
    }
  }
  assert.equal(checked, 3600);
});

test("blocks away from the edit stay the same objects", () => {
  const lines = Array.from({length: 400}, (_, at) => (at % 7 === 0 ? "" : at % 7 === 1 ? "@guide" : `第 ${at} 行。`));
  const source = `${lines.join("\n")}\n`;
  const document = parseStoryCst(source);
  lines[200] = `${lines[200]}字`;
  const next = reparseStoryCst({text: source, document}, `${lines.join("\n")}\n`);
  assert.equal(next.blocks.length, document.blocks.length);
  assert.equal(next.blocks.filter((block, at) => block === document.blocks[at]).length, document.blocks.length - 1);
  assert.equal(reparseStoryCst({text: source, document}, source), document);
});

test("a change of byte order mark, final newline or most-used line ending parses everything", () => {
  const source = "@guide\n你好\n";
  const document = parseStoryCst(source);
  for (const changed of ["@guide\r\n你好\r\n", "﻿@guide\n你好\n", "@guide\n你好", ""])
    assert.deepEqual(shape(reparseStoryCst({text: source, document}, changed)), shape(parseStoryCst(changed)));
});

// The module an editor bundles ----------------------------------------------------

test("the story-syntax modules are browser-safe and the subpath is exported", () => {
  for (const file of ["story-syntax.ts", "story-syntax-parse.ts", "story-syntax-edit.ts", "story-syntax-format.ts", "story-names.ts"]) {
    const source = readFileSync(new URL(`../../src/${file}`, import.meta.url), "utf8");
    assert.doesNotMatch(source, /from\s+"node:|require\(|\bBuffer\b|\bprocess\./u, file);
    for (const match of source.matchAll(/from\s+"([^"]+)"/gu)) assert.match(match[1]!, /^\.\/story-(?:syntax|names|staging)/u, `${file} imports ${match[1]}`);
  }
  const manifest = JSON.parse(readFileSync(new URL("../../package.json", import.meta.url), "utf8")) as
    {version: string; exports: Record<string, {import: string}>};
  assert.equal(manifest.exports["./story-syntax"]?.import, "./dist/src/story-syntax.js");
  assert.equal(storySyntaxSdkVersion, manifest.version, "storySyntaxSdkVersion follows package.json");
  assert.ok(Number.isInteger(storySyntaxRevision) && storySyntaxRevision >= 1);
  assert.equal(syntaxEntry.parseStoryCst, parseStoryCst);
});
