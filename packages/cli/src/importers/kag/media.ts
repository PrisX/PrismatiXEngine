import {join} from "node:path";

import type {StoryAssetCategory} from "@prismatix/authoring-sdk";

import {readImageHeader} from "../images.js";
import {playerReads, ProjectMedia, ruleImage, solidImage} from "../foreign/project.js";

/**
 * KAG's storage lookup: a `storage=` name is found by file name anywhere
 * under the game's data folder (KAG's auto paths), with or without its
 * extension. Files the Story names are copied under the import's asset
 * folder, keeping their data-folder layout.
 */
export type KagMediaKind = "image" | "audio" | "video";

const extensions: Readonly<Record<KagMediaKind, readonly string[]>> = {
  // The Player's formats first, so a converted .png wins over the original .tlg.
  image: [".png", ".jpg", ".jpeg", ".webp", ".bmp", ".tlg", ".eri", ".pimg", ".psd", ".gif"],
  audio: [".ogg", ".opus", ".wav", ".mp3", ".flac", ".mid", ".midi", ".tcw", ".wma"],
  video: [".mpg", ".mpeg", ".wmv", ".avi", ".mp4", ".webm", ".ogv", ".mkv", ".swf"],
};

const folderPreference: Readonly<Record<string, readonly string[]>> = {
  bg: ["bgimage", "image", "fgimage"], sprite: ["fgimage", "image", "bgimage"], rule: ["rule", "image"],
  bgm: ["bgm", "sound"], se: ["sound", "se", "bgm"], voice: ["voice", "sound"], video: ["video", "movie"],
};

export type KagResolution =
  | {readonly kind: "found"; readonly path: string}
  | {readonly kind: "unreadable"; readonly path: string}
  | {readonly kind: "missing"};

const stem = (name: string) => name.includes(".") ? name.slice(0, name.lastIndexOf(".")) : name;
const extension = (name: string) => name.includes(".") ? name.slice(name.lastIndexOf(".")).toLowerCase() : "";

export class KagMedia {
  private readonly byName = new Map<string, string[]>();
  private readonly byStem = new Map<string, string[]>();
  private readonly used = new Map<string, {readonly category: StoryAssetCategory; readonly path: string}>();
  private readonly sizes = new Map<string, readonly [number, number] | undefined>();
  private readonly rules = new Set<string>();
  private black = false;

  constructor(private readonly data: string, files: readonly string[], private readonly assets: string,
    private readonly project: ProjectMedia) {
    for (const path of files) {
      const name = path.slice(path.lastIndexOf("/") + 1).toLowerCase();
      for (const [map, key] of [[this.byName, name], [this.byStem, stem(name)]] as const) {
        const list = map.get(key) ?? [];
        list.push(path);
        map.set(key, list);
      }
    }
  }

  resolve(storage: string, kind: KagMediaKind, category: StoryAssetCategory): KagResolution {
    const name = storage.replace(/\\/gu, "/").slice(storage.lastIndexOf("/") + 1).toLowerCase();
    const known = extensions[kind];
    const ranked = (paths: readonly string[]) => {
      const folders = folderPreference[category] ?? [];
      const folderRank = (path: string) => {
        const top = path.split("/").slice(0, -1).map((part) => part.toLowerCase());
        const found = folders.findIndex((folder) => top.includes(folder));
        return found < 0 ? folders.length : found;
      };
      return paths.filter((path) => known.includes(extension(path)))
        .sort((left, right) => known.indexOf(extension(left)) - known.indexOf(extension(right)) ||
          folderRank(left) - folderRank(right) || (left < right ? -1 : 1));
    };
    // An explicit extension is tried first; a readable file of the same name is preferred over it.
    const candidates = known.includes(extension(name))
      ? [...ranked(this.byStem.get(stem(name)) ?? []).filter((path) => playerReads(category, path)),
        ...ranked(this.byName.get(name) ?? [])]
      : ranked(this.byStem.get(name) ?? []);
    const readable = candidates.find((path) => playerReads(category, path));
    if (readable !== undefined) return {kind: "found", path: readable};
    if (candidates[0] !== undefined) return {kind: "unreadable", path: candidates[0]};
    return {kind: "missing"};
  }

  /** Project path of a data-folder file. */
  projectPath(path: string): string { return `${this.assets}/${path}`; }

  use(category: StoryAssetCategory, path: string): void {
    this.used.set(`${category}\u0000${path}`, {category, path});
  }

  /** The image's pixel size, when its header can be read. */
  async loadSize(path: string): Promise<void> {
    if (this.sizes.has(path)) return;
    try {
      const header = await readImageHeader(join(this.data, ...path.split("/")));
      this.sizes.set(path, [header.width, header.height]);
    } catch { this.sizes.set(path, undefined); }
  }

  size(path: string): readonly [number, number] | undefined { return this.sizes.get(path); }

  /** A generated rule image standing in for a transition Story has no rule for. */
  rule(kind: Parameters<typeof ruleImage>[0]): string {
    this.rules.add(kind);
    return `${this.assets}/_rules/px-${kind}.png`;
  }

  /** A generated black background (a freed base layer). */
  blackName(collecting: boolean): string {
    this.black = true;
    return collecting ? "black" : this.project.short("bg", `${this.assets}/_px/black.png`);
  }

  async copyAll(): Promise<void> {
    if (this.black) await this.project.generate("bg", `${this.assets}/_px/black.png`, solidImage("#000000"));
    for (const {category, path} of this.used.values())
      await this.project.add(category, join(this.data, ...path.split("/")), this.projectPath(path));
    for (const kind of this.rules)
      await this.project.generate("rule", `${this.assets}/_rules/px-${kind}.png`, ruleImage(kind as Parameters<typeof ruleImage>[0]));
  }

  /** The Story name of a used file. */
  name(category: StoryAssetCategory, path: string): string {
    return this.project.short(category, this.projectPath(path));
  }

  ruleName(kind: Parameters<typeof ruleImage>[0]): string {
    return this.project.short("rule", this.rule(kind));
  }
}
