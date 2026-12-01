import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory, storyCommandSchema, storyTextTags} from "../src/index.js";

function compile(source: string) {
  return compileStory(parseStory(source, "Story/wait.pxstory"), {documentId: "wait"});
}

function operations(source: string): Record<string, string>[] {
  const result = compile(source);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations.map(({kind, arguments: args}) => ({kind, ...args}));
}

test("[w] waits for a click inside the line and [nw] goes on without one", () => {
  assert.deepEqual(operations("待って[w]……やっぱりいい。[nw]\n"),
    [{kind: "narration", text: "待って[w]……やっぱりいい。[nw]"}]);
  assert.deepEqual(compile("Hi[w] there.\n").diagnostics, []);
  // A line may open with [w]: it is prose.
  assert.deepEqual(operations("[w]……はっ。\n"), [{kind: "narration", text: "[w]……はっ。"}]);
  const early = compile("Hi[nw] there.\n").diagnostics;
  assert.deepEqual(early.map(({code, severity}) => [code, severity]), [["PXSTORY1186", "warning"]]);
  assert.match(early[0]!.hint ?? "", /\[nw\] at the very end/u);
  // Closing tags may follow [nw].
  assert.deepEqual(compile("[b]Hi[nw][/b]\n").diagnostics, []);
});

test("[extend] goes on in the message on screen", () => {
  assert.deepEqual(operations("@aoi Hello,[nw]\n[extend] world.\n"), [
    {kind: "dialogue", speaker: "aoi", character: "aoi", text: "Hello,[nw]"},
    {kind: "narration", text: " world.", extend: "true"},
  ]);
  // Finding 21: [extend] keeps the speaker on screen, so it takes none.
  for (const source of ["@aoi [extend] Again.\n", "Bob: [extend] hi\n"]) {
    const named = compile(source).diagnostics[0]!;
    assert.equal(named.code, "PXSTORY1186", source);
    assert.match(named.message, /keeps its speaker/u, source);
    assert.match(named.hint ?? "", /: \[extend\] /u, source);
  }
  // Inside a speaker block too.
  assert.deepEqual(operations("@aoi\nOne\n[extend] two\n").map(({extend}) => extend), [undefined, "true"]);
  const misplaced = compile("text [extend] more\n").diagnostics;
  assert.deepEqual(misplaced.map(({code, severity}) => [code, severity]), [["PXSTORY1186", "error"]]);
  assert.ok(misplaced[0]!.hint !== undefined);
  // Reserved for text: no macro may take the name.
  assert.ok(compile("[macro extend]\nx\n[endmacro]\n").diagnostics.some(({code}) => code === "PXSTORY1191"));
});

test("[wait] without a time waits for a click", () => {
  assert.deepEqual(operations("[wait]\n[wait 500ms]\n"),
    [{kind: "wait", click: "true"}, {kind: "wait", duration: "500ms"}]);
  const bad = compile("[wait soon]\n").diagnostics[0]!;
  assert.equal(bad.code, "PXSTORY1120");
  assert.match(bad.hint ?? "", /\[wait\] alone waits for a click/u);
  const wait = storyCommandSchema().find(({name}) => name === "wait")!;
  assert.equal(wait.parameters[0]!.required, undefined);
});

test("editors get every text tag", () => {
  const forms = storyTextTags.map(({form}) => form);
  for (const form of ["[w]", "[w 500ms]", "[nw]", "[extend]", "[ruby=reading]", "[speed 50%]"])
    assert.ok(forms.includes(form), form);
  assert.equal(storyTextTags.find(({name}) => name === "extend")?.where, "start");
});
