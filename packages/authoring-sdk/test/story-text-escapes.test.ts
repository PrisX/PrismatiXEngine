import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory, storyTextTags} from "../src/index.js";
import {inspectTextMarkup} from "../src/story-text-markup.js";
import type {GameDocument} from "../src/index.js";

const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1, gallery: [], unlockables: [],
  variables: [{name: "affection", type: "integer", default: 0, scope: "session"},
    {name: "name", type: "string", default: "Aoi", scope: "session"}]};

function compile(source: string) {
  return compileStory(parseStory(source, "Story/text.pxstory"), {documentId: "text", game});
}

function args(source: string): Record<string, string>[] {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map(({arguments: values}) => values);
}

test("[[ and {{ are a bracket and a brace shown as text", () => {
  assert.deepEqual(compile("Press [[Enter] to go on, {{name} is literal, ] and } too.\n").diagnostics, []);
  // A line opening with [[ is text, not a command.
  assert.deepEqual(args("[[note] read this.\n"), [{text: "[[note] read this."}]);
  assert.deepEqual(inspectTextMarkup("[[b] {{x}").issues, []);
});

test("[u], [s] and [link] are text tags", () => {
  assert.deepEqual(compile("[u]under[/u] [s]struck[/s] [link=tips:apple]りんご[/link] " +
    "[link=action:mode.auto]Auto[/link] [link=https://example.com]site[/link] [link=myFx.open]x[/link]\n").diagnostics, []);
  const bad = compile("[link=a b]x[/link]\n").diagnostics;
  assert.ok(bad.some(({code}) => code === "PXSTORY1180" || code === "PXSTORY1187"));
  const empty = compile("[link=]x[/link]\n").diagnostics.find(({code}) => code === "PXSTORY1187");
  assert.ok(empty?.hint?.includes("tips:"), JSON.stringify(empty));
  assert.ok(storyTextTags.some(({name}) => name === "link"));
  // A line may open with [u] or [link=...] and still be text.
  assert.equal(args("[u]Under[/u] line.\n")[0]!.text, "[u]Under[/u] line.");
});

test("[if x]...[else]...[/if] shows part of a line by a condition", () => {
  const [line] = args("「[if affection > 3]ずっと一緒に[else]またね[/if]」{name}\n");
  assert.equal(line!.text, "「[if=0]ずっと一緒に[else]またね[/if]」{name}");
  assert.deepEqual(JSON.parse(line!.conditions!), [{kind: "binary", op: "greater",
    left: {kind: "variable", name: "affection"}, right: {kind: "literal", value: 3}}]);
  // A line opening with an inline [if ...]...[/if] is text; an [if] line is a command.
  assert.equal(args("[if affection > 1]Yes[/if], she said.\n")[0]!.conditions !== undefined, true);
  assert.deepEqual(compile("[if affection > 1]\nYes\n[endif]\n").runtimeIr!.operations.map(({kind}) => kind),
    ["condition", "narration", "endCondition"]);
  for (const [source, message] of [["[if nobody > 1]x[/if]\n", /Unknown game variable/u],
    ["a [if affection > 1]x\n", /missing its \[\/if\]/u], ["a[/if]b [if affection]c[/if]\n", /closes no|boolean/u]] as const) {
    const found = compile(source).diagnostics.find(({code}) => code === "PXSTORY1188" || code === "PXSTORY1133");
    assert.match(found?.message ?? "", message, source);
    assert.ok(found?.hint !== undefined);
  }
});

test("L7: [s], [u], [link] and inline [if] are closed on their line", () => {
  for (const [source, code] of [["A [s]stop\n", "PXSTORY1189"], ["[s]\n", "PXSTORY1189"], ["A [u]line\n", "PXSTORY1189"],
    ["A [link=tips:x]word\n", "PXSTORY1189"], ["A [if affection > 1]yes\n", "PXSTORY1188"]] as const) {
    const found = compile(source).diagnostics.find(({severity}) => severity === "error");
    assert.equal(found?.code, code, source);
  }
  const stop = compile("[s]\n").diagnostics[0]!;
  assert.match(stop.message, /to stop the story here use \[end\]/u);
  assert.match(stop.hint ?? "", /\[end\]/u);
  // Closed, they are fine; [b] may still run to the end of the line (a warning).
  assert.equal(compile("A [s]old[/s] [u]new[/u].\n").valid, true);
  assert.equal(compile("A [b]bold\n").valid, true);
});

test("L8: a line of only [w] is [wait]", () => {
  const lone = compile("[w]\n").diagnostics[0]!;
  assert.equal(lone.code, "PXSTORY1179");
  assert.equal(lone.hint, "[wait]");
});

test("L11: an option's text takes styles, inline [if] and {…}, worked out when shown", () => {
  const result = compile("*a\n[choice]\n- Pay [if affection > 3]10 gold[else]what you have[/if] -> a\n" +
    "- [b]{name}[/b], {affection * 2} -> a\n- Ask [[why] -> a\n[endchoice]\n");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const options = result.runtimeIr!.operations.filter(({kind}) => kind === "choiceOption").map(({arguments: a}) => a);
  assert.equal(options[0]!.text, "Pay [if=0]10 gold[else]what you have[/if]");
  assert.equal(JSON.parse(options[0]!.conditions!).length, 1);
  assert.equal(options[1]!.text, "[b]{name}[/b], {=0}");
  assert.equal(JSON.parse(options[1]!.interpolations!)[0].op, "multiply");
  // Click waits, [extend] and links do not belong in an option (finding 10).
  for (const text of ["Wait[w] here", "Go[nw]", "[extend]More", "[link=https://x.com]site[/link]"]) {
    const found = compile(`*a\n[choice]\n- ${text} -> a\n[endchoice]\n`).diagnostics.find(({severity}) => severity === "error");
    assert.equal(found?.code, "PXSTORY1197", text);
    assert.match(found?.hint ?? "", /\[b\] \[i\] \[u\] \[s\]/u, text);
  }
  // The editor table says which tags an option takes, and what must be closed.
  for (const tag of storyTextTags.filter(({form}) => /^\[[a-z]/u.test(form) && !form.includes(" ") && !form.includes("="))) {
    const text = tag.closes === undefined ? `A ${tag.form} b` : `A ${tag.form}b${tag.closes}`;
    const inChoice = compile(`*a\n[choice]\n- ${text} -> a\n[endchoice]\n`).diagnostics.every(({code}) => code !== "PXSTORY1197");
    assert.equal(inChoice, tag.inChoice, tag.form);
  }
  assert.deepEqual(storyTextTags.filter(({mustClose}) => mustClose).map(({name}) => name), ["u", "s", "link", "if"]);
});

test("L5/finding 15 and 16: braces and brackets shown as written stay text", () => {
  // `{=` written by an author is text, never an interpolation index.
  assert.equal(args("Show {=0} and [[if=0] literally.\n")[0]!.text, "Show {{=0} and [[if=0] literally.");
});
