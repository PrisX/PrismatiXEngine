#!/usr/bin/env node
// The official extension packs (extensions/official/<name>/, published as
// prisx/<name>): packs each one with this checkout's CLI, installs the
// package into a new Starter project the way `prismatix extension add`
// does, puts in the pack's sample (sample/: Story, Content, and the
// settings its guide asks for in sample/prismatix.json) and validates it. With --player <PrismatiXPlayerQA> it also builds the sample and plays
// the pack's journeys (sample/tests/journeys) in the QA Player, keeping
// their screenshots.
//
//   node scripts/official-extensions.mjs [name...] [--output <dir>] [--player <exe> --packager <exe>]
//
// The .pxext files go to <output>/ (default out/official-extensions), and
// with them entries/<name>.json for an index built by scripts/extension-index.mjs.
//
// The packs move to a repository of their own and build there against the
// published packages only. So before anything runs, every source of a pack
// (scripts, screens, journeys) is checked to import nothing but the entry
// points the public packages export (`exports` in their package.json) and
// files inside the pack, and no path it names may leave the pack. The pack is
// then copied out of this tree and built where only those packages are
// installed (linked), whose `exports` the bundler and TypeScript enforce.
import {spawnSync} from "node:child_process";
import {cp, mkdir, mkdtemp, readdir, readFile, rm, symlink, writeFile} from "node:fs/promises";
import {existsSync} from "node:fs";
import {tmpdir} from "node:os";
import {basename, dirname, join, relative, resolve, sep} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const repository = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const official = join(repository, "extensions", "official");
const cli = join(repository, "packages", "cli", "dist", "src", "cli.js");

const args = process.argv.slice(2);
const option = (name) => {
  const index = args.indexOf(`--${name}`);
  if (index < 0) return undefined;
  const value = args[index + 1];
  args.splice(index, 2);
  return value;
};
const output = resolve(option("output") ?? join(repository, "out", "official-extensions"));
// Absolute: the CLI runs them from inside the game's folder.
const absolute = (value) => value === undefined ? undefined : resolve(value);
const player = absolute(option("player"));
const packager = absolute(option("packager"));
const keep = args.includes("--keep") ? (args.splice(args.indexOf("--keep"), 1), true) : false;
const names = args.length > 0 ? args : (await readdir(official, {withFileTypes: true}))
  .filter((entry) => entry.isDirectory()).map((entry) => entry.name).sort();

function run(cwd, cliArgs, {allowFailure = false} = {}) {
  const result = spawnSync(process.execPath, [cli, ...cliArgs], {cwd, encoding: "utf8", windowsHide: true,
    maxBuffer: 64 * 1024 * 1024});
  if (result.status !== 0 && !allowFailure)
    throw new Error(`prismatix ${cliArgs.join(" ")} exited with ${result.status}\n${result.stdout}\n${result.stderr}`);
  return result;
}

async function linkTools(project) {
  await mkdir(join(project, "node_modules", "@prisx"), {recursive: true});
  for (const [name, path] of [["cli", "packages/cli"], ["authoring-sdk", "packages/authoring-sdk"], ["runtime", "runtime-sdk"]])
    await symlink(join(repository, path), join(project, "node_modules", "@prisx", `prismatix-${name}`), "junction");
}

/** A Starter project with this checkout's tools linked in (never installed). */
async function starter(folder, name) {
  const {createStarter} = await import(pathToFileURL(join(repository, "packages/cli/dist/src/starter.js")).href);
  await createStarter(folder, {name, id: name.toLowerCase().replace(/[^a-z0-9]+/gu, "-"), toolSource: "checkout",
    install: linkTools});
}

// Junctions into this checkout: unlink them before removing a project, so
// removing it can never reach the packages they point at.
async function removeProject(folder) {
  await rm(join(folder, "node_modules", "@prisx"), {recursive: false, force: true}).catch(() => undefined);
  for (const name of ["cli", "authoring-sdk", "runtime"])
    await rm(join(folder, "node_modules", "@prisx", `prismatix-${name}`), {force: true}).catch(() => undefined);
  await rm(folder, {recursive: true, force: true, maxRetries: 10, retryDelay: 100});
}

/** The import specifiers a pack may use: each public package's exported entry points. */
async function publicEntryPoints() {
  const allowed = new Set();
  for (const folder of ["runtime-sdk", "packages/authoring-sdk", "packages/cli"]) {
    const manifest = JSON.parse(await readFile(join(repository, folder, "package.json"), "utf8"));
    for (const key of Object.keys(manifest.exports ?? {}))
      if (key !== "./package.json") allowed.add(key === "." ? manifest.name : `${manifest.name}/${key.slice(2)}`);
  }
  return allowed;
}

/**
 * What would stop the pack building outside this repository: an import of
 * anything but a public entry point or a file of the pack, or a relative
 * path (in a source or a manifest) that leaves the pack.
 */
async function isolationProblems(source, allowed) {
  const problems = [];
  const inside = (from, path) => {
    const target = resolve(dirname(from), path);
    return target === source || target.startsWith(`${source}${sep}`);
  };
  const visit = async (folder) => {
    for (const entry of await readdir(folder, {withFileTypes: true})) {
      const path = join(folder, entry.name);
      const shown = relative(source, path).split(sep).join("/");
      if (entry.isDirectory()) { if (entry.name !== "node_modules") await visit(path); continue; }
      if (!/\.(?:[cm]?[jt]sx?|json|pxextension)$/u.test(entry.name)) continue;
      const text = await readFile(path, "utf8");
      if (/\.(?:[cm]?[jt]sx?)$/u.test(entry.name)) {
        for (const match of text.matchAll(/(?:\bfrom\s*|\bimport\s*\(\s*|\bimport\s+|\brequire\s*\(\s*)["']([^"']+)["']/gu)) {
          const specifier = match[1];
          if (specifier.startsWith(".")) {
            if (!inside(path, specifier)) problems.push(`${shown}: imports ${specifier}, outside the pack`);
          } else if (!allowed.has(specifier) && !specifier.startsWith("node:"))
            problems.push(`${shown}: imports ${specifier}, not an entry point of a public package`);
          else if (specifier.startsWith("node:") && !shown.startsWith("sample/tests/"))
            problems.push(`${shown}: imports ${specifier}; the game side runs in the sandbox`);
        }
      }
      // A path into the engine's tree (../../packages, ../../runtime-sdk) or
      // an absolute one, in a source or a manifest.
      for (const match of text.matchAll(/["'`]((?:\.\.\/)+[^"'`\s]*|[A-Za-z]:[\\/][^"'`\s]*|\/(?:Users|home|tmp)\/[^"'`\s]*)["'`]/gu))
        if (/^[A-Za-z]:|^\//u.test(match[1]) || !inside(path, match[1]))
          problems.push(`${shown}: names ${match[1]}, outside the pack`);
    }
  };
  await visit(source);
  return problems;
}

await mkdir(join(output, "entries"), {recursive: true});
const allowedImports = await publicEntryPoints();
const blocked = [];
for (const name of names) {
  const problems = await isolationProblems(join(official, name), allowedImports);
  blocked.push(...problems.map((problem) => `${name}/${problem}`));
}
if (blocked.length > 0)
  throw new Error(`official packs that would not build outside this repository:\n  ${blocked.join("\n  ")}`);
const results = [];
for (const name of names) {
  const source = join(official, name);
  // A folder without a manifest is an authoring tool's sample (PSD
  // import): nothing to pack or install, its sample/import.json says what
  // to run in the game before it is validated and played.
  const manifestFile = join(source, `${name}.pxextension`);
  const tool = !existsSync(manifestFile);
  const manifest = tool ? undefined : JSON.parse(await readFile(manifestFile, "utf8"));
  const work = await mkdtemp(join(tmpdir(), `prismatix-official-${name}-`));
  try {
    // 1. Pack: the pack's folder as a project's own extension.
    let file;
    if (!tool) {
    const authoring = join(work, "authoring");
    await starter(authoring, `${name} authoring`);
    const folder = join(authoring, "Content", "Extensions", name);
    await cp(source, folder, {recursive: true, filter: (path) => !path.includes(`${name}${"\\"}sample`) &&
      !path.includes(`${name}/sample`)});
    const projectFile = join(authoring, "prismatix.json");
    const project = JSON.parse(await readFile(projectFile, "utf8"));
    project.extensions = [...project.extensions ?? [], `Content/Extensions/${name}/${name}.pxextension`];
    await writeFile(projectFile, `${JSON.stringify(project, null, 2)}\n`);
    run(authoring, ["extension", "types", name]);
    const packed = run(authoring, ["extension", "pack", name, "--owner", "prisx", "--output", output, "--json"]);
    const packResult = JSON.parse(packed.stdout.trim().split("\n").at(-1));
    file = packResult.file ?? packResult.path ?? join(output, `prisx-${name}-${manifest.version}.pxext`);
    await writeFile(join(output, "entries", `${name}.json`), `${JSON.stringify({id: `prisx/${name}`,
      versions: [{url: `../prisx-${name}-${manifest.version}.pxext`}]}, null, 2)}\n`);
    }

    // 2. Install into a fresh Starter, add the sample, validate.
    const game = join(work, "game");
    await starter(game, `${name} sample`);
    if (!tool) run(game, ["extension", "add", file, "--yes", "--json"]);
    // The sample plays in the four editor languages' scripts: zh-TW, ja, en.
    const gameManifestPath = join(game, "prismatix.json");
    const gameManifest = JSON.parse(await readFile(gameManifestPath, "utf8"));
    gameManifest.supportedLocales = ["zh-TW", "ja", "en"];
    await writeFile(gameManifestPath, `${JSON.stringify(gameManifest, null, 2)}\n`);
    const base = JSON.parse(await readFile(join(game, "Content", "Localization", "zh-TW.json"), "utf8"));
    for (const locale of ["ja", "en"])
      await writeFile(join(game, "Content", "Localization", `${locale}.json`),
        `${JSON.stringify({...base, locale, fontChain: []}, null, 2)}\n`);
    run(game, ["add", "fonts", "--project", "."]);
    const indexPath = join(game, "Story", "story.pxindex");
    if (!existsSync(indexPath))
      await writeFile(indexPath, `${JSON.stringify({format: "PrismatiXStoryIndex", schemaRevision: 1, id: gameManifest.id ?? "sample",
        entryScene: "main", chapters: [{id: "main", title: "Main", scenes: ["main"]}],
        scenes: [{id: "main", sources: {"zh-TW": "Story/main.pxstory"}}]}, null, 2)}\n`);
    {
      // One Story for every language: the sample shows the screens' words change.
      const index = JSON.parse(await readFile(indexPath, "utf8"));
      for (const scene of index.scenes ?? []) {
        const source = scene.sources?.["zh-TW"] ?? Object.values(scene.sources ?? {})[0];
        scene.sources = {...scene.sources, ja: scene.sources?.ja ?? source, en: scene.sources?.en ?? source};
      }
      await writeFile(indexPath, `${JSON.stringify(index, null, 2)}\n`);
    }
    const sample = join(source, "sample");
    if (existsSync(sample)) {
      for (const entry of await readdir(sample, {withFileTypes: true}))
        if (entry.isDirectory()) await cp(join(sample, entry.name), join(game, entry.name), {recursive: true, force: true});
      const scenes = (await readdir(join(sample, "Story"))).filter((file) => file.endsWith(".pxstory"));
      // The sample's scene is the Story the game starts with.
      const first = scenes[0];
      if (first !== undefined) {
        const text = await readFile(join(game, "Story", first), "utf8");
        await rm(join(game, "Story", first));
        await rm(join(game, "Story", "main.pxstory.pxids.json"), {force: true});
        await writeFile(join(game, "Story", "main.pxstory"), text);
      }
      // sample/prismatix.json: what the pack's guide tells a game to add to
      // its own prismatix.json (resourceIncludes, ...), merged in.
      const patchPath = join(sample, "prismatix.json");
      if (existsSync(patchPath)) {
        const patch = JSON.parse(await readFile(patchPath, "utf8"));
        const merged = JSON.parse(await readFile(gameManifestPath, "utf8"));
        for (const [key, value] of Object.entries(patch)) {
          if (Array.isArray(value)) merged[key] = [...new Set([...(merged[key] ?? []), ...value])];
          else if (value !== null && typeof value === "object") merged[key] = {...merged[key] ?? {}, ...value};
          else merged[key] = value;
        }
        await writeFile(gameManifestPath, `${JSON.stringify(merged, null, 2)}\n`);
      }
      // sample/import.json: CLI commands to run in the game (an import).
      const steps = join(sample, "import.json");
      if (existsSync(steps))
        for (const step of JSON.parse(await readFile(steps, "utf8"))) run(game, step);
      run(game, ["ids", ".", "--write", "--json"]);
    }
    const validated = run(game, ["validate", ".", "--json"], {allowFailure: true});
    if (validated.status !== 0) throw new Error(`validate failed for ${name}:\n${validated.stdout}\n${validated.stderr}`);

    // 3. Optionally: build with the QA Player and play the sample's journeys.
    let played;
    if (player !== undefined) {
      const qa = join(work, "qa");
      run(game, ["build", ".", "--player", player, ...(packager ? ["--packager", packager] : []), "--output", qa, "--no-transcode"]);
      const shots = join(output, "frames", name);
      await mkdir(shots, {recursive: true});
      const tested = run(game, ["test", "--project", ".", "--package", qa, "--output", shots, "--json"], {allowFailure: true});
      played = JSON.parse(tested.stdout);
      if (tested.status !== 0) throw new Error(`the ${name} journeys failed:\n${tested.stdout}\n${tested.stderr}`);
    }
    results.push({name, ...(file === undefined ? {tool: true} : {file: basename(file)}), validated: true, ...(played === undefined ? {} : {played: played.ok})});
  } finally {
    if (!keep) for (const project of ["authoring", "game"]) await removeProject(join(work, project));
    if (!keep) await rm(work, {recursive: true, force: true});
  }
}
process.stdout.write(`${JSON.stringify({ok: true, output, packs: results}, null, 2)}\n`);
