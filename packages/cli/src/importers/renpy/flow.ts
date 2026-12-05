import {solveFlow} from "../foreign/flow.js";
import {labelParameters, type LabelParameter} from "./labels.js";
import {readString, type RpyNode} from "./parser.js";

/**
 * Where Ren'Py's labels lead, read before converting: which ones Story must
 * run as subroutines (laid out by foreign/flow.ts solveFlow). A label that
 * is called, has parameters or returns a value is a subroutine; the labels
 * it goes on to run inside its call, so a hub that menus jump away from and
 * back to loops by `[jump]` without growing the call stack.
 */
export interface RenpyFlow {
  /** Labels Story runs as subroutines (entered by `[call]`). */
  readonly subroutines: ReadonlySet<string>;
  /** Each label inside a subroutine's lines -> that subroutine (a subroutine maps to itself). Others are at the top level. */
  readonly regions: ReadonlyMap<string, string>;
  /** Labels inside another label's block (`menu name:`, nested `label`) -> the top-level label holding them. */
  readonly inner: ReadonlyMap<string, string>;
  /** Each label's parameters, in order. */
  readonly parameters: ReadonlyMap<string, readonly LabelParameter[]>;
}

const name = "[\\p{ID_Continue}.]+";
const labelPattern = new RegExp(`^label\\s+(${name})\\s*(\\((.*)\\))?\\s*(?:hide\\s*)?:$`, "su");
const menuLabelPattern = new RegExp(`^menu\\s+(${name})\\s*(?:\\(.*\\))?\\s*:$`, "su");
const transferPattern = new RegExp(`^(jump|call)\\s+(${name})(?:\\s*\\(|\\s+from\\s|\\s*$)`, "u");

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
  const parameters = new Map<string, LabelParameter[]>();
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
        if (!parameters.has(label)) parameters.set(label, labelParameters(match[3]));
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
  const {subroutines, regions} = solveFlow(order, entries);
  return {subroutines, regions, inner, parameters};
}

