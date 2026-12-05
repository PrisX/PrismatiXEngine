import {labelName} from "../foreign/project.js";
import type {ExpressionNode, Literal, VariableTable} from "../foreign/expression.js";
import type {ImportReport} from "../foreign/report.js";
import {pythonLiteral, splitArguments} from "./parser.js";

/**
 * What the Ren'Py importer learns about labels before it writes Story:
 * their parameters, the unique Story name of each definition, what each
 * label may give back through `_return`, and which game variables each
 * reads (Ren'Py keeps a called label's parameters visible to every label it
 * goes on to until the call returns; Story does not).
 */

const pyName = /^(\*{0,2})([\p{ID_Start}_][\p{ID_Continue}]*)\s*(?:=\s*(.+))?$/su;

/** One parameter of `label name(a, b=1, c=x + 1):`. */
export interface LabelParameter {
  /** As written (NFKC, as Python reads it). */
  readonly name: string;
  /** A literal default, written in the Story label line. */
  readonly literal?: Literal;
  /** Any other default: Ren'Py computes it when the label is entered, so each call that leaves it out passes it. */
  readonly expression?: string;
  /** `*args` / `**kwargs`: Story has no such parameter. */
  readonly star: boolean;
}

/** The parameters of a label's `(...)`, `/` and `*` markers left out. */
export function labelParameters(source: string): LabelParameter[] {
  const result: LabelParameter[] = [];
  for (const part of splitArguments(source)) {
    if (part === "/" || part === "*") continue;
    const match = pyName.exec(part);
    if (match === null) continue;
    const name = match[2]!.normalize("NFKC");
    const written = match[3]?.trim();
    const literal = written === undefined ? undefined : pythonLiteral(written);
    result.push({name, star: match[1] !== "",
      ...(written === undefined ? {} : literal === undefined ? {expression: written} : {literal})});
  }
  return result;
}

/** The kind of value a `return value` gives: text, true/false or a number; one `_return` variable each. */
type Family = "text" | "flag" | "number";

function family(type: string | undefined): Family | undefined {
  return type === "string" ? "text" : type === "boolean" ? "flag" : type === "integer" || type === "number" ? "number" : undefined;
}

/**
 * What the first reading pass learns, for the passes that write: Story is
 * typed, so a label returning text and one returning a number cannot share
 * `_return`. The kind most returns give keeps `_return`; each other kind
 * gets `_return_text`, `_return_flag` or `_return_number`, and a line that
 * reads `_return` after a call reads the one that label gives.
 */
export class RenpyFacts {
  /** label -> Ren'Py names it reads as game variables. */
  private readonly reads = new Map<string, Set<string>>();
  /** label -> labels it goes on to (jump, running into it). */
  private readonly jumps = new Map<string, Set<string>>();
  /** label -> labels it calls. */
  private readonly calls = new Map<string, Set<string>>();
  private readonly returns: {at: string; label: string; node: ExpressionNode}[] = [];
  private readonly variableAt = new Map<string, string>();
  private readonly byLabel = new Map<string, Set<string>>();
  private variables = new Set<string>(["_return"]);

  read(label: string | undefined, name: string): void { if (label !== undefined) add(this.reads, label, name); }
  jump(from: string | undefined, to: string): void { if (from !== undefined && from !== to) add(this.jumps, from, to); }
  call(from: string | undefined, to: string): void { if (from !== undefined) add(this.calls, from, to); }
  returned(label: string | undefined, at: string, node: ExpressionNode): void {
    if (label !== undefined) this.returns.push({at, label, node});
  }

  /** After the first pass, with its table: which `_return` variable each `return value` sets. */
  settle(table: VariableTable): void {
    table.freeze();
    const kinds = this.returns.map((item) => family(table.typeOfNode(item.node)));
    const counts = new Map<Family, number>();
    for (const kind of kinds) if (kind !== undefined) counts.set(kind, (counts.get(kind) ?? 0) + 1);
    let main: Family | undefined;
    for (const kind of kinds) if (kind !== undefined && (main === undefined || counts.get(kind)! > counts.get(main)!)) main = kind;
    for (const [index, item] of this.returns.entries()) {
      const kind = kinds[index];
      const variable = kind === undefined || kind === main ? "_return" : `_return_${kind}`;
      this.variableAt.set(item.at, variable);
      this.variables.add(variable);
      add(this.byLabel, item.label, variable);
    }
  }

  /** The variable a `return value` at this place sets. */
  returnVariable(at: string): string { return this.variableAt.get(at) ?? "_return"; }

  /** Whether the game's labels return more than one kind of value. */
  get mixedReturns(): boolean { return this.variables.size > 1; }

  /** The variables a call to `label` may leave its value in (the labels it jumps on to return from the same call). */
  results(label: string): Set<string> {
    const result = new Set<string>();
    for (const reached of reach(label, [this.jumps])) for (const variable of this.byLabel.get(reached) ?? []) result.add(variable);
    return result;
  }

  /** Of `names`, those that `label` or a label it goes on to or calls reads as game variables. */
  readsOf(label: string, names: ReadonlySet<string>): string[] {
    const found = new Set<string>();
    for (const reached of reach(label, [this.jumps, this.calls]))
      for (const name of this.reads.get(reached) ?? []) if (names.has(name)) found.add(name);
    return [...found].sort();
  }
}

function add(map: Map<string, Set<string>>, key: string, value: string): void {
  let set = map.get(key);
  if (set === undefined) map.set(key, set = new Set());
  set.add(value);
}

function reach(start: string, edges: readonly ReadonlyMap<string, ReadonlySet<string>>[]): Set<string> {
  const seen = new Set([start]);
  const pending = [start];
  while (pending.length > 0) {
    const label = pending.pop()!;
    for (const map of edges) for (const next of map.get(label) ?? [])
      if (!seen.has(next)) { seen.add(next); pending.push(next); }
  }
  return seen;
}

/** A label (or `menu name:`) definition, in file order. */
export interface LabelDefinition {
  readonly name: string;
  readonly scene: string;
  /** `script.rpy:12`. */
  readonly at: string;
}

/**
 * The Story label of every definition, unique in its scene. Ren'Py refuses
 * a label defined twice, and keeps labels apart that differ only in letter
 * width (`ｓｔａｒｔ２`, `start2`), which Story reads as one name. A
 * definition written as Story spells it keeps its name, the first one when
 * it is defined twice; each other gets `-2`, `-3`, ... (reported under
 * renamed).
 */
export function storyLabelNames(definitions: readonly LabelDefinition[], report: ImportReport): Map<string, string> {
  const byAt = new Map<string, string>();
  const seen = new Set<string>();
  const duplicate = definitions.map((definition) => { const twice = seen.has(definition.name); seen.add(definition.name); return twice; });
  const scenes = new Map<string, number[]>();
  for (const [index, definition] of definitions.entries()) {
    let list = scenes.get(definition.scene);
    if (list === undefined) scenes.set(definition.scene, list = []);
    list.push(index);
  }
  const keeps = (index: number) => labelName(definitions[index]!.name) === definitions[index]!.name ? 0 : 1;
  for (const indices of scenes.values()) {
    const names = new Set<string>();
    indices.sort((left, right) => Number(duplicate[left]) - Number(duplicate[right]) || keeps(left) - keeps(right) || left - right);
    for (const index of indices) {
      const definition = definitions[index]!;
      const base = labelName(definition.name);
      let story = base;
      for (let suffix = 2; names.has(story.normalize("NFKC")); suffix += 1) story = `${base}-${suffix}`;
      names.add(story.normalize("NFKC"));
      byAt.set(definition.at, story);
      if (story !== base) report.renamed.set(`${definition.at}*${definition.name}`, story);
      if (duplicate[index]) report.approximate("label.duplicate", "a label defined twice (Ren'Py stops with an error on this): jumps go " +
        "to the first; the other is reached only by running into it (renamed when in the same file; see renamed). Rename one of them", definition.at);
      else if (story !== base) report.approximate("label.sameStoryName", "labels whose names differ only in letter width or form " +
        "(ｓｔａｒｔ２ and start2) are one name in Story; each but the one written as Story spells it gets a name of its own (see renamed)",
      definition.at);
    }
  }
  return byAt;
}

/** Names read as one Story variable (`ＨＰ` and `HP`): reported once each, with where they are. */
export function reportSameVariable(spellings: ReadonlyMap<string, ReadonlyMap<string, string>>, report: ImportReport): void {
  for (const names of spellings.values()) {
    if (names.size < 2) continue;
    for (const at of names.values())
      report.approximate("variable.sameStoryName", "names that differ only in letter width or form (ＨＰ and HP) are one variable in " +
        "Story, as in Ren'Py's Python; Ren'Py's default/define lines and [ ] in text keep them apart, so check these lines", at);
  }
}
