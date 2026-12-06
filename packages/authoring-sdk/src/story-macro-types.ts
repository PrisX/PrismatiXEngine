// Typed parameters of author-defined commands. A [macro] line declares each
// parameter as `name`, `name=default`, `name:type` or `name:type=default`:
//
//   ; 角色登場：角色走進來，播放音效
//   [macro 角色登場 誰:character 表情:text=normal 位置:position=center 音效:se=door]
//
// so that a call with a wrong value is a compile error whose hint shows the
// corrected call, and storyCommandSchema can describe the command for an
// editor with pickers. The comment line just above [macro] is its label.
//
// Browser-safe: no Node.js imports, so editors can use it in a webview.

import {storyCharacterPositions, storyPositionCode, storyPositionSuggestion,
  storyTransitionStyles} from "./story-staging.js";

/** Asset kinds a parameter may take; the same names as `storyAssets` kinds. */
export const storyMacroAssetTypes = ["bg", "sprite", "bgm", "se", "voice", "ambience", "rule", "video"] as const;
export type StoryMacroAssetType = (typeof storyMacroAssetTypes)[number];

/** The parameter types a [macro] line may declare, besides a choice `a|b|c`. */
export const storyMacroParameterTypes = ["text", "number", "flag", "character", "position", "transition",
  ...storyMacroAssetTypes] as const;

export type StoryMacroParameterType =
  | {readonly kind: "text"}
  | {readonly kind: "number"}
  | {readonly kind: "flag"}
  | {readonly kind: "character"}
  | {readonly kind: "position"}
  | {readonly kind: "transition"}
  | {readonly kind: "choice"; readonly values: readonly string[]}
  | {readonly kind: "asset"; readonly category: StoryMacroAssetType};

/** How a type is written on the [macro] line. */
export function storyMacroTypeName(type: StoryMacroParameterType): string {
  return type.kind === "choice" ? type.values.join("|") : type.kind === "asset" ? type.category : type.kind;
}

/** Reads `text`, `se`, `happy|sad|angry`...; undefined for anything else. */
export function parseStoryMacroType(written: string): StoryMacroParameterType | undefined {
  if (written.includes("|")) {
    const values = written.split("|");
    return values.length >= 2 && values.every((value) => /^[^\s=\]["]+$/u.test(value)) &&
      new Set(values).size === values.length ? {kind: "choice", values} : undefined;
  }
  if ((storyMacroAssetTypes as readonly string[]).includes(written))
    return {kind: "asset", category: written as StoryMacroAssetType};
  return written === "text" || written === "number" || written === "flag" || written === "character" ||
    written === "position" || written === "transition" ? {kind: written} : undefined;
}

/** What a hint writes for a value of the type: a word of the language
 * (a position, a transition, one of the choices, a number, true), or `…`
 * where only the author knows the value (text, a character, a file). */
export function storyMacroTypeExample(type: StoryMacroParameterType): string {
  switch (type.kind) {
    case "number": return "1";
    case "flag": return "true";
    case "position": return "left";
    case "transition": return "dissolve";
    case "choice": return type.values[0]!;
    case "text": case "character": case "asset": return "…";
  }
}

/**
 * What the compiler knows about the project, to check characters and asset
 * names at the call (compileStory passes its context).
 */
export interface StoryMacroArgumentChecker {
  /** A character alias or display name, or the closest one when not known. */
  readonly character?: (value: string) => {readonly known: boolean; readonly nearest?: string};
  /** A short asset name under `storyAssets`, or the closest file name. */
  readonly asset?: (category: StoryMacroAssetType, value: string) => {readonly known: boolean; readonly nearest?: string};
}

/**
 * Checks one argument against its declared type: undefined when it fits,
 * else why not and the value to write instead (when one is likely).
 */
export function checkStoryMacroArgument(type: StoryMacroParameterType | undefined, value: string,
  checker: StoryMacroArgumentChecker = {}): {readonly reason: string; readonly suggestion?: string} | undefined {
  if (type === undefined) return undefined;
  switch (type.kind) {
    case "text": return undefined;
    case "number":
      return /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u.test(value) ? undefined : {reason: "a number"};
    case "flag": {
      if (value === "true" || value === "false") return undefined;
      const meant = /^(?:yes|on|1)$/iu.test(value) ? "true" : /^(?:no|off|0)$/iu.test(value) ? "false" : undefined;
      return {reason: "true or false", ...(meant === undefined ? {} : {suggestion: meant})};
    }
    case "choice": {
      if (type.values.includes(value)) return undefined;
      const lower = type.values.find((candidate) => candidate.toLowerCase() === value.toLowerCase());
      return {reason: `one of ${type.values.join(", ")}`, ...(lower === undefined ? {} : {suggestion: lower})};
    }
    case "position": {
      if (storyPositionCode(value) !== undefined) return undefined;
      const meant = storyPositionSuggestion(value);
      return {reason: `a stage position (${storyCharacterPositions.join(", ")})`,
        ...(meant === undefined ? {} : {suggestion: meant})};
    }
    case "transition":
      return (storyTransitionStyles as readonly string[]).includes(value) ? undefined
        : {reason: `a transition (${storyTransitionStyles.join(", ")})`};
    case "character": {
      const found = checker.character?.(value);
      return found === undefined || found.known ? undefined
        : {reason: "a character of the project", ...(found.nearest === undefined ? {} : {suggestion: found.nearest})};
    }
    case "asset": {
      const found = checker.asset?.(type.category, value);
      return found === undefined || found.known ? undefined
        : {reason: `a ${type.category} file of the project`, ...(found.nearest === undefined ? {} : {suggestion: found.nearest})};
    }
  }
}
