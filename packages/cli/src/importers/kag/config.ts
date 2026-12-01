import {readFile} from "node:fs/promises";

import {ConfigReader, ImportConfigError} from "../foreign/errors.js";

/**
 * `kag-import.json` beside prismatix.json: what a KAG game does its own way.
 * Every field is optional; a game written with stock KAG3 tags imports
 * without the file.
 *
 * {
 *   "format": "PrismatiXKagImport", "schemaRevision": 1,
 *   "encoding": "shift_jis",
 *   "chapter": {"id": "kag", "title": "Main"}, "entryScene": "first",
 *   "screen": [1280, 720],
 *   "speakers": {"太郎": "taro"}, "narrators": ["地の文"],
 *   "namePattern": "^【([^】]+)】",
 *   "nameTags": {"nm": "t"}, "speakerTags": {"taro": "太郎"},
 *   "voiceTags": {"vo": "storage"}, "voiceBuffers": [2],
 *   "sprites": [{"match": "^ch_([a-z]+)_(.+)$", "character": "$1", "expression": "$2"}],
 *   "lineBreaks": "ignore", "nvl": "auto",
 *   "ignoredTags": ["mytitlebar"],
 *   "assets": "Assets/KAG", "characters": "Characters",
 *   "report": "docs/conversion-report.json"
 * }
 */
export const kagImportConfigFile = "kag-import.json";

export interface KagSpriteRule {
  readonly match: RegExp;
  readonly character: string;
  readonly expression: string;
}

export interface KagImportConfig {
  readonly encoding?: string;
  readonly locale?: string;
  readonly chapter: {readonly id: string; readonly title: string};
  readonly entryScene?: string;
  readonly storyId?: string;
  readonly screen?: readonly [number, number];
  /** Display name -> character alias. */
  readonly speakers: ReadonlyMap<string, string>;
  readonly narrators: ReadonlySet<string>;
  /** Text at the start of a line that names its speaker (group 1). */
  readonly namePattern: RegExp | undefined;
  /** Tag (often a macro) -> the attribute that names the speaker. */
  readonly nameTags: ReadonlyMap<string, string>;
  /** Tag -> the speaker it always names. */
  readonly speakerTags: ReadonlyMap<string, string>;
  /** Tag -> the attribute naming the voice file of the next line. */
  readonly voiceTags: ReadonlyMap<string, string>;
  /** playse buffers that play voices. */
  readonly voiceBuffers: ReadonlySet<number>;
  readonly sprites: readonly KagSpriteRule[];
  /** "ignore" (KAG's default) joins scenario lines; "newline" breaks the text at each. */
  readonly lineBreaks: "ignore" | "newline";
  readonly nvl: "auto" | boolean;
  readonly ignoredTags: ReadonlySet<string>;
  readonly assets: string;
  readonly characters: string;
  readonly report: string;
}

export function parseKagImportConfig(value: unknown, where = kagImportConfigFile): KagImportConfig {
  const read = new ConfigReader(where);
  const root = read.object(value ?? {}, "");
  read.only(root, "", ["$schema", "format", "schemaRevision", "encoding", "locale", "chapter", "entryScene", "storyId",
    "screen", "speakers", "narrators", "namePattern", "nameTags", "speakerTags", "voiceTags", "voiceBuffers", "sprites",
    "lineBreaks", "nvl", "ignoredTags", "assets", "characters", "report"]);
  read.header(root, "PrismatiXKagImport");
  const chapter = read.object(root.chapter, "chapter");
  read.only(chapter, "chapter", ["id", "title"]);
  const sprites = root.sprites ?? [];
  if (!Array.isArray(sprites)) throw new ImportConfigError(`${where}: sprites must be a list`);
  const buffers = root.voiceBuffers ?? [];
  if (!Array.isArray(buffers) || !buffers.every((item) => Number.isInteger(item) && (item as number) >= 0 && (item as number) < 64))
    throw new ImportConfigError(`${where}: voiceBuffers must be a list of playse buffer numbers`);
  if (root.lineBreaks !== undefined && root.lineBreaks !== "ignore" && root.lineBreaks !== "newline")
    throw new ImportConfigError(`${where}: lineBreaks must be "ignore" or "newline"`);
  if (root.nvl !== undefined && root.nvl !== "auto" && typeof root.nvl !== "boolean")
    throw new ImportConfigError(`${where}: nvl must be "auto", true or false`);
  const lower = (map: Map<string, string>) => new Map([...map].map(([key, item]) => [key.toLowerCase(), item.toLowerCase()]));
  return {
    ...(root.encoding === undefined ? {} : {encoding: read.string(root.encoding, "encoding")!}),
    ...(root.locale === undefined ? {} : {locale: read.string(root.locale, "locale")!}),
    chapter: {id: read.identifier(chapter.id, "chapter.id", "kag"), title: read.string(chapter.title, "chapter.title", "KAG")},
    ...(root.entryScene === undefined ? {} : {entryScene: read.identifier(root.entryScene, "entryScene")!}),
    ...(root.storyId === undefined ? {} : {storyId: read.identifier(root.storyId, "storyId")!}),
    ...(root.screen === undefined ? {} : {screen: read.size(root.screen, "screen")!}),
    speakers: read.stringMap(root.speakers, "speakers", true),
    narrators: new Set(read.strings(root.narrators, "narrators")),
    namePattern: root.namePattern === null ? undefined : read.regex(root.namePattern, "namePattern", "^【([^】]+)】"),
    nameTags: root.nameTags === undefined ? new Map([["nm", "t"]]) : lower(read.stringMap(root.nameTags, "nameTags")),
    speakerTags: new Map([...read.stringMap(root.speakerTags, "speakerTags")].map(([key, item]) => [key.toLowerCase(), item])),
    voiceTags: lower(read.stringMap(root.voiceTags, "voiceTags")),
    voiceBuffers: new Set(buffers as number[]),
    sprites: sprites.map((rule, index) => {
      const entry = read.object(rule, `sprites[${index}]`);
      read.only(entry, `sprites[${index}]`, ["match", "character", "expression"]);
      return {match: read.regex(entry.match, `sprites[${index}].match`, ""),
        character: read.string(entry.character, `sprites[${index}].character`, "$1"),
        expression: read.string(entry.expression, `sprites[${index}].expression`, "$2")};
    }),
    lineBreaks: (root.lineBreaks as "ignore" | "newline" | undefined) ?? "ignore",
    nvl: (root.nvl as "auto" | boolean | undefined) ?? "auto",
    ignoredTags: new Set(read.strings(root.ignoredTags, "ignoredTags").map((item) => item.toLowerCase())),
    assets: read.projectPath(root.assets, "assets", "Assets/KAG"),
    characters: read.projectPath(root.characters, "characters", "Characters"),
    report: read.projectPath(root.report, "report", "docs/conversion-report.json"),
  };
}

export async function loadKagImportConfig(path: string, required: boolean): Promise<KagImportConfig> {
  let source: string;
  try { source = await readFile(path, "utf8"); }
  catch (error) {
    if (!required && (error as NodeJS.ErrnoException).code === "ENOENT") return parseKagImportConfig({});
    throw new ImportConfigError(`Cannot read ${path}: ${String(error)}`);
  }
  let value: unknown;
  try { value = JSON.parse(source.charCodeAt(0) === 0xfeff ? source.slice(1) : source); }
  catch (error) { throw new ImportConfigError(`${path} is not valid JSON: ${String(error)}`); }
  return parseKagImportConfig(value, path);
}
