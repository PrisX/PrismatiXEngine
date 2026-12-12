// A Web export made ready to put online (`prismatix publish web`): what it
// weighs and what makes it heavy, whether itch.io takes it as an HTML5 game
// (its upload limits), whether the licences and notices a web build must
// carry are in it, and the one .zip an author uploads.
//
// Hosts: the export is a static folder with relative paths only. itch.io
// plays index.html from the .zip's root in an iframe; GitHub Pages serves it
// without Jekyll (the export's .nojekyll) and without custom headers; Netlify
// and Cloudflare Pages read the export's _headers. The Player needs no
// SharedArrayBuffer, so none of them needs cross-origin isolation.

import {createHash, randomUUID} from "node:crypto";
import {createReadStream} from "node:fs";
import {lstat, mkdir, readFile, rename, rm, stat} from "node:fs/promises";
import {basename, dirname, join} from "node:path";
import {archiveTree, writeZip, type ArchiveEntry} from "./archive.js";

/**
 * itch.io's limits for an HTML5 game's .zip (itch.io creator documentation,
 * "Uploading HTML5 games"): at most 1,000 files, 500 MB once extracted, and
 * no single file over 200 MB.
 */
export const itchHtml5Limits = {files: 1000, totalBytes: 500 * 1024 * 1024, fileBytes: 200 * 1024 * 1024} as const;

export interface WebPublishProblem {
  readonly code: string;
  readonly message: string;
  readonly hint: string;
}

export interface WebSizeShare {
  readonly bytes: number;
  /** Share of the game's content (inside its archives, before compression), 0..1. */
  readonly share: number;
}

export interface WebHostingReport {
  readonly output: string;
  readonly title: string;
  readonly gameId: string;
  readonly renderer: string;
  /** Files and bytes of the folder as a host stores it. */
  readonly files: number;
  readonly bytes: number;
  /** The Web Player (prismatix-player.wasm and .mjs) and the page. */
  readonly runtimeBytes: number;
  /** H.264 renditions of the game's movies (media/), on top of the originals in the archives. */
  readonly videoRenditionBytes: number;
  /** The game's content by kind, from its content index (before archive compression). */
  readonly content: Readonly<Record<"fonts" | "video" | "audio" | "images" | "other", WebSizeShare>>;
  /** The biggest single files of the game's content. */
  readonly largestContent: readonly {readonly path: string; readonly bytes: number}[];
  /** The biggest files of the folder. */
  readonly largestFiles: readonly {readonly path: string; readonly bytes: number}[];
  readonly notices: {readonly ok: boolean; readonly files: number; readonly missing: readonly string[]};
  readonly hosts: {
    readonly itch: {readonly ok: boolean; readonly problems: readonly WebPublishProblem[]};
    readonly staticHost: {readonly ok: boolean; readonly notes: readonly string[]};
  };
  readonly warnings: readonly WebPublishProblem[];
}

interface ExportManifest {
  format?: string; title?: string; gameId?: string; renderer?: string;
  files?: {path: string; size: number; chunks: {url: string; size: number; sha256: string}[]}[];
}

const mib = (bytes: number): string => `${(bytes / 1024 ** 2).toFixed(1)} MiB`;
const percent = (share: number): string => `${Math.round(share * 100)}%`;
const runtimeFiles = new Set(["prismatix-player.wasm", "prismatix-player.mjs", "index.html", "player.mjs", "files.mjs",
  "video.mjs", "effects.mjs", "accessibility.mjs", "sw.mjs", "styles.css", "web-shaders.json", "web-player.json"]);

function kindOf(path: string): "fonts" | "video" | "audio" | "images" | "other" {
  const extension = /\.([^./]+)$/u.exec(path)?.[1]?.toLowerCase() ?? "";
  if (["ttf", "otf", "ttc", "otc", "woff", "woff2"].includes(extension)) return "fonts";
  if (["mp4", "webm", "mkv", "avi", "mov", "ogv", "mpg", "mpeg", "wmv", "m4v"].includes(extension)) return "video";
  if (["ogg", "opus", "mp3", "wav", "flac", "m4a", "aac"].includes(extension)) return "audio";
  if (["png", "jpg", "jpeg", "webp", "gif", "bmp", "avif", "tga"].includes(extension)) return "images";
  return "other";
}

async function fileSha256(path: string): Promise<string> {
  const hash = createHash("sha256");
  for await (const chunk of createReadStream(path) as AsyncIterable<Buffer>) hash.update(chunk);
  return hash.digest("hex");
}

/** A file of the game data, put back together from its chunks in _data/. */
async function exportedFile(output: string, manifest: ExportManifest, path: string): Promise<Buffer | undefined> {
  const file = manifest.files?.find((entry) => entry.path === path);
  if (file === undefined) return undefined;
  const parts: Buffer[] = [];
  for (const chunk of file.chunks) parts.push(await readFile(join(output, ...chunk.url.split("/"))));
  return Buffer.concat(parts);
}

/**
 * Reads a finished Web export: its size and what makes it heavy, itch.io's
 * limits, the notices it must carry. Changes nothing.
 */
export async function checkWebHosting(output: string,
  limits: {readonly files: number; readonly totalBytes: number; readonly fileBytes: number} = itchHtml5Limits):
  Promise<WebHostingReport> {
  const manifest = JSON.parse(await readFile(join(output, "web-export.json"), "utf8")) as ExportManifest;
  if (manifest.format !== "PrismatiXWebExport" || !Array.isArray(manifest.files))
    throw new Error(`${output} is not a Web export (no web-export.json); build one with prismatix publish web`);
  const tree = (await archiveTree(output)).filter((entry) => entry.type === "file");
  const bytes = tree.reduce((sum, entry) => sum + entry.size, 0);
  const runtimeBytes = tree.filter((entry) => runtimeFiles.has(entry.path)).reduce((sum, entry) => sum + entry.size, 0);
  const renditions = manifest.files.filter((file) => file.path.startsWith("media/"))
    .reduce((sum, file) => sum + file.size, 0);
  const largestFiles = [...tree].sort((left, right) => right.size - left.size).slice(0, 5)
    .map((entry) => ({path: entry.path, bytes: entry.size}));

  // What the game is made of, from its content index (the archives' entries).
  const index = await exportedFile(output, manifest, "Package/content-index.json");
  const entries = index === undefined ? [] : ((JSON.parse(index.toString("utf8")) as {entries?: {uri: string; size?: number}[]})
    .entries ?? []).filter((entry) => typeof entry.uri === "string" && typeof entry.size === "number");
  const contentTotal = entries.reduce((sum, entry) => sum + entry.size!, 0);
  const sums = {fonts: 0, video: 0, audio: 0, images: 0, other: 0};
  for (const entry of entries) sums[kindOf(entry.uri)] += entry.size!;
  const share = (value: number): WebSizeShare => ({bytes: value, share: contentTotal === 0 ? 0 : value / contentTotal});
  const content = {fonts: share(sums.fonts), video: share(sums.video), audio: share(sums.audio),
    images: share(sums.images), other: share(sums.other)};
  const largestContent = [...entries].sort((left, right) => right.size! - left.size!).slice(0, 5)
    .map((entry) => ({path: entry.uri, bytes: entry.size!}));

  // The licences and notices: each the Web Player declares, as it shipped them.
  const player = JSON.parse(await readFile(join(output, "web-player.json"), "utf8").catch(() => "{}")) as
    {notices?: string[]; sources?: string[]; artifacts?: Record<string, string>};
  const declared = [...player.notices ?? [], ...player.sources ?? []];
  const missing: string[] = [];
  for (const path of declared) {
    const full = join(output, ...path.split("/"));
    const info = await stat(full).catch(() => undefined);
    if (info === undefined || !info.isFile() || info.size === 0 ||
        (player.artifacts?.[path] !== undefined && player.artifacts[path] !== await fileSha256(full))) missing.push(path);
  }
  if (declared.length === 0) missing.push("web-player.json lists no notices");
  for (const path of ["Notices/notice-map.json"])
    if (!manifest.files.some((file) => file.path === path)) missing.push(path);

  const warnings: WebPublishProblem[] = [];
  if (!(player.notices ?? []).some((path) => /^Notices\/LICENSE(?:\.|$)/u.test(path)))
    warnings.push({code: "PXCLI1826", message: "The Web Player's notices have no copy of the engine's licence (Notices/LICENSE)",
      hint: "Use the released @prisx/prismatix-web-player, or build the Web Player with scripts/build-wasm-player.mjs, " +
        "which copies LICENSE and THIRD_PARTY_NOTICES.md into Notices/"});
  // What makes the game heavy, with what to do about it.
  if (sums.fonts >= 8 * 1024 * 1024 && content.fonts.share >= 0.25)
    warnings.push({code: "PXCLI1824", message: `Fonts are ${mib(sums.fonts)}, ${percent(content.fonts.share)} of the game ` +
      `(largest: ${entries.filter((entry) => kindOf(entry.uri) === "fonts").sort((a, b) => b.size! - a.size!)
        .slice(0, 2).map((entry) => `${entry.uri} ${mib(entry.size!)}`).join(", ")})`,
      hint: "Players download them before the first line. Keep one weight per language, and subset CJK fonts to the " +
        "characters the game uses (for example pyftsubset from fonttools with --text-file of the Story's text); a " +
        "subset Traditional Chinese font is usually under 2 MiB"});
  const videoBytes = sums.video + renditions;
  if (videoBytes >= 50 * 1024 * 1024 && videoBytes >= 0.4 * Math.max(bytes - runtimeBytes, 1))
    warnings.push({code: "PXCLI1824", message: `Movies are ${mib(videoBytes)} of the web build: ${mib(sums.video)} as packed ` +
      `and ${mib(renditions)} again as the H.264 copies browsers play`,
      hint: "Encode the movies at the size the game shows them (720p is often enough) at 2-4 Mbit/s before packing; " +
        "long movies stream as they play, but count fully towards itch.io's 500 MB"});

  // itch.io: index.html at the root of the .zip (the folder's root here) and its limits.
  const problems: WebPublishProblem[] = [];
  if (!tree.some((entry) => entry.path === "index.html"))
    problems.push({code: "PXCLI1825", message: "index.html is not at the root of the web build",
      hint: "Publish the folder prismatix publish web writes, as it is"});
  if (tree.length > limits.files)
    problems.push({code: "PXCLI1825", message: `The web build has ${tree.length} files; itch.io takes at most ` +
      `${limits.files} in an HTML5 game (the game data is ${manifest.files.reduce((sum, file) =>
        sum + file.chunks.length, 0)} pieces of 1 MiB)`,
      hint: "Make the game smaller (see the size warnings), or host the web build elsewhere (GitHub Pages, Netlify, " +
        "Cloudflare Pages) and link it from itch.io"});
  if (bytes > limits.totalBytes)
    problems.push({code: "PXCLI1825", message: `The web build is ${mib(bytes)}; itch.io takes at most ` +
      `${mib(limits.totalBytes)} for an HTML5 game. Largest content: ${largestContent.slice(0, 3)
        .map((entry) => `${entry.path} ${mib(entry.bytes)}`).join(", ") || "none"}`,
      hint: "Shrink what is heaviest (fonts, movies, uncompressed audio), or host the web build elsewhere and link it " +
        "from itch.io; the desktop builds have no such limit"});
  for (const entry of tree.filter((file) => file.size > limits.fileBytes))
    problems.push({code: "PXCLI1825", message: `${entry.path} is ${mib(entry.size)}; itch.io takes no single file over ` +
      `${mib(limits.fileBytes)}`, hint: "Make that file smaller before packing"});

  const notes = [
    "Upload the whole folder to one HTTPS address; paths are relative, so any folder of a site works.",
    "GitHub Pages: the folder has .nojekyll, so _data/ is served; it sends no custom headers, which the game does not need.",
    "Netlify and Cloudflare Pages apply the folder's _headers (caching, content types).",
    "Opening index.html from the disk (file:) does not work: use prismatix publish web --serve to try it.",
  ];
  return {output, title: manifest.title ?? "", gameId: manifest.gameId ?? "", renderer: manifest.renderer ?? "",
    files: tree.length, bytes, runtimeBytes, videoRenditionBytes: renditions, content, largestContent, largestFiles,
    notices: {ok: missing.length === 0, files: declared.length, missing},
    hosts: {itch: {ok: problems.length === 0, problems}, staticHost: {ok: true, notes}}, warnings};
}

/**
 * The web build as one .zip with index.html at its root, as itch.io and
 * most hosts' upload forms want it. Written beside and renamed into place.
 */
export async function zipWebBuild(output: string, zip: string,
  onProgress?: (done: number, total: number) => void): Promise<{path: string; bytes: number; files: number}> {
  const entries = await archiveTree(output, (path) => basename(path).startsWith(".prismatix"));
  const files = entries.filter((entry) => entry.type === "file");
  const total = files.reduce((sum, entry) => sum + entry.size, 0);
  const stored: ArchiveEntry[] = entries.map((entry) => entry.type === "directory" ? {...entry, mode: 0o755}
    : {...entry, mode: 0o644});
  await mkdir(dirname(zip), {recursive: true});
  const partial = join(dirname(zip), `.${basename(zip)}.${randomUUID()}.partial`);
  let done = 0;
  onProgress?.(0, total);
  try {
    await writeZip(partial, {entries: stored, fileOf: (entry) => join(output, ...entry.path.split("/")),
      onEntry: (_entry, size) => { done += size; onProgress?.(done, total); }});
    await rm(zip, {force: true});
    await rename(partial, zip);
  } finally {
    await rm(partial, {force: true});
  }
  return {path: zip, bytes: (await lstat(zip)).size, files: files.length};
}
