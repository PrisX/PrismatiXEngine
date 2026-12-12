/**
 * `prismatix licenses`: what a project ships that carries a licence
 * obligation, and whether the game's Licenses screen covers it. The rules are
 * the ones `release` applies (project-licenses.ts, project/pack.ts), so the
 * report and the packed game never disagree; PrismatiX Studio's Ship page
 * reads this report instead of keeping its own copy of them.
 *
 * - The engine's own licence and its libraries' notices: always on screen.
 * - Starter art (the pictures `create` copies, byte for byte, and PrismatiX
 *   Studio's preset looks under Content/UI/Library/): the project owner's
 *   CC0 work, nothing to show.
 * - The PrismatiX logo: free to show in a game made with PrismatiX; its
 *   NOTICE beside it says how, and is a licence asset when listed.
 * - A font asset is covered by a `license` asset in its folder named after it
 *   or naming its family or file name (PXCLI1233 otherwise).
 * - An extension's LICENSE / COPYING / NOTICE file next to its manifest goes
 *   to Notices/licenses/project/ by itself; a native extension without one is
 *   PXCLI1234, a script extension without one is the author's own code.
 * - Every other `license` asset is on screen.
 * - Movies and sounds: the codecs each file uses. H.264, HEVC, MPEG-4, AAC,
 *   AC-3 and E-AC-3 may need patent licences in some countries, which is the
 *   game author's responsibility (docs/shipping.md); VP8, VP9, AV1, Opus,
 *   Vorbis, FLAC, MP3 and PCM do not.
 * - The Licenses screen is reachable from the stock title or settings, or a
 *   screen of the project's own that opens licenses.open (PXCLI1229).
 */
import {readFile, readdir, stat} from "node:fs/promises";
import {basename, join, relative} from "node:path";
import {fileURLToPath} from "node:url";

import {fontLicenceWarning, readFontNames, type FontNames} from "./project-licenses.js";
import {projectExtensions} from "./extension-scaffold.js";

/** Where a thing stands. shown: players read its licence on the Licenses screen; missing: it needs one there and
 * none is; author: nothing to put on screen, but the author must check something (codec patents); free: nothing to do. */
export type LicenceCoverage = "shown" | "missing" | "author" | "free";

export interface LicenceDiagnostic {
  readonly code: string;
  readonly severity: "warning";
  readonly message: string;
}

export interface Codec {
  readonly name: string;
  /** May need a patent licence in some countries: the game author's responsibility. */
  readonly patents: boolean;
}

export type LicenceItem =
  | {readonly kind: "engine"; readonly coverage: "shown"}
  | {readonly kind: "starterArt"; readonly coverage: "free"; readonly paths: readonly string[]}
  | {readonly kind: "logo"; readonly coverage: "free"; readonly path: string; readonly notice: string | null}
  | {readonly kind: "font"; readonly coverage: "shown" | "missing"; readonly path: string; readonly licence: string | null;
     readonly names?: FontNames; readonly bundled: boolean; readonly diagnostic?: LicenceDiagnostic}
  | {readonly kind: "movie" | "sound"; readonly coverage: "author" | "free"; readonly path: string;
     readonly codecs: readonly Codec[]; readonly identified: boolean}
  | {readonly kind: "extension"; readonly coverage: "shown" | "missing" | "free"; readonly id: string; readonly manifest: string;
     readonly native: boolean; readonly licenceFiles: readonly string[]; readonly diagnostic?: LicenceDiagnostic}
  | {readonly kind: "licence"; readonly coverage: "shown"; readonly path: string; readonly name?: string};

export interface LicenceInventory {
  readonly format: "PrismatiXLicenceInventory";
  readonly schemaRevision: 1;
  readonly items: readonly LicenceItem[];
  /** The Licenses screen: from the stock title or settings, or a screen of the project's own. */
  readonly screen: {readonly reachable: boolean; readonly via: "stock" | "own" | null; readonly diagnostic?: LicenceDiagnostic};
  /** Things to settle before selling: items with coverage "missing", plus an unreachable Licenses screen. */
  readonly attention: number;
  /** Items the author must check themselves (coverage "author"). */
  readonly authorChecks: number;
}

const codecMarkers: readonly [marker: string, name: string, patents: boolean][] = [
  // ISO base media (MP4, MOV, M4A): sample entry four-character codes.
  ["avc1", "H.264", true], ["avc3", "H.264", true], ["hvc1", "HEVC", true], ["hev1", "HEVC", true], ["mp4v", "MPEG-4", true],
  ["mp4a", "AAC", true], ["ac-3", "AC-3", true], ["ec-3", "E-AC-3", true],
  ["vp09", "VP9", false], ["vp08", "VP8", false], ["av01", "AV1", false], ["Opus", "Opus", false], ["fLaC", "FLAC", false],
  // Matroska and WebM: CodecID strings.
  ["V_MPEG4/ISO/AVC", "H.264", true], ["V_MPEGH/ISO/HEVC", "HEVC", true], ["A_AAC", "AAC", true], ["A_AC3", "AC-3", true],
  ["A_EAC3", "E-AC-3", true], ["V_VP8", "VP8", false], ["V_VP9", "VP9", false], ["V_AV1", "AV1", false],
  ["A_OPUS", "Opus", false], ["A_VORBIS", "Vorbis", false], ["A_FLAC", "FLAC", false],
  // Ogg: the stream headers.
  ["OpusHead", "Opus", false], ["\u0001vorbis", "Vorbis", false], ["\u007fFLAC", "FLAC", false], ["\u0080theora", "Theora", false],
];

/** Containers whose codecs are read from the file; the others are known by their extension. */
const probed = new Set(["mp4", "m4v", "mov", "m4a", "mkv", "webm", "ogv", "ogg"]);
const byExtension: Readonly<Record<string, readonly Codec[]>> = {
  mp3: [{name: "MP3", patents: false}], aac: [{name: "AAC", patents: true}], wav: [{name: "PCM", patents: false}],
  flac: [{name: "FLAC", patents: false}], opus: [{name: "Opus", patents: false}],
};
const movieExtensions = new Set(["mp4", "m4v", "mov", "mkv", "webm", "ogv", "avi", "wmv", "mpg", "mpeg"]);
const soundExtensions = new Set(["mp3", "aac", "m4a", "wav", "flac", "opus", "ogg"]);

/** The codecs named in a media file's bytes (its first and last megabyte: MP4 keeps them in `moov`, Matroska in its header). */
export function codecsIn(parts: readonly Uint8Array[]): Codec[] {
  const text = parts.map((part) => Buffer.from(part.buffer, part.byteOffset, part.byteLength).toString("latin1")).join("\u0000");
  const found = new Map<string, Codec>();
  for (const [marker, name, patents] of codecMarkers) if (text.includes(marker) && !found.has(name)) found.set(name, {name, patents});
  return [...found.values()].sort((a, b) => Number(b.patents) - Number(a.patents) || a.name.localeCompare(b.name));
}

/** The codecs of one media file by its extension or its bytes; `identified` false when none could be named. */
export async function mediaCodecs(path: string): Promise<{codecs: Codec[]; identified: boolean}> {
  const extension = extensionOf(path);
  if (!probed.has(extension)) {
    const known = byExtension[extension];
    return {codecs: [...(known ?? [])], identified: known !== undefined};
  }
  const data = await readFile(path).catch(() => undefined);
  if (data === undefined) return {codecs: [], identified: false};
  const window = 1 << 20;
  const parts = data.length <= window * 2 ? [data] : [data.subarray(0, window), data.subarray(data.length - window)];
  const codecs = codecsIn(parts);
  return {codecs, identified: codecs.length > 0};
}

const extensionOf = (path: string) => (/\.([^./\\]+)$/u.exec(path)?.[1] ?? "").toLowerCase();
const folderOf = (path: string) => (path.includes("/") ? path.slice(0, path.lastIndexOf("/")) : "");
const stemOf = (path: string) => basename(path).replace(/\.[^.]+$/u, "");
const simple = (text: string) => text.toLowerCase().replace(/[^\p{L}\p{N}]+/gu, "");
const normal = (path: string) => path.split("\\").join("/").replace(/^\.\//u, "");

/** Folders that never reach a game: builds, tools, version control, caches. */
const outside = /^(?:dist|node_modules|\.git|\.prismatix[^/]*|NativeUserFiles|tests)(?:\/|$)/u;

/** The logo `create` puts in a project, and where the Studio's preset looks keep their pictures. */
export const PRISMATIX_LOGO = "Content/UI/PrismatiX/PrismatiXEngine_Logo.png";
const libraryFolder = "Content/UI/Library/";
const licenceFileName = /^(?:licen[cs]e|copying|notice)(?:[._-].*)?$/iu;
const bundledFont = /^Noto(?:Sans|Serif)(?:TC|SC|JP|KR|CJK[a-z]*)(?:-[A-Za-z]+)?\.(?:ttf|otf|ttc)$/u;

async function projectFiles(root: string): Promise<string[]> {
  const found: string[] = [];
  const walk = async (folder: string): Promise<void> => {
    for (const entry of await readdir(folder, {withFileTypes: true}).catch(() => [])) {
      const path = join(folder, entry.name);
      const name = normal(relative(root, path));
      if (outside.test(name)) continue;
      if (entry.isDirectory()) await walk(path);
      else if (entry.isFile()) found.push(name);
    }
  };
  await walk(root);
  return found.sort();
}

/** The pictures `create` copies into a project (the starter's and the placeholders'), by project path. */
async function starterPictures(): Promise<Map<string, string>> {
  const templates = fileURLToPath(new URL("../../templates/", import.meta.url));
  const pictures = new Map<string, string>();
  for (const template of ["minimal", "placeholder"]) {
    const base = join(templates, template);
    const walk = async (folder: string): Promise<void> => {
      for (const entry of await readdir(folder, {withFileTypes: true}).catch(() => [])) {
        const path = join(folder, entry.name);
        if (entry.isDirectory()) await walk(path);
        else if (/\.(?:png|jpe?g|webp)$/iu.test(entry.name)) pictures.set(normal(relative(base, path)), path);
      }
    };
    await walk(join(base, "Assets"));
  }
  return pictures;
}

async function sameBytes(left: string, right: string): Promise<boolean> {
  const [a, b] = await Promise.all([stat(left).catch(() => undefined), stat(right).catch(() => undefined)]);
  if (a === undefined || b === undefined || a.size !== b.size) return false;
  const [x, y] = await Promise.all([readFile(left), readFile(right)]);
  return x.equals(y);
}

interface ManifestLike {
  readonly assets?: readonly unknown[];
  readonly uiEntryPoints?: Readonly<Record<string, string>>;
}

function assetsOf(manifest: ManifestLike): {kind: string; source: string; name?: string}[] {
  return (manifest.assets ?? []).flatMap((value) => {
    const item = value as {kind?: unknown; source?: unknown; name?: unknown} | null;
    return item !== null && typeof item === "object" && typeof item.kind === "string" && typeof item.source === "string"
      ? [{kind: item.kind, source: normal(item.source), ...(typeof item.name === "string" ? {name: item.name} : {})}] : [];
  });
}

/** Whether a player can reach the Licenses screen, read from the screens' sources. */
export async function licensesScreen(root: string, manifest: ManifestLike): Promise<LicenceInventory["screen"]> {
  const entry = manifest.uiEntryPoints ?? {};
  if (entry.title === undefined || entry.settings === undefined) return {reachable: true, via: "stock"};
  for (const source of Object.values(entry)) {
    const path = normal(source);
    // The screen's source and, for a PrismatiX Studio layout, the layout beside it.
    const layout = path.replace(/\.(?:tsx|jsx|pxui|pxuicomponent)$/iu, ".studio.json");
    for (const candidate of new Set([path, layout])) {
      const text = await readFile(join(root, ...candidate.split("/")), "utf8").catch(() => "");
      if (text.includes("licenses.open") || text.includes("actions.screen.licenses")) return {reachable: true, via: "own"};
    }
  }
  return {reachable: false, via: null, diagnostic: {code: "PXCLI1229", severity: "warning",
    message: "Warning: no screen opens the Licenses screen (licenses.open): players cannot read the licences the game " +
      "ships. Add a button with action={actions.screen.licenses} to your title or settings screen"}};
}

export async function licenceInventory(root: string, manifest: ManifestLike): Promise<LicenceInventory> {
  const files = await projectFiles(root);
  const present = new Set(files);
  const at = (path: string) => join(root, ...path.split("/"));
  const assets = assetsOf(manifest);
  const licenceAssets = assets.filter((asset) => asset.kind === "license");
  const licences = await Promise.all(licenceAssets.map(async (asset) =>
    ({path: asset.source, text: simple(await readFile(at(asset.source), "utf8").catch(() => ""))})));
  const items: LicenceItem[] = [{kind: "engine", coverage: "shown"}];

  // Starter art: the template's pictures, unchanged, and the Studio's preset looks.
  const templates = await starterPictures();
  const art: string[] = [];
  for (const path of files) {
    const template = templates.get(path);
    if ((template !== undefined && await sameBytes(at(path), template)) ||
        (path.startsWith(libraryFolder) && /\.(?:png|jpe?g|webp)$/iu.test(path))) art.push(path);
  }
  if (art.length > 0) items.push({kind: "starterArt", coverage: "free", paths: art});
  if (present.has(PRISMATIX_LOGO))
    items.push({kind: "logo", coverage: "free", path: PRISMATIX_LOGO,
      notice: licenceAssets.find((asset) => folderOf(asset.source) === folderOf(PRISMATIX_LOGO))?.source ?? null});

  // Fonts.
  const claimed = new Set<string>();
  const seen = new Set<string>();
  for (const font of assets.filter((asset) => asset.kind === "font")) {
    if (seen.has(font.source)) continue;
    seen.add(font.source);
    const data = await readFile(at(font.source)).catch(() => undefined);
    if (data === undefined) continue;
    const names = readFontNames(new Uint8Array(data));
    const stem = simple(stemOf(font.source));
    const family = names?.family === undefined ? undefined : simple(names.family);
    const licence = licences.find((candidate) => folderOf(candidate.path) === folderOf(font.source) &&
      (simple(stemOf(candidate.path)).startsWith(stem) || (family !== undefined && family !== "" && candidate.text.includes(family)) ||
        (stem !== "" && candidate.text.includes(stem))))?.path ?? null;
    if (licence !== null) claimed.add(licence);
    const bundled = bundledFont.test(basename(font.source));
    items.push(licence !== null
      ? {kind: "font", coverage: "shown", path: font.source, licence, ...(names ? {names} : {}), bundled}
      : {kind: "font", coverage: "missing", path: font.source, licence: null, ...(names ? {names} : {}), bundled,
        diagnostic: {code: "PXCLI1233", severity: "warning", message: fontLicenceWarning(font.source, names)}});
  }

  // Movies and sounds, one item per file.
  for (const path of files) {
    const extension = extensionOf(path);
    const kind = movieExtensions.has(extension) ? "movie" : soundExtensions.has(extension) ? "sound" : undefined;
    if (kind === undefined) continue;
    const {codecs, identified} = await mediaCodecs(at(path));
    // A file whose codecs cannot be named is the author's to check, except
    // the patent-free containers (WebM, Ogg).
    const author = codecs.some((codec) => codec.patents) || (!identified && !["webm", "ogv", "ogg"].includes(extension));
    items.push({kind, coverage: author ? "author" : "free", path, codecs, identified});
  }

  // Extensions: a licence file next to the manifest is shipped by itself.
  for (const {manifestPath, manifest: extension} of await projectExtensions(root)) {
    const folder = folderOf(normal(manifestPath));
    const licenceFiles = files.filter((path) => folderOf(path) === folder && licenceFileName.test(basename(path)));
    for (const path of licenceFiles) claimed.add(path);
    const native = extension.native !== undefined;
    const base = {kind: "extension" as const, id: extension.id, manifest: normal(manifestPath), native, licenceFiles};
    if (licenceFiles.length > 0) items.push({...base, coverage: "shown"});
    else if (native) items.push({...base, coverage: "missing", diagnostic: {code: "PXCLI1234", severity: "warning",
      message: `Warning: the native extension ${extension.id} ships libraries without a licence: put its LICENSE next to ` +
        `${normal(manifestPath)}; release then ships it with its libraries and in Notices/licenses/project/`}});
    else items.push({...base, coverage: "free"});
  }

  // Licence assets that are not a font's, an extension's or the logo's notice.
  const logo = items.find((item) => item.kind === "logo");
  if (logo?.kind === "logo" && logo.notice !== null) claimed.add(logo.notice);
  for (const asset of licenceAssets)
    if (!claimed.has(asset.source))
      items.push({kind: "licence", coverage: "shown", path: asset.source, ...(asset.name ? {name: asset.name} : {})});

  const screen = await licensesScreen(root, manifest);
  return {
    format: "PrismatiXLicenceInventory", schemaRevision: 1, items, screen,
    attention: items.filter((item) => item.coverage === "missing").length + (screen.reachable ? 0 : 1),
    authorChecks: items.filter((item) => item.coverage === "author").length,
  };
}
