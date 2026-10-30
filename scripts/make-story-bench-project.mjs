#!/usr/bin/env node
// Builds a large synthetic Story project from Samples/Starter for measuring
// the story pipeline (parseStory, compile, Runtime IR size, Player load):
// scenes in a story index, mostly dialogue with unique text (as a real
// script has), plus regular backgrounds, character changes, variables,
// conditions, choices and cross-scene jumps.
//
//   node scripts/make-story-bench-project.mjs <out-dir> [--dialogue 100000] [--scenes 250]
//
// The output is deterministic. Build the SDK first (pnpm -r build): every
// third scene keeps its save identities in a sidecar written with it.

import {cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from "node:fs";
import path from "node:path";
import {pathToFileURL} from "node:url";

const argv = process.argv.slice(2);
const option = (name, fallback) => {
  const at = argv.indexOf(`--${name}`);
  return at >= 0 ? Number(argv[at + 1]) : fallback;
};
const out = argv.find((value, at) => !value.startsWith("--") && !argv[at - 1]?.startsWith("--"));
if (!out) {
  console.error("usage: node scripts/make-story-bench-project.mjs <out-dir> [--dialogue 100000] [--scenes 250]");
  process.exit(1);
}
const dialogueTotal = option("dialogue", 100_000);
const sceneCount = option("scenes", 250);
const perScene = Math.ceil(dialogueTotal / sceneCount);
const root = path.resolve(import.meta.dirname, "..");
const sdk = await import(pathToFileURL(path.join(root, "packages", "authoring-sdk", "dist", "src", "index.js")).href);

rmSync(out, {recursive: true, force: true});
const skip = new Set(["node_modules", ".prismatix", "dist", ".git"]);
cpSync(path.join(root, "Samples", "Starter"), out, {recursive: true, filter: (source) => !skip.has(path.basename(source))});
// Without the pinned CLI, this engine's CLI builds it.
const packageFile = path.join(out, "package.json");
if (existsSync(packageFile)) {
  const pkg = JSON.parse(readFileSync(packageFile, "utf8"));
  delete pkg.devDependencies;
  writeFileSync(packageFile, `${JSON.stringify(pkg, null, 2)}\n`);
}
rmSync(path.join(out, "package-lock.json"), {force: true});
const manifestFile = path.join(out, "prismatix.json");
const manifest = JSON.parse(readFileSync(manifestFile, "utf8"));
const locale = manifest.defaultLocale ?? "zh-TW";

// Unique lines from a small vocabulary: a real script repeats words, not lines.
const subjects = ["白音", "小春", "我", "你", "老師", "那隻貓", "風", "雨", "街燈", "海"];
const verbs = ["看著", "想起", "走過", "等待", "聽見", "記得", "畫下", "找到", "忘了", "說起"];
const objects = ["窗外的天空", "遠方的燈塔", "放學後的教室", "第一顆星", "舊車站", "那封信",
  "夏天的祭典", "坡道上的花", "午後的雨", "沒寫完的故事"];
const tails = ["。", "……", "！", "？", "，然後笑了。", "，心裡有點不安。", "，像是很久以前的事。"];
function line(n) {
  let value = n * 2_654_435_761 >>> 0;
  const pick = (list) => {
    const item = list[value % list.length];
    value = Math.floor(value / list.length) + n;
    return item;
  };
  return `${pick(subjects)}${pick(verbs)}${pick(objects)}${pick(tails)}（${n}）`;
}

const sceneId = (n) => `s${String(n).padStart(3, "0")}`;
const speakers = [["shirone", "白音"], ["koharu", "小春"]];
const faces = ["normal", "default"];
const places = ["left", "right", "center"];
let lineNumber = 0;

function scene(n) {
  const lines = [];
  if (n % 3 === 0) lines.push("; @prismatix-ids");
  lines.push(`; Scene ${n} (generated for benchmarks)`, "[var affection=0]", `[var ${sceneId(n)}_seen=false]`, "*start",
    "[bg street duration=1s]");
  let part = 0;
  for (let k = 0; k < perScene; k += 1) {
    const text = line(lineNumber++);
    if (k % 80 === 0 && k > 0) lines.push("", `*part${++part}`);
    if (k % 25 === 0) {
      const [id] = speakers[k % 2];
      lines.push(`[show ${id} ${faces[(k / 25) % 2]} ${places[k % 3]}]`);
    }
    if (k % 100 === 50) lines.push(`[set ${sceneId(n)}_seen=true]`, `[set affection=${k % 7}]`);
    if (k % 120 === 60) lines.push("[bg street duration=500ms]");
    if (k % 150 === 75) {
      lines.push("[if affection > 2]", text, "[else]", line(lineNumber++), "[endif]");
      continue;
    }
    if (k % 160 === 100 && part > 0) {
      lines.push("[choice]", `- ${line(lineNumber++).slice(0, 8)} -> part${part}`,
        `- 下一幕 -> scene=${sceneId((n + 1) % sceneCount)}`, "[endchoice]");
    }
    // Two in three lines spoken, the rest narration.
    if (k % 3 === 2) lines.push(text);
    else lines.push(`@${speakers[k % 2][1]} ${text}`);
  }
  lines.push("", "*finish", n === sceneCount - 1 ? "[end]" : "[jump scene=next]", "");
  return lines.join("\n");
}

const storyDir = path.join(out, "Story", locale);
mkdirSync(storyDir, {recursive: true});
const scenes = [];
for (let n = 0; n < sceneCount; n += 1) {
  const source = scene(n);
  const relative = `Story/${locale}/${sceneId(n)}.pxstory`;
  const file = path.join(out, relative);
  writeFileSync(file, source);
  if (sdk.storyRequiresIdentityMap(source)) {
    const synced = sdk.synchronizeStoryIdentityMap(source,
      {entries: [], format: "PrismatiXStoryIdentityMap", schemaRevision: 1}, {path: relative, renew: true});
    if (!synced.valid) throw new Error(`${sceneId(n)}: ${JSON.stringify(synced.diagnostics.slice(0, 3))}`);
    writeFileSync(`${file}.pxids.json`, sdk.serializeStoryIdentityMap(synced.map));
  }
  scenes.push({id: sceneId(n), title: `Scene ${n}`, sources: {[locale]: relative}});
}
const chapters = [];
for (let c = 0; c * 10 < sceneCount; c += 1)
  chapters.push({id: `chapter-${c + 1}`, title: `Chapter ${c + 1}`,
    scenes: scenes.slice(c * 10, c * 10 + 10).map((item) => item.id)});
writeFileSync(path.join(out, "Story", "story.pxindex"), `${JSON.stringify({
  format: "PrismatiXStoryIndex", schemaRevision: 1, id: "bench-main", entryScene: scenes[0].id, chapters, scenes,
}, null, 2)}\n`);
for (const name of ["main.pxstory", "main.pxstory.pxids.json"])
  if (existsSync(path.join(out, "Story", name))) rmSync(path.join(out, "Story", name));
manifest.storyIndex = "Story/story.pxindex";
writeFileSync(manifestFile, `${JSON.stringify(manifest, null, 2)}\n`);
console.log(`${out}: ${sceneCount} scenes, ${lineNumber} dialogue and narration lines`);
