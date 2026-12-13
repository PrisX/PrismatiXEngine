// `prismatix import psd <file.psd> [project] --character <alias>`: an
// artist's layered PSD as the character's layered portraits. The layers go
// to <folder>/layers/*.png, each combination of outfit and face to
// <folder>/<outfit>_<face>.pxportrait, and the character file lists them as
// its expressions (`[show yuki school_smile]`, `[face yuki smile]`). Running
// it again after the artist edits the PSD rewrites what it wrote and keeps
// the rest of the character file.
import {mkdir, readFile, writeFile} from "node:fs/promises";
import {basename, dirname, extname, join, resolve} from "node:path";

import {encodePng, PsdError, psdToPortraits, readPsd, validateDocument} from "@prisx/prismatix-authoring-sdk";

import {ImportSourceError} from "./foreign/errors.js";

type Json = Record<string, unknown>;

export interface PsdImportOptions {
  readonly psd: string;
  readonly project: string;
  /** The character's Story alias (`yuki`). */
  readonly character: string;
  /** Its display name, for a new character (default: the alias). */
  readonly name?: string;
  /** Where the pictures and portraits go (default Assets/Characters/<alias>). */
  readonly folder?: string;
  readonly log?: (message: string) => void;
}

export interface PsdImportSummary {
  readonly character: string;
  readonly characterFile: string;
  readonly folder: string;
  readonly layers: number;
  readonly portraits: readonly string[];
  readonly defaultPortrait: string;
  readonly sets: readonly {readonly name: string; readonly role: string; readonly options: readonly string[]}[];
  readonly warnings: readonly string[];
  readonly created: readonly string[];
  readonly updated: readonly string[];
}

const aliasPattern = /^[\p{L}\p{N}_][\p{L}\p{N}_.-]*$/u;

async function readJson(path: string): Promise<Json | undefined> {
  const text = await readFile(path, "utf8").catch(() => undefined);
  if (text === undefined) return undefined;
  const value = JSON.parse(text.startsWith("﻿") ? text.slice(1) : text) as unknown;
  if (value === null || typeof value !== "object" || Array.isArray(value)) throw new Error(`${path} must hold a JSON object`);
  return value as Json;
}

/** Writes a file when its content changed; says which list it belongs to. */
async function put(path: string, data: string | Uint8Array, created: string[], updated: string[], shown: string): Promise<void> {
  const before = await readFile(path).catch(() => undefined);
  const bytes = typeof data === "string" ? Buffer.from(data, "utf8") : Buffer.from(data);
  if (before !== undefined && before.equals(bytes)) return;
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, bytes);
  (before === undefined ? created : updated).push(shown);
}

export async function importPsd(options: PsdImportOptions): Promise<PsdImportSummary> {
  const root = resolve(options.project);
  const manifestPath = join(root, "prismatix.json");
  const manifest = await readJson(manifestPath);
  if (manifest === undefined) throw new Error(`${root} is not a PrismatiX project (no prismatix.json)`);
  if (!aliasPattern.test(options.character))
    throw new Error(`--character ${options.character} is not a Story name (letters, digits, _ . -)`);
  const folder = (options.folder ?? `Assets/Characters/${options.character}`).replace(/\\/gu, "/").replace(/\/+$/u, "");
  if (folder.startsWith("/") || /^[A-Za-z]:/u.test(folder) || folder.split("/").includes(".."))
    throw new Error(`--folder ${folder} must be a folder inside the project`);

  let psd;
  try {
    psd = readPsd(new Uint8Array(await readFile(resolve(options.psd))));
  } catch (error) {
    if (error instanceof PsdError) throw new ImportSourceError("PSD", `${basename(options.psd)}: ${error.message}`);
    throw error;
  }
  const result = psdToPortraits(psd, {folder});
  const created: string[] = [];
  const updated: string[] = [];
  for (const image of result.images)
    await put(join(root, ...image.path.split("/")), encodePng(image.width, image.height, image.rgba), created, updated, image.path);
  const expressions: Json[] = [];
  for (const portrait of result.portraits) {
    const checked = validateDocument("portrait", portrait.document, `${folder}/${portrait.name}.pxportrait`);
    if (!checked.valid) throw new Error(`the portrait ${portrait.name} is not valid: ${checked.diagnostics.map((item) => item.message).join("; ")}`);
    const path = `${folder}/${portrait.name}.pxportrait`;
    await put(join(root, ...path.split("/")), `${JSON.stringify(portrait.document, null, 2)}\n`, created, updated, path);
    expressions.push({name: portrait.name, aliases: portrait.name === result.defaultPortrait ? ["default"] : [],
      assetPath: path, thumbnailAssetId: null});
  }

  // The character file: a new one, or the old one with these expressions
  // in place of the ones an earlier import wrote (any others are kept).
  const characters = Array.isArray(manifest.characters) ? manifest.characters as Json[] : [];
  const registered = characters.find((item) => item.alias === options.character);
  const source = typeof registered?.source === "string" ? registered.source : `Characters/${options.character}.pxcharacter`;
  const characterPath = join(root, ...source.split("/"));
  const existing = await readJson(characterPath);
  const kept = Array.isArray(existing?.expressions) ? (existing!.expressions as Json[]).filter((item) =>
    !(typeof item.assetPath === "string" && item.assetPath.startsWith(`${folder}/`) && extname(item.assetPath) === ".pxportrait")) : [];
  const displayName = typeof existing?.displayName === "string" ? existing.displayName
    : typeof registered?.displayName === "string" ? registered.displayName : options.name ?? options.character;
  const character: Json = {
    format: "PrismatiXCharacter", schemaRevision: 1, revision: typeof existing?.revision === "number" ? existing.revision : 1,
    ...existing,
    displayName,
    aliases: Array.isArray(existing?.aliases) ? existing!.aliases : [options.character],
    defaultExpressionId: result.defaultPortrait,
    expressions: [...kept.map((item) => ({...item, aliases: Array.isArray(item.aliases)
      ? (item.aliases as unknown[]).filter((alias) => alias !== "default") : item.aliases})), ...expressions],
  };
  await put(characterPath, `${JSON.stringify(character, null, 2)}\n`, created, updated, source);
  if (registered === undefined) {
    if (characters.some((item) => item.displayName === displayName))
      throw new Error(`prismatix.json already has a character named ${displayName}; pass --name with another`);
    manifest.characters = [...characters, {alias: options.character, displayName, source}];
    await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`, "utf8");
    updated.push("prismatix.json");
  }
  for (const warning of result.warnings) options.log?.(`warning: ${warning}`);
  return {
    character: options.character, characterFile: source, folder, layers: result.images.length,
    portraits: result.portraits.map((portrait) => portrait.name), defaultPortrait: result.defaultPortrait,
    sets: result.sets.map((set) => ({name: set.name, role: set.role, options: set.options})),
    warnings: result.warnings, created, updated,
  };
}

export function psdSummaryLines(summary: PsdImportSummary): string[] {
  return [
    `Imported ${summary.character}: ${summary.portraits.length} portraits from ${summary.layers} pictures in ${summary.folder}.`,
    ...summary.sets.map((set) => `  ${set.role === "expression" ? "faces" : set.name}: ${set.options.join(", ")}`),
    `Default: ${summary.defaultPortrait}. Show one with [show ${summary.character} ${summary.defaultPortrait}]` +
      (summary.sets.some((set) => set.role === "expression") ? `, change only the face with [face ${summary.character} <face>].` : "."),
    ...(summary.warnings.length > 0 ? [`${summary.warnings.length} warning(s) above.`] : []),
  ];
}
