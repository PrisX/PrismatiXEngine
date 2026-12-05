// The stock fonts each language gets without its author thinking about it:
// Noto Sans TC, SC, JP or KR (variable, Regular to Black in one file; the
// Player draws Regular for reading text and the font's own Bold for names,
// buttons and [b]). `create`, the importers and `prismatix add fonts` put the
// font of every supported locale in Content/Fonts and first in its fontChain,
// so Traditional Chinese, Simplified Chinese, Japanese and Korean each show
// their own glyph shapes, also side by side in one game. The files are the
// upstream Noto Sans CJK 2.004 bytes (templates/fonts/PROVENANCE.json).
import {createHash} from "node:crypto";
import {copyFile, mkdir, readFile, stat, writeFile} from "node:fs/promises";
import {join} from "node:path";
import {fileURLToPath} from "node:url";

export interface StockFont {
  /** File name in templates/fonts and in the project's Content/Fonts. */
  readonly file: string;
  readonly name: string;
  readonly script: string;
  /** The project's asset id for it (prismatix.json `assets`). */
  readonly assetId: string;
}

const fonts = {
  tc: {file: "NotoSansTC-VF.ttf", name: "Noto Sans TC", script: "Traditional Chinese", assetId: "30000000-0000-4000-8000-000000000001"},
  jp: {file: "NotoSansJP-VF.ttf", name: "Noto Sans JP", script: "Japanese and Latin", assetId: "30000000-0000-4000-8000-000000000002"},
  sc: {file: "NotoSansSC-VF.ttf", name: "Noto Sans SC", script: "Simplified Chinese", assetId: "30000000-0000-4000-8000-000000000003"},
  kr: {file: "NotoSansKR-VF.ttf", name: "Noto Sans KR", script: "Korean", assetId: "30000000-0000-4000-8000-000000000004"},
} as const satisfies Record<string, StockFont>;

export const stockFontFolder = fileURLToPath(new URL("../../templates/fonts/", import.meta.url));
const licenseAsset = {id: "40000000-0000-4000-8000-000000000001", name: "Font license", kind: "license",
  source: "Content/Fonts/OFL-1.1.txt"};

/**
 * The stock font for a locale: Traditional Chinese for zh-TW/HK/MO and
 * Hant, Simplified for other Chinese, Japanese for ja, Korean for ko; Noto
 * Sans JP also for Latin-script and every other language (it has full Latin
 * and is the smallest of them).
 */
export function stockFontFor(locale: string): StockFont | undefined {
  const tag = locale.toLowerCase();
  const [language] = tag.split("-");
  if (language === "zh") return /-(?:tw|hk|mo|hant)\b/u.test(tag) ? fonts.tc : fonts.sc;
  if (language === "ko") return fonts.kr;
  return fonts.jp;
}

export function isStockFontPath(path: string): boolean {
  return Object.values(fonts).some((font) => path === `Content/Fonts/${font.file}`);
}

type Json = Record<string, unknown>;

async function exists(path: string): Promise<boolean> {
  return await stat(path).then(() => true, () => false);
}

async function sha256(path: string): Promise<string> {
  return createHash("sha256").update(await readFile(path)).digest("hex");
}

/** The ASSET_PROVENANCE.md `## Font` section for the stock fonts in a project. */
export async function fontProvenance(present: readonly StockFont[], folder = stockFontFolder): Promise<string> {
  const lines = [];
  for (const font of present)
    lines.push(`\`Content/Fonts/${font.file}\` is ${font.name} (${font.script}), the variable Noto Sans CJK ` +
      `2.004 from https://github.com/notofonts/noto-cjk, under SIL Open Font License 1.1. SHA-256 ` +
      `\`${await sha256(join(folder, font.file))}\`.`);
  lines.push("Keep `Content/Fonts/OFL-1.1.txt` with the fonts: `prismatix release` ships it in the game's " +
    "Notices/licenses/project/ and the Licenses screen shows it.");
  return lines.join("\n\n");
}

export interface LocaleFontsResult {
  /** Fonts copied into Content/Fonts. */
  readonly added: readonly string[];
  /** Locales whose fontChain now starts with their stock font. */
  readonly chained: readonly string[];
}

/**
 * Puts the stock font of every locale in place: the file in Content/Fonts,
 * its asset (and the OFL's) in prismatix.json, and the font in the locale's
 * fontChain: first when the chain is empty or holds only stock fonts (a
 * language's own font replaces another language's), otherwise after the
 * author's fonts, as their fallback.
 */
export async function ensureLocaleFonts(project: string, locales: readonly string[]): Promise<LocaleFontsResult> {
  const manifestPath = join(project, "prismatix.json");
  const manifest = JSON.parse((await readFile(manifestPath, "utf8")).replace(/^﻿/u, "")) as Json;
  const assets = Array.isArray(manifest.assets) ? [...manifest.assets as Json[]] : [];
  const added: string[] = [];
  const chained: string[] = [];
  const used = new Set<StockFont>();
  for (const locale of locales) {
    const font = stockFontFor(locale);
    if (font === undefined) continue;
    used.add(font);
    const path = `Content/Fonts/${font.file}`;
    const target = join(project, "Content", "Fonts", font.file);
    if (!await exists(target)) {
      await mkdir(join(project, "Content", "Fonts"), {recursive: true});
      await copyFile(join(stockFontFolder, font.file), target);
      added.push(path);
    }
    if (!assets.some((asset) => asset.source === path)) {
      // Fonts sit with the pictures and fonts, before licences and provenance.
      const at = assets.findIndex((asset) => asset.kind === "license" || asset.kind === "provenance");
      // A project made by an older starter may hold another font under the
      // stock id: this font then takes an id of its own from its path.
      let id = font.assetId;
      for (let salt = 0; assets.some((asset) => asset.id === id); salt += 1)
        id = `30000000-0000-4000-8000-${createHash("sha256").update(`${path}:${salt}`).digest("hex").slice(0, 12)}`;
      assets.splice(at < 0 ? assets.length : at, 0, {id, name: font.name, kind: "font", source: path});
    }
    const localePath = join(project, "Content", "Localization", `${locale}.json`);
    const text = await readFile(localePath, "utf8").catch(() => undefined);
    if (text === undefined) continue;
    const document = JSON.parse(text.replace(/^﻿/u, "")) as Json;
    const chain = Array.isArray(document.fontChain)
      ? (document.fontChain as unknown[]).filter((entry): entry is string => typeof entry === "string") : [];
    const next = chain.every(isStockFontPath) ? [path]
      : chain.includes(path) ? chain : [...chain, path];
    if (JSON.stringify(next) !== JSON.stringify(chain)) {
      document.fontChain = next;
      await writeFile(localePath, `${JSON.stringify(document, null, 2)}\n`, "utf8");
      chained.push(locale);
    }
  }
  if (used.size > 0) {
    if (!await exists(join(project, "Content", "Fonts", "OFL-1.1.txt")))
      await copyFile(join(stockFontFolder, "OFL-1.1.txt"),
        join(project, "Content", "Fonts", "OFL-1.1.txt"));
    if (!assets.some((asset) => asset.source === licenseAsset.source)) assets.push({...licenseAsset});
  }
  if (JSON.stringify(assets) !== JSON.stringify(manifest.assets ?? [])) {
    // Keep the starter's one-asset-per-line layout readable: rewrite the array only.
    manifest.assets = assets;
    await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`, "utf8");
  }
  // The provenance names every stock font the project carries.
  const provenancePath = join(project, "ASSET_PROVENANCE.md");
  const provenance = await readFile(provenancePath, "utf8").catch(() => undefined);
  const heading = provenance === undefined ? null : /^## Font\r?\n/mu.exec(provenance);
  if (provenance !== undefined && heading !== null) {
    const present: StockFont[] = [];
    for (const font of Object.values(fonts))
      if (await exists(join(project, "Content", "Fonts", font.file))) present.push(font);
    const next = provenance.indexOf("\n## ", heading.index + 1);
    const updated = `${provenance.slice(0, heading.index)}## Font\n\n${await fontProvenance(present)}\n` +
      (next < 0 ? "" : `\n${provenance.slice(next + 1)}`);
    if (updated !== provenance) await writeFile(provenancePath, updated, "utf8");
  }
  return {added, chained};
}
