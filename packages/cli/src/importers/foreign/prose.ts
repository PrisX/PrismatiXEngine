/**
 * Story spellings of what another engine shows as text: escaped prose,
 * speaker lines and the long `[say]`/`[narrate]` forms for text the short
 * line syntax would trim or misread.
 */

import {escapeStoryOptionText} from "@prisx/prismatix-authoring-sdk";

/** Literal text: brackets would start tags and `{name}` would show a variable. */
export function escapeText(text: string): string {
  // Story writes `[[` and `{{` for a bracket or brace shown as text.
  return text.replace(/\[/gu, "[[").replace(/\{/gu, "{{")
    .replace(/[\r\n]+/gu, " ");
}

/** Text the trimming line syntax would change: edge whitespace (U+3000 included) or a trailing backslash. */
function needsLongForm(text: string): boolean {
  return text.length === 0 || /^\s|\s$/u.test(text) || text.endsWith("\\");
}

const bareName = /^[^\s"\[\]=@;*「『（(“]+$/u;
const identifier = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;

export type Speaker =
  /** A registered character: `alias` resolves it, `name` is shown. */
  | {readonly alias: string; readonly name: string}
  /** A name with no character: a plain label. */
  | {readonly label: string};

/** One advance of text, as a Story line. `text` is already Story markup. */
export function textLine(speaker: Speaker | undefined, text: string): string {
  if (speaker === undefined) {
    if (needsLongForm(text)) return `[narrate text=${JSON.stringify(text)}]`;
    // A leading `*`, `;` or `@` would make the line a label, comment or
    // speaker; `- ` is written `-- ` (an option inside a choice otherwise).
    return escapeStoryOptionText(text.replace(/^[*;@]/u, (first) => ({"*": "＊", ";": "；", "@": "＠"})[first]!));
  }
  if ("label" in speaker) {
    if (needsLongForm(text)) return `[say speaker=${JSON.stringify(speaker.label)} text=${JSON.stringify(text)}]`;
    return `@${JSON.stringify(speaker.label)} ${text}`;
  }
  if (needsLongForm(text))
    return `[say speaker=${JSON.stringify(speaker.name)} text=${JSON.stringify(text)} character=${speaker.alias}]`;
  // The display name reads best; an identifier would be taken for an alias.
  const name = bareName.test(speaker.name) && !identifier.test(speaker.name) ? speaker.name : speaker.alias;
  return `@${name} ${text}`;
}

/** A Story command argument value, quoted when the tokenizer needs it. */
export function token(value: string): string {
  return /^[^\s\u001c-\u001f\u0085[\]{}"'=]+$/u.test(value) ? value : JSON.stringify(value);
}

/** `[color=#RRGGBB]` from CSS-like `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa` or `0xRRGGBB`. */
export function storyColor(value: string): string | undefined {
  let hex = value.trim().replace(/^(?:#|0x)/iu, "");
  if (!/^[0-9a-f]+$/iu.test(hex)) return undefined;
  if (hex.length === 3 || hex.length === 4) hex = Array.from(hex, (digit) => digit + digit).join("");
  if (hex.length !== 6 && hex.length !== 8) return undefined;
  return `#${hex.toUpperCase()}`;
}
