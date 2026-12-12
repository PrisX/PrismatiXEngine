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

console.log("PrismatiX WASM Preview protocol, Unicode parity, memory surface and staged (JSON and binary) Runtime IR passed");
