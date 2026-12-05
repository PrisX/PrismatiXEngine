#!/usr/bin/env node
// Writes Resources/Branding/logo.wav: an original, deterministic soft chime
// (about 1.3 s) synthesized here, so the logo sound has a known origin
// (CC0-1.0, ASSET_PROVENANCE.json). Two bell-like tones a fifth apart (A5 and
// E6, the second entering 120 ms later) with a few quiet inharmonic partials,
// a 12 ms fade-in, an exponential decay and a 200 ms fade-out, normalized to a
// -6 dBFS peak: 48 kHz, 16-bit, mono PCM. The same bytes on every run.
//
//   node scripts/generate-logo-chime.mjs [output.wav]
import {writeFileSync} from "node:fs";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const output = resolve(process.argv[2] ?? join(root, "Resources/Branding/logo.wav"));
const rate = 48_000;
const seconds = 1.3;
const count = Math.round(rate * seconds);
// [start s, frequency Hz, gain, decay per second]: a bell's main partial
// with its quieter, faster-fading overtones.
const voices = [];
for (const [start, base] of [[0, 880], [0.12, 1318.51]])
  for (const [ratio, gain, decay] of [[1, 1, 3.2], [2.756, 0.22, 6.5], [5.404, 0.07, 11], [0.5, 0.12, 2.4]])
    voices.push([start, base * ratio, gain * (start === 0 ? 1 : 0.8), decay]);
const samples = new Float64Array(count);
for (let index = 0; index < count; index++) {
  const time = index / rate;
  let value = 0;
  for (const [start, frequency, gain, decay] of voices) {
    const local = time - start;
    if (local < 0) continue;
    const attack = Math.min(1, local / 0.012);
    value += gain * attack * Math.exp(-decay * local) * Math.sin(2 * Math.PI * frequency * local);
  }
  const fadeOut = Math.min(1, (seconds - time) / 0.2);
  samples[index] = value * Math.max(0, fadeOut);
}
const peak = samples.reduce((largest, value) => Math.max(largest, Math.abs(value)), 0);
const scale = 10 ** (-6 / 20) / peak;  // -6 dBFS peak: never clips
const data = Buffer.alloc(count * 2);
for (let index = 0; index < count; index++)
  data.writeInt16LE(Math.round(Math.max(-1, Math.min(1, samples[index] * scale)) * 32767), index * 2);
const header = Buffer.alloc(44);
header.write("RIFF", 0, "ascii"); header.writeUInt32LE(36 + data.length, 4); header.write("WAVE", 8, "ascii");
header.write("fmt ", 12, "ascii"); header.writeUInt32LE(16, 16); header.writeUInt16LE(1, 20); header.writeUInt16LE(1, 22);
header.writeUInt32LE(rate, 24); header.writeUInt32LE(rate * 2, 28); header.writeUInt16LE(2, 32); header.writeUInt16LE(16, 34);
header.write("data", 36, "ascii"); header.writeUInt32LE(data.length, 40);
writeFileSync(output, Buffer.concat([header, data]));
console.log(`Wrote ${output}: ${seconds} s, ${rate} Hz mono, peak -6 dBFS`);
