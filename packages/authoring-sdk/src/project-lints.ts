// Project-wide warnings about things nothing uses: media files no Story,
// screen or character names, and Story variables read but never set. Both
// stay silent wherever a name could be built at run time (resourceIncludes,
// extension scripts), so a warning means the build saw no way to reach it.
import {canonicalResourceReference, type ProjectAssetDescriptor} from "./resources.js";
import {mappedSpan} from "./story-project.js";
import type {
  AuthoringDiagnostic, CharacterDocument, GameVariable, JsonValue, RuntimeIrDocument,
  RuntimeSourceMap, SourceSpan,
} from "./types.js";

/** Extensions of the files these lints judge: pictures, sound and video. */
const mediaFile = /\.(?:png|jpe?g|webp|bmp|gif|tga|avif|ogg|opus|flac|mp3|wav|aiff?|voc|au|mp4|webm|ogv|mkv|mov|m4v)$/iu;

/** More than this many unused files are summed up in one last warning. */
const maximumUnusedAssetWarnings = 50;

export interface UnusedAssetLintInput {
  readonly projectPath: string;
  /** Catalog assets (prismatix.json `assets`). */
  readonly assets: readonly ProjectAssetDescriptor[];
  /** Where each catalog asset's source is written, by index. */
  readonly assetSpan: (index: number) => SourceSpan | undefined;
  /** Files under the storyAssets roots. */
  readonly storyAssetFiles: readonly string[];
  /** Every resource reference the build found, except the catalog rows themselves. */
  readonly references: Iterable<string>;
  /** Files resourceIncludes packages; anything may load them by name. */
  readonly included: ReadonlySet<string>;
  readonly characters: readonly CharacterDocument[];
  /** Every authored document, searched for any mention of an asset. */
  readonly documents: Iterable<unknown>;
  /** Game-side extension scripts can load any packaged file by name. */
  readonly scripted: boolean;
}

function collectStrings(value: unknown, into: Set<string>, depth = 0): void {
  if (depth > 64) return;
  if (typeof value === "string") into.add(value);
  else if (Array.isArray(value)) for (const item of value) collectStrings(item, into, depth + 1);
  else if (value !== null && typeof value === "object")
    for (const item of Object.values(value)) collectStrings(item, into, depth + 1);
}

export function unusedAssetWarnings(input: UnusedAssetLintInput): AuthoringDiagnostic[] {
  const used = new Set<string>(input.included);
  for (const reference of input.references) {
    const source = canonicalResourceReference(reference, input.assets)?.source;
    if (source !== undefined) used.add(source);
  }
  const mentioned = new Set<string>();
  for (const document of input.documents) collectStrings(document, mentioned);
  const usedIds = new Set<string>();
  for (const character of input.characters) for (const expression of character.expressions)
    for (const id of [expression.assetId, expression.faceAssetId])
      if (typeof id === "string") usedIds.add(id.toLowerCase());
  for (const value of mentioned) {
    const source = canonicalResourceReference(value, input.assets)?.source;
    if (source !== undefined) used.add(source);
  }
  const unused: {readonly path: string; readonly span?: SourceSpan; readonly packaged: boolean}[] = [];
  const cataloged = new Set<string>();
  for (const [index, asset] of input.assets.entries()) {
    cataloged.add(asset.source);
    if (input.scripted || !mediaFile.test(asset.source) || used.has(asset.source) ||
        usedIds.has(asset.id.toLowerCase()) || mentioned.has(asset.id)) continue;
    const span = input.assetSpan(index);
    unused.push({path: asset.source, ...(span === undefined ? {} : {span}), packaged: true});
  }
  for (const path of input.storyAssetFiles)
    if (!cataloged.has(path) && mediaFile.test(path) && !used.has(path))
      unused.push({path, packaged: false});
  const warnings: AuthoringDiagnostic[] = unused.slice(0, maximumUnusedAssetWarnings).map((file) => ({
    severity: "warning", code: "PXBUILD1140",
    message: file.packaged
      ? `${file.path} is not used by any Story, screen or character, but the game still ships it`
      : `${file.path} is not used by any Story, screen or character`,
    path: file.span?.path ?? file.path, ...(file.span === undefined ? {} : {span: file.span}),
    hint: "Remove it if you no longer need it. To stop this check, list PXBUILD1140 in ignoreWarnings in prismatix.json",
  }));
  if (unused.length > maximumUnusedAssetWarnings) warnings.push({severity: "warning", code: "PXBUILD1140",
    message: `${unused.length - maximumUnusedAssetWarnings} more media files are not used by any Story, screen or character`,
    path: input.projectPath});
  return warnings;
}

export interface UnsetVariableLintInput {
  readonly variables: readonly GameVariable[];
  /** Every locale's compiled Story with its source map. */
  readonly programs: readonly {readonly runtimeIr: RuntimeIrDocument; readonly sourceMap: RuntimeSourceMap}[];
  /** Story source text by path, to point at the line that reads. */
  readonly sources: Readonly<Record<string, string>>;
  /** UI documents, components and save migrations: anything there may set a variable. */
  readonly documents: Iterable<unknown>;
  /** Game-side extension scripts can set any variable. */
  readonly scripted: boolean;
}

function expressionVariables(encoded: string | undefined, into: Set<string>): void {
  if (encoded === undefined) return;
  let value: unknown;
  try { value = JSON.parse(encoded); } catch { return; }
  const visit = (node: unknown, depth: number): void => {
    if (depth > 256 || node === null || typeof node !== "object") return;
    const record = node as Record<string, unknown>;
    if (record.kind === "variable" && typeof record.name === "string") into.add(record.name);
    for (const child of [record.operand, record.left, record.right,
      ...(Array.isArray(record.arguments) ? record.arguments : [])]) visit(child, depth + 1);
  };
  visit(value, 0);
}

/** Names a UI or save-migration document may write: `name`/`variable` next to a setVariable. */
function documentWrites(value: unknown, into: Set<string>, depth = 0): void {
  if (depth > 64 || value === null || typeof value !== "object") return;
  if (Array.isArray(value)) {
    for (const item of value) documentWrites(item, into, depth + 1);
    return;
  }
  const record = value as Record<string, JsonValue>;
  const values = Object.values(record);
  if (values.includes("setVariable") || "setVar" in record)
    for (const key of ["name", "variable", "setVar"])
      if (typeof record[key] === "string") into.add(record[key]);
  for (const item of values) documentWrites(item, into, depth + 1);
}

export function unsetVariableWarnings(input: UnsetVariableLintInput): AuthoringDiagnostic[] {
  if (input.scripted || input.variables.length === 0) return [];
  const declared = new Map(input.variables.map((variable) => [variable.name, variable]));
  const written = new Set<string>();
  for (const document of input.documents) documentWrites(document, written);
  const firstRead = new Map<string, {readonly operationId: string; readonly sourceMap: RuntimeSourceMap}>();
  for (const {runtimeIr, sourceMap} of input.programs) for (const operation of runtimeIr.operations) {
    const args = operation.arguments ?? {};
    if (operation.kind === "setVariable" && typeof args.name === "string") written.add(args.name);
    // [call shop -> 結果] sets 結果 to what the subroutine's [return] gives.
    else if (operation.kind === "callFragment" && typeof args.result === "string") written.add(args.result);
    else if (operation.kind === "ui" && args.operation === "input" && typeof args.variable === "string")
      written.add(args.variable);
    const reads = new Set<string>();
    if (operation.kind === "condition" || operation.kind === "setVariable")
      expressionVariables(args.expression, reads);
    if (operation.kind === "choiceOption") expressionVariables(args.condition, reads);
    if (operation.kind === "dialogue" || operation.kind === "narration" || operation.kind === "choiceOption")
      // `{名前}`, `{count(所持品)}`: every name in braces, in any script,
      // outside quoted text.
      for (const match of (args.text ?? "").matchAll(/\{([^{}]+)\}/gu))
        for (const name of match[1]!.replace(/"[^"]*"|'[^']*'/gu, "").matchAll(/[\p{L}\p{N}_]+/gu))
          reads.add(name[0]);
    // A calculation in text (`{count(所持品)}`) is compiled to `{=0}` and its
    // expression listed in `interpolations`.
    if (typeof args.interpolations === "string") {
      let list: unknown;
      try { list = JSON.parse(args.interpolations); } catch { list = undefined; }
      if (Array.isArray(list)) for (const entry of list) expressionVariables(JSON.stringify(entry), reads);
    }
    for (const name of reads)
      if (declared.has(name) && !firstRead.has(name))
        firstRead.set(name, {operationId: operation.operationId, sourceMap});
  }
  const warnings: AuthoringDiagnostic[] = [];
  for (const [name, read] of firstRead) {
    if (written.has(name)) continue;
    const variable = declared.get(name)!;
    // A list or table declared with items and never changed is data the
    // story looks things up in ([var 果物=["林檎", "梨"]] for pick() or
    // [for]): "always" its items is the point, not a forgotten [set].
    if (variable.default !== null && typeof variable.default === "object" &&
        Object.keys(variable.default).length > 0) continue;
    const mapping = read.sourceMap.mappings.find((candidate) => candidate.operationId === read.operationId);
    const source = mapping === undefined ? undefined : input.sources[mapping.sourceUri];
    const span = mapping === undefined || source === undefined ? undefined : mappedSpan(source, mapping);
    warnings.push({severity: "warning", code: "PXBUILD1141",
      message: `Story reads ${name}, but nothing sets it, so it is always ${JSON.stringify(variable.default)}`,
      ...(span === undefined ? {} : {path: span.path, span}),
      hint: `Set it somewhere with [set ${name}=...]${variable.type === "integer" ? ` or [add ${name} 1]` : ""}, ` +
        "or list PXBUILD1141 in ignoreWarnings in prismatix.json if something else sets it"});
  }
  return warnings;
}

/**
 * Events extensions say they hear from others (`events.consumes`) that no
 * extension of the project says it emits (`events.provides`), unless marked
 * `optional`: the listener would never be called.
 */
export function extensionEventWarnings(extensions: readonly (readonly [path: string, manifest: {
  readonly id?: string;
  readonly events?: {readonly provides?: readonly {readonly name: string}[];
    readonly consumes?: readonly {readonly name: string; readonly optional?: boolean}[]};
}])[]): AuthoringDiagnostic[] {
  const provided = new Set(extensions.flatMap(([, manifest]) => (manifest.events?.provides ?? []).map((event) => event.name)));
  const warnings: AuthoringDiagnostic[] = [];
  for (const [path, manifest] of extensions)
    for (const event of manifest.events?.consumes ?? [])
      if (event.optional !== true && !provided.has(event.name))
        warnings.push({severity: "warning", code: "PXBUILD1144",
          message: `${manifest.id ?? path} listens to ${event.name}, which no extension of this project provides`,
          path, hint: "Install the extension that emits it, or mark the event \"optional\": true in events.consumes"});
  return warnings;
}
