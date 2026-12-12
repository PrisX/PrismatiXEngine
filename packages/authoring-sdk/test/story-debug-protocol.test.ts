// The Story debugger protocol from the editor's side, against the same
// fixture the engine replays (PrismatiXEngine/Tests/StoryDebuggerTests.cpp):
// what an editor builds is what the engine was sent, and everything the
// engine answered passes the editor's checks.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";

import {compileStory, isStoryDebugRequest, parseStory, parseStoryDebugMessage, storyDebugExpression,
  storyDebugProtocol} from "../src/index.js";
import type {StoryDebugStoppedEvent} from "../src/index.js";

const fixture = (name: string): string =>
  readFileSync(new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url), "utf8");

interface Step {
  readonly request?: Record<string, unknown>;
  readonly response?: unknown;
  readonly host?: "start" | "advance";
  readonly events: readonly unknown[];
}
const protocol = JSON.parse(fixture("story-debug-protocol.json")) as {format: string; steps: Step[]};

test("the fixture's story is what the compiler writes for it", () => {
  const compiled = compileStory(parseStory(fixture("story-debug.pxstory"), "Story/main.pxstory"),
    {documentId: "contract.story-debug", committedRevision: 1});
  assert.deepEqual(compiled.runtimeIr, JSON.parse(fixture("story-debug.pxir")));
  assert.deepEqual(compiled.sourceMap, JSON.parse(fixture("story-debug.pxmap")));
});

test("every request the engine was sent is one this SDK builds", () => {
  assert.equal(protocol.format, "PrismatiXStoryDebugFixture");
  const requests = protocol.steps.flatMap((step) => step.request === undefined ? [] : [step.request]);
  assert.ok(requests.length > 20);
  for (const request of requests) {
    if (request.command === "jump" || request.protocol === 2) {
      assert.equal(isStoryDebugRequest(request), false, JSON.stringify(request));
      continue;
    }
    assert.equal(isStoryDebugRequest(request), true, JSON.stringify(request));
  }
  // Compiled expressions are exactly what storyDebugExpression writes.
  const breakpoints = requests.find((request) => request.command === "setBreakpoints")!;
  const condition = (breakpoints.breakpoints as {condition?: unknown}[])[1]!.condition;
  assert.deepEqual(condition, storyDebugExpression("gold > 100"));
  const watches = requests.find((request) => request.command === "setWatches")!.watches as unknown[];
  assert.deepEqual(watches[2], storyDebugExpression("gold * 2"));
  const evaluate = requests.find((request) => request.command === "evaluate")!;
  assert.deepEqual(evaluate, {command: "evaluate", ...storyDebugExpression("gold + 1")});
});

test("everything the engine answered passes the editor's checks", () => {
  let responses = 0;
  let events = 0;
  for (const step of protocol.steps) {
    if (step.request !== undefined) {
      const parsed = parseStoryDebugMessage(step.response);
      assert.ok(parsed, `response to ${JSON.stringify(step.request)}: ${JSON.stringify(step.response)}`);
      responses += 1;
    }
    for (const event of step.events) {
      assert.ok(parseStoryDebugMessage(event), JSON.stringify(event));
      events += 1;
    }
  }
  assert.ok(responses > 20 && events > 8);
  // The session the fixture records, in the editor's terms.
  const stops = protocol.steps.flatMap((step) => step.events)
    .map((event) => parseStoryDebugMessage(event)!)
    .filter((event): event is StoryDebugStoppedEvent => "event" in event && event.event === "stopped");
  const top = stops.map((stop) => `${stop.frames[0]!.kind}:${stop.frames[0]!.name}:${stop.frames[0]!.line}`);
  assert.deepEqual(top.slice(0, 6), ["scene:start:21", "command:登場:7", "command:登場:8", "command:招手:12",
    "scene:start:22", "subroutine:價格:27"]);
  assert.deepEqual(protocol.steps.flatMap((step) => step.events).at(-1), {event: "ended"});
});

test("messages a revision does not define are refused, never guessed at", () => {
  assert.equal(storyDebugProtocol, 1);
  assert.equal(parseStoryDebugMessage({event: "stopped", reason: "breakpoint", frames: [], watches: [], hiddenFrames: 0}),
    undefined);
  assert.equal(parseStoryDebugMessage({ok: false, command: "next", error: {code: "E1", message: "", fix: ""}}), undefined);
  assert.equal(parseStoryDebugMessage({ok: true, command: "teleport"}), undefined);
  assert.equal(parseStoryDebugMessage("stopped"), undefined);
  // Breakpoints bound again after a reload; pending ones wait for the story.
  const bound = {event: "breakpoints", breakpoints: [{id: 1, verified: true, file: "Story/main.pxstory", line: 2},
    {id: 2, verified: false, pending: true, file: "Story/main.pxstory", line: 9, message: "Waits for the story to load"}]};
  assert.deepEqual(parseStoryDebugMessage(bound), bound);
  assert.equal(parseStoryDebugMessage({event: "breakpoints", breakpoints: [{id: 1, verified: false}]}), undefined);
  // state lists the same breakpoints, so an editor that connects late draws them; a count is an older engine's.
  const state = {ok: true, command: "state", paused: false, vmState: "notLoaded", breakpoints: bound.breakpoints, watches: 0};
  assert.deepEqual(parseStoryDebugMessage(state), state);
  assert.equal(parseStoryDebugMessage({...state, breakpoints: 2}), undefined);
  assert.ok("error" in storyDebugExpression("gold >"));
});
