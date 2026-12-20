// The startup screen new projects start with: its cues fall on the chime's
// strikes as measured from the WAV, its entry plays the chime, and its
// layout centres the logo at every resolution.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import test from "node:test";

import {splashCues, splashEntry, splashLogo, splashSound, splashStrokes, splashTsx} from "../src/splash.js";

const frame = 1000 / 60;

/** Times (ms) the WAV's 5 ms energy rises sharply: where a strike sounds. */
function strikes(wav: Buffer): number[] {
  assert.equal(wav.toString("ascii", 0, 4), "RIFF");
  const channels = wav.readUInt16LE(22);
  const rate = wav.readUInt32LE(24);
  const bits = wav.readUInt16LE(34);
  assert.equal(bits, 16);
  let offset = 12;
  while (wav.toString("ascii", offset, offset + 4) !== "data") offset += 8 + wav.readUInt32LE(offset + 4);
  const length = wav.readUInt32LE(offset + 4);
  const samples = length / 2 / channels;
  const window = Math.round(rate * 0.005);
  const energy: number[] = [];
  for (let start = 0; start + window <= samples; start += window) {
    let sum = 0;
    for (let index = start; index < start + window; index++) {
      const value = wav.readInt16LE(offset + 8 + index * 2 * channels) / 32768;
      sum += value * value;
    }
    energy.push(Math.sqrt(sum / window));
  }
  const found: number[] = [];
  for (let index = 0; index < energy.length; index++) {
    const before = Math.min(...energy.slice(Math.max(0, index - 4), index), index === 0 ? 0 : Infinity);
    // A rise of more than 0.03 RMS within 20 ms, at least 50 ms after the last one.
    if (energy[index]! - before > 0.03 && (found.length === 0 || index * 5 - found.at(-1)! > 50))
      found.push(Math.max(0, (index - 1) * 5));
  }
  return found;
}

test("the splash's cues fall on the chime's strikes, measured from the sound itself", async () => {
  const shipped = await readFile(new URL("../../templates/minimal/" + splashSound, import.meta.url));
  assert.deepEqual(shipped, await readFile(new URL("../../../../Resources/Branding/logo.wav", import.meta.url)),
    "the template's chime is the engine's");
  const hits = strikes(shipped);
  assert.equal(hits.length, 2, `two strikes: ${hits.join(", ")}`);
  assert.ok(Math.abs(splashEntry.audioDelay * 1000 - splashCues.chime) < 1);
  assert.ok(Math.abs(splashCues.chime + hits[0]! - splashCues.firstStrike) <= frame,
    `first strike at ${splashCues.chime + hits[0]!} ms, cue at ${splashCues.firstStrike}`);
  assert.ok(Math.abs(splashCues.chime + hits[1]! - splashCues.secondStrike) <= frame,
    `second strike at ${splashCues.chime + hits[1]!} ms, cue at ${splashCues.secondStrike}`);
  // The screen carries the cues: the first stroke (top left to bottom
  // right, whole across the crossing) is drawn on the first strike, the
  // second stroke on the second.
  const tsx = splashTsx(1920, 1080);
  for (const [name, cue] of [["First", splashCues.firstStrike], ["Second", splashCues.secondStrike]] as const)
    assert.match(tsx, new RegExp(`name: "${name}"[^}]*delay: ${cue}\\b`, "u"), name);
  // It lasts 2.5-4 s and can be skipped soon after it starts.
  assert.ok(splashEntry.minimumDuration >= 2.5 && splashEntry.minimumDuration <= 4);
  assert.ok(splashEntry.skippable && splashEntry.skipAllowedAfter <= 0.5);
});

test("a new project's player.splashes entry is the one the splash is timed for", async () => {
  // The template holds placeholders `create` fills; the entry itself is plain JSON.
  const template = await readFile(new URL("../../templates/minimal/prismatix.json", import.meta.url), "utf8");
  const entry = /"player\.splashes": (\[.*\])/u.exec(template);
  assert.ok(entry !== null);
  assert.deepEqual(JSON.parse(entry[1]!), [splashEntry]);
});

test("the settled screen is the logo image alone, and what only animates is written unseen", () => {
  const tsx = splashTsx(1920, 1080);
  // What only animates is written unseen (reduced motion shows the screen as written).
  for (const name of ["XStroke", "Cover", "Star", "X"]) {
    const tag = new RegExp(`<(?:Image|Group|ColorRect) name="${name}"[^>]*>`, "su").exec(tsx)?.[0] ?? "";
    assert.match(tag, /opacity=\{0\}|style=\{\{opacity: 0\}\}/u, name);
  }
  assert.match(tsx, /name=\{`Letter[^]*?opacity=\{0\}/u, "Letter");
  // Nothing but the logo's own parts on black: no light, no tint.
  assert.doesNotMatch(tsx, /light-|tint/u);
  assert.deepEqual([...tsx.matchAll(/path=\{([\w.]+)\}/gu)].map(([, path]) => path)
    .filter((path) => path !== "logo" && path !== "stroke.path"), []);
  // The second stroke is drawn under the first (its cover would otherwise hide the first).
  assert.deepEqual([...tsx.matchAll(/path: "([^"]+)"/gu)].map(([, path]) => path), [...splashStrokes].reverse());
  // The logo is the whole, unmodified image at scale 1; it takes over from the parts at one instant.
  assert.match(tsx, /name="Logo" path=\{logo\} scaleMode="Fit"/u);
  assert.match(tsx, new RegExp(`name="Parts"[^]*?delay: ${splashCues.whole}, duration: 16, ease: "step"`, "u"));
  assert.match(tsx, new RegExp(`name="Logo"[^]*?delay: ${splashCues.whole}, duration: 16, ease: "step"`, "u"));
  // Everything else has faded by the end of the entrance (the settled frame).
  for (const end of [...tsx.matchAll(/delay: (\d+), duration: (\d+)/gu)].map(([, delay, duration]) => Number(delay) + Number(duration)))
    assert.ok(end <= splashCues.enterEnd, `an animation ends at ${end} ms, after the logo settles`);
});

test("the logo is centred, unscaled in its proportions, at every resolution", () => {
  for (const [width, height] of [[1280, 720], [1920, 1080], [3840, 2160], [1440, 1080], [2560, 1080], [1080, 1920]] as const) {
    const tsx = splashTsx(width, height);
    const match = /name="Logo"[^>]*?position=\{\[(\d+), (\d+)\]\} size=\{\[(\d+), (\d+)\]\}/u.exec(tsx);
    assert.ok(match !== null, tsx);
    const [x, y, w, h] = match.slice(1).map(Number) as [number, number, number, number];
    assert.ok(Math.abs(x + w / 2 - width / 2) <= 1 && Math.abs(y + h / 2 - height / 2) <= 1, `${width}x${height}`);
    assert.ok(Math.abs(w / h - splashLogo.size[0] / splashLogo.size[1]) < 0.02, `${width}x${height} keeps the logo's shape`);
    assert.ok(w <= width && h <= height);
  }
});
