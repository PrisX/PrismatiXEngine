import type {RpyNode} from "./parser.js";

/**
 * Where Ren'Py's labels lead, read before converting: which ones Story must
 * run as subroutines. Story enters a subroutine only by `[call]` and leaves
 * it only by `[return]`, while Ren'Py may `jump` into a label it also
 * calls, `jump` out of a called label (its `return` then returns from the
 * call) and run on from one label into the next. A label is a subroutine
 * when something calls it, it has parameters or it returns a value, and so
 * is every label one of those goes on to by `jump` or by running into it.
 * The converter writes a jump to (or running into) such a label as
 * `[call label]` `[return]` `[end]`: the label runs, and its `return` then
 * returns from wherever the jump was, as in Ren'Py.
 */
export interface RenpyFlow {
  readonly subroutines: ReadonlySet<string>;
  /** Each label's parameter names as written, in order. */
  readonly parameters: ReadonlyMap<string, readonly string[]>;
}

const name = "[\\p{ID_Continue}.]+";
const labelPattern = new RegExp(`^label\\s+(${name})\\s*(\\((.*)\\))?\\s*(?:hide\\s*)?:$`, "su");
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

export function renpyFlow(files: readonly {readonly nodes: readonly RpyNode[]}[]): RenpyFlow {
  const parameters = new Map<string, string[]>();
  const jumps = new Map<string, Set<string>>();
  const next = new Map<string, string>();
  const subroutines = new Set<string>();
  for (const file of files) {
    let global = "";
    let previous: {readonly name: string; readonly falls: boolean} | undefined;
    for (const node of file.nodes) {
      const match = labelPattern.exec(node.text);
      if (match === null) continue;
      const label = match[1]!.startsWith(".") ? `${global}${match[1]}` : match[1]!;
      if (!match[1]!.includes(".")) global = match[1]!;
      if (previous?.falls === true) next.set(previous.name, label);
      if (match[3] !== undefined) {
        parameters.set(label, parameterNames(match[3]));
        subroutines.add(label);
      }
      const targets = new Set<string>();
      const walk = (nodes: readonly RpyNode[]): void => {
        for (const child of nodes) {
          const transfer = transferPattern.exec(child.text);
          if (transfer !== null) {
            const target = transfer[2]!.startsWith(".") ? `${global}${transfer[2]}` : transfer[2]!;
            if (transfer[1] === "call") subroutines.add(target);
            else if (target !== label) targets.add(target);
          }
          if (/^return\s+\S/u.test(child.text)) subroutines.add(label);
          walk(child.children);
        }
      };
      walk(node.children);
      jumps.set(label, targets);
      const last = node.children.at(-1)?.text ?? "";
      previous = {name: label, falls: !/^(?:jump|return)\b/u.test(last)};
    }
  }
  // What a subroutine goes on to is run as one too.
  const pending = [...subroutines];
  while (pending.length > 0) {
    const label = pending.pop()!;
    for (const target of [...jumps.get(label) ?? [], ...(next.has(label) ? [next.get(label)!] : [])])
      if (!subroutines.has(target) && jumps.has(target)) {
        subroutines.add(target);
        pending.push(target);
      }
  }
  return {subroutines, parameters};
}
