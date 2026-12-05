/**
 * The project side of the script importers (KAG, Ren'Py): copying the media
 * a script names into the project, short Story names for them, characters,
 * the manifest fields the import owns, and the scenes with their identity
 * sidecars and the story index. A re-import keeps the save identities of
 * unchanged lines (the screenplay importer's identity sync).
 */
import {copyFile, lstat, mkdir, readdir, readFile, realpath, rm, stat} from "node:fs/promises";
import {dirname, isAbsolute, join, relative as relativePath} from "node:path";

import {canonicalJson, createStoryAssetIndex, isStoryName, validateDocument,
  type StoryAssetCategory, type StoryAssetIndex, type StoryAssetRoots} from "@prismatix/authoring-sdk";

import {encodePng} from "../images.js";
import {ImportFailure, writeIfChanged} from "../publish.js";
import {identifyScreenplayScene} from "../screenplay.js";
import {isEmptyStarterStory} from "../../empty-story.js";
import {ensureLocaleFonts} from "../../locale-fonts.js";

type Json = Record<string, unknown>;

export async function readJsonObject(path: string, what: string): Promise<Json> {
  let text: string;
  try { text = await readFile(path, "utf8"); }
  catch (error) { throw new ImportFailure(`${what} could not be read: ${error instanceof Error ? error.message : String(error)}`); }
  let value: unknown;
  try { value = JSON.parse(text.charCodeAt(0) === 0xfeff ? text.slice(1) : text); }
  catch (error) { throw new ImportFailure(`${what} is not valid JSON: ${error instanceof Error ? error.message : String(error)}`); }
  if (value === null || typeof value !== "object" || Array.isArray(value)) throw new ImportFailure(`${what} must hold a JSON object`);
  return value as Json;
}

export async function isDirectory(path: string): Promise<boolean> {
  try { return (await stat(path)).isDirectory(); } catch { return false; }
}

/**
 * Paths (relative to `root`, with `/`) of every file below it, sorted. A
 * symbolic link or junction is not followed (in a downloaded game it could
 * point at any file on the computer): its path goes to `links`, for the
 * import report.
 */
export async function listTree(root: string, relative = "", links?: string[]): Promise<string[]> {
  const found: string[] = [];
  const visit = async (directory: string): Promise<void> => {
    let entries;
    try { entries = await readdir(join(root, ...directory.split("/").filter(Boolean)), {withFileTypes: true}); }
    catch { return; }
    for (const entry of entries) {
      const path = directory === "" ? entry.name : `${directory}/${entry.name}`;
      if (entry.isSymbolicLink()) links?.push(path);
      else if (entry.isDirectory()) await visit(path);
      else if (entry.isFile()) found.push(path);
    }
  };
  await visit(relative);
  return found.sort((left, right) => left < right ? -1 : left > right ? 1 : 0);
}

/** File types the Player reads, by Story category. Anything else must be converted first. */
const readable: Readonly<Record<"image" | "audio" | "video", RegExp>> = {
  image: /\.(?:png|jpe?g|webp|bmp)$/iu,
  audio: /\.(?:ogg|opus|flac|mp3|wav|aiff?|voc|au)$/iu,
  video: /\.(?:mp4|webm|ogv|mkv|mov|m4v|mpe?g|avi|wmv)$/iu,
};

export function mediaKind(category: StoryAssetCategory): "image" | "audio" | "video" {
  return category === "bgm" || category === "se" || category === "voice" || category === "ambience" ? "audio"
    : category === "video" ? "video" : "image";
}

export function playerReads(category: StoryAssetCategory, path: string): boolean {
  return readable[mediaKind(category)].test(path);
}

/**
 * Media the imported Story names: copied from the source into the project
 * (unchanged files are not copied again) and given the shortest Story name
 * that resolves to exactly that file.
 */
export class ProjectMedia {
  /** category -> project paths copied for it. */
  private readonly byCategory = new Map<StoryAssetCategory, Set<string>>();
  private index: StoryAssetIndex | undefined;
  private roots: Record<string, string[]> = {};
  copied = 0;

  /** Sources that were links, or reached a file outside the source game through one: not copied. */
  readonly skippedLinks: string[] = [];

  /** `sourceRoot`: the game being imported; nothing outside it is copied. */
  constructor(private readonly project: string, private readonly sourceRoot?: string) {}

  /** Copies `source` (absolute) to `target` (project-relative) for `category`. */
  async add(category: StoryAssetCategory, source: string, target: string): Promise<void> {
    if (this.sourceRoot !== undefined) {
      // copyFile follows links: a link (or a linked folder) in a downloaded
      // game must not bring another file of this computer into the project.
      const [real, root] = await Promise.all([realpath(source).catch(() => undefined),
        realpath(this.sourceRoot).catch(() => undefined)]);
      const inside = real !== undefined && root !== undefined && relativePath(root, real) !== "" &&
        !relativePath(root, real).startsWith("..") && !isAbsolute(relativePath(root, real));
      if ((await lstat(source).catch(() => undefined))?.isSymbolicLink() !== false || !inside) {
        this.skippedLinks.push(source);
        return;
      }
    }
    let paths = this.byCategory.get(category);
    if (paths === undefined) this.byCategory.set(category, paths = new Set());
    if (paths.has(target)) return;
    paths.add(target);
    const destination = join(this.project, ...target.split("/"));
    const [from, to] = await Promise.all([stat(source), stat(destination).catch(() => undefined)]);
    if (to !== undefined && to.size === from.size && to.mtimeMs >= from.mtimeMs) return;
    await mkdir(dirname(destination), {recursive: true});
    await copyFile(source, destination);
    this.copied += 1;
  }

  /** Writes a generated file (a rule image) the Story names. */
  async generate(category: StoryAssetCategory, target: string, bytes: Buffer): Promise<void> {
    let paths = this.byCategory.get(category);
    if (paths === undefined) this.byCategory.set(category, paths = new Set());
    paths.add(target);
    if (await writeIfChanged(join(this.project, ...target.split("/")), bytes)) this.copied += 1;
  }

  /** Search roots: the folders of the files each category uses, merged into earlier roots. */
  async finish(previous: StoryAssetRoots | undefined): Promise<StoryAssetRoots> {
    const roots: Record<string, string[]> = {};
    for (const [category, list] of Object.entries(previous ?? {})) if (Array.isArray(list)) roots[category] = [...list];
    for (const [category, paths] of [...this.byCategory].sort()) {
      const folders = [...new Set([...paths].map((path) => path.slice(0, path.lastIndexOf("/"))))].sort();
      const list = roots[category] ?? [];
      for (const folder of folders) if (folder !== "" && !list.includes(folder)) list.push(folder);
      if (list.length > 0) roots[category] = list;
    }
    this.roots = roots;
    const files = new Set<string>();
    for (const folder of new Set(Object.values(roots).flat()))
      for (const path of await listTree(this.project, folder)) files.add(path);
    this.index = createStoryAssetIndex(roots, [...files]);
    return roots;
  }

  /** The shortest Story name that resolves to exactly `path` (the path itself otherwise). */
  short(category: StoryAssetCategory, path: string): string {
    if (this.index === undefined) return path;
    for (const root of this.roots[category] ?? []) {
      const prefix = `${root.replace(/\/+$/u, "")}/`;
      if (!path.startsWith(prefix)) continue;
      const relative = path.slice(prefix.length);
      const name = relative.slice(relative.lastIndexOf("/") + 1);
      const stem = (value: string) => {
        const slash = value.lastIndexOf("/"), dot = value.lastIndexOf(".");
        return dot > slash + 1 ? value.slice(0, dot) : undefined;
      };
      for (const candidate of [stem(name), name, stem(relative), relative]) {
        if (candidate === undefined || candidate.length === 0) continue;
        const lookup = this.index.resolve(category, candidate);
        if (lookup?.kind === "resolved" && lookup.path === path) return candidate;
      }
    }
    return path;
  }
}

/**
 * A grayscale rule image for `[transition rule=...]`: darker pixels are
 * revealed first. `wipe-left` reveals from the right edge towards the left
 * (the edge moves left), `iris-out` from the centre outwards.
 */
export function ruleImage(kind: "wipe-left" | "wipe-right" | "wipe-up" | "wipe-down" | "iris-out" | "iris-in"): Buffer {
  const size = kind.startsWith("iris") ? 128 : 256;
  const horizontal = kind === "wipe-left" || kind === "wipe-right";
  const width = kind.startsWith("iris") || horizontal ? size : 4;
  const height = kind.startsWith("iris") || !horizontal ? size : 4;
  const pixels = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y += 1) for (let x = 0; x < width; x += 1) {
    let value: number;
    const radius = Math.min(1, Math.hypot(x + 0.5 - width / 2, y + 0.5 - height / 2) / (Math.SQRT2 * width / 2));
    switch (kind) {
      case "wipe-left": value = 1 - x / (width - 1); break;
      case "wipe-right": value = x / (width - 1); break;
      case "wipe-up": value = 1 - y / (height - 1); break;
      case "wipe-down": value = y / (height - 1); break;
      case "iris-out": value = radius; break;
      case "iris-in": value = 1 - radius; break;
    }
    const level = Math.round(value * 255);
    pixels.set([level, level, level, 255], (y * width + x) * 4);
  }
  return encodePng({width, height, pixels});
}

/** A flat colour image (Ren'Py `Solid`, `scene black`). */
export function solidImage(color: string): Buffer {
  const hex = color.replace(/^#/u, "");
  const value = (offset: number) => Number.parseInt(hex.slice(offset, offset + 2), 16);
  const pixels = new Uint8Array(16 * 16 * 4);
  for (let index = 0; index < pixels.length; index += 4)
    pixels.set([value(0), value(2), value(4), hex.length >= 8 ? value(6) : 255], index);
  return encodePng({width: 16, height: 16, pixels});
}

export interface ForeignExpression {
  readonly name: string;
  readonly aliases: readonly string[];
  readonly assetPath: string;
}

export interface ForeignCharacter {
  readonly alias: string;
  readonly aliases?: readonly string[];
  readonly displayName: string;
  readonly displayNames?: Readonly<Record<string, string>>;
  readonly nameColor?: string;
  readonly expressions: readonly ForeignExpression[];
}

/**
 * A foreign image tag that never speaks (Ren'Py `show cg sky`) is its own
 * display name; in a script with capitals it is shown capitalized, as
 * `prismatix add character` names one (`cg` -> `Cg`). A name without
 * capitals (`define 小春 = Character("小春")`) stays as written, and is its
 * alias too.
 */
export function distinctDisplayName(alias: string, displayName: string): string {
  if (displayName !== alias) return displayName;
  return alias.charAt(0).toUpperCase() + alias.slice(1);
}

/** Writes `.pxcharacter` files; returns the manifest entries. Other characters stay as they are. */
export async function writeCharacters(project: string, root: string,
  characters: readonly ForeignCharacter[]): Promise<{alias: string; displayName: string; source: string}[]> {
  const entries = [];
  for (const character of [...characters].sort((left, right) => left.alias < right.alias ? -1 : 1)) {
    const displayName = distinctDisplayName(character.alias, character.displayName);
    const document = {format: "PrismatiXCharacter", schemaRevision: 1, revision: 1,
      displayName,
      ...(character.displayNames !== undefined && Object.keys(character.displayNames).length > 0
        ? {displayNames: character.displayNames} : {}),
      aliases: [...new Set([character.alias, ...character.aliases ?? []])],
      ...(character.nameColor === undefined ? {} : {nameColor: character.nameColor}),
      expressions: character.expressions.map((expression) => ({name: expression.name,
        aliases: [...expression.aliases], assetPath: expression.assetPath, thumbnailAssetId: null}))};
    const source = `${root}/${character.alias}.pxcharacter`;
    await writeIfChanged(join(project, ...source.split("/")), `${JSON.stringify(document, null, 1)}\n`);
    entries.push({alias: character.alias, displayName, source});
  }
  return entries;
}

/** prismatix.json with the import's characters, Story asset roots and locales merged in. */
export async function updateManifest(project: string, manifest: Json, changes: {
  readonly characters: readonly {alias: string; displayName: string; source: string}[];
  readonly storyAssets: StoryAssetRoots;
  readonly locales: readonly string[];
}): Promise<void> {
  const previous = Array.isArray(manifest.characters) ? manifest.characters as Json[] : [];
  const replaced = new Set(changes.characters.map((entry) => entry.alias));
  const characters = [...previous.filter((entry) => !replaced.has(entry.alias as string)), ...changes.characters];
  const updated: Json = {...manifest};
  if (characters.length > 0) updated.characters = characters;
  if (Object.keys(changes.storyAssets).length > 0) updated.storyAssets = changes.storyAssets;
  if (typeof updated.defaultLocale !== "string") updated.defaultLocale = changes.locales[0];
  if (changes.locales.length > 1) {
    const supported = Array.isArray(manifest.supportedLocales) ? manifest.supportedLocales as string[] : [updated.defaultLocale as string];
    updated.supportedLocales = [...new Set([...supported, ...changes.locales])];
    // Every supported locale needs its localization file; ensureLocaleFonts gives it its font.
    const file = (locale: string) => join(project, "Content", "Localization", `${locale}.json`);
    const base = await readFile(file(updated.defaultLocale as string), "utf8")
      .then((text) => JSON.parse(text.replace(/^﻿/u, "")) as Json, () => undefined);
    for (const locale of updated.supportedLocales as string[]) {
      if (await stat(file(locale)).then(() => true, () => false)) continue;
      const document = {format: "PrismatiXLocale", schemaRevision: 1, locale,
        ...(Array.isArray(base?.fontChain) ? {fontChain: base.fontChain} : {}), strings: {}, resources: {}};
      await writeIfChanged(file(locale), `${JSON.stringify(document, null, 2)}\n`);
    }
  }
  if (JSON.stringify(updated) !== JSON.stringify(manifest))
    await writeIfChanged(join(project, "prismatix.json"), `${JSON.stringify(updated, null, 2)}\n`);
  // Each language in its own font: a Japanese translation of a Chinese game
  // gets Noto Sans JP, not the Chinese font's shapes (locale-fonts.ts).
  const locales = Array.isArray(updated.supportedLocales) ? updated.supportedLocales as string[]
    : typeof updated.defaultLocale === "string" ? [updated.defaultLocale] : [];
  if (await stat(join(project, "Content", "Localization")).then(() => true, () => false))
    await ensureLocaleFonts(project, locales);
}

export interface ForeignScene {
  readonly id: string;
  readonly title: string;
  /** Story lines per locale (without the identity marker); every locale has the same operations. */
  readonly bodies: ReadonlyMap<string, readonly string[]>;
}

export interface PublishedScenes {
  readonly files: number;
  readonly written: number;
  readonly regenerated: readonly string[];
}

/**
 * Writes every scene for every locale with its identity sidecar, then the
 * story index: the import's chapter (and its scenes) replace their earlier
 * import, other chapters and scenes stay.
 */
export async function publishScenes(project: string, manifest: Json, options: {
  readonly locales: readonly string[];
  readonly chapter: {readonly id: string; readonly title: string};
  readonly scenes: readonly ForeignScene[];
  readonly entryScene: string;
  readonly storyId?: string;
}): Promise<PublishedScenes> {
  const files = new Map<string, string>();
  const regenerated: string[] = [];
  const indexScenes: Json[] = [];
  for (const scene of options.scenes) {
    const sources: Record<string, string> = {};
    for (const locale of options.locales) {
      const body = scene.bodies.get(locale) ?? scene.bodies.get(options.locales[0]!)!;
      const path = `Story/${locale}/${scene.id}.pxstory`;
      const text = `${body.join("\n")}\n`;
      const previousMap = await readFile(join(project, `${path}.pxids.json`), "utf8").catch(() => undefined);
      const identified = identifyScreenplayScene(text, path, previousMap === undefined ? undefined : {map: previousMap});
      if (identified.regenerated) regenerated.push(path);
      files.set(path, identified.source);
      files.set(`${path}.pxids.json`, identified.map);
      sources[locale] = path;
    }
    indexScenes.push({id: scene.id, title: scene.title, sources});
  }
  const indexPath = typeof manifest.storyIndex === "string" ? manifest.storyIndex : "Story/story.pxindex";
  const previousIndex = await readFile(join(project, ...indexPath.split("/")), "utf8")
    .then((text) => JSON.parse(text.replace(/^﻿/u, "")) as Json, () => undefined);
  const imported = new Set(options.scenes.map((scene) => scene.id));
  // Scenes the earlier import of this chapter wrote but this one no longer has leave the index too.
  const previousChapters = Array.isArray(previousIndex?.chapters) ? previousIndex.chapters as Json[] : [];
  const owned = new Set(previousChapters.filter((entry) => entry.id === options.chapter.id)
    .flatMap((entry) => Array.isArray(entry.scenes) ? entry.scenes as string[] : []));
  const keptScenes = Array.isArray(previousIndex?.scenes)
    ? (previousIndex.scenes as Json[]).filter((scene) => !imported.has(scene.id as string) && !owned.has(scene.id as string)) : [];
  // A project without a story index plays Story/main.pxstory. The untouched
  // story of `create --empty` goes (it would be left behind, played by
  // nothing); one the author wrote stays, as a scene of the index.
  const single = "Story/main.pxstory";
  let removeSingle = false;
  if (previousIndex === undefined) {
    const text = await readFile(join(project, ...single.split("/")), "utf8").catch(() => undefined);
    if (text !== undefined && isEmptyStarterStory(text)) removeSingle = true;
    else if (text !== undefined && !imported.has("main"))
      keptScenes.push({id: "main", title: "main.pxstory",
        sources: {[typeof manifest.defaultLocale === "string" ? manifest.defaultLocale : options.locales[0]!]: single}});
  }
  const keptChapters = previousChapters.filter((entry) => entry.id !== options.chapter.id)
    .map((entry) => ({...entry, scenes: (entry.scenes as string[]).filter((id) => !imported.has(id))}));
  const storyIndex = {format: "PrismatiXStoryIndex", schemaRevision: 1,
    id: typeof previousIndex?.id === "string" ? previousIndex.id
      : options.storyId ?? `${typeof manifest.id === "string" ? manifest.id : "imported"}-story`,
    entryScene: options.entryScene,
    chapters: [...keptChapters, {id: options.chapter.id, title: options.chapter.title, scenes: options.scenes.map((scene) => scene.id)}],
    scenes: [...keptScenes, ...indexScenes]};
  const validated = validateDocument("storyIndex", storyIndex, indexPath);
  if (!validated.valid) throw new ImportFailure("The story index would be invalid", validated.diagnostics);
  files.set(indexPath, canonicalJson(storyIndex));
  let written = 0;
  for (const [path, text] of files)
    if (await writeIfChanged(join(project, ...path.split("/")), text)) written += 1;
  if (removeSingle)
    for (const path of [single, `${single}.pxids.json`]) await rm(join(project, ...path.split("/")), {force: true});
  return {files: files.size, written, regenerated};
}

/** Whether `character` may go on a Story name (letters and digits of any script, `_ . -`). */
function nameCharacter(character: string): boolean {
  return isStoryName(`a${character}`);
}

/**
 * A scene id from a script path: letters and digits of any script are kept
 * (`第一章/公園.ks` -> `第一章_公園`); `/` becomes `_` and other characters
 * are spelled `_uXXXX` (`chapter 1/a.ks` -> `chapter_u00201_a`).
 */
export function sceneId(path: string): string {
  const stem = path.replace(/\.[^./]+$/u, "").normalize("NFC");
  const spelled = Array.from(stem, (character) => nameCharacter(character) ? character
    : character === "/" ? "_" : `_u${character.codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")}`).join("");
  return isStoryName(spelled) && !spelled.startsWith("_") ? spelled : `s${spelled}`;
}

/**
 * A Story label from any source label. Story labels are names in any
 * language, so `*公園` stays `公園`; only a name with spaces or signs a
 * name cannot hold is changed (each such character becomes `_`).
 */
export function labelName(value: string): string {
  // Read in NFKC, as Story reads names: a full-width `ＳＴＡＲＴ` is `START`.
  const name = value.normalize("NFKC");
  if (isStoryName(name)) return name;
  const spelled = Array.from(name, (character) => nameCharacter(character) ? character : "_").join("");
  if (isStoryName(spelled)) return spelled;
  return `L${Array.from(name, (character) => /^[A-Za-z0-9._-]$/u.test(character) ? character
    : `_${character.codePointAt(0)!.toString(16)}`).join("")}`;
}
