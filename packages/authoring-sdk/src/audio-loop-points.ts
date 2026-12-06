// The loop points the Player uses for a music or ambience file, read the way
// Engine/Audio reads them (AudioEngineMusic.cpp ResolveLoop, AudioLoopTags):
// LOOPSTART with LOOPEND or LOOPLENGTH comments in Ogg Vorbis, Opus and FLAC,
// else the first forward loop of a WAV smpl chunk, else the whole file.
// Editors show them; the CLI's transcoder keeps files that carry them.
//
// Browser-safe: no Node.js imports. Reads only the parts of the file it needs.

/** Random access to a file's bytes. */
export interface AudioByteSource {
  readonly size: number;
  /** Up to `length` bytes at `offset` (fewer at the end of the file). */
  read(offset: number, length: number): Promise<Uint8Array>;
}

export function audioBytes(bytes: Uint8Array): AudioByteSource {
  return {size: bytes.length, read: async (offset, length) =>
    bytes.subarray(Math.max(0, offset), Math.min(bytes.length, offset + length))};
}

export type AudioLoopFormat = "wav" | "ogg-vorbis" | "ogg-opus" | "flac" | "mp3" | "other";

export interface AudioLoopPoints {
  readonly format: AudioLoopFormat;
  /** The rate sample numbers count at: the file's, 48000 for Opus. */
  readonly sampleRate?: number;
  /** Sample frames in the file, when its headers say. */
  readonly frames?: number;
  /** The loop comments as written (the last of each name), for display. */
  readonly tags: {readonly loopStart?: string; readonly loopEnd?: string; readonly loopLength?: string};
  /** The WAV smpl loop the Player would use, [start, end). */
  readonly smpl?: {readonly start: number; readonly end: number};
  /** Where each repeat begins, in sample frames. */
  readonly start: number;
  /** Where each repeat ends (exclusive), or null for the end of the file. */
  readonly end: number | null;
  /** Where `start` and `end` came from. */
  readonly from: {readonly start: AudioLoopSource; readonly end: AudioLoopSource};
  /** The file carries loop points (comments or a smpl loop) that transcoding would lose. */
  readonly carriesLoopPoints: boolean;
}

export type AudioLoopSource = "story" | "comment" | "smpl" | "file";

/** `loopStart`/`loopEnd` as a Story line writes them: `12.5s`, `800ms` or a whole number of samples. */
export interface AuthoredAudioLoop {
  readonly loopStart?: string;
  readonly loopEnd?: string;
}

const latin1 = (bytes: Uint8Array, at: number, length: number): string =>
  String.fromCharCode(...bytes.subarray(at, at + length));
const u16 = (bytes: Uint8Array, at: number): number => bytes[at]! | (bytes[at + 1]! << 8);
const u32 = (bytes: Uint8Array, at: number): number =>
  (bytes[at]! | (bytes[at + 1]! << 8) | (bytes[at + 2]! << 16)) + bytes[at + 3]! * 0x1000000;
const u32be = (bytes: Uint8Array, at: number): number =>
  bytes[at]! * 0x1000000 + ((bytes[at + 1]! << 16) | (bytes[at + 2]! << 8) | bytes[at + 3]!);

/** A comment value as Engine/Audio ParseLoopTag reads it, in samples at `rate`. */
export function parseAudioLoopTag(value: string, rate: number): number | undefined {
  if (value === "") return undefined;
  if (!value.includes(":") && !value.includes(".")) return /^\d+$/u.test(value) ? Number(value) : undefined;
  // HH:MM:SS.sss, any leading part left out.
  let seconds = 0;
  for (const part of value.split(":")) {
    if (!/^\s*\+?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/u.test(part)) return undefined;
    seconds = seconds * 60 + Number(part);
  }
  return rate > 0 && Number.isFinite(seconds) ? Math.round(seconds * rate) : undefined;
}

/** A Story `loopStart`/`loopEnd`, in samples at `rate` (Engine/Audio ParseAuthoredLoopPoint). */
export function parseAuthoredAudioLoop(text: string, rate: number): number | undefined {
  if (text === "") return undefined;
  const ms = text.endsWith("ms");
  const s = !ms && text.endsWith("s");
  const number = text.slice(0, text.length - (ms ? 2 : s ? 1 : 0));
  if (!ms && !s) return /^\d+$/u.test(number) ? Number(number) : undefined;
  if (!/^\s*\+?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/u.test(number)) return undefined;
  const milliseconds = Math.round(Number(number) * (ms ? 1 : 1000));
  return rate > 0 ? Math.floor(milliseconds * rate / 1000) : undefined;
}

// LOOPSTART, LOOP_START, loop-start...: SDL_mixer's names for the comments.
function loopTagName(key: string): "loopStart" | "loopEnd" | "loopLength" | undefined {
  const match = /^LOOP[-_]?(START|END|LENGTH)$/iu.exec(key);
  if (match === null) return undefined;
  const word = match[1]!.toUpperCase();
  return word === "START" ? "loopStart" : word === "END" ? "loopEnd" : "loopLength";
}

type Tags = {loopStart?: string; loopEnd?: string; loopLength?: string};

/** Vorbis comments (vendor, then KEY=value entries), as Ogg and FLAC carry them. */
function readComments(bytes: Uint8Array, at: number, tags: Tags): void {
  const decoder = new TextDecoder();
  if (at + 4 > bytes.length) return;
  let cursor = at + 4 + u32(bytes, at);
  if (cursor + 4 > bytes.length) return;
  const count = u32(bytes, cursor);
  cursor += 4;
  for (let index = 0; index < count && cursor + 4 <= bytes.length; index += 1) {
    const length = u32(bytes, cursor);
    cursor += 4;
    if (cursor + length > bytes.length) return;
    const text = decoder.decode(bytes.subarray(cursor, cursor + length));
    cursor += length;
    const equals = text.indexOf("=");
    const name = equals < 0 ? undefined : loopTagName(text.slice(0, equals));
    if (name !== undefined) tags[name] = text.slice(equals + 1);
  }
}

interface Container {
  format: AudioLoopFormat;
  sampleRate?: number;
  frames?: number;
  tags: Tags;
  smpl?: {start: number; end: number};
  smplLoops?: number;
}

async function readWav(source: AudioByteSource): Promise<Container> {
  const result: Container = {format: "wav", tags: {}};
  let blockAlign = 0;
  let dataBytes: number | undefined;
  for (let at = 12; at + 8 <= source.size;) {
    const header = await source.read(at, 8);
    const id = latin1(header, 0, 4);
    const length = u32(header, 4);
    const body = at + 8;
    // A chunk longer than the file ends the walk, as in the Player.
    if (length > source.size - body) break;
    if (id === "fmt " && length >= 16) {
      const fmt = await source.read(body, 16);
      result.sampleRate = u32(fmt, 4);
      blockAlign = u16(fmt, 12);
    } else if (id === "data") dataBytes = length;
    else if (id === "smpl" && length >= 36 && result.smplLoops === undefined) {
      const smpl = await source.read(body, length);
      const loops = u32(smpl, 28);
      result.smplLoops = loops;
      for (let index = 0; index < loops; index += 1) {
        const loop = 36 + index * 24;
        if (loop + 24 > length) break;
        if (u32(smpl, loop + 4) !== 0) continue;
        const start = u32(smpl, loop + 8);
        const end = u32(smpl, loop + 12) + 1;
        if (end > start) {
          result.smpl = {start, end};
          break;
        }
      }
    }
    at = body + length + (length & 1);
  }
  if (dataBytes !== undefined && blockAlign > 0) result.frames = Math.floor(dataBytes / blockAlign);
  return result;
}

async function readFlac(source: AudioByteSource, start: number): Promise<Container> {
  const result: Container = {format: "flac", tags: {}};
  for (let at = start + 4; at + 4 <= source.size;) {
    const header = await source.read(at, 4);
    const type = header[0]! & 0x7f;
    const length = (header[1]! << 16) | (header[2]! << 8) | header[3]!;
    if (type === 0 && length >= 18) {
      const info = await source.read(at + 4, 18);
      result.sampleRate = (info[10]! << 12) | (info[11]! << 4) | (info[12]! >> 4);
      const frames = (info[13]! & 0x0f) * 0x100000000 + u32be(info, 14);
      if (frames > 0) result.frames = frames;
    } else if (type === 4) readComments(await source.read(at + 4, length), 0, result.tags);
    if ((header[0]! & 0x80) !== 0) break;
    at += 4 + length;
  }
  return result;
}

// Ogg: the first packet names the codec, the second holds the comments.
// Packets are assembled from page segments; the last page's granule
// position gives the length.
async function readOgg(source: AudioByteSource): Promise<Container> {
  const result: Container = {format: "other", tags: {}};
  const packets: Uint8Array[] = [];
  let partial: Uint8Array[] = [];
  let preSkip = 0;
  let serial: number | undefined;
  let held = 0;
  // A comment packet with a picture in it can be large; the loop comments
  // are not worth more than this.
  const maxPacketBytes = 64 * 1024 * 1024;
  for (let at = 0; packets.length < 2 && at + 27 <= source.size && held <= maxPacketBytes;) {
    const header = await source.read(at, 27);
    if (latin1(header, 0, 4) !== "OggS") break;
    const segments = header[26]!;
    const table = await source.read(at + 27, segments);
    const pageSerial = u32(header, 14);
    serial ??= pageSerial;
    let offset = at + 27 + segments;
    for (const size of table) {
      if (pageSerial === serial) {
        partial.push(await source.read(offset, size));
        held += size;
      }
      offset += size;
      if (size < 255 && pageSerial === serial) {
        const length = partial.reduce((sum, part) => sum + part.length, 0);
        const packet = new Uint8Array(length);
        let cursor = 0;
        for (const part of partial) { packet.set(part, cursor); cursor += part.length; }
        packets.push(packet);
        partial = [];
        held = 0;
        if (packets.length === 2) break;
      }
    }
    at = offset;
  }
  const [head, comments] = packets;
  if (head !== undefined && head.length >= 16 && head[0] === 1 && latin1(head, 1, 6) === "vorbis") {
    result.format = "ogg-vorbis";
    result.sampleRate = u32(head, 12);
    if (comments !== undefined && comments[0] === 3 && latin1(comments, 1, 6) === "vorbis")
      readComments(comments, 7, result.tags);
  } else if (head !== undefined && head.length >= 19 && latin1(head, 0, 8) === "OpusHead") {
    result.format = "ogg-opus";
    result.sampleRate = 48000;
    preSkip = u16(head, 10);
    if (comments !== undefined && latin1(comments, 0, 8) === "OpusTags") readComments(comments, 8, result.tags);
  } else return result;
  // The last page of the stream: its granule position is the sample count.
  const tailLength = Math.min(source.size, 65536 + 27);
  const tail = await source.read(source.size - tailLength, tailLength);
  for (let at = tail.length - 27; at >= 0; at -= 1) {
    if (tail[at] !== 0x4f || latin1(tail, at, 4) !== "OggS" || u32(tail, at + 14) !== serial) continue;
    const granule = u32(tail, at + 6) + u32(tail, at + 10) * 0x100000000;
    if (granule > 0 && granule < 2 ** 53) result.frames = Math.max(0, granule - preSkip);
    break;
  }
  return result;
}

async function readContainer(source: AudioByteSource): Promise<Container> {
  const head = await source.read(0, 12);
  if (head.length >= 12 && latin1(head, 0, 4) === "RIFF" && latin1(head, 8, 4) === "WAVE") return readWav(source);
  if (head.length >= 4 && latin1(head, 0, 4) === "OggS") return readOgg(source);
  if (head.length >= 4 && latin1(head, 0, 4) === "fLaC") return readFlac(source, 0);
  if (head.length >= 10 && latin1(head, 0, 3) === "ID3") {
    // An ID3v2 tag (syncsafe size) before FLAC or MP3 data.
    const size = ((head[6]! & 0x7f) << 21) | ((head[7]! & 0x7f) << 14) | ((head[8]! & 0x7f) << 7) | (head[9]! & 0x7f);
    const after = 10 + size + ((head[5]! & 0x10) !== 0 ? 10 : 0);
    const marker = await source.read(after, 4);
    if (marker.length === 4 && latin1(marker, 0, 4) === "fLaC") return readFlac(source, after);
    return {format: "mp3", tags: {}};
  }
  if (head.length >= 2 && head[0] === 0xff && (head[1]! & 0xe0) === 0xe0) return {format: "mp3", tags: {}};
  return {format: "other", tags: {}};
}

/**
 * The loop the Player plays for a file, with the Story's `loopStart` and
 * `loopEnd` when given: each point is the Story's, else the file's
 * comments, else the WAV smpl loop, else the file's own start or end. A
 * start at or past the end becomes 0; an end past the file, or not after
 * the start, becomes the end of the file.
 */
export async function readAudioLoopPoints(source: AudioByteSource,
  authored: AuthoredAudioLoop = {}): Promise<AudioLoopPoints> {
  const file = await readContainer(source);
  const rate = file.sampleRate ?? 0;
  const tagStart = file.tags.loopStart === undefined ? undefined : parseAudioLoopTag(file.tags.loopStart, rate);
  let tagEnd = file.tags.loopEnd === undefined ? undefined : parseAudioLoopTag(file.tags.loopEnd, rate);
  if (tagEnd === undefined && tagStart !== undefined && file.tags.loopLength !== undefined) {
    const length = parseAudioLoopTag(file.tags.loopLength, rate);
    if (length !== undefined && length > 0) tagEnd = tagStart + length;
  }
  const storyStart = authored.loopStart === undefined ? undefined : parseAuthoredAudioLoop(authored.loopStart, rate);
  const storyEnd = authored.loopEnd === undefined ? undefined : parseAuthoredAudioLoop(authored.loopEnd, rate);
  let start = storyStart ?? tagStart ?? file.smpl?.start ?? 0;
  let end: number | null = storyEnd ?? tagEnd ?? file.smpl?.end ?? null;
  const from = {
    start: (storyStart !== undefined ? "story" : tagStart !== undefined ? "comment"
      : file.smpl !== undefined ? "smpl" : "file") as AudioLoopSource,
    end: (storyEnd !== undefined ? "story" : tagEnd !== undefined ? "comment"
      : file.smpl !== undefined ? "smpl" : "file") as AudioLoopSource,
  };
  if (file.frames !== undefined && file.frames > 0) {
    if (start >= file.frames) { start = 0; from.start = "file"; }
    if (end !== null && end > file.frames) { end = null; from.end = "file"; }
  }
  if (end !== null && end <= start) { end = null; from.end = "file"; }
  const tags = file.tags;
  return {
    format: file.format,
    ...(file.sampleRate === undefined ? {} : {sampleRate: file.sampleRate}),
    ...(file.frames === undefined ? {} : {frames: file.frames}),
    tags, ...(file.smpl === undefined ? {} : {smpl: file.smpl}),
    start, end, from,
    carriesLoopPoints: tags.loopStart !== undefined || tags.loopEnd !== undefined ||
      tags.loopLength !== undefined || (file.smplLoops ?? 0) > 0,
  };
}
