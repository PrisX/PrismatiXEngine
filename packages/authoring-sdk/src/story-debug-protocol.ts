// The Story debugger protocol, the editor's side (the engine's side is
// PrismatiXEngine/Engine/Session/StoryDebugger.h; docs/studio-preview.md,
// "Story debugger"). Types for every request, response and event, builders
// for the requests, and checks for what the engine sends, so an editor
// never acts on a message it misread. Both sides are tested against
// Contracts/fixtures/story-debug-protocol.json.
//
// Carried by the WASM Preview (px_preview_control {"command": "debug",
// "request": ...}, answered by a "debug" event {"scope": "story", ...}), the
// native Preview Host (request {"type": "storyDebug", "request": ...}) and the
// development Player of `prismatix run --dev` (DevSession op "debug"; its op
// "debugEvents" waits for the next events, so an editor need not poll).
//
// Breakpoints belong to the engine's debugger, not to one program: sent
// before the story is loaded they are kept (`pending`), and after each apply
// or reload the engine binds them again; a "breakpoints" event says when
// that changed what they are bound to.
// Browser-safe: no Node.js imports.

import {parseStoryValueExpression} from "./story-expression.js";
import type {GameVariable} from "./types.js";

/** The protocol revision this SDK speaks; the engine refuses another (PXDEBUG1003). */
export const storyDebugProtocol = 1;

/** An expression the engine evaluates: its text, and the compiled form the Story compiler writes. */
export interface StoryDebugExpression {
  readonly expression: string;
  readonly encoded?: unknown;
}

export type StoryDebugBreakpoint =
  | {readonly file: string; readonly line: number; readonly condition?: StoryDebugExpression}
  /** A line's save identity (its .pxids.json id); stops on every operation of a command called on it once. */
  | {readonly sourceId: string; readonly condition?: StoryDebugExpression};

export type StoryDebugRequest =
  | {readonly command: "initialize"; readonly protocol?: number; readonly sourceMap?: unknown; readonly sourceMapPath?: string}
  | {readonly command: "setBreakpoints"; readonly breakpoints: readonly StoryDebugBreakpoint[]}
  | {readonly command: "pause" | "continue" | "next" | "stepIn" | "stepOut" | "stackTrace" | "variables" | "state"}
  | {readonly command: "setVariable"; readonly name: string; readonly value: StoryDebugValue;
    readonly scope?: "game" | "profile" | "temporary" | "local"; readonly level?: number}
  | {readonly command: "setWatches"; readonly watches: readonly (StoryDebugExpression | string)[]}
  | {readonly command: "evaluate"; readonly expression: string; readonly encoded?: unknown};

export type StoryDebugValue = null | boolean | number | string | readonly StoryDebugValue[] |
  {readonly [key: string]: StoryDebugValue};

/** What an author calls a value's type. */
export type StoryDebugType = "null" | "boolean" | "integer" | "number" | "text" | "list" | "table" | "value";

export interface StoryDebugFrame {
  /** 0 is where the story stands. */
  readonly index: number;
  /** The story outside any call, a [call]ed subroutine, or an author-defined command's lines. */
  readonly kind: "scene" | "subroutine" | "command";
  /** The label (scene, subroutine) or the command's name. */
  readonly name: string;
  readonly file: string;
  readonly line: number;
  /** Subroutine level: 0 outside any call; a local's `level` says whose it is. */
  readonly level: number;
}

export interface StoryDebugVariable {
  readonly name: string;
  readonly scope: "game" | "profile" | "temporary" | "local";
  /** For a local: the call it belongs to (1 is the outermost). */
  readonly level?: number;
  readonly type: StoryDebugType;
  readonly value: StoryDebugValue;
}

export interface StoryDebugWatchResult {
  readonly expression: string;
  readonly value?: StoryDebugValue;
  readonly type?: StoryDebugType;
  readonly error?: string;
}

export interface StoryDebugBreakpointResult {
  readonly id: number;
  readonly verified: boolean;
  readonly file?: string;
  /** Where it stops: on a line with no command, the next line that has one. */
  readonly line?: number;
  readonly requestedLine?: number;
  readonly sourceId?: string;
  readonly condition?: string;
  /** Kept until the story is loaded; bound then (a "breakpoints" event tells). */
  readonly pending?: boolean;
  /** Why it is not verified. */
  readonly message?: string;
}

export interface StoryDebugStoppedEvent {
  readonly event: "stopped";
  readonly reason: "breakpoint" | "step" | "pause";
  readonly breakpoint?: number;
  /** Innermost first: frames[0] is the line the story stands at. */
  readonly frames: readonly StoryDebugFrame[];
  readonly watches: readonly StoryDebugWatchResult[];
  /** Command lines inside this line that stepIn shows without running anything. */
  readonly hiddenFrames: number;
}

/** The breakpoints were bound again (the story loaded, an apply or a reload) and that changed them. */
export interface StoryDebugBreakpointsEvent {
  readonly event: "breakpoints";
  readonly breakpoints: readonly StoryDebugBreakpointResult[];
}

/** The answer to `state`, after `ok` and `command`. */
export interface StoryDebugState {
  readonly paused: boolean;
  /** The VM's state; "notLoaded" before there is a story. */
  readonly vmState: string;
  /** Every breakpoint as bound now (as setBreakpoints answers): an editor that connects late draws these. */
  readonly breakpoints: readonly StoryDebugBreakpointResult[];
  /** How many watches are set. */
  readonly watches: number;
  /** The last stopped event while paused. */
  readonly stop?: StoryDebugStoppedEvent;
}

export type StoryDebugEvent = StoryDebugStoppedEvent | StoryDebugBreakpointsEvent | {readonly event: "ended"};

export interface StoryDebugError {
  readonly code: string;
  readonly message: string;
  /** What to do. */
  readonly fix: string;
}

export type StoryDebugResponse =
  | {readonly ok: false; readonly command: string; readonly error: StoryDebugError}
  | ({readonly ok: true; readonly command: string} & Readonly<Record<string, unknown>>);

/**
 * An expression for a watch, a breakpoint condition or evaluate, compiled
 * the way the Story compiler compiles `[if]` and `[set]`, so the engine reads
 * it exactly as it reads the Story. `variables` (the game catalog's) lets a
 * misspelt name be caught here; leave it out to accept any name.
 */
export function storyDebugExpression(text: string, variables?: readonly GameVariable[]):
  StoryDebugExpression | {readonly error: string} {
  const parsed = parseStoryValueExpression(text, variables);
  if (parsed.error !== undefined || parsed.encoded === undefined) return {error: parsed.error ?? "Invalid expression"};
  return {expression: text, encoded: JSON.parse(parsed.encoded) as unknown};
}

const isObject = (value: unknown): value is Record<string, unknown> =>
  typeof value === "object" && value !== null && !Array.isArray(value);
const isWhole = (value: unknown): value is number => typeof value === "number" && Number.isInteger(value) && value >= 0;
const types = new Set(["null", "boolean", "integer", "number", "text", "list", "table", "value"]);
const scopes = new Set(["game", "profile", "temporary", "local"]);

function isFrame(value: unknown): value is StoryDebugFrame {
  return isObject(value) && isWhole(value.index) && (value.kind === "scene" || value.kind === "subroutine" ||
    value.kind === "command") && typeof value.name === "string" && typeof value.file === "string" &&
    isWhole(value.line) && isWhole(value.level);
}

function isWatch(value: unknown): value is StoryDebugWatchResult {
  return isObject(value) && typeof value.expression === "string" &&
    (value.error === undefined ? "value" in value && typeof value.type === "string" && types.has(value.type)
      : typeof value.error === "string");
}

function isVariable(value: unknown): value is StoryDebugVariable {
  return isObject(value) && typeof value.name === "string" && typeof value.scope === "string" &&
    scopes.has(value.scope) && typeof value.type === "string" && types.has(value.type) && "value" in value &&
    (value.scope === "local" ? isWhole(value.level) && value.level > 0 : value.level === undefined);
}

function isBreakpointResult(value: unknown): value is StoryDebugBreakpointResult {
  return isObject(value) && isWhole(value.id) && typeof value.verified === "boolean" &&
    (value.verified || typeof value.message === "string") &&
    (value.pending === undefined || value.pending === true) &&
    (value.line === undefined || isWhole(value.line)) && (value.file === undefined || typeof value.file === "string");
}

/**
 * Reads one message from the engine: a response or an event. Returns
 * undefined (never throws) for anything that is neither, or that does not
 * have the fields this revision of the protocol promises.
 */
export function parseStoryDebugMessage(value: unknown): StoryDebugResponse | StoryDebugEvent | undefined {
  if (!isObject(value)) return undefined;
  if (value.event === "ended") return {event: "ended"};
  if (value.event === "breakpoints")
    return Array.isArray(value.breakpoints) && value.breakpoints.every(isBreakpointResult)
      ? value as unknown as StoryDebugBreakpointsEvent : undefined;
  if (value.event === "stopped") {
    const reason = value.reason;
    return (reason === "breakpoint" || reason === "step" || reason === "pause") && Array.isArray(value.frames) &&
      value.frames.length > 0 && value.frames.every(isFrame) && Array.isArray(value.watches) &&
      value.watches.every(isWatch) && isWhole(value.hiddenFrames) &&
      (value.breakpoint === undefined || isWhole(value.breakpoint))
      ? value as unknown as StoryDebugStoppedEvent : undefined;
  }
  if (typeof value.command !== "string" || typeof value.ok !== "boolean") return undefined;
  if (!value.ok) {
    const error = value.error;
    return isObject(error) && typeof error.code === "string" && /^PXDEBUG\d{4}$/u.test(error.code) &&
      typeof error.message === "string" && typeof error.fix === "string"
      ? value as unknown as StoryDebugResponse : undefined;
  }
  const valid = (() => {
    switch (value.command) {
      case "initialize": return value.protocol === storyDebugProtocol && typeof value.sourceMap === "boolean" &&
        isObject(value.capabilities);
      case "setBreakpoints": return Array.isArray(value.breakpoints) && value.breakpoints.every(isBreakpointResult);
      case "pause": case "continue": case "next": case "stepIn": case "stepOut":
        return typeof value.running === "boolean";
      case "stackTrace": return Array.isArray(value.frames) && value.frames.every(isFrame) &&
        typeof value.paused === "boolean";
      case "variables": return Array.isArray(value.variables) && value.variables.every(isVariable);
      case "setVariable": return typeof value.name === "string" && "value" in value && typeof value.type === "string" &&
        types.has(value.type) && typeof value.scope === "string" && scopes.has(value.scope);
      case "setWatches": return Array.isArray(value.watches) && value.watches.every(isWatch);
      case "evaluate": return "value" in value && typeof value.type === "string" && types.has(value.type);
      case "state": return typeof value.paused === "boolean" && typeof value.vmState === "string" &&
        Array.isArray(value.breakpoints) && value.breakpoints.every(isBreakpointResult) && isWhole(value.watches);
      default: return false;
    }
  })();
  return valid ? value as unknown as StoryDebugResponse : undefined;
}

/** Whether `value` is a request this revision defines, as an editor would send it. */
export function isStoryDebugRequest(value: unknown): value is StoryDebugRequest {
  if (!isObject(value) || typeof value.command !== "string") return false;
  if (value.protocol !== undefined && value.protocol !== storyDebugProtocol) return false;
  const expression = (item: unknown) => typeof item === "string" ||
    (isObject(item) && typeof item.expression === "string");
  switch (value.command) {
    case "initialize": return true;
    case "setBreakpoints": return Array.isArray(value.breakpoints) && value.breakpoints.every((item) =>
      isObject(item) && (typeof item.sourceId === "string" ||
        (typeof item.file === "string" && isWhole(item.line) && item.line > 0)) &&
      (item.condition === undefined || expression(item.condition)));
    case "pause": case "continue": case "next": case "stepIn": case "stepOut": case "stackTrace":
    case "variables": case "state": return true;
    case "setVariable": return typeof value.name === "string" && "value" in value &&
      (value.scope === undefined || (typeof value.scope === "string" && scopes.has(value.scope))) &&
      (value.level === undefined || (isWhole(value.level) && value.level > 0));
    case "setWatches": return Array.isArray(value.watches) && value.watches.every(expression);
    case "evaluate": return typeof value.expression === "string";
    default: return false;
  }
}
