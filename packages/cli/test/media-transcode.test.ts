import assert from "node:assert/strict";
import {mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {carriesLoopPoints} from "../src/media-transcode.js";

const u32 = (value: number): Buffer => { const bytes = Buffer.alloc(4); bytes.writeUInt32LE(value); return bytes; };

/** A minimal PCM WAV, with a smpl chunk holding `loops` loops when given. */
function wav(loops?: number): Buffer {
  const fmt = Buffer.alloc(8 + 16);
  fmt.write("fmt ", 0, "latin1");
  fmt.writeUInt32LE(16, 4);
  fmt.writeUInt16LE(1, 8); fmt.writeUInt16LE(1, 10); fmt.writeUInt32LE(44100, 12);
  fmt.writeUInt32LE(88200, 16); fmt.writeUInt16LE(2, 20); fmt.writeUInt16LE(16, 22);
  const data = Buffer.alloc(8 + 400);
  data.write("data", 0, "latin1");
  data.writeUInt32LE(400, 4);
  const chunks = [fmt, data];
  if (loops !== undefined) {
    const smpl = Buffer.alloc(8 + 36 + loops * 24);
    smpl.write("smpl", 0, "latin1");
    smpl.writeUInt32LE(36 + loops * 24, 4);
    smpl.writeUInt32LE(loops, 8 + 28);
    for (let index = 0; index < loops; index += 1) {
      smpl.writeUInt32LE(10, 8 + 36 + index * 24 + 8);
      smpl.writeUInt32LE(150, 8 + 36 + index * 24 + 12);
    }
    chunks.push(smpl);
  }
  const body = Buffer.concat(chunks);
  const head = Buffer.alloc(12);
  head.write("RIFF", 0, "latin1");
  head.writeUInt32LE(4 + body.length, 4);
  head.write("WAVE", 8, "latin1");
  return Buffer.concat([head, body]);
}

test("music with loop points is kept as authored when distributions are transcoded", async () => {
  const folder = await mkdtemp(join(tmpdir(), "px-loop-"));
  try {
    const write = async (name: string, bytes: Buffer) => { await writeFile(join(folder, name), bytes); return join(folder, name); };
    assert.equal(await carriesLoopPoints(await write("plain.wav", wav())), false);
    assert.equal(await carriesLoopPoints(await write("empty-smpl.wav", wav(0))), false);
    assert.equal(await carriesLoopPoints(await write("loop.wav", wav(1))), true);
    // Ogg and FLAC: LOOP comments, read as the Player reads them.
    const comments = (entries: readonly string[]) => Buffer.concat([u32(6), Buffer.from("vendor"), u32(entries.length),
      ...entries.flatMap((entry) => [u32(Buffer.byteLength(entry)), Buffer.from(entry)])]);
    const page = (packet: Buffer) => Buffer.concat([Buffer.from("OggS", "latin1"), Buffer.alloc(10), u32(7), Buffer.alloc(8),
      Buffer.from([Math.floor(packet.length / 255) + 1]),
      Buffer.from([...Array(Math.floor(packet.length / 255)).fill(255), packet.length % 255]), packet]);
    const ogg = (entries: readonly string[]) => {
      const id = Buffer.alloc(30);
      id[0] = 1; id.write("vorbis", 1, "latin1"); id.writeUInt32LE(44100, 12);
      return Buffer.concat([page(id), page(Buffer.concat([Buffer.from("\x03vorbis", "latin1"), comments(entries)]))]);
    };
    assert.equal(await carriesLoopPoints(await write("theme.ogg", ogg(["LOOPSTART=529200"]))), true);
    assert.equal(await carriesLoopPoints(await write("length.ogg", ogg(["looplength=1000"]))), true);
    assert.equal(await carriesLoopPoints(await write("underscore.ogg", ogg(["LOOP_START=1000"]))), true);
    assert.equal(await carriesLoopPoints(await write("song.ogg", ogg(["TITLE=Song"]))), false);
    // FLAC as ffmpeg writes it with cover art: the picture block before the
    // comments, which then start far past the first 64 KiB.
    const block = (type: number, body: Buffer, last = false) => Buffer.concat([
      Buffer.from([type | (last ? 0x80 : 0), body.length >> 16, (body.length >> 8) & 0xff, body.length & 0xff]), body]);
    const flac = (entries: readonly string[]) => Buffer.concat([Buffer.from("fLaC", "latin1"),
      block(0, Buffer.alloc(34)), block(6, Buffer.alloc(600_000)), block(4, comments(entries), true)]);
    assert.equal(await carriesLoopPoints(await write("cover.flac", flac(["LOOPSTART=1000", "LOOPLENGTH=20000"]))), true);
    assert.equal(await carriesLoopPoints(await write("underscore.flac", flac(["LOOP_START=1000"]))), true);
    assert.equal(await carriesLoopPoints(await write("plain.flac", flac(["TITLE=Song"]))), false);
  } finally {
    await rm(folder, {recursive: true, force: true});
  }
});
