// A minimal Photoshop document reader: enough of the PSD format (version
// 1) to take apart a layered character sprite. It reads the canvas size,
// every layer's name (the Unicode one when present), bounds, opacity,
// visibility and pixels, and rebuilds the folder tree (group markers in the
// additional layer information). Pixels are 8-bit RGB with transparency
// (16-bit channels are reduced to 8 bits); raw, RLE (PackBits) and ZIP
// channel data are read. PSB, CMYK, Lab, indexed, bitmap and 32-bit
// documents are refused with a message saying so.
import {inflateSync} from "node:zlib";

export interface PsdLayer {
  readonly kind: "layer";
  readonly name: string;
  /** Hidden in the document (the eye is off). */
  readonly hidden: boolean;
  /** 0-255. */
  readonly opacity: number;
  readonly left: number;
  readonly top: number;
  readonly width: number;
  readonly height: number;
  /** width * height * 4 bytes, RGBA, not premultiplied. Empty for an empty layer. */
  readonly rgba: Uint8Array;
  /** The layer is clipped to the one below it (a clipping mask). */
  readonly clipped: boolean;
  /** The blend mode key (`norm`, `mul `, ...). */
  readonly blendMode: string;
}

export interface PsdGroup {
  readonly kind: "group";
  readonly name: string;
  readonly hidden: boolean;
  readonly opacity: number;
  /** Bottom to top, as Photoshop draws them. */
  readonly children: readonly PsdNode[];
}

export type PsdNode = PsdLayer | PsdGroup;

export interface PsdDocument {
  readonly width: number;
  readonly height: number;
  /** Bottom to top. */
  readonly children: readonly PsdNode[];
}

export class PsdError extends Error {
  override readonly name = "PsdError";
}

class Reader {
  offset = 0;
  readonly bytes: Uint8Array;
  readonly view: DataView;
  constructor(bytes: Uint8Array) {
    this.bytes = bytes;
    this.view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  }
  need(count: number, what: string): void {
    if (count < 0 || this.offset + count > this.bytes.length)
      throw new PsdError(`the file ends inside ${what} (byte ${this.offset}); it is cut short or not a PSD`);
  }
  u8(): number { this.need(1, "a field"); return this.bytes[this.offset++]!; }
  u16(): number { this.need(2, "a field"); const value = this.view.getUint16(this.offset); this.offset += 2; return value; }
  i16(): number { this.need(2, "a field"); const value = this.view.getInt16(this.offset); this.offset += 2; return value; }
  u32(): number { this.need(4, "a field"); const value = this.view.getUint32(this.offset); this.offset += 4; return value; }
  i32(): number { this.need(4, "a field"); const value = this.view.getInt32(this.offset); this.offset += 4; return value; }
  ascii(length: number): string {
    this.need(length, "a signature");
    let text = "";
    for (let index = 0; index < length; index += 1) text += String.fromCharCode(this.bytes[this.offset + index]!);
    this.offset += length;
    return text;
  }
  slice(length: number, what: string): Uint8Array {
    this.need(length, what);
    const part = this.bytes.subarray(this.offset, this.offset + length);
    this.offset += length;
    return part;
  }
  skip(length: number, what: string): void { this.need(length, what); this.offset += length; }
}

interface ChannelInfo { readonly id: number; readonly length: number }
interface LayerRecord {
  readonly top: number; readonly left: number; readonly bottom: number; readonly right: number;
  readonly channels: readonly ChannelInfo[];
  readonly blendMode: string; readonly opacity: number; readonly clipping: number; readonly flags: number;
  readonly name: string;
  /** 0 a layer, 1 an open folder, 2 a closed folder, 3 the end of a folder. */
  readonly section: number;
}

function decodeName(bytes: Uint8Array): string {
  // Pascal names are in the system's legacy code page: keep ASCII, which is
  // what a Unicode name is there for otherwise.
  let text = "";
  for (const byte of bytes) text += byte < 0x80 ? String.fromCharCode(byte) : "?";
  return text;
}

function readRecord(reader: Reader): LayerRecord {
  const top = reader.i32(), left = reader.i32(), bottom = reader.i32(), right = reader.i32();
  const channelCount = reader.u16();
  if (channelCount > 56) throw new PsdError(`a layer has ${channelCount} channels; this is not a PSD layer record`);
  const channels: ChannelInfo[] = [];
  for (let index = 0; index < channelCount; index += 1) channels.push({id: reader.i16(), length: reader.u32()});
  const signature = reader.ascii(4);
  if (signature !== "8BIM") throw new PsdError(`a layer's blend signature is "${signature}", not 8BIM`);
  const blendMode = reader.ascii(4);
  const opacity = reader.u8();
  const clipping = reader.u8();
  const flags = reader.u8();
  reader.u8();  // filler
  const extraLength = reader.u32();
  const extraEnd = reader.offset + extraLength;
  reader.need(extraLength, "a layer's extra data");
  reader.skip(reader.u32(), "a layer mask");
  reader.skip(reader.u32(), "blending ranges");
  const nameLength = reader.u8();
  let name = decodeName(reader.slice(nameLength, "a layer name"));
  // The Pascal name is padded so that it fills a multiple of 4 bytes.
  const padded = (nameLength + 1 + 3) & ~3;
  reader.skip(padded - nameLength - 1, "a layer name's padding");
  let section = 0;
  while (reader.offset + 12 <= extraEnd) {
    const sig = reader.ascii(4);
    if (sig !== "8BIM" && sig !== "8B64") break;
    const key = reader.ascii(4);
    const length = reader.u32();
    const start = reader.offset;
    reader.need(length, `the layer information ${key}`);
    if (key === "luni" && length >= 4) {
      const count = reader.u32();
      let unicode = "";
      for (let index = 0; index < count && reader.offset + 2 <= start + length; index += 1)
        unicode += String.fromCharCode(reader.u16());
      name = unicode.replace(/\u0000+$/u, "");
    } else if ((key === "lsct" || key === "lsdk") && length >= 4) {
      section = reader.u32();
    }
    // Blocks are padded to an even length.
    reader.offset = start + length + (length % 2);
  }
  reader.offset = extraEnd;
  return {top, left, bottom, right, channels, blendMode, opacity, clipping, flags, name, section};
}

function unpackBits(source: Uint8Array, target: Uint8Array, targetOffset: number, length: number): void {
  let read = 0;
  let written = 0;
  while (written < length && read < source.length) {
    const header = source[read++]!;
    if (header < 128) {
      const count = header + 1;
      for (let index = 0; index < count && written < length; index += 1)
        target[targetOffset + written++] = source[read++] ?? 0;
    } else if (header > 128) {
      const count = 257 - header;
      const value = source[read++] ?? 0;
      for (let index = 0; index < count && written < length; index += 1) target[targetOffset + written++] = value;
    }
  }
}

/** One channel's pixels as one byte each (16-bit reduced to the high byte). */
function readChannel(reader: Reader, info: ChannelInfo, width: number, height: number, depth: number): Uint8Array {
  const end = reader.offset + info.length;
  reader.need(info.length, "a layer channel");
  const pixels = width * height;
  const result = new Uint8Array(pixels);
  if (info.length < 2 || pixels === 0) {
    reader.offset = end;
    return result;
  }
  const compression = reader.u16();
  const bytesPerSample = depth / 8;
  const rowBytes = width * bytesPerSample;
  let raw: Uint8Array;
  if (compression === 0) {
    raw = reader.slice(rowBytes * height, "raw channel data");
  } else if (compression === 1) {
    const counts: number[] = [];
    for (let row = 0; row < height; row += 1) counts.push(reader.u16());
    raw = new Uint8Array(rowBytes * height);
    for (let row = 0; row < height; row += 1) {
      const packed = reader.slice(counts[row]!, "RLE channel data");
      unpackBits(packed, raw, row * rowBytes, rowBytes);
    }
  } else if (compression === 2 || compression === 3) {
    raw = new Uint8Array(inflateSync(reader.slice(end - reader.offset, "ZIP channel data")));
    if (raw.length < rowBytes * height) throw new PsdError("a ZIP channel holds fewer pixels than its layer");
    if (compression === 3) {
      // Each row is stored as differences from the sample before it.
      if (depth === 8) {
        for (let row = 0; row < height; row += 1)
          for (let x = 1; x < width; x += 1) raw[row * rowBytes + x] = (raw[row * rowBytes + x]! + raw[row * rowBytes + x - 1]!) & 0xff;
      } else {
        const samples = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
        for (let row = 0; row < height; row += 1)
          for (let x = 1; x < width; x += 1) {
            const at = row * rowBytes + x * 2;
            samples.setUint16(at, (samples.getUint16(at) + samples.getUint16(at - 2)) & 0xffff);
          }
      }
    }
  } else {
    throw new PsdError(`a channel uses compression ${compression}, which PSD does not define`);
  }
  for (let index = 0; index < pixels; index += 1) result[index] = raw[index * bytesPerSample]!;
  reader.offset = end;
  return result;
}

/** Reads a layered PSD. Throws PsdError with a sentence for a file it cannot read. */
export function readPsd(bytes: Uint8Array): PsdDocument {
  const reader = new Reader(bytes);
  if (reader.bytes.length < 26 || reader.ascii(4) !== "8BPS") throw new PsdError("not a Photoshop document (no 8BPS signature)");
  const version = reader.u16();
  if (version === 2) throw new PsdError("a large document (PSB) is not supported; save it as PSD (at most 30000 × 30000)");
  if (version !== 1) throw new PsdError(`PSD version ${version} is not supported`);
  reader.skip(6, "the header");
  const channelCount = reader.u16();
  const height = reader.u32();
  const width = reader.u32();
  const depth = reader.u16();
  const mode = reader.u16();
  if (mode !== 3) throw new PsdError(`the document is in ${({0: "bitmap", 1: "grayscale", 2: "indexed", 4: "CMYK", 7: "multichannel", 8: "duotone", 9: "Lab"} as Record<number, string>)[mode] ?? `mode ${mode}`} colour; convert it to RGB`);
  if (depth !== 8 && depth !== 16) throw new PsdError(`${depth}-bit channels are not supported; use 8 or 16 bits per channel`);
  if (channelCount < 3 || width === 0 || height === 0) throw new PsdError("the document has no RGB image");
  reader.skip(reader.u32(), "the colour mode data");
  reader.skip(reader.u32(), "the image resources");
  const layerAndMaskLength = reader.u32();
  const layerAndMaskEnd = reader.offset + layerAndMaskLength;
  reader.need(layerAndMaskLength, "the layer and mask information");
  if (layerAndMaskLength === 0) throw new PsdError("the document has no layers (flattened); keep the layers when saving");
  const layerInfoLength = reader.u32();
  const layerInfoEnd = reader.offset + layerInfoLength;
  if (layerInfoLength === 0) throw new PsdError("the document has no layers (flattened); keep the layers when saving");
  const count = Math.abs(reader.i16());
  const records: LayerRecord[] = [];
  for (let index = 0; index < count; index += 1) records.push(readRecord(reader));
  const pixels: Uint8Array[] = [];
  for (const record of records) {
    const layerWidth = Math.max(0, record.right - record.left);
    const layerHeight = Math.max(0, record.bottom - record.top);
    const channels = new Map<number, Uint8Array>();
    for (const channel of record.channels) {
      // -2 is the user mask, -3 the real user mask: masks are not applied.
      const data = readChannel(reader, channel, channel.id < -1 ? 0 : layerWidth, channel.id < -1 ? 0 : layerHeight, depth);
      channels.set(channel.id, data);
    }
    const size = layerWidth * layerHeight;
    const rgba = new Uint8Array(size * 4);
    const red = channels.get(0), green = channels.get(1), blue = channels.get(2), alpha = channels.get(-1);
    for (let index = 0; index < size; index += 1) {
      rgba[index * 4] = red?.[index] ?? 0;
      rgba[index * 4 + 1] = green?.[index] ?? 0;
      rgba[index * 4 + 2] = blue?.[index] ?? 0;
      rgba[index * 4 + 3] = alpha ? alpha[index]! : 255;
    }
    pixels.push(rgba);
  }
  if (reader.offset > layerInfoEnd) throw new PsdError("the layer information is longer than its section says");
  reader.offset = Math.min(layerAndMaskEnd, bytes.length);

  // Records go from the bottom up: an end-of-folder marker opens a folder,
  // whose header (named, with its visibility) closes it further up.
  const stack: {children: PsdNode[]}[] = [{children: []}];
  records.forEach((record, index) => {
    const hidden = (record.flags & 0x02) !== 0;
    if (record.section === 3) {
      stack.push({children: []});
      return;
    }
    if (record.section === 1 || record.section === 2) {
      const folder = stack.length > 1 ? stack.pop()! : {children: []};
      stack.at(-1)!.children.push({kind: "group", name: record.name, hidden, opacity: record.opacity,
        children: folder.children});
      return;
    }
    stack.at(-1)!.children.push({kind: "layer", name: record.name, hidden, opacity: record.opacity,
      left: record.left, top: record.top, width: Math.max(0, record.right - record.left),
      height: Math.max(0, record.bottom - record.top), rgba: pixels[index]!, clipped: record.clipping !== 0,
      blendMode: record.blendMode});
  });
  // A folder left open (a marker without its header) keeps its layers.
  while (stack.length > 1) {
    const folder = stack.pop()!;
    stack.at(-1)!.children.push(...folder.children);
  }
  return {width, height, children: stack[0]!.children};
}
