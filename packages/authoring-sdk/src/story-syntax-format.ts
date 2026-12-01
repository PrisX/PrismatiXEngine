// The canonical layout of a Story source. Indentation means nothing to the
// language (an option's body is the lines up to the next option or
// [endchoice]); formatStory writes it so the structure shows: the lines of
// an option's body two spaces deeper than the option, everything else at its
// choice's depth (none outside a choice). Nothing but leading whitespace
// changes: no reflow, comments, blank lines, line endings and a BOM are kept,
// and a whitespace-only line becomes empty. Save identities, the sidecar and
// the compiled program do not depend on leading whitespace, so formatting
// never changes them. Browser-safe, like the rest of the Story syntax.

import {parseStoryCst, splitStoryLines, type StoryBlock} from "./story-syntax-parse.js";

/** One indentation step: two half-width spaces. */
export const storyIndentUnit = "  ";

/** What a line is to the layout. */
type LineRole = "option" | "choice" | "endchoice" | "line";

interface LineLayout {
  /** The canonical indentation, or undefined to leave the line as written (raw macro and credits lines, an unclosed choice). */
  readonly indentation: string | undefined;
  readonly role: LineRole;
}

function layoutBlocks(blocks: readonly StoryBlock[], depth: number, out: LineLayout[]): void {
  const at = (level: number): string => storyIndentUnit.repeat(level);
  for (const block of blocks) {
    switch (block.kind) {
      case "choice": {
        out.push({indentation: at(depth), role: "choice"});
        if (!block.closed) {
          // Everything after an unclosed [choice] would read as its body:
          // leave those lines as written until the block is closed.
          for (let line = 1; line < block.lines.length; line += 1) out.push({indentation: undefined, role: "line"});
          break;
        }
        for (const item of block.items) {
          out.push({indentation: at(depth), role: item.option !== undefined || item.body !== undefined ? "option" : "line"});
          if (item.body !== undefined) layoutBlocks(item.body, depth + 1, out);
        }
        out.push({indentation: at(depth), role: "endchoice"});
        break;
      }
      case "macro":
      case "credits":
        // The header and closer take the depth; the raw lines between are the block's own text.
        out.push({indentation: at(depth), role: "line"});
        for (let line = 1; line < block.lines.length - (block.closed ? 1 : 0); line += 1)
          out.push({indentation: undefined, role: "line"});
        if (block.closed) out.push({indentation: at(depth), role: "line"});
        break;
      default:
        for (let line = 0; line < block.lines.length; line += 1) out.push({indentation: at(depth), role: "line"});
    }
  }
}

function layoutOf(source: string): {lines: string[]; layout: LineLayout[]; ends: string[]; bom: boolean} {
  const document = parseStoryCst(source);
  const layout: LineLayout[] = [];
  layoutBlocks(document.blocks, 0, layout);
  const {lines, ends, bom} = splitStoryLines(source);
  return {lines, layout, ends, bom};
}

/**
 * The source with its canonical indentation. Idempotent, and safe on a
 * source with mistakes: every character but leading whitespace is kept, and
 * the lines after an unclosed `[choice]` are left as they are.
 */
export function formatStory(source: string): string {
  const {lines, layout, ends, bom} = layoutOf(source);
  let text = bom ? "﻿" : "";
  for (let index = 0; index < lines.length; index += 1) {
    const line = lines[index]!;
    const indentation = layout[index]?.indentation;
    const body = line.replace(/^[ \t　]+/u, "");
    text += (body.length === 0 || body === "\r" ? body : indentation === undefined ? line : indentation + body) + ends[index]!;
  }
  return text;
}

/** Whether a source is already in its canonical layout (`prismatix format --check`). */
export function isStoryFormatted(source: string): boolean {
  return formatStory(source) === source;
}

/**
 * The indentation a new line typed after line `line` (0-based) takes, for an
 * editor's Enter: under an option, its body's; after `[choice]`, the
 * options'; otherwise the line's own canonical indentation (looking up past
 * blank lines). `line` -1 or past the end gives the indentation at the end.
 */
export function storyIndentationAfter(source: string, line: number): string {
  const {lines, layout} = layoutOf(source);
  let index = Math.min(line, lines.length - 1);
  while (index >= 0 && lines[index]!.trim().length === 0) index -= 1;
  if (index < 0) return "";
  const {indentation, role} = layout[index]!;
  const own = indentation ?? /^[ \t　]*/u.exec(lines[index]!)![0];
  return role === "option" ? own + storyIndentUnit : own;
}
