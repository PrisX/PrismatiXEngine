#!/usr/bin/env node
// Writes the three soft light sprites the startup screen (Content/UI/
// Splash.tsx) draws its beams, bloom and glints with: white, with a smooth
// alpha falloff, so a `tint` colours them. Generated, not drawn: CC0 like
// the chime. With --check it only fails when a copy differs.
//
//   light-glow.png   256x256  a round bloom (gaussian)
//   light-beam.png   512x32   a beam: a thin bright core along x, soft
//                             across, fading at both ends
//   light-mote.png   16x16    one mote of dust or a spark (a small dot)
import {deflateSync} from "node:zlib";
import {readFile, writeFile} from "node:fs/promises";
import {dirname, join} from "node:path";
import {fileURLToPath} from "node:url";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const targets = ["packages/cli/templates/minimal/Content/UI/PrismatiX", "Samples/Starter/Content/UI/PrismatiX"];

const crcTable = Array.from({length: 256}, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
function crc32(bytes) {
  let c = 0xffffffff;
  for (const byte of bytes) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function chunk(type, data) {
  const head = Buffer.alloc(8);
  head.writeUInt32BE(data.length, 0);
  head.write(type, 4, "ascii");
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), data])), 0);
  return Buffer.concat([head, data, crc]);
}
/** A white RGBA PNG whose alpha is `alpha(x, y)` in 0..1. */
function png(width, height, alpha) {
  const raw = Buffer.alloc((width * 4 + 1) * height);
  for (let y = 0; y < height; y++) {
    raw[y * (width * 4 + 1)] = 0;
    for (let x = 0; x < width; x++) {
      const at = y * (width * 4 + 1) + 1 + x * 4;
      raw[at] = raw[at + 1] = raw[at + 2] = 255;
      raw[at + 3] = Math.round(Math.max(0, Math.min(1, alpha(x + 0.5, y + 0.5))) * 255);
    }
  }
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  header[8] = 8; header[9] = 6; header[10] = 0; header[11] = 0; header[12] = 0;
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk("IHDR", header), chunk("IDAT", deflateSync(raw, {level: 9})), chunk("IEND", Buffer.alloc(0))]);
}
const smooth = (edge0, edge1, value) => {
  const t = Math.max(0, Math.min(1, (value - edge0) / (edge1 - edge0)));
  return t * t * (3 - 2 * t);
};

export const lightSprites = {
  "light-glow.png": png(256, 256, (x, y) => {
    const r = Math.hypot(x - 128, y - 128) / 128;
    // A gaussian bloom that reaches zero at the edge.
    return Math.exp(-r * r * 4.5) * (1 - smooth(0.85, 1, r));
  }),
  "light-beam.png": png(512, 32, (x, y) => {
    const across = Math.abs(y - 16);
    const core = Math.exp(-(across * across) / 2.2);
    const halo = 0.35 * Math.exp(-(across * across) / 40);
    const ends = smooth(0, 0.18, x / 512) * smooth(0, 0.18, 1 - x / 512);
    return (core + halo) * ends;
  }),
  "light-mote.png": png(16, 16, (x, y) => {
    const r = Math.hypot(x - 8, y - 8) / 8;
    return Math.exp(-r * r * 3) * (1 - smooth(0.8, 1, r));
  }),
};

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const check = process.argv.includes("--check");
  let stale = false;
  for (const target of targets)
    for (const [name, bytes] of Object.entries(lightSprites)) {
      const path = join(root, target, name);
      if (check) {
        const current = await readFile(path).catch(() => Buffer.alloc(0));
        if (!current.equals(bytes)) { console.error(`${target}/${name} is out of date`); stale = true; }
      } else await writeFile(path, bytes);
    }
  if (stale) {
    console.error("Run node scripts/generate-splash-light.mjs");
    process.exit(1);
  }
}
