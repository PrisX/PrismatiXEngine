// A layered PSD as layered portraits (.pxportrait): an artist's character
// file, its outfits and faces, without slicing it by hand.
//
// The conventions (docs/story-reference.md, "Layered portraits from a PSD"):
// - a group named `*name` is a set: one of its children shows at a time,
//   each child (a layer or a group) an option named as it is; the option
//   visible in the PSD is the default;
// - the set named face, expression, 表情, 顔, 表情差分, 脸 or 臉 holds the
//   expressions; every other set belongs to the body (outfits, poses), and
//   each combination of one option per set and one expression is a
//   portrait, named by its options (`school_smile`);
// - outside sets a layer or group shows when its eye is on in the PSD or
//   its name starts with `!`; a name starting with `#` (notes, sketches,
//   guides) is always left out;
// - an expression may hold groups named blink (目パチ, まばたき, 眨眼) and
//   mouth (口パク, 嘴型): their layers, from the bottom up, are its blink
//   frames (half-closed to closed) and lip-sync frames (ajar to open);
// - clipping masks, layer and group opacity inside an option are baked into
//   its picture; blend modes other than normal are drawn as normal (a
//   warning names the layer).
import {deflateSync} from "node:zlib";

import type {LayeredPortraitDocument, LayeredPortraitFrame, LayeredPortraitLayer} from "./portrait.js";
import type {PsdDocument, PsdGroup, PsdLayer, PsdNode} from "./psd.js";

export interface PsdPortraitOptions {
  /** Project folder the pictures go to, as portraits name them (`Assets/Characters/yuki`). */
  readonly folder: string;
}

export interface PsdPortraitImage {
  /** Project path (`<folder>/layers/...png`). */
  readonly path: string;
  readonly width: number;
  readonly height: number;
  /** RGBA, not premultiplied; `encodePng` writes it. */
  readonly rgba: Uint8Array;
}

export interface PsdPortraitSet {
  /** The set's name without its `*`. */
  readonly name: string;
  readonly role: "body" | "expression";
  readonly options: readonly string[];
  readonly defaultOption: string;
}

export interface PsdPortrait {
  /** `school_smile`: the options, body sets first (in the PSD's order from the bottom), then the expression. */
  readonly name: string;
  readonly options: Readonly<Record<string, string>>;
  readonly document: LayeredPortraitDocument;
}

export interface PsdPortraitResult {
  readonly width: number;
  readonly height: number;
  readonly images: readonly PsdPortraitImage[];
  readonly sets: readonly PsdPortraitSet[];
  readonly portraits: readonly PsdPortrait[];
  /** The portrait the PSD shows as saved. */
  readonly defaultPortrait: string;
  readonly warnings: readonly string[];
}

const expressionSetNames = new Set(["face", "faces", "expression", "expressions", "表情", "顔", "表情差分", "脸", "臉"]);
const blinkNames = new Set(["blink", "目パチ", "まばたき", "眨眼"]);
const mouthNames = new Set(["mouth", "lipsync", "lip-sync", "口パク", "嘴型"]);

const plainName = (node: PsdNode) => node.name.trim();
const isNote = (node: PsdNode) => plainName(node).startsWith("#");
const isSet = (node: PsdNode): boolean => node.kind === "group" && plainName(node).startsWith("*");
const forced = (node: PsdNode) => plainName(node).startsWith("!");
const optionName = (node: PsdNode) => plainName(node).replace(/^[!*]+/u, "").trim() || "unnamed";

/** A file name for a layer: its name, without what paths may not hold. */
function fileStem(name: string): string {
  const stem = name.replace(/[\\/:*?"<>|#!]+/gu, "").replace(/\s+/gu, "-").replace(/^\.+/u, "").trim();
  return stem === "" ? "layer" : stem;
}

/** A picture on the canvas: an RGBA area at (left, top). */
interface Raster {
  left: number;
  top: number;
  width: number;
  height: number;
  rgba: Uint8Array;
}

function blank(width: number, height: number): Raster {
  return {left: 0, top: 0, width, height, rgba: new Uint8Array(width * height * 4)};
}

/** Source-over of a layer onto a canvas-sized raster, optionally only where `clip` is opaque. */
function drawOnto(target: Raster, layer: PsdLayer, opacity: number, clip?: Raster): void {
  const alphaScale = (layer.opacity / 255) * opacity;
  for (let y = 0; y < layer.height; y += 1) {
    const ty = layer.top + y;
    if (ty < 0 || ty >= target.height) continue;
    for (let x = 0; x < layer.width; x += 1) {
      const tx = layer.left + x;
      if (tx < 0 || tx >= target.width) continue;
      const s = (y * layer.width + x) * 4;
      const t = (ty * target.width + tx) * 4;
      let alpha = (layer.rgba[s + 3]! / 255) * alphaScale;
      if (clip) alpha *= clip.rgba[t + 3]! / 255;
      if (alpha <= 0) continue;
      const below = target.rgba[t + 3]! / 255;
      const out = alpha + below * (1 - alpha);
      for (let channel = 0; channel < 3; channel += 1)
        target.rgba[t + channel] = Math.round((layer.rgba[s + channel]! * alpha +
          target.rgba[t + channel]! * below * (1 - alpha)) / out);
      target.rgba[t + 3] = Math.round(out * 255);
    }
  }
}

/** The smallest part of a raster that holds every visible pixel, or null when it is empty. */
function trim(raster: Raster): Raster | null {
  let minX = raster.width, minY = raster.height, maxX = -1, maxY = -1;
  for (let y = 0; y < raster.height; y += 1)
    for (let x = 0; x < raster.width; x += 1)
      if (raster.rgba[(y * raster.width + x) * 4 + 3]! > 0) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
      }
  if (maxX < 0) return null;
  const width = maxX - minX + 1, height = maxY - minY + 1;
  const rgba = new Uint8Array(width * height * 4);
  for (let y = 0; y < height; y += 1)
    rgba.set(raster.rgba.subarray(((minY + y) * raster.width + minX) * 4, ((minY + y) * raster.width + maxX + 1) * 4), y * width * 4);
  return {left: raster.left + minX, top: raster.top + minY, width, height, rgba};
}

export function psdToPortraits(psd: PsdDocument, options: PsdPortraitOptions): PsdPortraitResult {
  const warnings: string[] = [];
  const images: PsdPortraitImage[] = [];
  const usedPaths = new Set<string>();
  const folder = options.folder.replace(/\/+$/u, "");

  const addImage = (raster: Raster, stem: string): {path: string; x: number; y: number; width: number; height: number} => {
    let path = `${folder}/layers/${stem}.png`;
    for (let index = 2; usedPaths.has(path.toLowerCase()); index += 1) path = `${folder}/layers/${stem}-${index}.png`;
    usedPaths.add(path.toLowerCase());
    images.push({path, width: raster.width, height: raster.height, rgba: raster.rgba});
    return {path, x: raster.left, y: raster.top, width: raster.width, height: raster.height};
  };

  /**
   * Draws a node's shown layers (bottom to top) onto a canvas: hidden ones
   * are left out unless `all`, clipped layers are drawn inside the layer
   * they clip to, opacity multiplies down the groups.
   */
  const paint = (nodes: readonly PsdNode[], target: Raster, opacity: number, path: string, all = false): void => {
    let clipBase: Raster | undefined;
    for (const node of nodes) {
      if (isNote(node) || (!all && node.hidden && !forced(node))) {
        if (node.kind === "layer" && !node.clipped) clipBase = undefined;
        continue;
      }
      if (node.kind === "group") {
        if (isSet(node)) warnings.push(`${path}/${plainName(node)}: a set inside an option or frame is drawn as it is shown in the PSD`);
        paint(node.children, target, opacity * (node.opacity / 255), `${path}/${plainName(node)}`);
        clipBase = undefined;
        continue;
      }
      if (node.blendMode !== "norm" && node.blendMode !== "pass")
        warnings.push(`${path}/${plainName(node)}: blend mode "${node.blendMode.trim()}" is drawn as normal`);
      if (node.clipped && clipBase) {
        drawOnto(target, node, opacity, clipBase);
        continue;
      }
      // A layer others may clip to: keep its own shape to clip them by.
      const own = blank(target.width, target.height);
      drawOnto(own, node, 1);
      clipBase = own;
      drawOnto(target, node, opacity);
    }
  };

  const rasterOf = (nodes: readonly PsdNode[], path: string, all = false): Raster | null => {
    const canvas = blank(psd.width, psd.height);
    paint(nodes, canvas, 1, path, all);
    return trim(canvas);
  };

  interface PlainUnit { readonly kind: "plain"; readonly layer: LayeredPortraitLayer }
  interface OptionPicture {
    readonly name: string;
    readonly layer: LayeredPortraitLayer | null;
  }
  interface SetUnit {
    readonly kind: "set";
    readonly name: string;
    readonly role: "body" | "expression";
    readonly options: readonly OptionPicture[];
    readonly defaultOption: string;
  }
  type Unit = PlainUnit | SetUnit;

  const frames = (group: PsdGroup | undefined, path: string, stem: string): LayeredPortraitFrame[] | undefined => {
    if (!group) return undefined;
    const result: LayeredPortraitFrame[] = [];
    group.children.forEach((child, index) => {
      if (isNote(child)) return;
      const raster = rasterOf([child], `${path}/${plainName(group)}`, true);
      if (!raster) return;
      const image = addImage(raster, `${stem}-${fileStem(optionName(group))}${index + 1}`);
      result.push({path: image.path, x: image.x, y: image.y, width: image.width, height: image.height});
    });
    return result.length === 0 ? undefined : result.slice(0, 16);
  };

  const units: Unit[] = [];
  const collect = (nodes: readonly PsdNode[], opacity: number, path: string): void => {
    let pendingClip: PsdNode[] = [];
    const flush = () => {
      if (pendingClip.length === 0) return;
      // A layer and the layers clipped to it: one picture.
      const raster = rasterOf(pendingClip, path);
      const name = optionName(pendingClip[0]!);
      if (raster) {
        const image = addImage(raster, fileStem(name));
        units.push({kind: "plain", layer: {...image, opacity: Math.round(opacity * 255), role: "base"}});
      }
      pendingClip = [];
    };
    for (const node of nodes) {
      if (isNote(node)) continue;
      if (node.kind === "group" && isSet(node)) {
        flush();
        const name = optionName(node);
        const role = expressionSetNames.has(name.toLowerCase()) ? "expression" : "body";
        const children = node.children.filter((child) => !isNote(child));
        if (children.length === 0) { warnings.push(`${path}/${plainName(node)}: a set without options is left out`); continue; }
        const shown = [...children].reverse().find((child) => !child.hidden) ?? children.at(-1)!;
        const pictures: OptionPicture[] = [];
        const names = new Set<string>();
        let shownOption = "";
        for (const child of [...children].reverse()) {
          let option = optionName(child);
          for (let index = 2; names.has(option); index += 1) option = `${optionName(child)}${index}`;
          names.add(option);
          // Frame groups are not part of the expression's own picture.
          const isFrameGroup = (item: PsdNode) => item.kind === "group" && !isSet(item) &&
            (blinkNames.has(optionName(item).toLowerCase()) || mouthNames.has(optionName(item).toLowerCase()));
          const own = child.kind === "group" ? child.children.filter((item) => !(role === "expression" && isFrameGroup(item))) : [child];
          const raster = rasterOf(child.kind === "group" ? own : [child], `${path}/${plainName(node)}/${option}`, child.kind === "layer");
          const stem = role === "expression" ? fileStem(option) : `${fileStem(name)}-${fileStem(option)}`;
          if (!raster) { pictures.push({name: option, layer: null}); continue; }
          const image = addImage(raster, stem);
          const layer: LayeredPortraitLayer = {...image, opacity: Math.round(opacity * (node.opacity / 255) * 255),
            role: role === "expression" ? "expression" : "base"};
          if (role === "expression" && child.kind === "group") {
            const blink = frames(child.children.find((item) => item.kind === "group" && blinkNames.has(optionName(item).toLowerCase())) as PsdGroup | undefined,
              `${path}/${plainName(node)}/${option}`, stem);
            const mouth = frames(child.children.find((item) => item.kind === "group" && mouthNames.has(optionName(item).toLowerCase())) as PsdGroup | undefined,
              `${path}/${plainName(node)}/${option}`, stem);
            pictures.push({name: option, layer: {...layer, ...(blink ? {blink} : {}), ...(mouth ? {mouth} : {})}});
          } else pictures.push({name: option, layer});
          if (child === shown) shownOption = option;
        }
        units.push({kind: "set", name, role, options: pictures, defaultOption: shownOption || pictures[0]!.name});
        continue;
      }
      if (node.hidden && !forced(node)) continue;
      if (node.kind === "group") {
        flush();
        collect(node.children, opacity * (node.opacity / 255), `${path}/${plainName(node)}`);
        continue;
      }
      if (node.clipped && pendingClip.length > 0) { pendingClip.push(node); continue; }
      flush();
      pendingClip = [node];
    }
    flush();
  };
  collect(psd.children, 1, "");

  const sets = units.filter((unit): unit is SetUnit => unit.kind === "set");
  const expressionSets = sets.filter((set) => set.role === "expression");
  if (expressionSets.length > 1)
    warnings.push(`more than one expression set (${expressionSets.map((set) => set.name).join(", ")}); the later ones are body sets`);
  const expression = expressionSets[0];
  const bodySets = sets.filter((set) => set !== expression);

  // Every combination of one option per set.
  let combinations: Record<string, string>[] = [{}];
  for (const set of [...bodySets, ...(expression ? [expression] : [])])
    combinations = combinations.flatMap((chosen) => set.options.map((option) => ({...chosen, [set.name]: option.name})));
  if (combinations.length > 512)
    throw new Error(`the PSD makes ${combinations.length} portraits (one per combination of its sets); keep it under 512`);

  const nameOf = (chosen: Record<string, string>) =>
    [...bodySets, ...(expression ? [expression] : [])].map((set) => chosen[set.name]!).join("_") || "default";
  const portraits: PsdPortrait[] = combinations.map((chosen) => {
    const layers: LayeredPortraitLayer[] = [];
    for (const unit of units) {
      if (unit.kind === "plain") { layers.push(unit.layer); continue; }
      const option = unit.options.find((item) => item.name === chosen[unit.name]);
      if (!option?.layer) continue;
      // A second expression set counts as body.
      if (unit === expression) layers.push(option.layer);
      else {
        const {blink: _blink, mouth: _mouth, ...body} = option.layer;
        layers.push({...body, role: "base"});
      }
    }
    const cleaned = layers.map((layer) => Object.fromEntries(Object.entries(layer).filter(([, value]) => value !== undefined)) as unknown as LayeredPortraitLayer);
    if (cleaned.length === 0) throw new Error(`the portrait ${nameOf(chosen)} has no visible layers`);
    return {name: nameOf(chosen), options: chosen,
      document: {format: "PrismatiXLayeredPortrait", schemaRevision: 1, width: psd.width, height: psd.height, layers: cleaned}};
  });
  const defaults = Object.fromEntries(sets.map((set) => [set.name, set.defaultOption]));
  return {
    width: psd.width, height: psd.height, images, warnings, portraits,
    sets: sets.map((set) => ({name: set.name, role: set === expression ? "expression" : "body",
      options: set.options.map((option) => option.name), defaultOption: set.defaultOption})),
    defaultPortrait: nameOf(defaults),
  };
}

// ---- PNG ------------------------------------------------------------------

const crcTable = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n += 1) {
    let c = n;
    for (let k = 0; k < 8; k += 1) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  return table;
})();

function crc32(bytes: Uint8Array): number {
  let crc = 0xffffffff;
  for (const byte of bytes) crc = crcTable[(crc ^ byte) & 0xff]! ^ (crc >>> 8);
  return (crc ^ 0xffffffff) >>> 0;
}

/** A PNG (8-bit RGBA) of the pixels. */
export function encodePng(width: number, height: number, rgba: Uint8Array): Uint8Array {
  const rows = new Uint8Array((width * 4 + 1) * height);
  for (let y = 0; y < height; y += 1) {
    rows[y * (width * 4 + 1)] = 0;
    rows.set(rgba.subarray(y * width * 4, (y + 1) * width * 4), y * (width * 4 + 1) + 1);
  }
  const chunk = (type: string, data: Uint8Array): Uint8Array => {
    const out = new Uint8Array(12 + data.length);
    const view = new DataView(out.buffer);
    view.setUint32(0, data.length);
    for (let index = 0; index < 4; index += 1) out[4 + index] = type.charCodeAt(index);
    out.set(data, 8);
    view.setUint32(8 + data.length, crc32(out.subarray(4, 8 + data.length)));
    return out;
  };
  const header = new Uint8Array(13);
  const view = new DataView(header.buffer);
  view.setUint32(0, width);
  view.setUint32(4, height);
  header.set([8, 6, 0, 0, 0], 8);
  const parts = [new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]), chunk("IHDR", header),
    chunk("IDAT", new Uint8Array(deflateSync(rows, {level: 9}))), chunk("IEND", new Uint8Array())];
  const total = parts.reduce((sum, part) => sum + part.length, 0);
  const png = new Uint8Array(total);
  let offset = 0;
  for (const part of parts) { png.set(part, offset); offset += part.length; }
  return png;
}
