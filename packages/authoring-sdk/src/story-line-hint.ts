// A hint that shows a corrected Story line rewrites only what is wrong: every
// other argument stays as the author wrote it, in its place. Hints build such
// lines here so none drops `x=5` or `duration=1s` on the way.
//
// Browser-safe: no Node.js imports.
import type {StoryArgument} from "./types.js";

export interface StoryLineEdit {
  /** Named arguments to give these values: changed in place where the line
   * writes them, added at the end otherwise. */
  readonly set?: Readonly<Record<string, string>>;
  /** Named arguments to add just before the first of `before` the line
   * writes (at the end when it writes none). */
  readonly insert?: readonly {readonly name: string; readonly value: string;
    readonly before?: readonly string[]}[];
  /** Named arguments to write under another name, in place. */
  readonly rename?: Readonly<Record<string, string>>;
  /** Arguments to leave out: names, or `$0`, `$1`... for unnamed words. */
  readonly drop?: readonly string[];
  /** Unnamed words to change, by `$0`, `$1`... */
  readonly replace?: Readonly<Record<string, string>>;
  /** Unnamed words to add after the line's last unnamed word. */
  readonly append?: readonly string[];
}

interface Word {
  readonly key: string;
  readonly name?: string;
  readonly text: string;
}

/** A value as a Story line writes it: quoted when it would not read as one word. */
export function storyWordText(value: string): string {
  return value === "" || /[\s\]"=]/u.test(value) ? JSON.stringify(value) : value;
}

/** `[command args...]` with `edit` applied and every other argument kept as written. */
export function storyLineWith(command: string, args: readonly StoryArgument[] | undefined,
  edit: StoryLineEdit = {}): string {
  let positional = 0;
  let words: Word[] = (args ?? []).map((argument) => argument.name === undefined
    ? {key: `$${positional++}`, text: argument.raw}
    : {key: argument.name, name: argument.name, text: argument.raw});
  const drop = new Set(edit.drop ?? []);
  words = words.filter((word) => !drop.has(word.key));
  words = words.map((word) => {
    if (word.name !== undefined && edit.rename !== undefined && Object.hasOwn(edit.rename, word.name))
      return {...word, key: edit.rename[word.name]!, name: edit.rename[word.name]!};
    return word;
  }).map((word) => {
    if (word.name !== undefined && edit.set !== undefined && Object.hasOwn(edit.set, word.name))
      return {...word, text: storyWordText(edit.set[word.name]!)};
    if (word.name === undefined && edit.replace !== undefined && Object.hasOwn(edit.replace, word.key))
      return {...word, text: storyWordText(edit.replace[word.key]!)};
    return word;
  });
  for (const added of edit.insert ?? []) {
    if (words.some((word) => word.name === added.name)) continue;
    const at = words.findIndex((word) => word.name !== undefined && (added.before ?? []).includes(word.name));
    const word = {key: added.name, name: added.name, text: storyWordText(added.value)};
    if (at < 0) words.push(word);
    else words.splice(at, 0, word);
  }
  for (const [name, value] of Object.entries(edit.set ?? {}))
    if (!words.some((word) => word.name === name))
      words.push({key: name, name, text: storyWordText(value)});
  if (edit.append !== undefined && edit.append.length > 0) {
    let last = -1;
    words.forEach((word, index) => { if (word.name === undefined) last = index; });
    words.splice(last + 1, 0, ...edit.append.map((text, index) =>
      ({key: `+${index}`, text: storyWordText(text)})));
  }
  const body = words.map((word) => word.name === undefined ? word.text : `${word.name}=${word.text}`);
  return `[${[command, ...body].join(" ")}]`;
}
