// "Save these lines as a command" (把幾行存成自訂指令): turns a few Story lines
// into an author-defined command, the one concept the Story language has for
// that, a typed [macro] (docs/story-reference.md, "Typed parameters: your own
// commands"). The characters, files and stage positions the lines name become
// typed parameters, so an editor shows the new command as a block with
// pickers, and the lines are replaced by a call that does exactly what they
// did. Values are lifted from built-in commands, extension commands, the
// author's own commands and [call] arguments alike, and one character is one
// parameter however the lines spell it (@小春 and koharu, given the project's
// characters).
//
// Pure text in, text out: the caller decides where the definition goes (the
// same Story, or a storyMacros file every scene can call).

import {storyCharacterPositions} from "./story-staging.js";
import {storyCommandSchema, type StoryCommandParameter, type StoryCommandSchema} from "./story-command-schema.js";
import {collectStoryMacros, compileStory, parseStory} from "./story.js";
import {storyMacroAssetTypes, type StoryMacroAssetType} from "./story-macro-types.js";
import {normalizeStoryName, isStoryVariableName} from "./story-names.js";
import type {StoryMacroLibrary} from "./story-macros.js";
import type {AuthoringDiagnostic, CharacterDocument, ExtensionManifest, StoryArgument, StoryNode} from "./types.js";

/** What may become a parameter: a character, a stage position or a file of a Story kind. */
export type StoryCommandLiftKind = "character" | "position" | StoryMacroAssetType;

export interface StoryCommandExtractionOptions {
  /** The Story's path, for diagnostics. */
  readonly path?: string;
  /** The selected lines, 1-based and inclusive. Whole lines: a block must be selected whole. */
  readonly startLine: number;
  readonly endLine: number;
  /** The new command's name (any language; no `.`). */
  readonly name: string;
  /** One line that says what the command does; written as the comment above [macro]. */
  readonly description?: string;
  /** What becomes a parameter. Default: characters, positions and every kind of file. */
  readonly lift?: readonly StoryCommandLiftKind[];
  /**
   * The parameter name for each kind (a second one of a kind gets 2, 3, ...).
   * Defaults: who, where, and the kind's own name (bg, se, ...).
   */
  readonly parameterNames?: Partial<Readonly<Record<StoryCommandLiftKind, string>>>;
  /** Commands of the project's extensions, so their arguments are understood and their names are taken. */
  readonly extensions?: readonly ExtensionManifest[];
  /** The project's storyMacros, whose names are taken and whose calls' typed arguments are lifted. */
  readonly storyMacros?: StoryMacroLibrary;
  /**
   * The project's characters: a speaker's name, an alias and a display name
   * of one character become one parameter, passed as the character's id.
   * Without them, the same spelling is the same character.
   */
  readonly characters?: readonly CharacterDocument[];
}

export interface StoryCommandExtractedParameter {
  readonly name: string;
  /** As written on the [macro] line: character, position, bg, se, ... */
  readonly type: StoryCommandLiftKind;
  /** The value the selected lines used: the call passes it, or it is the default. */
  readonly value: string;
  /** Characters are passed at the call; the rest default to the value the lines used. */
  readonly required: boolean;
}

export interface StoryCommandExtraction {
  readonly name: string;
  readonly parameters: readonly StoryCommandExtractedParameter[];
  /** The definition with its comment, ending in a newline: for this Story or a storyMacros file. */
  readonly definition: string;
  /** The line that replaces the selection. */
  readonly call: string;
  /** The Story with the selection replaced by the call and the definition added at its end. */
  readonly source: string;
}

const defaultLift: readonly StoryCommandLiftKind[] = ["character", "position", ...storyMacroAssetTypes];
const defaultNames: Readonly<Record<StoryCommandLiftKind, string>> = {
  character: "who", position: "where", bg: "bg", sprite: "sprite", bgm: "music", se: "sound", voice: "voice",
  ambience: "ambience", rule: "rule", video: "video",
};
const macroNamePattern = /^[\p{ID_Start}][\p{ID_Continue}-]*$/u;

function problem(code: string, message: string, hint: string, path: string, line: number): AuthoringDiagnostic {
  return {severity: "error", code, message, hint, path,
    span: {path, start: {line, column: 1, offset: 0}, end: {line, column: 1, offset: 0}}};
}

/** What a parameter of a built-in, extension or author command can take, if it can be lifted. */
function liftKind(parameter: StoryCommandParameter | undefined): StoryCommandLiftKind | undefined {
  const kind = parameter?.kind;
  if (kind === undefined) return undefined;
  if (kind.type === "character") return "character";
  if (kind.type === "position") return "position";
  if (kind.type === "asset" && (storyMacroAssetTypes as readonly string[]).includes(kind.category))
    return kind.category as StoryMacroAssetType;
  return undefined;
}

/** The parameter each argument of a command line fills (named, or by position). */
function argumentParameters(node: StoryNode, schema: StoryCommandSchema):
  readonly (StoryCommandParameter | undefined)[] {
  const named = new Set((node.arguments ?? []).flatMap((argument) => argument.name === undefined ? []
    : [normalizeStoryName(argument.name)]));
  const positional = schema.parameters.filter((parameter) => parameter.positional !== undefined)
    .sort((left, right) => left.positional! - right.positional!);
  const open = schema.positionals === "shift"
    ? positional.filter((parameter) => !named.has(parameter.name)) : positional;
  let index = 0;
  return (node.arguments ?? []).map((argument) => {
    if (argument.name !== undefined)
      return schema.parameters.find((parameter) => parameter.name === normalizeStoryName(argument.name!));
    let parameter = open[index];
    // Told apart by value: `[show kei left]` puts left in the position.
    if (parameter !== undefined && schema.anyOrder?.includes(parameter.name)) {
      const position = open.find((candidate) => candidate.kind.type === "position" &&
        schema.anyOrder!.includes(candidate.name));
      const value = typeof argument.value === "string" ? argument.value : argument.raw;
      if (position !== undefined && (storyCharacterPositions as readonly string[]).includes(value) &&
          position !== parameter) {
        open.splice(open.indexOf(position), 1);
        return position;
      }
    }
    index += 1;
    return parameter;
  });
}

/** `value` as one Story argument on the call: quoted when it holds a space or bracket. */
function written(value: string): string {
  return /[\s\]["=]/u.test(value) || value === "" ? `"${value.replaceAll("\\", "\\\\").replaceAll("\"", "\\\"")}"` : value;
}

/**
 * Turns lines `startLine`..`endLine` of a Story into a command: a [macro]
 * whose typed parameters are what those lines name, and a call in their
 * place. Refused, with a diagnostic saying why and what to do, when the
 * selection cuts a block in two, holds a label, [id] or [macro] (every call
 * would repeat them), or the name is taken.
 *
 * Like editing the lines in place, it gives them new save identities: a save
 * made on one of them resumes nearby.
 */
export function extractStoryCommand(source: string, options: StoryCommandExtractionOptions): {
  readonly extraction?: StoryCommandExtraction;
  readonly diagnostics: readonly AuthoringDiagnostic[];
} {
  const path = options.path ?? "Story/untitled.pxstory";
  const fail = (code: string, message: string, hint: string, line = options.startLine) =>
    ({diagnostics: [problem(code, message, hint, path, line)]});
  const lines = source.split(/\r?\n/u);
  const newline = source.includes("\r\n") ? "\r\n" : "\n";
  if (!Number.isInteger(options.startLine) || !Number.isInteger(options.endLine) || options.startLine < 1 ||
      options.endLine < options.startLine || options.endLine > lines.length)
    return fail("PXSTORY1442", `Lines ${options.startLine}-${options.endLine} are not lines of this Story`,
      "Select one or more whole lines of the Story");
  const name = normalizeStoryName(options.name.trim());
  if (!macroNamePattern.test(name))
    return fail("PXSTORY1191", `${options.name} cannot be a command name`,
      "Use letters and digits of any language, _ and -, without . or spaces: 角色登場, enter_scene");

  const document = parseStory(source, path);
  const macros = collectStoryMacros(document, {
    ...(options.extensions === undefined ? {} : {extensions: options.extensions}),
    ...(options.storyMacros === undefined ? {} : {storyMacros: options.storyMacros}),
  });
  const extensionCommands = (options.extensions ?? []).flatMap((extension) => extension.commands ?? []);
  // Built-ins, extension commands and the author's own commands, as an editor shows them.
  const allSchemas = storyCommandSchema(extensionCommands, {macros});
  const taken = new Set(allSchemas.map((command) => command.name));
  if (taken.has(name)) {
    const free = [2, 3, 4, 5, 6, 7, 8, 9].map((suffix) => `${name}${suffix}`).find((candidate) => !taken.has(candidate));
    return fail("PXSTORY1191", `[${name}] is already a command`,
      free === undefined ? "Pick another name" : `Pick another name, such as ${free}`);
  }

  // Whole nodes only: nothing may start before the selection and end inside
  // it, or start inside it and end after it.
  const selected: StoryNode[] = [];
  for (const node of document.nodes) {
    const start = node.span.start.line;
    const end = node.span.end.line;
    const inside = start >= options.startLine && start <= options.endLine;
    if (inside && end > options.endLine)
      return fail("PXSTORY1442", `Line ${start} goes on past the selection (to line ${end})`,
        `Select through line ${end}, or stop before line ${start}`, start);
    if (!inside && start < options.startLine && end >= options.startLine)
      return fail("PXSTORY1442", `The selection starts inside the lines ${start}-${end}`,
        `Start the selection at line ${start}`, options.startLine);
    if (inside) selected.push(node);
  }
  if (!selected.some((node) => node.kind !== "comment"))
    return fail("PXSTORY1442", "The selection has no Story lines", "Select the lines the command should do");
  for (const node of selected)
    if (node.kind === "label" || (node.kind === "command" && (node.name === "id" || node.name === "macro")))
      return fail("PXSTORY1193", `Line ${node.span.start.line} (${node.raw.trim().split(/\r?\n/u, 1)[0]}) cannot be in a command`,
        "Leave labels, [id] and [macro] out of the selection: every call would repeat them", node.span.start.line);
  // The lines must stand alone: a block opened in them closes in them.
  const body = lines.slice(options.startLine - 1, options.endLine).join("\n");
  const alone = parseStory(body, path);
  const broken = alone.diagnostics.find((diagnostic) => diagnostic.severity === "error");
  if (broken !== undefined && !document.diagnostics.some((diagnostic) => diagnostic.code === broken.code &&
      diagnostic.span?.start.line === (broken.span?.start.line ?? 1) + options.startLine - 1))
    return fail("PXSTORY1442", `The selected lines do not stand alone: ${broken.message}`,
      "Select a whole block: an [if] with its [endif], a [choice] with its [endchoice]",
      (broken.span?.start.line ?? 1) + options.startLine - 1);

  // [if] and [while] open and close inside the selection.
  const open: StoryNode[] = [];
  for (const node of selected) {
    if (node.kind !== "command") continue;
    const closes = node.name === "endif" ? "if" : node.name === "endwhile" ? "while" : undefined;
    const inside = node.name === "elseif" || node.name === "else";
    if (node.name === "if" || node.name === "while") open.push(node);
    else if (closes !== undefined || inside) {
      const top = open.at(-1);
      if (top?.name !== (closes ?? "if"))
        return fail("PXSTORY1442", `Line ${node.span.start.line} (${node.raw.trim()}) belongs to a block that starts ` +
          "before the selection", "Select a whole block: an [if] with its [endif], a [while] with its [endwhile]",
          node.span.start.line);
      if (closes !== undefined) open.pop();
    }
  }
  if (open.length > 0)
    return fail("PXSTORY1442", `Line ${open.at(-1)!.span.start.line} opens a block that ends after the selection`,
      "Select a whole block: an [if] with its [endif], a [while] with its [endwhile]", open.at(-1)!.span.start.line);

  // What the lines name, in order of first use, one parameter per value.
  const schemas = new Map(allSchemas.map((schema) => [normalizeStoryName(schema.name), schema]));
  // A character's every spelling (id, alias, display name in any language)
  // leads to its id; an unknown name stands for itself.
  const characterIds = new Map<string, string>();
  for (const character of options.characters ?? []) {
    for (const name of [character.displayName, ...Object.values(character.displayNames ?? {})])
      if (!characterIds.has(normalizeStoryName(name))) characterIds.set(normalizeStoryName(name), character.id);
  }
  for (const character of options.characters ?? []) {
    characterIds.set(normalizeStoryName(character.id), character.id);
    for (const alias of character.aliases) characterIds.set(normalizeStoryName(alias), character.id);
  }
  const characterOf = (value: string): string => characterIds.get(normalizeStoryName(value)) ?? value;
  const lift = new Set(options.lift ?? defaultLift);
  const parameters: StoryCommandExtractedParameter[] = [];
  const byValue = new Map<string, StoryCommandExtractedParameter>();
  const used = new Map<StoryCommandLiftKind, number>();
  const parameterFor = (kind: StoryCommandLiftKind, spelled: string): StoryCommandExtractedParameter => {
    const value = kind === "character" ? characterOf(spelled) : spelled;
    const key = `${kind}\u0000${value}`;
    const existing = byValue.get(key);
    if (existing !== undefined) return existing;
    const count = (used.get(kind) ?? 0) + 1;
    used.set(kind, count);
    const base = normalizeStoryName(options.parameterNames?.[kind] ?? defaultNames[kind]);
    let parameterName = count === 1 ? base : `${base}${count}`;
    if (!isStoryVariableName(parameterName)) parameterName = count === 1 ? defaultNames[kind] : `${defaultNames[kind]}${count}`;
    const created = {name: parameterName, type: kind, value, required: kind === "character"};
    byValue.set(key, created);
    parameters.push(created);
    return created;
  };
  // Replacements per line: [column start, column end, text], 1-based columns.
  const replacements = new Map<number, [number, number, string][]>();
  const replace = (line: number, start: number, end: number, text: string) => {
    replacements.set(line, [...replacements.get(line) ?? [], [start, end, text]]);
  };
  // What the lines name with a known kind, so a [call] argument of the same
  // value (a subroutine's parameters have no kind of their own) is lifted too.
  const named = new Map<string, StoryCommandLiftKind>();
  const knownValue = (kind: StoryCommandLiftKind, value: string) => {
    const key = kind === "character" ? characterOf(value) : value;
    if (!named.has(key)) named.set(key, kind);
  };
  for (const node of selected) {
    if (node.kind === "dialogue" && node.name !== undefined && (node.literalSpeaker !== true || node.displaySpeaker === true))
      knownValue("character", node.name);
    const schema = node.kind === "command" && node.name !== undefined ? schemas.get(normalizeStoryName(node.name)) : undefined;
    if (schema === undefined || node.name === "call") continue;
    const filled = argumentParameters(node, schema);
    (node.arguments ?? []).forEach((argument, index) => {
      const kind = liftKind(filled[index]);
      if (kind !== undefined && typeof argument.value === "string" && argument.value !== "") knownValue(kind, argument.value);
    });
  }
  const liftArgument = (kind: StoryCommandLiftKind, argument: StoryArgument, value: string) => {
    const parameter = parameterFor(kind, value);
    const valueText = argument.name === undefined ? argument.raw : argument.raw.slice(argument.raw.indexOf("=") + 1);
    const quoted = /^["']/u.test(valueText);
    replace(argument.span.start.line, argument.span.end.column - valueText.length, argument.span.end.column,
      quoted ? `"%${parameter.name}"` : `%${parameter.name}`);
  };
  const liftable = (argument: StoryArgument): string | undefined => {
    const value = typeof argument.value === "string" ? argument.value : undefined;
    return value === undefined || value === "" || value.includes("%") ||
      argument.span.start.line !== argument.span.end.line ? undefined : value;
  };
  for (const node of selected) {
    if (node.kind === "dialogue" && lift.has("character") && node.name !== undefined &&
        (node.literalSpeaker !== true || node.displaySpeaker === true)) {
      const line = lines[node.span.start.line - 1]!;
      const at = line.indexOf(`@${node.name}`);
      const after = line[at + 1 + node.name.length];
      if (at >= 0 && (after === undefined || /[\s[\]]/u.test(after)))
        replace(node.span.start.line, at + 2, at + 2 + node.name.length, `%${parameterFor("character", node.name).name}`);
    }
    if (node.kind !== "command" || node.name === undefined) continue;
    if (node.name === "call") {
      // A subroutine's arguments: a registered character, or a value the
      // other lines name with a kind (the same character, file or position).
      for (const argument of node.arguments ?? []) {
        const value = argument.name === undefined ? undefined : liftable(argument);
        if (value === undefined) continue;
        const kind = characterIds.has(normalizeStoryName(value)) ? "character"
          : named.get(characterOf(value)) ?? named.get(value);
        if (kind !== undefined && lift.has(kind)) liftArgument(kind, argument, value);
      }
      continue;
    }
    const schema = schemas.get(normalizeStoryName(node.name));
    if (schema === undefined) continue;
    const filled = argumentParameters(node, schema);
    (node.arguments ?? []).forEach((argument: StoryArgument, index) => {
      const kind = liftKind(filled[index]);
      const value = liftable(argument);
      if (kind === undefined || !lift.has(kind) || value === undefined) return;
      liftArgument(kind, argument, value);
    });
  }

  // The body: the selected lines, with a lone % written %% (so it stays a
  // %), and each lifted value replaced by its parameter.
  const bodyLines: string[] = [];
  for (let number = options.startLine; number <= options.endLine; number += 1) {
    const original = lines[number - 1]!;
    const edits = (replacements.get(number) ?? []).sort((left, right) => left[0] - right[0]);
    let out = "";
    let column = 1;
    for (const [start, end, text] of edits) {
      if (start < column) continue;
      out += original.slice(column - 1, start - 1).replaceAll("%", "%%") + text;
      column = end;
    }
    out += original.slice(column - 1).replaceAll("%", "%%");
    bodyLines.push(out);
  }
  const declaration = parameters.map((parameter) => parameter.required ? `${parameter.name}:${parameter.type}`
    : `${parameter.name}:${parameter.type}=${written(parameter.value)}`);
  const comment = options.description?.trim().replaceAll(/\s*\r?\n\s*/gu, " ");
  const definition = [
    ...(comment === undefined || comment === "" ? [] : [`; ${comment}`]),
    `[macro ${[name, ...declaration].join(" ")}]`,
    ...bodyLines,
    "[endmacro]",
  ].join(newline) + newline;
  const call = `[${[name, ...parameters.filter((parameter) => parameter.required)
    .map((parameter) => `${parameter.name}=${written(parameter.value)}`)].join(" ")}]`;
  const updatedLines = [...lines.slice(0, options.startLine - 1), call, ...lines.slice(options.endLine)];
  let updated = updatedLines.join(newline);
  updated = `${updated}${updated.endsWith(newline) || updated === "" ? "" : newline}${newline}${definition}`;

  // The result must compile as the lines did: the call expands to the same
  // commands, so it adds no error. One would be a mistake of this function.
  const errors = (text: string) => compileStory(parseStory(text, path), {
    documentId: "story-command-extract", committedRevision: 1,
    ...(options.extensions === undefined ? {} : {extensions: options.extensions}),
    ...(options.storyMacros === undefined ? {} : {storyMacros: options.storyMacros}),
  }).diagnostics.filter((diagnostic) => diagnostic.severity === "error").map((diagnostic) => diagnostic.code).sort();
  const before = errors(source);
  const after = errors(updated);
  if (after.length > before.length || after.some((code, index) => code !== before[index]))
    return fail("PXSTORY1442", "These lines could not be turned into a command",
      `Copy them into a [macro ${name}] … [endmacro] by hand`);
  return {extraction: {name, parameters, definition, call, source: updated}, diagnostics: []};
}
