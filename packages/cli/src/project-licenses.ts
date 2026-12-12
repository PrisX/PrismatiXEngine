/**
 * The game's own licences in a release: the licence assets the project lists
 * (its fonts', its art's) and its extensions' licence files go to
 * `Notices/licenses/project/`, which the Licenses screen shows; a shipped
 * font with no licence beside it is a warning that says what the font's own
 * name table claims (licence, holder), so the author can add the right text.
 */
import {copyFile, mkdir, readFile, rm} from "node:fs/promises";
import {basename, join, resolve} from "node:path";

import type {ExtensionManifest} from "@prisx/prismatix-authoring-sdk";

import {extensionLicenceFiles} from "./extension-native.js";

/** What a font's name table says about itself (OpenType name IDs 0, 1, 13, 14, 16). */
export interface FontNames {
  readonly copyright?: string;
  readonly family?: string;
  readonly licence?: string;
  readonly licenceUrl?: string;
}

function utf16be(bytes: Uint8Array): string {
  let text = "";
  for (let at = 0; at + 1 < bytes.length; at += 2) text += String.fromCharCode((bytes[at]! << 8) | bytes[at + 1]!);
  return text;
}

/**
 * Reads a TrueType/OpenType font's (or a collection's first font's) name
 * table: Windows Unicode English records first, then any Unicode or Mac
 * Roman one. Nothing for a file that is not an sfnt (WOFF, a broken file).
 */
export function readFontNames(data: Uint8Array): FontNames | undefined {
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const u16 = (at: number) => at + 2 <= data.length ? view.getUint16(at) : undefined;
  const u32 = (at: number) => at + 4 <= data.length ? view.getUint32(at) : undefined;
  let font = 0;
  if (u32(0) === 0x74746366) font = u32(12) ?? data.length; // "ttcf": its first font
  const tag = u32(font);
  if (tag !== 0x00010000 && tag !== 0x4f54544f && tag !== 0x74727565) return undefined;
  const tables = u16(font + 4) ?? 0;
  let name: number | undefined;
  for (let index = 0; index < tables; index++) {
    const record = font + 12 + index * 16;
    if (u32(record) === 0x6e616d65) name = u32(record + 8);
  }
  if (name === undefined) return undefined;
  const count = u16(name + 2) ?? 0, strings = name + (u16(name + 4) ?? 0);
  const found = new Map<number, {rank: number; text: string}>();
  for (let index = 0; index < count; index++) {
    const record = name + 6 + index * 12;
    const platform = u16(record), encoding = u16(record + 2), language = u16(record + 4), id = u16(record + 6);
    const length = u16(record + 8), offset = u16(record + 10);
    if (platform === undefined || id === undefined || length === undefined || offset === undefined) break;
    if (![0, 1, 13, 14, 16].includes(id) || strings + offset + length > data.length) continue;
    const bytes = data.subarray(strings + offset, strings + offset + length);
    let rank: number, text: string;
    if (platform === 3 && (encoding === 1 || encoding === 10)) { rank = language === 0x409 ? 0 : 1; text = utf16be(bytes); }
    else if (platform === 0) { rank = 2; text = utf16be(bytes); }
    else if (platform === 1 && encoding === 0) { rank = 3; text = String.fromCharCode(...bytes); }
    else continue;
    const previous = found.get(id);
    if (previous === undefined || rank < previous.rank) found.set(id, {rank, text: text.trim()});
  }
  const value = (id: number) => found.get(id)?.text || undefined;
  const names: {copyright?: string; family?: string; licence?: string; licenceUrl?: string} = {};
  const copyright = value(0), family = value(16) ?? value(1), licence = value(13), licenceUrl = value(14);
  if (copyright !== undefined) names.copyright = copyright;
  if (family !== undefined) names.family = family;
  if (licence !== undefined) names.licence = licence;
  if (licenceUrl !== undefined) names.licenceUrl = licenceUrl;
  return names;
}

interface Asset {readonly kind: string; readonly source: string}

function assets(project: {readonly assets?: readonly unknown[]}): Asset[] {
  return (project.assets ?? []).flatMap((value) => {
    const item = value as {kind?: unknown; source?: unknown} | null;
    return item !== null && typeof item === "object" && typeof item.kind === "string" && typeof item.source === "string"
      ? [{kind: item.kind, source: item.source.split("\\").join("/")}] : [];
  });
}

const folderOf = (path: string) => path.includes("/") ? path.slice(0, path.lastIndexOf("/")) : "";
const stemOf = (path: string) => basename(path).replace(/\.[^.]+$/u, "");
const simple = (text: string) => text.toLowerCase().replace(/[^\p{L}\p{N}]+/gu, "");

/** One sentence for a font with no licence beside it, from what its name table claims. */
export function fontLicenceWarning(font: string, names: FontNames | undefined): string {
  const stem = stemOf(font);
  const claims = `${names?.licence ?? ""} ${names?.licenceUrl ?? ""}`;
  const holder = names?.copyright === undefined ? "" : ` Its copyright line: "${names.copyright}".`;
  if (/open font licen[cs]e|openfontlicense|scripts\.sil\.org\/ofl|\bOFL\b/iu.test(claims))
    return `Warning: ${font} ships without its licence: its name table says it is under the SIL Open Font ` +
      `License 1.1.${holder} Put the OFL text with that copyright line next to it (for example ` +
      `${folderOf(font) === "" ? "" : `${folderOf(font)}/`}${stem}-OFL.txt) and list it in prismatix.json's assets ` +
      `as a "license"; release then ships it in Notices/licenses/project/`;
  if (names?.licence !== undefined)
    return `Warning: ${font} ships without its licence: its name table says "${names.licence.slice(0, 160)}".${holder} ` +
      `Put that licence next to it and list it in prismatix.json's assets as a "license"`;
  return `Warning: ${font} ships without a licence, and its name table names none.${holder} Ask its author for the ` +
    `licence, put it next to the font and list it in prismatix.json's assets as a "license"`;
}

/** Fonts the project ships with no licence asset beside them: one warning each. */
export async function fontLicenceWarnings(root: string, project: {readonly assets?: readonly unknown[]}): Promise<string[]> {
  const listed = assets(project);
  const licences = await Promise.all(listed.filter((asset) => asset.kind === "license").map(async (asset) =>
    ({...asset, text: simple(await readFile(join(root, ...asset.source.split("/")), "utf8").catch(() => ""))})));
  const warnings: string[] = [];
  for (const font of listed.filter((asset) => asset.kind === "font")) {
    const data = await readFile(join(root, ...font.source.split("/"))).catch(() => undefined);
    if (data === undefined) continue;
    const names = readFontNames(new Uint8Array(data));
    const stem = simple(stemOf(font.source));
    const family = names?.family === undefined ? undefined : simple(names.family);
    // A licence beside it that is its own: named after the font, or naming its family.
    const covered = licences.some((licence) => folderOf(licence.source) === folderOf(font.source) &&
      (simple(stemOf(licence.source)).startsWith(stem) || (family !== undefined && family !== "" && licence.text.includes(family)) ||
        (stem !== "" && licence.text.includes(stem))));
    if (!covered) warnings.push(fontLicenceWarning(font.source, names));
  }
  return warnings;
}

/** The folder, inside a package's data root, that holds the game's own licences. */
export const PROJECT_LICENCES_FOLDER = "Notices/licenses/project";

/**
 * Copies the project's licence assets and its extensions' licence files
 * (a LICENSE, COPYING or NOTICE next to the manifest, script or native)
 * into `<dataRoot>/Notices/licenses/project/` (flat, as the Licenses screen
 * lists it: by file name, or by its path when two share a name). Returns the
 * copied paths and one warning per native extension that ships libraries
 * without a licence file; a script extension without one is its author's own
 * code.
 */
export async function stageProjectLicences(root: string, project: {readonly assets?: readonly unknown[]},
  dataRoot: string, extensions: readonly {readonly manifestPath: string; readonly manifest: ExtensionManifest}[] = []):
  Promise<{copied: string[]; warnings: string[]}> {
  const sources: {source: string; path: string}[] = assets(project).filter((asset) => asset.kind === "license")
    .map((asset) => ({source: join(root, ...asset.source.split("/")), path: asset.source}));
  const warnings: string[] = [];
  for (const {manifestPath, manifest} of extensions) {
    const files = await extensionLicenceFiles(root, manifestPath);
    if (files.length === 0 && manifest.native !== undefined)
      warnings.push(`Warning: the native extension ${manifest.id} ships libraries without a licence: put its LICENSE ` +
        `next to ${manifestPath}; release then ships it with its libraries and in Notices/licenses/project/`);
    // A licence file the project also lists as a licence asset is copied once.
    for (const file of files)
      if (!sources.some((listed) => resolve(listed.source) === resolve(file)))
        sources.push({source: file, path: `extension-${manifest.id.split("/").join("-")}-${basename(file)}`});
  }
  const folder = join(dataRoot, ...PROJECT_LICENCES_FOLDER.split("/"));
  await rm(folder, {recursive: true, force: true});
  const counts = new Map<string, number>();
  for (const {path} of sources) counts.set(basename(path).toLowerCase(), (counts.get(basename(path).toLowerCase()) ?? 0) + 1);
  const copied: string[] = [];
  for (const {source, path} of sources) {
    const name = counts.get(basename(path).toLowerCase())! > 1 ? path.split("/").join("-") : basename(path);
    await mkdir(folder, {recursive: true});
    try { await copyFile(source, join(folder, name)); }
    catch { warnings.push(`Warning: the licence ${path} could not be copied into the game; check that it exists`); continue; }
    copied.push(`${PROJECT_LICENCES_FOLDER}/${name}`);
  }
  return {copied, warnings};
}
