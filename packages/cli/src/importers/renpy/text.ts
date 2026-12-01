import {escapeText, storyColor} from "../foreign/prose.js";

/**
 * Ren'Py dialogue text in Story markup: `{b}`, `{i}`, `{color}`, `{size}`,
 * `{w=t}`, `{p=t}`, `{cps=*n}`, `{rb}`/`{rt}` and `【base｜reading】` ruby
 * become inline tags, `[name]` interpolation becomes `{name}`. A click wait
 * `{w}` is Story's `[w]`, `{p}` is `[w][br]` and `{nw}` is `[nw]`. Tags with
 * no Story equivalent are dropped (their text is kept) and noted.
 */
export interface RenpyText {
  readonly segments: readonly string[];
  /** [report key, note] of each approximation. */
  readonly notes: readonly (readonly [string, string])[];
}

const dropped = new Set(["plain", "alpha", "k", "outlinecolor", "font", "art", "image", "space",
  "vspace", "fast", "done", "clear", "noalt", "alt", "shader"]);

export function renpyText(value: string, options: {
  readonly variable: (expression: string) => string | undefined;
  readonly textSize: number;
}): RenpyText {
  const segments: string[] = [];
  const notes: [string, string][] = [];
  const note = (key: string, text: string) => { if (!notes.some((item) => item[0] === key)) notes.push([key, text]); };
  let current = "";
  let literal = "";
  let speed = 0;
  let ruby: {base: string; reading?: string; mode: "base" | "reading" | "between"} | undefined;
  const flush = () => {
    if (literal === "") return;
    const escaped = escapeText(literal);
    literal = "";
    if (ruby === undefined) current += escaped;
    else if (ruby.mode === "base") ruby.base += escaped;
    else if (ruby.mode === "reading") ruby.reading = (ruby.reading ?? "") + escaped;
  };
  const markup = (tag: string) => { flush(); current += tag; };
  const split = () => {
    flush();
    if (speed > 0) current += "[/speed]".repeat(speed);
    segments.push(current);
    current = "";
    speed = 0;
  };
  for (let index = 0; index < value.length; index += 1) {
    const character = value[index]!;
    if (character === "{" && value[index + 1] === "{") { literal += "{"; index += 1; continue; }
    if (character === "[" && value[index + 1] === "[") { literal += "["; index += 1; continue; }
    if (character === "\n") { markup("[br]"); continue; }
    if (character === "【") {
      const match = /^【([^【】｜|]+)[｜|]([^【】]+)】/u.exec(value.slice(index));
      if (match !== null) {
        markup(`[ruby=${escapeText(match[2]!)}]${escapeText(match[1]!)}[/ruby]`);
        index += match[0].length - 1;
        continue;
      }
    }
    if (character === "[") {
      const end = value.indexOf("]", index);
      if (end > index) {
        const expression = value.slice(index + 1, end).replace(/![a-z]+$/u, "").trim();
        const name = options.variable(expression);
        if (name !== undefined) markup(`{${name}}`);
        else { literal += value.slice(index, end + 1); note("text.interpolation", "an interpolated expression that is not a variable is shown as written"); }
        index = end;
        continue;
      }
    }
    if (character !== "{") { literal += character; continue; }
    const end = value.indexOf("}", index);
    if (end < 0) { literal += character; continue; }
    const tag = value.slice(index + 1, end);
    index = end;
    const closing = tag.startsWith("/");
    const [rawName, tagValue] = (closing ? tag.slice(1) : tag).split("=", 2) as [string, string | undefined];
    const name = rawName.trim().toLowerCase();
    if (name.startsWith("#")) continue;
    switch (name) {
      case "b": case "i": case "u": case "s": markup(`[${closing ? "/" : ""}${name}]`); continue;
      case "a": {
        // {a=https://...} is a Story [link]; {a=jump:label} and other
        // Ren'Py actions go to extensions as a named link.
        if (closing) { markup("[/link]"); continue; }
        const target = (tagValue ?? "").trim();
        if (!/^https?:\/\//u.test(target))
          note("text.a", "a {a=...} that is not a web address is a link only an extension handles (text.link)");
        markup(`[link=${target.replace(/[\s\]]/gu, "_") || "link"}]`);
        continue;
      }
      case "color": {
        if (closing) { markup("[/color]"); continue; }
        const color = tagValue === undefined ? undefined : storyColor(tagValue);
        if (color !== undefined) markup(`[color=${color}]`);
        else { note("text.color", "a colour Story cannot read was left out"); markup("[color=#FFFFFF]"); }
        continue;
      }
      case "size": {
        if (closing) { markup("[/size]"); continue; }
        const text = tagValue ?? "";
        let size: string | undefined;
        if (/^\d+$/u.test(text)) size = String(Math.min(400, Math.max(1, Number(text))));
        else if (/^\*[\d.]+$/u.test(text)) size = `${Math.min(400, Math.max(10, Math.round(Number(text.slice(1)) * 100)))}%`;
        else if (/^[+-]\d+$/u.test(text)) {
          size = `${Math.min(400, Math.max(10, Math.round((options.textSize + Number(text)) / options.textSize * 100)))}%`;
          note("text.relativeSize", `{size=+n} is a percentage of a ${options.textSize}px dialogue size`);
        }
        markup(size === undefined ? "[size=100%]" : `[size=${size}]`);
        continue;
      }
      case "w": case "p": {
        if (closing) continue;
        const seconds = tagValue === undefined ? undefined : Number(tagValue);
        if (seconds !== undefined && Number.isFinite(seconds)) {
          markup(`[w ${Math.min(60000, Math.round(seconds * 1000))}ms]`);
          if (name === "p") markup("[br]");
          continue;
        }
        // A click wait inside the line, which stays on screen.
        markup(name === "p" ? "[w][br]" : "[w]");
        continue;
      }
      case "nw": {
        if (!closing) markup("[nw]");
        continue;
      }
      case "cps": {
        if (closing) { if (speed > 0) { markup("[/speed]"); speed -= 1; } continue; }
        const factor = tagValue?.startsWith("*") ? Number(tagValue.slice(1)) : undefined;
        if (factor !== undefined && Number.isFinite(factor) && factor * 100 >= 10 && factor * 100 <= 1000) {
          markup(`[speed ${Math.round(factor * 100)}%]`);
          speed += 1;
        } else note("text.cps", "a fixed characters-per-second speed keeps the player's text speed");
        continue;
      }
      case "rb":
        flush();
        if (closing) { if (ruby !== undefined) ruby.mode = "between"; }
        else ruby = {base: "", mode: "base"};
        continue;
      case "rt":
        flush();
        if (!closing) { if (ruby === undefined) { note("text.ruby", "{rt} without {rb} is shown after its text"); ruby = {base: "", mode: "between"}; } ruby.mode = "reading"; continue; }
        if (ruby !== undefined) {
          const done = ruby;
          ruby = undefined;
          current += done.base === "" ? done.reading ?? "" : `[ruby=${done.reading ?? ""}]${done.base}[/ruby]`;
        }
        continue;
      default:
        if (dropped.has(name)) note(`text.${name}`, `the {${name}} text tag has no Story equivalent; its text is kept`);
        else note(`text.${name}`, `the {${name}} text tag is unknown; its text is kept`);
    }
  }
  if (ruby !== undefined) { flush(); current += ruby.base; ruby = undefined; }
  flush();
  if (speed > 0) current += "[/speed]".repeat(speed);
  segments.push(current);
  // Text split at a click wait loses the space around the wait.
  const trimmed = segments.length > 1 ? segments.map((segment) => segment.replace(/^ +| +$/gu, "")) : segments;
  return {segments: trimmed.filter((segment, index) => segment !== "" || index === 0), notes};
}
