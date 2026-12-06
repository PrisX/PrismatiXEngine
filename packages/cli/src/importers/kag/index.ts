import {readFile} from "node:fs/promises";
import {join, relative, sep} from "node:path";

import type {StoryAssetRoots} from "@prisx/prismatix-authoring-sdk";

import {ImportSourceError} from "../foreign/errors.js";
import {VariableTable} from "../foreign/expression.js";
import {isDirectory, listTree, ProjectMedia, publishScenes, readJsonObject, sceneId, updateManifest,
  writeCharacters, type ForeignCharacter} from "../foreign/project.js";
import {Counter, ImportReport} from "../foreign/report.js";
import {decodeScript, EncodingError, encodingName} from "../foreign/text-decode.js";
import {ImportFailure, writeIfChanged} from "../publish.js";
import {resolvePath as resolve} from "../../cli/io.js";
import {kagImportConfigFile, loadKagImportConfig} from "./config.js";
import {KagConverter, kagVariableRenames, type KagContext, type KagSpeakers} from "./converter.js";
import {kagFlow, kagLabels, type KagFile} from "./flow.js";
import {KagMedia} from "./media.js";
import {KagSyntaxError, parseKag, where, type KagMacro} from "./parser.js";

export interface KagImportOptions {
  /** The game's data folder (extracted): scenario/*.ks, bgimage/, fgimage/, bgm/, ... */
  readonly data: string;
  readonly project: string;
  /** Defaults to `<project>/kag-import.json` when that file exists. */
  readonly config?: string;
  /** Overrides the detected (and configured) script encoding. */
  readonly encoding?: string;
  readonly log?: (message: string) => void;
}

export interface KagImportSummary {
  readonly scenes: number;
  readonly dialogue: number;
  readonly narration: number;
  readonly choices: number;
  readonly characters: number;
  readonly macros: number;
  readonly encodings: Readonly<Record<string, number>>;
  readonly approximated: number;
  readonly untranslated: number;
  readonly unsupported: number;
  readonly missingAssets: number;
  readonly assetsToConvert: number;
  readonly copiedAssets: number;
  readonly storyFiles: number;
  readonly storyFilesWritten: number;
  readonly regeneratedIdentities: readonly string[];
  readonly report: string;
}

/** `scWidth`/`scHeight` from the game's Config.tjs, when it has them. */
async function configuredScreen(data: string, files: readonly string[]): Promise<[number, number] | undefined> {
  const config = files.find((path) => /(?:^|\/)config\.tjs$/iu.test(path));
  if (config === undefined) return undefined;
  const text = decodeScript(await readFile(join(data, ...config.split("/")))).text;
  const value = (name: string) => {
    const match = new RegExp(`^\\s*;?\\s*${name}\\s*=\\s*(\\d+)`, "mu").exec(text);
    return match === null ? undefined : Number(match[1]);
  };
  const width = value("scWidth"), height = value("scHeight");
  return width !== undefined && height !== undefined ? [width, height] : undefined;
}

/** `prismatix import kag`: KiriKiri KAG3 scenarios and their media become Story scenes. */
export async function importKag(options: KagImportOptions): Promise<KagImportSummary> {
  const data = resolve(options.data);
  const project = resolve(options.project);
  if (!await isDirectory(data)) throw new ImportFailure(`${data} is not a folder; pass the game's extracted data folder`);
  const manifest = await readJsonObject(join(project, "prismatix.json"), `${project}/prismatix.json`);
  const config = await loadKagImportConfig(options.config !== undefined ? resolve(options.config)
    : join(project, kagImportConfigFile), options.config !== undefined);
  let encoding: string | undefined;
  try { encoding = options.encoding ?? config.encoding; if (encoding !== undefined && encoding !== "auto") encodingName(encoding); }
  catch (error) { if (error instanceof EncodingError) throw new ImportFailure(error.message); throw error; }
  const locale = config.locale ?? (typeof manifest.defaultLocale === "string" ? manifest.defaultLocale : "ja-JP");

  // Links in the source game are not followed; the report lists them.
  const links: string[] = [];
  const all = await listTree(data, "", links);
  const scripts = all.filter((path) => /\.ks$/iu.test(path));
  if (scripts.length === 0) throw new ImportFailure(`${data} holds no .ks scenarios; pass the extracted data folder`);
  const encodings = new Counter();
  const files: KagFile[] = [];
  const macros = new Map<string, KagMacro>();
  const report = new ImportReport("kag");
  const scenes = new Set<string>();
  for (const path of scripts) {
    const decoded = decodeScript(await readFile(join(data, ...path.split("/"))), encoding);
    encodings.bump(decoded.encoding);
    let parsed;
    try { parsed = parseKag(decoded.text, path); }
    catch (error) {
      if (error instanceof KagSyntaxError) throw new ImportSourceError("KAG", error.message);
      throw error;
    }
    for (const macro of parsed.macros) {
      const earlier = macros.get(macro.name);
      if (earlier !== undefined)
        report.approximate("macro.redefined", "a macro defined twice uses the later definition everywhere", where(macro.at));
      macros.set(macro.name, macro);
    }
    let scene = sceneId(path.replace(/^(?:.*\/)?scenario\//iu, ""));
    for (let suffix = 2; scenes.has(scene.toLowerCase()); suffix += 1) scene = `${sceneId(path)}-${suffix}`;
    scenes.add(scene.toLowerCase());
    files.push({path, scene, tokens: parsed.tokens});
  }
  const byName = new Map<string, KagFile>();
  for (const file of files) {
    byName.set(file.path.toLowerCase(), file);
    const base = file.path.slice(file.path.lastIndexOf("/") + 1).toLowerCase();
    if (!byName.has(base)) byName.set(base, file);
  }
  const labels = new Map(files.map((file) => [file.scene, kagLabels(file, report)]));
  // Which labels Story runs as subroutines: called ones, and those they jump on to.
  const flow = kagFlow(files, byName, labels, macros);
  const screen = config.screen ?? await configuredScreen(data, all) ??
    [typeof (manifest.resolution as {width?: unknown})?.width === "number" ? (manifest.resolution as {width: number}).width : 800,
      typeof (manifest.resolution as {height?: unknown})?.height === "number" ? (manifest.resolution as {height: number}).height : 600];
  const projectMedia = new ProjectMedia(project, data);
  const media = new KagMedia(data, all.filter((path) => !/\.(?:ks|tjs)$/iu.test(path)), config.assets, projectMedia);
  let table = new VariableTable();
  const speakers: KagSpeakers = {aliases: new Map(), names: new Map(), expressions: new Map()};
  for (const [name, alias] of config.speakers) { speakers.aliases.set(name, alias); speakers.names.set(alias, name); }
  const spellings = new Map<string, Map<string, string>>();
  let renames = new Map<string, string>();
  const context = (collecting: boolean, into: ImportReport): KagContext => ({config, report: into, table, media,
    files: byName, labels, macros, screen, speakers, collecting, spellings, renames, flow});

  // First pass: variable types and the media to copy. Its lines are discarded.
  const first = new KagConverter(context(true, new ImportReport("kag")));
  for (const file of files) await first.convert(file);
  // Two KAG names read as one Story variable: rename one and learn the types again.
  renames = kagVariableRenames(spellings, report);
  if (renames.size > 0) {
    table = new VariableTable();
    const again = new KagConverter(context(true, new ImportReport("kag")));
    for (const file of files) await again.convert(file);
  }
  table.freeze();
  await media.copyAll();
  for (const link of [...links, ...projectMedia.skippedLinks])
    report.approximate("source.link", "a link in the source game is not followed: copy the file it points to into the game folder if it belongs to the game", link);
  const storyAssets = await projectMedia.finish(manifest.storyAssets as StoryAssetRoots | undefined);

  const converter = new KagConverter(context(false, report));
  const converted = [];
  for (const file of files) {
    const body = await converter.convert(file);
    const declarations = [...converter.used].sort().map((name) => table.declaration(name));
    converted.push({id: file.scene, title: file.path, bodies: new Map([[locale, [body[0]!, ...declarations, ...body.slice(1)]]])});
  }

  const characters: ForeignCharacter[] = [...speakers.names].map(([alias, displayName]) => ({alias, displayName,
    expressions: [...speakers.expressions.get(alias) ?? []].sort((left, right) => left[0] < right[0] ? -1 : 1)
      .map(([expression, path]) => ({name: expression, aliases: [expression], assetPath: media.projectPath(path)}))}));
  const entries = await writeCharacters(project, config.characters, characters);
  await updateManifest(project, manifest, {characters: entries, storyAssets, locales: [locale]});

  const entryScene = config.entryScene ?? files.find((file) => /(?:^|\/)first\.ks$/iu.test(file.path))?.scene ?? files[0]!.scene;
  const published = await publishScenes(project, manifest, {locales: [locale], chapter: config.chapter,
    scenes: converted, entryScene, ...(config.storyId === undefined ? {} : {storyId: config.storyId})});

  const reportPath = join(project, ...config.report.split("/"));
  await writeIfChanged(reportPath, `${JSON.stringify(report.toJson({
    source: relative(project, data).split(sep).join("/") || ".", sourceScripts: files.length, importedScenes: converted.length,
    encodings: encodings.ordered(), screen, macros: macros.size,
    characters: entries.map((entry) => ({alias: entry.alias, displayName: entry.displayName})),
    variables: table.names().map((name) => ({name, type: table.type(name), scope: table.scope(name)})),
  }), null, 2)}\n`);
  return {scenes: converted.length, dialogue: report.converted.get("dialogue") ?? 0,
    narration: report.converted.get("narration") ?? 0, choices: report.converted.get("choice") ?? 0,
    characters: entries.length, macros: macros.size, encodings: encodings.ordered(),
    approximated: report.approximatedTotal, untranslated: report.untranslatedTotal, unsupported: report.unsupportedTotal,
    missingAssets: report.missingTotal, assetsToConvert: report.unreadableTotal, copiedAssets: projectMedia.copied,
    storyFiles: published.files, storyFilesWritten: published.written, regeneratedIdentities: published.regenerated,
    report: relative(project, reportPath).split(sep).join("/")};
}

/** The summary lines `prismatix import kag` prints. */
export function kagSummaryLines(summary: KagImportSummary): string[] {
  return [
    `Imported ${summary.scenes} scenarios: ${summary.dialogue} spoken and ${summary.narration} narrated lines, ` +
      `${summary.choices} choices, ${summary.characters} characters; ${summary.macros} macros expanded.`,
    `Encodings: ${Object.entries(summary.encodings).map(([name, count]) => `${name} ${count}`).join(", ")}. ` +
      `Copied ${summary.copiedAssets} media files.`,
    `Story: ${summary.storyFilesWritten} of ${summary.storyFiles} files changed.`,
    ...(summary.regeneratedIdentities.length > 0 ? [`Re-identified (saves inside may not resume): ${
      summary.regeneratedIdentities.slice(0, 10).join(", ")}${summary.regeneratedIdentities.length > 10 ? ", ..." : ""}`] : []),
    `${summary.approximated} approximated, ${summary.untranslated} untranslated blocks and ${summary.unsupported} unsupported ` +
      `tags stay marked in the Story; ${summary.missingAssets} missing and ${summary.assetsToConvert} unreadable media files. ` +
      `See ${summary.report}.`,
  ];
}
