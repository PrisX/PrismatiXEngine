import assert from "node:assert/strict";
import {readFile, writeFile} from "node:fs/promises";
import {join, resolve} from "node:path";
import test from "node:test";

import {loadJsxUiDocument} from "../src/project/jsx.js";

// The native UiBehaviorAuthoring test runs these compiled scenes headless; this
// keeps them equal to what their TSX compiles to today. Refresh them with
// PRISMATIX_UPDATE_FIXTURES=1 after changing the TSX or the lowering.
const repository = resolve("../..");
const fixtures = join(repository, "PrismatiXEngine", "Tests", "Fixtures", "UiBehavior");
const starter = join(repository, "Samples", "Starter");
const update = process.env.PRISMATIX_UPDATE_FIXTURES === "1";

type Json = null | boolean | number | string | Json[] | {[key: string]: Json};
type Doc = {nodes: {id: string; name: string; parentId: string | null; [key: string]: Json}[];
  animations?: {clips: {id: string; name: string; duration: number; loop: boolean;
    tracks: {nodeId: string; property: string; keys: {time: number; value: Json; easing: string; interpolation: string}[]}[]}[];
  stateMachine: {entryStateId: string; parameters: Json[]; transitions: Json[];
    states: {id: string; name: string; clipId: string; position: Json}[]}}; [key: string]: Json | undefined | object};

async function compile(root: string, path: string): Promise<Doc> {
  return (await loadJsxUiDocument(root, path, "scene")).value as Doc;
}

async function matchesFixture(name: string, document: Doc): Promise<void> {
  const text = `${JSON.stringify(document, null, 2)}\n`;
  const file = join(fixtures, name);
  if (update) await writeFile(file, text, "utf8");
  else assert.equal((await readFile(file, "utf8")).replace(/\r\n/gu, "\n"), text,
    `${name} is stale; rerun with PRISMATIX_UPDATE_FIXTURES=1`);
}

/** What the Player can observe: ids replaced by names, and the unused curve of each first key dropped. */
function behaviour(document: Doc): Json {
  const names = new Map(document.nodes.map((node) => [node.id, node.name]));
  const animations = document.animations!;
  const clipName = new Map(animations.clips.map((clip) => [clip.id, clip.name]));
  return {
    nodes: document.nodes.map(({id: _id, parentId, ...rest}) =>
      ({...rest, parent: parentId === null ? null : names.get(parentId)!})) as Json,
    clips: animations.clips.map((clip) => ({name: clip.name, duration: clip.duration, loop: clip.loop,
      tracks: clip.tracks.map((track) => ({node: names.get(track.nodeId)!, property: track.property,
        // A segment plays the curve of the key it ends at, so the first key's never shows.
        keys: track.keys.map((key, index) => ({time: key.time, value: key.value, interpolation: key.interpolation,
          easing: index === 0 ? "-" : key.easing}))}))})),
    entry: animations.stateMachine.states.find((state) => state.id === animations.stateMachine.entryStateId)!.name,
    states: animations.stateMachine.states.map((state) => ({name: state.name, clip: clipName.get(state.clipId)!,
      position: state.position})),
    parameters: animations.stateMachine.parameters,
    transitions: animations.stateMachine.transitions,
    behaviorTriggers: document.behaviorTriggers as Json,
  };
}

test("the Starter splash written with fadeIn/fadeOut behaves exactly like the hand-written block it replaces", async () => {
  const authored = await compile(starter, "Content/UI/Splash.tsx");
  const raw = await compile(fixtures, "SplashRaw.tsx");
  assert.deepEqual(behaviour(authored), behaviour(raw));
  const lines = async (file: string) => (await readFile(file, "utf8")).trimEnd().split(/\r?\n/u).length;
  assert.ok(await lines(join(starter, "Content/UI/Splash.tsx")) <= 15);
  assert.ok(await lines(join(fixtures, "SplashRaw.tsx")) >= 90);
  await matchesFixture("Splash.authored.pxui", authored);
  await matchesFixture("Splash.raw.pxui", raw);
});

test("the state machine fixture compiles to the scene the native test runs", async () => {
  const first = await compile(fixtures, "Machine.tsx");
  const second = await compile(fixtures, "Machine.tsx");
  assert.equal(JSON.stringify(second), JSON.stringify(first));
  await matchesFixture("Machine.pxui", first);
});
