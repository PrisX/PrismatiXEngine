#!/usr/bin/env node
// Draws the built-in placeholder art `prismatix create --placeholder-art`
// gives a project that has no art yet: three backgrounds (room, street, sky)
// and two mannequins with four expressions each (neutral, happy, sad,
// angry). Everything is computed here from shapes and gradients, so the
// pictures are original, owned by nobody else, and dedicated to the public
// domain (CC0 1.0); ASSET_PROVENANCE.json records it. Plain grey figures and
// flat abstract scenes, so nobody mistakes them for finished art.
//
//   node scripts/generate-placeholder-art.mjs [--out packages/cli/templates/placeholder]
//
// The output is deterministic: running it again gives the same bytes.

import {mkdirSync, writeFileSync} from "node:fs";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import {deflateSync} from "node:zlib";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const outIndex = process.argv.indexOf("--out");
const out = resolve(outIndex >= 0 ? process.argv[outIndex + 1] : join(repositoryRoot, "packages/cli/templates/placeholder"));

// PNG ------------------------------------------------------------------------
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
function png(width, height, channels, pixels) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0); header.writeUInt32BE(height, 4);
  header[8] = 8; header[9] = channels === 4 ? 6 : 2;
  const stride = width * channels;
  const raw = Buffer.alloc((stride + 1) * height);
  for (let y = 0; y < height; y++) pixels.copy(raw, y * (stride + 1) + 1, y * stride, (y + 1) * stride);
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]), chunk("IHDR", header),
    chunk("IDAT", deflateSync(raw, {level: 9})), chunk("IEND", Buffer.alloc(0))]);
}

// Drawing --------------------------------------------------------------------
const mix = (a, b, t) => a + (b - a) * t;
const mixColor = (a, b, t) => a.map((value, index) => mix(value, b[index], t));
const smooth = (edge, distance) => Math.min(1, Math.max(0, 0.5 - distance / edge));
const hex = (value) => [1, 3, 5].map((at) => parseInt(value.slice(at, at + 2), 16));

function render(width, height, channels, shade) {
  const pixels = Buffer.alloc(width * height * channels);
  for (let y = 0; y < height; y++)
    for (let x = 0; x < width; x++) {
      const [r, g, b, a = 255] = shade(x + 0.5, y + 0.5);
      const at = (y * width + x) * channels;
      pixels[at] = Math.round(r); pixels[at + 1] = Math.round(g); pixels[at + 2] = Math.round(b);
      if (channels === 4) pixels[at + 3] = Math.round(a);
    }
  return png(width, height, channels, pixels);
}

// Signed distances.
const circle = (x, y, cx, cy, r) => Math.hypot(x - cx, y - cy) - r;
const box = (x, y, cx, cy, hw, hh, round = 0) => {
  const dx = Math.abs(x - cx) - hw + round, dy = Math.abs(y - cy) - hh + round;
  return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - round;
};
const capsule = (x, y, ax, ay, bx, by, r) => {
  const px = x - ax, py = y - ay, vx = bx - ax, vy = by - ay;
  const t = Math.max(0, Math.min(1, (px * vx + py * vy) / (vx * vx + vy * vy)));
  return Math.hypot(px - vx * t, py - vy * t) - r;
};
const over = (base, color, coverage) => coverage <= 0 ? base : mixColor(base, color, coverage);

// Backgrounds (1920x1080) -------------------------------------------------------
const W = 1920, H = 1080;
const backgrounds = {
  room(x, y) {
    let c = mixColor(hex("#C9C1B4"), hex("#A79E91"), y / H);                       // wall
    c = over(c, hex("#7E756A"), smooth(2, y - H * 0.74 < 0 ? H * 0.74 - y : -1));   // floor below 74%
    if (y > H * 0.74) c = mixColor(hex("#8A8073"), hex("#6E665C"), (y - H * 0.74) / (H * 0.26));
    c = over(c, hex("#E8E3DA"), smooth(2, box(x, y, W * 0.5, H * 0.73, W, 6)));     // baseboard
    c = over(c, hex("#8E9BA8"), smooth(2, box(x, y, W * 0.68, H * 0.36, 230, 170, 6))); // window frame
    c = over(c, mixColor(hex("#BFD3E4"), hex("#DDE8F1"), y / H), smooth(2, box(x, y, W * 0.68, H * 0.36, 214, 154, 4)));
    c = over(c, hex("#8E9BA8"), smooth(2, box(x, y, W * 0.68, H * 0.36, 4, 154)));
    c = over(c, hex("#9C8E7C"), smooth(2, box(x, y, W * 0.24, H * 0.66, 210, 110, 18))); // a low cabinet
    return c;
  },
  street(x, y) {
    let c = mixColor(hex("#A9C4DA"), hex("#DCE6EE"), Math.min(1, y / (H * 0.55)));  // sky
    const blocks = [[0, 330, 520], [360, 250, 610], [640, 300, 470], [960, 260, 640], [1240, 280, 520], [1560, 360, 590]];
    for (const [left, wide, tall] of blocks) {
      const shade = 150 + ((left / 40) % 5) * 9;
      c = over(c, [shade, shade + 4, shade + 10], smooth(2, box(x, y, left + wide / 2, H * 0.72 - tall / 2, wide / 2, tall / 2)));
    }
    if (y > H * 0.72) c = mixColor(hex("#7C7F84"), hex("#5D6065"), (y - H * 0.72) / (H * 0.28)); // road
    const lane = Math.abs(((x + 120) % 320) - 160) < 70 && Math.abs(y - H * 0.87) < 6;
    if (lane) c = hex("#D9D6CC");
    c = over(c, hex("#9DA0A4"), smooth(2, box(x, y, W / 2, H * 0.735, W, 10)));      // kerb
    return c;
  },
  sky(x, y) {
    let c = mixColor(hex("#5E8DBF"), hex("#CFE0EE"), y / H);
    const clouds = [[420, 300, 90], [520, 280, 120], [640, 310, 80], [1300, 520, 110], [1430, 500, 140], [1560, 530, 90]];
    let cover = 0;
    for (const [cx, cy, r] of clouds) cover = Math.max(cover, smooth(40, circle(x, y, cx, cy, r)));
    return over(c, hex("#F4F7FA"), cover * 0.9);
  },
};

// Mannequins (600x1400, transparent) -------------------------------------------
const CW = 600, CH = 1400;
function mannequin(tone, accent, expression) {
  const skin = hex(tone), cloth = hex(accent), line = [40, 42, 48];
  return (x, y) => {
    const body = Math.min(
      circle(x, y, 300, 250, 120),                                        // head
      box(x, y, 300, 400, 40, 40, 10),                                    // neck
      box(x, y, 300, 640, 150, 230, 60),                                  // torso
      capsule(x, y, 160, 470, 120, 860, 42), capsule(x, y, 440, 470, 480, 860, 42), // arms
      capsule(x, y, 240, 860, 230, 1330, 56), capsule(x, y, 360, 860, 370, 1330, 56)); // legs
    const clothing = Math.min(box(x, y, 300, 660, 152, 220, 60), box(x, y, 300, 930, 150, 90, 30));
    let c = [0, 0, 0, 0];
    const inside = smooth(2.5, body);
    if (inside <= 0) return c;
    c = [...skin, 255 * inside];
    c = [...mixColor(c.slice(0, 3), cloth, smooth(2.5, clothing)), c[3]];
    // Outline: a placeholder's dashed edge.
    const ring = Math.abs(body + 4) < 3 && Math.floor((x + y) / 18) % 2 === 0;
    if (ring) c = [...line, c[3]];
    // The face.
    const dark = (d) => { const k = smooth(2, d); if (k > 0) c = [...mixColor(c.slice(0, 3), line, k), c[3]]; };
    const eyeY = expression === "sad" ? 252 : 245;
    if (expression === "happy") {
      dark(Math.abs(circle(x, y, 255, eyeY + 12, 16)) - 3 + (y > eyeY + 12 ? 99 : 0));
      dark(Math.abs(circle(x, y, 345, eyeY + 12, 16)) - 3 + (y > eyeY + 12 ? 99 : 0));
    } else {
      dark(circle(x, y, 255, eyeY, 11)); dark(circle(x, y, 345, eyeY, 11));
    }
    if (expression === "angry") {
      dark(capsule(x, y, 230, 205, 280, 222, 5)); dark(capsule(x, y, 370, 205, 320, 222, 5));
    }
    if (expression === "sad") {
      dark(capsule(x, y, 230, 222, 280, 208, 5)); dark(capsule(x, y, 370, 222, 320, 208, 5));
    }
    const mouthY = 310;
    if (expression === "neutral") dark(capsule(x, y, 270, mouthY, 330, mouthY, 4));
    if (expression === "happy") dark(Math.abs(circle(x, y, 300, mouthY - 22, 36)) - 4 + (y < mouthY - 4 ? 99 : 0));
    if (expression === "sad") dark(Math.abs(circle(x, y, 300, mouthY + 30, 32)) - 4 + (y > mouthY + 12 ? 99 : 0));
    if (expression === "angry") dark(capsule(x, y, 268, mouthY + 6, 332, mouthY - 2, 5));
    return c;
  };
}

const written = [];
const save = (relative, bytes) => {
  const path = join(out, ...relative.split("/"));
  mkdirSync(dirname(path), {recursive: true});
  writeFileSync(path, bytes);
  written.push(relative);
};
for (const [name, shade] of Object.entries(backgrounds))
  save(`Assets/Placeholders/Backgrounds/${name}.png`, render(W, H, 3, shade));
const figures = {mannequin_a: ["#B9BEC7", "#6F7B8C"], mannequin_b: ["#C7BFB5", "#8C6F6F"]};
for (const [name, [tone, accent]] of Object.entries(figures))
  for (const expression of ["neutral", "happy", "sad", "angry"])
    save(`Assets/Placeholders/Characters/${name}/${expression}.png`, render(CW, CH, 4, mannequin(tone, accent, expression)));
process.stdout.write(`Wrote ${written.length} placeholder pictures under ${out}\n`);
