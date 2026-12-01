import assert from "node:assert/strict";
import {readFile, writeFile} from "node:fs/promises";
import {createRequire} from "node:module";
import {join} from "node:path";
import {test} from "node:test";

import oniguruma from "vscode-oniguruma";
import textmate from "vscode-textmate";

import {packageRoot} from "./helpers.js";

const grammarPath = join(packageRoot, "syntaxes", "pxstory.tmLanguage.json");
const samplePath = join(packageRoot, "test", "grammar", "sample.pxstory");
const snapshotPath = join(packageRoot, "test", "grammar", "sample.pxstory.snap");

let grammarPromise: ReturnType<typeof createGrammar> | undefined;

/** vscode-oniguruma accepts one loadWASM call per process. */
function loadGrammar() {
  grammarPromise ??= createGrammar();
  return grammarPromise;
}

async function createGrammar() {
  const wasm = await readFile(createRequire(import.meta.url).resolve("vscode-oniguruma/release/onig.wasm"));
  await oniguruma.loadWASM(wasm.buffer.slice(wasm.byteOffset, wasm.byteOffset + wasm.byteLength));
  const registry = new textmate.Registry({
    onigLib: Promise.resolve({
      createOnigScanner: (patterns: string[]) => new oniguruma.OnigScanner(patterns),
      createOnigString: (text: string) => new oniguruma.OnigString(text),
    }),
    loadGrammar: async (scopeName: string) => scopeName !== "source.pxstory" ? null
      : textmate.parseRawGrammar(await readFile(grammarPath, "utf8"), grammarPath),
  });
  const grammar = await registry.loadGrammar("source.pxstory");
  assert.ok(grammar !== null);
  return grammar;
}

/** Each source line followed by its tokens and their scopes (minus the root). */
async function tokenize(text: string): Promise<string> {
  const grammar = await loadGrammar();
  let state = textmate.INITIAL;
  const output: string[] = [];
  for (const line of text.replace(/\r?\n$/u, "").split(/\r?\n/u)) {
    const result = grammar.tokenizeLine(line, state);
    output.push(`> ${line}`);
    for (const token of result.tokens) {
      const value = line.slice(token.startIndex, token.endIndex);
      const scopes = token.scopes.filter((scope) => scope !== "source.pxstory");
      if (value.trim().length === 0 && scopes.length === 0) continue;
      output.push(`  ${JSON.stringify(value)} ${scopes.join(" ") || "-"}`);
    }
    state = result.ruleStack;
  }
  return `${output.join("\n")}\n`;
}

test("grammar tokens match the snapshot (UPDATE_SNAPSHOTS=1 rewrites it)", async () => {
  const actual = await tokenize(await readFile(samplePath, "utf8"));
  if (process.env.UPDATE_SNAPSHOTS === "1") await writeFile(snapshotPath, actual, "utf8");
  const expected = await readFile(snapshotPath, "utf8").catch(() => "");
  assert.equal(actual, expected.replace(/\r\n/gu, "\n"));
});

test("key constructs get their scopes", async () => {
  const scopesOf = async (line: string, text: string): Promise<string[]> => {
    const grammar = await loadGrammar();
    const tokens = grammar.tokenizeLine(line, textmate.INITIAL).tokens;
    const start = line.indexOf(text);
    const token = tokens.find((candidate) => candidate.startIndex <= start && start < candidate.endIndex);
    return token?.scopes ?? [];
  };
  assert.ok((await scopesOf("*start", "start")).includes("entity.name.function.label.pxstory"));
  // Names in any language (story-reference.md, Names in any language).
  assert.ok((await scopesOf("*公園", "公園")).includes("entity.name.function.label.pxstory"));
  assert.ok((await scopesOf("*公園　夜", "夜")).includes("invalid.illegal.label.pxstory"));
  assert.ok((await scopesOf("[if 好感度 > 2]", "好感度")).includes("variable.other.pxstory"));
  // Click waits and [extend] are text tags, also opening a line.
  assert.ok((await scopesOf("[extend]そして", "extend")).includes("entity.name.tag.pxstory"));
  assert.ok((await scopesOf("待って[w]……", "w")).includes("entity.name.tag.pxstory"));
  assert.ok((await scopesOf("行こう。[nw]", "nw")).includes("entity.name.tag.pxstory"));
  assert.ok((await scopesOf("[[note] text", "[[")).includes("constant.character.escape.bracket.pxstory"));
  assert.ok((await scopesOf("a [link=tips:x]b[/link]", "link")).includes("entity.name.tag.pxstory"));
  assert.ok((await scopesOf("[u]a[/u]", "u")).includes("entity.name.tag.pxstory"));
  // {…} values: a variable or a calculation; {{ is a brace shown as text.
  assert.ok((await scopesOf("Gold {gold}.", "gold")).includes("variable.other.pxstory"));
  assert.ok((await scopesOf("Has {count(所持品)} items", "count")).includes("support.function.pxstory"));
  assert.ok((await scopesOf("Has {count(所持品)} items", "所持品")).includes("variable.other.pxstory"));
  assert.ok((await scopesOf("Twice {gold * 2}", "*")).includes("keyword.operator.arithmetic.pxstory"));
  assert.ok((await scopesOf("Shown {{gold}", "{{")).includes("constant.character.escape.bracket.pxstory"));
  assert.ok(!(await scopesOf("Shown {{gold}", "gold")).includes("variable.other.pxstory"));
  // A variable name has no `.`: `所持品.count` is not one name.
  assert.ok(!(await scopesOf("[if 所持品.count > 1]", "count")).includes("variable.other.pxstory") ||
    !(await scopesOf("[if 所持品.count > 1]", ".")).includes("variable.other.pxstory"));
  assert.ok((await scopesOf("[if has(所持品, \"鍵\")]", "has")).includes("support.function.pxstory"));
  assert.ok((await scopesOf("[bgm.stop fade=5000ms]", "bgm.stop")).includes("support.function.command.pxstory"));
  assert.ok((await scopesOf("[jump target=x]", "jump")).includes("keyword.control.flow.pxstory"));
  assert.ok((await scopesOf("[wait 1000ms]", "ms")).includes("keyword.other.unit.pxstory"));
  assert.ok((await scopesOf("[bg ev_uni_c10_01]", "10")).every((scope) => !scope.startsWith("constant.numeric")));
  assert.ok((await scopesOf("@直哉「悲しいこと？」", "直哉")).includes("entity.name.type.speaker.pxstory"));
  assert.ok((await scopesOf("text [ruby=きおく]記憶[/ruby]", "ruby")).includes("entity.name.tag.pxstory"));
  assert.ok((await scopesOf("; a comment", "comment")).includes("comment.line.semicolon.pxstory"));
  assert.ok((await scopesOf("[b]Loud[/b] prose", "Loud")).includes("meta.paragraph.text.pxstory"));
  assert.ok((await scopesOf("continued\\", "\\")).includes("constant.character.escape.line-continuation.pxstory"));
});

test("a choice block: its options, and each option's body read as Story lines", async () => {
  const grammar = await loadGrammar();
  const source = ["[choice]", "- 撐傘", "  @白音 「一起撐吧。」", "  [choice]", "  - 近づく", "  [endchoice]",
    "- 淋雨 -> rain if mood > 0", "[endchoice]", "- 外では文字"];
  let state = textmate.INITIAL;
  const scopes: string[][] = [];
  for (const line of source) {
    const result = grammar.tokenizeLine(line, state);
    scopes.push(result.tokens.flatMap((token) => token.scopes));
    state = result.ruleStack;
  }
  const has = (line: number, scope: string) => scopes[line]!.includes(scope);
  assert.ok(has(0, "keyword.control.flow.pxstory") && has(1, "meta.choice-option.pxstory"));
  assert.ok(has(2, "meta.choice-block.pxstory") && has(2, "entity.name.type.speaker.pxstory"));
  // A nested choice in a body has options of its own; [endchoice] closes the innermost block.
  assert.ok(has(4, "meta.choice-option.pxstory") && has(6, "keyword.operator.arrow.pxstory"));
  assert.ok(has(6, "entity.name.function.label.reference.pxstory") && has(6, "variable.other.pxstory"));
  assert.ok(has(7, "keyword.control.flow.pxstory") && !has(8, "meta.choice-block.pxstory"));
  assert.ok(!has(8, "meta.choice-option.pxstory"));
});

test("indentation means nothing: an unindented body, nested choices and `-- text`", async () => {
  const grammar = await loadGrammar();
  const source = ["[choice]", "- 撐傘", "@白音 「一起撐吧。」", "[choice]", "- 近づく", "-- 三つ目の文", "-3度の朝",
    "[endchoice]", "　　- 淋雨", "[endchoice]"];
  let state = textmate.INITIAL;
  const scopes: string[][] = [];
  for (const line of source) {
    const result = grammar.tokenizeLine(line, state);
    scopes.push(result.tokens.flatMap((token) => token.scopes));
    state = result.ruleStack;
  }
  const has = (line: number, scope: string) => scopes[line]!.includes(scope);
  assert.ok(has(2, "meta.choice-block.pxstory") && has(2, "entity.name.type.speaker.pxstory"));
  assert.ok(has(4, "meta.choice-option.pxstory"));
  assert.ok(has(5, "constant.character.escape.option.pxstory") && !has(5, "meta.choice-option.pxstory"));
  assert.ok(!has(6, "meta.choice-option.pxstory") && has(6, "meta.paragraph.text.pxstory"));
  assert.ok(has(8, "meta.choice-option.pxstory") && has(9, "keyword.control.flow.pxstory"));
});
