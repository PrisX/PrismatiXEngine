// Choice options with a body: the lines indented under an option run when it
// is picked, then the story goes on after the choice (or to the option's
// `-> label`). parseStory reads a body's lines as ordinary nodes in source
// order, each marked with its option (`choiceBody`), so their save identities
// are ordinary line identities. compileStory lays them out with
// layoutChoiceBodies: the options stay together, as the Player collects
// them, and each body follows as a hidden label, its lines and a jump on.
// Every generated name comes from the option's own line identity.

import {fnv1a64 as stableId} from "./fnv1a64.js";
import {compareStoryIndentation, storyIndentation, type StoryBlock} from "./story-syntax-parse.js";
import type {AuthoringDiagnostic, SourceSpan, StoryNode} from "./types.js";

function issue(code: string, message: string, span: SourceSpan, hint: string,
  severity: "error" | "warning" = "error"): AuthoringDiagnostic {
  return {severity, code, message, path: span.path, span, hint};
}

/** A line as a hint shows it: its indentation spelled out, so leading spaces are not lost. */
export function shownIndented(indentation: string, text: string): string {
  const spaces = [...indentation].filter((character) => character === " ").length;
  const tabs = indentation.length - spaces;
  const how = tabs > 0 && spaces === 0 ? `${tabs === 1 ? "a tab" : `${tabs} tabs`}`
    : spaces > 0 && tabs === 0 ? `${spaces} spaces` : `${spaces} spaces and ${tabs} tab(s)`;
  return indentation.length === 0 ? text : `${text}   (with ${how} before it)`;
}

/**
 * Indentation mistakes in one option's body (`body`, whose first line is
 * `first`; the options are indented `options`): a full-width space, one
 * space, tabs and spaces mixed so that the reading depends on the tab width,
 * and a line indented less than the body's first line. A nested choice's
 * own lines are left to its own check.
 */
export function choiceBodyIndentation(texts: readonly string[], body: readonly StoryBlock[], first: number,
  options: string, spanOf: (line: number) => SourceSpan): AuthoringDiagnostic[] {
  const own: number[] = [];
  let at = first;
  for (const block of body) {
    if (block.kind === "choice") own.push(at);
    else for (let line = at; line < at + block.lines.length; line += 1) {
      const text = texts[line]!.trim();
      if (text.length > 0 && !text.startsWith(";")) own.push(line);
    }
    at += block.lines.length;
  }
  if (own.length === 0) return [];
  const diagnostics: AuthoringDiagnostic[] = [];
  const base = storyIndentation(texts[own[0]!]!);
  if (base.startsWith(options) && base.slice(options.length) === " ")
    diagnostics.push(issue("PXSTORY1333", "This option's body is indented by one space", spanOf(own[0]!),
      `Indent the lines under an option by two spaces or a tab: ${shownIndented(`${options}  `, texts[own[0]!]!.trim())}`));
  for (const line of own) {
    const indentation = storyIndentation(texts[line]!);
    const text = texts[line]!.trim();
    if (indentation.includes("　")) {
      diagnostics.push(issue("PXSTORY1333", "A full-width space (　) indents this line",
        spanOf(line), `Indent with half-width spaces or a tab: ${shownIndented(indentation.replaceAll("　", "  "), text)}`));
      continue;
    }
    const compared = compareStoryIndentation(indentation, base);
    if (compared === undefined)
      diagnostics.push(issue("PXSTORY1333",
        "This line mixes tabs and spaces, so whether it lines up with the body depends on how wide a tab is",
        spanOf(line), `Indent the body with spaces only, or tabs only: ${shownIndented(base, text)}`));
    else if (compared < 0)
      diagnostics.push(issue("PXSTORY1334",
        "This line is indented less than the first line of the option's body; it is still part of the option",
        spanOf(line), `Line it up with the lines above it: ${shownIndented(base, text)}`, "warning"));
  }
  return diagnostics;
}

const closers: Readonly<Record<string, string>> = {endif: "if", endwhile: "while", endfor: "for"};

/**
 * An option's body closes what it opens: an `[if]`, `[while]` or `[for]`
 * opened in it ends in it, and it does not end or continue one opened
 * outside it (the body runs elsewhere once compiled).
 */
export function choiceBodyBlocks(nodes: readonly StoryNode[], option: string): AuthoringDiagnostic[] {
  const diagnostics: AuthoringDiagnostic[] = [];
  const open: StoryNode[] = [];
  for (const node of nodes) {
    if (node.choiceBody !== option || node.kind !== "command" || node.name === undefined) continue;
    const name = node.name;
    if (name === "if" || name === "while" || name === "for") open.push(node);
    else if (name === "elseif" || name === "else") {
      if (open.at(-1)?.name !== "if")
        diagnostics.push(issue("PXSTORY1337", `[${name}] in an option's body belongs to an [if] opened outside the body`,
          node.span, "Open the [if] in the body too, or move this line out of the option (below [endchoice])"));
    } else if (closers[name] !== undefined) {
      if (open.at(-1)?.name === closers[name]) open.pop();
      else diagnostics.push(issue("PXSTORY1337",
        `[${name}] in an option's body closes an [${closers[name]}] opened outside the body`, node.span,
        `An option's body closes only what it opens: put [${closers[name]}] in the body too, or move [${name}] below [endchoice]`));
    }
  }
  for (const node of open)
    diagnostics.push(issue("PXSTORY1337", `[${node.name}] opened in an option's body must end in it`, node.span,
      `Add [end${node.name}] as the body's last line, indented like it, before the next option or [endchoice]`));
  return diagnostics;
}

/** What a node compileStory inserts around option bodies stands for. */
export type ChoiceBodyMarker =
  /** After a choice's options: an option without a target, or a choice with none offered, goes on after it. */
  | {readonly kind: "skip"; readonly first: StoryNode}
  /** Where an option's body starts (the option goes there). */
  | {readonly kind: "body"; readonly option: StoryNode}
  /** After an option's body: on to its `-> label`, else after the choice. */
  | {readonly kind: "bodyEnd"; readonly option: StoryNode}
  /**
   * After the bodies: where the story goes on after the choice, one label
   * for each option with a body (named after it, so a body's way on never
   * depends on the other options) and one for the first option.
   */
  | {readonly kind: "end"; readonly first: StoryNode; readonly options: readonly StoryNode[];
    readonly labels: readonly StoryNode[]};

export interface ChoiceBodyLayout {
  /** The nodes in the order they run: each choice's options, then each option's body. */
  readonly nodes: readonly StoryNode[];
  readonly markers: ReadonlyMap<StoryNode, ChoiceBodyMarker>;
  /** The options that have a body. */
  readonly bodied: ReadonlySet<StoryNode>;
}

const isOption = (node: StoryNode): boolean => node.kind === "command" && node.name === "choice";
const isId = (node: StoryNode): boolean => node.kind === "command" && node.name === "id";

// Generated names come from an option's source identity: the one its line
// compiles with (from the sidecar, or an [id] before it), never a position.

/** The hidden label an option with a body goes to. */
export function choiceBodyLabel(optionSourceId: string): string {
  return `pxchoice.${stableId(optionSourceId)}.body`;
}

/** A hidden label after a choice with bodies, named after one of its options. */
export function choiceEndLabel(optionSourceId: string): string {
  return `pxchoice.${stableId(optionSourceId)}.end`;
}

/** The source identity of a generated operation: the option's identity and its part. */
export function choiceBodySourceId(optionSourceId: string, part: "skip" | "body" | "body-end" | "end"): string {
  return `${optionSourceId}/choice-${part}`;
}

/**
 * Lays out the option bodies of `nodes` (source order) for compiling. A
 * choice is the options in a row at one level with the lines of their
 * bodies; when one of them has a body, the options come first, then a
 * marker going on after the choice, then each body between a `body` and a
 * `bodyEnd` marker, then an `end` marker. Choices without bodies are left
 * as they are.
 */
export function layoutChoiceBodies(nodes: readonly StoryNode[]): ChoiceBodyLayout {
  const markers = new Map<StoryNode, ChoiceBodyMarker>();
  const bodied = new Set<StoryNode>();
  const owners = new Set<string>();
  for (const node of nodes) if (node.choiceBody !== undefined) owners.add(node.choiceBody);
  if (owners.size === 0) return {nodes, markers, bodied};
  const options = new Map<string, StoryNode>();
  for (const node of nodes) if (isOption(node) && owners.has(node.id)) options.set(node.id, node);
  const out: StoryNode[] = [];
  const marker = (option: StoryNode, name: string, value: ChoiceBodyMarker): StoryNode => {
    const node: StoryNode = {id: `${option.id}/${name}`, kind: "command", span: option.span, raw: option.raw,
      name: `choice.${name}`, ...(option.choiceBody === undefined ? {} : {choiceBody: option.choiceBody})};
    markers.set(node, value);
    return node;
  };
  const place = (sequence: readonly StoryNode[]): void => {
    for (let index = 0; index < sequence.length;) {
      // An [id] line names the line after it, and goes where that line goes.
      let at = index;
      while (at < sequence.length && isId(sequence[at]!)) at += 1;
      const first = sequence[at];
      if (first === undefined || !isOption(first)) {
        out.push(sequence[index]!);
        index += 1;
        continue;
      }
      // The options at this level in a row (`head`: with their [id] lines),
      // and what is indented under each.
      const head: StoryNode[] = [];
      const group: StoryNode[] = [];
      const bodies = new Map<StoryNode, StoryNode[]>();
      const ownerIn = (node: StoryNode): StoryNode | undefined => {
        for (let id = node.choiceBody; id !== undefined;) {
          const option = options.get(id);
          if (option === undefined) return undefined;
          if (bodies.has(option)) return option;
          id = option.choiceBody;
        }
        return undefined;
      };
      let end = index;
      let pending: StoryNode[] = [];
      for (; end < sequence.length; end += 1) {
        const node = sequence[end]!;
        if (isId(node)) {
          pending.push(node);
          continue;
        }
        if (isOption(node) && node.choiceBody === first.choiceBody) {
          head.push(...pending, node);
          group.push(node);
          bodies.set(node, []);
        } else {
          const owner = ownerIn(node);
          if (owner === undefined) break;
          bodies.get(owner)!.push(...pending, node);
        }
        pending = [];
      }
      // [id] lines before what follows the choice stay with it.
      end -= pending.length;
      const start = index;
      index = end;
      if (group.every((option) => bodies.get(option)!.length === 0)) {
        out.push(...sequence.slice(start, end));
        continue;
      }
      out.push(...head, marker(first, "skip", {kind: "skip", first}));
      for (const option of group) {
        const body = bodies.get(option)!;
        if (body.length === 0) continue;
        bodied.add(option);
        out.push(marker(option, "body", {kind: "body", option}));
        place(body);
        out.push(marker(option, "bodyEnd", {kind: "bodyEnd", option}));
      }
      out.push(marker(first, "end", {kind: "end", first, options: group,
        labels: [first, ...group.filter((option) => option !== first && bodied.has(option))]}));
    }
  };
  place(nodes);
  return {nodes: out, markers, bodied};
}
