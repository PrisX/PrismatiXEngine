// Where the CLI finds an engine package of exactly its own version that a
// project does not have yet (`add web-player`, `add platform`), in order:
//
//   1. a tarball: --from (a tarball or a folder of them), else one beside the
//      tarballs the project's package.json already references (`file:`,
//      as an installer such as the Studio writes), else PRISMATIX_PACKAGES;
//   2. the npm registry the package manager would install it from
//      (PRISMATIX_NPM_REGISTRY, else npm's settings for the package's scope,
//      else npmjs);
//   3. the GitHub Release v<version> of PrisX/PrismatiXEngine, whose file is
//      checked against that release's SHA256SUMS before anything installs.
//      PRISMATIX_RELEASE_BASE replaces the download address (a URL or a
//      folder laid out as <base>/v<version>/<file>), for mirrors and tests.
//
// A tarball's name is the one `npm pack` gives it.

import {createHash} from "node:crypto";
import {createWriteStream} from "node:fs";
import {mkdir, readFile, rename, rm, stat} from "node:fs/promises";
import {homedir} from "node:os";
import {dirname, isAbsolute, join} from "node:path";
import {Readable} from "node:stream";
import {pipeline} from "node:stream/promises";
import {fileURLToPath} from "node:url";

import {resolvePath as resolve} from "./cli/io.js";

export const releaseRepository = "PrisX/PrismatiXEngine";
const defaultReleaseBase = `https://github.com/${releaseRepository}/releases/download/`;

/** The file name `npm pack` gives `name@version`: `@scope/name` becomes `scope-name-<version>.tgz`. */
export function packTarballName(name: string, version: string): string {
  return `${name.replace(/^@/u, "").replace("/", "-")}-${version}.tgz`;
}

/**
 * What a package source reports as `add` finds and fetches a package, for
 * the structured --json progress records (commands/add.ts): which source was
 * chosen (with the tarball's size when it is known), then each chunk of a
 * download the CLI makes itself.
 */
export type PackageSourceEvent =
  | {readonly kind: "source"; readonly source: "local" | "registry" | "release"; readonly location: string;
    readonly totalBytes?: number}
  | {readonly kind: "download"; readonly source: "registry" | "release"; readonly location: string;
    readonly receivedBytes: number; readonly totalBytes?: number; readonly done: boolean};

export interface PackageSourceOptions {
  readonly environment?: NodeJS.ProcessEnv;
  readonly fetch?: typeof fetch;
  readonly onProgress?: (message: string) => void;
  /** Structured counterpart of onProgress: the chosen source and download progress. */
  readonly onEvent?: (event: PackageSourceEvent) => void;
  /** The project being added to: its .npmrc may name the registry (packageRegistryUrl). */
  readonly projectRoot?: string;
}

const isFile = (path: string) => stat(path).then((info) => info.isFile(), () => false);

/** The folders of the `file:` tarballs a project's package.json references, in the order listed. */
export async function referencedTarballFolders(projectRoot: string): Promise<string[]> {
  let manifest: Record<string, unknown>;
  try {
    manifest = JSON.parse((await readFile(join(projectRoot, "package.json"), "utf8")).replace(/^﻿/u, "")) as Record<string, unknown>;
  } catch {
    return [];
  }
  const folders: string[] = [];
  for (const field of ["devDependencies", "dependencies", "optionalDependencies"]) {
    const dependencies = manifest[field];
    if (typeof dependencies !== "object" || dependencies === null) continue;
    for (const spec of Object.values(dependencies as Record<string, unknown>)) {
      if (typeof spec !== "string" || !spec.startsWith("file:") || !/\.(?:tgz|tar\.gz)$/iu.test(spec)) continue;
      const path = spec.startsWith("file://") ? fileURLToPath(spec) : spec.slice("file:".length);
      const folder = dirname(isAbsolute(path) ? resolve(path) : resolve(projectRoot, path));
      if (!folders.includes(folder)) folders.push(folder);
    }
  }
  return folders;
}

/** Thrown when a source does not have the package; the next one is tried. */
export class PackageNotThere extends Error {
  constructor(message: string) {
    super(message);
    this.name = "PackageNotThere";
  }
}

/** No source had the package: `attempts` says what each one answered. */
export class PackageUnavailable extends Error {
  constructor(readonly packageName: string, readonly version: string, readonly attempts: readonly string[], advice: string) {
    super(`${packageName}@${version} was not found. ${attempts.map((attempt) => `${attempt}.`).join(" ")} ${advice}`);
    this.name = "PackageUnavailable";
  }
}

/**
 * A local tarball of `name@version`: in `from` (a tarball, or a folder
 * holding it), else beside the project's referenced tarballs, else in
 * PRISMATIX_PACKAGES. An explicit `from` without it is an error, not a
 * reason to look further.
 */
export async function localTarball(name: string, version: string, projectRoot: string, from: string | undefined,
  environment: NodeJS.ProcessEnv = process.env): Promise<{path: string; source: string} | PackageNotThere> {
  const file = packTarballName(name, version);
  if (from !== undefined) {
    const path = resolve(from);
    const info = await stat(path).catch(() => undefined);
    if (info?.isFile()) return {path, source: `file ${path}`};
    if (info?.isDirectory() && await isFile(join(path, file))) return {path: join(path, file), source: `file ${join(path, file)}`};
    throw new Error(info === undefined ? `--from ${path} does not exist`
      : `--from ${path} has no ${file} (the npm pack tarball of ${name} ${version})`);
  }
  const folders = await referencedTarballFolders(projectRoot);
  if (environment.PRISMATIX_PACKAGES) folders.push(resolve(environment.PRISMATIX_PACKAGES));
  for (const folder of folders) {
    const path = join(folder, file);
    if (await isFile(path)) return {path, source: `file ${path}`};
  }
  return new PackageNotThere(folders.length === 0 ? "The project references no package tarballs to look beside"
    : `No ${file} beside the project's package tarballs (${folders.join(", ")})`);
}

/** The npm registry `add` uses: PRISMATIX_NPM_REGISTRY, npm's configured registry, or npmjs. */
export function registryUrl(environment: NodeJS.ProcessEnv = process.env): string {
  const configured = environment.PRISMATIX_NPM_REGISTRY ?? environment.npm_config_registry ??
    environment.NPM_CONFIG_REGISTRY ?? "https://registry.npmjs.org/";
  const url = new URL(configured);
  if (url.protocol !== "https:" && url.protocol !== "http:") throw new Error(`Unsupported npm registry ${configured}`);
  return url.href.endsWith("/") ? url.href : `${url.href}/`;
}

/** `key=value` settings of an .npmrc, `${VAR}` filled from `environment`; a missing file has none. */
async function npmrcSettings(path: string, environment: NodeJS.ProcessEnv): Promise<Map<string, string>> {
  const settings = new Map<string, string>();
  let text: string;
  try { text = await readFile(path, "utf8"); } catch { return settings; }
  for (const line of text.replace(/^﻿/u, "").split(/\r?\n/u)) {
    const trimmed = line.trim();
    if (trimmed === "" || trimmed.startsWith(";") || trimmed.startsWith("#")) continue;
    const equals = trimmed.indexOf("=");
    if (equals <= 0) continue;
    const value = trimmed.slice(equals + 1).trim().replace(/^(["'])(.*)\1$/u, "$2")
      .replace(/\$\{([^}]+)\}/gu, (_, name: string) => environment[name] ?? "");
    settings.set(trimmed.slice(0, equals).trim().toLowerCase(), value);
  }
  return settings;
}

/**
 * The registry the project's package manager installs `name` from, so a
 * lookup asks the same place the install will: PRISMATIX_NPM_REGISTRY, else
 * the package's `@scope:registry` and then `registry` from npm's settings in
 * npm's order (npm_config_* variables, the project's .npmrc, the user's
 * .npmrc), else npmjs.
 */
export async function packageRegistryUrl(name: string, options: {environment?: NodeJS.ProcessEnv; projectRoot?: string} = {}):
  Promise<string> {
  const environment = options.environment ?? process.env;
  if (environment.PRISMATIX_NPM_REGISTRY) return registryUrl(environment);
  const fromEnvironment = new Map<string, string>();
  for (const [key, value] of Object.entries(environment))
    if (value !== undefined && /^npm_config_/iu.test(key)) fromEnvironment.set(key.slice("npm_config_".length).toLowerCase(), value);
  const home = environment.HOME ?? environment.USERPROFILE ?? homedir();
  const userConfig = fromEnvironment.get("userconfig") ?? join(home, ".npmrc");
  const sources = [fromEnvironment,
    ...(options.projectRoot === undefined ? [] : [await npmrcSettings(join(options.projectRoot, ".npmrc"), environment)]),
    await npmrcSettings(userConfig, environment)];
  const scope = /^(@[^/]+)\//u.exec(name)?.[1]?.toLowerCase();
  const keys = [...(scope === undefined ? [] : [`${scope}:registry`]), "registry"];
  for (const key of keys) {
    const configured = sources.map((source) => source.get(key)).find((value) => value !== undefined && value !== "");
    if (configured !== undefined) return registryUrl({PRISMATIX_NPM_REGISTRY: configured});
  }
  return registryUrl({});
}

export interface RegistryEntry {
  /** The registry that answered, ending in /. */
  readonly registry: string;
  readonly tarball: string;
  readonly integrity?: string;
  readonly shasum?: string;
}

/**
 * `name@version` as the npm registry describes it, read from the package's
 * document (its abbreviated form, as npm and pnpm ask for it, which every
 * registry and mirror serves). No such package or version (404) or no
 * registry reachable is PackageNotThere; an answer that does not describe
 * the package is an error.
 */
export async function registryEntry(name: string, version: string, options: PackageSourceOptions = {}):
  Promise<RegistryEntry | PackageNotThere> {
  const fetchImpl = options.fetch ?? fetch;
  const registry = await packageRegistryUrl(name, options);
  const metadataUrl = new URL(name.replace("/", "%2f"), registry);
  options.onProgress?.(`Looking up ${name}@${version} on ${registry}`);
  let response: Response;
  try {
    response = await fetchImpl(metadataUrl, {redirect: "follow", signal: AbortSignal.timeout(30_000),
      headers: {accept: "application/vnd.npm.install-v1+json; q=1.0, application/json; q=0.8"}});
  } catch (error) {
    return new PackageNotThere(`The npm registry ${registry} could not be reached (${reason(error)})`);
  }
  const notThere = () => new PackageNotThere(`${name}@${version} is not on the npm registry ${registry}`);
  if (response.status === 404) return notThere();
  if (!response.ok) return new PackageNotThere(`The npm registry ${registry} answered ${response.status} ${response.statusText}`);
  const document = await response.json() as {name?: unknown; versions?: Record<string, {name?: unknown; version?: unknown;
    dist?: {tarball?: unknown; integrity?: unknown; shasum?: unknown}}>};
  if (document.name !== name || typeof document.versions !== "object" || document.versions === null)
    throw new Error(`${metadataUrl.href} does not describe ${name}`);
  if (!Object.hasOwn(document.versions, version)) return notThere();
  const metadata = document.versions[version]!;
  if ((metadata.name !== undefined && metadata.name !== name) || (metadata.version !== undefined && metadata.version !== version) ||
      typeof metadata.dist?.tarball !== "string")
    throw new Error(`${metadataUrl.href} does not describe ${name}@${version}`);
  const integrity = typeof metadata.dist.integrity === "string" ? metadata.dist.integrity : undefined;
  const shasum = typeof metadata.dist.shasum === "string" ? metadata.dist.shasum : undefined;
  if (integrity === undefined && shasum === undefined) throw new Error(`${name}@${version} lists no integrity on ${registry}`);
  return {registry, tarball: metadata.dist.tarball, ...(integrity === undefined ? {} : {integrity}), ...(shasum === undefined ? {} : {shasum})};
}

/** A response's Content-Length, when it states a plain byte count. */
export function contentLength(response: Response): number | undefined {
  const value = response.headers.get("content-length");
  if (value === null || !/^\d+$/u.test(value.trim())) return undefined;
  const bytes = Number(value.trim());
  return Number.isSafeInteger(bytes) ? bytes : undefined;
}

function reason(error: unknown): string {
  const cause = error instanceof Error && error.cause instanceof Error ? `: ${error.cause.message}` : "";
  return `${error instanceof Error ? error.message : String(error)}${cause}`;
}

/** Where release `v<version>`'s files are: a URL ending in / or a local folder. */
function releaseLocation(version: string, environment: NodeJS.ProcessEnv): {url?: URL; folder?: string; shown: string} {
  const base = environment.PRISMATIX_RELEASE_BASE ?? defaultReleaseBase;
  if (/^https?:\/\//iu.test(base)) {
    const url = new URL(`v${version}/`, base.endsWith("/") ? base : `${base}/`);
    return {url, shown: url.href};
  }
  const folder = join(base.startsWith("file:") ? fileURLToPath(base) : resolve(base), `v${version}`);
  return {folder, shown: folder};
}

const maxDownload = 2 * 1024 ** 3;

/**
 * Downloads `name@version`'s tarball from the engine's GitHub Release into
 * `folder` and returns it only once it matches the release's SHA256SUMS.
 * A release without the file (or none at all) is PackageNotThere.
 */
export async function releaseTarball(name: string, version: string, folder: string, options: PackageSourceOptions = {}):
  Promise<{path: string; source: string; sha256: string} | PackageNotThere> {
  const environment = options.environment ?? process.env;
  const fetchImpl = options.fetch ?? fetch;
  const file = packTarballName(name, version);
  const where = releaseLocation(version, environment);
  const release = `the release v${version} of ${releaseRepository} (${where.shown})`;
  interface Opened { readonly stream: Readable; readonly location: string; readonly totalBytes?: number }
  const open = async (entry: string, limit: number): Promise<Opened | PackageNotThere> => {
    if (where.folder !== undefined) {
      const path = join(where.folder, entry);
      const info = await stat(path).catch(() => undefined);
      if (!info?.isFile()) return new PackageNotThere(`${release} has no ${entry}`);
      if (info.size > limit) throw new Error(`${path} is larger than ${limit} bytes`);
      return {stream: Readable.from(await readFile(path)), location: path, totalBytes: info.size};
    }
    const url = new URL(entry, where.url);
    let response: Response;
    try {
      response = await fetchImpl(url, {redirect: "follow", signal: AbortSignal.timeout(600_000)});
    } catch (error) {
      return new PackageNotThere(`${release} could not be reached (${reason(error)})`);
    }
    if (response.status === 404) return new PackageNotThere(`${release} has no ${entry}`);
    if (!response.ok || response.body === null)
      return new PackageNotThere(`${url.href} answered ${response.status} ${response.statusText}`);
    const totalBytes = contentLength(response);
    return {stream: Readable.fromWeb(response.body as import("node:stream/web").ReadableStream<Uint8Array>),
      location: url.href, ...(totalBytes === undefined ? {} : {totalBytes})};
  };
  options.onProgress?.(`Looking for ${file} in ${release}`);
  const sumsStream = await open("SHA256SUMS", 1024 * 1024);
  if (sumsStream instanceof PackageNotThere) return sumsStream;
  let sums = "";
  for await (const chunk of sumsStream.stream as AsyncIterable<Buffer>) {
    sums += chunk.toString("utf8");
    if (sums.length > 1024 * 1024) throw new Error(`The SHA256SUMS of ${release} is larger than 1 MiB`);
  }
  const listed = sums.split(/\r?\n/u).map((line) => /^([0-9a-f]{64}) [ *](.+)$/iu.exec(line.trim()))
    .find((match) => match?.[2] === file);
  if (listed === undefined || listed === null) return new PackageNotThere(`The SHA256SUMS of ${release} does not list ${file}`);
  const expected = listed[1]!.toLowerCase();
  const opened = await open(file, maxDownload);
  if (opened instanceof PackageNotThere) return opened;
  const {stream: tarball, location, totalBytes} = opened;
  const sized = totalBytes === undefined ? {} : {totalBytes};
  options.onEvent?.({kind: "source", source: "release", location, ...sized});
  options.onProgress?.(`Downloading ${file} from ${release}`);
  await mkdir(folder, {recursive: true});
  const target = join(folder, file);
  const partial = `${target}.download-${process.pid}`;
  const hash = createHash("sha256");
  let received = 0;
  options.onEvent?.({kind: "download", source: "release", location, receivedBytes: 0, ...sized, done: false});
  tarball.on("data", (chunk: Buffer) => {
    received += chunk.length;
    if (received > maxDownload) tarball.destroy(new Error(`${file} is larger than 2 GiB`));
    hash.update(chunk);
    options.onEvent?.({kind: "download", source: "release", location, receivedBytes: received, ...sized, done: false});
  });
  try {
    await pipeline(tarball, createWriteStream(partial, {flags: "wx"}));
    options.onEvent?.({kind: "download", source: "release", location, receivedBytes: received, ...sized, done: true});
    const actual = hash.digest("hex");
    if (actual !== expected)
      throw new Error(`${file} from ${release} does not match its SHA256SUMS (${actual}, listed ${expected}); nothing was installed`);
    await rm(target, {force: true});
    await rename(partial, target);
    return {path: target, source: where.url === undefined ? `file ${join(where.folder!, file)}` : new URL(file, where.url).href,
      sha256: actual};
  } finally {
    await rm(partial, {force: true});
  }
}
