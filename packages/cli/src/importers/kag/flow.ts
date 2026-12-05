import {solveFlow, type FlowLabel, type SolvedFlow} from "../foreign/flow.js";
import {labelName} from "../foreign/project.js";
import type {ImportReport} from "../foreign/report.js";
import {textAttribute, where, type KagAttribute, type KagMacro, type KagToken} from "./parser.js";

/** A scenario file as the converter reads it. */
export interface KagFile {
  /** Path below the data folder, with `/`. */
  readonly path: string;
  readonly scene: string;
  readonly tokens: readonly KagToken[];
}

/**
 * Every label of a file, mapped to unique Story labels. `\u0000start` names
 * the file's first label when nothing comes before it; `\u0001<line>` names
 * each further definition of a label defined twice (jumps go to the first,
 * as the map has it by name).
 */
export function kagLabels(file: KagFile, report: ImportReport): Map<string, string> {
  const labels = new Map<string, string>();
  const used = new Set<string>();
  const firstLabel = file.tokens.findIndex((item) => item.kind === "label");
  for (const [index, token] of file.tokens.entries()) {
    if (token.kind !== "label") continue;
    const again = labels.has(token.name);
    let name = labelName(token.name);
    for (let suffix = 2; used.has(name.toLowerCase()); suffix += 1) name = `${labelName(token.name)}-${suffix}`;
    used.add(name.toLowerCase());
    if (again) {
      labels.set(`\u0001${token.at.line}`, name);
      report.renamed.set(`${where(token.at)}*${token.name}`, name);
      report.approximate("label.duplicate", "a label defined twice: jumps go to the first; the other gets a name of its own " +
        "(see renamed) and is reached only by running into it. Rename one of them", where(token.at));
      continue;
    }
    labels.set(token.name, name);
    if (name !== token.name) report.renamed.set(`${file.path}*${token.name}`, name);
    if (index === firstLabel && !hasContent(file.tokens.slice(0, index))) labels.set("\u0000start", name);
  }
  return labels;
}

/** Whether tokens hold anything that runs (text or a tag). */
function hasContent(tokens: readonly KagToken[]): boolean {
  return tokens.some((item) => item.kind === "text" || item.kind === "speaker" || (item.kind === "tag" && item.name !== "iscript"));
}

/** The flow key of a label: `scene` NUL `KAG name`; the lines before a file's first label are `scene` NUL. */
export function flowKey(scene: string, label: string): string { return `${scene}\u0000${label}`; }

export interface KagFlow extends SolvedFlow {
  /** The flow key a jump, call or link goes to, or undefined when it goes nowhere the import knows. */
  resolve(from: KagFile, target: string | undefined, storage: string | undefined): string | undefined;
}

/**
 * Where KAG's labels lead (foreign/flow.ts): called labels are Story
 * subroutines, and the labels a called one goes on to run inside its call.
 * Jumps and links in macros count where the macros are used.
 */
export function kagFlow(files: readonly KagFile[], byName: ReadonlyMap<string, KagFile>,
  labels: ReadonlyMap<string, ReadonlyMap<string, string>>, macros: ReadonlyMap<string, KagMacro>): KagFlow {
  const resolve = (from: KagFile, target: string | undefined, storage: string | undefined): string | undefined => {
    let file = from;
    if (storage !== undefined && storage !== "") {
      const found = byName.get(storage.toLowerCase()) ?? byName.get(`${storage.toLowerCase()}.ks`);
      if (found === undefined) return undefined;
      file = found;
    }
    if (target !== undefined && target !== "") {
      const name = target.replace(/^\*/u, "");
      return labels.get(file.scene)?.has(name) === true ? flowKey(file.scene, name) : undefined;
    }
    // The start of a file: its first label, when nothing comes before it.
    const first = file.tokens.find((item) => item.kind === "label");
    return first !== undefined && labels.get(file.scene)?.get("\u0000start") !== undefined
      ? flowKey(file.scene, first.name) : flowKey(file.scene, "");
  };

  const order: FlowLabel[][] = [];
  const entries = new Set<string>();
  for (const file of files) {
    const infos: (FlowLabel & {targets: Set<string>; topTargets: Set<string>; closes: boolean; next?: string})[] = [];
    let current: (typeof infos)[number] | undefined;
    let ended = false;
    let depth = 0;
    const seen = new Set<string>();
    const start = (name: string) => {
      const info = {name, targets: new Set<string>(), topTargets: new Set<string>(), closes: false};
      if (current !== undefined && !ended) current.next = name;
      current = info;
      infos.push(info);
      ended = false;
      depth = 0;
    };
    const firstLabel = file.tokens.findIndex((item) => item.kind === "label");
    if (hasContent(firstLabel < 0 ? file.tokens : file.tokens.slice(0, firstLabel))) start(flowKey(file.scene, ""));
    const visit = (token: KagToken, nesting: number): void => {
      if (token.kind === "label") {
        // A label defined twice: the later one is reached only by running into it.
        if (seen.has(token.name)) return;
        seen.add(token.name);
        start(flowKey(file.scene, token.name));
        return;
      }
      if (token.kind !== "tag" || current === undefined) return;
      const value = (key: string) => textAttribute(token, key);
      const always = depth === 0 && value("cond") === undefined;
      const macro = macros.get(token.name);
      if (macro !== undefined) {
        if (nesting > 32) return;
        if (value("cond") !== undefined) depth += 1;
        for (const item of macro.body) visit(item.kind === "tag" ? {...item, attributes: substitute(item.attributes, token.attributes)} : item, nesting + 1);
        if (value("cond") !== undefined) depth -= 1;
        return;
      }
      const dynamic = token.attributes.some((item) => typeof item.value === "string" && item.value.startsWith("&") &&
        !["exp", "cond"].includes(item.name));
      switch (token.name) {
        case "if": case "ignore": depth += 1; return;
        case "endif": case "endignore": depth = Math.max(0, depth - 1); return;
        case "jump": {
          // A jump the import cannot follow ends the lines there (an [end]).
          const target = dynamic ? undefined : resolve(file, value("target"), value("storage"));
          // The start of a file without a label is never inside a call.
          if (target !== undefined && !target.endsWith("\u0000")) { current.targets.add(target); if (always) current.topTargets.add(target); }
          if (always) ended = true;
          return;
        }
        case "call": {
          const target = dynamic ? undefined : resolve(file, value("target"), value("storage"));
          if (target !== undefined && !target.endsWith("\u0000")) entries.add(target);
          return;
        }
        case "link": case "button": case "glink": {
          const target = dynamic ? undefined : resolve(file, value("target"), value("storage"));
          if (target !== undefined && !target.endsWith("\u0000")) current.targets.add(target);
          return;
        }
        case "return": if (always) { current.closes = true; ended = true; } return;
        case "s": if (always) ended = true; return;
      }
    };
    for (const token of file.tokens) visit(token, 0);
    order.push(infos);
  }
  return {...solveFlow(order, entries), resolve};
}

/** A macro body tag's attributes with the call's values put in (`%name|default`, `*`). */
function substitute(attributes: readonly KagAttribute[], call: readonly KagAttribute[]): KagAttribute[] {
  const values = new Map<string, string | true>();
  for (const item of call) if (item.name !== "*" && item.name !== "cond") values.set(item.name, item.value);
  const result: KagAttribute[] = [];
  for (const item of attributes) {
    if (item.name === "*") { for (const [name, value] of values) result.push({name, value}); continue; }
    if (typeof item.value === "string" && item.value.startsWith("%")) {
      const [key, fallback] = item.value.slice(1).split("|", 2) as [string, string | undefined];
      const given = values.get(key.toLowerCase());
      if (given !== undefined) result.push({name: item.name, value: given});
      else if (fallback !== undefined) result.push({name: item.name, value: fallback});
      continue;
    }
    result.push(item);
  }
  return result;
}
