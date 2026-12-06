// Warns about Story, UI and locale-string characters that no font of the
// locale's fontChain can draw. The Player would show them as empty boxes (tofu), which nothing else
// catches before players see it: a Japanese name such as 凪 in a Traditional
// Chinese font is a typical case.
import {readFile} from "node:fs/promises";
import {join} from "node:path";
import type {AuthoringDiagnostic, BuildArtifact} from "@prisx/prismatix-authoring-sdk";
import {stockFontFolder, stockFontFor} from "./locale-fonts.js";

/** Sorted, merged [first, last] code point ranges a font maps to glyphs. */
type Coverage = readonly (readonly [number, number])[];

function u16(view: DataView, offset: number): number { return view.getUint16(offset); }
function u32(view: DataView, offset: number): number { return view.getUint32(offset); }

/** Reads the cmap of a TrueType/OpenType font (or the first face of a collection). */
export function fontCoverage(bytes: Uint8Array): Coverage | undefined {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (bytes.byteLength < 12) return undefined;
  let base = 0;
  if (u32(view, 0) === 0x74746366 /* ttcf */) base = u32(view, 12);
  const tables = u16(view, base + 4);
  let cmap = -1;
  for (let index = 0; index < tables; index += 1) {
    const record = base + 12 + index * 16;
    if (u32(view, record) === 0x636d6170 /* cmap */) cmap = u32(view, record + 8);
  }
  if (cmap < 0) return undefined;
  const ranges: [number, number][] = [];
  const subtables = u16(view, cmap + 2);
  // Prefer the full-repertoire format 12 table; format 4 covers the BMP.
  let best = -1;
  let bestFormat = 0;
  for (let index = 0; index < subtables; index += 1) {
    const offset = cmap + u32(view, cmap + 4 + index * 8 + 4);
    const format = u16(view, offset);
    if ((format === 12 && bestFormat !== 12) || (format === 4 && bestFormat === 0)) {
      best = offset;
      bestFormat = format;
    }
  }
  if (best < 0) return undefined;
  if (bestFormat === 12) {
    const groups = u32(view, best + 12);
    for (let index = 0; index < groups; index += 1) {
      const group = best + 16 + index * 12;
      if (u32(view, group + 8) !== 0) ranges.push([u32(view, group), u32(view, group + 4)]);
    }
  } else {
    const segments = u16(view, best + 6) / 2;
    const ends = best + 14;
    const starts = ends + segments * 2 + 2;
    const deltas = starts + segments * 2;
    const rangeOffsets = deltas + segments * 2;
    for (let index = 0; index < segments; index += 1) {
      const end = u16(view, ends + index * 2);
      const start = u16(view, starts + index * 2);
      const delta = u16(view, deltas + index * 2);
      const rangeOffset = u16(view, rangeOffsets + index * 2);
      if (start === 0xffff) continue;
      // Code points whose glyph id comes out 0 are unmapped.
      let runStart = -1;
      for (let code = start; code <= end; code += 1) {
        let glyph: number;
        if (rangeOffset === 0) glyph = (code + delta) & 0xffff;
        else {
          const address = rangeOffsets + index * 2 + rangeOffset + (code - start) * 2;
          glyph = address + 1 < bytes.byteLength ? u16(view, address) : 0;
          if (glyph !== 0) glyph = (glyph + delta) & 0xffff;
        }
        if (glyph !== 0 && runStart < 0) runStart = code;
        if ((glyph === 0 || code === end) && runStart >= 0) {
          ranges.push([runStart, glyph === 0 ? code - 1 : code]);
          runStart = -1;
        }
      }
    }
  }
  ranges.sort((left, right) => left[0] - right[0]);
  return ranges;
}

function covers(coverage: Coverage, code: number): boolean {
  let low = 0;
  let high = coverage.length - 1;
  while (low <= high) {
    const middle = (low + high) >> 1;
    const [first, last] = coverage[middle]!;
    if (code < first) high = middle - 1;
    else if (code > last) low = middle + 1;
    else return true;
  }
  return false;
}

// Characters every renderer handles without a glyph, or that never draw.
function ignorable(code: number): boolean {
  return code < 0x80 || code === 0x3000 || (code >= 0xfe00 && code <= 0xfe0f) ||
    (code >= 0x200b && code <= 0x200f) || code === 0xfeff;
}


/** Where a project's UI text comes from, for the UI part of the check. */
export interface GlyphUiInput {
  /** Compiled UI scenes and components by package path. */
  readonly documents: Readonly<Record<string, unknown>>;
  /** The authored TSX position of a node, by document and node index. */
  readonly nodeSpans?: ReadonlyMap<string, ReadonlyMap<number, {readonly path: string;
    readonly start: {readonly line: number}}>>;
}

interface TextUse {
  readonly text: string;
  readonly where: string;
  /** A font tried before the locale's fontChain (a node's own font). */
  readonly font?: string;
}

function record(value: unknown): Record<string, unknown> | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
}

// Text a UI node draws with a font: Label and Button text, a TextField's
// placeholder, RichTextLabel markup. SpriteText draws image glyphs.
function uiTexts(ui: GlyphUiInput): TextUse[] {
  const uses: TextUse[] = [];
  for (const [path, document] of Object.entries(ui.documents).sort(([left], [right]) =>
    left < right ? -1 : left > right ? 1 : 0)) {
    const scene = record(document);
    if ((scene?.format !== "PrismatiXUIScene" && scene?.format !== "PrismatiXUIComponent") ||
        !Array.isArray(scene.nodes)) continue;
    for (const [index, value] of scene.nodes.entries()) {
      const node = record(value);
      if (node === undefined || node.runtimeType === "SpriteText") continue;
      const properties = record(node.runtimeProperties) ?? {};
      const span = ui.nodeSpans?.get(path)?.get(index);
      const where = span !== undefined ? `${span.path}:${span.start.line}`
        : `${path} ${typeof node.name === "string" ? node.name : `nodes[${index}]`}`;
      const font = typeof properties.fontPath === "string" ? properties.fontPath : undefined;
      for (const text of [node.text, properties.text, properties.placeholder])
        if (typeof text === "string" && text !== "")
          uses.push({text, where, ...(font === undefined ? {} : {font})});
    }
  }
  return uses;
}

/**
 * Text no font of a locale's fontChain can draw: Story text (dialogue,
 * narration, speakers, choices, chapter titles), UI text (labels, button
 * captions, placeholders; drawn in every locale) and the locale's own
 * `strings`. A node's own `font`, then `player.uiFont`, is tried before the
 * chain. One warning per locale lists each missing character with its first
 * use.
 */
export async function glyphWarnings(artifact: BuildArtifact,
  locales: Readonly<Record<string, unknown>>,
  readProjectFile: (path: string) => Promise<Uint8Array>,
  ui: GlyphUiInput = {documents: {}}): Promise<AuthoringDiagnostic[]> {
  const warnings: AuthoringDiagnostic[] = [];
  const fonts = new Map<string, Coverage | undefined>();
  const coverageOf = async (path: string): Promise<Coverage | undefined> => {
    if (!fonts.has(path)) {
      try { fonts.set(path, fontCoverage(await readProjectFile(path))); }
      catch { fonts.set(path, undefined); }
    }
    return fonts.get(path);
  };
  const settings = record(record(artifact.project)?.settings) ?? {};
  const uiFont = typeof settings["player.uiFont"] === "string" ? settings["player.uiFont"] : undefined;
  const uiUses = uiTexts(ui).map((use) =>
    uiFont === undefined || use.font !== undefined ? use : {...use, font: uiFont});
  for (const [locale, entry] of Object.entries(artifact.localeArtifacts)) {
    let document = record(locales[locale]);
    if (document === undefined) {
      // A single-locale project lists no supportedLocales; read its file.
      try {
        const text = new TextDecoder().decode(await readProjectFile(`Content/Localization/${locale}.json`));
        document = record(JSON.parse(text.replace(/^﻿/u, "")));
      } catch { continue; }
    }
    const chain = Array.isArray(document?.fontChain)
      ? document.fontChain.filter((path): path is string => typeof path === "string") : [];
    if (chain.length === 0) continue;
    const coverages: Coverage[] = [];
    for (const path of chain) {
      const coverage = await coverageOf(path);
      if (coverage !== undefined) coverages.push(coverage);
    }
    if (coverages.length === 0) continue;
    const where = new Map(entry.sourceMap.mappings.map((mapping) =>
      [mapping.operationId, `${mapping.sourceUri}:${mapping.startLine}`]));
    const uses: TextUse[] = [];
    for (const operation of entry.runtimeIr.operations) {
      const args = operation.arguments as Record<string, unknown>;
      for (const key of ["text", "speaker", "title"]) {
        const value = args[key];
        if (typeof value === "string")
          uses.push({text: value, where: where.get(operation.operationId) ?? operation.operationId});
      }
    }
    uses.push(...uiUses);
    for (const [key, value] of Object.entries(record(document?.strings) ?? {}))
      if (typeof value === "string") uses.push({text: value, where: `strings.${key}`});
    const missing = new Map<string, string>();
    for (const use of uses) {
      const own = use.font === undefined ? undefined : await coverageOf(use.font);
      for (const character of use.text) {
        const code = character.codePointAt(0)!;
        if (ignorable(code) || missing.has(character)) continue;
        if (own !== undefined && covers(own, code)) continue;
        if (!coverages.some((coverage) => covers(coverage, code)))
          missing.set(character, use.where);
      }
    }
    if (missing.size > 0) {
      // The one step that fixes it: the language's own stock font when it
      // has every missing character, else a font the author adds.
      const stock = stockFontFor(locale);
      const stockCoverage = stock === undefined || chain.includes(`Content/Fonts/${stock.file}`) ? undefined
        : await readFile(join(stockFontFolder, stock.file)).then((bytes) => fontCoverage(new Uint8Array(bytes)), () => undefined);
      const fixable = stock !== undefined && stockCoverage !== undefined &&
        [...missing.keys()].every((character) => covers(stockCoverage, character.codePointAt(0)!));
      warnings.push({severity: "warning", code: "PXCLI1060",
        message: `${missing.size} character(s) would show as empty boxes in ${locale}: no font of its fontChain has them`,
        hint: fixable
          ? `Run \`prismatix add fonts\` to give ${locale} ${stock!.name}, which has them.`
          : `Add a font that has them to "fontChain" in Content/Localization/${locale}.json.`,
        details: [...missing].slice(0, 40).map(([character, first]) =>
          `${character} U+${character.codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")} first at ${first}`)
          .join("\n")} as AuthoringDiagnostic);
    }
  }
  return warnings;
}
