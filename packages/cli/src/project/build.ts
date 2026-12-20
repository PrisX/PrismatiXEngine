// Compiling a project into a Runtime artifact and publishing it safely,
// reusing what an earlier build left unchanged.
import {pseudoLocalizeCharacterNames, pseudoLocalizedArtifact} from "../l10n/pseudo.js";
import {createHash} from "node:crypto";
import {existsSync} from "node:fs";
import {copyFile, link, mkdir, readdir, rm, stat, writeFile} from "node:fs/promises";
import {basename, dirname, join} from "node:path";
import {type BuildArtifact, type ProjectDistribution, StoryProjectCompilationCache} from "@prisx/prismatix-authoring-sdk";
import {buildProgress, printDiagnostics, progress, storyProgressReporter} from "../cli/diagnostics.js";
import type {Options} from "../cli/parse.js";
import {recordDevelopmentInputs} from "../dev-inputs.js";
import {type TranscodedFile, transcodeMedia} from "../media-transcode.js";
import {
  fingerprintFile, type InPlaceEntry, publishDirectory, type PublishedInput, publishedInputs,
  rememberedFingerprint, retainPublishedDirectoryIfMatching, saveRememberedFingerprints,
  updateOwnedDirectoryInPlace, verifiedPublishedInputs,
} from "../output-safety.js";
import {discoverRuntimeTool} from "../runtime-discovery.js";
import {currentCompilerIdentity, loadStoryCompilationCache, saveStoryCompilationCache} from "../story-disk-cache.js";
import {typescriptIdentity} from "../typescript.js";
import {mebibytes, object, pathWithin, projectFile} from "./common.js";
import {assertLoadedTextSourcesUnchanged, compileLoaded, type LoadedProject, loadProject} from "./load.js";
import {runtimeOptions} from "./native.js";
import {invocation, resolvePath as resolve} from "../cli/io.js";

/** Every generated input of an artifact: text documents and the binary
 * Runtime IR and source maps. */
export function generatedFiles(artifact: Pick<BuildArtifact, "files" | "binaryFiles">):
  Array<[string, string | Uint8Array]> {
  return [...Object.entries(artifact.files), ...Object.entries(artifact.binaryFiles)];
}

function contentSize(content: string | Uint8Array): number {
  return typeof content === "string" ? Buffer.byteLength(content, "utf8") : content.byteLength;
}

function contentHash(content: string | Uint8Array): string {
  const hash = createHash("sha256");
  if (typeof content === "string") hash.update(content, "utf8");
  else hash.update(content);
  return hash.digest("hex");
}

/** Where a development build remembers the hashes of the project's media. */
export function sourceFingerprintCache(root: string): string {
  return join(root, ".prismatix", "cache");
}

/** A source file's SHA-256; with a development cache, reused while its identity is unchanged. */
function sourceFingerprint(path: string, developmentCache: string | undefined): Promise<string> {
  return developmentCache === undefined ? fingerprintFile(path) : rememberedFingerprint(path, developmentCache);
}

export interface BuildResult {readonly root: string; readonly artifact: BuildArtifact; readonly output: string; readonly dependencies: ReadonlySet<string>; readonly protectedPaths: readonly string[]}

export interface ReusableArtifactInputs {
  readonly root: string;
  readonly byUri: ReadonlyMap<string, PublishedInput>;
}

/** Content comparison is only a no-op probe; a mismatch falls through to the
 * normal safe publisher. Timestamps and file sizes alone never establish it,
 * except for a development run's artifact (`quickRoot`): there a source no
 * newer than its copy, with the same size, is taken as unchanged without
 * reading it, so Play on a large game does not re-hash thousands of files. */
export async function matchingArtifactFiles(loaded: LoadedProject, artifact: BuildArtifact,
  previousInputs: readonly PublishedInput[],
  transcoded?: ReadonlyMap<string, TranscodedFile>,
  quickRoot?: string,
  /** A development build's sourceFingerprintCache. */
  developmentCache?: string): Promise<ReadonlyMap<string, string> | undefined> {
  const generated = generatedFiles(artifact);
  const total = generated.length + artifact.dependencies.length;
  if (previousInputs.length !== total) return undefined;
  const previous = new Map(previousInputs.map(input => [input.uri, input]));
  const matching = new Map<string, string>();
  let current = 0;
  let bytes = 0;
  buildProgress("compare-unchanged", 0, total);
  // Every input; buildProgress keeps the records to a sane rate.
  const report = (input: string): void => {
    buildProgress("compare-unchanged", current, total, bytes, current === total, undefined, input);
  };
  for (const [uri, content] of generated) {
    const old = previous.get(uri);
    if (old === undefined || matching.has(uri)) return undefined;
    const size = contentSize(content);
    if (size !== old.size || contentHash(content) !== old.fingerprint) return undefined;
    matching.set(uri, old.fingerprint);
    bytes += size;
    current += 1;
    report(uri);
  }
  for (let start = 0; start < artifact.dependencies.length; start += 8) {
    const batch = artifact.dependencies.slice(start, start + 8);
    const compared = await Promise.all(batch.map(async dependency => {
      const old = previous.get(dependency.logicalPath);
      if (old === undefined || matching.has(dependency.logicalPath)) return undefined;
      const encoded = transcoded?.get(dependency.logicalPath);
      if (encoded !== undefined)
        return encoded.size === old.size && encoded.fingerprint === old.fingerprint ? old : undefined;
      const source = projectFile(loaded.root, dependency.source);
      const info = await stat(source);
      if (!info.isFile() || info.size !== old.size) return undefined;
      if (quickRoot !== undefined) {
        const copy = await stat(projectFile(quickRoot, dependency.logicalPath)).catch(() => undefined);
        if (copy?.isFile() && copy.size === info.size && info.mtimeMs <= copy.mtimeMs) return old;
      }
      if (await sourceFingerprint(source, developmentCache) !== old.fingerprint) return undefined;
      return old;
    }));
    if (compared.some(value => value === undefined)) return undefined;
    for (const [index, old] of compared.entries()) {
      const uri = batch[index]!.logicalPath;
      matching.set(uri, old!.fingerprint);
      bytes += old!.size;
      current += 1;
      report(uri);
    }
  }
  return matching.size === total ? matching : undefined;
}

export async function copyRuntimeInputs(loaded: LoadedProject, artifact: BuildArtifact, staging: string,
  reuse?: ReusableArtifactInputs,
  linkedOutputFiles?: Map<string, PublishedInput>,
  transcoded?: ReadonlyMap<string, TranscodedFile>,
  /**
   * A development run's own artifact: as in matchingArtifactFiles, a source
   * no newer than its previous copy, with the same size, is reused without
   * re-hashing it, so editing one Story line does not re-read every file.
   */
  quick = false,
  /**
   * A development build's sourceFingerprintCache: a source whose size and
   * modification time (file identity) are unchanged is not hashed again.
   */
  developmentCache?: string): Promise<{readonly files: number; readonly bytes: number}> {
  const generated = generatedFiles(artifact);
  const total = generated.length + artifact.dependencies.length;
  const readyDirectories = new Map<string, Promise<void>>();
  const ensureDirectory = (directory: string): Promise<void> => {
    let ready = readyDirectories.get(directory);
    if (ready === undefined) {
      ready = mkdir(directory, {recursive: true}).then(() => undefined);
      readyDirectories.set(directory, ready);
    }
    return ready;
  };
  let current = 0;
  let bytes = 0;
  let reusedFiles = 0;
  let reusedBytes = 0;
  buildProgress("copy", 0, total);
  // Every input; buildProgress keeps the records to a sane rate.
  const report = (input: string): void => {
    buildProgress("copy", current, total, bytes, current === total,
      {files: reusedFiles, bytes: reusedBytes}, input);
  };
  // The default locale's program is the default program: the same tens of MB
  // under two paths. Write it once and link the second path to it.
  const writtenTexts = new Map<string | Uint8Array, string>();
  for (const [virtualPath, text] of generated) {
    const destination = projectFile(staging, virtualPath);
    await ensureDirectory(dirname(destination));
    const written = text.length >= 1024 * 1024 ? writtenTexts.get(text) : undefined;
    let linked = false;
    if (written !== undefined) {
      try { await link(written, destination); linked = true; }
      catch (error) {
        if (!["EXDEV", "EPERM", "EOPNOTSUPP", "ENOSYS"].includes(
          (error as NodeJS.ErrnoException).code ?? "")) throw error;
      }
    }
    if (!linked) await (typeof text === "string" ? writeFile(destination, text, "utf8") : writeFile(destination, text));
    if (text.length >= 1024 * 1024 && written === undefined) writtenTexts.set(text, destination);
    bytes += contentSize(text);
    current += 1;
    report(virtualPath);
  }
  // A small batch keeps media copies off the one-file-at-a-time path without
  // opening thousands of files at once. Await every task in a failed batch
  // before publication removes staging, so no copy can outlive its directory.
  const copyBatchSize = quick ? 32 : 8;
  // distribution.linkMedia: hard-link media from the project into the
  // artifact instead of copying it (same volume only), so a multi-GiB game
  // is not stored twice. The artifact then shares those files with the
  // project; editing one in place changes both, as a rebuild would.
  const linkMedia = object(object(loaded.project)?.distribution)?.linkMedia === true;
  for (let start = 0; start < artifact.dependencies.length; start += copyBatchSize) {
    const batch = artifact.dependencies.slice(start, start + copyBatchSize);
    const results = await Promise.allSettled(batch.map(async (dependency) => {
      const destination = projectFile(staging, dependency.logicalPath);
      await ensureDirectory(dirname(destination));
      // distribution.transcode puts a smaller encoding under the same path.
      const encoded = transcoded?.get(dependency.logicalPath);
      const source = encoded?.file ?? projectFile(loaded.root, dependency.source);
      const previous = reuse?.byUri.get(dependency.logicalPath);
      let reused = false;
      if (previous !== undefined) {
        const sourceInfo = await stat(source);
        const oldPath = projectFile(reuse!.root, dependency.logicalPath);
        const unchanged = async (): Promise<boolean> => {
          if (!sourceInfo.isFile() || sourceInfo.size !== previous.size) return false;
          if (encoded !== undefined) return encoded.fingerprint === previous.fingerprint;
          if (quick) {
            const copy = await stat(oldPath).catch(() => undefined);
            if (copy?.isFile() && copy.size === sourceInfo.size && sourceInfo.mtimeMs <= copy.mtimeMs)
              return true;
          }
          return await sourceFingerprint(source, developmentCache) === previous.fingerprint;
        };
        if (await unchanged()) {
          try { await link(oldPath, destination); reused = true; }
          catch (error) {
            if (!["EXDEV", "EPERM", "EOPNOTSUPP", "ENOSYS", "ENOENT"].includes(
              (error as NodeJS.ErrnoException).code ?? "")) throw error;
          }
        }
      }
      let linkedSource = false;
      // Cached encodings belong to the CLI, so they are always linked.
      if (!reused && (linkMedia || encoded !== undefined)) {
        try { await link(source, destination); linkedSource = true; }
        catch (error) {
          if (!["EXDEV", "EPERM", "EOPNOTSUPP", "ENOSYS"].includes(
            (error as NodeJS.ErrnoException).code ?? "")) throw error;
        }
      }
      if (!reused && !linkedSource) await copyFile(source, destination);
      if (reused && linkedOutputFiles !== undefined) {
        linkedOutputFiles.set(dependency.logicalPath, previous!);
      }
      const size = reused ? previous!.size : (await stat(destination)).size;
      bytes += size;
      if (reused) { reusedFiles += 1; reusedBytes += size; }
      current += 1;
      report(dependency.logicalPath);
    }));
    const failed = results.find((result) => result.status === "rejected");
    if (failed?.status === "rejected") throw failed.reason;
  }
  if (total === 0) buildProgress("copy", 0, 0, 0, true);
  return {files: reusedFiles, bytes: reusedBytes};
}

/**
 * What a development run still packs: documents the Packager reads to check
 * the game (Story, characters, UI, extensions and their scripts, fonts,
 * effects). Every other resource (pictures, sound, video, a port's own data
 * files) stays in the project folder for the Player to read in place.
 */
export const packedDocumentExtension = /\.(?:px[a-z-]+|js|mjs|cjs|json|ttf|otf|ttc|woff2?|hlsl|spv|dxil|msl|wgsl|metallib)$/iu;

/** The resources a development run serves from the project folder (same path, not a document). */
export function looseMediaPaths(artifact: BuildArtifact): Set<string> {
  return new Set(artifact.dependencies.filter((dependency) =>
    dependency.logicalPath === dependency.source && !packedDocumentExtension.test(dependency.logicalPath))
    .map((dependency) => dependency.logicalPath));
}

/** Where `run --dev` records what its artifact was built from (beside it, the CLI's own). */
export function developmentInputsPath(output: string): string {
  return join(dirname(output), `.${basename(output)}.inputs.json`);
}

/** The tools and options a development build's record holds for. */
export function developmentBuildIdentity(registryOverride: string | undefined, runtimeHint: string | undefined,
  packagerPath: string | undefined, looseMedia: boolean): string {
  return JSON.stringify([currentCompilerIdentity(), typescriptIdentity(), process.version,
    registryOverride ?? null, runtimeHint ?? null, packagerPath ?? null, looseMedia]);
}

/**
 * `run --dev`: brings the CLI's own artifact up to date in place
 * (updateOwnedDirectoryInPlace). A file is unchanged when its content hash
 * matches, or for a resource, as in matchingArtifactFiles, when its source is
 * no newer than its copy and has the same size. False when the output cannot
 * be updated that way; the caller then publishes a new copy.
 */
export async function updateDevelopmentArtifact(loaded: LoadedProject, artifact: BuildArtifact,
  output: string, previousInputs: readonly PublishedInput[], protectedPaths: readonly string[],
  transcoded?: ReadonlyMap<string, TranscodedFile>): Promise<boolean> {
  const previous = new Map(previousInputs.map((input) => [input.uri, input]));
  const generated = generatedFiles(artifact);
  const total = generated.length + artifact.dependencies.length;
  buildProgress("update-artifact", 0, total);
  const entries: InPlaceEntry[] = [];
  for (const [uri, text] of generated) {
    const size = contentSize(text);
    const fingerprint = contentHash(text);
    const old = previous.get(uri);
    entries.push(old !== undefined && old.size === size && old.fingerprint === fingerprint
      ? {uri, fingerprint, size}
      : {uri, fingerprint, size, write: (path) => typeof text === "string"
        ? writeFile(path, text, {encoding: "utf8", flag: "wx"}) : writeFile(path, text, {flag: "wx"})});
  }
  const linkMedia = object(object(loaded.project)?.distribution)?.linkMedia === true;
  for (let start = 0; start < artifact.dependencies.length; start += 64) {
    const batch = await Promise.all(artifact.dependencies.slice(start, start + 64).map(
      async (dependency): Promise<InPlaceEntry | undefined> => {
        const uri = dependency.logicalPath;
        const encoded = transcoded?.get(uri);
        const source = encoded?.file ?? projectFile(loaded.root, dependency.source);
        const info = await stat(source).catch(() => undefined);
        if (info === undefined || !info.isFile()) return undefined;
        const old = previous.get(uri);
        if (old !== undefined && old.size === info.size) {
          if (encoded !== undefined) {
            if (encoded.fingerprint === old.fingerprint) return {uri, fingerprint: old.fingerprint, size: info.size};
          } else {
            const copy = await stat(projectFile(output, uri)).catch(() => undefined);
            if (copy?.isFile() && copy.size === info.size && info.mtimeMs <= copy.mtimeMs)
              return {uri, fingerprint: old.fingerprint, size: info.size};
          }
        }
        return {uri, fingerprint: encoded?.fingerprint ?? await fingerprintFile(source), size: info.size,
          write: async (path) => {
            if (linkMedia || encoded !== undefined) {
              try { await link(source, path); return; }
              catch (error) {
                if (!["EXDEV", "EPERM", "EOPNOTSUPP", "ENOSYS"].includes(
                  (error as NodeJS.ErrnoException).code ?? "")) throw error;
              }
            }
            await copyFile(source, path);
          }};
      }));
    if (batch.some((entry) => entry === undefined)) return false;
    entries.push(...batch as InPlaceEntry[]);
  }
  // Sources edited during this build only make the artifact older than the
  // project; the next run compares them again. Unlike a publication, the
  // marker is not held back for a recheck of every text source.
  const updated = await updateOwnedDirectoryInPlace({output, projectRoot: loaded.root, protectedPaths},
    entries);
  if (updated) buildProgress("update-artifact", entries.filter((entry) => entry.write !== undefined).length,
    total, 0, true);
  return updated;
}

export function protectedInputs(loaded: LoadedProject, artifact: BuildArtifact): string[] {
  // Catalog assets and resourceIncludes appear in both dependency sets. A
  // large VN can otherwise realpath the same tens of thousands of sources
  // twice at each output-safety boundary.
  return [...new Set([loaded.projectPath, ...loaded.dependencies,
    ...["Story", "Assets", "Content", "Scripts", "Extensions"].map((name) => join(loaded.root, name)),
    ...artifact.dependencies.map((dependency) => projectFile(loaded.root, dependency.source))])];
}

/**
 * In an artifact built with temporary Story save IDs (`build --artifact-only
 * --provisional-ids`); pack --artifact refuses such an artifact.
 */
export const provisionalIdsMarker = "Runtime/provisional-ids.json";
/**
 * In an artifact built with stand-ins for missing pictures (`build
 * --artifact-only --placeholder-images`); pack --artifact and create-overlay
 * refuse such an artifact.
 */
export const placeholderImagesMarker = "Runtime/placeholder-images.json";

export async function buildProject(projectArgument: string | undefined, outputArgument: string | undefined,
  committedRevision?: number, registryOverride?: string, runtimeHint?: string,
  packagerPath?: string, storyCompilationCache?: StoryProjectCompilationCache,
  previousBuild?: BuildResult, transcodeTool?: () => Promise<string>,
  development = false,
  /**
   * `run --dev`: the artifact holds only what the build produced and the
   * resources whose package path differs from their project path; the Player
   * reads the rest from the project folder (PRISMATIX_CONTENT_FALLBACK).
   */
  looseMedia = false,
  /**
   * Story lines not yet in their .pxids.json map get temporary IDs (a
   * PXSTORY1405 warning) instead of failing: development builds, and
   * `build --artifact-only --provisional-ids` for a Studio Preview. Such an
   * artifact carries provisionalIdsMarker and pack refuses it.
   */
  provisionalStoryIds = development,
  /**
   * Missing pictures compile to labelled stand-ins (a PXSTORY1160 warning):
   * development builds, and `build --artifact-only --placeholder-images` for
   * a Studio Preview. Such an artifact carries placeholderImagesMarker and
   * pack refuses it.
   */
  placeholderImages = development,
  /** `build --pseudo-localize`: every language shows pseudo-localised text. */
  pseudoLocalize = false): Promise<BuildResult> {
  const startedAt = Date.now();
  buildProgress("load", 0, 1);
  const loaded = await loadProject(projectArgument);
  if (pseudoLocalize) pseudoLocalizeCharacterNames(loaded.project, loaded.documents, loaded.locales);
  buildProgress("load", 1, 1, 0, true);
  const output = resolve(outputArgument ?? join(loaded.root, ".prismatix", "build"));
  const reuseRoot = previousBuild?.output ?? output;
  let preflightInputs: readonly PublishedInput[] | undefined;
  let destinationEmpty = false;
  if (existsSync(output)) {
    destinationEmpty = (await readdir(output)).length === 0;
    if (!destinationEmpty) {
      try {
        // Name/ownership validation is cheap relative to compiling a large
        // Story or copying its media. Full content hashes remain mandatory
        // immediately before publication.
        preflightInputs = await publishedInputs(output);
      } catch (error) {
        const detail = error instanceof Error ? error.message : String(error);
        throw new Error(`${detail}. Existing output was preserved; use --output ` +
          "<new-empty-directory> for a fresh artifact, or reconcile the existing output first.",
          {cause: error});
      }
    }
  }
  buildProgress("compile", 0, 1);
  const effectiveStoryCompilationCache = storyCompilationCache ??
    await loadStoryCompilationCache(loaded.root);
  const compiled = await compileLoaded(loaded, committedRevision, registryOverride,
    runtimeHint, packagerPath, storyProgressReporter(), effectiveStoryCompilationCache, development,
    provisionalStoryIds, placeholderImages);
  printDiagnostics(compiled.diagnostics);
  if (!compiled.valid || compiled.artifact === undefined) throw new Error("Project validation or compilation failed");
  buildProgress("compile", 1, 1, 0, true);
  const protectedPaths = protectedInputs(loaded, compiled.artifact);
  const dependencies = new Set(loaded.dependencies);
  for (const dependency of compiled.artifact.dependencies) {
    try { dependencies.add(projectFile(loaded.root, dependency.source)); }
    catch { /* Compiler paths are advisory. */ }
  }
  const transcoded = transcodeTool === undefined ? undefined
    : await transcodeArtifactMedia(loaded, compiled.artifact, transcodeTool);
  // What goes into the artifact folder: everything, or for a loose run only
  // the resources the project folder cannot serve under their package path.
  const loose = looseMedia ? looseMediaPaths(compiled.artifact) : new Set<string>();
  // A development build (prismatix dev, the Studio's Play) may have both, so
  // its artifact always carries both markers and pack --artifact refuses it.
  const markers: Record<string, string> = {};
  if (provisionalStoryIds || development)
    markers[provisionalIdsMarker] = `${JSON.stringify({
      format: "PrismatiXProvisionalIds", schemaRevision: 1,
      note: "A development build, or built with --provisional-ids: Story lines may have temporary save IDs. Not for pack or release."})}\n`;
  if (placeholderImages || development)
    markers[placeholderImagesMarker] = `${JSON.stringify({
      format: "PrismatiXPlaceholderImages", schemaRevision: 1,
      note: "A development build, or built with --placeholder-images: missing pictures may be labelled stand-ins. Not for pack or release."})}\n`;
  const marked: BuildArtifact = Object.keys(markers).length === 0 ? compiled.artifact
    : {...compiled.artifact, files: {...compiled.artifact.files, ...markers}};
  const localized = pseudoLocalize ? pseudoLocalizedArtifact(marked) : marked;
  const published: BuildArtifact = !looseMedia ? localized : {...localized,
    dependencies: localized.dependencies.filter((dependency) =>
      !loose.has(dependency.logicalPath) || transcoded?.has(dependency.logicalPath) === true)};
  if (looseMedia)
    progress({severity: "information", code: "PXCLI1313", phase: "loose-media",
      files: compiled.artifact.dependencies.length - published.dependencies.length,
      message: `Leaving ${compiled.artifact.dependencies.length - published.dependencies.length} resources in the project folder`});
  // A development run's own artifact is updated in place, whether or not
  // anything changed: unchanged files stay, a Story edit writes a few, and
  // nothing is staged, fingerprinted again or rechecked as a whole.
  const inPlace = development && preflightInputs !== undefined && resolve(reuseRoot) === output &&
    pathWithin(join(loaded.root, ".prismatix"), output);
  const inputsRecord = development ? developmentInputsPath(output) : undefined;
  const developmentCache = development ? sourceFingerprintCache(loaded.root) : undefined;
  if (inputsRecord !== undefined) await rm(inputsRecord, {force: true});
  const recordInputs = async (): Promise<void> => {
    if (inputsRecord === undefined) return;
    await recordDevelopmentInputs(inputsRecord, {
      identity: developmentBuildIdentity(registryOverride, runtimeHint, packagerPath, looseMedia),
      files: [...loaded.textSnapshots.keys(), ...loaded.readResources, ...invocation().runtimeManifestInputs,
        ...published.dependencies.map((dependency) => projectFile(loaded.root, dependency.source))],
      directories: [...loaded.consultedDirectories],
      absent: [...loaded.absentTextInputs],
      externalInputs: looseMedia ? [...loose] : []}, startedAt);
  };
  if (inPlace && await updateDevelopmentArtifact(loaded, published, output, preflightInputs!,
    // The output is inside the project's .prismatix, which the build never
    // reads: checking it against the project's top folders keeps it apart
    // from every authored input without resolving each of their files.
    [loaded.projectPath, ...["Story", "Assets", "Content", "Scripts", "Extensions"]
      .map((name) => join(loaded.root, name))], transcoded)) {
    await saveStoryCompilationCache(loaded.root, effectiveStoryCompilationCache);
    await recordInputs();
    return {root: loaded.root, artifact: compiled.artifact, output, dependencies, protectedPaths};
  }
  if (preflightInputs !== undefined) {
    const matching = await matchingArtifactFiles(loaded, published, preflightInputs,
      transcoded, development ? output : undefined, developmentCache);
    if (matching !== undefined && await retainPublishedDirectoryIfMatching({
      output, projectRoot: loaded.root, protectedPaths,
      onProgress: value => buildProgress(value.phase, value.files, undefined,
        value.bytes, value.done, undefined, value.input),
    }, matching, async () => {
      await assertLoadedTextSourcesUnchanged(loaded);
      return true;
    })) {
      const retainedBytes = preflightInputs.reduce((sum, input) => sum + input.size, 0);
      buildProgress("reuse-artifact", preflightInputs.length, preflightInputs.length,
        retainedBytes, true, {files: preflightInputs.length, bytes: retainedBytes});
      await saveStoryCompilationCache(loaded.root, effectiveStoryCompilationCache);
      await recordInputs();
      return {root: loaded.root, artifact: compiled.artifact, output, dependencies,
        protectedPaths};
    }
  }
  let reuse: ReusableArtifactInputs | undefined;
  if (existsSync(reuseRoot) && !(resolve(reuseRoot) === output && destinationEmpty)) {
    try {
      const inputs = resolve(reuseRoot) === output && preflightInputs !== undefined
        ? preflightInputs : await publishedInputs(reuseRoot);
      reuse = {root: reuseRoot,
        byUri: new Map(inputs.map((input) => [input.uri, input]))};
    } catch (error) {
      // A nonempty destination that fails its name/ownership scan will also
      // fail publication. Stop before copying multi-GiB inputs into staging;
      // only a separate previous preview revision may be ignored for reuse.
      if (resolve(reuseRoot) === output && (await readdir(reuseRoot)).length > 0) {
        const detail = error instanceof Error ? error.message : String(error);
        throw new Error(`${detail}. Existing output was preserved; use --output ` +
          "<new-empty-directory> for a fresh artifact, or reconcile the existing output first.",
          {cause: error});
      }
      printDiagnostics([{severity: "warning", code: "PXCLI1610",
        message: "Previous artifact cannot be reused; copying source resources",
        path: reuseRoot, hint: String(error)}]);
    }
  }
  let reused: {readonly files: number; readonly bytes: number} = {files: 0, bytes: 0};
  const linkedOutputFiles = new Map<string, PublishedInput>();
  buildProgress("publish", 0, 1);
  await publishDirectory({output, projectRoot: loaded.root,
    verifyExistingBeforeBuild: false,
    linkedOutputFiles,
    beforePromotion: async () => {
      await assertLoadedTextSourcesUnchanged(loaded);
      // publishDirectory checks the destination immediately after this hook.
      // When it is also the reuse source, another full hash here would read
      // multi-GiB media twice without strengthening the publication boundary.
      if (reuse !== undefined && reused.files > 0 && resolve(reuse.root) !== output)
        await verifiedPublishedInputs(reuse.root,
          (value) => buildProgress(value.phase, value.files, undefined,
            value.bytes, value.done, undefined, value.input));
    },
    protectedPaths,
    onProgress: (value) => buildProgress(value.phase, value.files, undefined,
      value.bytes, value.done, undefined, value.input)}, async (staging) => {
    reused = await copyRuntimeInputs(loaded, published, staging, reuse,
      reuse !== undefined && resolve(reuse.root) === output ? linkedOutputFiles : undefined,
      transcoded, development && reuse !== undefined && resolve(reuse.root) === output,
      developmentCache);
  });
  buildProgress("publish", 1, 1, 0, true);
  if (developmentCache !== undefined) await saveRememberedFingerprints(developmentCache);
  await saveStoryCompilationCache(loaded.root, effectiveStoryCompilationCache);
  await recordInputs();
  return {root: loaded.root, artifact: compiled.artifact, output, dependencies,
    protectedPaths};
}

/** distribution.transcode for a distribution artifact; `dev` skips it. */
export async function transcodeArtifactMedia(loaded: LoadedProject, artifact: BuildArtifact,
  tool: () => Promise<string>): Promise<ReadonlyMap<string, TranscodedFile> | undefined> {
  const settings = (object(loaded.project)?.distribution as ProjectDistribution | undefined)?.transcode;
  if (settings === undefined) return undefined;
  const {files, summary} = await transcodeMedia({root: loaded.root, settings,
    dependencies: artifact.dependencies,
    sourcePath: (dependency) => projectFile(loaded.root, dependency.source), tool,
    onProgress: (phase, current, total, bytes, done, input) =>
      buildProgress(phase, current, total, bytes, done, undefined, input)});
  const describe = (label: string, totals: typeof summary.images): string =>
    `${totals.files} ${label} ${mebibytes(totals.inputBytes)} -> ${mebibytes(totals.outputBytes)}`;
  progress({severity: "information", code: "PXCLI1230", phase: "transcode-summary",
    images: summary.images, audio: summary.audio, encoded: summary.encoded,
    cached: summary.cached, kept: summary.kept, failed: summary.failed.length,
    message: `distribution.transcode: ${describe("images", summary.images)}, ` +
      `${describe("audio files", summary.audio)} (${summary.encoded} encoded now, ` +
      `${summary.cached} from cache, ${summary.kept} kept original)`});
  if (summary.unavailable !== undefined)
    progress({severity: "warning", code: "PXCLI1232", phase: "transcode-summary",
      message: `Warning: media was not transcoded and ships as authored: ${summary.unavailable}`});
  for (const failure of summary.failed.slice(0, 20))
    progress({severity: "warning", code: "PXCLI1231", path: failure.path,
      message: `Warning: ${failure.path} could not be transcoded and ships as authored: ${failure.detail}`});
  if (summary.failed.length > 20)
    progress({severity: "warning", code: "PXCLI1231",
      message: `Warning: ${summary.failed.length - 20} more media files could not be transcoded`});
  return files;
}

export function transcodeToolFor(options: Options, packager?: string): (() => Promise<string>) | undefined {
  if (options.flags.has("no-transcode")) return undefined;
  return packager !== undefined ? async () => packager
    : async () => (await discoverRuntimeTool("packager", runtimeOptions(options))).path;
}
