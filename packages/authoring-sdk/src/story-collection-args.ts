// The value of [list.add], [list.remove], [table.set] and [table.add]: after
// the list (and the key), everything is one calculation, so
// `[list.add 所持品 a + 3]` adds a + 3 and `[list.add 所持品 max(1, 2)]` adds
// 2. Commas count only outside parentheses, brackets and quotes. Words left
// over after a complete calculation (`[list.add 所持品 "a" "b"]`) are an
// error whose hint writes one line per value.

import {parseStoryValueExpression} from "./story-expression.js";
import type {AuthoringDiagnostic, StoryArgument, StoryNode} from "./types.js";

/** `text` cut at the commas outside quotes and (), [] and {}. */
export function splitTopLevelCommas(text: string): string[] {
  const parts: string[] = [];
  let depth = 0;
  let quote = "";
  let start = 0;
  for (let index = 0; index < text.length; index += 1) {
    const character = text[index]!;
    if (quote !== "") {
      if (character === "\\") index += 1;
      else if (character === quote) quote = "";
    } else if (character === "\"" || character === "'") quote = character;
    else if ("([{".includes(character)) depth += 1;
    else if (")]}".includes(character)) depth = Math.max(0, depth - 1);
    else if (character === "," && depth === 0) {
      parts.push(text.slice(start, index));
      start = index + 1;
    }
  }
  parts.push(text.slice(start));
  return parts;
}

const parses = (words: readonly StoryArgument[]): boolean =>
  parseStoryValueExpression(words.map((word) => word.raw).join(" ")).error === undefined;

/**
 * The words `first` and `more` as one argument: `first` when it stands alone,
 * else a calculation spanning them all; "leftover" when the words do not make
 * one calculation but a shorter run of them does.
 */
export function calculationArgument(first: StoryArgument | undefined, more: readonly StoryArgument[]):
  StoryArgument | undefined | "leftover" {
  if (first === undefined || more.length === 0) return first;
  const words = [first, ...more];
  if (!parses(words) && words.some((_, end) => end > 0 && parses(words.slice(0, end)))) return "leftover";
  const raw = words.map((word) => word.raw).join(" ");
  return {raw, value: raw, span: {...first.span, end: more.at(-1)!.span.end}};
}

/**
 * The error for words left over after a list or table command's value: the
 * longest run of words that is one calculation is the value; a hint writes
 * the rest as lines of their own (a list) or leaves them out (a table).
 */
export function leftoverDiagnostic(node: StoryNode, name: string, rest: readonly StoryArgument[], keys: number,
  what: string): AuthoringDiagnostic {
  const values = rest.slice(keys);
  let end = values.length - 1;
  while (end > 1 && !parses(values.slice(0, end))) end -= 1;
  const used = values.slice(0, Math.max(1, end));
  const left = values.slice(used.length);
  const head = [name, ...rest.slice(0, keys).map((word) => word.raw)].join(" ");
  const line = (words: readonly StoryArgument[]) => `[${node.name} ${head} ${words.map((word) => word.raw).join(" ")}]`;
  const oneEach = node.name!.startsWith("list.") && left.every((word) => parses([word]));
  const leftText = left.map((word) => word.raw).join(" ");
  const span = left.length === 0 ? node.span : {...left[0]!.span, end: left.at(-1)!.span.end};
  return {
    code: "PXSTORY1310", severity: "error",
    message: `${node.name} takes one calculation as ${what}; ${leftText} is left over`,
    path: span.path, span,
    hint: oneEach ? [line(used), ...left.map((word) => line([word]))].join(" ")
      : `${line(used)}, or join the words into one calculation with an operator such as +`,
  };
}
