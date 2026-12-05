import {readString, type RpyNode} from "./parser.js";

/**
 * Where Ren'Py's labels lead, read before converting: which ones Story must
 * run as subroutines. Story enters a subroutine only by `[call]` and leaves
 * it only by `[return]`; its lines run from its label to its first
 * `[return]` outside an `[if]`, loop or choice, and labels before that are
 * inside it. Ren'Py may `jump` into a label it also calls, `jump` out of a
 * called label (its `return` then returns from the call) and run on from one
 * label into the next.
 *
 * A label is called, has parameters or returns a value: it is a subroutine.
 * A label one of those goes on to (by `jump` or by running into it) runs
 * inside the same call. When it comes right after that subroutine's labels
 * in its file and nothing else goes to it, it stays a plain label inside the
 * subroutine: jumps between them are `[jump]`s, so a hub that menus jump
 * away from and back to loops without growing the call stack. Otherwise it
 * is a subroutine too, and the converter writes a jump to (or running into)
 * it as `[call label]` `[return]` `[end]`: the label runs, and its `return`
 * then returns from wherever the jump was, as in Ren'Py.
 */
export interface RenpyFlow {
  /** Labels Story runs as subroutines (entered by `[call]`). */
  readonly subroutines: ReadonlySet<string>;
  /** Each label inside a subroutine's lines -> that subroutine (a subroutine maps to itself). Others are at the top level. */
  readonly regions: ReadonlyMap<string, string>;
  /** Labels inside another label's block (`menu name:`, nested `label`) -> the top-level label holding them. */
  readonly inner: ReadonlyMap<string, string>;
  /** Each label's parameter names as written, in order. */
  readonly parameters: ReadonlyMap<string, readonly string[]>;
}

const name = "[\\p{ID_Continue}.]+";
const labelPattern = new RegExp(`^label\\s+(${name})\\s*(\\((.*)\\))?\\s*(?:hide\\s*)?:$`, "su");
const menuLabelPattern = new RegExp(`^menu\\s+(${name})\\s*(?:\\(.*\\))?\\s*:$`, "su");
const transferPattern = new RegExp(`^(jump|call)\\s+(${name})(?:\\s*\\(|\\s+from\\s|\\s*$)`, "u");

/** The parameter names of `a, b=1, c="x"` (top-level commas). */
function parameterNames(source: string): string[] {
  const names: string[] = [];
  let depth = 0;
  let quote = "";
  let current = "";
  for (const character of `${source},`) {
    if (quote !== "") { if (character === quote) quote = ""; current += character; continue; }
    if (character === "\"" || character === "'") quote = character;
    else if ("([{".includes(character)) depth += 1;
    else if (")]}".includes(character)) depth -= 1;
    else if (character === "," && depth === 0) {
      const parameter = /^\s*\**([\p{ID_Start}_][\p{ID_Continue}]*)/u.exec(current)?.[1];
      if (parameter !== undefined) names.push(parameter);
      current = "";
      continue;
    }
    current += character;
  }
  return names;
}

/** A menu's options: the `"caption" [if cond]:` items with a block. */
function menuOptions(menu: RpyNode): {readonly node: RpyNode; readonly conditional: boolean}[] {
  const options: {node: RpyNode; conditional: boolean}[] = [];
  for (const child of menu.children) {
    const caption = readString(child.text, 0);
    const rest = caption === undefined ? "" : child.text.slice(caption.end).trim();
    if (caption !== undefined && rest.endsWith(":")) options.push({node: child, conditional: /^(?:\(.*\)\s*)?if\s/su.test(rest)});
  }
  return options;
}

/**
 * Whether a block never runs on past its end: it jumps or returns, or holds
 * a menu every option of which leaves (one at least always shown: Ren'Py
 * skips a menu with no option to show), or an if/elif/else whose every
 * branch leaves.
 */
export function blockLeaves(nodes: readonly RpyNode[]): boolean {
  for (let index = 0; index < nodes.length; index += 1) {
    const node = nodes[index]!;
    if (/^(?:jump|return)\b/u.test(node.text)) return true;
    if (/^menu\b/u.test(node.text)) {
      const options = menuOptions(node);
      if (options.length > 0 && options.some((option) => !option.conditional) &&
          options.every((option) => blockLeaves(option.node.children))) return true;
      continue;
    }
    if (/^if\b/u.test(node.text)) {
      const chain = [node];
      while (/^(?:elif\b|else\s*:)/u.test(nodes[index + 1]?.text ?? "")) chain.push(nodes[++index]!);
      if (/^else\s*:/u.test(chain.at(-1)!.text) && chain.every((branch) => blockLeaves(branch.children))) return true;
    }
  }
  return false;
}

interface LabelInfo {
  readonly name: string;
  /** Jump targets anywhere in the block (labels inside a label count as that label). */
  readonly targets: Set<string>;
  /** Jump targets of the block's own statements: a [call]-and-[return] there ends a Story subroutine's lines. */
  readonly topTargets: Set<string>;
  /** A top-level `return` or a label inside: the Story subroutine's lines end in this block. */
  closes: boolean;
  falls: boolean;
  next?: string;
}

export function renpyFlow(files: readonly {readonly nodes: readonly RpyNode[]}[]): RenpyFlow {
  const parameters = new Map<string, string[]>();
  const inner = new Map<string, string>();
  const infos = new Map<string, LabelInfo>();
  const order: LabelInfo[][] = [];
  const entries = new Set<string>();
  // Jumps as written (resolved local names), before inner labels are known.
  const raw = new Map<LabelInfo, {readonly target: string; readonly top: boolean}[]>();
  for (const file of files) {
    let global = "";
    let previous: LabelInfo | undefined;
    const labels: LabelInfo[] = [];
    order.push(labels);
    for (const node of file.nodes) {
      const match = labelPattern.exec(node.text);
      if (match === null) continue;
      const label = match[1]!.startsWith(".") ? `${global}${match[1]}` : match[1]!;
      if (!match[1]!.includes(".")) global = match[1]!;
      if (match[3] !== undefined) {
        parameters.set(label, parameterNames(match[3]));
        entries.add(label);
      }
      const info: LabelInfo = {name: label, targets: new Set(), topTargets: new Set(),
        closes: node.children.some((child) => /^return\b/u.test(child.text)), falls: !blockLeaves(node.children)};
      const jumps: {target: string; top: boolean}[] = [];
      const walk = (nodes: readonly RpyNode[], top: boolean): void => {
        for (const child of nodes) {
          const nested = labelPattern.exec(child.text)?.[1];
          const menu = menuLabelPattern.exec(child.text)?.[1];
          if (nested !== undefined) {
            const full = nested.startsWith(".") ? `${global}${nested}` : nested;
            if (!nested.includes(".")) global = nested;
            if (!inner.has(full) && !infos.has(full)) inner.set(full, label);
            info.closes = true;
          } else if (menu !== undefined) {
            const full = menu.startsWith(".") ? `${global}${menu}` : menu;
            if (!inner.has(full)) inner.set(full, label);
          }
          const transfer = transferPattern.exec(child.text);
          if (transfer !== null) {
            const target = transfer[2]!.startsWith(".") ? `${global}${transfer[2]}` : transfer[2]!;
            if (transfer[1] === "call") entries.add(target);
            else jumps.push({target, top});
          }
          if (/^return\s+\S/u.test(child.text)) entries.add(label);
          walk(child.children, false);
        }
      };
      walk(node.children, true);
      if (previous?.falls === true) previous.next = label;
      previous = info;
      // A label defined twice: jumps go to the first (as the index has it).
      if (infos.has(label)) continue;
      infos.set(label, info);
      labels.push(info);
      raw.set(info, jumps);
    }
  }
  const holder = (target: string): string => inner.get(target) ?? target;
  for (const [info, jumps] of raw) for (const jump of jumps) {
    const target = holder(jump.target);
    if (target === info.name) continue;
    info.targets.add(target);
    if (jump.top) info.topTargets.add(target);
  }

  // Every label a subroutine goes on to runs inside a call.
  const inCall = new Set([...entries].filter((label) => infos.has(label)));
  const pending = [...inCall];
  while (pending.length > 0) {
    const info = infos.get(pending.pop()!)!;
    for (const target of [...info.targets, ...info.next === undefined ? [] : [info.next]])
      if (!inCall.has(target) && infos.has(target)) {
        inCall.add(target);
        pending.push(target);
      }
  }
  // Who goes to each label: by jump, or by running into it.
  const comers = new Map<string, Set<string>>();
  for (const info of infos.values())
    for (const target of [...info.targets, ...info.next === undefined ? [] : [info.next]]) {
      let set = comers.get(target);
      if (set === undefined) comers.set(target, set = new Set());
      set.add(info.name);
    }

  // Lay the labels out as Story will: a subroutine's lines go on through
  // the labels after it until a [return] ends them. A label inside a call
  // stays plain when it lies within the lines of the one subroutine every
  // jump to it comes from; otherwise it becomes a subroutine of its own.
  const subroutines = new Set(entries);
  let regions = new Map<string, string>();
  // Subroutines only grow, so this settles.
  for (let before = -1; subroutines.size !== before;) {
    before = subroutines.size;
    regions = new Map();
    for (const labels of order) {
      let region: string | undefined;
      let open = false;
      for (const info of labels) {
        if (subroutines.has(info.name)) region = info.name;
        else if (!inCall.has(info.name)) region = undefined;
        else if (region === undefined || !open) { subroutines.add(info.name); region = info.name; }
        if (region !== undefined) regions.set(info.name, region);
        open = region !== undefined && !info.closes &&
          [...info.topTargets].every((target) => target === region || !subroutines.has(target));
      }
    }
    for (const [label, region] of regions) {
      if (label === region) continue;
      if ([...comers.get(label) ?? []].some((from) => regions.get(from) !== region)) subroutines.add(label);
    }
  }
  return {subroutines, regions, inner, parameters};
}
