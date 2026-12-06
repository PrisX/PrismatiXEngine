import {readFile} from "node:fs/promises";
import {join, relative, sep} from "node:path";

import type {StoryAssetRoots} from "@prisx/prismatix-authoring-sdk";

import {ImportSourceError} from "../foreign/errors.js";
import {storyNameOf, VariableTable} from "../foreign/expression.js";
import {storyColor} from "../foreign/prose.js";
import {isDirectory, listTree, ProjectMedia, publishScenes, readJsonObject, sceneId, updateManifest,
  writeCharacters, type ForeignCharacter, type ForeignScene} from "../foreign/project.js";
import {ImportReport} from "../foreign/report.js";
import {decodeScript} from "../foreign/text-decode.js";
import {ImportFailure, writeIfChanged} from "../publish.js";
import {resolvePath as resolve} from "../../cli/io.js";
import {loadRenpyImportConfig, renpyImportConfigFile} from "./config.js";
import {RenpyConverter, reportNone, type RenpyContext, type RenpyFile, type RenpyTranslation, type StoryCharacter} from "./converter.js";
import {renpyFlow} from "./flow.js";
import {RenpyFacts, reportSameVariable, storyLabelNames, type LabelDefinition} from "./labels.js";
import {callExpression, pythonLiteral, parseRpy, RpySyntaxError, type RpyNode} from "./parser.js";
import {parseCharacter, parseImage, parseLayeredImage, RenpyMedia, type LayeredImage, type RenpyCharacter,
  type RenpyImage} from "./project.js";

export interface RenpyImportOptions {
  /** The game/ folder of a Ren'Py project (or the project folder holding it). */
  readonly game: string;
  readonly project: string;
  readonly config?: string;
  readonly log?: (message: string) => void;
}

export interface RenpyImportSummary {
  readonly scenes: number;
  readonly dialogue: number;
  readonly narration: number;
  readonly choices: number;
  readonly characters: number;
  readonly locales: readonly string[];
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

const transitionNames = /^(?:Dissolve|Fade|ImageDissolve|MoveTransition|Pixellate|CropMove|PushMove|AlphaDissolve|ComposeTransition|MultipleTransition)$/u;

function walk(nodes: readonly RpyNode[], visit: (node: RpyNode, parents: readonly RpyNode[]) => void, parents: RpyNode[] = []): void {
  for (const node of nodes) {
    visit(node, parents);
    // Python, screens and translations hold no Ren'Py statements to read.
    if (/^(?:python|init\s+(?:-?\d+\s+)?python|screen|transform|style|translate|layeredimage|image)\b/u.test(node.text)) continue;
    walk(node.children, visit, [...parents, node]);
  }
}

function translationsOf(lang: string, locale: string, files: readonly {path: string; nodes: readonly RpyNode[]}[]): RenpyTranslation {
  const byLocation = new Map<string, RpyNode[]>();
  const byOriginal = new Map<string, RpyNode[]>();
  const strings = new Map<string, string>();
  for (const file of files) for (const node of file.nodes) {
    // Ids hold the label's name, in any script (`公園_5e6f7a8b`).
    const match = /^translate\s+([\p{ID_Continue}]+)\s+([\p{ID_Continue}.]+)\s*:$/u.exec(node.text);
    if (match === null || match[1] !== lang) continue;
    if (match[2] === "strings") {
      let old: string | undefined;
      for (const child of node.children) {
        const pair = /^(old|new)\s+(.+)$/su.exec(child.text);
        const value = pair === null ? undefined : pythonLiteral(pair[2]!);
        if (pair === null || typeof value !== "string") continue;
        if (pair[1] === "old") old = value;
        else if (old !== undefined) { strings.set(old, value); old = undefined; }
      }
      continue;
    }
    if (match[2] === "python" || match[2] === "style") continue;
    const location = [...node.comments].reverse().map((comment) => /^(?:game\/)?(.+\.rpy):(\d+)$/u.exec(comment)).find(Boolean);
    const statements = node.children;
    if (location !== undefined && location !== null) byLocation.set(`${location[1]}:${location[2]}`, statements);
    const original = statements[0]?.comments.at(-1);
    if (original !== undefined) byOriginal.set(original.replace(/\s+/gu, " ").trim(), statements);
  }
  return {locale, byLocation, byOriginal, strings, used: new Set()};
}

/** `prismatix import renpy`: a Ren'Py game's .rpy sources become Story scenes, characters and locales. */
export async function importRenpy(options: RenpyImportOptions): Promise<RenpyImportSummary> {
  let game = resolve(options.game);
  const project = resolve(options.project);
  if (!await isDirectory(game)) throw new ImportFailure(`${game} is not a folder; pass the Ren'Py project's game folder`);
  if (await isDirectory(join(game, "game"))) game = join(game, "game");
  const manifest = await readJsonObject(join(project, "prismatix.json"), `${project}/prismatix.json`);
  const config = await loadRenpyImportConfig(options.config !== undefined ? resolve(options.config)
    : join(project, renpyImportConfigFile), options.config !== undefined);
  const locale = config.locale ?? (typeof manifest.defaultLocale === "string" ? manifest.defaultLocale : "en-US");
  const report = new ImportReport("renpy");

  // Links in the source game are not followed; the report lists them.
  const links: string[] = [];
  const all = await listTree(game, "", links);
  const read = async (path: string) => {
    try { return parseRpy(decodeScript(await readFile(join(game, ...path.split("/")))).text, path); }
    catch (error) { if (error instanceof RpySyntaxError) throw new ImportSourceError("Ren'Py", error.message); throw error; }
  };
  const sources = all.filter((path) => /\.rpy$/iu.test(path) && !/^tl\//iu.test(path));
  if (sources.length === 0) {
    const compiled = all.some((path) => /\.rpyc$|\.rpa$/iu.test(path));
    throw new ImportFailure(`${game} holds no .rpy sources${compiled ? "; only compiled .rpyc or .rpa archives, which the importer does not read" : ""}`);
  }
  const files: RenpyFile[] = [];
  const scenes = new Set<string>();
  for (const path of sources) {
    let scene = sceneId(path);
    for (let suffix = 2; scenes.has(scene.toLowerCase()); suffix += 1) scene = `${sceneId(path)}-${suffix}`;
    scenes.add(scene.toLowerCase());
    files.push({path, scene, nodes: await read(path)});
  }

  const projectMedia = new ProjectMedia(project, game);
  const media = new RenpyMedia(game, all.filter((path) => !/\.(?:rpy|rpyc|rpa|rpym|rpymc)$/iu.test(path)), config.assets, projectMedia);
  const table = new VariableTable();
  const characters = new Map<string, RenpyCharacter>();
  const images = new Map<string, RenpyImage[]>();
  const addImage = (image: RenpyImage) => {
    const list = (images.get(image.tag) ?? []).filter((item) => item.attributes.join(" ") !== image.attributes.join(" "));
    list.push(image);
    images.set(image.tag, list);
  };
  for (const image of media.automaticImages()) addImage(image);
  const layered = new Map<string, LayeredImage>();
  const audio = new Map<string, string>();
  const transitions = new Map<string, string>();
  const labels = new Map<string, string>();
  const firstAt = new Map<string, string>();
  const definitions: LabelDefinition[] = [];
  const spellings = new Map<string, Map<string, string>>();
  const backgrounds = new Set<string>();
  const layeredNodes: RpyNode[] = [];
  for (const file of files) {
    let global = "";
    walk(file.nodes, (node) => {
      const at = `${node.file}:${node.line}`;
      // `menu name:` is a label too: jumps may go to it.
      const labelMatch = /^(label|menu)\s+([\p{ID_Continue}.]+)/u.exec(node.text);
      const label = labelMatch?.[2];
      if (label !== undefined) {
        const name = label.startsWith(".") ? `${global}${label}` : label;
        if (!label.includes(".") && labelMatch![1] === "label") global = label;
        definitions.push({name, scene: file.scene, at});
        if (!labels.has(name)) { labels.set(name, file.scene); firstAt.set(name, at); }
      }
      const scene = /^scene\s+(\w+)/u.exec(node.text)?.[1];
      if (scene !== undefined && scene !== "onlayer") backgrounds.add(scene);
      if (/^image\s/u.test(node.text)) { const image = parseImage(node, media); if (image !== undefined) addImage(image); }
      if (/^layeredimage\s/u.test(node.text)) layeredNodes.push(node);
      const define = /^(define|default)\s+(?:-?\d+\s+)?([\p{ID_Continue}.]+)\s*=\s*(.+)$/su.exec(node.text);
      if (define === null) return;
      const [, kind, name, value] = define as unknown as [string, string, string, string];
      const character = parseCharacter(name, value, at, characters);
      if (character !== undefined) { characters.set(name, character); return; }
      if (name.startsWith("audio.")) {
        const path = pythonLiteral(value);
        if (typeof path === "string") audio.set(name.slice(6), path);
        return;
      }
      const call = callExpression(value);
      if ((call !== undefined && transitionNames.test(call.name)) || transitions.has(value.trim())) { transitions.set(name, value.trim()); return; }
      if (/^(?:config|gui|build|style|preferences|_?renpy|define)\./u.test(name)) { report.ignored(`${kind} ${name.split(".")[0]}.*`, at); return; }
      const literal = pythonLiteral(value);
      const persistent = /^persistent\.([\p{ID_Start}_][\p{ID_Continue}]*)$/u.exec(name);
      if (literal !== undefined && (persistent !== null || /^[\p{ID_Start}_][\p{ID_Continue}]*$/u.test(name))) {
        // The Story spelling the converter reads them by (NFKC: ＨＰ is HP).
        const variable = persistent !== null ? `persistent_${storyNameOf(persistent[1]!)}` : storyNameOf(name);
        if (persistent === null) {
          let spelled = spellings.get(variable);
          if (spelled === undefined) spellings.set(variable, spelled = new Map());
          if (!spelled.has(name)) spelled.set(name, at);
        }
        table.declare(variable, persistent !== null ? "profile" : "session");
        table.setDefault(variable, literal);
        if (literal === null) reportNone(report, at);
        return;
      }
    });
  }
  const imageFile = (name: string) => images.get(name.toLowerCase())?.find((image) => image.attributes.length === 0)?.file;
  for (const node of layeredNodes) {
    const image = parseLayeredImage(node, media, imageFile, (at, what) =>
      report.approximate("layeredimage.part", `a layered image part Story cannot read is left out: ${what}`, at));
    if (image !== undefined) layered.set(image.tag, image);
  }

  const storyCharacters = new Map<string, StoryCharacter>();
  // Which labels Story runs as subroutines, and the game variables a label
  // parameter may not be named after.
  const flow = renpyFlow(files);
  const labelAt = storyLabelNames(definitions, report);
  const facts = new RenpyFacts();
  const globals = new Set(table.names());
  const context = (collecting: boolean, into: ImportReport, translation?: RenpyTranslation): RenpyContext => ({config, report: into,
    table, media, project, characters, images, layered, audio, transitions, labels, firstAt, labelAt, facts, spellings, flow, globals,
    backgrounds, storyCharacters, collecting, ...(translation === undefined ? {} : {translation, translationReport: report})});
  // Which game variables the scripts use, so a label parameter of the same
  // name is renamed (`who` -> `who_`) before the first pass learns its type
  // under the name the Story gives it; and what labels read, go to and
  // return (labels.ts RenpyFacts). Its types are discarded.
  const learnedTypes = new VariableTable();
  const names = new RenpyConverter({...context(true, new ImportReport("renpy")), table: learnedTypes, learning: true});
  for (const file of files) await names.convert(file);
  for (const name of names.everUsed) globals.add(name);
  facts.settle(learnedTypes);
  reportSameVariable(spellings, report);
  const first = new RenpyConverter(context(true, new ImportReport("renpy")));
  for (const file of files) await first.convert(file);
  table.freeze();
  await media.copyAll();
  for (const link of [...links, ...projectMedia.skippedLinks])
    report.approximate("source.link", "a link in the source game is not followed: copy the file it points to into the game folder if it belongs to the game", link);
  const storyAssets = await projectMedia.finish(manifest.storyAssets as StoryAssetRoots | undefined);

  // Translations: tl/<language>/ files, aligned with the source line by line.
  const languages = [...new Set(all.filter((path) => /^tl\/[^/]+\/.+\.rpy$/iu.test(path)).map((path) => path.split("/")[1]!))]
    .filter((name) => name.toLowerCase() !== "none").sort();
  const translations: RenpyTranslation[] = [];
  for (const language of languages) {
    const target = config.languages.get(language.toLowerCase()) ?? config.languages.get(language);
    if (target === undefined) {
      report.approximate("translation.language", `tl/${language} has no locale; add it to languages in ${renpyImportConfigFile}`, `tl/${language}`);
      continue;
    }
    if (target === locale) continue;
    const tlFiles = [];
    for (const path of all.filter((item) => item.toLowerCase().startsWith(`tl/${language.toLowerCase()}/`) && /\.rpy$/iu.test(item)))
      tlFiles.push({path, nodes: await read(path)});
    translations.push(translationsOf(language, target, tlFiles));
  }

  const converter = new RenpyConverter(context(false, report));
  const startScene = labels.get("start");
  const output: ForeignScene[] = [];
  const bodies = new Map<string, Map<string, string[]>>();
  const prepare = (file: RenpyFile, body: string[], used: ReadonlySet<string>) => {
    const declarations = [...used].sort().map((name) => table.declaration(name));
    const lines = [body[0]!, ...declarations, ...body.slice(1)];
    if (file.scene === startScene) {
      const label = labelAt.get(firstAt.get("start")!)!;
      // The game starts at `start`: called when Story runs it as a subroutine
      // (the game ends when it returns, as in Ren'Py), else jumped to when
      // other lines come before it.
      if (flow.subroutines.has("start")) lines.splice(1 + declarations.length, 0, `[call ${label}]`, "[end]");
      else {
        const start = lines.findIndex((line) => line === `*${label}` || line.startsWith(`*${label} `));
        if (lines.slice(1, start).some((line) => !line.startsWith(";") && !line.startsWith("[var ")))
          lines.splice(1 + declarations.length, 0, `[jump ${label}]`);
      }
    }
    return lines;
  };
  for (const file of files) {
    const body = prepare(file, await converter.convert(file), converter.used);
    bodies.set(file.scene, new Map([[locale, body]]));
  }
  const translationReport: Record<string, unknown> = {};
  for (const translation of translations) {
    // A locale pass repeats the source's findings; only its translation findings are kept.
    const localized = new RenpyConverter(context(false, new ImportReport("renpy"), translation));
    for (const file of files) bodies.get(file.scene)!.set(translation.locale, prepare(file, await localized.convert(file), localized.used));
    const lines = translation.byLocation.size;
    translationReport[translation.locale] = {translatedLines: [...translation.used].filter((key) => !key.startsWith("string:")).length,
      blocks: lines, strings: translation.strings.size,
      unused: [...translation.byLocation.keys()].filter((key) => !translation.used.has(key)).slice(0, 20)};
  }
  for (const file of files) output.push({id: file.scene, title: file.path, bodies: bodies.get(file.scene)!});
  const locales = [locale, ...translations.map((translation) => translation.locale)];

  const written: ForeignCharacter[] = [...storyCharacters.values()].map((character) => {
    const displayNames: Record<string, string> = {};
    for (const translation of translations) {
      const name = translation.strings.get(character.displayName);
      if (name !== undefined) displayNames[translation.locale] = name;
    }
    const color = character.nameColor === undefined ? undefined : storyColor(character.nameColor);
    return {alias: character.alias, aliases: [...character.aliases].sort(), displayName: character.displayName,
      ...(Object.keys(displayNames).length > 0 ? {displayNames} : {}), ...(color === undefined ? {} : {nameColor: color}),
      expressions: [...character.expressions].sort((left, right) => left[0] < right[0] ? -1 : 1)
        .map(([alias, expression]) => ({name: expression.name, aliases: [alias], assetPath: expression.path}))};
  });
  const entries = await writeCharacters(project, config.characters, written);
  await updateManifest(project, manifest, {characters: entries, storyAssets, locales});

  const entryScene = config.entryScene ?? startScene ?? files[0]!.scene;
  const published = await publishScenes(project, manifest, {locales, chapter: config.chapter, scenes: output, entryScene,
    ...(config.storyId === undefined ? {} : {storyId: config.storyId})});
  const reportPath = join(project, ...config.report.split("/"));
  await writeIfChanged(reportPath, `${JSON.stringify(report.toJson({
    source: relative(project, game).split(sep).join("/") || ".", sourceScripts: files.length, importedScenes: output.length,
    locales, translations: translationReport,
    characters: entries.map((entry) => ({alias: entry.alias, displayName: entry.displayName})),
    variables: table.names().map((name) => ({name, type: table.type(name), scope: table.scope(name)})),
  }), null, 2)}\n`);
  return {scenes: output.length, dialogue: report.converted.get("dialogue") ?? 0, narration: report.converted.get("narration") ?? 0,
    choices: report.converted.get("choice") ?? 0, characters: entries.length, locales,
    approximated: report.approximatedTotal, untranslated: report.untranslatedTotal, unsupported: report.unsupportedTotal,
    missingAssets: report.missingTotal, assetsToConvert: report.unreadableTotal, copiedAssets: projectMedia.copied,
    storyFiles: published.files, storyFilesWritten: published.written, regeneratedIdentities: published.regenerated,
    report: relative(project, reportPath).split(sep).join("/")};
}

export function renpySummaryLines(summary: RenpyImportSummary): string[] {
  return [
    `Imported ${summary.scenes} scripts: ${summary.dialogue} spoken and ${summary.narration} narrated lines, ` +
      `${summary.choices} choices, ${summary.characters} characters; locales ${summary.locales.join(", ")}.`,
    `Copied ${summary.copiedAssets} media files. Story: ${summary.storyFilesWritten} of ${summary.storyFiles} files changed.`,
    ...(summary.regeneratedIdentities.length > 0 ? [`Re-identified (saves inside may not resume): ${
      summary.regeneratedIdentities.slice(0, 10).join(", ")}${summary.regeneratedIdentities.length > 10 ? ", ..." : ""}`] : []),
    `${summary.approximated} approximated, ${summary.untranslated} untranslated blocks and ${summary.unsupported} unsupported ` +
      `statements stay marked in the Story; ${summary.missingAssets} missing and ${summary.assetsToConvert} unreadable media files. ` +
      `See ${summary.report}.`,
  ];
}
