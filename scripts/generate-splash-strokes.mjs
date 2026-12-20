#!/usr/bin/env node
// The startup screen's X in its two pen strokes, cut from the logo image
// (packages/cli/templates/minimal and Samples/Starter,
// Content/UI/PrismatiX/x-stroke-1.png and x-stroke-2.png).
//
// Each pixel of the X's region goes to the stroke whose centre line it is
// nearer to, except the crossing: the pixels both strokes cover (within the
// outer edge of the first stroke's rim) go to the first, so that stroke is
// whole on its own, with the crossing drawn, before the second starts; the
// second then only adds its own pixels (drawing the crossing twice would
// blend its soft pixels twice). The two are disjoint
// and together are the logo's X pixel for pixel. The centre lines are
// fitted to the strokes' rows away from the crossing.
//
//   node scripts/generate-splash-strokes.mjs           writes both copies
//   node scripts/generate-splash-strokes.mjs --check   fails when a copy differs

import {readFile, writeFile} from "node:fs/promises";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import {deflateSync, inflateSync} from "node:zlib";

const repository = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const folders = ["packages/cli/templates/minimal/Content/UI/PrismatiX", "Samples/Starter/Content/UI/PrismatiX"];
/** The X's bounds in the logo and the row where its strokes cross (packages/cli/src/splash.ts). */
const region = {x: 450, y: 48, w: 155, h: 222, crossRow: 100};

const crcTable = Array.from({length: 256}, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
const crc32 = (bytes) => {
  let c = 0xffffffff;
  for (const byte of bytes) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
};

/** {width, height, rgba} of an 8-bit RGB or RGBA, non-interlaced PNG. */
function decode(png) {
  let at = 8, width = 0, height = 0, type = 0, depth = 0, interlace = 0;
  const data = [];
  while (at < png.length) {
    const length = png.readUInt32BE(at), kind = png.toString("latin1", at + 4, at + 8);
    const body = png.subarray(at + 8, at + 8 + length);
    if (kind === "IHDR") [width, height, depth, type, interlace] = [body.readUInt32BE(0), body.readUInt32BE(4), body[8], body[9], body[12]];
    if (kind === "IDAT") data.push(body);
    at += 12 + length;
  }
  if (depth !== 8 || (type !== 2 && type !== 6) || interlace !== 0) throw new Error(`unexpected PNG (type ${type}, depth ${depth})`);
  const channels = type === 6 ? 4 : 3, stride = width * channels;
  const raw = inflateSync(Buffer.concat(data));
  const pixels = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    const filter = raw[y * (stride + 1)];
    for (let x = 0; x < stride; x++) {
      const value = raw[y * (stride + 1) + 1 + x];
      const a = x >= channels ? pixels[y * stride + x - channels] : 0;
      const b = y > 0 ? pixels[(y - 1) * stride + x] : 0;
      const c = x >= channels && y > 0 ? pixels[(y - 1) * stride + x - channels] : 0;
      const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
      const predictor = [0, a, b, (a + b) >> 1, pa <= pb && pa <= pc ? a : pb <= pc ? b : c][filter];
      if (predictor === undefined) throw new Error(`unknown PNG filter ${filter}`);
      pixels[y * stride + x] = (value + predictor) & 0xff;
    }
  }
  const rgba = Buffer.alloc(width * height * 4);
  for (let i = 0; i < width * height; i++) {
    for (let k = 0; k < 3; k++) rgba[i * 4 + k] = pixels[i * channels + k];
    rgba[i * 4 + 3] = channels === 4 ? pixels[i * 4 + 3] : 255;
  }
  return {width, height, rgba};
}

function encode({width, height, rgba}) {
  const chunk = (kind, body) => {
    const head = Buffer.alloc(8);
    head.writeUInt32BE(body.length, 0);
    head.write(kind, 4, "latin1");
    const tail = Buffer.alloc(4);
    tail.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), body])), 0);
    return Buffer.concat([head, body, tail]);
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  header.set([8, 6, 0, 0, 0], 8);
  const raw = Buffer.alloc((width * 4 + 1) * height);
  for (let y = 0; y < height; y++) rgba.copy(raw, y * (width * 4 + 1) + 1, y * width * 4, (y + 1) * width * 4);
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", header),
    chunk("IDAT", deflateSync(raw, {level: 9})), chunk("IEND", Buffer.alloc(0))]);
}

/** The two strokes' images, from the logo. */
function strokes(logo) {
  const alpha = (x, y) => logo.rgba[((region.y + y) * logo.width + region.x + x) * 4 + 3];
  // Each stroke's centre in the rows well away from the crossing: the
  // alpha-weighted middle of the left and the right run of opaque pixels.
  const samples = [[], []];
  for (let y = 0; y < region.h; y++) {
    if (Math.abs(y - region.crossRow) < 40) continue;
    const runs = [];
    for (let x = 0; x < region.w; x++) {
      if (alpha(x, y) < 128) continue;
      const last = runs.at(-1);
      if (last && last.end === x - 1) last.end = x; else runs.push({start: x, end: x});
    }
    if (runs.length !== 2) continue;
    const middle = ({start, end}) => {
      let sum = 0, weight = 0;
      for (let x = start; x <= end; x++) { sum += x * alpha(x, y); weight += alpha(x, y); }
      return sum / weight;
    };
    // Above the crossing the first stroke (top left to bottom right) is the left run; below it, the right one.
    const [first, second] = y < region.crossRow ? [runs[0], runs[1]] : [runs[1], runs[0]];
    samples[0].push([y, middle(first)]);
    samples[1].push([y, middle(second)]);
  }
  const lines = samples.map((points) => {
    const count = points.length;
    const my = points.reduce((sum, [y]) => sum + y, 0) / count, mx = points.reduce((sum, [, x]) => sum + x, 0) / count;
    const slope = points.reduce((sum, [y, x]) => sum + (y - my) * (x - mx), 0) /
      points.reduce((sum, [y]) => sum + (y - my) ** 2, 0);
    return {slope, offset: mx - slope * my};
  });
  const distance = (line, x, y) => Math.abs(x + 0.5 - (line.slope * (y + 0.5) + line.offset)) / Math.hypot(1, line.slope);
  // How far the first stroke reaches from its centre line, away from the crossing: the outer edge of its rim
  // (alpha 77 in the logo; the fainter antialiased fringe is left out), as 98 of 100 rim pixels lie within it, so
  // that a stray pixel does not widen it.
  const rim = [];
  for (let y = 0; y < region.h; y++)
    for (let x = 0; x < region.w; x++)
      if (Math.abs(y - region.crossRow) >= 40 && alpha(x, y) >= 64 && distance(lines[0], x, y) <= distance(lines[1], x, y))
        rim.push(distance(lines[0], x, y));
  rim.sort((left, right) => left - right);
  const reach = rim[Math.floor(rim.length * 0.98)];
  const images = [0, 1].map(() => ({width: region.w, height: region.h, rgba: Buffer.alloc(region.w * region.h * 4)}));
  for (let y = 0; y < region.h; y++)
    for (let x = 0; x < region.w; x++) {
      const first = distance(lines[0], x, y), second = distance(lines[1], x, y);
      const owner = first <= second || first <= reach ? 0 : 1;
      logo.rgba.copy(images[owner].rgba, (y * region.w + x) * 4, ((region.y + y) * logo.width + region.x + x) * 4,
        ((region.y + y) * logo.width + region.x + x) * 4 + 4);
    }
  return images;
}

const check = process.argv.includes("--check");
const logo = decode(await readFile(join(repository, folders[0], "PrismatiXEngine_Logo.png")));
const images = strokes(logo);
const problems = [];
for (const folder of folders)
  for (const [index, image] of images.entries()) {
    const file = join(repository, folder, `x-stroke-${index + 1}.png`);
    if (!check) { await writeFile(file, encode(image)); continue; }
    const existing = await readFile(file).then(decode, () => undefined);
    if (!existing || !existing.rgba.equals(image.rgba)) problems.push(`${folder}/x-stroke-${index + 1}.png`);
  }
if (problems.length > 0) {
  process.stderr.write(`Not what scripts/generate-splash-strokes.mjs makes from the logo: ${problems.join(", ")}\n`);
  process.exit(1);
}
process.stdout.write(check ? "The splash's stroke images are the logo's X, cut by stroke.\n" : "Wrote the splash's stroke images.\n");
