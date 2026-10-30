import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";
import {
  compileStory, decodeRuntimeIr, decodeSourceMap, encodeRuntimeIr, encodeSourceMap, isBinaryRuntimeDocument,
  parseStory, RuntimeBinaryError, runtimeBinaryFormatRevision, validateDocument,
} from "../src/index.js";
import type {RuntimeIrDocument, RuntimeSourceMap} from "../src/index.js";

const fixture = (name: string): Buffer => readFileSync(new URL(`../../../../Contracts/fixtures/${name}`, import.meta.url));

const document: RuntimeIrDocument = {
  format: "PrismatiXRuntimeIR", schemaRevision: 1, documentId: "scene-01", committedRevision: 2 ** 40,
  operations: [
    {operationId: "op-0123456789abcdef", sourceId: "story-fedcba9876543210", sourceLine: 1, kind: "label",
      text: "*start", arguments: {target: "start"}},
    {operationId: "0123456789abcdef", sourceId: "story-project-ffffffffffffffff", sourceLine: 4_000_000_000,
      kind: "dialogue", text: "晚安🌙", arguments: {speaker: "雪", text: "晚安🌙"}},
    {operationId: "e1b61b69-8441-44f3-99c1-7232ce273187", sourceId: "OP-0123456789ABCDEF", sourceLine: 7,
      kind: "narration", text: "", arguments: {text: ""}},
    // Keys in code point order (UTF-8 byte order), not UTF-16 order: U+1F600 after U+FFFD.
    {operationId: "op-0000000000000000", sourceId: "x", sourceLine: 8, kind: "wait", text: "[wait]",
      arguments: {"\u{1F600}": "emoji", "�": "replacement", duration: "1s", a: "first"}},
  ],
};
const map: RuntimeSourceMap = {
  format: "PrismatiXSourceMap", schemaRevision: 1, documentId: "scene-01",
  mappings: [
    {operationId: "op-0123456789abcdef", sourceId: "story-fedcba9876543210", sourceUri: "Story/a.pxstory",
      startLine: 1, startColumn: 1, endLine: 1, endColumn: 7},
    {operationId: "0123456789abcdef", sourceId: "plain", sourceUri: "Story/日本/b.pxstory",
      startLine: 9, startColumn: 3, endLine: 12, endColumn: 1},
  ],
};

function rejects(work: () => unknown, code: string, message?: RegExp): void {
  assert.throws(work, (error: unknown) => {
    assert.ok(error instanceof RuntimeBinaryError, String(error));
    assert.equal(error.code, code);
    if (message) assert.match(error.message, message);
    return true;
  });
}

test("binary goldens match the JSON goldens and what the compiler writes", () => {
  const ir = JSON.parse(fixture("story-compiler-golden.pxir").toString("utf8")) as RuntimeIrDocument;
  const sourceMap = JSON.parse(fixture("story-compiler-golden.pxmap").toString("utf8")) as RuntimeSourceMap;
  const binaryIr = fixture("story-compiler-golden.binary.pxir");
  const binaryMap = fixture("story-compiler-golden.binary.pxmap");
  assert.deepEqual(Buffer.from(encodeRuntimeIr(ir)), binaryIr);
  assert.deepEqual(Buffer.from(encodeSourceMap(sourceMap)), binaryMap);
  assert.deepEqual(decodeRuntimeIr(binaryIr), ir);
  assert.deepEqual(decodeSourceMap(binaryMap), sourceMap);
  const compiled = compileStory(parseStory(fixture("story-compiler-golden.pxstory").toString("utf8"),
    "Contracts/fixtures/story-compiler-golden.pxstory"), {documentId: "contract.story-golden", committedRevision: 1});
  assert.deepEqual(Buffer.from(encodeRuntimeIr(compiled.runtimeIr!)), binaryIr);
  assert.deepEqual(Buffer.from(encodeSourceMap(compiled.sourceMap!)), binaryMap);
});

test("documents round-trip through the binary form", () => {
  const bytes = encodeRuntimeIr(document);
  assert.equal(isBinaryRuntimeDocument(bytes), true);
  assert.deepEqual([...bytes.subarray(0, 8)], [0x89, 0x50, 0x58, 0x49, 0x52, 0x0d, 0x0a, 0x1a]);
  assert.equal(bytes[8], runtimeBinaryFormatRevision);
  const decoded = decodeRuntimeIr(bytes);
  assert.deepEqual(decoded, document);
  assert.equal(validateDocument("runtimeIr", decoded).valid, true);
  assert.deepEqual(encodeRuntimeIr(decoded), bytes);
  assert.deepEqual(decodeSourceMap(encodeSourceMap(map)), map);
  // An argument named __proto__ stays an own key.
  const proto: RuntimeIrDocument = {...document, operations: [{...document.operations[0]!,
    arguments: JSON.parse('{"__proto__":"x","target":"start"}') as Record<string, string>}]};
  const back = decodeRuntimeIr(encodeRuntimeIr(proto));
  assert.deepEqual(Object.keys(back.operations[0]!.arguments), ["__proto__", "target"]);
  assert.equal(Object.getPrototypeOf(back.operations[0]!.arguments), Object.prototype);
});

test("the same text is stored once", () => {
  const line = "很長的一句台詞，".repeat(40);
  const operations = Array.from({length: 50}, (_, index) => ({
    operationId: `op-${index.toString(16).padStart(16, "0")}`, sourceId: `story-${index.toString(16).padStart(16, "0")}`,
    sourceLine: index + 1, kind: "dialogue", text: line, arguments: {speaker: "雪", text: line}}));
  const bytes = encodeRuntimeIr({...document, operations});
  const json = JSON.stringify({...document, operations});
  assert.ok(bytes.length < Buffer.byteLength(line) + 50 * 32, `${bytes.length} bytes`);
  assert.ok(bytes.length * 20 < Buffer.byteLength(json));
});

test("decoding reads JSON too, and refuses unknown revisions by number", () => {
  assert.deepEqual(decodeRuntimeIr(JSON.stringify(document)), document);
  assert.deepEqual(decodeRuntimeIr(Buffer.from(JSON.stringify(document))), document);
  assert.deepEqual(decodeSourceMap(JSON.stringify(map)), map);
  rejects(() => decodeRuntimeIr("{not json"), "PXSDKIR1001");

  const future = encodeRuntimeIr(document);
  future[8] = 3;
  rejects(() => decodeRuntimeIr(future), "PXSDKIR1003", /revision 3; this reader reads revision 1 \(JSON\) and revision 2/u);
  const flagged = encodeRuntimeIr(document);
  flagged[12] = 1;
  rejects(() => decodeRuntimeIr(flagged), "PXSDKIR1031");
  const futureMap = encodeSourceMap(map);
  futureMap[8] = 7;
  rejects(() => decodeSourceMap(futureMap), "PXSDKMAP1103", /revision 7/u);
  rejects(() => decodeRuntimeIr(encodeSourceMap(map)), "PXSDKIR1002", /binary source map/u);
  rejects(() => decodeSourceMap(encodeRuntimeIr(document)), "PXSDKMAP1102", /binary Runtime IR/u);
});

test("corrupt binary input is refused with RuntimeBinaryError, never another error", () => {
  const bytes = encodeRuntimeIr(document);
  const mapBytes = encodeSourceMap(map);
  for (let size = 1; size < bytes.length; size += 1)
    assert.throws(() => decodeRuntimeIr(bytes.subarray(0, size)), RuntimeBinaryError, `truncated at ${size}`);
  for (let size = 1; size < mapBytes.length; size += 1)
    assert.throws(() => decodeSourceMap(mapBytes.subarray(0, size)), RuntimeBinaryError, `truncated at ${size}`);
  rejects(() => decodeRuntimeIr(Uint8Array.of(...bytes, 0)), "PXSDKIR1030", /bytes after the last operation/u);

  let state = 0x2545f491;
  const next = (): number => {
    state ^= state << 13; state >>>= 0;
    state ^= state >>> 17;
    state ^= state << 5; state >>>= 0;
    return state;
  };
  for (let round = 0; round < 5_000; round += 1) {
    for (const [original, decode] of [[bytes, decodeRuntimeIr], [mapBytes, decodeSourceMap]] as const) {
      const damaged = Uint8Array.from(original);
      for (let change = 0, changes = 1 + next() % 4; change < changes; change += 1)
        damaged[8 + next() % (damaged.length - 8)] = next() & 0xff;
      try { decode(damaged); }
      catch (error) { assert.ok(error instanceof RuntimeBinaryError, `round ${round}: ${String(error)}`); }
    }
  }
});
