import {mkdir, readFile, rename, rm, stat, writeFile} from "node:fs/promises";
import {join} from "node:path";
import {distributionDataRoot} from "./distribution-layout.js";

/** The last distribution packed from a project: its package fingerprint and
 * content/save version. It no longer decides which saves load (every release
 * of a game loads the saves of earlier ones); it records what shipped, so a
 * version change without a declared save migration can be pointed out. */
export interface ReleaseLineage {
  readonly packageFingerprint: string;
  readonly contentVersion: string;
  readonly saveVersion: number;
}

interface VersionedProject {
  readonly id: string;
  readonly contentVersion: string;
  readonly saveVersion: number;
  readonly saveMigrations?: readonly {
    readonly from: {readonly contentVersion: string; readonly saveVersion: number};
    readonly to: {readonly contentVersion: string; readonly saveVersion: number};
  }[];
}

export const releaseLineageFile = ".prismatix-release/lineage.json";

const fingerprintPattern = /^[0-9a-f]{64}$/u;

function record(value: unknown): Record<string, unknown> | undefined {
  return typeof value === "object" && value !== null && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
}

async function boundedText(path: string, limit: number): Promise<string | undefined> {
  try {
    const info = await stat(path);
    if (!info.isFile() || info.size > limit)
      throw new Error(`${path} is not a regular file of at most ${limit} bytes`);
    return await readFile(path, "utf8");
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code === "ENOENT") return undefined;
    throw error;
  }
}

/** Reads the project's lineage; undefined when the project has none yet. A
 * file 0.1.0 wrote also lists compatibleSaveFingerprints and legacyReaders;
 * they are ignored. */
export async function readReleaseLineage(projectRoot: string, gameId: string):
    Promise<ReleaseLineage | undefined> {
  const path = join(projectRoot, releaseLineageFile);
  const text = await boundedText(path, 1024 * 1024);
  if (text === undefined) return undefined;
  const invalid = (reason: string) => new Error(`${path} is invalid: ${reason}`);
  let document: Record<string, unknown> | undefined;
  try { document = record(JSON.parse(text) as unknown); } catch { throw invalid("not JSON"); }
  if (document?.format !== "PrismatiXReleaseLineage" || document.schemaRevision !== 1)
    throw invalid("expected format PrismatiXReleaseLineage, schemaRevision 1");
  if (document.gameId !== gameId)
    throw invalid(`it records game ${JSON.stringify(document.gameId)}, not ${JSON.stringify(gameId)}`);
  const {packageFingerprint, contentVersion, saveVersion} = document;
  if (typeof packageFingerprint !== "string" || !fingerprintPattern.test(packageFingerprint))
    throw invalid("packageFingerprint must be 64 lowercase hex digits");
  if (typeof contentVersion !== "string" || contentVersion.length === 0)
    throw invalid("contentVersion must be a non-empty string");
  if (!Number.isSafeInteger(saveVersion) || Number(saveVersion) < 1)
    throw invalid("saveVersion must be a positive integer");
  return {packageFingerprint, contentVersion, saveVersion: Number(saveVersion)};
}

/** The lineage of a packaged distribution; undefined when the directory holds
 * no readable package of this game. */
export async function distributionLineage(distribution: string, gameId: string):
    Promise<ReleaseLineage | undefined> {
  let manifest: Record<string, unknown> | undefined;
  try {
    const text = await boundedText(join(await distributionDataRoot(distribution), "Package", "manifest.json"),
      4 * 1024 * 1024);
    manifest = text === undefined ? undefined : record(JSON.parse(text) as unknown);
  } catch {
    return undefined;
  }
  const {packageFingerprint, contentVersion, saveVersion} = manifest ?? {};
  if (manifest?.gameId !== gameId || typeof packageFingerprint !== "string" ||
      !fingerprintPattern.test(packageFingerprint.toLowerCase()) ||
      typeof contentVersion !== "string" || !Number.isSafeInteger(saveVersion))
    return undefined;
  return {packageFingerprint: packageFingerprint.toLowerCase(), contentVersion,
    saveVersion: Number(saveVersion)};
}

/** Records the packed distribution as the project's latest release. Returns
 * true when the file changed. */
export async function recordReleaseLineage(projectRoot: string, gameId: string,
    lineage: ReleaseLineage): Promise<boolean> {
  const path = join(projectRoot, releaseLineageFile);
  const text = `${JSON.stringify({
    format: "PrismatiXReleaseLineage", schemaRevision: 1, gameId,
    packageFingerprint: lineage.packageFingerprint,
    contentVersion: lineage.contentVersion, saveVersion: lineage.saveVersion,
  }, null, 2)}\n`;
  if (await boundedText(path, 1024 * 1024).catch(() => undefined) === text) return false;
  await mkdir(join(projectRoot, ".prismatix-release"), {recursive: true});
  const temporary = `${path}.${process.pid}.tmp`;
  try {
    await writeFile(temporary, text, "utf8");
    await rename(temporary, path);
  } finally {
    await rm(temporary, {force: true});
  }
  return true;
}

/** Points out a content/save version change since the recorded release that
 * no save migration starts from. Its saves still load, as they are; a
 * migration is how to say that Story variables changed meaning. */
export function saveMigrationHint(project: VersionedProject,
    previous: ReleaseLineage | undefined): string | undefined {
  if (previous === undefined ||
      (previous.contentVersion === project.contentVersion &&
        previous.saveVersion === project.saveVersion))
    return undefined;
  if ((project.saveMigrations ?? []).some(migration =>
      migration.from.contentVersion === previous.contentVersion &&
      migration.from.saveVersion === previous.saveVersion))
    return undefined;
  return `The previous release used contentVersion ${JSON.stringify(previous.contentVersion)} / ` +
    `saveVersion ${previous.saveVersion}; this package uses contentVersion ` +
    `${JSON.stringify(project.contentVersion)} / saveVersion ${project.saveVersion}, and no ` +
    "saveMigrations entry starts from the previous version. Its saves load as they are; " +
    "declare a save migration if Story variables changed meaning.";
}
