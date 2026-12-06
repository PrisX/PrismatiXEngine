import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, compileStoryProject, createStoryAssetIndex, parseStory} from "../src/index.js";
import type {AuthoringDiagnostic, CharacterDocument, GameDocument, StoryCompileContext,
  StoryIndexDocument, StoryNode} from "../src/index.js";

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

test("duration= names the time of every timed command; time= and a stop's fade= point to it", () => {
  const operation = (source: string) => {
    const result = compileStory(parseStory(source), {documentId: "timing", characters: [yuki]});
    assert.equal(result.valid, true, `${source}: ${JSON.stringify(result.diagnostics)}`);
    return result.runtimeIr!.operations[0]!.arguments;
  };
  assert.equal(operation("[act yuki nod duration=250ms]\n").time, "250ms");
  assert.equal(operation("[hud false duration=1s]\n").time, "1s");
  for (const command of ["bgm.stop", "ambience.stop", "se.stop"])
    assert.equal(operation(`[${command} duration=2s]\n`).fade, "2s");
  assert.equal(hint("[act yuki nod time=250ms loop=2]\n", "PXSTORY1017"), "[act yuki nod duration=250ms loop=2]");
  assert.equal(hint("[hud false time=1s]\n", "PXSTORY1017"), "[hud false duration=1s]");
  assert.equal(hint("[se.stop channel=2 fade=1s]\n", "PXSTORY1017"), "[se.stop channel=2 duration=1s]");
  assert.equal(hint("[bgm.stop duration=1s fade=2s]\n", "PXSTORY1017"), "[bgm.stop duration=1s]");
  assert.equal(compileStory(parseStory("[hud false duration=11s]\n"), {documentId: "timing"}).valid, false);
});

test("spellings from other engines and English point to this language's", () => {
  assert.equal(hint("[bg street duration=1s transition=false x=5]\n", "PXSTORY1285"),
    "[bg street duration=1s transition=none x=5]");
  assert.equal(diagnostics("[bg street transition=false]\n")[0]!.message, "Unknown transition false");
  assert.equal(hint("[bg street duration=1s rule=iris]\n", "PXSTORY1286"),
    "[bg street duration=1s transition=wipe rule=iris]");
  assert.equal(hint("[show yuki smile centre z=2]\n", "PXSTORY1128"), "[show yuki smile center z=2]");
  assert.equal(hint("[show yuki middle smile]\n", "PXSTORY1128"), "[show yuki center smile]");
  assert.equal(hint("[move yuki centre ease=inCubic]\n", "PXSTORY1131"), "[move yuki center ease=inCubic]");
  assert.equal(hint("[move yuki position=right duration=2s]\n", "PXSTORY1017"), "[move yuki right duration=2s]");
  assert.equal(hint("[bgm theme intro=op volume=80]\n", "PXSTORY1017"),
    "[bgm op then theme volume=80]: the first track plays once, then the next one loops");
  // [show] takes the character, expression and position by place only.
  assert.equal(hint("[show character=yuki asset=X position=center transition=auto]\n", "PXSTORY1017"),
    "[show yuki center asset=X transition=auto]");
  assert.equal(hint("[show yuki expression=smile position=middle x=-12 scale=0.67]\n", "PXSTORY1017"),
    "[show yuki smile center x=-12 scale=0.67]");
  assert.equal(hint("[show character=yuki smile z=1]\n", "PXSTORY1017"), "[show yuki smile z=1]");
  // One spelling each: goto= on an option, target= on [jump]/[call], asset= on [show].
  assert.equal(hint("*a\n[choice text=Go target=a if=\"affection > 1\"]\n", "PXSTORY1017"),
    "[choice text=Go goto=a if=\"affection > 1\"]");
  assert.equal(hint("*a\n[jump goto=a]\n", "PXSTORY1017"), "[jump target=a]");
  assert.equal(hint("*a\n[jump goto=a target=a]\n", "PXSTORY1017"), "[jump target=a]");
  assert.equal(hint("*a\n[call goto=a]\n*a\n[return]\n", "PXSTORY1017"), "[call target=a]");
  assert.equal(hint("[show yuki smile sprite=Assets/a.png z=1]\n", "PXSTORY1017"), "[show yuki smile asset=Assets/a.png z=1]");
  // Our own abandoned names get the ordinary error, listing what the command takes.
  assert.match(hint("[bg street vague=64]\n", "PXSTORY1017") ?? "", /softness=/u);
  // A macro call missing a value shows the parameter with a placeholder, not a made-up name.
  assert.equal(hint("[macro greet who:character]\n@%who Hi.\n[endmacro]\n[greet]\n", "PXSTORY1195"),
    "Write the call as [greet who=…]");
});

test("the line a second spelling's hint gives compiles", () => {
  for (const [before, line] of [
    ["[show character=yuki position=left x=4]", ""],
    ["[show yuki expression=smile position=centre]", ""],
    ["[show yuki sprite=Assets/a.png]", ""],
    ["*a\n[choice text=Go target=a]", "*a\n"],
    ["*a\n[jump goto=a]", "*a\n"],
    ["[call goto=a]\n[end]\n*a\n[return]", "\n[end]\n*a\n[return]"],
  ] as const) {
    const fixed = hint(`${before}\n`, "PXSTORY1017")!;
    const source = before.startsWith("[call") ? `${fixed}${line}\n` : `${line}${fixed}\n`;
    const compiled = compileStory(parseStory(source), {documentId: "hints", characters: [yuki], game,
      missingImages: "placeholder"});
    assert.deepEqual(compiled.diagnostics.filter((item) => item.severity === "error"), [], `${before} -> ${fixed}`);
  }
});

// Every hint that shows the line corrected keeps the arguments it does not
// correct, exactly as written and in their order.
test("a hint that rewrites a line keeps every argument it does not correct", () => {
  const corpus: readonly (readonly [line: string, touched: readonly string[]])[] = [
    ["[bg street duration=1s transition=false x=5 y=2]", ["transition"]],
    ["[bg street duration=1s rule=iris zoom=1.2]", ["transition"]],
    ["[bg street transition=wipe softness=2 x=1]", ["softness"]],
    ["[bg street transition=dissolve color=#FFFFFF x=3]", ["transition"]],
    ["[bg street transition=wipe x=3 duration=1s]", ["rule"]],
    ["[bg street transition=fade color=red x=3]", ["color"]],
    ["[bg street transition=wipe rule=iris reverse=yes x=4]", ["reverse"]],
    ["[bg street transition=crossfade duration=2s x=4]", ["transition"]],
    ["[transition false 1s wait=false]", ["$0"]],
    ["[transition 1s rule=iris wait=false]", ["$1"]],
    ["[transition.default crossfade 1s]", ["$0"]],
    ["[show yuki smile centre z=2 flip=true]", ["$2"]],
    ["[show yuki smile left transition=cut duration=1s]", ["transition"]],
    ["[show yuki smile left transition=auto duration=1s]", ["transition"]],
    ["[hide yuki transition=pixelate duration=1s]", ["transition"]],
    ["[move yuki centre duration=1s ease=inCubic]", ["$1"]],
    ["[move yuki position=right duration=2s wait=true]", ["position", "$1"]],
    ["[act yuki nod time=250ms loop=2]", ["time", "duration"]],
    ["[hud false time=1s]", ["time", "duration"]],
    ["[se.stop channel=2 fade=1s]", ["fade", "duration"]],
    ["[bgm theme intro=op volume=80]", ["intro", "$0", "$1", "$2"]],
    ["[show character=yuki asset=X position=center transition=auto]", ["character", "position", "$0", "$1"]],
    ["[show yuki expression=smile position=left x=-12 y=8 scale=0.67]", ["expression", "position", "$1", "$2"]],
    ["[show character=yuki smile z=1 flip=true]", ["character", "$0", "$1"]],
    ["[show yuki smile sprite=Assets/a.png z=1]", ["sprite", "asset"]],
    ["[choice text=Go target=a if=\"affection > 1\"]", ["target", "goto"]],
    ["[jump goto=a]", ["goto", "target"]],
    ["[call goto=a n=1]", ["goto", "target"]],
  ];
  const words = (node: StoryNode) => {
    let positional = 0;
    return (node.arguments ?? []).map((argument) => [argument.name ?? `$${positional++}`, argument.raw] as const);
  };
  for (const [line, touched] of corpus) {
    const original = parseStory(`${line}\n`).nodes[0]!;
    const found = diagnostics(`${line}\n`);
    const rewriting = found.filter((item) => item.hint?.startsWith(`[${original.name} `) === true);
    assert.ok(rewriting.length > 0, `${line}: no hint rewrites the line (${JSON.stringify(found)})`);
    for (const diagnostic of rewriting) {
      const shown = /^\[[^\]]*\]/u.exec(diagnostic.hint!)![0];
      const parsed = parseStory(`${shown}\n`);
      assert.deepEqual(parsed.diagnostics, [], `${line}: the hint ${shown} does not parse`);
      const kept = words(original).filter(([key]) => !touched.includes(key));
      const survived = words(parsed.nodes[0]!).filter(([key]) => !touched.includes(key));
      assert.deepEqual(survived, kept, `${line}: ${diagnostic.code} hint ${shown} lost or moved an argument`);
    }
  }
});
