/**
 * Where an imported script's labels lead, as Story must lay them out (shared
 * by the Ren'Py and KAG importers). Story enters a subroutine only by
 * `[call]` and leaves it only by `[return]`; its lines run from its label to
 * its first `[return]` outside an `[if]`, loop or choice, and labels before
 * that are inside it. Ren'Py and KAG may jump into a label they also call,
 * jump out of a called label (its return then returns from the call) and
 * run on from one label into the next.
 *
 * A called label is a subroutine. A label one of those goes on to (by a jump
 * or by running into it) runs inside the same call. When it comes right
 * after that subroutine's labels in its file and nothing else goes to it, it
 * stays a plain label inside the subroutine: jumps between them are
 * `[jump]`s. Otherwise it is a subroutine too, and the converter writes a
 * jump to (or running into) it as `[call label]` `[return]` `[end]`: the
 * label runs, and its return then returns from wherever the jump was.
 */

export interface FlowLabel {
  readonly name: string;
  /** Every label a jump (or a choice) in its lines goes to. */
  readonly targets: ReadonlySet<string>;
  /** Targets of jumps that always run (not inside an [if] or option): a [call]-and-[return] there ends a subroutine's lines. */
  readonly topTargets: ReadonlySet<string>;
  /** A [return] that always runs: the subroutine's lines end in this label. */
  readonly closes: boolean;
  /** The label its lines run into, when they can. */
  readonly next?: string;
}

export interface SolvedFlow {
  /** Labels Story runs as subroutines (entered by `[call]`). */
  readonly subroutines: ReadonlySet<string>;
  /** Each label inside a subroutine's lines -> that subroutine (a subroutine maps to itself). Others are at the top level. */
  readonly regions: ReadonlyMap<string, string>;
}

/**
 * `order` lists each file's labels in file order; `entries` are the labels
 * that must be subroutines (called, with parameters, returning a value).
 */
export function solveFlow(order: readonly (readonly FlowLabel[])[], entries: ReadonlySet<string>): SolvedFlow {
  const infos = new Map<string, FlowLabel>();
  for (const labels of order) for (const info of labels) infos.set(info.name, info);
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
  return {subroutines, regions};
}

/**
 * Reads written Story lines on from a subroutine's label: whether a
 * `[return]` outside an `[if]`, loop or option has ended its lines. The
 * lines only grow, so each call reads on from where the last one stopped.
 */
export class RegionReader {
  private start = -1;
  private next = 0;
  private depth = 0;
  private done = false;

  ended(lines: readonly string[], start: number): boolean {
    if (start !== this.start) { this.start = start; this.next = start + 1; this.depth = 0; this.done = false; }
    for (; !this.done && this.next < lines.length; this.next += 1) {
      const line = lines[this.next]!;
      // Option bodies are indented; they run only when the option is picked.
      if (line.startsWith(" ") || line.startsWith(";")) continue;
      if (/^\[(?:if|while|for)\b/u.test(line)) this.depth += 1;
      else if (/^\[(?:endif|endwhile|endfor)\]/u.test(line)) this.depth = Math.max(0, this.depth - 1);
      else if (this.depth === 0 && /^\[return\b/u.test(line)) this.done = true;
    }
    return this.done;
  }
}

/** The last line that is not a comment, or undefined. */
export function lastStoryLine(lines: readonly string[]): string | undefined {
  for (let index = lines.length - 1; index >= 0; index -= 1) if (!lines[index]!.startsWith(";")) return lines[index];
  return undefined;
}

/** Whether the story cannot run on past this line. */
export function leaves(line: string | undefined): boolean {
  return line !== undefined && /^\[(?:jump|end|return)\b/u.test(line);
}
