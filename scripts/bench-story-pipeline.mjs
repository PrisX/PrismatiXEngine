#!/usr/bin/env node
// Times the authoring half of the story pipeline on one project, as
// `prismatix build` runs it: parseStory over every scene, the whole project
// compile (cold, without the Story compilation cache) and the serialized
// Runtime IR and source map sizes. Build the packages first (pnpm -r build).
//
//   node scripts/bench-story-pipeline.mjs <project> [--runs 3]
//
// Projects: scripts/make-story-bench-project.mjs makes a 100k-line one.

import {readFileSync} from "node:fs";
import path from "node:path";
import {pathToFileURL} from "node:url";

const argv = process.argv.slice(2);
const project = argv.find((value, at) => !value.startsWith("--") && !argv[at - 1]?.startsWith("--"));
if (!project) {
  console.error("usage: node scripts/bench-story-pipeline.mjs <project> [--runs 3]");
  process.exit(1);
}
const runsAt = argv.indexOf("--runs");
const runs = runsAt >= 0 ? Number(argv[runsAt + 1]) : 3;
const root = path.resolve(import.meta.dirname, "..");
const load = (relative) => import(pathToFileURL(path.join(root, relative)).href);
const sdk = await load("packages/authoring-sdk/dist/src/index.js");
const {loadProject, compileLoaded} = await load("packages/cli/dist/src/project/load.js");

const median = (values) => [...values].sort((a, b) => a - b)[Math.floor(values.length / 2)];
const time = (work) => {
  const start = process.hrtime.bigint();
  const value = work();
  return [Number(process.hrtime.bigint() - start) / 1e6, value];
};

const loaded = await loadProject(path.resolve(project));
const index = JSON.parse(readFileSync(path.join(loaded.root, loaded.project.storyIndex), "utf8"));
const locale = loaded.project.defaultLocale;
const scenes = index.scenes.map((scene) => [scene.sources[locale],
  readFileSync(path.join(loaded.root, scene.sources[locale]), "utf8")]);
const storyBytes = scenes.reduce((sum, [, text]) => sum + Buffer.byteLength(text), 0);
let lines = 0;
for (const [, text] of scenes) lines += text.split("\n").length;

const parse = [];
for (let run = 0; run < runs + 1; run += 1) {
  const [ms] = time(() => { for (const [file, text] of scenes) sdk.parseStory(text, file); });
  if (run > 0) parse.push(ms);
}
const compile = [];
let artifact;
for (let run = 0; run < runs; run += 1) {
  const start = process.hrtime.bigint();
  const compiled = await compileLoaded(loaded);
  compile.push(Number(process.hrtime.bigint() - start) / 1e6);
  if (!compiled.valid) throw new Error(JSON.stringify(compiled.diagnostics.slice(0, 3)));
  artifact = compiled.artifact;
}
const size = (file) => {
  const value = artifact.binaryFiles?.[file] ?? artifact.files[file];
  return typeof value === "string" ? Buffer.byteLength(value) : value.byteLength;
};
const mib = (bytes) => `${(bytes / 1048576).toFixed(2)} MiB`;
console.log(`project: ${scenes.length} scenes, ${lines} lines, ${mib(storyBytes)} of Story, ` +
  `${artifact.runtimeIr.operations.length} operations`);
console.log(`parseStory (all scenes): ${median(parse).toFixed(0)} ms`);
console.log(`compile (project, cold, includes UI and resources): ${median(compile).toFixed(0)} ms`);
console.log(`Runtime/main.pxir: ${mib(size(artifact.runtimeIrPath))}`);
console.log(`Runtime/main.pxmap: ${mib(size(artifact.sourceMapPath))}`);
console.log(`heap after: ${mib(process.memoryUsage().heapUsed)}, rss ${mib(process.memoryUsage().rss)}`);
