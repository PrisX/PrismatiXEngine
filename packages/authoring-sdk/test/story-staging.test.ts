import assert from "node:assert/strict";
import test from "node:test";

import {compileStory, parseStory, storyCharacterPositions, storyCommandSchema, storyTransitionStyles} from "../src/index.js";
import type {AuthoringDiagnostic, CharacterDocument} from "../src/index.js";

const kei: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1, id: "11111111-1111-4111-8111-111111111111",
  displayName: "圭", aliases: ["kei"], defaultExpressionId: "22222222-2222-4222-8222-222222222222",
  stage: {scale: 0.5, anchor: 0.4},
  expressions: [{id: "22222222-2222-4222-8222-222222222222", name: "Smile", aliases: ["smile"],
    assetId: "33333333-3333-4333-8333-333333333333"}],
};

function compile(source: string) {
  return compileStory(parseStory(`${source}\n`, "Story/staging.pxstory"), {documentId: "staging", characters: [kei]});
}
function operations(source: string) {
  const result = compile(source);
  assert.equal(result.valid, true, `${source}: ${JSON.stringify(result.diagnostics)}`);
  return result.runtimeIr!.operations.map(({kind, arguments: args}) => ({kind, args}));
}
function problem(source: string, code: string): AuthoringDiagnostic {
  const found = compile(source).diagnostics.find((item) => item.code === code);
  assert.ok(found, `${code} expected for ${source}: ${JSON.stringify(compile(source).diagnostics)}`);
  assert.ok((found.hint ?? "").length > 0, `${code} has a hint`);
  return found;
}

test("nine named positions, one spelling each, compile to the Player's slots", () => {
  assert.deepEqual([...storyCharacterPositions], ["far-left", "left", "center-left", "center", "center-right",
    "right", "far-right", "offstage-left", "offstage-right"]);
  const slots = storyCharacterPositions.map((position) => operations(`[show kei ${position}]`)[0]!.args.position);
  assert.deepEqual(slots, ["4", "1", "5", "2", "6", "3", "7", "8", "9"]);
  // The character's own anchor and size go with every show.
  assert.deepEqual(operations("[show kei smile left]")[0]!.args, {character: kei.id,
    expression: "22222222-2222-4222-8222-222222222222", sprite: "asset:33333333-3333-4333-8333-333333333333",
    position: "1", defaultScale: "0.5", anchor: "0.4"});
  // Without a position nothing is written: the Player arranges newcomers.
  assert.equal(operations("[show kei]")[0]!.args.position, undefined);
  // [move] takes the position as its second word, with a duration and an ease.
  assert.deepEqual(operations("[move kei offstage-right duration=1.2s ease=inOutSine wait=true]")[0]!.args,
    {mode: "move", target: kei.id, position: "9", duration: "1.2s", ease: "inOutSine", wait: "true"});
});

test("spellings from elsewhere are errors whose hint is the line to write", () => {
  assert.equal(problem("[show kei centre]", "PXSTORY1128").hint, "[show kei center]");
  // A number is no position (nor suggested as one).
  problem("[show kei 2]", "PXSTORY1114");
  assert.equal(problem("[show kei middle z=1]", "PXSTORY1128").hint, "[show kei center z=1]");
  assert.equal(problem("[show kei position=middle z=1]", "PXSTORY1017").hint, "[show kei center z=1]");
  assert.equal(problem("[move kei position=far_left]", "PXSTORY1017").hint, "[move kei far-left]");
  assert.equal(problem("[move kei kei far-left ease=inSine]", "PXSTORY1016").hint, "[move kei far-left ease=inSine]");
});

test("z, flip and arrange", () => {
  assert.deepEqual(operations("[show kei left z=2 flip=true]")[0]!.args.z, "2");
  assert.equal(operations("[show kei flip=false]")[0]!.args.flip, "false");
  assert.deepEqual(operations("[arrange off]\n[arrange on]").map(({args}) => args),
    [{mode: "arrange", value: "off"}, {mode: "arrange", value: "on"}]);
  problem("[show kei z=front]", "PXSTORY1235");
  problem("[show kei flip=yes]", "PXSTORY1264");
  assert.equal(problem("[arrange]", "PXSTORY1263").hint, "[arrange off]");
});

test("every transition style compiles, on [transition] and on stage commands", () => {
  for (const style of storyTransitionStyles) {
    if (style === "wipe") continue;
    const [transition] = operations(`[transition ${style} 1s]`);
    assert.equal(transition!.kind, "transition");
    assert.equal(transition!.args.duration, "1s", style);
  }
  assert.deepEqual(operations("[transition fade 2s color=#ff8800 hold=500ms]")[0]!.args,
    {style: "fade", color: "FF8800", hold: "500ms", duration: "2s"});
  assert.deepEqual(operations("[transition wipe 1s rule=iris softness=0.3 reverse=true]")[0]!.args,
    {style: "wipe", pattern: "iris", softness: "0.3", reverse: "true", duration: "1s"});
  assert.deepEqual(operations("[transition wipe-up 1s]")[0]!.args,
    {style: "wipe", pattern: "vertical", reverse: "true", duration: "1s"});
  assert.deepEqual(operations("[transition pixellate 800ms wait=false]")[0]!.args,
    {style: "pixellate", duration: "800ms", wait: "false"});
  // On a command: the style, its time and its arguments go with the change.
  assert.deepEqual(operations("[bg Assets/bg/park.png transition=slide-left duration=1s]")[0]!.args,
    {asset: "Assets/bg/park.png", transition: "slide-left", duration: "1s"});
  assert.deepEqual(operations("[show kei left transition=fade duration=800ms color=#FFFFFF]")[0]!.args.color, "FFFFFF");
  assert.deepEqual(operations("[hide kei transition=push-right duration=1s]")[0]!.args,
    {character: kei.id, transition: "push-right", duration: "1s"});
  assert.equal(operations("[show kei transition=auto]")[0]!.args.transition, "auto");
});

test("[transition.default] is what a later [bg] uses when it names none", () => {
  const ops = operations("[bg Assets/bg/a.png]\n[transition.default fade 1.5s hold=300ms]\n" +
    "[bg Assets/bg/b.png]\n[bg Assets/bg/c.png duration=3s]\n[bg Assets/bg/d.png transition=none]\n" +
    "[transition.default none]\n[bg Assets/bg/e.png]\n");
  assert.deepEqual(ops.map(({args}) => [args.transition, args.duration, args.hold]), [
    [undefined, undefined, undefined],
    ["fade", "1.5s", "300ms"],
    ["fade", "3s", "300ms"],
    ["none", undefined, undefined],
    ["none", undefined, undefined],
  ]);
  // It emits nothing, so it takes no save identity.
  assert.equal(ops.length, 5);
});

test("transition mistakes say what to type", () => {
  assert.equal(problem("[transition crossfade 1s]", "PXSTORY1285").hint, "[transition dissolve 1s]");
  assert.equal(problem("[bg Assets/bg/a.png transition=wipeleft]", "PXSTORY1285").hint,
    "[bg Assets/bg/a.png transition=wipe-left]");
  assert.equal(problem("[transition 1s rule=iris]", "PXSTORY1286").hint, "[transition 1s wipe rule=iris]");
  assert.equal(problem("[transition wipe-left 1s color=#000000]", "PXSTORY1286").hint,
    "[transition fade 1s color=#000000]");
  assert.match(problem("[transition fade 1s hold=2s]", "PXSTORY1286").hint ?? "", /hold=500ms/u);
  problem("[transition wipe 1s rule=iris softness=2]", "PXSTORY1286");
  assert.match(problem("[transition wipe 1s]", "PXSTORY1287").hint ?? "", /rule=iris/u);
  assert.match(problem("[bg Assets/bg/a.png transition=auto]", "PXSTORY1145").hint ?? "", /transition=dissolve/u);
  assert.match(problem("[transition.default]", "PXSTORY1285").hint ?? "", /\[transition\.default dissolve/u);
  // A project rule image resolves like any rule.
  assert.deepEqual(operations("[transition wipe 1s rule=Assets/rule/star.png]")[0]!.args.rule, "Assets/rule/star.png");
});

test("music lists, loop points and the queue", () => {
  assert.deepEqual(operations("[bgm a.ogg then b.ogg then c.ogg fade=2s volume=80 loop-start=529200]")[0]!.args, {
    asset: "a.ogg", queue: JSON.stringify(["b.ogg", "c.ogg"]), fade: "2s", loopStart: "529200", volume: "80"});
  assert.deepEqual(operations("[ambience rain.ogg loop-start=1.5s loop-end=12s]")[0]!.args,
    {asset: "rain.ogg", loopStart: "1.5s", loopEnd: "12s"});
  assert.equal(problem("[bgm a.ogg b.ogg]", "PXSTORY1148").hint, "[bgm a.ogg then b.ogg]");
  assert.equal(problem("[bgm a.ogg then]", "PXSTORY1148").hint, "[bgm a.ogg then theme]");
  assert.equal(problem("[bgm a.ogg loop-start=soon]", "PXSTORY1143").hint, "[bgm a.ogg loop-start=12.5s]");
  // A small bare number is samples; it is almost always meant as seconds.
  const slip = problem("[bgm a.ogg loop-start=12]", "PXSTORY1143");
  assert.equal(slip.severity, "warning");
  assert.equal(slip.hint, "[bgm a.ogg loop-start=12s]");
  assert.match(problem("[bgm a.ogg loop-start=10s loop-end=5s]", "PXSTORY1143").hint ?? "", /loop-start=5s loop-end=10s/u);
});

test("the schema offers every style, position and the built-in rules to editors", () => {
  const schema = storyCommandSchema();
  const show = schema.find((item) => item.name === "show")!;
  const position = show.parameters.find((item) => item.name === "position")!.kind;
  assert.ok(position.type === "position");
  assert.deepEqual(position.values, storyCharacterPositions);
  const transition = show.parameters.find((item) => item.name === "transition")!.kind;
  assert.ok(transition.type === "enum");
  assert.deepEqual(transition.values, [...storyTransitionStyles, "auto"]);
  const rule = schema.find((item) => item.name === "transition")!.parameters.find((item) => item.name === "rule")!;
  assert.deepEqual(rule.kind, {type: "asset", category: "rule",
    builtins: ["horizontal", "vertical", "diagonal", "iris", "blinds", "checker", "noise"]});
  const bgm = schema.find((item) => item.name === "bgm")!;
  assert.equal(bgm.parameters.find((item) => item.name === "asset")!.separator, "then");
  assert.deepEqual(bgm.parameters.find((item) => item.name === "loop-start")!.kind, {type: "loopPoint"});
  for (const name of ["arrange", "transition.default", "bgm.queue", "bgm.queue.clear", "bgm.next", "bgm.pause", "bgm.resume"])
    assert.ok(schema.some((item) => item.name === name), name);
});
