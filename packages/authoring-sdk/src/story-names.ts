// Names a Story author chooses: labels, variables, macros and their
// parameters, character and expression aliases, and scene ids.
//
// A name is written in any language. It is read in Unicode normalisation
// form C (NFC), so `が` typed as one character or as `か` plus a combining
// mark is the same name, and:
// - starts with a letter of any script (Unicode ID_Start), an ASCII digit or `_`;
// - goes on with letters, marks and digits (Unicode ID_Continue, which
//   includes `_`), `.` and `-`;
// - holds no full-width ASCII forms (`ＡＢＣ１２３`, U+FF01-FF5E): write those
//   half-width so `ａ` and `a` cannot name two different things;
// - holds no spaces (U+0020, U+3000) and no punctuation other than `_ . -`
//   (`、。「」・` and full-width brackets are text, not name characters);
// - is at most 256 UTF-16 code units long.
// Every ASCII name that was valid before (`[A-Za-z0-9][A-Za-z0-9._-]*`) is
// still valid and unchanged, so existing Stories compile to the same IR.
//
// Browser-safe: no Node.js imports, so editors can use it in a webview.

/** Regular-expression source of one name, without anchors (for larger patterns). */
export const storyNameSource = "[\\p{ID_Start}0-9_][\\p{ID_Continue}.\\-]*";
/** A name that an expression can read: no leading digit (that is a number). */
export const storyExpressionNameSource = "[\\p{ID_Start}_][\\p{ID_Continue}.\\-]*";
/** A `%parameter` or `{name}` inside text: no `.` or `-`, which end the name there. */
export const storyWordSource = "[\\p{ID_Start}_][\\p{ID_Continue}]*";

const namePattern = new RegExp(`^${storyNameSource}$`, "u");
const fullwidthAscii = /[！-～]/u;
const maximumNameLength = 256;

/** The name as the compiler reads it: NFC. ASCII names are returned unchanged. */
export function normalizeStoryName(value: string): string {
  // ASCII is already NFC; skip the work for the common case.
  return /^[\x00-\x7f]*$/u.test(value) ? value : value.normalize("NFC");
}

/** Whether `value` (after NFC) is a valid Story name. */
export function isStoryName(value: string): boolean {
  const name = normalizeStoryName(value);
  return name.length > 0 && name.length <= maximumNameLength && namePattern.test(name) &&
    !fullwidthAscii.test(name);
}

/** The NFC name, or undefined when `value` is not a valid Story name. */
export function storyName(value: string): string | undefined {
  const name = normalizeStoryName(value);
  return isStoryName(name) ? name : undefined;
}

/**
 * A short fix for a name that is not valid, for a diagnostic's `hint`; a
 * valid name gives undefined.
 */
export function storyNameHint(value: string): string | undefined {
  const name = normalizeStoryName(value);
  if (isStoryName(name)) return undefined;
  if (name.length === 0) return "Write a name after it";
  if (name.length > maximumNameLength) return `Use a name of at most ${maximumNameLength} characters`;
  if (/[\s　]/u.test(name)) {
    const joined = name.trim().replace(/[\s　]+/gu, "_");
    return `Names have no spaces; join the words with _ (${joined})`;
  }
  if (fullwidthAscii.test(name)) {
    const half = name.replace(/[！-～]/gu, (character) =>
      String.fromCharCode(character.charCodeAt(0) - 0xfee0));
    return `Write full-width letters, digits and signs half-width (${half})`;
  }
  if (/^[.-]/u.test(name)) return "Start the name with a letter, a digit or _";
  return "Names use letters and digits of any language, _, - and .; other signs belong in text";
}
