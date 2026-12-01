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
