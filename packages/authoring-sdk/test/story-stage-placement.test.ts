import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";

import {arrangeStoryStage, storyCharacterPositions, storyEase, storyStageMoveX, storyStagePositionX,
  type StoryCharacterPosition, type StoryStageActor} from "../src/index.js";

// What the Player's QA state reported for each screenshot of a staging
// journey (zh-TW and ja-JP): every actor's slot, where it stands and where it
// is going, on a 1280-wide stage. Slots are the Runtime IR's numbers.
interface DumpActor {readonly who: string; readonly slot: number; readonly x: number; readonly targetX: number;
  readonly moving: boolean}
interface Dump {readonly name: string; readonly arrange: boolean; readonly actors: readonly DumpActor[]}
const dumps = readFileSync(new URL("../../test/fixtures/stage/player-positions.jsonl", import.meta.url), "utf8")
  .trim().split("\n").map((line) => JSON.parse(line) as Dump);
const slotPositions: Readonly<Record<number, StoryCharacterPosition>> = {
  1: "left", 2: "center", 3: "right", 4: "far-left", 5: "center-left", 6: "center-right", 7: "far-right",
  8: "offstage-left", 9: "offstage-right"};
const stageWidth = 1280;

test("arranging the stage gives the Player's positions", () => {
  assert.ok(dumps.length >= 30);
  let previous: Dump | undefined;
  for (const dump of dumps) {
    // The Player lists actors left to right by where they stand; arranged
    // ones came on in that order.
    const actors: StoryStageActor[] = dump.actors.map((actor, order) => ({id: actor.who, order,
      ...(actor.slot === 0 ? {} : {position: slotPositions[actor.slot]}),
      ...(previous?.actors.some((before) => before.who === actor.who)
        ? {x: previous.actors.find((before) => before.who === actor.who)!.targetX} : {})}));
    const entering = dump.actors.find((actor) => !previous?.actors.some((before) => before.who === actor.who))?.who;
    const placed = arrangeStoryStage(stageWidth, actors, {autoArrange: dump.arrange,
      ...(entering === undefined ? {} : {entering})});
    for (const [index, actor] of dump.actors.entries()) {
      // Offstage depends on the picture's width on stage, which the dump does not record.
      if (actor.slot >= 8) continue;
      assert.equal(Math.round(placed[index]!.targetX), actor.targetX, `${dump.name}: ${actor.who}`);
    }
    previous = dump;
  }
});

test("named positions, offstage, the centre for none, and the picture's anchor", () => {
  assert.deepEqual(storyCharacterPositions.slice(0, 7).map((position) => storyStagePositionX(position, 1280)),
    [160, 320, 480, 640, 800, 960, 1120]);
  assert.equal(storyStagePositionX(undefined, 1280), 640);
  assert.equal(storyStagePositionX("offstage-left", 1280, {width: 332}), -166);
  assert.equal(storyStagePositionX("offstage-right", 1280, {width: 400, anchor: 0.25}), 1380);
  // A picture not decoded yet counts as 0.6 of the stage.
  assert.equal(storyStagePositionX("offstage-left", 1000), -300);
});

test("arranged actors spread in the order they came on; a newcomer is placed at once, the others ease", () => {
  const placed = arrangeStoryStage(1200, [
    {id: "b", order: 2, x: 600}, {id: "a", order: 1, x: 600}, {id: "named", order: 0, position: "far-right"},
    {id: "leaving", order: 3, x: 900, exiting: true}], {entering: "b"});
  assert.deepEqual(placed.map(({id, targetX, eases}) => [id, targetX, eases]),
    [["b", 800, false], ["a", 400, true], ["named", 1050, false], ["leaving", 900, false]]);
  // Arranging off: a newcomer stands at the centre, nobody else moves.
  assert.deepEqual(arrangeStoryStage(1200, [{id: "a", order: 0, x: 400}, {id: "b", order: 1}],
    {autoArrange: false, entering: "b"}).map((item) => item.targetX), [400, 600]);
});

test("moves ease as the Player's do", () => {
  assert.equal(storyStageMoveX(0, 100, 0.15, 0.3, "linear"), 50);
  assert.equal(storyStageMoveX(0, 100, 0.3, 0.3), 100);
  assert.ok(Math.abs(storyStageMoveX(0, 100, 0.15, 0.3) - 87.5) < 1e-9);
  assert.equal(storyEase("unknown", 0.25), 0.25);
  assert.equal(storyEase("outBounce", 1), 1);
});
