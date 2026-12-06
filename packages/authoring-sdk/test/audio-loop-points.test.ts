import assert from "node:assert/strict";
import test from "node:test";

import {audioBytes, parseAudioLoopTag, readAudioLoopPoints} from "../src/index.js";

const le32 = (value: number): Buffer => { const bytes = Buffer.alloc(4); bytes.writeUInt32LE(value); return bytes; };

/** Vorbis comments: vendor, then KEY=value entries. */
function vorbisComments(comments: readonly string[]): Buffer {
  return Buffer.concat([le32(6), Buffer.from("vendor"), le32(comments.length),
    ...comments.flatMap((comment) => [le32(Buffer.byteLength(comment)), Buffer.from(comment)])]);
}

/** Ogg pages carrying `packets` (one stream), the last page at `granule`. */
function ogg(packets: readonly Buffer[], granule: number): Buffer {
  const pages: Buffer[] = [];
  packets.forEach((packet, index) => {
    // Lacing: 255-byte segments, then the remainder (0 when it divides).
    const segments: number[] = [];
    for (let left = packet.length; ; left -= 255) {
      segments.push(Math.min(255, left));
      if (left < 255) break;
    }
    for (let first = 0; first < segments.length; first += 255) {
      const table = segments.slice(first, first + 255);
      const header = Buffer.alloc(27);
      header.write("OggS", 0, "latin1");
      header.writeBigUInt64LE(BigInt(index === packets.length - 1 && first + 255 >= segments.length ? granule : 0), 6);
      header.writeUInt32LE(7, 14);
      header[26] = table.length;
      const start = first * 255;
      const length = table.reduce((sum, size) => sum + size, 0);
      pages.push(header, Buffer.from(table), packet.subarray(start, start + length));
    }
  });
  return Buffer.concat(pages);
}

function vorbisFile(comments: readonly string[], rate = 44100, frames = 441000): Buffer {
  const id = Buffer.alloc(30);
  id[0] = 1; id.write("vorbis", 1, "latin1"); id.writeUInt32LE(rate, 12);
  return ogg([id, Buffer.concat([Buffer.from("\x03vorbis", "latin1"), vorbisComments(comments)]),
    Buffer.alloc(100)], frames);
}

function opusFile(comments: readonly string[], preSkip: number, granule: number): Buffer {
  const head = Buffer.alloc(19);
  head.write("OpusHead", 0, "latin1"); head[8] = 1; head[9] = 2; head.writeUInt16LE(preSkip, 10);
  head.writeUInt32LE(44100, 12);
  return ogg([head, Buffer.concat([Buffer.from("OpusTags", "latin1"), vorbisComments(comments)]),
    Buffer.alloc(100)], granule);
}

/** FLAC metadata: STREAMINFO, then `blocks` ([type, body]), no audio frames. */
function flacFile(blocks: readonly (readonly [number, Buffer])[], rate = 44100, frames = 441000): Buffer {
  const info = Buffer.alloc(34);
  info[10] = (rate >> 12) & 0xff; info[11] = (rate >> 4) & 0xff; info[12] = ((rate & 0x0f) << 4) | 0x02;
  info[13] = 0xf0 | Math.floor(frames / 0x100000000); info.writeUInt32BE(frames % 0x100000000, 14);
  const all: (readonly [number, Buffer])[] = [[0, info], ...blocks];
  return Buffer.concat([Buffer.from("fLaC", "latin1"), ...all.flatMap(([type, body], index) => {
    const header = Buffer.alloc(4);
    header[0] = type | (index === all.length - 1 ? 0x80 : 0);
    header[1] = body.length >> 16; header[2] = (body.length >> 8) & 0xff; header[3] = body.length & 0xff;
    return [header, body];
  })]);
}

/** A PCM WAV of `frames` 16-bit mono samples with smpl loops [type, start, end inclusive]. */
function wavFile(frames: number, loops?: readonly (readonly [number, number, number])[]): Buffer {
  const fmt = Buffer.alloc(24);
  fmt.write("fmt ", 0, "latin1"); fmt.writeUInt32LE(16, 4); fmt.writeUInt16LE(1, 8); fmt.writeUInt16LE(1, 10);
  fmt.writeUInt32LE(22050, 12); fmt.writeUInt32LE(44100, 16); fmt.writeUInt16LE(2, 20); fmt.writeUInt16LE(16, 22);
  const data = Buffer.alloc(8 + frames * 2);
  data.write("data", 0, "latin1"); data.writeUInt32LE(frames * 2, 4);
  const chunks = [fmt, data];
  if (loops !== undefined) {
    const smpl = Buffer.alloc(8 + 36 + loops.length * 24);
    smpl.write("smpl", 0, "latin1"); smpl.writeUInt32LE(36 + loops.length * 24, 4);
    smpl.writeUInt32LE(loops.length, 8 + 28);
    loops.forEach(([type, start, end], index) => {
      smpl.writeUInt32LE(type, 8 + 36 + index * 24 + 4);
      smpl.writeUInt32LE(start, 8 + 36 + index * 24 + 8);
      smpl.writeUInt32LE(end, 8 + 36 + index * 24 + 12);
    });
    chunks.push(smpl);
  }
  const body = Buffer.concat(chunks);
  return Buffer.concat([Buffer.from("RIFF", "latin1"), le32(4 + body.length), Buffer.from("WAVE", "latin1"), body]);
}

const read = (bytes: Buffer, authored = {}) => readAudioLoopPoints(audioBytes(bytes), authored);

test("comment values are samples or HH:MM:SS.sss at the file's rate", () => {
  assert.equal(parseAudioLoopTag("529200", 44100), 529200);
  assert.equal(parseAudioLoopTag("12.5", 44100), 551250);
  assert.equal(parseAudioLoopTag("1:02.5", 48000), 3000000);
  assert.equal(parseAudioLoopTag("00:00:01", 44100), 44100);
  for (const wrong of ["", "-5", "+5", "1,000", "abc", "1::2", "12.5x"])
    assert.equal(parseAudioLoopTag(wrong, 44100), undefined, wrong);
});

test("Ogg Vorbis and Opus comments give the loop; names ignore case and a - or _ after LOOP", async () => {
  const vorbis = await read(vorbisFile(["TITLE=Theme", "loop_start=44100", "LoopLength=88200"]));
  assert.deepEqual([vorbis.format, vorbis.sampleRate, vorbis.frames, vorbis.start, vorbis.end],
    ["ogg-vorbis", 44100, 441000, 44100, 132300]);
  assert.deepEqual(vorbis.from, {start: "comment", end: "comment"});
  assert.equal(vorbis.carriesLoopPoints, true);
  // LOOPEND wins over LOOPLENGTH; the later of two comments counts.
  const both = await read(vorbisFile(["LOOPSTART=10", "LOOPSTART=20", "LOOPLENGTH=5", "LOOP-END=100"]));
  assert.deepEqual([both.start, both.end], [20, 100]);
  // Opus counts at 48 kHz; its length leaves out the pre-skip.
  const opus = await read(opusFile(["LOOPSTART=00:00:01.0"], 312, 480312));
  assert.deepEqual([opus.format, opus.sampleRate, opus.frames, opus.start, opus.end],
    ["ogg-opus", 48000, 480000, 48000, null]);
  // A comment header longer than one page (a picture in it) still reads.
  const big = await read(vorbisFile([`METADATA_BLOCK_PICTURE=${"A".repeat(200_000)}`, "LOOPSTART=7"]));
  assert.equal(big.start, 7);
  const plain = await read(vorbisFile(["TITLE=Song"]));
  assert.deepEqual([plain.start, plain.end, plain.carriesLoopPoints], [0, null, false]);
});

test("FLAC comments count wherever the comment block is, after a picture too", async () => {
  const picture: readonly [number, Buffer] = [6, Buffer.alloc(300_000)];
  const flac = await read(flacFile([picture, [4, vorbisComments(["LOOP_START=1000", "LOOP_END=21000"])]]));
  assert.deepEqual([flac.format, flac.sampleRate, flac.frames, flac.start, flac.end, flac.carriesLoopPoints],
    ["flac", 44100, 441000, 1000, 21000, true]);
  const id3 = Buffer.concat([Buffer.from("ID3\x04\x00\x00\x00\x00\x00\x0a", "latin1"), Buffer.alloc(10),
    flacFile([[4, vorbisComments(["LOOPSTART=5"])]])]);
  assert.equal((await read(id3)).start, 5);
});

test("WAV uses the first forward smpl loop, end included", async () => {
  const loops = await read(wavFile(1000, [[1, 5, 50], [0, 100, 0], [0, 200, 799], [0, 300, 400]]));
  assert.deepEqual([loops.format, loops.frames, loops.smpl, loops.start, loops.end],
    ["wav", 1000, {start: 200, end: 800}, 200, 800]);
  assert.deepEqual(loops.from, {start: "smpl", end: "smpl"});
  assert.equal((await read(wavFile(1000, [[1, 5, 50]]))).carriesLoopPoints, true);
  assert.equal((await read(wavFile(1000, []))).carriesLoopPoints, false);
  assert.equal((await read(wavFile(1000))).carriesLoopPoints, false);
});

test("the Story's points win each on its own; points outside the file fall back", async () => {
  const file = vorbisFile(["LOOPSTART=44100", "LOOPEND=88200"]);
  const story = await read(file, {loopStart: "0.5s"});
  assert.deepEqual([story.start, story.end, story.from.start, story.from.end], [22050, 88200, "story", "comment"]);
  assert.equal((await read(file, {loopEnd: "100000"})).end, 100000);
  // LOOPLENGTH counts from the file's own start, not the Story's.
  const length = await read(vorbisFile(["LOOPSTART=100", "LOOPLENGTH=50"]), {loopStart: "1000"});
  assert.deepEqual([length.start, length.end], [1000, null]);
  // A start past the end is 0; an end past the end, or before the start, is the end.
  const outside = await read(vorbisFile(["LOOPSTART=500000", "LOOPEND=600000"]));
  assert.deepEqual([outside.start, outside.end], [0, null]);
  const backwards = await read(vorbisFile(["LOOPSTART=500", "LOOPEND=400"]));
  assert.deepEqual([backwards.start, backwards.end], [500, null]);
});
