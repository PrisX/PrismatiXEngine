/**
 * Typed authoring for UI animation and behaviour.
 *
 * Everything an author writes here is plain JSON (the "authored form"): the
 * builders only fill in defaults, so PrismatiX Studio can store, show and
 * write the same objects. `lowerUiMotion` turns the authored form into the
 * existing runtime model of a `.pxui` scene: animation clips and the state
 * machine (`animations`), Visual State Groups, and Behavior Graph nodes with
 * their triggers. Generated ids are name-based UUIDs of the document id and
 * the authored names, so an unchanged file always compiles to the same bytes.
 *
 * See docs/ui-animation.md (authors) and docs/design/ui-behavior.md (model and
 * Studio contract).
 */
import {stableUuid} from "./stable-uuid.js";
import type {UiAction} from "./jsx-ui.js";
import type {AuthoringDiagnostic, JsonPrimitive, JsonValue} from "./types.js";

// Authored values ---------------------------------------------------------------------------

/**
 * A tween's curve: `easeIn`, `easeOut` and `easeInOut` are quadratic;
 * `easeOutCubic`, `easeOutQuint` and `easeOutExpo` start faster and settle
 * longer, in that order; `step` jumps at the end.
 */
export type UiEase = "linear" | "easeIn" | "easeOut" | "easeInOut" | "step" | "easeOutCubic" | "easeOutQuint" | "easeOutExpo";
/** Visual state curves: the quadratic ones, `linear`, `step` and `backOut`, which overshoots a little and settles. */
export type UiStateEase = "linear" | "easeIn" | "easeOut" | "easeInOut" | "step" | "backOut";
/** Milliseconds (`400`), or a string with a unit: `"400ms"`, `"1.5s"`. */
export type UiDuration = number | `${number}ms` | `${number}s`;
/** The way something travels: `slideIn("up")` rises into place. */
export type UiDirection = "up" | "down" | "left" | "right";

export interface UiTiming {
  readonly duration?: UiDuration;
  /** Time to hold the starting look before moving. */
  readonly delay?: UiDuration;
  readonly ease?: UiEase;
}

/** A node's look in author units; anything left out keeps the node's own value. */
export interface UiLook {
  /** 0 (invisible) to 1. */
  readonly opacity?: number;
  /** 1 is the node's own size; a pair scales x and y separately. */
  readonly scale?: number | readonly [x: number, y: number];
  /** Pixels moved from the node's place. */
  readonly offset?: readonly [x: number, y: number];
  /** Degrees, clockwise. */
  readonly rotation?: number;
  /** Colour multiplied over the node, `#RRGGBB` or `#RRGGBBAA`. */
  readonly tint?: string;
}

interface UiPresetBase extends UiTiming {
  /** Start again from the beginning when it ends (only `pulse` loops by default). */
  readonly loop?: boolean;
}
export interface UiFadePreset extends UiPresetBase {readonly preset: "fade"; readonly from?: number; readonly to?: number}
export interface UiSlidePreset extends UiPresetBase {
  readonly preset: "slide";
  /** `in` ends in place, `out` starts in place. */
  readonly mode: "in" | "out";
  readonly direction?: UiDirection;
  /** Pixels travelled. */
  readonly distance?: number;
}
export interface UiScalePreset extends UiPresetBase {readonly preset: "scale"; readonly from?: number; readonly to?: number}
export interface UiPopPreset extends UiPresetBase {
  readonly preset: "pop";
  readonly from?: number;
  /** The size it overshoots to before settling at 1. */
  readonly overshoot?: number;
}
export interface UiShakePreset extends UiPresetBase {
  readonly preset: "shake";
  readonly distance?: number;
  /** Back-and-forth swings. */
  readonly times?: number;
  readonly axis?: "x" | "y";
}
export interface UiPulsePreset extends UiPresetBase {readonly preset: "pulse"; readonly scale?: number}
export interface UiTweenPreset extends UiPresetBase {readonly preset: "tween"; readonly from: UiLook; readonly to: UiLook}

/** One animation of one node. Every field is JSON, so tools can read and write it. */
export type UiAnimationPreset = UiFadePreset | UiSlidePreset | UiScalePreset | UiPopPreset |
  UiShakePreset | UiPulsePreset | UiTweenPreset;
/** One preset, or several played together (each must change different properties). */
export type UiAnimation = UiAnimationPreset | readonly UiAnimationPreset[];

// Presets -----------------------------------------------------------------------------------

type TimingArgument = UiDuration | UiTiming;
const timing = (value: TimingArgument | undefined, options: UiTiming | undefined): UiTiming =>
  typeof value === "object" ? {...value, ...options} : {...(value === undefined ? {} : {duration: value}), ...options};
/** Drops undefined fields, so the authored JSON holds only what was said. */
const definedOnly = <T extends object>(value: object): T =>
  Object.fromEntries(Object.entries(value).filter(([, item]) => item !== undefined)) as T;

/** Defaults shared with PrismatiX Studio's screen effects. */
export const uiMotionDefaults = {
  enter: {duration: 600, ease: "easeOut"},
  exit: {duration: 500, ease: "easeIn"},
  distance: 48,
  scale: 0.92,
} as const;

/** Fades in from invisible: `fadeIn(400)`, `fadeIn({duration: 400, delay: 200})`. */
export function fadeIn(duration?: TimingArgument, options?: UiTiming): UiFadePreset {
  return definedOnly({preset: "fade", from: 0, to: 1, ...uiMotionDefaults.enter, ...timing(duration, options)});
}
/** Fades out to invisible. */
export function fadeOut(duration?: TimingArgument, options?: UiTiming): UiFadePreset {
  return definedOnly({preset: "fade", from: 1, to: 0, ...uiMotionDefaults.exit, ...timing(duration, options)});
}
/** Fades between two opacities. */
export function fade(options: UiTiming & {readonly from?: number; readonly to?: number; readonly loop?: boolean}): UiFadePreset {
  return definedOnly({preset: "fade", from: 0, to: 1, ...uiMotionDefaults.enter, ...options});
}
/** Moves into place travelling `direction` (from 48px away by default). */
export function slideIn(direction: UiDirection = "up",
  options?: UiTiming & {readonly distance?: number}): UiSlidePreset {
  return definedOnly({preset: "slide", mode: "in", direction, distance: uiMotionDefaults.distance,
    ...uiMotionDefaults.enter, ...options});
}
/** Moves out of place travelling `direction`. */
export function slideOut(direction: UiDirection = "down",
  options?: UiTiming & {readonly distance?: number}): UiSlidePreset {
  return definedOnly({preset: "slide", mode: "out", direction, distance: uiMotionDefaults.distance,
    ...uiMotionDefaults.exit, ...options});
}
/** Grows into its own size from `from` (0.92). */
export function scaleIn(options?: UiTiming & {readonly from?: number}): UiScalePreset {
  const {from = uiMotionDefaults.scale, ...rest} = options ?? {};
  return definedOnly({preset: "scale", from, to: 1, ...uiMotionDefaults.enter, ...rest});
}
/** Shrinks from its own size to `to` (0.92). */
export function scaleOut(options?: UiTiming & {readonly to?: number}): UiScalePreset {
  const {to = uiMotionDefaults.scale, ...rest} = options ?? {};
  return definedOnly({preset: "scale", from: 1, to, ...uiMotionDefaults.exit, ...rest});
}
/** Pops in: grows from `from` (0.6) past its size to `overshoot` (1.08), then settles. */
export function pop(options?: UiTiming & {readonly from?: number; readonly overshoot?: number}): UiPopPreset {
  return definedOnly({preset: "pop", from: 0.6, overshoot: 1.08, duration: 400, ease: "easeOut", ...options});
}
/** Shakes side to side (`axis: "y"` for up and down), calming down as it ends. */
export function shake(options?: UiTiming & {readonly distance?: number; readonly times?: number;
  readonly axis?: "x" | "y"}): UiShakePreset {
  return definedOnly({preset: "shake", distance: 8, times: 3, axis: "x", duration: 400, ease: "easeInOut", ...options});
}
/** Breathes: grows to `scale` (1.05) and back, looping until the state changes. */
export function pulse(options?: UiTiming & {readonly scale?: number; readonly loop?: boolean}): UiPulsePreset {
  return definedOnly({preset: "pulse", scale: 1.05, loop: true, duration: 1200, ease: "easeInOut", ...options});
}
/** Any change of look: `tween({opacity: 0, scale: 0.9}, {opacity: 1, scale: 1}, {duration: 300})`. */
export function tween(from: UiLook, to: UiLook, options?: UiTiming & {readonly loop?: boolean}): UiTweenPreset {
  return definedOnly({preset: "tween", from, to, duration: 300, ease: "easeOut", ...options});
}

// Behaviour steps ---------------------------------------------------------------------------

/** Waits before the next step. */
export interface UiWaitStep {readonly wait: UiDuration}
/** Switches the scene's state machine to a state (blending over `blend`). */
export interface UiGoToStep {readonly goTo: string; readonly blend?: UiDuration}
/** Plays a state's animation; with `wait` the next step starts when it ends. */
export interface UiPlayStep {readonly play: string; readonly wait?: boolean}
/** Fires a trigger of the scene's state machine (see `next.on`). */
export interface UiFireStep {readonly fire: string}
/** Sets a bool or number parameter of the scene's state machine. */
export interface UiSetParamStep {readonly setParam: string; readonly value: boolean | number}
/** Sets a game variable. */
export interface UiSetVarStep {readonly setVar: string; readonly value: JsonPrimitive}
/** Runs a UI action by id; with `wait` the next step starts when it completes. */
export interface UiRunStep {
  readonly run: string;
  readonly arguments?: Readonly<Record<string, JsonValue>>;
  readonly wait?: boolean;
}
/** Compares a game variable: `{var: "met", is: true}` or `{var: "love", op: ">=", value: 3}`. */
export interface UiVariableTest {
  readonly var: string;
  readonly is?: JsonPrimitive;
  readonly op?: "==" | "!=" | "<" | "<=" | ">" | ">=";
  readonly value?: JsonPrimitive;
}
export interface UiWhenStep {readonly if: UiVariableTest; readonly then: UiSteps; readonly else?: UiSteps}
/** One thing a behaviour does. A plain UI action (such as `actions.screen.title`) is a step too. */
export type UiStep = UiAction | UiRunStep | UiWaitStep | UiGoToStep | UiPlayStep | UiFireStep |
  UiSetParamStep | UiSetVarStep | UiWhenStep;
export type UiSteps = UiStep | readonly UiStep[];

export const wait = (duration: UiDuration): UiWaitStep => ({wait: duration});
export const goTo = (state: string, options?: {readonly blend?: UiDuration}): UiGoToStep =>
  definedOnly<UiGoToStep>({goTo: state, blend: options?.blend});
export const play = (state: string, options?: {readonly wait?: boolean}): UiPlayStep =>
  definedOnly<UiPlayStep>({play: state, wait: options?.wait});
export const fire = (trigger: string): UiFireStep => ({fire: trigger});
export const setParam = (name: string, value: boolean | number): UiSetParamStep => ({setParam: name, value});
export const setVar = (name: string, value: JsonPrimitive): UiSetVarStep => ({setVar: name, value});
export function run(action: string | UiAction, options?: {readonly arguments?: Readonly<Record<string, JsonValue>>;
  readonly wait?: boolean}): UiRunStep {
  const id = typeof action === "string" ? action : action.id;
  const args = {...(typeof action === "string" ? {} : action.arguments), ...options?.arguments};
  return definedOnly<UiRunStep>({run: id, arguments: Object.keys(args).length === 0 ? undefined : args, wait: options?.wait});
}
export const when = (test: UiVariableTest, then: UiSteps, otherwise?: UiSteps): UiWhenStep =>
  definedOnly<UiWhenStep>({if: test, then, else: otherwise});

/** Control signals a node can react to with `on`. */
export type UiSignal = "clicked" | "pointerEntered" | "pointerExited" | "pointerDown" | "pointerUp" |
  "focusEntered" | "focusExited" | "scrolled" | "activated";
export type UiHandlers = Readonly<Partial<Record<UiSignal, UiSteps>>>;

// Visual states -----------------------------------------------------------------------------

/** The interaction states a node can style: `idle` is the node as authored. */
export type UiInteractionState = "idle" | "hover" | "pressed" | "focus";
export type UiInteractionStates = Readonly<Partial<Record<UiInteractionState, UiLook>>>;
export interface UiStateTransition {readonly duration?: UiDuration; readonly ease?: UiStateEase}

// State machine -----------------------------------------------------------------------------

export type UiParamDefault = "trigger" | boolean | number;
export interface UiCompare {
  readonly gt?: number; readonly gte?: number; readonly lt?: number; readonly lte?: number;
  readonly not?: boolean | number;
}
export type UiCondition = Readonly<Record<string, boolean | number | UiCompare>>;

/** A way out of a state. Give it exactly one reason: `after`, `atEnd`, `on`, or `if` (`on`/`if` may join `atEnd`). */
export interface UiNext<S extends string = string> {
  readonly to: S;
  /** Time spent in the state (counted after its `onEnter` steps). */
  readonly after?: UiDuration;
  /** When the state's animation has finished. */
  readonly atEnd?: boolean;
  /** When this trigger fires (`fire("skip")`); triggers are declared on first use. */
  readonly on?: string;
  /** While the parameters match: `{hovered: true}`, `{volume: {gt: 0.5}}`. */
  readonly if?: UiCondition;
  /** Cross-fade time into the next state. */
  readonly blend?: UiDuration;
  /** Higher wins when several ways out match at once. */
  readonly priority?: number;
}

export interface UiMachineState<S extends string = string> {
  /** What plays, by node name: `{Logo: fadeIn(600), Title: [fadeIn(), slideIn("up")]}`. */
  readonly play?: Readonly<Record<string, UiAnimation>>;
  /** Where to go next. A bare state name means "when the animation ends". */
  readonly next?: S | UiNext<S> | readonly (S | UiNext<S>)[];
  /** Steps run each time the state is entered. */
  readonly onEnter?: UiSteps;
  /** Steps run when the state's animation finishes (not for looping states). */
  readonly onEnd?: UiSteps;
}

/** Layout for tools; the Player ignores it. */
export interface UiMachineEditor {
  readonly positions?: Readonly<Record<string, readonly [x: number, y: number]>>;
}

export interface UiStateMachine<S extends string = string> {
  readonly format: "PrismatiXStateMachine";
  readonly version: 1;
  readonly initial: S;
  readonly params?: Readonly<Record<string, UiParamDefault>>;
  readonly states: Readonly<Record<S, UiMachineState<S | "exit">>>;
  /** Ways out of every state, such as `{on: "skip", to: "out"}`. */
  readonly any?: readonly UiNext<S | "exit">[];
  readonly editor?: UiMachineEditor;
}

/**
 * A scene's animation states and how it moves between them. Ways out may
 * also lead to `exit`, the state that nodes' `exit` animations make.
 */
export function stateMachine<const S extends string>(definition: {
  readonly initial: NoInfer<S>;
  readonly params?: Readonly<Record<string, UiParamDefault>>;
  readonly states: Readonly<Record<S, UiMachineState<NoInfer<S> | "exit">>>;
  readonly any?: readonly UiNext<NoInfer<S> | "exit">[];
  readonly editor?: UiMachineEditor;
}): UiStateMachine<S> {
  return definedOnly({format: "PrismatiXStateMachine", version: 1, ...definition}) as UiStateMachine<S>;
}

export function isUiStateMachine(value: unknown): value is UiStateMachine {
  return typeof value === "object" && value !== null && !Array.isArray(value) &&
    (value as {format?: unknown}).format === "PrismatiXStateMachine";
}

// Lowering ----------------------------------------------------------------------------------

/** What the JSX lowering hands over for each canonical node. */
export interface UiMotionNode {
  readonly index: number;
  readonly id: string;
  readonly name: string;
  readonly kind: string;
  readonly animate?: unknown;
  readonly exit?: unknown;
  readonly states?: unknown;
  readonly transition?: unknown;
  readonly on?: unknown;
}

export interface UiMotionInput {
  readonly documentId: string;
  readonly rootId: string;
  readonly format: "scene" | "component";
  readonly path?: string;
  readonly nodes: readonly UiMotionNode[];
  readonly animations?: unknown;
  readonly behaviorGraph?: {readonly nodes: readonly JsonValue[]; readonly links: readonly JsonValue[];
    readonly groups: readonly JsonValue[]};
  readonly behaviorTriggers?: readonly JsonValue[];
  readonly visualStateGroups?: readonly JsonValue[];
}

export interface UiMotionOutput {
  readonly animations?: JsonValue;
  readonly behaviorGraph: {readonly nodes: JsonValue[]; readonly links: JsonValue[]; readonly groups: JsonValue[]};
  readonly behaviorTriggers: JsonValue[];
  readonly visualStateGroups: JsonValue[];
  readonly diagnostics: AuthoringDiagnostic[];
}

type Json = JsonValue;
type JsonObject = {[key: string]: JsonValue};

const identifier = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;
const colorPattern = /^#(?:[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$/u;
const eases: readonly string[] = ["linear", "easeIn", "easeOut", "easeInOut", "step", "easeOutCubic", "easeOutQuint",
  "easeOutExpo"];
// A state transition's curves (a different set: the Player's visual states).
const stateEases: readonly string[] = ["linear", "easeIn", "easeOut", "easeInOut", "step", "backOut"];
const signals: readonly string[] = ["clicked", "pointerEntered", "pointerExited", "pointerDown", "pointerUp",
  "focusEntered", "focusExited", "scrolled", "activated"];
const interactionStates: readonly string[] = ["idle", "hover", "pressed", "focus"];
const lookKeys: readonly string[] = ["opacity", "scale", "offset", "rotation", "tint"];

class Report {
  readonly list: AuthoringDiagnostic[] = [];
  constructor(private readonly path: string | undefined) {}
  add(severity: "error" | "warning", code: string, message: string, where: string, hint?: string): void {
    this.list.push({severity, code, message, ...(this.path === undefined ? {} : {path: this.path}),
      details: where, ...(hint === undefined ? {} : {hint})});
  }
  error(code: string, message: string, where: string, hint?: string): void {
    this.add("error", code, message, where, hint);
  }
  warn(code: string, message: string, where: string, hint?: string): void {
    this.add("warning", code, message, where, hint);
  }
}

const isObject = (value: unknown): value is Readonly<Record<string, unknown>> =>
  typeof value === "object" && value !== null && !Array.isArray(value);
const isJsonObject = (value: JsonValue): value is JsonObject => isObject(value);
const list = <T>(value: T | readonly T[] | undefined): readonly T[] =>
  value === undefined ? [] : Array.isArray(value) ? value as readonly T[] : [value as T];
const round = (value: number): number => Number(value.toFixed(6));
const vec2 = (x: number, y: number): Json => ({type: "vec2", x: round(x), y: round(y)});

/** Seconds from an authored duration, or undefined after reporting why not. */
function seconds(value: unknown, where: string, report: Report): number | undefined {
  let milliseconds: number | undefined;
  if (typeof value === "number") milliseconds = value;
  else if (typeof value === "string") {
    const match = /^\s*(-?\d+(?:\.\d+)?)\s*(ms|s)\s*$/u.exec(value);
    if (match !== null) milliseconds = Number(match[1]) * (match[2] === "s" ? 1000 : 1);
  }
  if (milliseconds === undefined || !Number.isFinite(milliseconds)) {
    report.error("PXSDKUIANIM1001", `${where} is not a duration: ${JSON.stringify(value)}`, where,
      "Write milliseconds (400) or a string with a unit (\"400ms\", \"1.5s\").");
    return undefined;
  }
  if (milliseconds < 0) {
    report.error("PXSDKUIANIM1001", `${where} cannot be negative (${JSON.stringify(value)})`, where,
      "Durations and delays count forward from 0; use 0 for \"at once\".");
    return undefined;
  }
  return milliseconds / 1000;
}

function ease(value: unknown, fallback: string, where: string, report: Report, allowed = eases): string {
  if (value === undefined) return fallback;
  if (typeof value === "string" && allowed.includes(value)) return value;
  report.error("PXSDKUIANIM1002", `${where} is not a curve: ${JSON.stringify(value)}`, where,
    `Use one of ${allowed.map((item) => `"${item}"`).join(", ")}.`);
  return fallback;
}

function finite(value: unknown, fallback: number, where: string, report: Report,
  range?: readonly [number, number]): number {
  if (value === undefined) return fallback;
  if (typeof value !== "number" || !Number.isFinite(value) ||
      (range !== undefined && (value < range[0] || value > range[1]))) {
    report.error("PXSDKUIANIM1004", `${where} must be a number${range === undefined ? "" :
      ` from ${range[0]} to ${range[1]}`}: ${JSON.stringify(value)}`, where);
    return fallback;
  }
  return value;
}

interface LookValue {readonly property: string; readonly value: Json}

/** Runtime properties and values of an authored look. */
function lookValues(look: unknown, where: string, report: Report): LookValue[] {
  if (!isObject(look)) {
    report.error("PXSDKUIANIM1004", `${where} must be a look such as {opacity: 1, scale: 1.05}`, where);
    return [];
  }
  const result: LookValue[] = [];
  for (const [key, value] of Object.entries(look)) {
    const at = `${where}.${key}`;
    if (value === undefined) continue;
    if (key === "opacity") result.push({property: "opacity", value: round(finite(value, 1, at, report, [0, 1]))});
    else if (key === "rotation") result.push({property: "rotation", value: round(finite(value, 0, at, report))});
    else if (key === "scale") {
      const pair = Array.isArray(value) ? value as unknown[] : [value, value];
      if (pair.length !== 2) report.error("PXSDKUIANIM1004", `${at} must be a number or [x, y]`, at);
      result.push({property: "scale", value: vec2(finite(pair[0], 1, at, report), finite(pair[1], 1, at, report))});
    } else if (key === "offset") {
      const pair = Array.isArray(value) ? value as unknown[] : [];
      if (pair.length !== 2) report.error("PXSDKUIANIM1004", `${at} must be [x, y] in pixels`, at);
      result.push({property: "translation", value: vec2(finite(pair[0], 0, at, report), finite(pair[1], 0, at, report))});
    } else if (key === "tint") {
      if (typeof value !== "string" || !colorPattern.test(value))
        report.error("PXSDKUIANIM1004", `${at} must be #RRGGBB or #RRGGBBAA`, at);
      else result.push({property: "modulate", value: {type: "color", value: value.length === 7 ? `${value}FF` : value}});
    } else {
      report.error("PXSDKUIANIM1004", `${where} has no ${key}`, at,
        `A look sets ${lookKeys.join(", ")}.`);
    }
  }
  return result;
}

/** The value a property rests at when a look leaves it out. */
const restValue: Readonly<Record<string, Json>> = {
  opacity: 1, rotation: 0, scale: vec2(1, 1), translation: vec2(0, 0), modulate: {type: "color", value: "#FFFFFFFF"},
};

interface Key {readonly time: number; readonly value: Json; readonly easing: string}
interface Track {readonly property: string; readonly keys: Key[]}
interface Motion {readonly tracks: Track[]; readonly end: number; readonly loop: boolean}

/** From `a` to `b` after `delay`, both keys carrying the curve (the second one is the one that plays). */
function segment(a: Json, b: Json, delay: number, duration: number, curve: string): Key[] {
  const keys: Key[] = [];
  if (delay > 0) keys.push({time: 0, value: a, easing: "linear"});
  keys.push({time: round(delay), value: a, easing: curve}, {time: round(delay + duration), value: b, easing: curve});
  return keys;
}

const presetKinds: readonly string[] = ["fade", "slide", "scale", "pop", "shake", "pulse", "tween"];

/** The tracks one authored preset plays. */
function presetMotion(preset: unknown, phase: "enter" | "exit", where: string, report: Report): Motion | undefined {
  if (!isObject(preset) || typeof preset.preset !== "string" || !presetKinds.includes(preset.preset)) {
    report.error("PXSDKUIANIM1003", `${where} is not an animation preset`, where,
      "Use fadeIn(), fadeOut(), slideIn(), slideOut(), scaleIn(), scaleOut(), pop(), shake(), pulse() or tween().");
    return undefined;
  }
  const kind = preset.preset;
  const defaults = kind === "pop" || kind === "shake" ? {duration: 400, ease: kind === "pop" ? "easeOut" : "easeInOut"}
    : kind === "pulse" ? {duration: 1200, ease: "easeInOut"}
      : kind === "tween" ? {duration: 300, ease: "easeOut"} : uiMotionDefaults[phase];
  const duration = seconds(preset.duration ?? defaults.duration, `${where}.duration`, report) ?? 0;
  const delay = seconds(preset.delay ?? 0, `${where}.delay`, report) ?? 0;
  const curve = ease(preset.ease, defaults.ease, `${where}.ease`, report);
  const loop = preset.loop === undefined ? kind === "pulse" : preset.loop === true;
  if (preset.loop !== undefined && typeof preset.loop !== "boolean")
    report.error("PXSDKUIANIM1004", `${where}.loop must be true or false`, `${where}.loop`);
  const end = round(delay + duration);
  const centre: Track = {property: "pivot", keys: [{time: 0, value: vec2(0.5, 0.5), easing: "linear"}]};
  const at = (field: string) => `${where}.${field}`;
  switch (kind) {
    case "fade": {
      const from = finite(preset.from, phase === "enter" ? 0 : 1, at("from"), report, [0, 1]);
      const to = finite(preset.to, phase === "enter" ? 1 : 0, at("to"), report, [0, 1]);
      return {tracks: [{property: "opacity", keys: segment(from, to, delay, duration, curve)}], end, loop};
    }
    case "slide": {
      const mode = preset.mode === "out" ? "out" : "in";
      if (preset.mode !== "in" && preset.mode !== "out")
        report.error("PXSDKUIANIM1004", `${at("mode")} must be "in" or "out"`, at("mode"));
      const direction = preset.direction ?? (mode === "in" ? "up" : "down");
      if (!["up", "down", "left", "right"].includes(direction as string))
        report.error("PXSDKUIANIM1004", `${at("direction")} must be "up", "down", "left" or "right"`, at("direction"));
      const distance = finite(preset.distance, uiMotionDefaults.distance, at("distance"), report);
      const toward: Record<string, [number, number]> = {up: [0, -distance], down: [0, distance],
        left: [-distance, 0], right: [distance, 0]};
      const [x, y] = toward[direction as string] ?? [0, -distance];
      // Rising into place starts below it; rising out of place ends above it.
      const moved = mode === "in" ? vec2(-x, -y) : vec2(x, y);
      const [a, b] = mode === "in" ? [moved, vec2(0, 0)] : [vec2(0, 0), moved];
      return {tracks: [{property: "translation", keys: segment(a, b, delay, duration, curve)}], end, loop};
    }
    case "scale": {
      const from = finite(preset.from, phase === "enter" ? uiMotionDefaults.scale : 1, at("from"), report);
      const to = finite(preset.to, phase === "enter" ? 1 : uiMotionDefaults.scale, at("to"), report);
      return {tracks: [{property: "scale", keys: segment(vec2(from, from), vec2(to, to), delay, duration, curve)},
        centre], end, loop};
    }
    case "pop": {
      const from = finite(preset.from, 0.6, at("from"), report);
      const overshoot = finite(preset.overshoot, 1.08, at("overshoot"), report);
      const keys = segment(vec2(from, from), vec2(overshoot, overshoot), delay, duration * 0.7, curve);
      keys.push({time: end, value: vec2(1, 1), easing: "easeInOut"});
      return {tracks: [{property: "scale", keys}, centre], end, loop};
    }
    case "shake": {
      const distance = finite(preset.distance, 8, at("distance"), report);
      const times = Math.round(finite(preset.times, 3, at("times"), report, [1, 20]));
      const axis = preset.axis === "y" ? "y" : "x";
      if (preset.axis !== undefined && preset.axis !== "x" && preset.axis !== "y")
        report.error("PXSDKUIANIM1004", `${at("axis")} must be "x" or "y"`, at("axis"));
      const swings = times * 2;
      const keys: Key[] = delay > 0 ? [{time: 0, value: vec2(0, 0), easing: "linear"}] : [];
      keys.push({time: round(delay), value: vec2(0, 0), easing: curve});
      for (let index = 1; index <= swings; index += 1) {
        // Each swing a little smaller, so it settles instead of stopping dead.
        const amount = distance * (1 - (index - 1) / swings) * (index % 2 === 1 ? -1 : 1);
        keys.push({time: round(delay + duration * index / (swings + 1)),
          value: axis === "x" ? vec2(amount, 0) : vec2(0, amount), easing: curve});
      }
      keys.push({time: end, value: vec2(0, 0), easing: curve});
      return {tracks: [{property: "translation", keys}], end, loop};
    }
    case "pulse": {
      const scale = finite(preset.scale, 1.05, at("scale"), report);
      const keys = segment(vec2(1, 1), vec2(scale, scale), delay, duration / 2, curve);
      keys.push({time: end, value: vec2(1, 1), easing: curve});
      return {tracks: [{property: "scale", keys}, centre], end, loop};
    }
    default: {
      const from = lookValues(preset.from, at("from"), report);
      const to = lookValues(preset.to, at("to"), report);
      const properties = [...new Set([...from, ...to].map((item) => item.property))];
      const tracks = properties.map((property) => {
        const a = from.find((item) => item.property === property)?.value ?? restValue[property]!;
        const b = to.find((item) => item.property === property)?.value ?? restValue[property]!;
        return {property, keys: segment(a, b, delay, duration, curve)};
      });
      if (tracks.some((track) => track.property === "scale")) tracks.push(centre);
      return {tracks, end, loop};
    }
  }
}

/** A state's clip: every node's presets, merged and checked for clashes. */
function stateClip(plays: readonly {readonly nodeId: string; readonly animation: unknown; readonly where: string}[],
  phase: "enter" | "exit", stateWhere: string, report: Report):
  {tracks: {nodeId: string; property: string; keys: Key[]}[]; duration: number; loop: boolean} {
  const tracks: {nodeId: string; property: string; keys: Key[]}[] = [];
  let duration = 0;
  const loops = new Set<boolean>();
  for (const {nodeId, animation, where} of plays) {
    const presets = list(animation as UiAnimation | undefined);
    presets.forEach((preset, index) => {
      const at = Array.isArray(animation) ? `${where}[${index}]` : where;
      const motion = presetMotion(preset, phase, at, report);
      if (motion === undefined) return;
      duration = Math.max(duration, motion.end);
      loops.add(motion.loop);
      for (const track of motion.tracks) {
        const existing = tracks.find((item) => item.nodeId === nodeId && item.property === track.property);
        if (existing === undefined) tracks.push({nodeId, ...track});
        else if (track.property !== "pivot")
          report.error("PXSDKUIANIM1007", `${at} changes ${track.property === "translation" ? "the offset" :
            track.property} of a node another animation in this state already changes`, at,
          "Give each property one animation per state, or move one of them to another state.");
      }
    });
  }
  if (loops.size > 1)
    report.error("PXSDKUIANIM1008", `${stateWhere} mixes looping and one-shot animations`, stateWhere,
      "A state's animations loop together; put the looping one (such as pulse()) in a state of its own.");
  // Every key must lie within the clip, which ends when its longest animation does.
  return {tracks, duration: round(duration), loop: loops.has(true)};
}

const edgeCases: Readonly<Record<string, string>> = {gt: "greater", gte: "greaterEqual", lt: "less", lte: "lessEqual",
  not: "notEqual"};

interface ParamInfo {type: "trigger" | "bool" | "number"; defaultValue: Json; declared: boolean}

/** Compiles the authored machine plus any node `animate`/`exit` into the runtime `animations` block. */
class MachineLowering {
  readonly params = new Map<string, ParamInfo>();
  readonly stateNames: string[] = [];
  readonly stateHandlers: {state: string; onEnter: UiStep[]; after?: {seconds: number; to: string; blend?: number;
    where: string}; onEnd: UiStep[]; where: string}[] = [];
  private readonly referenced = new Set<string>();

  constructor(private readonly input: UiMotionInput, private readonly report: Report,
    private readonly nodeNamed: (name: string, where: string) => string | undefined) {}

  /** The authored machine merged with node animate/exit, or undefined when there is none. */
  lower(machine: UiStateMachine | undefined, nodeMotions: {enter: {nodeId: string; animation: unknown; where: string}[];
    exit: {nodeId: string; animation: unknown; where: string}[]}): Json | undefined {
    const report = this.report;
    const hasNodeMotion = nodeMotions.enter.length > 0 || nodeMotions.exit.length > 0;
    if (machine === undefined && !hasNodeMotion) return undefined;
    const states = new Map<string, UiMachineState & {plays: {nodeId: string; animation: unknown; where: string}[]}>();
    const where = "animations";
    if (machine !== undefined) {
      if (!isObject(machine.states) || Object.keys(machine.states).length === 0)
        report.error("PXSDKUIANIM1010", "The state machine has no states", `${where}.states`,
          "Add at least one state, such as {states: {idle: {}}}.");
      for (const [name, state] of Object.entries(isObject(machine.states) ? machine.states : {})) {
        const at = `${where}.states.${name}`;
        if (!identifier.test(name))
          report.error("PXSDKUIANIM1013", `State name "${name}" is not a plain name`, at,
            "Use letters, digits, '.', '_' or '-', starting with a letter or digit.");
        if (!isObject(state)) {
          report.error("PXSDKUIANIM1013", `${at} must be an object`, at);
          continue;
        }
        const plays: {nodeId: string; animation: unknown; where: string}[] = [];
        if (state.play !== undefined) {
          if (!isObject(state.play)) report.error("PXSDKUIANIM1005", `${at}.play must map node names to animations`,
            `${at}.play`, "For example play: {Logo: fadeIn(600)}.");
          else for (const [nodeName, animation] of Object.entries(state.play)) {
            const nodeId = this.nodeNamed(nodeName, `${at}.play.${nodeName}`);
            if (nodeId !== undefined) plays.push({nodeId, animation, where: `${at}.play.${nodeName}`});
          }
        }
        states.set(name, {...state as UiMachineState, plays});
      }
    }
    // Node animate joins the state the scene opens in (`enter` without a
    // machine); exit joins `exit`, the state hosts such as splashes play last.
    const initial = typeof machine?.initial === "string" ? machine.initial : "enter";
    const openState = machine !== undefined && states.has(initial) ? initial : "enter";
    for (const [name, motions] of [[openState, nodeMotions.enter], ["exit", nodeMotions.exit]] as const) {
      if (motions.length === 0 && !(name === "enter" && hasNodeMotion && machine === undefined)) continue;
      const existing = states.get(name);
      if (existing === undefined) states.set(name, {plays: [...motions]});
      else existing.plays.push(...motions);
    }
    if (!states.has(initial))
      report.error("PXSDKUIANIM1010", `initial names a state that does not exist: "${initial}"`, `${where}.initial`,
        `Use one of ${[...states.keys()].map((item) => `"${item}"`).join(", ") || "the states you declare"}.`);

    // Parameters: declared ones first, then triggers on first use.
    for (const [name, value] of Object.entries(isObject(machine?.params) ? machine!.params! : {})) {
      const at = `${where}.params.${name}`;
      if (!identifier.test(name)) report.error("PXSDKUIANIM1016", `Parameter name "${name}" is not a plain name`, at);
      if (value === "trigger") this.params.set(name, {type: "trigger", defaultValue: false, declared: true});
      else if (typeof value === "boolean") this.params.set(name, {type: "bool", defaultValue: value, declared: true});
      else if (typeof value === "number" && Number.isFinite(value))
        this.params.set(name, {type: "number", defaultValue: value, declared: true});
      else report.error("PXSDKUIANIM1016", `${at} must be "trigger", true/false, or a number`, at,
        "The value is the parameter's starting value; \"trigger\" declares a one-shot trigger.");
    }

    this.stateNames.push(...states.keys());
    const stateIds = new Map(this.stateNames.map((name) => [name, this.id(`state/${name}`)]));
    const clips: Json[] = [];
    const stateJson: Json[] = [];
    const transitions: Json[] = [];
    const reach = new Map<string, Set<string>>();
    const looping = new Map<string, boolean>();
    this.stateNames.forEach((name, index) => {
      const state = states.get(name)!;
      const at = `${where}.states.${name}`;
      const phase = name === "exit" ? "exit" : "enter";
      const clip = stateClip(state.plays, phase, at, report);
      looping.set(name, clip.loop);
      const clipId = this.id(`clip/${name}`);
      clips.push({id: clipId, name, duration: clip.duration, loop: clip.loop,
        tracks: clip.tracks.map((track) => {
          const trackSeed = `clip/${name}/track/${track.nodeId}/${track.property}`;
          return {id: this.id(trackSeed), nodeId: track.nodeId, property: track.property,
            keys: track.keys.map((key, keyIndex) => ({id: this.id(`${trackSeed}/key/${keyIndex}`), time: key.time,
              value: key.value, easing: key.easing, interpolation: "linear"}))};
        })});
      const position = machine?.editor?.positions?.[name];
      const [x, y] = Array.isArray(position) && position.length === 2 &&
        position.every((value) => typeof value === "number" && Number.isFinite(value)) ? position : [index * 240, 0];
      stateJson.push({id: stateIds.get(name)!, name, clipId, position: {x, y}});
    });
    const timers = new Map<string, {seconds: number; to: string; blend?: number; where: string}>();
    this.stateNames.forEach((name) => {
      const state = states.get(name)!;
      const at = `${where}.states.${name}`;
      const targets = new Set<string>();
      reach.set(name, targets);
      const nexts = list(state.next as string | UiNext | readonly (string | UiNext)[] | undefined);
      let timer: {seconds: number; to: string; blend?: number; where: string} | undefined;
      nexts.forEach((next, index) => {
        const nextAt = Array.isArray(state.next) ? `${at}.next[${index}]` : `${at}.next`;
        const authored: UiNext = typeof next === "string" ? {to: next, atEnd: true} : next as UiNext;
        const lowered = this.transition(authored, name, index, nextAt, stateIds, looping.get(name) ?? false);
        if (lowered === undefined) return;
        targets.add(authored.to);
        if ("timer" in lowered) {
          if (timer !== undefined)
            report.error("PXSDKUIANIM1019", `${nextAt} is a second after timer in state "${name}"`, nextAt,
              "A state has one timer; the shorter one would always win.");
          timer = lowered.timer;
        } else transitions.push(lowered.json);
      });
      if (timer !== undefined) timers.set(name, timer);
    });
    const anyTargets = new Set<string>();
    list(machine?.any).forEach((next, index) => {
      const at = `${where}.any[${index}]`;
      if (!isObject(next)) {
        report.error("PXSDKUIANIM1011", `${at} must be {on, to} or {if, to}`, at);
        return;
      }
      if (next.after !== undefined || next.atEnd !== undefined) {
        report.error("PXSDKUIANIM1014", `${at} cannot use after or atEnd`, at,
          "Ways out of every state react to on or if; timers and ends belong to one state.");
        return;
      }
      const lowered = this.transition(next as UiNext, null, index, at, stateIds, false);
      if (lowered !== undefined && !("timer" in lowered)) {
        transitions.push(lowered.json);
        anyTargets.add((next as UiNext).to);
      }
    });
    // Steps last: they may fire triggers that any state's next declares.
    this.stateNames.forEach((name) => {
      const state = states.get(name)!;
      const at = `${where}.states.${name}`;
      const timer = timers.get(name);
      const onEnter = this.steps(state.onEnter, `${at}.onEnter`);
      const onEnd = this.steps(state.onEnd, `${at}.onEnd`);
      if (onEnd.length > 0 && looping.get(name))
        report.error("PXSDKUIANIM1017", `${at}.onEnd never runs: the state's animation loops`, `${at}.onEnd`,
          "Use onEnter, or a next with after, in a looping state.");
      if (onEnter.length > 0 || onEnd.length > 0 || timer !== undefined)
        this.stateHandlers.push({state: name, onEnter, onEnd, where: at, ...(timer === undefined ? {} : {after: timer})});
    });

    // Reachability: from the initial state through ways out and goTo/play steps.
    const reached = new Set<string>([initial, ...anyTargets, ...this.referenced]);
    // The splash and screen hosts drive "exit" by name.
    if (states.has("exit")) reached.add("exit");
    for (const handler of this.stateHandlers) if (handler.after) reach.get(handler.state)?.add(handler.after.to);
    const queue = [...reached];
    while (queue.length > 0) {
      for (const next of reach.get(queue.pop()!) ?? []) if (!reached.has(next)) {
        reached.add(next);
        queue.push(next);
      }
    }
    this.pendingReachability = {reached, where};
    const parameters: Json[] = [...this.params.entries()].map(([name, info]) => ({
      id: this.id(`param/${name}`), name, type: info.type, defaultValue: info.defaultValue}));
    return {clips, stateMachine: {entryStateId: stateIds.get(initial) ?? stateIds.values().next().value ?? this.id("state/"),
      parameters, states: stateJson, transitions}};
  }

  private pendingReachability: {reached: Set<string>; where: string} | undefined;

  /** Warns about states nothing leads to; call after every step in the document was read. */
  checkReachability(): void {
    if (this.pendingReachability === undefined) return;
    const {reached, where} = this.pendingReachability;
    for (const name of this.stateNames) {
      if (reached.has(name) || this.referenced.has(name)) continue;
      this.report.warn("PXSDKUIANIM1012", `State "${name}" is unreachable`, `${where}.states.${name}`,
        `Lead to it with next or any, or a goTo("${name}") step; remove it if it is unused.`);
    }
  }

  id(seed: string): string {
    return stableUuid(this.input.documentId, `animation/${seed}`);
  }

  /** Takes the states and parameters of a hand-written block, so steps can be checked against it. */
  adoptRaw(block: unknown): void {
    const machine = isObject(block) && isObject(block.stateMachine) ? block.stateMachine : {};
    for (const state of Array.isArray(machine.states) ? machine.states : [])
      if (isObject(state) && typeof state.name === "string") {
        this.stateNames.push(state.name);
        this.referenced.add(state.name);
      }
    for (const parameter of Array.isArray(machine.parameters) ? machine.parameters : [])
      if (isObject(parameter) && typeof parameter.name === "string" &&
          (parameter.type === "trigger" || parameter.type === "bool" || parameter.type === "number"))
        this.params.set(parameter.name, {type: parameter.type, defaultValue: parameter.defaultValue as Json, declared: true});
  }

  /** Records a state that a step travels to, and checks that it exists. */
  noteState(name: unknown, where: string): void {
    if (typeof name !== "string" || !this.stateNames.includes(name)) {
      this.report.error("PXSDKUIANIM1032", `${where} names a state that does not exist: ${JSON.stringify(name)}`,
        where, this.stateNames.length === 0 ? "Add an animations={stateMachine({...})} or animate/exit to the scene."
          : `Use one of ${this.stateNames.map((item) => `"${item}"`).join(", ")}.`);
      return;
    }
    this.referenced.add(name);
  }

  /** The type of a parameter a step sets, declaring triggers it fires on first use. */
  param(name: unknown, kind: "trigger" | "value", value: unknown, where: string): void {
    if (typeof name !== "string" || !identifier.test(name)) {
      this.report.error("PXSDKUIANIM1033", `${where} must name a state machine parameter`, where);
      return;
    }
    const info = this.params.get(name);
    if (info === undefined) {
      this.report.error("PXSDKUIANIM1033", `${where} names a parameter that does not exist: "${name}"`, where,
        kind === "trigger" ? `Use it in a next: {on: "${name}", to: ...}, or declare params: {${name}: "trigger"}.`
          : `Declare it with its starting value: params: {${name}: ${JSON.stringify(value ?? false)}}.`);
      return;
    }
    if (kind === "trigger" && info.type !== "trigger")
      this.report.error("PXSDKUIANIM1033", `${where} fires "${name}", which is a ${info.type} parameter`, where,
        `Use setParam("${name}", value) for a ${info.type} parameter.`);
    if (kind === "value" && (info.type === "trigger" || (info.type === "bool" ? typeof value !== "boolean"
      : typeof value !== "number" || !Number.isFinite(value))))
      this.report.error("PXSDKUIANIM1033", `${where} gives "${name}" a ${typeof value} but it is a ${info.type}`,
        where, info.type === "trigger" ? `Use fire("${name}").`
          : `Give it ${info.type === "bool" ? "true or false" : "a number"}: setParam("${name}", ${JSON.stringify(info.defaultValue)}).`);
  }

  private transition(next: UiNext, from: string | null, index: number, where: string, stateIds: Map<string, string>,
    looping: boolean): {json: Json} | {timer: {seconds: number; to: string; blend?: number; where: string}} | undefined {
    const report = this.report;
    if (!isObject(next)) {
      report.error("PXSDKUIANIM1011", `${where} must be a state name or {to, ...}`, where);
      return undefined;
    }
    if (typeof next.to !== "string" || !stateIds.has(next.to)) {
      report.error("PXSDKUIANIM1011", `${where}.to names a state that does not exist: ${JSON.stringify(next.to)}`,
        `${where}.to`, `Use one of ${[...stateIds.keys()].map((item) => `"${item}"`).join(", ")}.`);
      return undefined;
    }
    const blend = next.blend === undefined ? undefined : seconds(next.blend, `${where}.blend`, report);
    const priority = next.priority === undefined ? 0 : Math.trunc(finite(next.priority, 0, `${where}.priority`, report));
    if (next.after !== undefined) {
      if (next.on !== undefined || next.if !== undefined || next.atEnd !== undefined) {
        report.error("PXSDKUIANIM1014", `${where} mixes after with ${["on", "if", "atEnd"].filter((key) =>
          (next as unknown as Record<string, unknown>)[key] !== undefined).join(" and ")}`, where,
        "A timer is a way out of its own; add a second next for the other reason.");
        return undefined;
      }
      const after = seconds(next.after, `${where}.after`, report);
      return after === undefined ? undefined
        : {timer: {seconds: after, to: next.to, where, ...(blend === undefined ? {} : {blend})}};
    }
    if (next.atEnd !== undefined && typeof next.atEnd !== "boolean")
      report.error("PXSDKUIANIM1014", `${where}.atEnd must be true or false`, `${where}.atEnd`);
    const atEnd = next.atEnd === true;
    if (atEnd && looping)
      report.error("PXSDKUIANIM1017", `${where} waits for the end of a looping animation, which never ends`, where,
        "Use after: \"2s\" (time in the state) or on: \"trigger\" instead.");
    const conditions: Json[] = [];
    const seed = `transition/${from ?? "*"}/${index}`;
    if (next.on !== undefined) {
      if (typeof next.on !== "string" || !identifier.test(next.on))
        report.error("PXSDKUIANIM1016", `${where}.on must name a trigger`, `${where}.on`);
      else {
        const known = this.params.get(next.on);
        if (known === undefined) this.params.set(next.on, {type: "trigger", defaultValue: false, declared: false});
        else if (known.type !== "trigger")
          report.error("PXSDKUIANIM1015", `${where}.on uses "${next.on}", which is a ${known.type} parameter`,
            `${where}.on`, `Use if: {${next.on}: ...} for a ${known.type} parameter.`);
        conditions.push({id: this.id(`${seed}/condition/${conditions.length}`), parameter: next.on,
          operator: "triggered", value: true});
      }
    }
    if (next.if !== undefined) {
      if (!isObject(next.if)) report.error("PXSDKUIANIM1015", `${where}.if must map parameters to values`, `${where}.if`);
      else for (const [name, expected] of Object.entries(next.if)) {
        const at = `${where}.if.${name}`;
        const info = this.params.get(name);
        if (info === undefined || info.type === "trigger") {
          report.error("PXSDKUIANIM1015", info === undefined ? `${at} names a parameter that does not exist`
            : `${at} tests a trigger`, at, info === undefined
            ? `Declare it with its starting value: params: {${name}: false}.` : `Use on: "${name}" for a trigger.`);
          continue;
        }
        const tests: [string, unknown][] = isObject(expected) ? Object.entries(expected).map(([key, value]) => {
          if (edgeCases[key] === undefined) {
            report.error("PXSDKUIANIM1015", `${at}.${key} is not a comparison`, `${at}.${key}`,
              "Use gt, gte, lt, lte or not.");
            return ["equal", value];
          }
          return [edgeCases[key]!, value];
        }) : [["equal", expected]];
        for (const [operator, value] of tests) {
          const valid = info.type === "bool" ? typeof value === "boolean" && (operator === "equal" || operator === "notEqual")
            : typeof value === "number" && Number.isFinite(value);
          if (!valid) {
            report.error("PXSDKUIANIM1015", `${at} does not match the ${info.type} parameter "${name}"`, at,
              info.type === "bool" ? "Compare a bool parameter with true/false or {not: true}."
                : "Compare a number parameter with a number, {gt: 1} or {lte: 0.5}.");
            continue;
          }
          conditions.push({id: this.id(`${seed}/condition/${conditions.length}`), parameter: name, operator,
            value: value as Json});
        }
      }
    }
    if (!atEnd && conditions.length === 0 && next.on === undefined && next.if === undefined) {
      report.error("PXSDKUIANIM1014", `${where} has no reason to leave the state`, where,
        "Add after: \"1.5s\", atEnd: true, on: \"trigger\" or if: {...}; a bare name means atEnd.");
      return undefined;
    }
    return {json: {id: this.id(seed), fromStateId: from === null ? null : stateIds.get(from)!, toStateId: stateIds.get(next.to)!,
      conditions, hasExitTime: atEnd, exitTime: 1, duration: blend ?? 0, priority}};
  }

  /** Parses steps, checking the states and parameters they use. */
  steps(value: unknown, where: string): UiStep[] {
    const steps = list(value as UiSteps | undefined);
    steps.forEach((step, index) => this.checkStep(step, Array.isArray(value) ? `${where}[${index}]` : where));
    return [...steps];
  }

  private checkStep(step: unknown, where: string): void {
    if (!isObject(step)) return;
    if (typeof step.goTo === "string" || "goTo" in step) this.noteState(step.goTo, `${where}.goTo`);
    else if ("play" in step) this.noteState(step.play, `${where}.play`);
    else if ("fire" in step) this.param(step.fire, "trigger", undefined, `${where}.fire`);
    else if ("setParam" in step) this.param(step.setParam, "value", step.value, `${where}.setParam`);
    else if ("if" in step) {
      this.steps(step.then, `${where}.then`);
      if (step.else !== undefined) this.steps(step.else, `${where}.else`);
    }
  }
}

/** Builds Behavior Graph nodes, links and triggers with name-based ids. */
class GraphLowering {
  readonly nodes: Json[] = [];
  readonly links: Json[] = [];
  readonly groups: Json[] = [];
  readonly triggers: Json[] = [];
  private row = 0;

  constructor(private readonly documentId: string, private readonly report: Report) {}

  private id(seed: string): string {
    return stableUuid(this.documentId, `behavior/${seed}`);
  }

  private node(seed: string, kind: string, column: number, row: number, properties: JsonObject = {},
    args: JsonObject = {}): string {
    const id = this.id(`node/${seed}`);
    this.nodes.push({id, kind, position: {x: column * 280, y: row * 120}, properties, arguments: args});
    return id;
  }

  private link(from: string, fromPin: string, to: string, toPin: string): void {
    this.links.push({id: this.id(`link/${from}/${fromPin}/${to}/${toPin}`), fromNodeId: from, fromPin,
      toNodeId: to, toPin});
  }

  /**
   * A handler: one trigger on `nodeId`'s `signal`, its Signal Entry, and the
   * steps chained after it. `cases` splits on the signal's `state` argument
   * (the state machine signals): each case runs only for its state.
   */
  handler(seed: string, title: string, nodeId: string, signal: string, reentry: string,
    body: {steps: readonly UiStep[]; where: string} | {cases: {state: string; steps: readonly UiStep[]; where: string}[]}): void {
    const top = this.row;
    const first = this.nodes.length;
    const entry = this.node(`${seed}/entry`, "signalEntry", 0, this.row);
    if ("steps" in body) this.chain(body.steps, {node: entry, pin: "out"}, `${seed}/steps`, 1, body.where);
    else {
      let previous = {node: entry, pin: "out"};
      body.cases.forEach((item, index) => {
        const caseSeed = `${seed}/case/${item.state}`;
        const row = this.row;
        const compare = this.node(`${caseSeed}/compare`, "compare", index + 1, row + 1,
          {operator: "Equal", right: item.state});
        const branch = this.node(`${caseSeed}/branch`, "branch", index + 1, row);
        this.link(entry, "arg:state", compare, "left");
        this.link(compare, "value", branch, "condition");
        this.link(previous.node, previous.pin, branch, "in");
        this.row += 2;
        this.chain(item.steps, {node: branch, pin: "true"}, `${caseSeed}/steps`, index + 2, item.where);
        previous = {node: branch, pin: "false"};
      });
    }
    this.row += 1;
    this.triggers.push({id: this.id(`trigger/${nodeId}/${signal}`), nodeId, signal, entryNodeId: entry, reentry});
    const created = this.nodes.slice(first) as {position: {x: number; y: number}}[];
    const right = Math.max(...created.map((item) => item.position.x)) + 240;
    const bottom = Math.max(...created.map((item) => item.position.y)) + 100;
    this.groups.push({id: this.id(`group/${seed}`), title, bounds: {x: -40, y: top * 120 - 40,
      width: right + 80, height: bottom - top * 120 + 80}});
  }

  /** Chains steps after `from`; a list with an `if` in the middle runs as a Sequence. */
  private chain(steps: readonly UiStep[], from: {node: string; pin: string}, seed: string, column: number,
    where: string): void {
    const branchInside = steps.some((step, index) => index < steps.length - 1 && isObject(step) && "if" in step);
    if (branchInside) {
      const sequence = this.node(`${seed}/sequence`, "sequence", column, this.row);
      this.link(from.node, from.pin, sequence, "in");
      steps.forEach((step, index) => {
        const pin = `step${String(index).padStart(3, "0")}`;
        this.step(step, {node: sequence, pin}, `${seed}/${index}`, column + 1, `${where}[${index}]`);
        this.row += 1;
      });
      return;
    }
    let previous: {node: string; pin: string} | undefined = from;
    steps.forEach((step, index) => {
      if (previous === undefined) return;
      previous = this.step(step, previous, `${seed}/${index}`, column + index, steps.length > 1 ? `${where}[${index}]` : where);
    });
  }

  /** One step after `from`; returns where the next step attaches. */
  private step(step: UiStep, from: {node: string; pin: string}, seed: string, column: number,
    where: string): {node: string; pin: string} | undefined {
    const report = this.report;
    const add = (kind: string, properties: JsonObject, args: JsonObject = {}) => {
      const id = this.node(seed, kind, column, this.row, properties, args);
      this.link(from.node, from.pin, id, "in");
      return {node: id, pin: "out"};
    };
    if (!isObject(step)) {
      report.error("PXSDKUIANIM1030", `${where} is not a step`, where,
        "Use wait(), goTo(), play(), fire(), setParam(), setVar(), run(), when() or a UI action.");
      return undefined;
    }
    const record = step as Readonly<Record<string, unknown>>;
    if (typeof record.id === "string") {
      return add("action", {action: record.id}, isObject(record.arguments) ? record.arguments as JsonObject : {});
    }
    if ("run" in record) {
      if (typeof record.run !== "string" || !/^[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)+$/u.test(record.run)) {
        report.error("PXSDKUIANIM1030", `${where}.run must be an action id such as "title.open"`, `${where}.run`);
        return undefined;
      }
      return add("action", {action: record.run, ...(record.wait === true ? {wait: true} : {})},
        isObject(record.arguments) ? record.arguments as JsonObject : {});
    }
    if ("wait" in record) {
      const time = seconds(record.wait, `${where}.wait`, report);
      return time === undefined ? undefined : add("delay", {seconds: time});
    }
    if ("goTo" in record) {
      const blend = record.blend === undefined ? undefined : seconds(record.blend, `${where}.blend`, report);
      return add("travelAnimationState", {state: String(record.goTo), ...(blend === undefined ? {} : {duration: blend})});
    }
    if ("play" in record) return add("playAnimation", {name: String(record.play), ...(record.wait === true ? {wait: true} : {})});
    if ("fire" in record) return add("setAnimationParameter", {name: String(record.fire), value: true});
    if ("setParam" in record) return add("setAnimationParameter", {name: String(record.setParam), value: record.value as Json});
    if ("setVar" in record) {
      if (typeof record.setVar !== "string" || !identifier.test(record.setVar)) {
        report.error("PXSDKUIANIM1034", `${where}.setVar must be a variable name`, `${where}.setVar`);
        return undefined;
      }
      if (record.value === undefined || (record.value !== null && typeof record.value === "object")) {
        report.error("PXSDKUIANIM1034", `${where}.value must be text, a number, true/false or null`, `${where}.value`);
        return undefined;
      }
      return add("setVariable", {name: record.setVar, value: record.value as Json});
    }
    if ("if" in record) {
      const test = record.if;
      if (!isObject(test) || typeof test.var !== "string" || !identifier.test(test.var)) {
        report.error("PXSDKUIANIM1035", `${where}.if must be {var, is} or {var, op, value}`, `${where}.if`);
        return undefined;
      }
      const operators: Readonly<Record<string, string>> = {"==": "Equal", "!=": "NotEqual", "<": "Less",
        "<=": "LessEqual", ">": "Greater", ">=": "GreaterEqual"};
      const operator = test.op === undefined ? "Equal" : operators[String(test.op)];
      const expected = test.op === undefined ? test.is : test.value;
      if (operator === undefined || expected === undefined || (expected !== null && typeof expected === "object")) {
        report.error("PXSDKUIANIM1035", `${where}.if needs is: value, or op ("==", "!=", "<", "<=", ">", ">=") and value`,
          `${where}.if`);
        return undefined;
      }
      const variable = this.node(`${seed}/variable`, "getVariable", column, this.row + 1, {name: test.var});
      const compare = this.node(`${seed}/compare`, "compare", column, this.row + 2, {operator, right: expected as Json});
      const branch = this.node(`${seed}/branch`, "branch", column, this.row);
      this.link(variable, "value", compare, "left");
      this.link(compare, "value", branch, "condition");
      this.link(from.node, from.pin, branch, "in");
      this.row += 3;
      this.chain(list(record.then as UiSteps), {node: branch, pin: "true"}, `${seed}/then`, column + 1, `${where}.then`);
      if (record.else !== undefined) {
        this.row += 1;
        this.chain(list(record.else as UiSteps), {node: branch, pin: "false"}, `${seed}/else`, column + 1, `${where}.else`);
      }
      return undefined;
    }
    report.error("PXSDKUIANIM1030", `${where} is not a step`, where,
      "Use wait(), goTo(), play(), fire(), setParam(), setVar(), run(), when() or a UI action.");
    return undefined;
  }
}

/** Lowers every authored animation and behaviour of one document. */
export function lowerUiMotion(input: UiMotionInput): UiMotionOutput {
  const report = new Report(input.path);
  const rawGraph = input.behaviorGraph ?? {nodes: [], links: [], groups: []};
  const output = {
    behaviorGraph: {nodes: [...rawGraph.nodes], links: [...rawGraph.links], groups: [...rawGraph.groups]},
    behaviorTriggers: [...(input.behaviorTriggers ?? [])],
    visualStateGroups: [...(input.visualStateGroups ?? [])],
  };
  const authored = input.nodes.filter((node) => node.animate !== undefined || node.exit !== undefined ||
    node.states !== undefined || node.transition !== undefined || node.on !== undefined);
  const machine = isUiStateMachine(input.animations) ? input.animations : undefined;
  if (input.format === "component") {
    for (const node of authored)
      report.error("PXSDKUIANIM1050", "Animations and behaviours belong to scenes, not components",
        `nodes[${node.index}]`, "Put animate, exit, states and on on the nodes of the scene that uses the component.");
    return {...output, diagnostics: report.list};
  }
  if (authored.length === 0 && machine === undefined)
    return {...output, ...(input.animations === undefined ? {} : {animations: input.animations as Json}),
      diagnostics: report.list};

  const byName = new Map<string, UiMotionNode[]>();
  for (const node of input.nodes) byName.set(node.name, [...(byName.get(node.name) ?? []), node]);
  const nodeNamed = (name: string, where: string): string | undefined => {
    const matches = byName.get(name) ?? [];
    if (matches.length === 1) return matches[0]!.id;
    report.error(matches.length === 0 ? "PXSDKUIANIM1005" : "PXSDKUIANIM1006", matches.length === 0
      ? `${where} names a node that does not exist: "${name}"` : `${where} names ${matches.length} nodes called "${name}"`,
    where, matches.length === 0 ? "Give the node name=\"...\" or fix the spelling."
      : "Give the node you mean its own name, or use animate on the node itself.");
    return undefined;
  };

  const rawAnimations = input.animations !== undefined && machine === undefined;
  const nodeMotions = {enter: [] as {nodeId: string; animation: unknown; where: string}[],
    exit: [] as {nodeId: string; animation: unknown; where: string}[]};
  for (const node of input.nodes) {
    if (node.animate !== undefined) nodeMotions.enter.push({nodeId: node.id, animation: node.animate,
      where: `nodes[${node.index}].animate`});
    if (node.exit !== undefined) nodeMotions.exit.push({nodeId: node.id, animation: node.exit,
      where: `nodes[${node.index}].exit`});
  }
  const lowering = new MachineLowering(input, report, nodeNamed);
  let animations: Json | undefined;
  if (rawAnimations) {
    animations = input.animations as Json;
    lowering.adoptRaw(input.animations);
    const first = [...nodeMotions.enter, ...nodeMotions.exit][0];
    if (first !== undefined)
      report.error("PXSDKUIANIM1018", "animate/exit cannot join a hand-written animations block", first.where,
        "Write the scene's animations with stateMachine({...}), or move this animation into the block.");
  } else animations = lowering.lower(machine, nodeMotions);

  const graph = new GraphLowering(input.documentId, report);
  const used = new Set<string>((input.behaviorTriggers ?? []).filter(isJsonObject).map((trigger) =>
    `${String(trigger.nodeId)}/${String(trigger.signal)}`));
  const groupIds = new Set<string>((input.visualStateGroups ?? []).filter(isJsonObject).map((group) => String(group.id)));

  for (const node of input.nodes) {
    const handlers = new Map<string, {steps: UiStep[]; where: string}>();
    const append = (signal: string, steps: readonly UiStep[], where: string) => {
      const existing = handlers.get(signal);
      if (existing === undefined) handlers.set(signal, {steps: [...steps], where});
      else existing.steps.push(...steps);
    };
    if (node.states !== undefined) {
      const at = `nodes[${node.index}].states`;
      if (!isObject(node.states)) report.error("PXSDKUIANIM1020", `${at} must map hover, pressed, focus or idle to a look`, at);
      else {
        const base = node.name.replace(/[^A-Za-z0-9._-]/gu, "") || "node";
        let group = `${/^[A-Za-z0-9]/u.test(base) ? base : `n${base}`}.states`;
        for (let index = 2; groupIds.has(group); index += 1) group = `${base}.states${index}`;
        groupIds.add(group);
        const transition = isObject(node.transition) ? node.transition : {};
        if (node.transition !== undefined && !isObject(node.transition))
          report.error("PXSDKUIANIM1021", `nodes[${node.index}].transition must be {duration, ease}`,
            `nodes[${node.index}].transition`);
        const duration = seconds(transition.duration ?? 120, `nodes[${node.index}].transition.duration`, report) ?? 0;
        const curve = ease(transition.ease, "easeOut", `nodes[${node.index}].transition.ease`, report, stateEases);
        const names = ["idle", ...Object.keys(node.states).filter((name) => name !== "idle")];
        const states: Json[] = [];
        for (const name of names) {
          if (!interactionStates.includes(name)) {
            report.error("PXSDKUIANIM1020", `${at} has no state called "${name}"`, `${at}.${name}`,
              "Style idle, hover, pressed or focus.");
            continue;
          }
          const look = (node.states as Record<string, unknown>)[name] ?? {};
          states.push({id: name, overrides: lookValues(look, `${at}.${name}`, report).map((item) =>
            ({nodeId: node.id, property: item.property, value: item.value}))});
        }
        const defined = states.map((state) => (state as {id: string}).id);
        output.visualStateGroups.push({id: group, defaultState: "idle", states,
          transitions: defined.flatMap((from) => defined.filter((to) => to !== from).map((to) =>
            ({from, to, duration: round(duration), easing: curve})))});
        const set = (state: string): UiStep => ({id: "visualState.set", arguments: {group, state}});
        const has = (state: string) => defined.includes(state);
        if (has("hover")) append("pointerEntered", [set("hover")], at);
        if (has("hover") || has("pressed")) append("pointerExited", [set("idle")], at);
        if (has("pressed")) {
          append("pointerDown", [set("pressed")], at);
          append("pointerUp", [set(has("hover") ? "hover" : "idle")], at);
        }
        if (has("focus")) {
          append("focusEntered", [set("focus")], at);
          append("focusExited", [set("idle")], at);
        }
      }
    } else if (node.transition !== undefined)
      report.warn("PXSDKUIANIM1021", `nodes[${node.index}].transition does nothing without states`,
        `nodes[${node.index}].transition`, "Add states={{hover: {...}}} to the node.");
    if (node.on !== undefined) {
      const at = `nodes[${node.index}].on`;
      if (!isObject(node.on)) report.error("PXSDKUIANIM1031", `${at} must map signals to steps`, at);
      else for (const [signal, steps] of Object.entries(node.on)) {
        if (!signals.includes(signal) || (signal === "activated" && node.kind !== "button")) {
          report.error("PXSDKUIANIM1031", `${at} has no signal "${signal}"${signal === "activated" ? " on this node" : ""}`,
            `${at}.${signal}`, `React to ${signals.filter((item) => item !== "activated").join(", ")} (and activated on buttons).`);
          continue;
        }
        append(signal, lowering.steps(steps, `${at}.${signal}`), `${at}.${signal}`);
      }
    }
    for (const [signal, handler] of handlers) {
      if (used.has(`${node.id}/${signal}`)) {
        report.error("PXSDKUIANIM1040", `A hand-written behaviorTriggers entry already reacts to ${node.name}'s ${signal}`,
          handler.where, "Move that trigger's steps into on, or remove it from behaviorTriggers.");
        continue;
      }
      used.add(`${node.id}/${signal}`);
      graph.handler(`node/${node.id}/${signal}`, `${node.name}: ${signal}`, node.id, signal, "restart", handler);
    }
  }

  // The state machine's own steps run from the root's state signals.
  const entered = lowering.stateHandlers.filter((item) => item.onEnter.length > 0 || item.after !== undefined);
  const ended = lowering.stateHandlers.filter((item) => item.onEnd.length > 0);
  for (const [signal, items] of [["animationStateEntered", entered], ["animationStateFinished", ended]] as const) {
    if (items.length === 0) continue;
    if (used.has(`${input.rootId}/${signal}`)) {
      report.error("PXSDKUIANIM1040", `A hand-written behaviorTriggers entry already reacts to ${signal}`,
        items[0]!.where, "Move that trigger's steps into the state's onEnter/onEnd.");
      continue;
    }
    graph.handler(`machine/${signal}`, signal === "animationStateEntered" ? "State entered" : "State finished",
      input.rootId, signal,
      // A new state restarts the entered handler, so a pending timer of the old state never fires.
      signal === "animationStateEntered" ? "restart" : "allow",
      {cases: items.map((item) => ({state: item.state, where: item.where,
        steps: signal === "animationStateFinished" ? item.onEnd : [...item.onEnter,
          ...(item.after === undefined ? [] : [{wait: item.after.seconds * 1000} as UiWaitStep,
            {goTo: item.after.to, ...(item.after.blend === undefined ? {} : {blend: item.after.blend * 1000})} as UiGoToStep])]}))});
  }
  lowering.checkReachability();
  const duplicateGroup = output.visualStateGroups.filter(isJsonObject).map((item) => String(item.id))
    .find((id, index, all) => all.indexOf(id) !== index);
  if (duplicateGroup !== undefined)
    report.error("PXSDKUIANIM1041", `Visual State Group "${duplicateGroup}" is declared twice`, "visualStateGroups",
      "Rename the hand-written group.");
  return {
    ...(animations === undefined ? {} : {animations}),
    behaviorGraph: {nodes: [...output.behaviorGraph.nodes, ...graph.nodes],
      links: [...output.behaviorGraph.links, ...graph.links], groups: [...output.behaviorGraph.groups, ...graph.groups]},
    behaviorTriggers: [...output.behaviorTriggers, ...graph.triggers],
    visualStateGroups: output.visualStateGroups,
    diagnostics: report.list,
  };
}
