/**
 * Inline dialogue markup: `[br]`, `[ruby=reading]base[/ruby]` and the style
 * tags `[font=path]`, `[size=N|N%]`, `[color=#RRGGBB(AA)]`, `[b]` and `[i]`,
 * each closed by its `[/name]`. The Player keeps the markup in dialogue,
 * backlog and saves; this checks it the way the Player will read it.
 * Reveal tags `[w 500ms]`, `[speed 50%]`...`[/speed]` and `[nowait]`...
 * `[/nowait]` only time the typewriter; the Player drops them from the text.
 */

import {builtinTextTags} from "./text-tags.js";
import type {ExtensionTextTag} from "./types.js";

export interface TextMarkupIssue {
  readonly code: string;
  readonly severity: "error" | "warning";
  readonly message: string;
}

export interface TextMarkupReport {
  readonly issues: readonly TextMarkupIssue[];
  /** `[font=...]` values, in authored order, for resource resolution. */
  readonly fonts: readonly string[];
}

const styleTags = new Set(["font", "size", "color", "b", "i", "u", "s", "link"]);
const valuedTags = new Set(["font", "size", "color", "link"]);

/** `N` logical pixels (1..400) or `N%` of the enclosing size (10..400). */
export function validTextSize(value: string): boolean {
  const match = /^(\d+(?:\.\d+)?)(%?)$/u.exec(value);
  if (match === null) return false;
  const amount = Number(match[1]);
  return match[2] === "%" ? amount >= 10 && amount <= 400 : amount >= 1 && amount <= 400;
}

/**
 * A `[link=...]` target: `tips:<entry>` opens a TIPS/glossary entry,
 * `action:<id>` runs a Player action, an `http(s)://` address opens in the
 * browser when the project allows it, and any other name is left to the
 * project's extensions (the `text.link` event).
 */
export function validTextLink(value: string): boolean {
  if (/^https?:\/\/\S+$/u.test(value)) return true;
  if (/^(?:tips|action):\S+$/u.test(value)) return true;
  return /^[^\s\[\]]+$/u.test(value);
}

export function validTextColor(value: string): boolean {
  return /^#(?:[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$/u.test(value);
}

/** Paired tags that must be closed on their line: an open one is a mistake, not a style to the end. */
const mustClose: Readonly<Record<string, string>> = {
  s: "[s] is not closed: to stop the story here use [end]; for strikethrough close it with [/s]",
  u: "[u] is not closed: close the underline with [/u]",
  link: "[link=...] is not closed: close the link text with [/link]",
};

/**
 * Checks the markup of one line of shown text. `choice` checks an option's
 * text, which takes style tags and inline [if] but no click waits or links.
 */
export function inspectTextMarkup(text: string, options: {
  readonly choice?: boolean;
  /** Text tags that move glyphs ([wave], extensions' textTags); default the engine's own. */
  readonly textTags?: readonly ExtensionTextTag[];
} = {}): TextMarkupReport {
  const issues: TextMarkupIssue[] = [];
  const textTags = new Map((options.textTags ?? builtinTextTags).map((tag) => [tag.name, tag]));
  const fonts: string[] = [];
  // [wait] waits for a click without text; a line of only [w] is that by another spelling.
  if (!options.choice && /^\[w\]$/u.test(text.trim()))
    issues.push({code: "PXSTORY1179", severity: "error",
      message: "A line holding only [w] shows nothing; [wait] waits for a click without text"});
  const open: string[] = [];
  const revealOpen: string[] = [];
  let inRuby = false;
  for (let index = text.indexOf("["); index >= 0; index = text.indexOf("[", index + 1)) {
    // `[[` is a bracket shown as text.
    if (text.startsWith("[[", index)) { index += 1; continue; }
    const close = text.indexOf("]", index);
    if (close < 0) break;
    const tag = text.slice(index + 1, close);
    // [if x]...[else]...[/if]: compileStory reads the conditions.
    if (/^if\s/u.test(tag) || tag === "else" || tag === "/if") continue;
    // Reveal tags: [w 500ms], [speed 50%]...[/speed], [nowait]...[/nowait].
    const reveal = revealTag(tag);
    if (options.choice && (reveal !== undefined || /^\/?link(?:=|$)/u.test(tag))) {
      issues.push({code: "PXSTORY1197", severity: "error",
        message: `[${tag}] does not work in a choice option's text: an option is shown whole and clicked`});
      continue;
    }
    if (reveal !== undefined) {
      if (tag === "extend") {
        // [extend] says the whole line goes on in the message on screen.
        if (index !== 0) issues.push({code: "PXSTORY1186", severity: "error",
          message: "[extend] goes at the start of the line it continues"});
        continue;
      }
      if (tag === "nw" && text.slice(close + 1).replace(/\[\/(?:b|i|size|color|font|speed|nowait)\]/gu, "").trim() !== "")
        issues.push({code: "PXSTORY1186", severity: "warning",
          message: "[nw] lets the story go on once the whole line is shown; write it at the end of the line"});
      if (reveal.error !== undefined) {
        issues.push({code: "PXSTORY1185", severity: "error", message: reveal.error});
      } else if (inRuby) {
        issues.push({code: "PXSTORY1184", severity: "warning",
          message: `[${tag}] inside a ruby base is shown as written; put it around [ruby]`});
      } else if (reveal.closes !== undefined) {
        const opened = revealOpen.lastIndexOf(reveal.closes);
        if (opened < 0) issues.push({code: "PXSTORY1182", severity: "warning",
          message: `[${tag}] closes no open [${reveal.closes}]`});
        else revealOpen.splice(opened, 1);
      } else if (reveal.opens !== undefined) revealOpen.push(reveal.opens);
      continue;
    }
    const closing = tag.startsWith("/");
    const equals = tag.indexOf("=");
    const name = (closing ? tag.slice(1) : equals < 0 ? tag : tag.slice(0, equals));
    const value = equals < 0 ? undefined : tag.slice(equals + 1);
    if (tag === "br") continue;
    // [wave], [wave amp=6] ... [/wave]: a text tag that moves its glyphs.
    const effectName = (closing ? tag.slice(1) : tag).split(/[ \t]/u, 1)[0]!;
    const effect = textTags.get(effectName);
    if (effect !== undefined && !effectName.includes("=")) {
      if (options.choice) {
        if (!closing) issues.push({code: "PXSTORY1197", severity: "error",
          message: `[${effectName}] does not work in a choice option's text: an option is shown whole and clicked`});
        continue;
      }
      if (closing) {
        const opened = open.lastIndexOf(effectName);
        if (tag.slice(1) !== effectName || opened < 0) issues.push({code: "PXSTORY1182", severity: "warning",
          message: `[${tag}] closes no open [${effectName}]`});
        else open.splice(opened, 1);
        continue;
      }
      const parameters = (effect.parameters ?? []).map((parameter) => parameter.name);
      for (const word of tag.slice(effectName.length).trim().split(/[ \t]+/u).filter((part) => part !== "")) {
        const match = /^([A-Za-z][A-Za-z0-9_]*)=(-?(?:\d+\.?\d*|\.\d+))$/u.exec(word);
        if (match === null || !parameters.includes(match[1]!))
          issues.push({code: "PXSTORY1214", severity: "error", message: match === null
            ? `[${effectName}] takes name=number, not ${word}`
            : `[${effectName}] has no parameter ${match[1]}${parameters.length === 0 ? "" : `; it takes ${parameters.join(", ")}`}`});
      }
      if (inRuby) {
        issues.push({code: "PXSTORY1184", severity: "warning",
          message: `[${effectName}] inside a ruby base is shown as written; put text tags around [ruby]`});
        continue;
      }
      open.push(effectName);
      continue;
    }
    if (name === "ruby" && !closing && value !== undefined) { inRuby = true; continue; }
    if (tag === "/ruby") { inRuby = false; continue; }
    if (!styleTags.has(name) || (closing && value !== undefined) ||
        (!closing && valuedTags.has(name) !== (value !== undefined))) {
      issues.push({code: "PXSTORY1180", severity: "warning",
        message: `[${tag}] is not a text tag; the Player hides it`});
      continue;
    }
    if (inRuby) {
      issues.push({code: "PXSTORY1184", severity: "warning",
        message: `[${tag}] inside a ruby base is shown as written; put style tags around [ruby]`});
      continue;
    }
    if (closing) {
      const opened = open.lastIndexOf(name);
      if (opened < 0) issues.push({code: "PXSTORY1182", severity: "warning",
        message: `[/${name}] closes no open [${name}]`});
      else open.splice(opened, 1);
      continue;
    }
    if (name === "size" && !validTextSize(value!))
      issues.push({code: "PXSTORY1181", severity: "error",
        message: `[size=${value}] must be 1-400 pixels or 10%-400%`});
    else if (name === "color" && !validTextColor(value!))
      issues.push({code: "PXSTORY1181", severity: "error",
        message: `[color=${value}] must be #RRGGBB or #RRGGBBAA`});
    else if (name === "font" && value!.trim() === "")
      issues.push({code: "PXSTORY1181", severity: "error", message: "[font=] needs a font file"});
    else if (name === "font") fonts.push(value!);
    else if (name === "link" && !validTextLink(value!))
      issues.push({code: "PXSTORY1187", severity: "error",
        message: `[link=${value}] needs a target: tips:<entry>, action:<player action>, an http(s) address or a name an extension handles`});
    open.push(name);
  }
  for (const name of new Set([...open, ...revealOpen]))
    issues.push(mustClose[name] !== undefined ? {code: "PXSTORY1189", severity: "error", message: mustClose[name]!}
      : {code: "PXSTORY1182", severity: "warning", message: `[${name}] is not closed; it lasts to the end of the line`});
  return {issues, fonts};
}

/** `[w 500ms]` (up to 60s), `[speed N%]` (10%-1000%), `[/speed]`, `[nowait]`, `[/nowait]`. */
function revealTag(tag: string): {readonly opens?: string; readonly closes?: string;
  readonly error?: string} | undefined {
  // [w] waits for a click there, [nw] goes on without one at the end of the
  // line, and a line opening with [extend] goes on in the message on screen.
  if (tag === "w" || tag === "nw" || tag === "extend") return {};
  if (tag === "nowait") return {opens: "nowait"};
  if (tag === "/nowait") return {closes: "nowait"};
  if (tag === "/speed") return {closes: "speed"};
  const wait = /^w (.*)$/u.exec(tag);
  if (wait !== null) {
    const match = /^(\d+(?:\.\d+)?)(ms|s)?$/u.exec(wait[1]!);
    const milliseconds = match === null ? NaN : Number(match[1]) * (match[2] === "s" ? 1000 : 1);
    return Number.isFinite(milliseconds) && milliseconds <= 60_000 ? {}
      : {error: `[${tag}] must pause 0-60s, for example [w 500ms]`};
  }
  const speed = /^speed (.*)$/u.exec(tag);
  if (speed !== null) {
    const match = /^(\d+(?:\.\d+)?)%$/u.exec(speed[1]!);
    return match !== null && Number(match[1]) >= 10 && Number(match[1]) <= 1000 ? {opens: "speed"}
      : {error: `[${tag}] must be a reveal speed of 10%-1000%, for example [speed 50%]`};
  }
  return undefined;
}
