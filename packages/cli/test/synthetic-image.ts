// Minimal executable images that import named libraries (mirrors
// PrismatiXEngine/Tests/TestSupport/SyntheticImage.h). No host runs them.

function put(bytes: Buffer, at: number, value: number | bigint, width: number): void {
  let rest = BigInt(value);
  for (let index = 0; index < width; index++) {
    bytes[at + index] = Number(rest & 0xffn);
    rest >>= 8n;
  }
}

/** PE32+ with an import table and an optional delay-import table. */
export function syntheticPe(imports: readonly string[], delayed: readonly string[] = [], tail = ""): Buffer {
  const section = 0x1000;
  const raw = 0x400;
  const importSize = 20 * (imports.length + 1);
  const delaySize = delayed.length === 0 ? 0 : 32 * (delayed.length + 1);
  const names = Buffer.from([...imports, ...delayed].map(name => `${name}\0`).join(""), "latin1");
  const dataSize = Math.ceil((importSize + delaySize + names.length) / 0x200) * 0x200;
  const data = Buffer.alloc(dataSize);
  names.copy(data, importSize + delaySize);
  let name = section + importSize + delaySize;
  imports.forEach((value, index) => { put(data, 20 * index + 12, name, 4); name += value.length + 1; });
  delayed.forEach((value, index) => {
    put(data, importSize + 32 * index, 1, 4);
    put(data, importSize + 32 * index + 4, name, 4);
    name += value.length + 1;
  });
  const image = Buffer.alloc(raw);
  image.write("MZ", 0, "latin1");
  put(image, 0x3c, 0x80, 4);
  image.write("PE\0\0", 0x80, "latin1");
  put(image, 0x84, 0x8664, 2);
  put(image, 0x86, 1, 2);
  put(image, 0x94, 240, 2);
  put(image, 0x96, 0x22, 2);
  const optional = 0x98;
  put(image, optional, 0x20b, 2);
  put(image, optional + 24, 0x140000000n, 8);
  put(image, optional + 108, 16, 4);
  put(image, optional + 112 + 8, section, 4);
  put(image, optional + 112 + 12, importSize, 4);
  if (delaySize !== 0) {
    put(image, optional + 112 + 8 * 13, section + importSize, 4);
    put(image, optional + 112 + 8 * 13 + 4, delaySize, 4);
  }
  const header = optional + 240;
  image.write(".idata", header, "latin1");
  put(image, header + 8, dataSize, 4);
  put(image, header + 12, section, 4);
  put(image, header + 16, dataSize, 4);
  put(image, header + 20, raw, 4);
  return Buffer.concat([image, data, Buffer.from(tail)]);
}

/** ELF64 little-endian whose PT_DYNAMIC names `needed`. */
export function syntheticElf(needed: readonly string[], tail = ""): Buffer {
  const headers = 64 + 2 * 56;
  const strings = Buffer.from(`\0${needed.map(name => `${name}\0`).join("")}`, "latin1");
  const dynamic = Math.ceil((headers + strings.length) / 8) * 8;
  const total = dynamic + 16 * (needed.length + 2);
  const image = Buffer.alloc(total);
  image.write("\x7fELF", 0, "latin1");
  image[4] = 2; image[5] = 1; image[6] = 1;
  put(image, 16, 3, 2);
  put(image, 18, 62, 2);
  put(image, 20, 1, 4);
  put(image, 32, 64, 8);
  put(image, 52, 64, 2);
  put(image, 54, 56, 2);
  put(image, 56, 2, 2);
  put(image, 64, 1, 4);
  put(image, 64 + 32, total, 8);
  put(image, 64 + 40, total, 8);
  put(image, 120, 2, 4);
  put(image, 120 + 8, dynamic, 8);
  put(image, 120 + 16, dynamic, 8);
  put(image, 120 + 32, total - dynamic, 8);
  put(image, 120 + 40, total - dynamic, 8);
  strings.copy(image, headers);
  let offset = 1;
  needed.forEach((name, index) => {
    put(image, dynamic + 16 * index, 1, 8);
    put(image, dynamic + 16 * index + 8, offset, 8);
    offset += name.length + 1;
  });
  put(image, dynamic + 16 * needed.length, 5, 8);
  put(image, dynamic + 16 * needed.length + 8, headers, 8);
  return Buffer.concat([image, Buffer.from(tail)]);
}

/** A thin 64-bit Mach-O that loads each library as @rpath/<name>. */
export function syntheticMachO(libraries: readonly string[], tail = ""): Buffer {
  const commands = libraries.map(library => {
    const name = `@rpath/${library}`;
    const command = Buffer.alloc(Math.ceil((24 + name.length + 1) / 8) * 8);
    put(command, 0, 0xc, 4);
    put(command, 4, command.length, 4);
    put(command, 8, 24, 4);
    command.write(name, 24, "latin1");
    return command;
  });
  const body = Buffer.concat(commands);
  const header = Buffer.alloc(32);
  put(header, 0, 0xfeedfacf, 4);
  put(header, 4, 0x0100000c, 4);
  put(header, 12, 2, 4);
  put(header, 16, libraries.length, 4);
  put(header, 20, body.length, 4);
  return Buffer.concat([header, body, Buffer.from(tail)]);
}
