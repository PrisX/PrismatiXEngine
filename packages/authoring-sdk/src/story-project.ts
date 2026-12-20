import {compileStory, parseStory} from "./story.js";
import type {StoryPerformanceLibrary} from "./story-performances.js";
import {fnv1a64 as stableId} from "./fnv1a64.js";
import {authorDiagnostics} from "./diagnostic-hints.js";
import {normalizeStoryName} from "./story-names.js";
import {applyStoryIdentityMap, storyRequiresIdentityMap,
  synchronizeStoryIdentityMap} from "./story-external-identity.js";
import {jsonPointerSpans} from "./json-source-spans.js";
import {closestName} from "./player-ui-contract.js";
import type {ProjectAssetDescriptor} from "./resources.js";
import type {StoryAssetIndex} from "./story-assets.js";
import type {StoryMacroLibrary} from "./story-macros.js";
import type {StoryPortraitIndex} from "./portrait.js";
import type {
  AuthoringDiagnostic,
  CharacterDocument,
  ExtensionManifest,
  GameDocument,
  RuntimeIrOperation,
  SourceMapEntry,
  RuntimeSourceMap,
  SourceSpan,
  StoryArgument,
  StoryCompileResult,
  StoryDocument,
  StoryNode,
} from "./types.js";

export interface StoryIndexChapter {
  readonly id: string;
  readonly title: string;
  readonly scenes: readonly string[];
}

export interface StoryIndexScene {
  readonly id: string;
  readonly title?: string;
  // Keeps explicit [id] operation anchors stable when authored content is
  // moved between scenes. Shared namespaces require globally unique ids.
  readonly identityNamespace?: string;
  readonly sources: Readonly<Record<string, string>>;
  readonly requiredLabels?: readonly string[];
}

export interface StoryIndexDocument {
  readonly format: "PrismatiXStoryIndex";
  readonly schemaRevision: 1;
  readonly id: string;
  readonly entryScene: string;
  readonly chapters: readonly StoryIndexChapter[];
  readonly scenes: readonly StoryIndexScene[];
}

/** Synchronous, per-locale scene progress. A skipped or invalid scene still
 * advances the count so consumers can distinguish work from a stalled build. */
export interface StoryProjectProgress {
  readonly phase: "parse" | "compile";
  readonly locale: string;
  readonly sceneId: string;
  readonly sourcePath?: string;
  readonly current: number;
  readonly total: number;
  /** The phase reused a previously verified parse or compile result. */
  readonly cached?: boolean;
}

export interface StoryProjectCompileContext {
  readonly storyIndex: StoryIndexDocument;
  readonly locale: string;
  // Source text keyed by the exact locale-specific path stored in story.pxindex.
  // Keeping IO outside the compiler makes the same API usable from Node, a
  // browser Editor, tests, and future non-filesystem project providers.
  readonly sourceFiles: Readonly<Record<string, string>>;
  readonly storyIndexPath?: string;
  /** Exact JSON text used to parse storyIndex, for index declaration spans. */
  readonly storyIndexSource?: string;
  readonly documentId?: string;
  readonly committedRevision?: number;
  readonly characters?: readonly CharacterDocument[];
  readonly game?: GameDocument;
  readonly extensions?: readonly ExtensionManifest[];
  readonly resources?: Readonly<Record<string, string>>;
  readonly resourceAssets?: readonly ProjectAssetDescriptor[];
  readonly storyAssets?: StoryAssetIndex;
  /** Project-wide macros every scene may call (`storyMacros` in prismatix.json). */
  readonly storyMacros?: StoryMacroLibrary;
  /** Stock performances and the project's `storyPerformances` files every scene may [perform]. */
  readonly performances?: StoryPerformanceLibrary;
  /** Layered portrait descriptors `[face]` reads. */
  readonly portraits?: StoryPortraitIndex;
  /**
   * Lines added, removed or moved since a Story's `.pxids.json` map was last
   * written. "error" (the default) fails the compile, as a release must.
   * "provisional" gives them the IDs `prismatix ids --sync --write` would
   * write and reports a PXSTORY1405 warning instead, for checks and
   * playtests while the author is still writing.
   */
  readonly unsyncedStoryIds?: "error" | "provisional";
  /** A background or sprite name with no file: an error, or a warning and a Player stand-in (dev). */
  readonly missingImages?: "error" | "placeholder";
  readonly onProgress?: (event: StoryProjectProgress) => void;
}

interface StoryCompilationSnapshot {
  readonly inputs: string;
  readonly sources: readonly (readonly [string, string | undefined, string | undefined])[];
}

function storyCompilationSnapshot(context: StoryProjectCompileContext): StoryCompilationSnapshot {
  // These are all non-source inputs read by compileStoryProject/compileStory.
  // Retain exact source strings rather than a short hash: a cache collision
  // must never silently reuse save identities or cross-scene control flow.
  const inputs = JSON.stringify([
    context.storyIndex, context.locale,
    context.storyIndexPath ?? "Story/story.pxindex",
    context.storyIndexSource,
    context.documentId ?? context.storyIndex.id,
    context.characters, context.game, context.extensions,
    context.resources, context.resourceAssets, context.storyAssets?.fingerprint,
    context.storyMacros?.fingerprint, context.performances?.fingerprint, context.portraits?.fingerprint,
    context.unsyncedStoryIds ?? "error", context.missingImages ?? "error",
  ]);
  const sources = context.storyIndex.scenes.map((scene) => {
    const path = scene.sources[context.locale] ?? "";
    return [path, context.sourceFiles[path], context.sourceFiles[`${path}.pxids.json`]] as const;
  });
  return {inputs, sources};
}

function sameStorySnapshot(left: StoryCompilationSnapshot, right: StoryCompilationSnapshot): boolean {
  return left.inputs === right.inputs && left.sources.length === right.sources.length &&
    left.sources.every((entry, index) => {
      const other = right.sources[index];
      return other !== undefined && entry[0] === other[0] &&
        entry[1] === other[1] && entry[2] === other[2];
    });
}

interface SceneCompileSnapshot {
  readonly sourcePath: string;
  readonly source: string | undefined;
  readonly identityMap: string | undefined;
  readonly descriptor: string;
  readonly compileInputs: string;
}

function sameSceneCompileSnapshot(left: SceneCompileSnapshot, right: SceneCompileSnapshot): boolean {
  return left.sourcePath === right.sourcePath && left.source === right.source &&
    left.identityMap === right.identityMap && left.descriptor === right.descriptor &&
    left.compileInputs === right.compileInputs;
}

/**
 * The labels one scene's compiled program depends on: which of its own
 * labels other scenes repeat (those get a scene prefix), and the label set
 * of every scene its choice/jump/call lines name with scene= (null for a
 * scene that does not exist). Labels added or renamed elsewhere leave the
 * scene's cached program valid unless they change one of these.
 */
type SceneLabelKey = (references: readonly string[]) => string;

interface CachedSceneCompilation {
  readonly snapshot: SceneCompileSnapshot;
  readonly labels: ReadonlySet<string>;
  readonly stubSourceIds: ReadonlySet<string>;
  /** Scene ids this scene's flow lines name with scene=, sorted. */
  readonly references: readonly string[];
  /** SceneLabelKey(references) when the result was compiled. */
  readonly labelKey: string;
  readonly result: StoryCompileResult;
}

function validCachedResourceLocations(value: unknown, sourcePath: string,
  sourceByteLength: number): boolean {
  if (!Array.isArray(value) || value.length > 1_000_000) return false;
  return value.every((entry: unknown) => {
    const location = entry as {source?: unknown; span?: SourceSpan} | null;
    const span = location?.span;
    if (typeof location?.source !== "string" ||
        span?.path !== sourcePath) return false;
    for (const position of [span.start, span.end]) {
      if (!Number.isSafeInteger(position?.line) || position.line < 1 ||
          !Number.isSafeInteger(position?.column) || position.column < 1 ||
          !Number.isSafeInteger(position?.offset) || position.offset < 0 ||
          position.offset > sourceByteLength) return false;
    }
    return span.start.offset <= span.end.offset;
  });
}

const sceneCacheFormat = "PrismatiXStorySceneCache/3";

function stringArray(value: unknown): value is string[] {
  return Array.isArray(value) && value.every((item: unknown) => typeof item === "string");
}

/** One locale's cached scenes as exportScenes writes them. */
export interface StorySceneCacheLocale {
  readonly locale: string;
  readonly compileInputs: string;
  readonly scenes: readonly unknown[];
}

// Exact source strings are compared, so a short hash cannot reuse save
// identities after a collision. Keep labels and compiled output, but never
// retain parsed ASTs between builds: commercial projects can have hundreds of
// thousands of nodes.
class SceneCompilationCache {
  private readonly entries = new Map<string, Map<string, CachedSceneCompilation>>();
  /** The shared compile inputs each locale was last compiled with. */
  private readonly currentInputs = new Map<string, string>();
  /** Scenes changed or removed since the last persistence, by locale. */
  private readonly dirty = new Map<string, Set<string>>();
  private generation = 0;
  private persistedGeneration = 0;

  needsPersistence(): boolean { return this.generation !== this.persistedGeneration; }
  markPersisted(): void {
    this.persistedGeneration = this.generation;
    this.dirty.clear();
  }

  private exportScene(id: string, entry: CachedSceneCompilation): unknown {
    return {id, sourcePath: entry.snapshot.sourcePath, source: entry.snapshot.source,
      identityMap: entry.snapshot.identityMap, descriptor: entry.snapshot.descriptor,
      labels: [...entry.labels], stubSourceIds: [...entry.stubSourceIds],
      references: entry.references, labelKey: entry.labelKey, result: entry.result};
  }

  private currentScenes(locale: string): [string, CachedSceneCompilation][] {
    const inputs = this.currentInputs.get(locale);
    return [...this.entries.get(locale) ?? []].filter(([, entry]) =>
      entry.snapshot.compileInputs === inputs);
  }

  exportSnapshot(): unknown {
    return {format: sceneCacheFormat, locales: [...this.entries.keys()].map((locale) => ({
      locale, compileInputs: this.currentInputs.get(locale) ?? "",
      scenes: this.currentScenes(locale).map(([id, entry]) => this.exportScene(id, entry)),
    }))};
  }

  /** Scenes changed since the last markPersisted, and the ids no longer cached. */
  exportChanges(): {readonly format: string; readonly locales: readonly (StorySceneCacheLocale & {
    readonly removed: readonly string[];
  })[]} {
    const locales = [...this.dirty].map(([locale, ids]) => {
      const scenes = this.entries.get(locale);
      const inputs = this.currentInputs.get(locale) ?? "";
      const changed: unknown[] = [];
      const removed: string[] = [];
      for (const id of ids) {
        const entry = scenes?.get(id);
        if (entry === undefined || entry.snapshot.compileInputs !== inputs) removed.push(id);
        else changed.push(this.exportScene(id, entry));
      }
      return {locale, compileInputs: inputs, scenes: changed, removed};
    });
    return {format: sceneCacheFormat, locales};
  }

  importSnapshot(value: unknown): void {
    const object = value as {format?: unknown; locales?: unknown};
    if (object === null || object.format !== sceneCacheFormat ||
        !Array.isArray(object.locales) || object.locales.length > 32)
      throw new Error("Invalid Story scene cache envelope");
    const entries = new Map<string, Map<string, CachedSceneCompilation>>();
    const inputs = new Map<string, string>();
    for (const rawLocale of object.locales) {
      const group = rawLocale as {locale?: unknown; compileInputs?: unknown; scenes?: unknown};
      if (group === null || typeof group.locale !== "string" ||
          typeof group.compileInputs !== "string" ||
          !Array.isArray(group.scenes) || group.scenes.length > 4096 ||
          entries.has(group.locale)) throw new Error("Invalid Story scene cache locale");
      const scenes = new Map<string, CachedSceneCompilation>();
      for (const rawScene of group.scenes) {
        const scene = SceneCompilationCache.importScene(rawScene, group.compileInputs);
        if (scene === undefined || scenes.has(scene[0]))
          throw new Error("Invalid Story scene cache entry");
        scenes.set(scene[0], scene[1]);
      }
      entries.set(group.locale, scenes);
      inputs.set(group.locale, group.compileInputs);
    }
    this.entries.clear();
    this.currentInputs.clear();
    this.dirty.clear();
    for (const [locale, scenes] of entries) this.entries.set(locale, scenes);
    for (const [locale, value] of inputs) this.currentInputs.set(locale, value);
    this.generation = 0;
    this.persistedGeneration = 0;
  }

  /**
   * Adds scenes stored separately (one record per scene). A damaged or
   * foreign record is skipped on its own; the rest are still reused.
   * Returns how many records were accepted.
   */
  importScenes(locale: string, compileInputs: string, records: readonly unknown[]): number {
    let scenes = this.entries.get(locale);
    if (this.currentInputs.get(locale) !== compileInputs) {
      scenes = new Map();
      this.entries.set(locale, scenes);
      this.currentInputs.set(locale, compileInputs);
    }
    let accepted = 0;
    for (const record of records) {
      const scene = SceneCompilationCache.importScene(record, compileInputs);
      if (scene === undefined) continue;
      scenes!.set(scene[0], scene[1]);
      accepted += 1;
    }
    return accepted;
  }

  private static importScene(value: unknown,
    compileInputs: string): [string, CachedSceneCompilation] | undefined {
    const scene = value as {id?: unknown; sourcePath?: unknown; source?: unknown;
      identityMap?: unknown; descriptor?: unknown; labels?: unknown;
      stubSourceIds?: unknown; references?: unknown; labelKey?: unknown; result?: unknown} | null;
    const result = scene?.result as StoryCompileResult | undefined;
    if (scene === null || typeof scene !== "object" || typeof scene.id !== "string" ||
        typeof scene.sourcePath !== "string" || typeof scene.source !== "string" ||
        (scene.identityMap !== undefined && typeof scene.identityMap !== "string") ||
        typeof scene.descriptor !== "string" || !stringArray(scene.labels) ||
        !stringArray(scene.stubSourceIds) || !stringArray(scene.references) ||
        typeof scene.labelKey !== "string" ||
        result?.valid !== true || !Array.isArray(result.diagnostics) ||
        !Array.isArray(result.runtimeIr?.operations) ||
        !Array.isArray(result.sourceMap?.mappings) ||
        !validCachedResourceLocations(result.resourceLocations,
          scene.sourcePath, Buffer.byteLength(scene.source, "utf8"))) return undefined;
    return [scene.id, {snapshot: {sourcePath: scene.sourcePath, source: scene.source,
      identityMap: scene.identityMap as string | undefined, descriptor: scene.descriptor,
      compileInputs}, labels: new Set(scene.labels), stubSourceIds: new Set(scene.stubSourceIds),
      references: scene.references, labelKey: scene.labelKey, result}];
  }

  private touch(locale: string, sceneId: string): void {
    let ids = this.dirty.get(locale);
    if (ids === undefined) this.dirty.set(locale, ids = new Set());
    ids.add(sceneId);
    this.generation += 1;
  }

  prune(locale: string, sceneIds: ReadonlySet<string>): void {
    const scenes = this.entries.get(locale);
    if (scenes === undefined) return;
    for (const id of scenes.keys()) if (!sceneIds.has(id)) {
      scenes.delete(id);
      this.touch(locale, id);
    }
  }

  hasEntries(locale: string): boolean {
    return (this.entries.get(locale)?.size ?? 0) > 0;
  }

  labels(locale: string, sceneId: string, path: string, source: string,
    identityMap: string | undefined): ReadonlySet<string> | undefined {
    const previous = this.entries.get(locale)?.get(sceneId);
    return previous !== undefined && previous.snapshot.sourcePath === path &&
      previous.snapshot.source === source &&
      previous.snapshot.identityMap === identityMap ? previous.labels : undefined;
  }

  compiled(locale: string, sceneId: string, snapshot: SceneCompileSnapshot,
    labelKey: SceneLabelKey): CachedSceneCompilation | undefined {
    const previous = this.entries.get(locale)?.get(sceneId);
    return previous !== undefined && sameSceneCompileSnapshot(previous.snapshot, snapshot) &&
      previous.labelKey === labelKey(previous.references) ? previous : undefined;
  }

  remember(locale: string, sceneId: string, entry: CachedSceneCompilation): void {
    const result = entry.result;
    if (!result.valid || result.runtimeIr === undefined || result.sourceMap === undefined) return;
    let localeEntries = this.entries.get(locale);
    if (localeEntries === undefined) {
      localeEntries = new Map();
      this.entries.set(locale, localeEntries);
    }
    if (this.currentInputs.get(locale) !== entry.snapshot.compileInputs) {
      // Scenes compiled with other shared inputs cannot be reused again.
      for (const [id, other] of localeEntries)
        if (other.snapshot.compileInputs !== entry.snapshot.compileInputs) {
          localeEntries.delete(id);
          this.touch(locale, id);
        }
      this.currentInputs.set(locale, entry.snapshot.compileInputs);
    }
    localeEntries.set(sceneId, entry);
    this.touch(locale, sceneId);
  }
}

/** Optional, in-process cache for repeated project builds. Unchanged projects
 * reuse the full result; a Story edit can reuse unaffected compiled scenes.
 * Invalid Story is never cached, and a new revision only replaces the Runtime
 * IR envelope; operations and save identities are kept. */
export class StoryProjectCompilationCache {
  private readonly scenes = new SceneCompilationCache();
  private readonly entries = new Map<string, {
    readonly snapshot: StoryCompilationSnapshot;
    readonly result: StoryCompileResult;
  }>();

  /** Persist only successful per-scene results. The caller must version and
   * bound the storage envelope; every reuse still checks exact source text and
   * all shared compilation inputs. */
  exportScenes(): unknown { return this.scenes.exportSnapshot(); }

  /** Import an advisory cache. A damaged snapshot is rejected atomically. */
  importScenes(value: unknown): void { this.scenes.importSnapshot(value); }

  /**
   * The scenes compiled or dropped since the last markPersisted, for storage
   * that keeps one record per scene and rewrites only what changed. Records
   * have the shape exportScenes uses; `removed` lists ids to delete.
   */
  exportSceneChanges(): ReturnType<SceneCompilationCache["exportChanges"]> {
    return this.scenes.exportChanges();
  }

  /**
   * Adds one locale's scene records stored separately. Unlike importScenes,
   * a damaged record is skipped alone. Returns how many were accepted.
   */
  importSceneRecords(locale: string, compileInputs: string, records: readonly unknown[]): number {
    return this.scenes.importScenes(locale, compileInputs, records);
  }

  needsPersistence(): boolean { return this.scenes.needsPersistence(); }
  markPersisted(): void { this.scenes.markPersisted(); }

  compile(context: StoryProjectCompileContext): StoryCompileResult {
    const snapshot = storyCompilationSnapshot(context);
    const previous = this.entries.get(context.locale);
    if (previous !== undefined && sameStorySnapshot(previous.snapshot, snapshot)) {
      for (const phase of ["parse", "compile"] as const) {
        for (const [index, scene] of context.storyIndex.scenes.entries()) {
          const sourcePath = scene.sources[context.locale];
          context.onProgress?.({phase, locale: context.locale, sceneId: scene.id,
            ...(sourcePath === undefined ? {} : {sourcePath}),
            current: index + 1, total: context.storyIndex.scenes.length, cached: true});
        }
      }
      const runtimeIr = previous.result.runtimeIr;
      return runtimeIr === undefined ? previous.result : {
        ...previous.result,
        runtimeIr: {...runtimeIr, committedRevision: context.committedRevision ?? 0},
      };
    }

    // The progress callback is user code. Compile the exact source values
    // captured in the cache key even if that callback edits its input map.
    const sourceFiles: Record<string, string> = Object.create(null) as Record<string, string>;
    for (const [path, source, identityMap] of snapshot.sources) {
      if (path === "") continue;
      if (source !== undefined) sourceFiles[path] = source;
      if (identityMap !== undefined) sourceFiles[`${path}.pxids.json`] = identityMap;
    }
    const result = compileStoryProjectInternal({...context, sourceFiles}, this.scenes);
    if (result.valid && result.runtimeIr !== undefined && result.sourceMap !== undefined) {
      this.scenes.prune(context.locale,
        new Set(context.storyIndex.scenes.map((scene) => scene.id)));
      this.entries.set(context.locale, {snapshot, result});
    }
    return result;
  }
}

interface ParsedScene {
  readonly descriptor: StoryIndexScene;
  readonly path: string;
  readonly source: string;
  readonly identityMap: string | undefined;
  readonly document?: StoryDocument;
  readonly labels: ReadonlySet<string>;
  /** Some lines carry provisional IDs (unsyncedStoryIds "provisional"). */
  readonly provisionalIds?: boolean;
}

interface RewrittenScene {
  readonly document: StoryDocument;
  readonly stubSourceIds: ReadonlySet<string>;
  /** Scene ids the flow lines name with scene=, sorted. */
  readonly references: readonly string[];
}

function issue(code: string, message: string, location?: string | SourceSpan,
  details?: string): AuthoringDiagnostic {
  return {
    severity: "error",
    code,
    message,
    ...(location === undefined ? {} :
      {path: typeof location === "string" ? location : location.path}),
    ...(typeof location === "object" ? {span: location} : {}),
    ...(details === undefined ? {} : {details}),
  };
}

function fallbackSpan(path: string): SourceSpan {
  return {
    path,
    start: {line: 1, column: 1, offset: 0},
    end: {line: 1, column: 1, offset: 0},
  };
}

export function mappedSpan(source: string, mapping: SourceMapEntry): SourceSpan {
  const offsetAt = (line: number, column: number): number => {
    let offset = 0;
    for (let current = 1; current < line; current += 1) {
      const newline = source.indexOf("\n", offset);
      if (newline < 0) return Buffer.byteLength(source, "utf8");
      offset = newline + 1;
    }
    return Buffer.byteLength(source.slice(0,
      Math.min(source.length, offset + column - 1)), "utf8");
  };
  return {path: mapping.sourceUri,
    start: {line: mapping.startLine, column: mapping.startColumn,
      offset: offsetAt(mapping.startLine, mapping.startColumn)},
    end: {line: mapping.endLine, column: mapping.endColumn,
      offset: offsetAt(mapping.endLine, mapping.endColumn)}};
}

function storyIndexSpans(source: string | undefined, index: StoryIndexDocument,
  path: string): ReadonlyMap<string, SourceSpan> {
  return jsonPointerSpans(source, index, path);
}

// Internal bundle labels intentionally do not embed author-controlled ids.
// Hashing keeps them valid .pxstory identifiers while avoiding collisions
// between ids such as `chapter.one` and author labels that contain dots.
function sceneEntryTarget(sceneId: string): string {
  return `pxscene.entry.${stableId(`scene-entry:${sceneId}`)}`;
}

function sceneLabelTarget(sceneId: string, label: string): string {
  return `pxscene.label.${stableId(`scene-label:${sceneId}:${label}`)}`;
}

/**
 * Whether a `story.start` or `replay.launch` target (a scene id, `scene:label`,
 * or a label as written) starts somewhere among a compiled program's labels,
 * found as the Player finds it (Engine/VN/Runtime/StoryLabels.h).
 */
export function storyStartResolves(target: string, labels: ReadonlySet<string>): boolean {
  const candidates = [target, `${target}:top`];
  const colon = target.lastIndexOf(":");
  if (colon >= 0) candidates.push(sceneLabelTarget(target.slice(0, colon), target.slice(colon + 1)));
  else candidates.push(sceneEntryTarget(target), sceneLabelTarget(target, "top"));
  return candidates.some((name) => labels.has(name) || labels.has(`@${name}`));
}

function argumentText(argument: StoryArgument | undefined): string | undefined {
  if (argument === undefined || argument.value === null || typeof argument.value === "object") return undefined;
  return String(argument.value);
}

/** A label or scene name as written in a flow argument, read in NFC like the labels. */
function flowName(argument: StoryArgument | undefined): string | undefined {
  const text = argumentText(argument);
  return text === undefined ? undefined : normalizeStoryName(text);
}

interface FlowArguments {
  readonly scene: StoryArgument | undefined;
  readonly target: StoryArgument | undefined;
  readonly targetWasPositional: boolean;
}

/** Where a flow command names its label: [choice ... goto=], [jump target=], [call target=]. */
function flowTargetName(node: StoryNode): string {
  return node.name === "choice" ? "goto" : "target";
}

function flowArguments(node: StoryNode): FlowArguments {
  let scene: StoryArgument | undefined;
  let target: StoryArgument | undefined;
  let firstPositional: StoryArgument | undefined;
  for (const argument of node.arguments ?? []) {
    if (argument.name === "scene") scene = argument;
    else if (argument.name === flowTargetName(node)) target ??= argument;
    else if (argument.name === undefined && firstPositional === undefined) firstPositional = argument;
  }
  if (target !== undefined) return {scene, target, targetWasPositional: false};
  if (firstPositional !== undefined) return {scene, target: firstPositional, targetWasPositional: true};
  return {scene, target: undefined, targetWasPositional: false};
}

function replaceFlowTarget(node: StoryNode, flow: FlowArguments, target: string): StoryNode {
  let positionalConsumed = false;
  const arguments_: StoryArgument[] = [];
  for (const argument of node.arguments ?? []) {
    if (argument.name === "scene" || argument.name === flowTargetName(node)) continue;
    if (flow.targetWasPositional && argument.name === undefined && !positionalConsumed) {
      positionalConsumed = true;
      continue;
    }
    arguments_.push(argument);
  }
  const source = flow.target ?? flow.scene;
  arguments_.push({
    name: flowTargetName(node),
    raw: target,
    value: target,
    span: source?.span ?? node.span,
  });
  return {...node, arguments: arguments_};
}

function syntheticLabel(sceneId: string, target: string, suffix: string, sourceSpan: SourceSpan): StoryNode {
  return {
    id: `story-project-${stableId(`${sceneId}:${suffix}:${target}`)}`,
    kind: "label",
    span: sourceSpan,
    raw: `*${target}`,
    name: target,
  };
}

function syntheticEnd(sceneId: string, sourceSpan: SourceSpan): StoryNode {
  return {
    id: `story-project-${stableId(`${sceneId}:implicit-end`)}`,
    kind: "command",
    span: sourceSpan,
    raw: "[end]",
    name: "end",
    arguments: [],
  };
}

/**
 * The scene after each scene in reading order: chapters in index order, each
 * chapter's scenes in order, then scenes no chapter lists in index order.
 * `scene=next` resolves through it; the last scene has none.
 */
export function storySceneOrder(index: Pick<StoryIndexDocument, "chapters" | "scenes">):
  ReadonlyMap<string, string | undefined> {
  const order: string[] = [];
  const known = new Set(index.scenes.map((scene) => scene.id));
  const seen = new Set<string>();
  const add = (id: string) => {
    if (!known.has(id) || seen.has(id)) return;
    seen.add(id);
    order.push(id);
  };
  for (const chapter of index.chapters) for (const id of chapter.scenes) add(id);
  for (const scene of index.scenes) add(scene.id);
  return new Map(order.map((id, position) => [id, order[position + 1]]));
}

/** The reserved scene target that means "the scene after this one". */
const nextScene = "next";

function rewriteScene(
  scene: ParsedScene,
  document: StoryDocument,
  scenesById: ReadonlyMap<string, ParsedScene>,
  duplicateLabels: ReadonlySet<string>,
  extraDiagnostics: readonly AuthoringDiagnostic[],
  followingScene: string | undefined,
): RewrittenScene {
  const diagnostics: AuthoringDiagnostic[] = [...document.diagnostics, ...extraDiagnostics];
  const externalTargets = new Set<string>();
  const references = new Set<string>();
  const firstSpan = document.nodes[0]?.span ?? fallbackSpan(scene.path);
  const lastSpan = document.nodes.at(-1)?.span ?? firstSpan;
  const nodes: StoryNode[] = [
    syntheticLabel(scene.descriptor.id, sceneEntryTarget(scene.descriptor.id), "entry", firstSpan),
  ];

  for (const authored of document.nodes) {
    // A timed choice's default= label is a label of this scene, renamed
    // like the labels themselves; a number names an option.
    let node = authored;
    const fallback = node.kind === "command" && node.name === "choice"
      ? node.arguments?.find((argument) => argument.name === "default") : undefined;
    const fallbackLabel = flowName(fallback);
    if (fallback !== undefined && fallbackLabel !== undefined && !/^\d+$/u.test(fallbackLabel) &&
        scenesById.get(scene.descriptor.id)?.labels.has(fallbackLabel)) {
      const renamed = sceneLabelTarget(scene.descriptor.id, fallbackLabel);
      node = {...node, arguments: node.arguments!.map((argument) => argument === fallback
        ? {...argument, raw: renamed, value: renamed} : argument)};
    }
    if (node.kind === "label" && node.name !== undefined) {
      // RuntimeIrAdapter exposes label operation text as a second VM lookup
      // alias. Only repeated author labels need a scene prefix, preserving
      // existing external lookups for project-wide unique labels.
      nodes.push({...node, name: sceneLabelTarget(scene.descriptor.id, node.name),
        raw: duplicateLabels.has(node.name)
          ? `*${scene.descriptor.id}:${node.name}` : node.raw});
      continue;
    }
    // A flow line with the other command's spelling (goto= on [jump], target=
    // on [choice]) goes to the scene compiler as written, which shows the fix.
    if (node.kind !== "command" || node.name === undefined || !["choice", "jump", "call"].includes(node.name) ||
        (node.arguments ?? []).some((argument) => argument.name === (node.name === "choice" ? "target" : "goto"))) {
      nodes.push(node);
      continue;
    }

    const flow = flowArguments(node);
    let targetSceneId = flowName(flow.scene) ?? scene.descriptor.id;
    if (flow.scene !== undefined) references.add(targetSceneId);
    // scene=next follows the story index, unless a scene is really named so.
    if (flow.scene !== undefined && targetSceneId === nextScene && !scenesById.has(nextScene)) {
      if (followingScene !== undefined) {
        targetSceneId = followingScene;
        references.add(targetSceneId);
      } else if (node.name === "jump" && flow.target === undefined) {
        // After the last scene, jumping on ends the story.
        nodes.push({...node, raw: "[end]", name: "end", arguments: []});
        continue;
      } else {
        diagnostics.push(issue("PXSTORY1309",
          `No Story scene follows ${scene.descriptor.id}; scene=next can only end the story with [jump]`,
          flow.scene.span ?? node.span, scene.descriptor.id));
        nodes.push(node);
        continue;
      }
    }
    const targetScene = scenesById.get(targetSceneId);
    if (targetScene === undefined) {
      const suggestion = closestName(targetSceneId, scenesById.keys(), 2);
      diagnostics.push({...issue("PXSTORY1304", `Unknown Story scene: ${targetSceneId}`,
        flow.scene?.span ?? node.span, targetSceneId),
        hint: suggestion === undefined
          ? `Scenes are listed in the story index: ${[...scenesById.keys()].slice(0, 8).join(", ")}`
          : `Did you mean scene=${suggestion}?`});
      // Point the node at a stub so the scene compiler does not report the
      // same mistake again under an internal target name.
      const stub = sceneEntryTarget(targetSceneId);
      externalTargets.add(stub);
      nodes.push(replaceFlowTarget(node, flow, stub));
      continue;
    }

    const authoredTarget = flowName(flow.target);
    if (authoredTarget === undefined && flow.scene === undefined) {
      // Let the ordinary per-document compiler report its established
      // missing-target diagnostic for local choice/jump/call syntax.
      nodes.push(node);
      continue;
    }

    let resolvedTarget: string;
    if (authoredTarget === undefined) {
      resolvedTarget = sceneEntryTarget(targetSceneId);
    } else {
      if (!targetScene.labels.has(authoredTarget)) {
        const suggestion = closestName(authoredTarget, targetScene.labels, 2);
        diagnostics.push({...issue(
          "PXSTORY1305",
          `Story scene ${targetSceneId} does not define label ${authoredTarget}`,
          flow.target?.span ?? node.span,
          `${targetSceneId}:${authoredTarget}`,
        ), hint: suggestion === undefined
          ? `Add the label *${authoredTarget} to ${targetScene.path}, or leave the label out to start at the scene's beginning`
          : `Did you mean ${suggestion}? The labels of ${targetSceneId} are in ${targetScene.path}`});
        externalTargets.add(sceneLabelTarget(targetSceneId, authoredTarget));
      }
      resolvedTarget = sceneLabelTarget(targetSceneId, authoredTarget);
    }

    if (targetSceneId !== scene.descriptor.id) externalTargets.add(resolvedTarget);
    nodes.push(replaceFlowTarget(node, flow, resolvedTarget));
  }

  // Scenes are compiled into one Program. An implicit boundary prevents a
  // scene that omits an explicit jump/end/return from falling through into
  // the next scene merely because of bundle order.
  nodes.push(syntheticEnd(scene.descriptor.id, lastSpan));

  const stubSourceIds = new Set<string>();
  for (const target of externalTargets) {
    const stub = syntheticLabel(scene.descriptor.id, target, "external-stub", lastSpan);
    stubSourceIds.add(stub.id);
    nodes.push(stub);
  }

  return {
    document: {path: scene.path, nodes, diagnostics},
    stubSourceIds,
    references: [...references].sort(),
  };
}

/**
 * The Story with the IDs `prismatix ids --sync --write` would give its new or
 * moved lines, and the PXSTORY1405 warning saying they are not written yet.
 * Undefined when the map cannot be reconciled at all (a missing marker, a
 * damaged map, parse errors): the caller then reports the strict errors.
 */
function provisionalIdentities(source: string, sourcePath: string, mapPath: string,
  map: unknown): StoryDocument | undefined {
  let synced = synchronizeStoryIdentityMap(source, map, {path: sourcePath, mapPath});
  // Edits that need a person to look at them (a line moved or rewritten
  // into another command) still play, with new IDs for those lines.
  const review = !synced.valid;
  if (review) synced = synchronizeStoryIdentityMap(source, map,
    {path: sourcePath, mapPath, renew: true});
  if (!synced.valid || synced.map === undefined) return undefined;
  const document = applyStoryIdentityMap(parseStory(source, sourcePath), synced.map, mapPath);
  if (document.diagnostics.some((item) => item.severity === "error")) return undefined;
  const added = synced.addedOperations.length;
  const removed = synced.removedOperations.length;
  const first = synced.addedOperations[0]?.line;
  const node = first === undefined ? undefined
    : document.nodes.find((candidate) => candidate.span.start.line === first);
  const counts = [added > 0 ? `${added} new` : "", removed > 0 ? `${removed} removed` : ""]
    .filter((part) => part !== "").join(", ");
  const warning: AuthoringDiagnostic = {severity: "warning", code: "PXSTORY1405",
    message: `Story lines changed since their save IDs were written (${counts || "moved or rewritten"}); ` +
      "checks and playtests use temporary IDs for them",
    path: node?.span.path ?? sourcePath, ...(node === undefined ? {} : {span: node.span}),
    hint: review
      ? "Before you release, run prismatix ids --sync to review the changes, then prismatix ids --sync --write"
      : removed > 0 ? "Before you release, check old saves, then run prismatix ids --sync --write --accept-removals"
      : "Before you release, run prismatix ids --sync --write"};
  return {...document, diagnostics: [...document.diagnostics, warning]};
}

function parseIndexedScene(source: string, sourcePath: string,
  mapSource: string | undefined, unsyncedStoryIds: "error" | "provisional" = "error"):
  {document: StoryDocument; labels: ReadonlySet<string>; provisionalIds?: boolean} {
  let document = parseStory(source, sourcePath);
  const mapPath = `${sourcePath}.pxids.json`;
  let provisionalIds = false;
  if (mapSource === undefined && storyRequiresIdentityMap(source)) {
    document = {...document, diagnostics: [...document.diagnostics,
      issue("PXSTORY1411", "Story requires its external identity map", mapPath)]};
  } else if (mapSource !== undefined) {
    let map: unknown;
    try { map = JSON.parse(mapSource) as unknown; }
    catch (error) {
      document = {...document, diagnostics: [...document.diagnostics,
        issue("PXSTORY1410", "Story identity map is not valid JSON", mapPath, String(error))]};
    }
    if (map !== undefined) {
      const applied = applyStoryIdentityMap(document, map, mapPath);
      const unsynced = applied.diagnostics.length > document.diagnostics.length &&
        !document.diagnostics.some((item) => item.severity === "error");
      const provisional = unsynced && unsyncedStoryIds === "provisional"
        ? provisionalIdentities(source, sourcePath, mapPath, map) : undefined;
      document = provisional ?? applied;
      provisionalIds = provisional !== undefined;
    }
  }
  const labels = new Set(document.nodes
    .filter((node) => node.kind === "label" && node.name !== undefined)
    .map((node) => node.name as string));
  return {document, labels, ...(provisionalIds ? {provisionalIds} : {})};
}

function compileStoryProjectInternal(context: StoryProjectCompileContext,
  sceneCache?: SceneCompilationCache): StoryCompileResult {
  const diagnostics: AuthoringDiagnostic[] = [];
  const indexPath = context.storyIndexPath ?? "Story/story.pxindex";
  let indexSpans: ReadonlyMap<string, SourceSpan> | undefined;
  const indexedSpan = (pointer: string): SourceSpan | undefined =>
    (indexSpans ??= storyIndexSpans(context.storyIndexSource,
      context.storyIndex, indexPath)).get(pointer);
  const indexLocation = (pointer: string): string | SourceSpan =>
    indexedSpan(pointer) ?? indexPath;
  const documentId = context.documentId ?? context.storyIndex.id;
  const scenesById = new Map<string, ParsedScene>();
  const seenSceneIds = new Set<string>();
  const reportParseOnDiscovery = sceneCache === undefined ||
    !sceneCache.hasEntries(context.locale);
  const unsyncedStoryIds = context.unsyncedStoryIds ?? "error";

  for (const [index, descriptor] of context.storyIndex.scenes.entries()) {
    let cached = false;
    try {
      if (seenSceneIds.has(descriptor.id)) {
        diagnostics.push(issue("PXSTORY1301", `Duplicate Story scene id: ${descriptor.id}`,
          indexLocation(`/scenes/${index}/id`), descriptor.id));
        continue;
      }
      seenSceneIds.add(descriptor.id);

      const sourcePath = descriptor.sources[context.locale];
      if (sourcePath === undefined) {
        diagnostics.push(issue("PXSTORY1302", `Story scene ${descriptor.id} has no ${context.locale} source`,
          indexLocation(`/scenes/${index}/sources`), descriptor.id));
        continue;
      }
      const source = context.sourceFiles[sourcePath];
      if (source === undefined) {
        diagnostics.push(issue("PXSTORY1303", `Story source is unavailable: ${sourcePath}`,
          indexedSpan(`/scenes/${index}/sources/${context.locale.replaceAll("~", "~0").replaceAll("/", "~1")}`)
            ?? sourcePath, descriptor.id));
        continue;
      }
      const mapSource = context.sourceFiles[`${sourcePath}.pxids.json`];
      const labels = sceneCache?.labels(context.locale, descriptor.id,
        sourcePath, source, mapSource);
      if (labels !== undefined) {
        scenesById.set(descriptor.id, {descriptor, path: sourcePath,
          source, identityMap: mapSource, labels});
        cached = true;
      } else {
        scenesById.set(descriptor.id, {descriptor, path: sourcePath,
          source, identityMap: mapSource,
          ...parseIndexedScene(source, sourcePath, mapSource, unsyncedStoryIds)});
      }
    } finally {
      if (reportParseOnDiscovery)
        context.onProgress?.({phase: "parse", locale: context.locale,
          sceneId: descriptor.id, ...(descriptor.sources[context.locale] === undefined ? {}
            : {sourcePath: descriptor.sources[context.locale]}),
          current: index + 1, total: context.storyIndex.scenes.length,
          ...(cached ? {cached: true} : {})});
    }
  }

  // The built game's names for scenes and labels, as the author wrote them;
  // worked out only when a diagnostic holds one.
  let names: Map<string, string> | undefined;
  const authorNames = {get(name: string): string | undefined {
    if (names === undefined) {
      names = new Map<string, string>();
      for (const [sceneId, scene] of scenesById) {
        names.set(sceneEntryTarget(sceneId), `scene=${sceneId}`);
        for (const label of scene.labels) names.set(sceneLabelTarget(sceneId, label), label);
      }
    }
    return names.get(name);
  }};
  const entryScene = scenesById.get(context.storyIndex.entryScene);
  if (entryScene === undefined) {
    diagnostics.push(issue("PXSTORY1306", `Story entryScene is unavailable: ${context.storyIndex.entryScene}`,
      indexLocation("/entryScene")));
  }

  const operations: RuntimeIrOperation[] = [];
  const mappings: RuntimeSourceMap["mappings"][number][] = [];
  const resourceDependencies = new Set<string>();
  const resourceLocations = new Map<string, SourceSpan>();
  const operationOwners = new Map<string, {sceneId: string; path: string; line: number}>();
  const firstLabelOwner = new Set<string>();
  const duplicateLabels = new Set<string>();
  for (const scene of scenesById.values())
    for (const label of scene.labels)
      if (firstLabelOwner.has(label)) duplicateLabels.add(label);
      else firstLabelOwner.add(label);
  const sharedSnapshot = sceneCache === undefined ? undefined : {
    compileInputs: JSON.stringify([
      documentId, context.locale, context.characters, context.game,
      context.extensions, context.resources, context.resourceAssets,
      context.storyAssets?.fingerprint, context.storyMacros?.fingerprint, context.performances?.fingerprint,
      context.portraits?.fingerprint, context.missingImages ?? "error",
    ]),
  };
  const sortedLabels = new Map<string, readonly string[]>();
  const labelsOf = (sceneId: string): readonly string[] | null => {
    const scene = scenesById.get(sceneId);
    if (scene === undefined) return null;
    let labels = sortedLabels.get(sceneId);
    if (labels === undefined) sortedLabels.set(sceneId, labels = [...scene.labels].sort());
    return labels;
  };
  const labelKey = (scene: ParsedScene): SceneLabelKey => (references) => JSON.stringify([
    labelsOf(scene.descriptor.id)?.filter((label) => duplicateLabels.has(label)) ?? [],
    references.map((id) => [id, labelsOf(id)]),
  ]);
  const sceneOrder = storySceneOrder(context.storyIndex);
  const sceneSnapshot = (scene: ParsedScene): SceneCompileSnapshot => ({
    sourcePath: scene.path,
    source: scene.source,
    identityMap: scene.identityMap,
    descriptor: JSON.stringify([scene.descriptor.id,
      scene.descriptor.identityNamespace, scene.descriptor.requiredLabels,
      sceneOrder.get(scene.descriptor.id) ?? null]),
    ...sharedSnapshot!,
  });

  if (!reportParseOnDiscovery) {
    // Cached labels let us resolve all cross-scene targets first. If any
    // shared input or target label changed, materialize only the documents
    // that need recompilation before reporting the parse phase.
    for (const [index, descriptor] of context.storyIndex.scenes.entries()) {
      let cached = false;
      try {
        const scene = scenesById.get(descriptor.id);
        if (scene === undefined || scene.descriptor !== descriptor) continue;
        if (scene.document === undefined &&
            sceneCache?.compiled(context.locale, descriptor.id,
              sceneSnapshot(scene), labelKey(scene)) === undefined) {
          scenesById.set(descriptor.id, {...scene,
            ...parseIndexedScene(scene.source, scene.path, scene.identityMap, unsyncedStoryIds)});
        } else {
          cached = scene.document === undefined;
        }
      } finally {
        context.onProgress?.({phase: "parse", locale: context.locale,
          sceneId: descriptor.id, ...(descriptor.sources[context.locale] === undefined ? {}
            : {sourcePath: descriptor.sources[context.locale]}),
          current: index + 1, total: context.storyIndex.scenes.length,
          ...(cached ? {cached: true} : {})});
      }
    }
  }

  for (const [index, descriptor] of context.storyIndex.scenes.entries()) {
    let cached = false;
    try {
      const scene = scenesById.get(descriptor.id);
      if (scene === undefined || scene.descriptor !== descriptor) continue;
      const sceneDiagnostics: AuthoringDiagnostic[] = [];
      for (const [labelIndex, requiredLabel] of (descriptor.requiredLabels ?? []).entries()) {
        if (!scene.labels.has(requiredLabel)) {
          sceneDiagnostics.push(issue(
            "PXSTORY1307",
            `Story scene ${descriptor.id} is missing required label ${requiredLabel}`,
            indexedSpan(`/scenes/${index}/requiredLabels/${labelIndex}`)
              ?? scene.path,
            requiredLabel,
          ));
        }
      }

      const snapshot = sceneCache === undefined ? undefined : sceneSnapshot(scene);
      const selected = snapshot === undefined ? undefined :
        sceneCache?.compiled(context.locale, descriptor.id, snapshot, labelKey(scene));
      let compiled: StoryCompileResult;
      let stubSourceIds: ReadonlySet<string>;
      if (selected !== undefined) {
        compiled = selected.result;
        stubSourceIds = selected.stubSourceIds;
        cached = true;
      } else {
        // The second parse pass materializes documents with cache misses.
        // An uncached direct compile has already parsed every scene.
        const document = scene.document;
        if (document === undefined) throw new Error(`Story scene was not parsed: ${descriptor.id}`);
        const rewritten = rewriteScene(scene, document, scenesById,
          duplicateLabels, sceneDiagnostics, sceneOrder.get(descriptor.id));
        compiled = compileStory(rewritten.document, {
          documentId: descriptor.identityNamespace ?? `${documentId}:${descriptor.id}`, authorNames,
          locale: context.locale,
          ...(context.committedRevision === undefined ? {} : {committedRevision: context.committedRevision}),
          ...(context.characters === undefined ? {} : {characters: context.characters}),
          ...(context.game === undefined ? {} : {game: context.game}),
          ...(context.extensions === undefined ? {} : {extensions: context.extensions}),
          ...(context.resources === undefined ? {} : {resources: context.resources}),
          ...(context.resourceAssets === undefined ? {} : {resourceAssets: context.resourceAssets}),
          ...(context.storyAssets === undefined ? {} : {storyAssets: context.storyAssets}),
          ...(context.storyMacros === undefined ? {} : {storyMacros: context.storyMacros}),
          ...(context.performances === undefined ? {} : {performances: context.performances}),
          ...(context.portraits === undefined ? {} : {portraits: context.portraits}),
          ...(context.missingImages === undefined ? {} : {missingImages: context.missingImages}),
        });
        stubSourceIds = rewritten.stubSourceIds;
        // Provisional IDs are never kept: a release build must not reuse them.
        if (snapshot !== undefined && scene.provisionalIds !== true)
          sceneCache?.remember(context.locale, descriptor.id, {snapshot, labels: scene.labels,
            stubSourceIds, references: rewritten.references,
            labelKey: labelKey(scene)(rewritten.references), result: compiled});
      }
      diagnostics.push(...compiled.diagnostics);
      for (const dependency of compiled.resourceDependencies ?? [])
        resourceDependencies.add(dependency);
      for (const location of compiled.resourceLocations ?? [])
        if (!resourceLocations.has(location.source))
          resourceLocations.set(location.source, location.span);
      if (!compiled.valid || compiled.runtimeIr === undefined || compiled.sourceMap === undefined) continue;

      // Do not spread a commercial-size scene into Array.push: V8 treats the
      // elements as call arguments and overflows its argument stack around the
      // same scale that our Runtime IR contract explicitly supports.
      for (const operation of compiled.runtimeIr.operations) {
        if (stubSourceIds.has(operation.sourceId)) continue;
        const owner = operationOwners.get(operation.operationId);
        if (owner !== undefined) {
          const mapping = compiled.sourceMap.mappings.find((candidate) =>
            candidate.operationId === operation.operationId);
          const location = mapping !== undefined && mapping.sourceUri === scene.path
            ? mappedSpan(scene.source, mapping) : scene.path;
          diagnostics.push(issue("PXSTORY1308",
            `Duplicate Story operation identity shared by ${owner.sceneId} and ${descriptor.id}`,
            location, `${operation.operationId}; first at ${owner.path}:${owner.line}`));
        }
        else operationOwners.set(operation.operationId, {sceneId: descriptor.id,
          path: scene.path, line: operation.sourceLine});
        operations.push(operation);
      }
      for (const mapping of compiled.sourceMap.mappings) {
        if (!stubSourceIds.has(mapping.sourceId)) mappings.push(mapping);
      }
    } finally {
      context.onProgress?.({phase: "compile", locale: context.locale,
        sceneId: descriptor.id, ...(descriptor.sources[context.locale] === undefined ? {}
          : {sourcePath: descriptor.sources[context.locale]}),
        current: index + 1, total: context.storyIndex.scenes.length,
        ...(cached ? {cached: true} : {})});
    }
  }

  diagnostics.splice(0, diagnostics.length, ...authorDiagnostics(diagnostics, authorNames));
  if (diagnostics.some((diagnostic) => diagnostic.severity === "error") || entryScene === undefined) {
    return {resourceDependencies: [...resourceDependencies].sort(),
      resourceLocations: [...resourceLocations].map(([source, span]) => ({source, span})),
      diagnostics, valid: false};
  }

  const bootstrapSourceId = `story-project-${stableId(`${documentId}:bootstrap`)}`;
  const bootstrapOperationId = `op-${stableId(`${documentId}:bootstrap:jump`)}`;
  const bootstrapTarget = sceneEntryTarget(context.storyIndex.entryScene);
  const bootstrapOperation: RuntimeIrOperation = {
    operationId: bootstrapOperationId,
    sourceId: bootstrapSourceId,
    sourceLine: 1,
    kind: "jump",
    text: "Story entry scene",
    arguments: {target: bootstrapTarget},
  };
  const bootstrapMapping: RuntimeSourceMap["mappings"][number] = {
    operationId: bootstrapOperationId,
    sourceId: bootstrapSourceId,
    sourceUri: indexPath,
    startLine: 1,
    startColumn: 1,
    endLine: 1,
    endColumn: 1,
  };

  return {
    runtimeIr: {
      format: "PrismatiXRuntimeIR",
      schemaRevision: 1,
      documentId,
      committedRevision: context.committedRevision ?? 0,
      operations: [bootstrapOperation, ...operations],
    },
    sourceMap: {
      format: "PrismatiXSourceMap",
      schemaRevision: 1,
      documentId,
      mappings: [bootstrapMapping, ...mappings],
    },
    resourceDependencies: [...resourceDependencies].sort(),
    resourceLocations: [...resourceLocations].map(([source, span]) => ({source, span})),
    diagnostics,
    valid: true,
  };
}

export function compileStoryProject(context: StoryProjectCompileContext): StoryCompileResult {
  return compileStoryProjectInternal(context);
}
