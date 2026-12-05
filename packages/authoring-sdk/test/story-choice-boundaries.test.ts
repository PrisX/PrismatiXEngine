// Where a choice ends and what an option line holds: two blocks stay two
// menus whatever compiles to nothing between them, a `\` continuation never
// crosses an option or [endchoice], and input-method slips (full-width
// dashes and brackets, an arrow look-alike before `if`, words after the
// label) are reported with the line as it was meant instead of silently
// changing the story.
import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory} from "../src/index.js";
import type {GameDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, variables: [], gallery: [], unlockables: []};
const compile = (source: string) => compileStory(parseStory(source, "Story/main.pxstory"), {documentId: "main", game});

/** The options of each menu the Player shows, in order: options in a row up to a label are one menu. */
function menus(source: string): string[][] {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const found: string[][] = [];
  let open: string[] | undefined;
  for (const operation of result.runtimeIr!.operations) {
    if (operation.kind === "choiceOption") {
      if (open === undefined) found.push(open = []);
      open.push(operation.arguments.text!);
    } else open = undefined;
  }
  return found;
}

test("a [var] (or anything that compiles to nothing) between two choice blocks keeps them two menus", () => {
  const blocks = (between: string) =>
    `[var z=0]\n[choice]\n- a\n- b\n[endchoice]\n${between}[choice]\n- c\n- d\n[endchoice]\n[end]\n`;
  for (const between of ["[var y=0]\n", "; note\n", "", "[var y=0]\n; note\n[var w=1]\n"])
    assert.deepEqual(menus(blocks(between)), [["a", "b"], ["c", "d"]], JSON.stringify(between));
  // [choice] lines in a row outside a block are still one menu.
  assert.deepEqual(menus("*x\n[choice text=a goto=x]\n[choice text=b goto=x]\n[end]\n"), [["a", "b"]]);
});

test("a \\ continuation on an option's last line never takes the next option or [endchoice]", () => {
  const nodes = (source: string) => parseStory(source, "Story/main.pxstory").nodes
    .map((node) => [node.kind, node.kind === "command" ? node.name : node.text]);
  assert.deepEqual(nodes("[choice]\n- a\n  text\\\n- b\n[endchoice]\n[end]\n"),
    [["command", "choice"], ["narration", "text"], ["command", "choice"], ["command", "end"]]);
  assert.deepEqual(nodes("[choice]\n- a\n  text\\\n[endchoice]\nafter\n[end]\n"),
    [["command", "choice"], ["narration", "text"], ["narration", "after"], ["command", "end"]]);
  assert.deepEqual(menus("[choice]\n- a\n  one\\\n  two\\\n- b\n[endchoice]\n[end]\n"), [["a", "b"]]);
});

test("input-method slips inside a choice are reported with the line as meant", () => {
  const warning = (source: string) => compile(source).diagnostics.find((item) => item.code === "PXSTORY1294");
  for (const dash of ["－", "—", "–", "―"]) {
    const found = warning(`[choice]\n- 晴れ\n${dash} 雨\n[endchoice]\n[end]\n`);
    assert.equal(found?.severity, "warning", dash);
    assert.equal(found?.hint, "- 雨", dash);
  }
  // Before the first option it is the error it always was, with the same hint.
  const first = compile("[choice]\n－ 雨\n- 晴れ\n[endchoice]\n[end]\n").diagnostics.find((item) => item.code === "PXSTORY1240");
  assert.equal(first?.hint, "- 雨");
  // Full-width brackets: a command shown as text.
  assert.equal(warning("［set x = 1］\n[end]\n")?.hint, "[set x = 1]");
  assert.equal(warning("［bg 森］\n[end]\n")?.hint, "[bg 森]");
  // ［endchoice］ leaves the block open: the error names the line.
  const open = compile("[choice]\n- 晴れ\n  text\n［endchoice］\n[end]\n").diagnostics.find((item) => item.code === "PXSTORY1241");
  assert.match(open?.message ?? "", /line 4 writes it with full-width brackets/u);
  assert.equal(open?.hint, "[endchoice]");
  // Plain prose starting with a dash outside a choice, or brackets around text, stays text.
  assert.equal(warning("— 雨が降っていた。\n[end]\n"), undefined);
  assert.equal(warning("［注］ここは本文。\n[end]\n"), undefined);
});

test("an arrow look-alike before if, and words after an option's label, are errors with the fixed line", () => {
  const error = (source: string) => compile(source).diagnostics.find((item) => item.code === "PXSTORY1240");
  const arrow = error("[var 星=true]\n*shop\n[choice]\n- 行く → shop if 星\n[endchoice]\n[end]\n");
  assert.match(arrow?.hint ?? "", /^- 行く -> shop if 星 /u);
  const leftover = error("*x\n[choice]\n- yes -> x else disabled\n[endchoice]\n[end]\n");
  assert.match(leftover?.message ?? "", /else disabled after the label/u);
  assert.equal(leftover?.hint, "- yes -> x if <condition> else disabled");
  assert.equal(error("*x\n[choice]\n- yes -> x y\n[endchoice]\n[end]\n")?.hint, "- yes -> x");
  // The label, scene= and if stay as they were.
  assert.equal(compile("*x\n[var 星=true]\n[choice]\n- yes -> x if 星 else disabled\n[endchoice]\n[end]\n").valid, true);
});
