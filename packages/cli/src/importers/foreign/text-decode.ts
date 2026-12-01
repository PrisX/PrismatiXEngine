/**
 * Script files of older engines come in whatever encoding their authors'
 * editors wrote: Shift_JIS (CP932) for most KiriKiri games, UTF-8 or UTF-16
 * with a byte order mark for newer ones. A byte order mark decides; else a
 * file that is valid UTF-8 is UTF-8; else UTF-16 is recognised by its NUL
 * bytes; anything else is read as Shift_JIS. An explicit encoding skips the
 * guess.
 */

export interface DecodedText {
  readonly text: string;
  /** The WHATWG name of the encoding used (`utf-8`, `shift_jis`, `utf-16le`, ...). */
  readonly encoding: string;
}

const aliases: Readonly<Record<string, string>> = {
  "sjis": "shift_jis", "shift-jis": "shift_jis", "cp932": "shift_jis", "ms932": "shift_jis",
  "windows-31j": "shift_jis", "utf8": "utf-8", "utf16": "utf-16le", "utf-16": "utf-16le",
  "utf16le": "utf-16le", "utf16be": "utf-16be", "eucjp": "euc-jp",
};

export class EncodingError extends Error {}

/** The decoder name for an author-given encoding, or an error naming it. */
export function encodingName(value: string): string {
  const lowered = value.trim().toLowerCase();
  const name = aliases[lowered] ?? lowered;
  try { return new TextDecoder(name).encoding; }
  catch { throw new EncodingError(`Unknown text encoding ${JSON.stringify(value)}; use utf-8, shift_jis, utf-16le or utf-16be`); }
}

function utf16Guess(bytes: Uint8Array): "utf-16le" | "utf-16be" | undefined {
  if (bytes.length < 4 || bytes.length % 2 !== 0) return undefined;
  let even = 0, odd = 0;
  const sample = Math.min(bytes.length, 4096);
  for (let index = 0; index < sample; index += 2) {
    if (bytes[index] === 0) even += 1;
    if (bytes[index + 1] === 0) odd += 1;
  }
  const pairs = sample / 2;
  if (odd > pairs * 0.3 && even < pairs * 0.05) return "utf-16le";
  if (even > pairs * 0.3 && odd < pairs * 0.05) return "utf-16be";
  return undefined;
}

export function decodeScript(bytes: Uint8Array, encoding?: string): DecodedText {
  const strip = (text: string) => text.charCodeAt(0) === 0xfeff ? text.slice(1) : text;
  if (encoding !== undefined && encoding !== "auto") {
    const name = encodingName(encoding);
    return {text: strip(new TextDecoder(name).decode(bytes)), encoding: name};
  }
  if (bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf)
    return {text: strip(new TextDecoder("utf-8").decode(bytes)), encoding: "utf-8"};
  if (bytes[0] === 0xff && bytes[1] === 0xfe)
    return {text: strip(new TextDecoder("utf-16le").decode(bytes)), encoding: "utf-16le"};
  if (bytes[0] === 0xfe && bytes[1] === 0xff)
    return {text: strip(new TextDecoder("utf-16be").decode(bytes)), encoding: "utf-16be"};
  const utf16 = utf16Guess(bytes);
  if (utf16 !== undefined) return {text: new TextDecoder(utf16).decode(bytes), encoding: utf16};
  try { return {text: new TextDecoder("utf-8", {fatal: true}).decode(bytes), encoding: "utf-8"}; }
  catch { return {text: new TextDecoder("shift_jis").decode(bytes), encoding: "shift_jis"}; }
}
