// Names a Story author chooses: labels, variables, macros and their
// parameters, character and expression aliases, and scene ids.
//
// A name is written in any language. It is read in Unicode normalisation
// form KC (NFKC), as Python and so Ren'Py read identifiers: `が` typed as one
// character or as `か` plus a combining mark, full-width `ＨＰ` and `HP`,
// half-width `ｶﾈ` and `カネ`, and the ligature `ﬁ` and `fi` are the same name.
// After NFKC a name:
// - starts with a letter of any script (Unicode ID_Start) or `_`; a label,
//   scene id or alias may also start with an ASCII digit (`*1章`), a variable
//   may not (a calculation would read `2nd` as a number);
// - goes on with letters, marks and digits (Unicode ID_Continue, which
//   includes `_`); labels, scene ids and character or expression aliases,
//   which never appear in a calculation, may also use `.` and `-`;
// - holds no invisible character (zero-width joiners, variation selectors,
//   soft hyphens, direction marks and other default-ignorable code points),
//   so two names that look the same are the same name;
// - holds no spaces (U+0020, U+3000) and no punctuation other than `_`
//   (and `.`/`-` where allowed above): `、。「」・` are text, not name characters;
// - is at most 256 UTF-16 code units long.
// A variable, parameter, [local], loop variable or macro parameter (a name a
// calculation reads) has no `.` or `-`: `hp-1` is hp minus 1.
//
// Browser-safe: no Node.js imports, so editors can use it in a webview.

/** Regular-expression source of one name, without anchors (for larger patterns). */
export const storyNameSource = "[\\p{ID_Start}0-9_][\\p{ID_Continue}.\\-]*";
/** A variable or parameter name, as an expression reads it: no leading digit, no `.` or `-`. */
export const storyExpressionNameSource = "[\\p{ID_Start}_][\\p{ID_Continue}]*";
/** A `%parameter` or `{name}` inside text: no `.` or `-`, which end the name there. */
export const storyWordSource = "[\\p{ID_Start}_][\\p{ID_Continue}]*";

const namePattern = new RegExp(`^${storyNameSource}$`, "u");
const variablePattern = new RegExp(`^${storyExpressionNameSource}$`, "u");
const maximumNameLength = 256;

/**
 * Default-ignorable and invisible code points (Unicode
 * Default_Ignorable_Code_Point plus the invisible fillers and direction
 * marks): a name holding one looks like another name.
 */
const invisiblePattern = /[­͏؜ᅟᅠ឴឵᠋-᠏​-‏‪-‮⁠-⁯ㅤ︀-️﻿ﾠ￰-￸\u{1BCA0}-\u{1BCA3}\u{1D173}-\u{1D17A}\u{E0000}-\u{E0FFF}]/u;

/** The name as the compiler reads it: NFKC. ASCII names are returned unchanged. */
export function normalizeStoryName(value: string): string {
  // ASCII is already NFKC; skip the work for the common case.
  return /^[\x00-\x7f]*$/u.test(value) ? value : value.normalize("NFKC");
}

/** Where an invisible character sits in `value` (0-based UTF-16 index and code point), if any. */
export function storyNameInvisibleCharacter(value: string):
  {readonly index: number; readonly codePoint: string} | undefined {
  const match = invisiblePattern.exec(value);
  if (match === null) return undefined;
  return {index: match.index,
    codePoint: `U+${match[0].codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")}`};
}

/** `value` without its invisible characters: the name it looks like. */
export function visibleStoryName(value: string): string {
  return value.replace(new RegExp(invisiblePattern.source, "gu"), "");
}

/** Whether `value` (after NFKC) is a valid Story name (label, scene id, alias). */
export function isStoryName(value: string): boolean {
  const name = normalizeStoryName(value);
  return name.length > 0 && name.length <= maximumNameLength && namePattern.test(name) &&
    !invisiblePattern.test(name);
}

/** Whether `value` (after NFKC) is a valid variable or parameter name: a Story name without `.` and `-`. */
export function isStoryVariableName(value: string): boolean {
  const name = normalizeStoryName(value);
  return name.length > 0 && name.length <= maximumNameLength && variablePattern.test(name) &&
    !invisiblePattern.test(name);
}

/** The NFKC name, or undefined when `value` is not a valid Story name. */
export function storyName(value: string): string | undefined {
  const name = normalizeStoryName(value);
  return isStoryName(name) ? name : undefined;
}

/**
 * A short fix for a name that is not valid, for a diagnostic's `hint`; a
 * valid name gives undefined. `variable` asks for a variable or parameter
 * name (no `.` or `-`).
 */
export function storyNameHint(value: string, variable = false): string | undefined {
  const name = normalizeStoryName(value);
  if (variable ? isStoryVariableName(name) : isStoryName(name)) return undefined;
  if (name.length === 0) return "Write a name after it";
  if (name.length > maximumNameLength) return `Use a name of at most ${maximumNameLength} characters`;
  const invisible = storyNameInvisibleCharacter(name);
  if (invisible !== undefined) {
    const visible = visibleStoryName(name);
    return `The name holds an invisible character (${invisible.codePoint}) after "${
      name.slice(0, invisible.index)}"; retype it as ${visible || "a visible name"}`;
  }
  if (/[\s　]/u.test(name)) {
    const joined = name.trim().replace(/[\s　]+/gu, "_");
    return `Names have no spaces; join the words with _ (${joined})`;
  }
  if (variable && /[.-]/u.test(name)) {
    const joined = name.replace(/[.-]+/gu, "_").replace(/^_+(?=[0-9])/u, "_");
    return `A variable name has no - or . (a calculation reads hp-1 as hp minus 1); write ${joined}`;
  }
  if (variable && /^[0-9]/u.test(name)) return `Start the name with a letter or _ (_${name})`;
  if (/^[.-]/u.test(name)) return "Start the name with a letter, a digit or _";
  return variable ? "Variable names use letters and digits of any language and _; other signs belong in text"
    : "Names use letters and digits of any language, _, - and .; other signs belong in text";
}

// Letters of other scripts that look like Latin letters (a part of Unicode
// confusables.txt, the common Cyrillic and Greek ones). Two names whose
// skeletons match but whose code points differ are easy to mix up.
const confusables: Readonly<Record<string, string>> = {
  "а": "a", "в": "B", "е": "e", "к": "k", "м": "M", "н": "H", "о": "o", "р": "p", "с": "c", "т": "T",
  "у": "y", "х": "x", "і": "i", "ј": "j", "ѕ": "s", "ԁ": "d", "ԛ": "q", "ԝ": "w", "ӏ": "l", "һ": "h",
  "А": "A", "В": "B", "Е": "E", "К": "K", "М": "M", "Н": "H", "О": "O", "Р": "P", "С": "C", "Т": "T",
  "У": "Y", "Х": "X", "І": "I", "Ј": "J", "Ѕ": "S", "Ү": "Y", "Ԁ": "D",
  "α": "a", "ο": "o", "ρ": "p", "ν": "v", "τ": "t", "ι": "i", "κ": "k", "χ": "x", "υ": "u",
  "Α": "A", "Β": "B", "Ε": "E", "Ζ": "Z", "Η": "H", "Ι": "I", "Κ": "K", "Μ": "M", "Ν": "N",
  "Ο": "O", "Ρ": "P", "Τ": "T", "Υ": "Y", "Χ": "X",
  "ー": "ー", "一": "ー",
};

/** The confusable skeleton of a (normalized) name: look-alike letters mapped to one form. */
export function storyNameSkeleton(name: string): string {
  if (/^[\x00-\x7f]*$/u.test(name)) return name;
  let out = "";
  for (const character of normalizeStoryName(name)) out += confusables[character] ?? character;
  return out;
}

/**
 * Pairs of names that look alike but are different names (same skeleton,
 * different code points), for a warning naming both places.
 */
export function confusableStoryNames<T extends {readonly name: string}>(entries: readonly T[]):
  readonly (readonly [T, T])[] {
  const bySkeleton = new Map<string, T>();
  const pairs: [T, T][] = [];
  for (const entry of entries) {
    const skeleton = storyNameSkeleton(entry.name);
    const earlier = bySkeleton.get(skeleton);
    if (earlier === undefined) bySkeleton.set(skeleton, entry);
    else if (earlier.name !== entry.name) pairs.push([earlier, entry]);
  }
  return pairs;
}
