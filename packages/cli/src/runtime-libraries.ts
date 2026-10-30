// Which shared libraries a game ships with its Player: the libraries beside
// the Player that it imports, directly or through each other. Its folder in a
// build tree or an installed runtime also holds the Packager's shader
// compilers and test libraries, which no game ships. Mirrors
// PlayerRuntimeLibraries in the native Packager
// (PrismatiXEngine/Engine/Package/RuntimeLibraries.h).

import {readdir, readFile} from "node:fs/promises";
import {basename, dirname, join} from "node:path";
import {machOSlices} from "./distribution-layout.js";

export interface ImportedLibraries {
  /** Names as the image records them; Mach-O install names reduced to file names. */
  readonly names: readonly string[];
  /** Windows (PE) resolves names case-insensitively. */
  readonly caseInsensitive: boolean;
}

const maxLibraries = 4096;

function cString(bytes: Buffer, offset: number): string | undefined {
  if (offset < 0 || offset >= bytes.length) return undefined;
  const end = bytes.indexOf(0, offset);
  if (end <= offset || end - offset > 1024) return undefined;
  return bytes.toString("latin1", offset, end);
}

function peImports(bytes: Buffer): ImportedLibraries | undefined {
  if (bytes.length < 64) return undefined;
  const pe = bytes.readUInt32LE(0x3c);
  if (pe + 24 > bytes.length || bytes.readUInt32LE(pe) !== 0x4550) return undefined;
  const sectionCount = bytes.readUInt16LE(pe + 6);
  const optionalSize = bytes.readUInt16LE(pe + 20);
  const optional = pe + 24;
  if (optionalSize < 96 || optional + optionalSize > bytes.length || sectionCount > 96) return undefined;
  const magic = bytes.readUInt16LE(optional);
  if (magic !== 0x10b && magic !== 0x20b) return undefined;
  const directories = optional + (magic === 0x10b ? 96 : 112);
  const imageBase = magic === 0x10b ? BigInt(bytes.readUInt32LE(optional + 28)) : bytes.readBigUInt64LE(optional + 24);
  const directoryCount = bytes.readUInt32LE(directories - 4);
  const directory = (index: number): [number, number] => {
    const at = directories + index * 8;
    if (index >= directoryCount || at + 8 > optional + optionalSize) return [0, 0];
    return [bytes.readUInt32LE(at), bytes.readUInt32LE(at + 4)];
  };
  const sections = optional + optionalSize;
  if (sections + sectionCount * 40 > bytes.length) return undefined;
  const offsetOf = (rva: number): number | undefined => {
    for (let index = 0; index < sectionCount; index++) {
      const at = sections + index * 40;
      const address = bytes.readUInt32LE(at + 12);
      const size = bytes.readUInt32LE(at + 16);
      if (rva >= address && rva < address + size) return bytes.readUInt32LE(at + 20) + (rva - address);
    }
    return undefined;
  };
  const names: string[] = [];
  const add = (rva: number) => {
    const offset = offsetOf(rva);
    const name = offset === undefined ? undefined : cString(bytes, offset);
    if (name === undefined) return false;
    names.push(name);
    return true;
  };
  const [imports, importSize] = directory(1);
  if (imports !== 0 && importSize !== 0) {
    const offset = offsetOf(imports);
    if (offset === undefined) return undefined;
    for (let index = 0; ; index++) {
      const at = offset + index * 20;
      if (index >= maxLibraries || at + 20 > bytes.length) return undefined;
      if (bytes.subarray(at, at + 20).every(byte => byte === 0)) break;
      if (!add(bytes.readUInt32LE(at + 12))) return undefined;
    }
  }
  const [delayed, delaySize] = directory(13);
  if (delayed !== 0 && delaySize !== 0) {
    const offset = offsetOf(delayed);
    if (offset === undefined) return undefined;
    for (let index = 0; ; index++) {
      const at = offset + index * 32;
      if (index >= maxLibraries || at + 32 > bytes.length) return undefined;
      const name = bytes.readUInt32LE(at + 4);
      if (name === 0) break;
      // Attribute bit 0 clear: the old format, with addresses instead of RVAs.
      const relative = (bytes.readUInt32LE(at) & 1) !== 0;
      if (!relative && BigInt(name) < imageBase) return undefined;
      if (!add(relative ? name : Number(BigInt(name) - imageBase))) return undefined;
    }
  }
  return {names, caseInsensitive: true};
}

function elfImports(bytes: Buffer): ImportedLibraries | undefined {
  const wide = bytes[4] === 2;
  if ((bytes[4] !== 1 && bytes[4] !== 2) || (bytes[5] !== 1 && bytes[5] !== 2) || bytes.length < (wide ? 64 : 52))
    return undefined;
  const big = bytes[5] === 2;
  const u16 = (at: number) => big ? bytes.readUInt16BE(at) : bytes.readUInt16LE(at);
  const u32 = (at: number) => big ? bytes.readUInt32BE(at) : bytes.readUInt32LE(at);
  const u64 = (at: number) => Number(big ? bytes.readBigUInt64BE(at) : bytes.readBigUInt64LE(at));
  const programs = wide ? u64(32) : u32(28);
  const entrySize = u16(wide ? 54 : 42);
  const entryCount = u16(wide ? 56 : 44);
  if (entrySize < (wide ? 56 : 32) || entryCount > 4096 || programs + entrySize * entryCount > bytes.length) return undefined;
  const loads: Array<{offset: number; address: number; size: number}> = [];
  let dynamic: {offset: number; size: number} | undefined;
  for (let index = 0; index < entryCount; index++) {
    const at = programs + index * entrySize;
    const type = u32(at);
    const segment = wide ? {offset: u64(at + 8), address: u64(at + 16), size: u64(at + 32)}
      : {offset: u32(at + 4), address: u32(at + 8), size: u32(at + 16)};
    if (type === 1) loads.push(segment);
    else if (type === 2) dynamic = segment;
  }
  if (dynamic === undefined) return {names: [], caseInsensitive: false};
  if (dynamic.offset + dynamic.size > bytes.length) return undefined;
  const step = wide ? 16 : 8;
  const needed: number[] = [];
  let strings: number | undefined;
  for (let at = dynamic.offset; at + step <= dynamic.offset + dynamic.size; at += step) {
    const tag = wide ? u64(at) : u32(at);
    const value = wide ? u64(at + 8) : u32(at + 4);
    if (tag === 0) break;
    if (tag === 1) needed.push(value);
    else if (tag === 5) strings = value;
  }
  if (needed.length > maxLibraries) return undefined;
  if (needed.length === 0) return {names: [], caseInsensitive: false};
  const load = strings === undefined ? undefined :
    loads.find(segment => strings! >= segment.address && strings! < segment.address + segment.size);
  if (load === undefined) return undefined;
  const names: string[] = [];
  for (const offset of needed) {
    const name = cString(bytes, load.offset + (strings! - load.address) + offset);
    if (name === undefined) return undefined;
    names.push(name);
  }
  return {names, caseInsensitive: false};
}

/** The libraries a PE, ELF or Mach-O image loads by name; undefined for anything else. */
export function importedLibraries(bytes: Buffer): ImportedLibraries | undefined {
  try {
    if (bytes.length < 8) return undefined;
    if (bytes[0] === 0x4d && bytes[1] === 0x5a) return peImports(bytes);
    if (bytes.readUInt32BE(0) === 0x7f454c46) return elfImports(bytes);
    const slices = machOSlices(bytes);
    if (slices === undefined) return undefined;
    const names = new Set<string>();
    for (const slice of slices)
      for (const dependency of slice.dependencies) {
        const name = dependency.slice(dependency.lastIndexOf("/") + 1);
        if (name.length === 0) return undefined;
        names.add(name);
      }
    return {names: [...names], caseInsensitive: false};
  } catch (error) {
    if (error instanceof RangeError) return undefined;
    throw error;
  }
}

/**
 * File names of the libraries beside `player` that it loads, sorted like the
 * native Packager's record. Names its folder does not hold are the
 * operating system's. Undefined when the Player or one of those libraries is
 * not an image whose imports can be read.
 */
export async function playerRuntimeLibraries(player: string): Promise<string[] | undefined> {
  const playerFolder = dirname(player);
  const root = importedLibraries(await readFile(player));
  if (root === undefined) return undefined;
  const exact = new Set<string>();
  const folded = new Map<string, string>();
  for (const entry of await readdir(playerFolder, {withFileTypes: true})) {
    if (!entry.isFile() && !entry.isSymbolicLink()) continue;
    exact.add(entry.name);
    if (!folded.has(entry.name.toLowerCase())) folded.set(entry.name.toLowerCase(), entry.name);
  }
  const playerName = basename(player);
  const found = new Set<string>();
  const pending: Array<[string, boolean]> = root.names.map(name => [name, root.caseInsensitive]);
  while (pending.length > 0) {
    const [name, caseInsensitive] = pending.shift()!;
    if (/[/\\]/u.test(name)) continue;
    const file = exact.has(name) ? name : caseInsensitive ? folded.get(name.toLowerCase()) : undefined;
    if (file === undefined || file === playerName || found.has(file)) continue;
    found.add(file);
    if (found.size > maxLibraries) return undefined;
    const imports = importedLibraries(await readFile(join(playerFolder, file)).catch(() => Buffer.alloc(0)));
    if (imports === undefined) return undefined;
    for (const next of imports.names) pending.push([next, imports.caseInsensitive]);
  }
  // Byte order, as std::set<std::string> sorts the native record.
  return [...found].sort((left, right) => Buffer.compare(Buffer.from(left), Buffer.from(right)));
}
