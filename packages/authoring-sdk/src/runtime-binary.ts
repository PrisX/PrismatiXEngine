// The binary Runtime IR and source map (format revision 2), as the compiler
// writes Runtime/*.pxir and *.pxmap. The JSON documents (schemaRevision 1)
// stay the in-memory model and the debug and interchange form; this is only
// their encoding. The layout is specified in docs/authoring.md ("Runtime IR
// format") and mirrored by the engine (Engine/SDK/ContractBinary.h): both
// write the same bytes for the same document.

import type {RuntimeIrDocument, RuntimeIrOperation, RuntimeSourceMap, SourceMapEntry, SourceMapMacroFrame} from "./types.js";

/** The format revision of the binary form; revision 1 is the JSON form. */
export const runtimeBinaryFormatRevision = 2;
const runtimeIrMagic = Uint8Array.of(0x89, 0x50, 0x58, 0x49, 0x52, 0x0d, 0x0a, 0x1a);  // \x89PXIR\r\n\x1a
const sourceMapMagic = Uint8Array.of(0x89, 0x50, 0x58, 0x4d, 0x50, 0x0d, 0x0a, 0x1a);  // \x89PXMP\r\n\x1a
const maximumBytes = 64 * 1024 * 1024;
const maximumOperations = 1_000_000;
const maximumArguments = 1_024;
// Macros nest at most 16 deep (story-macros.ts).
const maximumMacroFrames = 16;
const maximumIrString = 1024 * 1024;
const maximumMapString = 4 * 1024;
const maximumStrings = 16 * 1024 * 1024;

export class RuntimeBinaryError extends Error {
  readonly code: string;
  constructor(code: string, message: string) {
    super(`${code} ${message}`);
    this.code = code;
    this.name = "RuntimeBinaryError";
  }
}

const encoder = new TextEncoder();
const decoder = new TextDecoder("utf-8", {fatal: true});

class Writer {
  bytes: Uint8Array;
  length = 0;
  constructor(capacity: number) { this.bytes = new Uint8Array(Math.max(64, capacity)); }

  reserve(extra: number): void {
    if (this.length + extra <= this.bytes.length) return;
    let capacity = this.bytes.length * 2;
    while (capacity < this.length + extra) capacity *= 2;
    const grown = new Uint8Array(capacity);
    grown.set(this.bytes.subarray(0, this.length));
    this.bytes = grown;
  }
  raw(value: Uint8Array): void {
    this.reserve(value.length);
    this.bytes.set(value, this.length);
    this.length += value.length;
  }
  u32(value: number): void {
    this.reserve(4);
    for (let shift = 0; shift < 32; shift += 8) this.bytes[this.length++] = (value >>> shift) & 0xff;
  }
  varint(value: number): void {
    this.reserve(10);
    // Numbers here are integers below 2^53; >>> only works below 2^32.
    while (value >= 0x80) {
      this.bytes[this.length++] = (value % 0x80) | 0x80;
      value = Math.floor(value / 0x80);
    }
    this.bytes[this.length++] = value;
  }
  string(value: string): void {
    // UTF-8 is at most three bytes per UTF-16 unit.
    this.reserve(value.length * 3 + 5);
    if (isAscii(value)) {
      this.varint(value.length);
      for (let index = 0; index < value.length; index += 1) this.bytes[this.length++] = value.charCodeAt(index);
      return;
    }
    const encoded = encoder.encode(value);
    this.varint(encoded.length);
    this.raw(encoded);
  }
  done(): Uint8Array { return this.bytes.slice(0, this.length); }
}

function isAscii(value: string): boolean {
  for (let index = 0; index < value.length; index += 1) if (value.charCodeAt(index) > 0x7f) return false;
  return true;
}

/** Strings in first-use order, as the engine's encoder builds its table. */
class StringTable {
  readonly indices = new Map<string, number>();
  readonly strings: string[] = [];
  index(value: string): number {
    let found = this.indices.get(value);
    if (found === undefined) {
      found = this.strings.length;
      this.indices.set(value, found);
      this.strings.push(value);
    }
    return found;
  }
}

const hexSuffix = /^[0-9a-f]{16}$/u;

/** An identity: a table string, or a table prefix and 16 hex digits as 8 bytes. */
function writeIdentity(body: Writer, table: StringTable, identity: string): void {
  const suffix = identity.length >= 16 ? identity.slice(-16) : "";
  if (suffix !== "" && hexSuffix.test(suffix)) {
    body.varint(table.index(identity.slice(0, -16)) * 2 + 1);
    const high = Number.parseInt(suffix.slice(0, 8), 16);
    const low = Number.parseInt(suffix.slice(8), 16);
    body.reserve(8);
    for (let shift = 0; shift < 32; shift += 8) body.bytes[body.length++] = (low >>> shift) & 0xff;
    for (let shift = 0; shift < 32; shift += 8) body.bytes[body.length++] = (high >>> shift) & 0xff;
  } else body.varint(table.index(identity) * 2);
}

/** Code point order, which is UTF-8 byte order (the engine sorts keys by bytes). */
function compareCodePoints(left: string, right: string): number {
  const length = Math.min(left.length, right.length);
  for (let index = 0; index < length; index += 1) {
    const a = left.charCodeAt(index);
    const b = right.charCodeAt(index);
    if (a === b) continue;
    // A surrogate (a code point above U+FFFF) sorts after every BMP unit.
    const surrogateA = a >= 0xd800 && a <= 0xdfff;
    const surrogateB = b >= 0xd800 && b <= 0xdfff;
    if (surrogateA !== surrogateB) return surrogateA ? 1 : -1;
    return a - b;
  }
  return left.length - right.length;
}

/**
 * Source map flag: every mapping is followed by its macro frames (a count,
 * then name, file and line of each). Unset when no operation comes from a
 * macro, so such a map is the same bytes as before the flag existed.
 */
const sourceMapMacroFramesFlag = 1;

function finish(magic: Uint8Array, table: StringTable, body: Writer, flags = 0): Uint8Array {
  const head = new Writer(body.length + table.strings.length * 8 + 32);
  head.raw(magic);
  head.u32(runtimeBinaryFormatRevision);
  head.u32(flags);
  head.varint(table.strings.length);
  for (const value of table.strings) head.string(value);
  head.raw(body.bytes.subarray(0, body.length));
  return head.done();
}

/** The binary form of a Runtime IR document (Runtime/*.pxir). */
export function encodeRuntimeIr(document: RuntimeIrDocument): Uint8Array {
  const table = new StringTable();
  const body = new Writer(document.operations.length * 40 + 64);
  body.varint(table.index(document.documentId));
  body.varint(document.committedRevision);
  body.varint(document.operations.length);
  for (const operation of document.operations) {
    body.varint(table.index(operation.kind));
    writeIdentity(body, table, operation.operationId);
    writeIdentity(body, table, operation.sourceId);
    body.varint(operation.sourceLine);
    body.varint(table.index(operation.text));
    const keys = Object.keys(operation.arguments);
    if (keys.length > 1) keys.sort(compareCodePoints);
    body.varint(keys.length);
    for (const key of keys) {
      body.varint(table.index(key));
      body.varint(table.index(operation.arguments[key]!));
    }
  }
  return finish(runtimeIrMagic, table, body);
}

/** The binary form of a source map (Runtime/*.pxmap). */
export function encodeSourceMap(map: RuntimeSourceMap): Uint8Array {
  const table = new StringTable();
  const body = new Writer(map.mappings.length * 26 + 64);
  const frames = map.mappings.some((mapping) => (mapping.macroFrames?.length ?? 0) > 0);
  body.varint(table.index(map.documentId));
  body.varint(map.mappings.length);
  for (const mapping of map.mappings) {
    writeIdentity(body, table, mapping.operationId);
    writeIdentity(body, table, mapping.sourceId);
    body.varint(table.index(mapping.sourceUri));
    body.varint(mapping.startLine);
    body.varint(mapping.startColumn);
    body.varint(mapping.endLine - mapping.startLine);
    body.varint(mapping.endColumn);
    if (!frames) continue;
    body.varint(mapping.macroFrames?.length ?? 0);
    for (const frame of mapping.macroFrames ?? []) {
      body.varint(table.index(frame.name));
      body.varint(table.index(frame.sourceUri));
      body.varint(frame.line);
    }
  }
  return finish(sourceMapMagic, table, body, frames ? sourceMapMacroFramesFlag : 0);
}

class Reader {
  offset = 0;
  constructor(readonly bytes: Uint8Array, readonly fail: (where: string) => never) {}
  remaining(): number { return this.bytes.length - this.offset; }
  u32(): number {
    if (this.remaining() < 4) this.fail("its header");
    const value = (this.bytes[this.offset]! | this.bytes[this.offset + 1]! << 8 |
      this.bytes[this.offset + 2]! << 16 | this.bytes[this.offset + 3]! << 24) >>> 0;
    this.offset += 4;
    return value;
  }
  varint(where: string): number {
    let value = 0;
    let scale = 1;
    for (let count = 0; count < 8; count += 1) {
      if (this.offset >= this.bytes.length) this.fail(where);
      const byte = this.bytes[this.offset++]!;
      value += (byte & 0x7f) * scale;
      if ((byte & 0x80) === 0) {
        if (!Number.isSafeInteger(value)) this.fail(where);
        return value;
      }
      scale *= 0x80;
    }
    // Eight varint bytes hold 56 bits: past what a document can use.
    return this.fail(where);
  }
  index(size: number, where: string): number {
    const value = this.varint(where);
    if (value >= size) this.fail(where);
    return value;
  }
  count(limit: number, where: string): number {
    const value = this.varint(where);
    if (value > limit || value > this.remaining()) this.fail(where);
    return value;
  }
  identity(strings: readonly string[], where: string): string {
    const tag = this.varint(where);
    const text = strings[Math.floor(tag / 2)];
    if (text === undefined) this.fail(where);
    if (tag % 2 === 0) return text;
    if (this.remaining() < 8) this.fail(where);
    const at = this.offset;
    const word = (start: number) => (this.bytes[start]! | this.bytes[start + 1]! << 8 |
      this.bytes[start + 2]! << 16 | this.bytes[start + 3]! << 24) >>> 0;
    const low = word(at);
    const high = word(at + 4);
    this.offset += 8;
    return `${text}${high.toString(16).padStart(8, "0")}${low.toString(16).padStart(8, "0")}`;
  }
  strings(maximum: number): string[] {
    const count = this.count(maximumStrings, "its string table");
    const strings = new Array<string>(count);
    for (let index = 0; index < count; index += 1) {
      const size = this.varint("its string table");
      if (size > maximum || size > this.remaining()) this.fail("its string table");
      const start = this.offset;
      this.offset += size;
      let ascii = true;
      for (let at = start; at < this.offset; at += 1) if (this.bytes[at]! > 0x7f) { ascii = false; break; }
      if (ascii) {
        strings[index] = size < 64 ? String.fromCharCode(...this.bytes.subarray(start, this.offset))
          : decoder.decode(this.bytes.subarray(start, this.offset));
        continue;
      }
      try { strings[index] = decoder.decode(this.bytes.subarray(start, this.offset)); }
      catch { this.fail("its string table"); }
    }
    return strings;
  }
}

function bytesOf(input: Uint8Array | string): Uint8Array {
  return typeof input === "string" ? encoder.encode(input) : input;
}

function hasMagic(bytes: Uint8Array, magic: Uint8Array): boolean {
  if (bytes.length < magic.length) return false;
  for (let index = 0; index < magic.length; index += 1) if (bytes[index] !== magic[index]) return false;
  return true;
}

/** True for the binary form of either document (it starts with byte 0x89). */
export function isBinaryRuntimeDocument(input: Uint8Array): boolean {
  return input.length > 0 && input[0] === 0x89;
}

function header(bytes: Uint8Array, magic: Uint8Array, other: Uint8Array, kind: string, code: string,
  fail: (where: string) => never, allowedFlags = 0): Reader & {readonly flags: number} {
  if (bytes.length > maximumBytes) throw new RuntimeBinaryError(`${code}07`, `${kind} exceeds the size limit`);
  if (!hasMagic(bytes, magic))
    throw new RuntimeBinaryError(`${code}02`, `${kind} format is not ${kind === "Runtime IR"
      ? "PrismatiXRuntimeIR" : "PrismatiXSourceMap"}${hasMagic(bytes, other)
      ? ` (this is a binary ${kind === "Runtime IR" ? "source map" : "Runtime IR"})` : " (unknown binary signature)"}`);
  const reader = new Reader(bytes, fail);
  reader.offset = magic.length;
  const revision = reader.u32();
  const flags = reader.u32();
  if (revision !== runtimeBinaryFormatRevision)
    throw new RuntimeBinaryError(`${code}03`, `Unsupported ${kind} format revision ${revision}; ` +
      "this reader reads revision 1 (JSON) and revision 2 (binary)");
  if ((flags & ~allowedFlags) !== 0)
    throw new RuntimeBinaryError(`${code}31`, `Binary ${kind} sets flags that revision 2 does not define`);
  return Object.assign(reader, {flags});
}

function parseJson(bytes: Uint8Array | string, kind: string, code: string): unknown {
  try { return JSON.parse(typeof bytes === "string" ? bytes : decoder.decode(bytes)); }
  catch { throw new RuntimeBinaryError(`${code}01`, `${kind} is neither binary nor JSON`); }
}

/**
 * Reads a Runtime IR file, binary (revision 2) or JSON (revision 1), into its
 * document. A binary file is decoded and its structure checked; validate the
 * document (validateDocument("runtimeIr", ...)) as for JSON before trusting
 * its contents. Throws RuntimeBinaryError (PXSDKIR10xx) on a corrupt file or
 * an unknown revision.
 */
export function decodeRuntimeIr(input: Uint8Array | string): RuntimeIrDocument {
  if (typeof input === "string" || !isBinaryRuntimeDocument(input))
    return parseJson(input, "Runtime IR", "PXSDKIR10") as RuntimeIrDocument;
  const bytes = bytesOf(input);
  const fail = (where: string): never => {
    throw new RuntimeBinaryError("PXSDKIR1030", `Binary Runtime IR is truncated or corrupt in ${where}`);
  };
  const reader = header(bytes, runtimeIrMagic, sourceMapMagic, "Runtime IR", "PXSDKIR10", fail);
  const strings = reader.strings(maximumIrString);
  const documentId = strings[reader.index(strings.length, "its document identity")]!;
  const committedRevision = reader.varint("its document identity");
  const count = reader.varint("its operation count");
  if (count > maximumOperations) throw new RuntimeBinaryError("PXSDKIR1009", "Runtime IR operation count exceeds the limit");
  if (count > reader.remaining() / 6) fail("its operation count");
  const operations = new Array<RuntimeIrOperation>(count);
  for (let index = 0; index < count; index += 1) {
    const where = `operation ${index}`;
    const kind = strings[reader.index(strings.length, where)]!;
    const operationId = reader.identity(strings, where);
    const sourceId = reader.identity(strings, where);
    const sourceLine = reader.varint(where);
    const text = strings[reader.index(strings.length, where)]!;
    const argumentCount = reader.count(maximumArguments, where);
    const args: Record<string, string> = {};
    for (let argument = 0; argument < argumentCount; argument += 1) {
      const key = strings[reader.index(strings.length, where)]!;
      const value = strings[reader.index(strings.length, where)]!;
      if (Object.hasOwn(args, key))
        throw new RuntimeBinaryError("PXSDKIR1025", `Runtime operation repeats an argument: ${key}`);
      // Assignment would change the prototype instead of adding this key.
      if (key === "__proto__") Object.defineProperty(args, key,
        {value, enumerable: true, writable: true, configurable: true});
      else args[key] = value;
    }
    operations[index] = {operationId, sourceId, sourceLine, kind, text, arguments: args};
  }
  if (reader.remaining() !== 0) fail("its end (bytes after the last operation)");
  return {format: "PrismatiXRuntimeIR", schemaRevision: 1, documentId, committedRevision, operations};
}

/** As decodeRuntimeIr, for a source map (PXSDKMAP11xx). */
export function decodeSourceMap(input: Uint8Array | string): RuntimeSourceMap {
  if (typeof input === "string" || !isBinaryRuntimeDocument(input))
    return parseJson(input, "source map", "PXSDKMAP11") as RuntimeSourceMap;
  const bytes = bytesOf(input);
  const fail = (where: string): never => {
    throw new RuntimeBinaryError("PXSDKMAP1130", `Binary source map is truncated or corrupt in ${where}`);
  };
  const reader = header(bytes, sourceMapMagic, runtimeIrMagic, "source map", "PXSDKMAP11", fail,
    sourceMapMacroFramesFlag);
  const withFrames = (reader.flags & sourceMapMacroFramesFlag) !== 0;
  const strings = reader.strings(maximumMapString);
  const documentId = strings[reader.index(strings.length, "its document identity")]!;
  const count = reader.varint("its mapping count");
  if (count > maximumOperations) throw new RuntimeBinaryError("PXSDKMAP1106", "Source map mapping count exceeds the limit");
  if (count > reader.remaining() / 7) fail("its mapping count");
  const mappings = new Array<SourceMapEntry>(count);
  for (let index = 0; index < count; index += 1) {
    const where = `mapping ${index}`;
    const operationId = reader.identity(strings, where);
    const sourceId = reader.identity(strings, where);
    const sourceUri = strings[reader.index(strings.length, where)]!;
    const startLine = reader.varint(where);
    const startColumn = reader.varint(where);
    const endLine = startLine + reader.varint(where);
    const endColumn = reader.varint(where);
    const frameCount = withFrames ? reader.count(maximumMacroFrames, where) : 0;
    const macroFrames: SourceMapMacroFrame[] = [];
    for (let frame = 0; frame < frameCount; frame += 1)
      macroFrames.push({name: strings[reader.index(strings.length, where)]!,
        sourceUri: strings[reader.index(strings.length, where)]!, line: reader.varint(where)});
    mappings[index] = {operationId, sourceId, sourceUri, startLine, startColumn, endLine, endColumn,
      ...(macroFrames.length === 0 ? {} : {macroFrames})};
  }
  if (reader.remaining() !== 0) fail("its end (bytes after the last mapping)");
  return {format: "PrismatiXSourceMap", schemaRevision: 1, documentId, mappings};
}
