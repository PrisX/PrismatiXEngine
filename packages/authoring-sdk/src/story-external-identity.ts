import {canonicalJson} from "./canonical-json.js";
import {parseStory} from "./story.js";
import {fnv1a64 as hash64} from "./fnv1a64.js";
import {stableSourceIdReport} from "./story-identity.js";
import {matchOptionUnits, storyIdentityStructure} from "./story-identity-units.js";
import type {AuthoringDiagnostic, Result, StoryDocument, StoryNode, StoryNodeKind} from "./types.js";

const identifier = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;
export const storyIdentityMapMarker = "; @prismatix-ids";

export function storyRequiresIdentityMap(source: string): boolean {
  return source.split(/\r\n|\n/u).some((line) => line.trim() === storyIdentityMapMarker);
}

export interface StoryIdentityMapEntry {
  /** Original `[id ...]` anchor, when the source had one. */
  readonly id?: string;
  /** Exact pre-migration fallback sourceId for an unanchored operation. */
  readonly sourceId?: string;
  readonly kind: StoryNodeKind;
  readonly command?: string;
  /** FNV-1a of the original kind, command and trimmed source line. */
  readonly fingerprint: string;
  /** On a choice option: the operation index of its choice's first option (story-identity-units.ts). */
  readonly choice?: number;
  /** On a line of an option's body: the operation index of that option. */
  readonly in?: number;
}

/** Author-only sidecar next to a .pxstory source: `<source>.pxids.json`. */
export interface StoryIdentityMap {
  readonly format: "PrismatiXStoryIdentityMap";
  readonly schemaRevision: 1;
  readonly entries: readonly StoryIdentityMapEntry[];
}

export interface ExternalizeStoryIdsResult {
  readonly source?: string;
  readonly map?: StoryIdentityMap;
  readonly assigned: number;
  readonly diagnostics: readonly AuthoringDiagnostic[];
  readonly valid: boolean;
}

export interface SynchronizeStoryIdsResult {
  readonly map?: StoryIdentityMap;
  readonly preserved: number;
  readonly added: number;
  /** New operations requiring a fresh save identity, in current Story order. */
  readonly addedOperations: readonly StoryIdentityAddedOperation[];
  /** Old anchors with no surviving operation; review save migrations. */
  readonly removed: readonly string[];
  /** Removed anchors in their original Story operation order. */
  readonly removedOperations: readonly StoryIdentityRemovedOperation[];
  /** Operations that kept their identity in another place (reordered options, moved lines). */
  readonly movedOperations: readonly StoryIdentityMovedOperation[];
  readonly diagnostics: readonly AuthoringDiagnostic[];
  readonly valid: boolean;
}

export interface StoryIdentityMovedOperation {
  /** One-based executable-operation index in the previous sidecar. */
  readonly oldOperation: number;
  /** One-based executable-operation index in the edited Story. */
  readonly operation: number;
  /** One-based source line in the edited Story. */
  readonly line: number;
  readonly identity: string;
  /** Short source excerpt for human review. */
  readonly preview: string;
}

export interface StoryIdentityAddedOperation {
  /** One-based executable-operation index in the edited Story. */
  readonly operation: number;
  /** One-based source line in the edited Story. */
  readonly line: number;
  readonly kind: StoryNodeKind;
  readonly command?: string;
  readonly sourceId: string;
  /** Short source excerpt for human review; never used for identity matching. */
  readonly preview: string;
}

export interface StoryIdentityRemovedOperation {
  /** One-based executable-operation index in the previous sidecar. */
  readonly oldOperation: number;
  readonly identity: string;
  readonly kind: StoryNodeKind;
  readonly command?: string;
}

function observable(node: StoryNode): boolean {
  if (node.kind === "comment" || node.kind === "speaker") return false;
  // A [macro] definition emits nothing itself; its calls are the operations.
  // A [var] declaration only adds to the game catalog.
  return node.kind !== "command" ||
    (node.name !== "id" && node.name !== "choice.wait" && node.name !== "macro" &&
      node.name !== "var");
}

// Leading whitespace left out of every line: indentation (formatStory's) never changes a fingerprint.
function fingerprint(node: StoryNode): string {
  const text = node.raw.split("\n").map((line) => line.trimStart()).join("\n").trim();
  return hash64(`${node.kind}\u0000${node.kind === "command" ? node.name ?? "" : ""}\u0000${text}`);
}

const reviewIdentities = "Saved games find their place by these IDs: run prismatix ids --sync to see the changes, then prismatix ids --sync --write";

function withHint(diagnostic: AuthoringDiagnostic, hint: string): AuthoringDiagnostic {
  return {...diagnostic, hint};
}

function issue(code: string, message: string, path: string, node?: StoryNode): AuthoringDiagnostic {
  return {severity: "error", code, message, path,
    ...(node === undefined ? {} : {span: node.span})};
}

/**
 * The sidecar text writers use: canonical JSON with one entry per line and
 * no indentation, so it stays small and each changed operation is one diff
 * line. Readers parse any JSON layout; the identity values are the same
 * either way.
 */
export function serializeStoryIdentityMap(map: StoryIdentityMap): string {
  const entries = map.entries.map((entry) => canonicalJson(entry, false).trimEnd());
  const {entries: _entries, ...header} = map;
  const rest = canonicalJson(header, false).trimEnd().slice(1);
  return entries.length === 0 ? `{"entries":[],${rest}\n`
    : `{"entries":[\n${entries.join(",\n")}\n],${rest}\n`;
}

export function validateStoryIdentityMap(value: unknown,
  mapPath = "Story/main.pxstory.pxids.json"): Result<StoryIdentityMap> {
  const record = value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
  const entries = record?.entries;
  if (record?.format !== "PrismatiXStoryIdentityMap" || record.schemaRevision !== 1 ||
      !Array.isArray(entries)) return {valid: false,
    diagnostics: [issue("PXSTORY1403", "Story identity map has an invalid format", mapPath)]};
  const diagnostics: AuthoringDiagnostic[] = [];
  const seen = new Set<string>();
  for (let index = 0; index < entries.length; index += 1) {
    const entry = entries[index];
    if (entry === null || typeof entry !== "object" || Array.isArray(entry)) {
      diagnostics.push(issue("PXSTORY1406", `Invalid Story identity entry ${index}`, mapPath));
      continue;
    }
    const anchor = entry as Record<string, unknown>;
    const hasId = typeof anchor.id === "string" && identifier.test(anchor.id);
    const hasSourceId = typeof anchor.sourceId === "string" &&
      /^story-[0-9a-f]{16}$/u.test(anchor.sourceId);
    if (hasId === hasSourceId ||
        typeof anchor.fingerprint !== "string" || !/^[0-9a-f]{16}$/u.test(anchor.fingerprint) ||
        !["label", "dialogue", "narration", "command"].includes(String(anchor.kind)) ||
        (anchor.kind === "command" && typeof anchor.command !== "string")) {
      diagnostics.push(issue("PXSTORY1406", `Invalid Story identity entry ${index}`, mapPath));
      continue;
    }
    const position = (field: unknown) => field === undefined ||
      (typeof field === "number" && Number.isInteger(field) && field >= 0 && field < entries.length);
    if (!position(anchor.choice) || !position(anchor.in)) {
      diagnostics.push(issue("PXSTORY1406", `Invalid Story identity entry ${index}`, mapPath));
      continue;
    }
    const identity = hasId ? `id:${anchor.id}` : `source:${anchor.sourceId}`;
    if (seen.has(identity)) diagnostics.push(issue("PXSTORY1407",
      `Duplicate Story identity map id: ${identity}`, mapPath));
    seen.add(identity);
  }
  return diagnostics.length > 0 ? {valid: false, diagnostics}
    : {value: value as StoryIdentityMap, diagnostics: [], valid: true};
}

// The problems of the [id] lines themselves (not an identifier, two in a
// row, a name used twice, nothing after it): the only errors that stop
// moving them out. Other errors in the Story stay for the author to fix.
const inlineIdCodes = new Set(["PXSTORY1210", "PXSTORY1211", "PXSTORY1212", "PXSTORY1213"]);

/** The Story without the `[id]` lines of `document`: every other line keeps
 * its own line ending, and a BOM stays the first character. */
function withoutIdLines(source: string, document: StoryDocument): {
  readonly bom: string; readonly text: string; readonly newline: string;
} {
  const removed = new Set(document.nodes.filter((node) =>
    node.kind === "command" && node.name === "id").map((node) => node.span.start.line));
  const bom = source.startsWith("\uFEFF") ? "\uFEFF" : "";
  const lines = source.slice(bom.length).match(/[^\n]*\n|[^\n]+$/gu) ?? [];
  const newline = source.includes("\r\n") ? "\r\n" : "\n";
  return {bom, newline, text: lines.filter((_, index) => !removed.has(index + 1)).join("")};
}

/** Move inline `[id ...]` directives into a sidecar, or assign durable ids
 * without modifying a clean Story. Existing authored ids are never changed.
 * Errors elsewhere in the Story do not stop it; the lines that do not parse
 * get their identity from `prismatix ids --sync` once they are fixed. */
export function externalizeStoryIds(source: string, options: {
  readonly path?: string; readonly documentId?: string;
} = {}): ExternalizeStoryIdsResult {
  const path = options.path ?? "Story/main.pxstory";
  if (storyRequiresIdentityMap(source)) return {assigned: 0, valid: false,
    diagnostics: [issue("PXSTORY1411",
      "Story already declares an external identity map; restore or inspect its sidecar", path)]};
  const document = parseStory(source, path);
  const report = stableSourceIdReport(document,
    options.documentId === undefined ? {} : {documentId: options.documentId});
  const idProblems = report.diagnostics.filter((item) => inlineIdCodes.has(item.code));
  if (idProblems.length > 0) return {assigned: 0, diagnostics: idProblems, valid: false};
  const {bom, text: cleanSource, newline} = withoutIdLines(source, document);
  const cleanDocument = parseStory(cleanSource, path);
  const nodes = cleanDocument.nodes.filter(observable);
  if (nodes.length !== report.entries.length ||
      cleanDocument.diagnostics.filter((item) => item.severity === "error").length >
        document.diagnostics.filter((item) => item.severity === "error").length)
    return {assigned: 0, diagnostics: [issue("PXSTORY1402",
      "Removing inline ids changed Story operation topology", path), ...cleanDocument.diagnostics], valid: false};

  let assigned = 0;
  const structure = storyIdentityStructure(nodes);
  const entries = nodes.map((node, index): StoryIdentityMapEntry => {
    const previous = report.entries[index]!;
    if (previous.authoredId === undefined) assigned += 1;
    return {...(previous.authoredId === undefined
      ? {sourceId: previous.sourceId} : {id: previous.authoredId}), kind: node.kind,
      ...(node.kind === "command" ? {command: node.name} : {}),
      fingerprint: fingerprint(node), ...structure[index]};
  });
  return {source: `${bom}${storyIdentityMapMarker}${newline}${cleanSource}`,
    map: {format: "PrismatiXStoryIdentityMap", schemaRevision: 1, entries},
    assigned, diagnostics: [], valid: true};
}

/** One `[id]` line moved into an existing sidecar. */
export interface StoryIdMove {
  /** One-based line of the `[id]` in the Story before the move. */
  readonly line: number;
  /** One-based line of the operation it names, in the Story before the move. */
  readonly operationLine: number;
  /** One-based executable-operation index (the same before and after). */
  readonly operation: number;
  readonly id: string;
  /**
   * already: the sidecar gave the line this ID before; new: the line was not
   * in the sidecar yet and is added with this ID; replaced: with `replace`,
   * this ID took the place of `previous`.
   */
  readonly result: "already" | "new" | "replaced";
  /** The identity the sidecar gave the line before (`id:<name>` or `source:<story-...>`). */
  readonly previous?: string;
}

export interface MoveStoryIdsResult {
  /** The Story without its `[id]` lines (BOM and line endings kept). */
  readonly source?: string;
  readonly map?: StoryIdentityMap;
  readonly moves: readonly StoryIdMove[];
  /**
   * When the sidecar was behind the Story (lines added or removed since it
   * was written), it was brought in line first, as `prismatix ids --sync`
   * does: these are the lines that got a new identity and the anchors that
   * are gone. Removals need `acceptRemovals`.
   */
  readonly addedOperations: readonly StoryIdentityAddedOperation[];
  readonly removedOperations: readonly StoryIdentityRemovedOperation[];
  readonly diagnostics: readonly AuthoringDiagnostic[];
  readonly valid: boolean;
}

/**
 * Move the `[id]` lines of a Story that already has a sidecar into it: the
 * name each `[id]` gives becomes the identity of the line it names, and the
 * `[id]` lines leave the Story. A line the sidecar already gives another
 * identity (saves made by earlier builds may use it) is a conflict reported
 * on that line, never resolved silently; `replace` makes the `[id]` win.
 * Errors elsewhere in the Story do not stop the move as long as the lines the
 * `[id]`s name can be found in the sidecar. Never writes.
 */
export function moveStoryIdsIntoIdentityMap(source: string, value: unknown, options: {
  readonly path?: string; readonly mapPath?: string; readonly documentId?: string;
  readonly replace?: boolean; readonly acceptRemovals?: boolean;
} = {}): MoveStoryIdsResult {
  const path = options.path ?? "Story/main.pxstory";
  const mapPath = options.mapPath ?? `${path}.pxids.json`;
  const failed = (diagnostics: readonly AuthoringDiagnostic[], moves: readonly StoryIdMove[] = []):
    MoveStoryIdsResult => ({moves, addedOperations: [], removedOperations: [], diagnostics, valid: false});
  const validated = validateStoryIdentityMap(value, mapPath);
  if (!validated.valid || validated.value === undefined) return failed(validated.diagnostics);
  const document = parseStory(source, path);
  const report = stableSourceIdReport(document,
    options.documentId === undefined ? {} : {documentId: options.documentId});
  const idProblems = report.diagnostics.filter((item) => inlineIdCodes.has(item.code));
  if (idProblems.length > 0) return failed(idProblems);
  // Each [id] with the operation it names (the next one, as the build read it).
  const named: Array<{idNode: StoryNode; node: StoryNode; operation: number; id: string}> = [];
  let pending: StoryNode | undefined;
  let operation = 0;
  for (const node of document.nodes) {
    if (node.kind === "command" && node.name === "id") {
      pending = node;
      continue;
    }
    if (!observable(node)) continue;
    if (pending !== undefined)
      named.push({idNode: pending, node, operation, id: report.entries[operation]!.authoredId!});
    pending = undefined;
    operation += 1;
  }
  const {bom, text} = withoutIdLines(source, document);
  const cleanSource = `${bom}${text}`;
  if (named.length === 0) return {source, map: validated.value, moves: [],
    addedOperations: [], removedOperations: [], diagnostics: [], valid: true};
  const cleanDocument = parseStory(cleanSource, path);
  const nodes = cleanDocument.nodes.filter(observable);
  if (nodes.length !== report.entries.length)
    return failed([issue("PXSTORY1402", "Removing inline ids changed Story operation topology", path)]);

  const old = validated.value.entries;
  const sameShape = (entry: StoryIdentityMapEntry, node: StoryNode) =>
    entry.kind === node.kind && (entry.kind !== "command" || entry.command === node.name);
  // Where each named line is in the sidecar: in place when the sidecar lines
  // up with the Story; else after bringing it in line (ids --sync); else,
  // when the Story cannot be synced (errors elsewhere), by its unique text.
  let entries: StoryIdentityMapEntry[] = [...old];
  let indexOf: (operationIndex: number) => number | undefined = (operationIndex) => operationIndex;
  let fresh = new Set<number>();
  let addedOperations: readonly StoryIdentityAddedOperation[] = [];
  let removedOperations: readonly StoryIdentityRemovedOperation[] = [];
  let behind: AuthoringDiagnostic | undefined;
  if (old.length !== nodes.length || old.some((entry, index) => !sameShape(entry, nodes[index]!))) {
    const synced = synchronizeStoryIdentityMap(cleanSource, validated.value, {path, mapPath});
    if (synced.valid && synced.map !== undefined) {
      if (synced.removedOperations.length > 0 && options.acceptRemovals !== true)
        return {...failed([withHint(issue("PXSTORY1418",
          "The identity file is behind the Story, and bringing it in line removes saved operation anchors",
          path), "Check the lines that are gone (removedOperations in the report), then rerun with --write --accept-removals")]),
        removedOperations: synced.removedOperations};
      entries = [...synced.map.entries];
      fresh = new Set(synced.addedOperations.map((added) => added.operation - 1));
      addedOperations = synced.addedOperations;
      removedOperations = synced.removedOperations;
    } else {
      behind = synced.diagnostics[0];
      const current = nodes.map(fingerprint);
      indexOf = (operationIndex) => {
        const key = current[operationIndex]!;
        const inSidecar = old.flatMap((entry, index) => entry.fingerprint === key ? [index] : []);
        return inSidecar.length === 1 && current.filter((other) => other === key).length === 1 &&
          sameShape(old[inSidecar[0]!]!, nodes[operationIndex]!) ? inSidecar[0] : undefined;
      };
    }
  }

  const identityOf = (entry: StoryIdentityMapEntry) => entry.id === undefined ? `source:${entry.sourceId}` : `id:${entry.id}`;
  const diagnostics: AuthoringDiagnostic[] = [];
  const moves: StoryIdMove[] = [];
  const at = (item: typeof named[number]) => `Line ${item.idNode.span.start.line}`;
  for (const item of named) {
    const index = indexOf(item.operation);
    const base = {line: item.idNode.span.start.line, operationLine: item.node.span.start.line,
      operation: item.operation + 1, id: item.id};
    if (index === undefined) {
      diagnostics.push(withHint(issue("PXSTORY1424",
        `The line [id ${item.id}] names cannot be found in the identity file`, path, item.idNode),
        `The identity file is behind the Story (lines were added or removed since it was written) and ${
          behind === undefined ? "the Story cannot be lined up with it" : `line ${behind.span?.start.line ?? "?"
          } stops it being brought in line: ${behind.message}`}. Fix that, then rerun prismatix ids --write`));
      continue;
    }
    const entry = entries[index]!;
    const {id: _id, sourceId: _sourceId, ...rest} = entry;
    if (entry.id === item.id) {
      moves.push({...base, result: "already"});
      continue;
    }
    if (fresh.has(index)) {
      entries[index] = {id: item.id, ...rest};
      moves.push({...base, result: "new"});
      continue;
    }
    if (options.replace !== true) {
      diagnostics.push(withHint(issue("PXSTORY1422",
        `${at(item)}: [id ${item.id}] names line ${item.node.span.start.line}, which the identity file already knows as ${
          identityOf(entry)}`, path, item.idNode),
        `Saves made by earlier builds find that line by ${identityOf(entry)}. To keep it, delete the line [id ${
          item.id}]; to use ${item.id} instead (saves made at that line will not find it), rerun prismatix ids --write --replace-ids`));
      continue;
    }
    entries[index] = {id: item.id, ...rest};
    moves.push({...base, result: "replaced", previous: identityOf(entry)});
  }
  // A name the identity file already gives another line.
  for (const item of named) {
    const index = indexOf(item.operation);
    if (index === undefined) continue;
    const other = entries.findIndex((entry, position) => position !== index && entry.id === item.id);
    if (other >= 0) diagnostics.push(withHint(issue("PXSTORY1423",
      `${at(item)}: the identity file already gives ${item.id} to operation ${other + 1}`, path, item.idNode),
      `Each name is one line's. Give this line another name in [id ${item.id}], or delete the line`));
  }
  if (diagnostics.length > 0) return failed(diagnostics, moves);
  const map: StoryIdentityMap = {...validated.value, entries};
  const checked = validateStoryIdentityMap(map, mapPath);
  if (!checked.valid) return failed(checked.diagnostics, moves);
  return {source: cleanSource, map, moves, addedOperations, removedOperations, diagnostics: [], valid: true};
}

/** Reconcile an edited Story against its existing sidecar without changing
 * identities of operations that can be matched unambiguously. Never writes.
 *
 * Options are matched as units within their choice first (an option with its
 * body, story-identity-units.ts), then lines one by one: a line whose text
 * occurs once in each version is the same line wherever it went, and lines
 * next to a matched line that moved with it are too. Reordered options and
 * moved lines keep their identity and are reported in movedOperations. What
 * cannot be told apart (a line whose text repeats, moved and edited at once)
 * is an error naming the lines; with `renew`, those lines get new identities
 * instead of failing, which is what an editor saving on every edit needs.
 * The removed identities are still reported for review. */
export function synchronizeStoryIdentityMap(source: string, value: unknown, options: {
  readonly path?: string; readonly mapPath?: string; readonly renew?: boolean;
  /**
   * Lines a caller knows it moved (an editor dragging an option, say): each
   * `from` line of `previousSource` (the Story the sidecar was written for)
   * is the same operation as the `to` line of `source`, and keeps its
   * identity wherever it went. With `lines`, the block of that many source
   * lines starting at `from` moved to `to` as one: each operation in it keeps
   * its offset from the block's first line.
   */
  readonly moves?: readonly {readonly from: number; readonly to: number; readonly lines?: number}[];
  readonly previousSource?: string;
} = {}): SynchronizeStoryIdsResult {
  const renew = options.renew === true;
  const path = options.path ?? "Story/main.pxstory";
  const mapPath = options.mapPath ?? `${path}.pxids.json`;
  const failed = (diagnostics: readonly AuthoringDiagnostic[]): SynchronizeStoryIdsResult =>
    ({preserved: 0, added: 0, addedOperations: [], removed: [],
      removedOperations: [], movedOperations: [], diagnostics, valid: false});
  if (!storyRequiresIdentityMap(source)) return failed([issue("PXSTORY1412",
    "Story must declare ; @prismatix-ids before its sidecar can be synchronized", path)]);
  const document = parseStory(source, path);
  if (document.diagnostics.some((diagnostic) => diagnostic.severity === "error"))
    return failed(document.diagnostics);
  if (document.nodes.some((node) => node.kind === "command" && node.name === "id"))
    return failed([issue("PXSTORY1404",
      "Story identity map cannot be combined with inline [id] directives", path)]);
  const validated = validateStoryIdentityMap(value, mapPath);
  if (!validated.valid || validated.value === undefined) return failed(validated.diagnostics);
  const oldMap = validated.value;
  const nodes = document.nodes.filter(observable);
  const current = nodes.map(fingerprint);
  const structure = storyIdentityStructure(nodes);
  const old = oldMap.entries;
  const sameShape = (oldIndex: number, newIndex: number) =>
    old[oldIndex]!.kind === nodes[newIndex]!.kind &&
    (old[oldIndex]!.kind !== "command" || old[oldIndex]!.command === nodes[newIndex]!.name);
  const explicit = options.moves !== undefined && options.moves.length > 0;
  // Nothing changed (a caller's moves are honoured even when the lines read
  // the same: two equal lines swapped).
  if (!explicit && old.length === nodes.length && old.every((entry, index) =>
    sameShape(index, index) && entry.fingerprint === current[index])) {
    return {map: oldMap, preserved: old.length, added: 0,
      addedOperations: [], removed: [], removedOperations: [], movedOperations: [],
      diagnostics: [], valid: true};
  }

  const oldPositions = new Map<string, number[]>();
  const newPositions = new Map<string, number[]>();
  for (let index = 0; index < old.length; index += 1) {
    const key = old[index]!.fingerprint;
    const positions = oldPositions.get(key) ?? [];
    positions.push(index);
    oldPositions.set(key, positions);
  }
  for (let index = 0; index < nodes.length; index += 1) {
    const key = current[index]!;
    const positions = newPositions.get(key) ?? [];
    positions.push(index);
    newPositions.set(key, positions);
  }
  const lineOf = (index: number) => nodes[index]!.span.start.line;
  // Operations known to be the same: lines the caller moved, options matched
  // as units, then every operation whose fingerprint occurs once in each version.
  const pairs = new Map<number, number>();
  const pairedNew = new Set<number>();
  if (explicit) {
    if (options.previousSource === undefined) return failed([withHint(issue("PXSTORY1417",
      "Moved lines need the Story the sidecar was written for (previousSource)", path),
      "Pass the Story as it was when the sidecar was last written, with the moves made since")]);
    const previousNodes = parseStory(options.previousSource, path).nodes.filter(observable);
    if (previousNodes.length !== old.length ||
        previousNodes.some((node, index) => fingerprint(node) !== old[index]!.fingerprint))
      return failed([withHint(issue("PXSTORY1417", "previousSource is not the Story this sidecar was written for", path),
        "Pass the Story as it was when the sidecar was last written; run prismatix ids --sync --write after each save")]);
    for (const move of options.moves!) {
      const count = Math.max(1, move.lines ?? 1);
      const movedOld = previousNodes.flatMap((node, index) =>
        node.span.start.line >= move.from && node.span.start.line < move.from + count ? [index] : []);
      const bad = () => failed([withHint(issue("PXSTORY1417",
        `Moved line ${move.from} -> ${move.to}${count > 1 ? ` (${count} lines)` : ""} names no matching operation`, path),
        "from is a line of previousSource and to the line it is on now; a block's lines keep their order")]);
      if (movedOld.length === 0) return bad();
      for (const oldIndex of movedOld) {
        const line = move.to + previousNodes[oldIndex]!.span.start.line - move.from;
        const newIndex = nodes.findIndex((node) => node.span.start.line === line);
        if (newIndex < 0 || pairs.has(oldIndex) || pairedNew.has(newIndex) || !sameShape(oldIndex, newIndex)) return bad();
        pairs.set(oldIndex, newIndex);
        pairedNew.add(newIndex);
      }
    }
  }
  for (const [oldIndex, newIndex] of matchOptionUnits(
    {fingerprints: old.map((entry) => entry.fingerprint), structure: old},
    {fingerprints: current, structure}, sameShape)) {
    if (pairs.has(oldIndex) || pairedNew.has(newIndex)) continue;
    pairs.set(oldIndex, newIndex);
    pairedNew.add(newIndex);
  }
  for (let index = 0; index < old.length; index += 1) {
    const key = old[index]!.fingerprint;
    const matching = newPositions.get(key);
    if (oldPositions.get(key)?.length === 1 && matching?.length === 1 && !pairs.has(index) &&
        !pairedNew.has(matching[0]!) && sameShape(index, matching[0]!)) {
      pairs.set(index, matching[0]!);
      pairedNew.add(matching[0]!);
    }
  }
  // The longest run of them that kept its order anchors the alignment (a
  // greedy run would keep a block that moved down and lose every line it
  // passed). The others moved and keep their identity where they went.
  const ordered = [...pairs.entries()].sort(([left], [right]) => left - right)
    .map(([oldIndex, newIndex]) => ({oldIndex, newIndex}));
  const tails: number[] = [];
  const parent = new Array<number>(ordered.length).fill(-1);
  for (let index = 0; index < ordered.length; index += 1) {
    let low = 0;
    let high = tails.length;
    while (low < high) {
      const middle = (low + high) >> 1;
      if (ordered[tails[middle]!]!.newIndex < ordered[index]!.newIndex) low = middle + 1;
      else high = middle;
    }
    if (low > 0) parent[index] = tails[low - 1]!;
    tails[low] = index;
  }
  const inOrder = new Set<number>();
  for (let at = tails.length === 0 ? -1 : tails.at(-1)!; at >= 0; at = parent[at]!) inOrder.add(at);
  const sequenced = ordered.filter((_, index) => inOrder.has(index));
  const moved = ordered.filter((_, index) => !inOrder.has(index));
  // A moved line's neighbours that moved with it (a body's [add x 1], which
  // occurs elsewhere too) are the same lines as well.
  const fixedOld = new Set<number>();
  const fixedNew = new Set<number>();
  const fixed: Array<{oldIndex: number; newIndex: number}> = [];
  const taken = (oldIndex: number, newIndex: number) =>
    fixedOld.has(oldIndex) || fixedNew.has(newIndex) || pairs.has(oldIndex) || pairedNew.has(newIndex);
  for (const pair of moved) {
    fixed.push(pair);
    fixedOld.add(pair.oldIndex);
    fixedNew.add(pair.newIndex);
  }
  // Forward from every moved line first (a line that repeats belongs to the
  // block it follows: an option's [add x 1] after its own text), then back.
  // With renew or a caller's moves, forward from every known line too;
  // without, repeats next to lines that stayed are left to the strict
  // alignment below, which refuses what it cannot prove.
  const extended: Array<{oldIndex: number; newIndex: number}> = [];
  for (const step of [1, -1]) for (const pair of ordered) {
    if (!moved.includes(pair) && (step === -1 || !(renew || explicit))) continue;
    for (let oldIndex = pair.oldIndex + step, newIndex = pair.newIndex + step;
      oldIndex >= 0 && newIndex >= 0 && oldIndex < old.length && newIndex < nodes.length &&
      !taken(oldIndex, newIndex) && old[oldIndex]!.fingerprint === current[newIndex] &&
      sameShape(oldIndex, newIndex);
      oldIndex += step, newIndex += step) {
      fixed.push({oldIndex, newIndex});
      if (moved.includes(pair)) extended.push({oldIndex, newIndex});
      fixedOld.add(oldIndex);
      fixedNew.add(newIndex);
    }
  }
  // What is left is aligned around the in-order anchors, by position in
  // these lists (the moved lines are out of them).
  const oldIndexes = [...old.keys()].filter((index) => !fixedOld.has(index));
  const newIndexes = [...nodes.keys()].filter((index) => !fixedNew.has(index));
  const oldAt = new Map(oldIndexes.map((index, position) => [index, position]));
  const newAt = new Map(newIndexes.map((index, position) => [index, position]));
  const anchors = sequenced.map(({oldIndex, newIndex}) => ({oldIndex: oldAt.get(oldIndex)!, newIndex: newAt.get(newIndex)!}));

  const next: StoryIdentityMapEntry[] = new Array(nodes.length);
  const removed: string[] = [];
  const addedOperations: StoryIdentityAddedOperation[] = [];
  const removedOperations: StoryIdentityRemovedOperation[] = [];
  const movedOperations: StoryIdentityMovedOperation[] = [];
  const identityOf = (entry: StoryIdentityMapEntry) => entry.id === undefined ? `source:${entry.sourceId}` : `id:${entry.id}`;
  const identities = new Set(old.map(identityOf));
  const preview = (index: number) => Array.from(nodes[index]!.raw.trim()).slice(0, 120).join("");
  let preserved = 0;
  let added = 0;
  const keep = (oldIndex: number, newIndex: number) => {
    const {choice: _choice, in: _in, ...entry} = old[oldIndex]!;
    next[newIndex] = {...entry, fingerprint: current[newIndex]!, ...structure[newIndex]};
    preserved += 1;
  };
  for (const {oldIndex, newIndex} of fixed) keep(oldIndex, newIndex);
  for (const {oldIndex, newIndex} of [...moved, ...extended])
    movedOperations.push({oldOperation: oldIndex + 1, operation: newIndex + 1, line: lineOf(newIndex),
      identity: identityOf(old[oldIndex]!), preview: preview(newIndex)});
  // Ranges below are positions in oldIndexes and newIndexes.
  const O = (position: number): number => oldIndexes[position]!;
  const N = (position: number): number => newIndexes[position]!;
  // Lines that are not settled yet: neither matched nor moved.
  const openNew = (index: number) => !fixedNew.has(index) && !pairedNew.has(index);
  const openOld = (index: number) => !fixedOld.has(index) && !pairs.has(index);
  const sameText = (lines: readonly number[]) => `Lines ${lines.join(" and ")} read the same, so it cannot be told ` +
    "which one moved or changed. Undo the move, run prismatix ids --sync --write, then move the line again " +
    "with no other edit (or change one of the lines so they differ)";
  const reconcile = (oldStart: number, oldEnd: number,
    newStart: number, newEnd: number): AuthoringDiagnostic | undefined => {
    while (oldStart < oldEnd && newStart < newEnd &&
        old[O(oldStart)]!.fingerprint === current[N(newStart)] && sameShape(O(oldStart), N(newStart))) {
      keep(O(oldStart), N(newStart));
      oldStart += 1;
      newStart += 1;
    }
    while (oldStart < oldEnd && newStart < newEnd &&
        old[O(oldEnd - 1)]!.fingerprint === current[N(newEnd - 1)] &&
        sameShape(O(oldEnd - 1), N(newEnd - 1))) {
      keep(O(oldEnd - 1), N(newEnd - 1));
      oldEnd -= 1;
      newEnd -= 1;
    }
    const oldCount = oldEnd - oldStart;
    const newCount = newEnd - newStart;
    const add = (index: number) => {
      let salt = 0;
      let identity: string;
      do {
        identity = `story-${hash64(`external-new:${path}:${nodes[index]!.id}:${index}:${salt}`)}`;
        salt += 1;
      } while (identities.has(`source:${identity}`));
      identities.add(`source:${identity}`);
      const node = nodes[index]!;
      next[index] = {sourceId: identity, kind: node.kind,
        ...(node.kind === "command" ? {command: node.name} : {}),
        fingerprint: current[index]!, ...structure[index]};
      addedOperations.push({operation: index + 1, line: node.span.start.line,
        kind: node.kind,
        ...(node.kind === "command" ? {command: node.name} : {}),
        sourceId: identity, preview: preview(index)});
      added += 1;
    };
    const remove = (index: number) => {
      const entry = old[index]!;
      const identity = identityOf(entry);
      removed.push(identity);
      removedOperations.push({oldOperation: index + 1, identity,
        kind: entry.kind,
        ...(entry.kind === "command" ? {command: entry.command} : {})});
    };
    // Elsewhere than this position, among the lines still to align.
    const elsewhere = (key: string, newIndex: number) =>
      (newPositions.get(key) ?? []).filter((position) => position !== newIndex && openNew(position));
    const firstLine = () => lineOf(N(newStart));
    let problem: AuthoringDiagnostic | undefined;
    if (oldCount > 0 && newCount > 0 && oldCount !== newCount)
      problem = withHint(issue("PXSTORY1414",
        "Story edits are ambiguous: changed and inserted/removed operations overlap. If possible, sync the prose rewrite first, then add/remove lines and sync again; otherwise review old save identities manually",
        path, nodes[N(newStart)]), `Lines ${firstLine()} to ${lineOf(N(newEnd - 1))} were both rewritten and ` +
        "added or removed. Sync the rewrite first (prismatix ids --sync --write), then add or remove lines and sync again");
    else if (oldCount > 0 && newCount > 0) {
      for (let offset = 0; offset < oldCount && problem === undefined; offset += 1) {
        const oldIndex = O(oldStart + offset);
        const newIndex = N(newStart + offset);
        const others = elsewhere(old[oldIndex]!.fingerprint, newIndex);
        if (!sameShape(oldIndex, newIndex)) problem = withHint(issue("PXSTORY1415",
          "Story operation changed kind or command; review its saved identity manually",
          path, nodes[newIndex]), `Line ${lineOf(newIndex)} was ${old[oldIndex]!.kind === "command"
            ? `[${old[oldIndex]!.command}]` : old[oldIndex]!.kind} and is now ${nodes[newIndex]!.kind === "command"
            ? `[${nodes[newIndex]!.name}]` : nodes[newIndex]!.kind}: a save made there cannot resume on it. ` +
            "If that is intended, run prismatix validate (it gives the line a new ID), then prismatix ids --sync --write");
        else if (others.length > 0) problem = withHint(issue("PXSTORY1413",
          "Story operation appears to have moved; review its saved identity manually",
          path, nodes[newIndex]), sameText([lineOf(newIndex), ...others.map(lineOf)]));
      }
      if (problem === undefined)
        for (let offset = 0; offset < oldCount; offset += 1) keep(O(oldStart + offset), N(newStart + offset));
    } else if (newCount > 0) {
      for (let position = newStart; position < newEnd && problem === undefined; position += 1) {
        const twins = (oldPositions.get(current[N(position)]!) ?? []).filter(openOld);
        if (!renew && twins.length > 0)
          problem = withHint(issue("PXSTORY1416",
            "Inserted Story operation duplicates an existing operation; review identities manually",
            path, nodes[N(position)]), `Line ${lineOf(N(position))} reads the same as ${
              (newPositions.get(current[N(position)]!) ?? []).filter((index) => index !== N(position))
                .map((index) => `line ${lineOf(index)}`).join(" and ") || "a line that was removed"}, so it cannot ` +
            "be told which one is new. Add it in a separate step: undo, sync, add it, sync again");
      }
      if (problem === undefined) for (let position = newStart; position < newEnd; position += 1) add(N(position));
    } else {
      for (let position = oldStart; position < oldEnd && problem === undefined; position += 1) {
        const twins = (newPositions.get(old[O(position)]!.fingerprint) ?? []).filter(openNew);
        if (!renew && twins.length > 0)
          problem = withHint(issue("PXSTORY1413",
            "Removed Story operation appears elsewhere; review its saved identity manually", path, nodes[twins[0]!]),
            `Operation ${O(position) + 1} of the sidecar is gone from its place and reads the same as line ` +
            `${twins.map(lineOf).join(" and ")}. ${sameText(twins.map(lineOf))}`);
      }
      if (problem === undefined) for (let position = oldStart; position < oldEnd; position += 1) remove(O(position));
    }
    if (problem === undefined) return undefined;
    if (!renew) return problem;
    // Shape-compatible lines in place keep their identity; the rest are new.
    for (let offset = 0; offset < Math.min(oldCount, newCount); offset += 1) {
      const oldIndex = O(oldStart + offset);
      const newIndex = N(newStart + offset);
      if (oldCount === newCount && sameShape(oldIndex, newIndex) &&
          elsewhere(old[oldIndex]!.fingerprint, newIndex).length === 0)
        keep(oldIndex, newIndex);
      else {
        remove(oldIndex);
        add(newIndex);
      }
    }
    for (let position = oldStart + Math.min(oldCount, newCount); position < oldEnd; position += 1) remove(O(position));
    for (let position = newStart + Math.min(oldCount, newCount); position < newEnd; position += 1) add(N(position));
    return undefined;
  };

  let oldStart = 0;
  let newStart = 0;
  for (const anchor of [...anchors, {oldIndex: oldIndexes.length, newIndex: newIndexes.length}]) {
    const diagnostic = reconcile(oldStart, anchor.oldIndex, newStart, anchor.newIndex);
    if (diagnostic !== undefined) return failed([diagnostic]);
    if (anchor.oldIndex < oldIndexes.length) {
      keep(O(anchor.oldIndex), N(anchor.newIndex));
      oldStart = anchor.oldIndex + 1;
      newStart = anchor.newIndex + 1;
    }
  }
  const map: StoryIdentityMap = {format: "PrismatiXStoryIdentityMap",
    schemaRevision: 1, entries: next};
  const applied = applyStoryIdentityMap(document, map, mapPath);
  if (applied.diagnostics.some((diagnostic) => diagnostic.severity === "error"))
    return failed(applied.diagnostics);
  movedOperations.sort((left, right) => left.operation - right.operation);
  return {map, preserved, added, addedOperations, removed,
    removedOperations, movedOperations, diagnostics: [], valid: true};
}

/** Preserve sidecar identities when an importer can prove that every edited
 * executable line is the same operation in the same position. The caller's
 * predicate must be narrow: it is the proof for changed lines, not a general
 * permission to ignore reordering. Insertions and deletions always fail. */
export function synchronizeAlignedStoryIdentityMap(
  previousSource: string, source: string, value: unknown, options: {
    readonly path?: string;
    readonly mapPath?: string;
    readonly isAllowedEdit: (previousRaw: string, currentRaw: string,
      kind: StoryNodeKind, command?: string) => boolean;
  }): SynchronizeStoryIdsResult {
  const path = options.path ?? "Story/main.pxstory";
  const mapPath = options.mapPath ?? `${path}.pxids.json`;
  const failed = (diagnostics: readonly AuthoringDiagnostic[]): SynchronizeStoryIdsResult =>
    ({preserved: 0, added: 0, addedOperations: [], removed: [],
      removedOperations: [], movedOperations: [], diagnostics, valid: false});
  if (!storyRequiresIdentityMap(previousSource) || !storyRequiresIdentityMap(source))
    return failed([issue("PXSTORY1412", "Both Story sources must declare an external identity map", path)]);
  const previous = parseStory(previousSource, path);
  const current = parseStory(source, path);
  const parseErrors = [...previous.diagnostics, ...current.diagnostics]
    .filter((diagnostic) => diagnostic.severity === "error");
  if (parseErrors.length > 0) return failed(parseErrors);
  if ([...previous.nodes, ...current.nodes].some((node) =>
    node.kind === "command" && node.name === "id"))
    return failed([issue("PXSTORY1404", "Story identity map cannot be combined with inline [id] directives", path)]);
  const validated = validateStoryIdentityMap(value, mapPath);
  if (!validated.valid || validated.value === undefined) return failed(validated.diagnostics);
  const before = previous.nodes.filter(observable);
  const after = current.nodes.filter(observable);
  const old = validated.value.entries;
  if (old.length !== before.length || before.length !== after.length)
    return failed([issue("PXSTORY1414", "Aligned Story synchronization cannot add or remove executable operations", path)]);
  const entries: StoryIdentityMapEntry[] = [];
  for (let index = 0; index < after.length; index += 1) {
    const original = before[index]!;
    const edited = after[index]!;
    const entry = old[index]!;
    if (entry.fingerprint !== fingerprint(original) ||
        entry.kind !== original.kind || entry.kind !== edited.kind ||
        (entry.kind === "command" &&
          (entry.command !== original.name || entry.command !== edited.name)))
      return failed([issue("PXSTORY1415", "Existing Story identity map or operation shape is not aligned", path, edited)]);
    if (original.raw.trim() !== edited.raw.trim() &&
        !options.isAllowedEdit(original.raw.trim(), edited.raw.trim(),
          edited.kind, edited.kind === "command" ? edited.name : undefined))
      return failed([issue("PXSTORY1417", "Story operation edit was not approved for aligned synchronization", path, edited)]);
    entries.push({...entry, fingerprint: fingerprint(edited)});
  }
  const map: StoryIdentityMap = {...validated.value, entries};
  const applied = applyStoryIdentityMap(current, map, mapPath);
  if (applied.diagnostics.some((diagnostic) => diagnostic.severity === "error"))
    return failed(applied.diagnostics);
  return {map, preserved: entries.length, added: 0, addedOperations: [],
    removed: [], removedOperations: [], movedOperations: [], diagnostics: [], valid: true};
}

/** Materialize sidecar ids as non-executable synthetic directives so the
 * existing Story compiler produces byte-for-byte identical operation ids. */
export function applyStoryIdentityMap(document: StoryDocument, value: unknown,
  mapPath = `${document.path}.pxids.json`): StoryDocument {
  const diagnostics: AuthoringDiagnostic[] = [];
  const validated = validateStoryIdentityMap(value, mapPath);
  if (!validated.valid || validated.value === undefined)
    return {...document, diagnostics: [...document.diagnostics, ...validated.diagnostics]};
  const entries = validated.value.entries;
  if (document.nodes.some((node) => node.kind === "command" && node.name === "id"))
    diagnostics.push(issue("PXSTORY1404", "Story identity map cannot be combined with inline [id] directives", document.path));
  const nodes = document.nodes.filter(observable);
  if (entries.length !== nodes.length) diagnostics.push({...issue("PXSTORY1405",
    `Story identity map has ${entries.length} entries but source has ${nodes.length} operations; run prismatix ids <project> --sync to review additions/removals, then --sync --write to update the map`,
    mapPath), hint: reviewIdentities});
  const currentFingerprints = nodes.map(fingerprint);
  const positions = new Map<string, number[]>();
  for (let index = 0; index < currentFingerprints.length; index += 1) {
    const key = currentFingerprints[index]!;
    const existing = positions.get(key) ?? [];
    existing.push(index);
    positions.set(key, existing);
  }
  const anchored = new Map<StoryNode, {id?: string; sourceId?: string}>();
  for (let index = 0; index < entries.length; index += 1) {
    const anchor = entries[index]!;
    const node = nodes[index];
    if (node === undefined) continue;
    if (node.kind !== anchor.kind || (node.kind === "command" && node.name !== anchor.command)) {
      diagnostics.push({...issue("PXSTORY1408",
        `Story operation ${index + 1} changed kind or command; review its saved identity`, document.path, node),
        hint: reviewIdentities});
      continue;
    }
    if (currentFingerprints[index] !== anchor.fingerprint &&
        (positions.get(anchor.fingerprint) ?? []).some((position) => position !== index)) {
      diagnostics.push({...issue("PXSTORY1409",
        `Story operation ${index + 1} appears to have moved; review its saved identity`, document.path, node),
        hint: reviewIdentities});
      continue;
    }
    anchored.set(node, anchor.id === undefined ? {sourceId: anchor.sourceId!}
      : {id: anchor.id});
  }
  if (diagnostics.length > 0) return {...document, diagnostics: [...document.diagnostics, ...diagnostics]};
  const expanded: StoryNode[] = [];
  for (const node of document.nodes) {
    const anchor = anchored.get(node);
    // An [id] line stands with the line it names, in an option's body too.
    if (anchor?.id !== undefined) expanded.push({id: `story-map-${hash64(`${node.id}:${anchor.id}`)}`,
      kind: "command", name: "id", raw: `[id ${anchor.id}]`, span: node.span,
      arguments: [{raw: anchor.id, value: anchor.id, span: node.span}],
      ...(node.choiceBody === undefined ? {} : {choiceBody: node.choiceBody})});
    expanded.push(anchor?.sourceId === undefined ? node
      : {...node, externalSourceId: anchor.sourceId});
  }
  return {...document, nodes: expanded};
}
