import assert from "node:assert/strict";
import { pathToFileURL } from "node:url";
import path from "node:path";
import { fileURLToPath } from "node:url";

const modulePath = process.argv[2];
assert.ok(modulePath, "Usage: node scripts/test-wasm-preview.mjs <prismatix-preview.mjs>");

// Every timer callback the module runs: an idle memory-surface preview must
// run none between ticks (SDL's dummy audio device used to fire ~48 a second).
const timers = { fired: 0, intervals: new Set() };
const realSetTimeout = globalThis.setTimeout;
const realSetInterval = globalThis.setInterval;
const realClearInterval = globalThis.clearInterval;
globalThis.setTimeout = (callback, delay, ...rest) =>
  realSetTimeout(() => { timers.fired++; callback(...rest); }, delay);
globalThis.setInterval = (callback, delay, ...rest) => {
  const id = realSetInterval(() => { timers.fired++; callback(...rest); }, delay);
  timers.intervals.add(id);
  return id;
};
globalThis.clearInterval = (id) => {
  timers.intervals.delete(id);
  realClearInterval(id);
};
const idleTimerCallbacks = async (milliseconds) => {
  const before = timers.fired;
  await new Promise((resolve) => realSetTimeout(resolve, milliseconds));
  return timers.fired - before;
};
const absoluteModule = path.resolve(modulePath);
const createPreview = (await import(pathToFileURL(absoluteModule).href)).default;
const module = await createPreview({
  locateFile: (file) => path.join(path.dirname(absoluteModule), file),
});
const probe = module.cwrap("px_preview_test_conformance", "string", ["string"]);
const invoke = (request) => JSON.parse(probe(JSON.stringify(request)));

const unicode = invoke({
  kind: "unicode",
  text: "A👩‍👩‍👧‍👦中 אב",
  language: "ja",
  localeRightToLeft: false,
});
assert.equal(unicode.ok, true);
assert.deepEqual(unicode.clusters, ["A", "👩‍👩‍👧‍👦", "中", " ", "א", "ב"]);
assert.equal(unicode.graphemeBoundaries.at(-1), Buffer.byteLength("A👩‍👩‍👧‍👦中 אב"));
assert.equal(unicode.lineBreakBoundaries.at(-1), Buffer.byteLength("A👩‍👩‍👧‍👦中 אב"));
assert.ok(unicode.directions.some((entry) => entry.rightToLeft));
assert.ok(unicode.directions.some((entry) => !entry.rightToLeft));

const envelope = {
  protocol: "PrismatiXPreviewProtocol",
  schemaRevision: 1,
  protocolVersion: 1,
  type: "apply",
  sessionId: "wasm-ci-session",
  requestId: "wasm-ci-apply-1",
  documentId: "wasm-ci-scene",
  revision: 1,
  payload: {
    runtimeIr: JSON.stringify({
      format: "PrismatiXRuntimeIR",
      schemaRevision: 1,
      documentId: "wasm-ci-scene",
      committedRevision: 1,
      operations: [{
        operationId: "wasm-ci-op",
        sourceId: "wasm-ci-source",
        sourceLine: 1,
        kind: "dialogue",
        text: "@雪: 晚安",
        arguments: { speaker: "雪", text: "晚安" },
      }],
    }),
  },
};
const protocol = invoke({ kind: "protocol", envelope });
assert.equal(protocol.ok, true);
assert.equal(protocol.accepted, true);
assert.equal(protocol.revision, 1);
assert.equal(protocol.events[0].status, "applying");

const stale = structuredClone(envelope);
stale.protocolVersion = 2;
const rejected = invoke({ kind: "protocol", envelope: stale });
assert.equal(rejected.ok, true);
assert.equal(rejected.accepted, false);
assert.ok(rejected.events.some((event) =>
  event.diagnostics?.some((diagnostic) => diagnostic.code === "PXWASM-PROTOCOL-003")));

// The Screens editor's fields reach the module: a screen with sample data in a
// UI language is accepted; another engine line is refused with the side that
// is older (docs/studio-preview.md).
const screen = structuredClone(envelope);
Object.assign(screen.payload, {uiScreen: "save", uiLocale: "ja",
  uiSampleData: {format: "PrismatiXUiSampleData", version: 1, dialogue: {speaker: "雪"}}});
assert.equal(invoke({ kind: "protocol", envelope: screen }).accepted, true);
const newer = structuredClone(envelope);
newer.payload.projectEngineVersion = "99.0.0";
const refused = invoke({ kind: "protocol", envelope: newer });
assert.equal(refused.accepted, false);
assert.ok(refused.events.some((event) => event.diagnostics?.some((diagnostic) =>
  diagnostic.code === "PXPREVIEW-VERSION-001" && JSON.parse(diagnostic.details).older === "preview")));

// The memory surface draws without a page: Node has no DOM, canvas or Web
// Audio, as a Web Worker has none. A frame is RGBA at the requested size.
const createSession = module.cwrap("px_preview_create", "number", ["string"]);
const resize = module.cwrap("px_preview_resize", "number", ["number", "number", "number", "number", "number"]);
const tick = module.cwrap("px_preview_tick", "number", ["number", "number"]);
const frame = module.cwrap("px_preview_frame", "number", ["number"]);
const drain = module.cwrap("px_preview_drain_events", "string", ["number"]);
const destroy = module.cwrap("px_preview_destroy", null, ["number"]);
const handle = createSession(JSON.stringify({surface: "memory", width: 320, height: 180,
  logicalWidth: 1280, logicalHeight: 720}));
assert.ok(handle, "px_preview_create returned no handle");
const startup = JSON.parse(drain(handle));
assert.ok(!startup.some((event) => event.type === "crashed"), JSON.stringify(startup));
assert.ok(startup.some((event) => event.type === "state" && event.status === "ready"));
assert.equal(resize(handle, 160, 90, 2, 1), 1);
assert.equal(tick(handle, 0), 1);
const header = frame(handle) >>> 2;
assert.ok(header, "px_preview_frame returned no frame");
const [serial, width, height, pixels] = module.HEAPU32.subarray(header, header + 4);
assert.equal(serial, 1);
assert.equal(width, 320);
assert.equal(height, 180);
const rgba = module.HEAPU8.subarray(pixels, pixels + width * height * 4);
assert.ok(rgba.every((value, index) => index % 4 !== 3 || value === 255), "frame pixels are opaque");
assert.equal(tick(handle, 16), 1);
assert.equal(module.HEAPU32[(frame(handle) >>> 2)], 2);
// Between ticks nothing runs: no audio driver timer, no interval left armed.
const idleCallbacks = await idleTimerCallbacks(1000);
assert.equal(idleCallbacks, 0, `an idle memory-surface preview ran ${idleCallbacks} timer callbacks in 1 s`);
assert.equal(timers.intervals.size, 0, "an idle memory-surface preview keeps no interval timer armed");

// The Runtime IR written straight into the module (px_preview_stage_runtime_ir)
// instead of escaped into the envelope: the protocol takes it, once.
const stage = module.cwrap("px_preview_stage_runtime_ir", "number", ["number", "number"]);
const applyAt = module.cwrap("px_preview_apply", "number", ["number", "number"]);
const sendApply = (value) => {
  const bytes = new TextEncoder().encode(JSON.stringify(value));
  const pointer = module._malloc(bytes.length + 1);
  module.HEAPU8.set(bytes, pointer);
  module.HEAPU8[pointer + bytes.length] = 0;
  try {
    return applyAt(handle, pointer);
  } finally {
    module._free(pointer);
  }
};
const codesOf = (events) => events.flatMap((event) => (event.diagnostics ?? []).map((diagnostic) => diagnostic.code));
assert.equal(stage(handle, 0), 0);
assert.equal(stage(handle, 64 * 1024 * 1024 + 1), 0);
const runtimeIrBytes = new TextEncoder().encode(envelope.payload.runtimeIr);
const staged = stage(handle, runtimeIrBytes.length);
assert.ok(staged, "px_preview_stage_runtime_ir returned no buffer");
module.HEAPU8.set(runtimeIrBytes, staged);
const withoutRuntimeIr = structuredClone(envelope);
delete withoutRuntimeIr.payload.runtimeIr;
withoutRuntimeIr.requestId = "wasm-ci-staged";
// This module has no project files: the apply stops after the protocol took the Runtime IR.
assert.equal(sendApply(withoutRuntimeIr), 0);
const stagedCodes = codesOf(JSON.parse(drain(handle)));
assert.ok(!stagedCodes.includes("PXWASM-PROTOCOL-004"), JSON.stringify(stagedCodes));
assert.ok(stagedCodes.includes("PXWASM-ASSET-002"), JSON.stringify(stagedCodes));
// Used once: the next apply without one has no Runtime IR.
assert.equal(sendApply(withoutRuntimeIr), 0);
assert.ok(codesOf(JSON.parse(drain(handle))).includes("PXWASM-PROTOCOL-004"));
// The binary Runtime IR (format revision 2, what the compiler writes) stages
// the same way, and a damaged one is refused by the shared contract.
const sdk = await import(pathToFileURL(path.join(path.dirname(fileURLToPath(import.meta.url)), "..",
  "packages", "authoring-sdk", "dist", "src", "index.js")).href);
const binaryIr = sdk.encodeRuntimeIr(JSON.parse(envelope.payload.runtimeIr));
const stageBytes = (bytes) => {
  const at = stage(handle, bytes.length);
  assert.ok(at, "px_preview_stage_runtime_ir returned no buffer");
  module.HEAPU8.set(bytes, at);
};
stageBytes(binaryIr);
withoutRuntimeIr.requestId = "wasm-ci-staged-binary";
assert.equal(sendApply(withoutRuntimeIr), 0);
const binaryCodes = codesOf(JSON.parse(drain(handle)));
assert.ok(!binaryCodes.includes("PXWASM-RUNTIME-IR-001"), JSON.stringify(binaryCodes));
assert.ok(binaryCodes.includes("PXWASM-ASSET-002"), JSON.stringify(binaryCodes));
stageBytes(binaryIr.subarray(0, binaryIr.length - 3));
withoutRuntimeIr.requestId = "wasm-ci-staged-truncated";
assert.equal(sendApply(withoutRuntimeIr), 0);
const truncatedCodes = codesOf(JSON.parse(drain(handle)));
assert.ok(truncatedCodes.includes("PXWASM-RUNTIME-IR-001"), JSON.stringify(truncatedCodes));
assert.ok(truncatedCodes.includes("PXSDKIR1030"), JSON.stringify(truncatedCodes));
destroy(handle);

// A project in the module's file system, as the Studio writes it under
// /project: the Preview Host's fixture project, with the Story debugger's
// contract story and its source map at Runtime/main.pxmap.
const repository = path.join(path.dirname(fileURLToPath(import.meta.url)), "..");
const { readFileSync, readdirSync, statSync } = await import("node:fs");
const seed = (from, to) => {
  module.FS.mkdirTree(to);
  for (const name of readdirSync(from)) {
    const source = path.join(from, name);
    if (statSync(source).isDirectory()) seed(source, `${to}/${name}`);
    else module.FS.writeFile(`${to}/${name}`, readFileSync(source));
  }
};
seed(path.join(repository, "PrismatiXEngine", "Tests", "Fixtures", "PreviewHostScript"), "/project");
module.FS.mkdirTree("/project/Runtime");
module.FS.writeFile("/project/Runtime/main.pxmap",
  readFileSync(path.join(repository, "Contracts", "fixtures", "story-debug.pxmap")));
// Two more extensions, listed before the fixture's own and out of
// alphabetical order, one where an installed package lives
// (Content/Extensions/<owner>/<name>/): the Preview loads the project's
// whole list in its order, as the Preview Host does, without the apply
// naming them in runtimeFiles.
const orderExtension = (folder, id) => {
  module.FS.mkdirTree(`/project/${folder}`);
  module.FS.writeFile(`/project/${folder}/${id}.js`, `Engine.log("extension-order", ${JSON.stringify(id)});\n`);
  module.FS.writeFile(`/project/${folder}/${id}.pxextension`, JSON.stringify({format: "PrismatiXExtension",
    schemaRevision: 1, language: "javascript", id, version: "1.0.0", requiredEngineVersion: ">=0.1.0 <0.2.0",
    entry: `${id}.js`, capabilities: ["runtime"],
    safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true}, commands: [], actions: []}));
  return `${folder}/${id}.pxextension`;
};
const projectDocument = JSON.parse(module.FS.readFile("/project/project.pxproject", {encoding: "utf8"}));
projectDocument.extensions = [orderExtension("Content/Extensions/zeta", "zeta"),
  orderExtension("Content/Extensions/acme/first", "first"), ...projectDocument.extensions];
module.FS.writeFile("/project/project.pxproject", JSON.stringify(projectDocument));
const debugIr = JSON.parse(readFileSync(path.join(repository, "Contracts", "fixtures", "story-debug.pxir"), "utf8"));
const control = module.cwrap("px_preview_control", "number", ["number", "string"]);
const story = createSession(JSON.stringify({surface: "memory", width: 320, height: 180,
  logicalWidth: 1280, logicalHeight: 720}));
assert.ok(story, "px_preview_create returned no handle for the story session");
JSON.parse(drain(story));
const storyEnvelope = (revision, extra = {}) => ({...envelope, sessionId: "wasm-ci-debug",
  requestId: `wasm-ci-debug-apply-${revision}`, documentId: "contract.story-debug", revision,
  payload: {runtimeIr: JSON.stringify({...debugIr, committedRevision: revision}), ...extra}});
const applyStory = (revision, extra) => {
  const bytes = new TextEncoder().encode(JSON.stringify(storyEnvelope(revision, extra)));
  const pointer = module._malloc(bytes.length + 1);
  module.HEAPU8.set(bytes, pointer);
  module.HEAPU8[pointer + bytes.length] = 0;
  try { return applyAt(story, pointer); } finally { module._free(pointer); }
};
// Runs frames and returns every event they and `action` sent.
const run = (action, frames = 4) => {
  const result = action?.();
  const events = [];
  for (let index = 0; index < frames; index++) {
    tick(story, 16);
    events.push(...JSON.parse(drain(story)));
  }
  return {result, events};
};
const errorsIn = (events) => events.flatMap((event) => (event.diagnostics ?? [])
  .filter((diagnostic) => diagnostic.severity === "error" || diagnostic.severity === "fatal"));
let revision = 1;
const applied = run(() => applyStory(revision));
assert.equal(applied.result, 1, JSON.stringify(applied.events));
assert.deepEqual(errorsIn(applied.events), []);
assert.ok(applied.events.some((event) => event.type === "state" && event.status === "running" &&
  event.appliedRevision === revision), JSON.stringify(applied.events));
const loadOrder = applied.events.filter((event) => event.type === "output" && event.message?.includes("extension-order"))
  .map((event) => event.message.includes("zeta") ? "zeta" : "first");
assert.deepEqual(loadOrder, ["zeta", "first"],
  `the project's extensions load in its order, the installed package too: ${JSON.stringify(applied.events)}`);

// The Story debugger over the control channel (docs/studio-preview.md, "Story
// debugger"): {"command": "debug", "request": ...} is answered by a debug
// event {"kind": "storyDebug", "response": ...}; stops follow as events.
const debug = (request) => {
  const {result, events} = run(() => control(story, JSON.stringify({...envelope, type: "control",
    sessionId: "wasm-ci-debug", requestId: `wasm-ci-debug-${request.command}`, documentId: "contract.story-debug",
    revision, payload: {command: "debug", request}})));
  assert.equal(result, 1, `${request.command}: ${JSON.stringify(events)}`);
  const response = events.find((event) => event.type === "debug" && event.kind === "storyDebug" && event.response);
  assert.ok(response, `${request.command} has no answer: ${JSON.stringify(events)}`);
  return {response: response.response, events: events.filter((event) => event.type === "debug" &&
    event.kind === "storyDebug" && event.event).map((event) => event.event)};
};
const initialize = debug({command: "initialize", protocol: 1});
assert.equal(initialize.response.ok, true, JSON.stringify(initialize));
assert.equal(initialize.response.sourceMap, true, "the debugger reads Runtime/main.pxmap");
assert.equal(initialize.response.loaded, true);
const paused = debug({command: "pause"});
assert.equal(paused.response.ok, true, JSON.stringify(paused));
const pauseStop = paused.events.find((event) => event.event === "stopped");
assert.equal(pauseStop?.frames[0]?.line, 19, JSON.stringify(paused));
assert.equal(pauseStop.frames[0].name, "start");
const trace = debug({command: "stackTrace"});
assert.equal(trace.response.paused, true, JSON.stringify(trace));
const set = debug({command: "setBreakpoints", breakpoints: [{file: "Story/main.pxstory", line: 18}]});
assert.deepEqual(set.response.breakpoints, [{id: 1, verified: true, file: "Story/main.pxstory", line: 19,
  requestedLine: 18}]);
assert.equal(debug({command: "continue"}).response.ok, true);
// A new revision: the same breakpoint stops the new program on its first
// line, without being sent again.
revision = 2;
const reapplied = run(() => applyStory(revision));
assert.equal(reapplied.result, 1, JSON.stringify(reapplied.events));
const reStop = reapplied.events.find((event) => event.type === "debug" && event.kind === "storyDebug" &&
  event.event?.event === "stopped");
assert.equal(reStop?.event.reason, "breakpoint", JSON.stringify(reapplied.events));
assert.equal(reStop.event.frames[0].line, 19);
assert.equal(debug({command: "continue"}).response.ok, true);
assert.equal(debug({command: "setBreakpoints", breakpoints: []}).response.ok, true);

// The HUD in each passing state (uiScreen input, confirm, auto, skip, hidden)
// applies and draws, with sample data.
for (const state of ["input", "confirm", "auto", "skip", "hidden"]) {
  revision += 1;
  const shown = run(() => applyStory(revision, {uiScreen: state, uiLocale: "en",
    uiSampleData: {format: "PrismatiXUiSampleData", version: 1, dialogue: {speaker: "雪", text: "晚安"}}}));
  assert.equal(shown.result, 1, `${state}: ${JSON.stringify(shown.events)}`);
  assert.deepEqual(errorsIn(shown.events), [], state);
  assert.ok(shown.events.some((event) => event.type === "state" && event.status === "running" &&
    event.uiScreen === state && event.appliedRevision === revision), `${state}: ${JSON.stringify(shown.events)}`);
  const before = module.HEAPU32[frame(story) >>> 2];
  assert.equal(tick(story, 16), 1);
  assert.ok(module.HEAPU32[frame(story) >>> 2] > before, `${state} draws a frame`);
}

// A UI language that lacks some of the source language's strings: those
// show in the source language (en), as in the Player, and the Preview says
// how many; an empty translation is none, a Story line's key is left to the
// line's own fallback.
module.FS.writeFile("/project/Content/Localization/en.json", JSON.stringify({format: "PrismatiXLocale",
  schemaRevision: 1, locale: "en", strings: {"menu.start": "Start", "menu.quit": "Quit", "menu.extra": "Extras",
    "story-0001": "A line."}}));
module.FS.writeFile("/project/Content/Localization/ja.json", JSON.stringify({format: "PrismatiXLocale",
  schemaRevision: 1, locale: "ja", strings: {"menu.start": "はじめる", "menu.quit": ""}}));
revision += 1;
const japanese = run(() => applyStory(revision, {uiLocale: "ja"}));
assert.equal(japanese.result, 1, JSON.stringify(japanese.events));
assert.deepEqual(errorsIn(japanese.events), []);
const fallback = japanese.events.flatMap((event) => event.diagnostics ?? [])
  .find((diagnostic) => diagnostic.code === "PXWASM-LOCALE-003");
assert.match(fallback?.message ?? "", /^2 UI string\(s\) have no ja text and show in en$/u,
  `ja lacks menu.quit (empty) and menu.extra: ${JSON.stringify(japanese.events)}`);
revision += 1;
const english = run(() => applyStory(revision, {uiLocale: "en"}));
assert.ok(!english.events.some((event) => event.diagnostics?.some((diagnostic) =>
  diagnostic.code === "PXWASM-LOCALE-003")), "the source language falls back to nothing");
destroy(story);

console.log("PrismatiX WASM Preview protocol, Unicode parity, memory surface, staged (JSON and binary) Runtime IR, " +
  "the project's extensions in its order, the Story debugger control, the HUD state screens and UI strings " +
  "falling back to the source language passed");
