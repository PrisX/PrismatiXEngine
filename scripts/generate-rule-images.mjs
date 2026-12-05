#!/usr/bin/env node
// Draws the rule images every Player carries for Story wipes
// (`[transition wipe-left 1s]`, `[transition wipe 1s rule=iris]`): grayscale
// pictures whose dark parts change first. Everything is computed here from
// gradients and a seeded noise, so the pictures are original, owned by nobody
// else, and dedicated to the public domain (CC0 1.0); ASSET_PROVENANCE.json
// records each. The Player embeds them (PrismatiXEngine/CMakeLists.txt) and
// authors may copy them as a start for their own rules.
//
//   node scripts/generate-rule-images.mjs [--out Resources/Rules]
//
// The output is deterministic: running it again gives the same bytes.

import {mkdirSync, writeFileSync} from "node:fs";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import {deflateSync} from "node:zlib";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const outIndex = process.argv.indexOf("--out");
const out = resolve(outIndex >= 0 ? process.argv[outIndex + 1] : join(repositoryRoot, "Resources/Rules"));

// 16:9, so a circle stays round on a 16:9 stage; the Player scales a rule to
// the stage with linear filtering, which keeps the gradients smooth.
const width = 640;
const height = 360;

const crcTable = new Uint32Array(256).map((_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
const crc32 = (bytes) => {
  let c = 0xffffffff;
  for (const byte of bytes) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
};
function chunk(type, data) {
  const length = Buffer.alloc(4); length.writeUInt32BE(data.length);
  const body = Buffer.concat([Buffer.from(type, "ascii"), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(body));
  return Buffer.concat([length, body, crc]);
}
/** An 8-bit grayscale PNG. */
function png(gray) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0); header.writeUInt32BE(height, 4);
  header[8] = 8; header[9] = 0;
  const raw = Buffer.alloc((width + 1) * height);
  for (let y = 0; y < height; y++) gray.copy(raw, y * (width + 1) + 1, y * width, (y + 1) * width);
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]), chunk("IHDR", header),
    chunk("IDAT", deflateSync(raw, {level: 9})), chunk("IEND", Buffer.alloc(0))]);
}

/** A rule from `at(x, y)` in [0, 1]: when that pixel changes. */
function rule(at) {
  const gray = Buffer.alloc(width * height);
  for (let y = 0; y < height; y++)
    for (let x = 0; x < width; x++)
      gray[y * width + x] = Math.round(Math.min(1, Math.max(0, at(x + 0.5, y + 0.5))) * 255);
  return gray;
}

/** Spreads the values evenly over 0..255, so a wipe changes as much each moment. */
function equalize(values) {
  const order = [...values.keys()].sort((a, b) => values[a] - values[b] || a - b);
  const gray = Buffer.alloc(values.length);
  order.forEach((index, rank) => { gray[index] = Math.floor(rank * 256 / values.length); });
  return gray;
}

// A seeded value noise: smooth, two octaves, the same on every machine.
function mulberry32(seed) {
  return () => {
    seed = (seed + 0x6d2b79f5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}
function valueNoise(cells, seed) {
  const random = mulberry32(seed);
  const columns = Math.ceil(cells * width / height) + 2;
  const rows = cells + 2;
  const grid = Array.from({length: rows * columns}, () => random());
  const smooth = (t) => t * t * t * (t * (t * 6 - 15) + 10);
  return (x, y) => {
    const gx = x / height * cells;
    const gy = y / height * cells;
    const x0 = Math.floor(gx), y0 = Math.floor(gy);
    const tx = smooth(gx - x0), ty = smooth(gy - y0);
    const at = (cx, cy) => grid[cy * columns + cx];
    const top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
    const bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
    return top + (bottom - top) * ty;
  };
}

const half = Math.hypot(width / 2, height / 2);
const band = height / 12;
const cell = height / 9;
const coarse = valueNoise(3, 0x5eed1);
const middle = valueNoise(7, 0x5eed2);
const fine = valueNoise(15, 0x5eed3);

const rules = {
  // Left first: wipe-right; reversed, wipe-left.
  horizontal: () => rule((x) => x / width),
  // Top first: wipe-down; reversed, wipe-up.
  vertical: () => rule((_, y) => y / height),
  // Top-left corner first.
  diagonal: () => rule((x, y) => (x / width + y / height) / 2),
  // The centre first, opening as a circle; reversed, it closes in.
  iris: () => rule((x, y) => Math.hypot(x - width / 2, y - height / 2) / half),
  // Twelve slats, each opening from its top.
  blinds: () => rule((_, y) => (y % band) / band),
  // A 16x9 board: one colour of squares wipes, then the other.
  checker: () => rule((x, y) => {
    const odd = (Math.floor(x / cell) + Math.floor(y / cell)) % 2;
    return (odd + (x % cell) / cell) / 2;
  }),
  // Soft clouds dissolving in.
  noise: () => {
    const values = new Float64Array(width * height);
    for (let y = 0; y < height; y++)
      for (let x = 0; x < width; x++)
        values[y * width + x] = coarse(x + 0.5, y + 0.5) * 0.6 + middle(x + 0.5, y + 0.5) * 0.28 +
          fine(x + 0.5, y + 0.5) * 0.12;
    return equalize(values);
  },
};

mkdirSync(out, {recursive: true});
for (const [name, draw] of Object.entries(rules)) {
  const bytes = png(draw());
  writeFileSync(join(out, `${name}.png`), bytes);
  console.log(`${name}.png ${bytes.length} bytes`);
}
