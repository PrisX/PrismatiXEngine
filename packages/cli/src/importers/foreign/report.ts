/**
 * The conversion report of the script importers (KAG, Ren'Py): what became
 * Story, what was approximated, what stays for the author (untranslated
 * blocks with their source locations, unsupported commands kept as
 * comments) and which media are missing or need converting. Written as JSON
 * beside the project, like the Artemis importer's conversion report.
 */

export class Counter extends Map<string, number> {
  bump(key: string, amount = 1): void { this.set(key, (this.get(key) ?? 0) + amount); }
  /** Most common first; ties keep first-counted order. */
  ordered(): Record<string, number> {
    return Object.fromEntries([...this].sort((left, right) => right[1] - left[1]));
  }
  total(): number { let sum = 0; for (const value of this.values()) sum += value; return sum; }
}

/** Where a source construct came from: `file.ks:12`. */
export type SourceLocation = string;

interface Located { count: number; readonly note: string; readonly at: SourceLocation[] }

/** At most this many locations are listed per entry; `count` has them all. */
const locationLimit = 20;

export interface UntranslatedBlock {
  readonly kind: string;
  readonly at: SourceLocation;
  readonly lines: number;
  readonly preview: string;
  /** Why it stays untranslated and what to do by hand, in plain words. */
  readonly reason?: string;
}

export class ImportReport {
  /** Story lines written, by what they came from (dialogue, bg, choice, ...). */
  readonly converted = new Counter();
  private readonly approximations = new Map<string, Located>();
  readonly untranslated: UntranslatedBlock[] = [];
  private readonly unsupportedCommands = new Map<string, Located>();
  private readonly ignoredCommands = new Map<string, Located>();
  private readonly missing = new Map<string, Located>();
  /** Extension -> files the Player cannot read (they need converting). */
  private readonly unreadable = new Map<string, {count: number; readonly files: string[]}>();
  readonly renamed = new Map<string, string>();

  constructor(readonly importer: string) {}

  convert(kind: string, amount = 1): void { this.converted.bump(kind, amount); }

  private static locate(map: Map<string, Located>, key: string, note: string, at: SourceLocation): void {
    let entry = map.get(key);
    if (entry === undefined) map.set(key, entry = {count: 0, note, at: []});
    entry.count += 1;
    if (entry.at.length < locationLimit && !entry.at.includes(at)) entry.at.push(at);
  }

  /** A construct converted to the nearest Story equivalent. */
  approximate(key: string, note: string, at: SourceLocation): void {
    ImportReport.locate(this.approximations, key, note, at);
  }

  /** A command kept as a comment because Story has nothing like it. */
  unsupported(key: string, at: SourceLocation, note = "kept as a comment"): void {
    ImportReport.locate(this.unsupportedCommands, key, note, at);
  }

  /** A command with no effect worth reproducing (window title, key bindings). */
  ignored(key: string, at: SourceLocation): void {
    ImportReport.locate(this.ignoredCommands, key, "no Story equivalent needed; kept as a comment", at);
  }

  untranslate(kind: string, at: SourceLocation, lines: readonly string[], reason?: string): void {
    const first = lines.find((line) => line.trim() !== "") ?? "";
    this.untranslated.push({kind, at, lines: lines.length, preview: first.trim().slice(0, 80), ...(reason === undefined ? {} : {reason})});
  }

  missingAsset(name: string, at: SourceLocation): void {
    ImportReport.locate(this.missing, name, "no such file in the source; the command is kept as a comment", at);
  }

  unreadableAsset(path: string): void {
    const extension = (/\.[^./]+$/u.exec(path)?.[0] ?? "(none)").toLowerCase();
    let entry = this.unreadable.get(extension);
    if (entry === undefined) this.unreadable.set(extension, entry = {count: 0, files: []});
    if (entry.files.includes(path)) return;
    entry.count += 1;
    if (entry.files.length < locationLimit) entry.files.push(path);
  }

  get untranslatedTotal(): number { return this.untranslated.length; }
  get approximatedTotal(): number { let sum = 0; for (const entry of this.approximations.values()) sum += entry.count; return sum; }
  get unsupportedTotal(): number { let sum = 0; for (const entry of this.unsupportedCommands.values()) sum += entry.count; return sum; }
  get missingTotal(): number { return this.missing.size; }
  get unreadableTotal(): number { let sum = 0; for (const entry of this.unreadable.values()) sum += entry.count; return sum; }

  private static ordered(map: Map<string, Located>): Record<string, Located> {
    return Object.fromEntries([...map].sort((left, right) => right[1].count - left[1].count ||
      (left[0] < right[0] ? -1 : left[0] > right[0] ? 1 : 0)));
  }

  toJson(extra: Readonly<Record<string, unknown>>): Record<string, unknown> {
    const byKind = new Counter();
    for (const block of this.untranslated) byKind.bump(block.kind);
    return {
      importer: this.importer,
      ...extra,
      converted: this.converted.ordered(),
      approximated: ImportReport.ordered(this.approximations),
      untranslated: {total: this.untranslated.length, byKind: byKind.ordered(), blocks: this.untranslated},
      unsupported: ImportReport.ordered(this.unsupportedCommands),
      ignored: ImportReport.ordered(this.ignoredCommands),
      missingAssets: ImportReport.ordered(this.missing),
      assetsToConvert: Object.fromEntries([...this.unreadable].sort((left, right) => right[1].count - left[1].count)
        .map(([extension, entry]) => [extension, {...entry,
          note: `the Player cannot read ${extension} files; convert them (for example to .png or .ogg) under the same name and import again`}])),
      ...(this.renamed.size === 0 ? {} : {renamed: Object.fromEntries(this.renamed)}),
    };
  }
}
