import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, compileStoryProject, createStoryAssetIndex, parseStory} from "../src/index.js";
import type {AuthoringDiagnostic, CharacterDocument, GameDocument, StoryCompileContext,
  StoryIndexDocument} from "../src/index.js";

const yuki: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1,
  id: "11111111-1111-4111-8111-111111111111", displayName: "Yuki", aliases: ["yuki"],
  defaultExpressionId: "22222222-2222-4222-8222-222222222222",
  expressions: [{id: "22222222-2222-4222-8222-222222222222", name: "Smile", aliases: ["smile"],
    assetId: "33333333-3333-4333-8333-333333333333"}],
};
const game: GameDocument = {format: "PrismatiXGame", schemaRevision: 1,
  variables: [{name: "affection", type: "integer", default: 0, scope: "session"}],
  gallery: [], unlockables: []};

function diagnostics(source: string, context: Partial<StoryCompileContext> = {}): AuthoringDiagnostic[] {
  return [...compileStory(parseStory(source, "Story/hints.pxstory"),
    {documentId: "hints", characters: [yuki], game, ...context}).diagnostics];
}
function hint(source: string, code: string, context: Partial<StoryCompileContext> = {}): string | undefined {
  const found = diagnostics(source, context).find((item) => item.code === code);
  assert.ok(found, `${code} expected for ${JSON.stringify(source)}`);
  return found.hint;
}

test("common beginner mistakes carry a concrete hint", () => {
  assert.equal(hint("@yuku Hello.\n", "PXSTORY1102"), "Did you mean yuki?");
  assert.match(hint("@stranger Hello.\n", "PXSTORY1102") ?? "",
    /Known characters: yuki; add another with prismatix add character stranger/u);
  assert.equal(hint("[show yuko smile]\n", "PXSTORY1113"), "Did you mean yuki?");
  assert.equal(hint("[show yuki smlie]\n", "PXSTORY1114"), "Did you mean smile?");
  assert.equal(hint("[show yuki grin]\n", "PXSTORY1114"), "yuki has smile");
  assert.equal(hint("*ending\n[jump endign]\n", "PXSTORY1118"), "Did you mean ending?");
  assert.match(hint("[jump nowhere]\n", "PXSTORY1118") ?? "", /\*nowhere/u);
  assert.equal(hint("*ending\n[choice text=Go goto=endng]\n", "PXSTORY1117"), "Did you mean ending?");
  assert.equal(hint("[bg Assets/bg/a.png duraton=1s]\n", "PXSTORY1017"), "Did you mean duration=?");
  assert.equal(hint("[wait 1s speed=2]\n", "PXSTORY1017"), "[wait] takes duration=");
  assert.equal(hint("[bgg Assets/bg/a.png]\n", "PXSTORY1199"), "Did you mean [bg]?");
  assert.equal(hint("[set affecton=1]\n", "PXSTORY1122"), "Did you mean affection?");
  assert.equal(hint("[add trust 1]\n", "PXSTORY1122"), "Declare it with [var trust=0]");
  const assets = createStoryAssetIndex({bg: ["Assets/bg"]}, ["Assets/bg/school.png"]);
  assert.equal(hint("[bg shcool]\n", "PXSTORY1160", {storyAssets: assets}), "Did you mean school?");
  assert.match(hint("[bg beach]\n", "PXSTORY1160", {storyAssets: assets}) ?? "", /Put the file in Assets\/bg/u);
});

test("cross-scene targets suggest the scene or label that was meant", () => {
  const storyIndex: StoryIndexDocument = {format: "PrismatiXStoryIndex", schemaRevision: 1, id: "s",
    entryScene: "intro", chapters: [{id: "c", title: "C", scenes: ["intro", "ending"]}],
    scenes: [{id: "intro", sources: {en: "intro.pxstory"}}, {id: "ending", sources: {en: "ending.pxstory"}}]};
  const compile = (intro: string) => compileStoryProject({storyIndex, locale: "en", sourceFiles: {
    "intro.pxstory": intro, "ending.pxstory": "*good\nGood end.\n[end]\n"}}).diagnostics;
  assert.equal(compile("[jump scene=endng]\n").find((item) => item.code === "PXSTORY1304")?.hint,
    "Did you mean scene=ending?");
  assert.equal(compile("[jump scene=ending target=godo]\n").find((item) => item.code === "PXSTORY1305")?.hint,
    "Did you mean good? The labels of ending are in ending.pxstory");
});

test("duration= names the time of every timed command; the older names still work", () => {
  const operation = (source: string) => {
    const result = compileStory(parseStory(source), {documentId: "timing", characters: [yuki]});
    assert.equal(result.valid, true, `${source}: ${JSON.stringify(result.diagnostics)}`);
    return result.runtimeIr!.operations[0]!.arguments;
  };
  assert.deepEqual(operation("[act yuki nod duration=250ms]\n"), operation("[act yuki nod time=250ms]\n"));
  assert.equal(operation("[act yuki nod duration=250ms]\n").time, "250ms");
  assert.deepEqual(operation("[hud false duration=1s]\n"), operation("[hud false time=1s]\n"));
  assert.equal(operation("[hud false duration=1s]\n").time, "1s");
  for (const command of ["bgm.stop", "ambience.stop", "se.stop"])
    assert.deepEqual(operation(`[${command} duration=2s]\n`), operation(`[${command} fade=2s]\n`));
  const both = compileStory(parseStory("[act yuki nod duration=1s time=2s]\n"),
    {documentId: "timing", characters: [yuki]});
  assert.equal(both.valid, false);
  assert.match(both.diagnostics.find((item) => item.code === "PXSTORY1016")?.message ?? "",
    /act takes duration= or time=, not both/u);
  assert.equal(compileStory(parseStory("[bgm.stop duration=1s fade=1s]\n"), {documentId: "timing"}).valid, false);
  assert.equal(compileStory(parseStory("[hud false duration=11s]\n"), {documentId: "timing"}).valid, false);
});
