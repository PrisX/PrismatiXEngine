// parseStory on 1 MB stories, against the parser it replaced (the frozen
// reference parser in test/story-parse-reference.ts). Run after `pnpm build`:
//
//   node bench/parse-story.mjs [--runs 15] [--against <other SDK's dist/src/index.js>]
//
// --against compares with another build's parseStory instead (for example
// the SDK at the commit before the lossless Story syntax, d6d2dd5f^).
// Prints the median of each story shape in ms. Output nodes are checked to
// match, so a faster parser that changed its output would fail here too.

import {isDeepStrictEqual} from "node:util";
import {parseStory} from "../dist/src/index.js";
import {pathToFileURL} from "node:url";
import path from "node:path";

const againstAt = process.argv.indexOf("--against");
const referenceParseStory = againstAt >= 0
  ? (await import(pathToFileURL(path.resolve(process.argv[againstAt + 1])).href)).parseStory
  : (await import("../dist/test/story-parse-reference.js")).referenceParseStory;

const runsAt = process.argv.indexOf("--runs");
const runs = runsAt >= 0 ? Number(process.argv[runsAt + 1]) : 15;
const target = 1024 * 1024;

function grow(make) {
  const lines = [];
  let bytes = 0;
  for (let index = 0; bytes < target; index += 1) {
    const line = make(index);
    lines.push(line);
    bytes += Buffer.byteLength(line) + 1;
  }
  return `${lines.join("\n")}\n`;
}

const sentences = ["The rain stopped and the street lamps came on one by one.",
  "窗外的天空正在變色。今天想去哪裡呢？", "Wait! I have not named the hero yet.",
  "我們把燈關掉，等第一顆星亮起。"];

const shapes = {
  dialogue: grow((index) => index % 40 === 0 ? `*part${index / 40}`
    : index % 3 === 0 ? `@guide ${sentences[index % 4]}` : sentences[index % 4]),
  commands: grow((index) => {
    if (index % 60 === 0) return `*part${index / 60}`;
    switch (index % 12) {
      case 0: return `[bg room-dusk duration=500ms zoom=1.1]`;
      case 1: return `[show guide smile center x=-40 scale=1.05]`;
      case 2: return `[set affection+=1]`;
      case 3: return `[se Assets/SFX/se-${index % 32}.ogg volume=80]`;
      case 4: return `[if affection > 2]`;
      case 5: return sentences[index % 4];
      case 6: return `[else]`;
      case 7: return `@guide[happy] ${sentences[(index + 1) % 4]}`;
      case 8: return `[endif]`;
      case 9: return `[choice]\n- Go left -> part${Math.floor(index / 60)}\n- Go right -> part${Math.floor(index / 60)}\n[endchoice]`;
      case 10: return `[wait 300ms]`;
      default: return `[hide guide]`;
    }
  }),
  arguments: grow((index) => {
    if (index % 50 === 0) return `*part${index / 50}`;
    switch (index % 5) {
      case 0: return `[show guide expression=smile position=center x=-40 y=10 scale=1.05 duration=500ms ease=easeOut]`;
      case 1: return `[bg "Assets/Backgrounds/room dusk.png" transition=fade duration=800ms zoom=1.1 x=12 y=-4]`;
      case 2: return `[voice Assets/Voice/v-${index}.ogg volume=90 channel=2]`;
      case 3: return `[set flags.route_${index % 7}="true" scope=global]`;
      default: return `[camera x=${index % 100} y=${index % 30} zoom=1.2 duration=400ms ease=easeInOut]`;
    }
  }),
  choices: grow((index) => {
    if (index % 30 === 0) return `*part${index / 30}`;
    switch (index % 6) {
      case 0: return `[choice]
- Ask about the letter -> part${Math.floor(index / 30)}
- ${sentences[index % 4]} -> scene=s${index % 300}
- Stay quiet [if affection > 2] -> part${Math.floor(index / 30)}
[endchoice]`;
      case 1: return `[set seen_${index % 50}=true]`;
      case 2: return `[show guide ${["smile", "talk"][index % 2]} left]`;
      case 3: return `@guide ${sentences[index % 4]}`;
      case 4: return `[jump part${Math.floor(index / 30)}]`;
      default: return `[bgm Assets/BGM/theme-${index % 8}.ogg volume=70 fade=1s]`;
    }
  }),
};

function median(values) {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.floor(sorted.length / 2)];
}

function sample(parse, text) {
  const start = process.hrtime.bigint();
  parse(text, "Story/bench.pxstory");
  return Number(process.hrtime.bigint() - start) / 1e6;
}

// Alternates the two parsers run by run, so load on a shared machine hits both.
function time(text) {
  const now = [], before = [];
  for (let run = 0; run < runs; run += 1) {
    now.push(sample(parseStory, text));
    before.push(sample(referenceParseStory, text));
  }
  return [median(now), median(before)];
}

for (const [name, text] of Object.entries(shapes)) {
  const current = parseStory(text, "Story/bench.pxstory");
  const reference = referenceParseStory(text, "Story/bench.pxstory");
  if (!isDeepStrictEqual(current.nodes, reference.nodes) ||
      !isDeepStrictEqual(current.diagnostics, reference.diagnostics))
    throw new Error(`${name}: parseStory and the reference parser disagree`);
  for (let run = 0; run < 5; run += 1) { sample(parseStory, text); sample(referenceParseStory, text); }
  const [now, before] = time(text);
  console.log(`${name}: ${(Buffer.byteLength(text) / 1048576).toFixed(2)} MiB, ` +
    `${current.nodes.length} nodes, parseStory ${now.toFixed(1)} ms, ` +
    `reference ${before.toFixed(1)} ms (${((now / before - 1) * 100).toFixed(1)}%)`);
}
