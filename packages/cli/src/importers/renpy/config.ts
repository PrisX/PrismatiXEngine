import {readFile} from "node:fs/promises";

import {ConfigReader, ImportConfigError} from "../foreign/errors.js";

/**
 * `renpy-import.json` beside prismatix.json. Every field is optional.
 *
 * {
 *   "format": "PrismatiXRenpyImport", "schemaRevision": 1,
 *   "locale": "en-US",
 *   "languages": {"japanese": "ja-JP"},
 *   "chapter": {"id": "renpy", "title": "Main"},
 *   "imageLayers": ["cg"],
 *   "channels": {"ambient": "ambience"},
 *   "textSize": 33,
 *   "assets": "Assets/RenPy", "characters": "Characters",
 *   "report": "docs/conversion-report.json"
 * }
 */
export const renpyImportConfigFile = "renpy-import.json";

export interface RenpyImportConfig {
  readonly locale?: string;
  /** Ren'Py language name -> locale. */
  readonly languages: ReadonlyMap<string, string>;
  readonly chapter: {readonly id: string; readonly title: string};
  readonly entryScene?: string;
  readonly storyId?: string;
  /** Image tags shown as image layers rather than characters. */
  readonly imageLayers: ReadonlySet<string>;
  /** Extra audio channel -> bgm, se, voice or ambience. */
  readonly channels: ReadonlyMap<string, "bgm" | "se" | "voice" | "ambience">;
  /** The dialogue size relative `{size=+N}` steps from. */
  readonly textSize: number;
  readonly assets: string;
  readonly characters: string;
  readonly report: string;
}

/** Ren'Py's usual language folder names. */
export const defaultLanguages: Readonly<Record<string, string>> = {
  english: "en-US", japanese: "ja-JP", korean: "ko-KR", chinese: "zh-CN", schinese: "zh-CN", simplified_chinese: "zh-CN",
  tchinese: "zh-TW", traditional_chinese: "zh-TW", french: "fr-FR", german: "de-DE", spanish: "es-ES", italian: "it-IT",
  russian: "ru-RU", portuguese: "pt-PT", brazilian: "pt-BR", polish: "pl-PL", turkish: "tr-TR", vietnamese: "vi-VN",
  indonesian: "id-ID", thai: "th-TH", ukrainian: "uk-UA", czech: "cs-CZ", dutch: "nl-NL", finnish: "fi-FI",
};

export function parseRenpyImportConfig(value: unknown, where = renpyImportConfigFile): RenpyImportConfig {
  const read = new ConfigReader(where);
  const root = read.object(value ?? {}, "");
  read.only(root, "", ["$schema", "format", "schemaRevision", "locale", "languages", "chapter", "entryScene", "storyId",
    "imageLayers", "channels", "textSize", "assets", "characters", "report"]);
  read.header(root, "PrismatiXRenpyImport");
  const chapter = read.object(root.chapter, "chapter");
  read.only(chapter, "chapter", ["id", "title"]);
  const channels = read.stringMap(root.channels, "channels");
  for (const [name, target] of channels)
    if (!["bgm", "se", "voice", "ambience"].includes(target))
      throw new ImportConfigError(`${where}: channels.${name} must be bgm, se, voice or ambience`);
  if (root.textSize !== undefined && (typeof root.textSize !== "number" || root.textSize < 1 || root.textSize > 400))
    throw new ImportConfigError(`${where}: textSize must be a size in pixels`);
  return {
    ...(root.locale === undefined ? {} : {locale: read.string(root.locale, "locale")!}),
    languages: new Map([...Object.entries(defaultLanguages), ...read.stringMap(root.languages, "languages")]),
    chapter: {id: read.identifier(chapter.id, "chapter.id", "renpy"), title: read.string(chapter.title, "chapter.title", "Ren'Py")},
    ...(root.entryScene === undefined ? {} : {entryScene: read.identifier(root.entryScene, "entryScene")!}),
    ...(root.storyId === undefined ? {} : {storyId: read.identifier(root.storyId, "storyId")!}),
    imageLayers: new Set(read.strings(root.imageLayers, "imageLayers")),
    channels: channels as Map<string, "bgm" | "se" | "voice" | "ambience">,
    textSize: (root.textSize as number | undefined) ?? 33,
    assets: read.projectPath(root.assets, "assets", "Assets/RenPy"),
    characters: read.projectPath(root.characters, "characters", "Characters"),
    report: read.projectPath(root.report, "report", "docs/conversion-report.json"),
  };
}

export async function loadRenpyImportConfig(path: string, required: boolean): Promise<RenpyImportConfig> {
  let source: string;
  try { source = await readFile(path, "utf8"); }
  catch (error) {
    if (!required && (error as NodeJS.ErrnoException).code === "ENOENT") return parseRenpyImportConfig({});
    throw new ImportConfigError(`Cannot read ${path}: ${String(error)}`);
  }
  let value: unknown;
  try { value = JSON.parse(source.charCodeAt(0) === 0xfeff ? source.slice(1) : source); }
  catch (error) { throw new ImportConfigError(`${path} is not valid JSON: ${String(error)}`); }
  return parseRenpyImportConfig(value, path);
}
