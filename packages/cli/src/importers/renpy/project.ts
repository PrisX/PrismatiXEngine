import {join} from "node:path";

import type {StoryAssetCategory} from "@prismatix/authoring-sdk";

import {readImageHeader} from "../images.js";
import {playerReads, ProjectMedia, ruleImage, solidImage} from "../foreign/project.js";
import {callExpression, pythonLiteral, readString, splitArguments, type RpyNode} from "./parser.js";

/**
 * What a Ren'Py game declares (characters, images, layered images, audio
 * names, transitions, labels) gathered from every source file before any
 * script is translated, as Ren'Py runs its init code before the story.
 */

export interface RenpyCharacter {
  readonly variable: string;
  /** null: a nameless speaker (narration); undefined: not given. */
  readonly name: string | null | undefined;
  readonly color?: string;
  readonly prefix?: string;
  readonly suffix?: string;
  readonly image?: string;
  readonly nvl: boolean;
  readonly dynamic: boolean;
  readonly at: string;
}

export interface RenpyImage {
  readonly tag: string;
  readonly attributes: readonly string[];
  /** Game-relative file. */
  readonly file?: string;
  /** `#rrggbb` of a Solid. */
  readonly solid?: string;
  /** Why the image cannot be shown (Composite, ATL, ...). */
  readonly unsupported?: string;
  readonly at: string;
}

export interface LayeredAttribute {
  readonly group: string | undefined;
  readonly name: string;
  readonly isDefault: boolean;
  readonly file: string | undefined;
}

export interface LayeredImage {
  readonly tag: string;
  readonly always: readonly string[];
  readonly attributes: readonly LayeredAttribute[];
  readonly at: string;
}

export type ImageFiles = (reference: string) => string | undefined;

const imageExtensions = /\.(?:png|jpe?g|webp|bmp|avif|gif|svg)$/iu;

export class RenpyMedia {
  private readonly byFolded = new Map<string, string>();
  private readonly used = new Map<string, {readonly category: StoryAssetCategory; readonly path: string}>();
  private readonly generated = new Map<string, {readonly category: StoryAssetCategory; readonly bytes: () => Buffer}>();
  private readonly sizes = new Map<string, readonly [number, number] | undefined>();
  readonly portraits = new Map<string, string>();

  constructor(private readonly game: string, readonly files: readonly string[], private readonly assets: string,
    private readonly project: ProjectMedia) {
    for (const path of files) this.byFolded.set(path.toLowerCase(), path);
  }

  /** A game-relative file, matched without case; Ren'Py also looks in audio/ and images/. */
  find(path: string, folders: readonly string[] = []): string | undefined {
    const clean = path.replace(/\\/gu, "/").replace(/^\/+/u, "");
    for (const prefix of ["", ...folders]) {
      const found = this.byFolded.get(`${prefix}${clean}`.toLowerCase());
      if (found !== undefined) return found;
    }
    return undefined;
  }

  /** Automatic images: every image file below images/ named by its lowercased file name. */
  automaticImages(): RenpyImage[] {
    return this.files.filter((path) => /^images\//iu.test(path) && imageExtensions.test(path)).map((path) => {
      const words = path.slice(path.lastIndexOf("/") + 1).replace(/\.[^.]+$/u, "").toLowerCase().split(/\s+/u).filter(Boolean);
      return {tag: words[0]!, attributes: words.slice(1), file: path, at: `game/${path}`};
    });
  }

  projectPath(path: string): string { return `${this.assets}/${path}`; }

  use(category: StoryAssetCategory, path: string): void {
    this.used.set(`${category}\u0000${path}`, {category, path});
  }

  async loadSize(path: string): Promise<readonly [number, number] | undefined> {
    if (!this.sizes.has(path)) {
      try {
        const header = await readImageHeader(join(this.game, ...path.split("/")));
        this.sizes.set(path, [header.width, header.height]);
      } catch { this.sizes.set(path, undefined); }
    }
    return this.sizes.get(path);
  }

  rule(kind: Parameters<typeof ruleImage>[0]): string {
    const path = `${this.assets}/_rules/px-${kind}.png`;
    this.generated.set(path, {category: "rule", bytes: () => ruleImage(kind)});
    return path;
  }

  solid(color: string): string {
    const path = `${this.assets}/_solid/${color.replace(/^#/u, "").toLowerCase()}.png`;
    this.generated.set(path, {category: "bg", bytes: () => solidImage(color)});
    return path;
  }

  async copyAll(): Promise<void> {
    for (const {category, path} of this.used.values())
      await this.project.add(category, join(this.game, ...path.split("/")), this.projectPath(path));
    for (const [path, {category, bytes}] of this.generated) await this.project.generate(category, path, bytes());
  }

  /** The Story name of a used game file. */
  name(category: StoryAssetCategory, path: string): string { return this.project.short(category, this.projectPath(path)); }

  /** The Story name of a generated file (project path). */
  generatedName(category: StoryAssetCategory, path: string): string { return this.project.short(category, path); }

  readable(category: StoryAssetCategory, path: string): boolean { return playerReads(category, path); }
}

function keyword(args: readonly string[], name: string): string | undefined {
  for (const arg of args) {
    const match = new RegExp(`^${name}\\s*=\\s*(.+)$`, "su").exec(arg);
    if (match !== null) return match[1]!.trim();
  }
  return undefined;
}

/** `Character("Eileen", color="#c8ffc8", kind=nvl, ...)` -> the parts Story can use. */
export function parseCharacter(variable: string, expression: string, at: string,
  known: ReadonlyMap<string, RenpyCharacter>): RenpyCharacter | undefined {
  const call = callExpression(expression);
  if (call === undefined) return undefined;
  const base = call.name.replace(/^store\./u, "");
  if (!["Character", "DynamicCharacter", "NVLCharacter", "ADVCharacter"].includes(base)) return undefined;
  const args = splitArguments(call.args);
  const positional = args.filter((arg) => !/^\w+\s*=/u.test(arg));
  const kind = keyword(args, "kind");
  const parent = kind === undefined ? undefined : known.get(kind);
  const nameText = positional[0] ?? keyword(args, "name");
  const literal = nameText === undefined ? undefined : pythonLiteral(nameText);
  const text = (name: string) => {
    const value = keyword(args, name);
    const parsed = value === undefined ? undefined : pythonLiteral(value);
    return typeof parsed === "string" ? parsed : undefined;
  };
  const dynamic = base === "DynamicCharacter" || keyword(args, "dynamic") === "True";
  const name = dynamic ? (typeof literal === "string" ? `[${literal}]` : undefined)
    : literal === null ? null : typeof literal === "string" ? literal : parent?.name;
  const color = text("who_color") ?? text("color") ?? parent?.color;
  const prefix = text("what_prefix") ?? parent?.prefix;
  const suffix = text("what_suffix") ?? parent?.suffix;
  const image = text("image") ?? parent?.image;
  return {variable, name, ...(color === undefined ? {} : {color}), ...(prefix === undefined ? {} : {prefix}),
    ...(suffix === undefined ? {} : {suffix}), ...(image === undefined ? {} : {image}),
    nvl: base === "NVLCharacter" || kind === "nvl" || parent?.nvl === true, dynamic, at};
}

/** `image eileen happy = "eileen_happy.png"` (or Solid, or anything else, reported). */
export function parseImage(node: RpyNode, media: RenpyMedia): RenpyImage | undefined {
  const match = /^image\s+([^=:]+?)\s*(=\s*(.+)|:)$/su.exec(node.text);
  if (match === null) return undefined;
  const words = match[1]!.trim().split(/\s+/u);
  const at = `${node.file}:${node.line}`;
  const base = {tag: words[0]!, attributes: words.slice(1), at};
  if (match[3] === undefined) {
    // An ATL image: its first displayable line stands in for it.
    const first = node.children.find((child) => readString(child.text, 0) !== undefined);
    const file = first === undefined ? undefined : readString(first.text, 0)!.value;
    const found = file === undefined ? undefined : media.find(file, ["images/"]);
    return found === undefined ? {...base, unsupported: "an ATL image"} : {...base, file: found, unsupported: "an ATL image (its first picture is shown)"};
  }
  const expression = match[3].trim();
  const literal = pythonLiteral(expression);
  if (typeof literal === "string") {
    const found = media.find(literal, ["images/"]);
    return found === undefined ? {...base, unsupported: `${literal} is not in the game folder`} : {...base, file: found};
  }
  const call = callExpression(expression);
  if (call !== undefined && /^(?:Solid|Color)$/u.test(call.name)) {
    const color = pythonLiteral(splitArguments(call.args)[0] ?? "");
    if (typeof color === "string" && /^#(?:[0-9a-f]{3}|[0-9a-f]{4}|[0-9a-f]{6}|[0-9a-f]{8})$/iu.test(color)) {
      let hex = color.slice(1);
      if (hex.length <= 4) hex = Array.from(hex, (digit) => digit + digit).join("");
      return {...base, solid: `#${hex.toLowerCase()}`};
    }
  }
  return {...base, unsupported: `${call?.name ?? "an expression"} image`};
}

/** `layeredimage eileen:` with always/group/attribute lines; conditions and transforms are reported. */
export function parseLayeredImage(node: RpyNode, media: RenpyMedia, lookup: ImageFiles,
  unsupported: (at: string, what: string) => void): LayeredImage | undefined {
  const match = /^layeredimage\s+([\w ]+?)\s*:$/u.exec(node.text);
  if (match === null) return undefined;
  const tag = match[1]!.trim().split(/\s+/u)[0]!;
  const always: string[] = [];
  const attributes: LayeredAttribute[] = [];
  const displayable = (text: string | undefined, fallback: string): string | undefined => {
    const reference = text === undefined ? fallback : (pythonLiteral(text) as string | undefined) ?? text;
    if (typeof reference !== "string") return undefined;
    return reference.includes(".") ? media.find(reference, ["images/"]) : lookup(reference);
  };
  const attribute = (child: RpyNode, group: string | undefined) => {
    const parsed = /^attribute\s+(\w+)((?:\s+default)?)\s*(.*?)\s*:?$/u.exec(child.text);
    if (parsed === null) { unsupported(`${child.file}:${child.line}`, child.text); return; }
    const name = parsed[1]!;
    const rest = parsed[3]!.trim();
    const auto = group === undefined ? `${tag}_${name}` : `${tag}_${group}_${name}`;
    const file = displayable(rest === "" ? undefined : rest, auto) ??
      (child.children[0] === undefined ? undefined : displayable(child.children[0].text, auto));
    attributes.push({group, name, isDefault: parsed[2]!.trim() === "default", file});
    if (file === undefined) unsupported(`${child.file}:${child.line}`, `attribute ${name}: no image found`);
  };
  for (const child of node.children) {
    if (/^always\b/u.test(child.text)) {
      const rest = child.text.replace(/^always\s*:?/u, "").trim();
      const file = displayable(rest === "" ? child.children[0]?.text : rest, `${tag}_always`);
      if (file !== undefined) always.push(file);
      else unsupported(`${child.file}:${child.line}`, child.text);
    } else if (/^group\s+/u.test(child.text)) {
      const group = /^group\s+(\w+)/u.exec(child.text)![1]!;
      if (/\bauto\b/u.test(child.text)) {
        const prefix = `${tag}_${group}_`.toLowerCase();
        for (const file of media.files) {
          const stem = file.slice(file.lastIndexOf("/") + 1).replace(/\.[^.]+$/u, "").toLowerCase();
          if (/^images\//iu.test(file) && stem.startsWith(prefix) && !child.children.some((item) => item.text.includes(` ${stem.slice(prefix.length)}`)))
            attributes.push({group, name: stem.slice(prefix.length), isDefault: false, file});
        }
      }
      for (const item of child.children) {
        if (/^attribute\s/u.test(item.text)) attribute(item, group);
        else unsupported(`${item.file}:${item.line}`, item.text);
      }
    } else if (/^attribute\s/u.test(child.text)) attribute(child, undefined);
    else unsupported(`${child.file}:${child.line}`, child.text);
  }
  return {tag, always, attributes, at: `${node.file}:${node.line}`};
}

/** The layers of a layered image for some attributes: always, then each group's choice (or default). */
export function layeredSelection(image: LayeredImage, wanted: readonly string[]): {attributes: string[]; files: string[]} | undefined {
  const chosen: LayeredAttribute[] = [];
  const groups = new Set<string | undefined>();
  for (const name of wanted) {
    const found = image.attributes.find((item) => item.name === name);
    if (found === undefined) return undefined;
    chosen.push(found);
    if (found.group !== undefined) groups.add(found.group);
  }
  for (const item of image.attributes)
    if (item.isDefault && item.group !== undefined && !groups.has(item.group)) { chosen.push(item); groups.add(item.group); }
  const order = (item: LayeredAttribute) => image.attributes.indexOf(item);
  chosen.sort((left, right) => order(left) - order(right));
  return {attributes: chosen.map((item) => item.name), files: chosen.flatMap((item) => item.file === undefined ? [] : [item.file])};
}
