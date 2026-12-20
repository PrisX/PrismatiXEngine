import type {JsonValue, ExtensionCommand, ExtensionLocalizedText, ExtensionOptionsFrom, ExtensionParameter} from "./types.js";
import type {StoryAssetCategory} from "./story-assets.js";
import {storyActorActions, storyCameraMoves, storyDepthNames, storyDepthRange} from "./story.js";
import {storyCommandLabels, storyParameterLabels, storyValueLabels} from "./story-command-labels.js";
import {storyExpressionFunctions} from "./story-expression.js";
import {storyBuiltinRules, storyCharacterPositions, storyTransitionStyles} from "./story-staging.js";
import type {StoryMacroDefinition} from "./story-macros.js";
import {stockStoryPerformances} from "./story-performances.js";
import type {StoryMacroParameterType} from "./story-macro-types.js";

const storyTransitionStyleNames: readonly string[] = storyTransitionStyles;

/**
 * A typed description of every built-in Story command, for editors: which
 * family a command belongs to, which arguments it takes, how the short form
 * writes them without names, and which values compileStory accepts. Ranges
 * and positions follow compileStory exactly; when the two disagree, that is
 * a bug in this file.
 *
 * Values are described as authored (strings): a duration is `500ms`, `1.5s`
 * or a bare number of milliseconds; a boolean is `true` or `false`.
 */

export type StoryCommandFamily = "text" | "stage" | "audio" | "flow" | "effect" | "system";

export const storyCommandFamilies: readonly StoryCommandFamily[] =
  ["text", "stage", "audio", "flow", "effect", "system"];

/** Canonical easing names of the native Stage (Engine/Support/Easing.h). */
export const storyEaseNames = [
  "linear", "inQuad", "outQuad", "inOutQuad", "inCubic", "outCubic", "inOutCubic",
  "inQuart", "outQuart", "inOutQuart", "inSine", "outSine", "inOutSine",
  "inExpo", "outExpo", "inOutExpo", "inBack", "outBack", "inOutBack",
  "inElastic", "outElastic", "inBounce", "outBounce", "smoothstep",
] as const;

/** Short Artemis-style eases [act] also accepts (none = linear, in = inQuad, ...). */
export const storyActorEaseAliases = ["none", "in", "out", "inout"] as const;

export {storyBuiltinRules, storyCharacterPositions, storyTransitionStyles} from "./story-staging.js";

/**
 * What an editor shows for a command, an argument or a value in another
 * language, as the Studio's own labels do: standard, concise terms (not a
 * paraphrase). Traditional Chinese always; Simplified Chinese, Japanese and
 * English where they are known (story-command-labels.ts).
 */
export interface StoryLabels {
  readonly "zh-TW": string;
  readonly "zh-CN"?: string;
  readonly ja?: string;
  readonly en?: string;
}

/** A description in each editor language an extension gives one for. */
export interface StoryDescriptions {
  readonly "zh-TW"?: string;
  readonly "zh-CN"?: string;
  readonly ja?: string;
  readonly en?: string;
}

export type StoryValueKind =
  /**
   * A resource that may use a short name through `storyAssets` roots.
   * `builtins` are names the Player carries itself (the rule images).
   */
  | {readonly type: "asset"; readonly category: StoryAssetCategory; readonly builtins?: readonly string[]}
  /** A loop point: a time (`12.5s`, `800ms`) or a whole number of samples of the file. */
  | {readonly type: "loopPoint"}
  /** A project-relative resource path (or asset:/uuid: identity). */
  | {readonly type: "resource"; readonly extensions: readonly string[]; readonly filter?: string}
  /**
   * A character alias, id or unique display name. `allowAll` accepts `all`;
   * `targets` lists non-character targets ([act] takes `window` and `bg`).
   */
  | {readonly type: "character"; readonly allowAll?: boolean; readonly allowTargets?: boolean;
    readonly targets?: readonly string[]}
  /** An expression id, alias or name of the command's character. */
  | {readonly type: "expression"}
  | {readonly type: "position"; readonly values: readonly string[];
    /** Labels of some values, by value. */
    readonly labels?: Readonly<Record<string, StoryLabels>>}
  /** A label in this Story. */
  | {readonly type: "label"}
  /** A scene id from the story index; `values` lists keywords such as `next`. */
  | {readonly type: "scene"; readonly values?: readonly string[]}
  /** Milliseconds by default; `ms` and `s` suffixes. Bounds are inclusive. */
  | {readonly type: "duration"; readonly minMs: number; readonly maxMs: number}
  | {readonly type: "number"; readonly min?: number; readonly max?: number;
    /** `min` itself is not allowed (the value must be greater). */
    readonly exclusiveMin?: boolean; readonly unit?: string}
  | {readonly type: "integer"; readonly min?: number; readonly max?: number;
    /** Values inside [min, max] that are still rejected. */
    readonly excluded?: readonly number[]; readonly unit?: string}
  | {readonly type: "boolean"}
  | {readonly type: "enum"; readonly values: readonly string[];
    /** Labels of some values, by value. */
    readonly labels?: Readonly<Record<string, StoryLabels>>}
  /** `#RRGGBB` (the `#` is optional), with `alpha` also `#RRGGBBAA`. */
  | {readonly type: "color"; readonly alpha: boolean}
  /** A Story condition expression (`affection >= 3 && met_aoi`). */
  | {readonly type: "condition"}
  /**
   * A value or a calculation (`gold + bonus * 2`, `random(1, 6)`): the
   * condition grammar with any result type. `functions` lists what it may call.
   */
  | {readonly type: "formula"; readonly functions: readonly string[]}
  /** A game variable, optionally of one type. */
  | {readonly type: "variable"; readonly varType?: "boolean" | "integer" | "number" | "string" | "list" | "table"}
  | {readonly type: "text"; readonly multiline?: boolean}
  /** Two numbers written `x,y`. */
  | {readonly type: "vec2"}
  | {readonly type: "ease"; readonly values: readonly string[]}
  /** The name of an [image] layer; `allowAll` accepts `all`. */
  | {readonly type: "imageLayer"; readonly allowAll?: boolean}
  /** A Player UI route (`save`, `load`, `config`, a project screen...). */
  | {readonly type: "route"}
  /** A stable identifier: letters, digits, `.`, `_` and `-`, starting with a letter or digit. */
  | {readonly type: "identifier"}
  /** A JSON value (extension parameters of type array, object, rect or null). */
  | {readonly type: "json"};

export interface StoryCommandParameter {
  readonly name: string;
  readonly kind: StoryValueKind;
  /**
   * Where the short form writes this argument without its name. With the
   * command's `positionals: "fixed"` it is the index among unnamed arguments;
   * with `"shift"` unnamed arguments fill the positional parameters in order,
   * skipping the ones written by name or left out because of `conflicts`.
   */
  readonly positional?: number;
  /** Written only without its name, at `positional` (`[move yuki right]`). */
  readonly positionalOnly?: boolean;
  /** Takes every remaining unnamed word (joined with spaces). */
  readonly rest?: boolean;
  readonly required?: boolean;
  /** What the engine uses when the argument is left out, as authored text. */
  readonly default?: string;
  /** Only valid together with these arguments. */
  readonly requires?: readonly string[];
  /** Not valid together with these arguments. */
  readonly conflicts?: readonly string[];
  /** Rarely needed; editors may fold it away. */
  readonly advanced?: boolean;
  /**
   * Takes several values in a row with this word between them
   * (`[bgm opening then theme]`); editors show a list.
   */
  readonly separator?: string;
  readonly description?: string;
  readonly labels?: StoryLabels;
  /** An extension parameter's description in each editor language. */
  readonly descriptions?: StoryDescriptions;
  /** An extension parameter's `optionsFrom`: where Studio gets choices to offer. */
  readonly optionsFrom?: ExtensionOptionsFrom;
}

export interface StoryCommandSchema {
  readonly name: string;
  readonly family: StoryCommandFamily;
  readonly description: string;
  readonly labels?: StoryLabels;
  /** An extension command's description in each editor language. */
  readonly descriptions?: StoryDescriptions;
  readonly parameters: readonly StoryCommandParameter[];
  /** How unnamed arguments map to parameters (see StoryCommandParameter.positional). */
  readonly positionals: "fixed" | "shift";
  /** Unnamed arguments at these parameters may come in any order (told apart by value). */
  readonly anyOrder?: readonly string[];
  /** At least one of these arguments must be written. */
  readonly requiresAnyOf?: readonly string[];
  /** A multi-line block closed by `[end<block>]`; `choice` only when bare. */
  readonly block?: "choice" | "macro" | "credits";
  /** This command closes a block. */
  readonly closes?: "choice" | "macro" | "credits";
  /** The text after the name is one expression, not name=value arguments. */
  readonly expression?: boolean;
  /** Takes one free `variable=value` argument besides its parameters. */
  readonly assignment?: boolean;
  /** Further unnamed or name=default arguments declare macro parameters. */
  readonly variadic?: boolean;
  /**
   * `[call]`: further `name=value` arguments are the called label's
   * parameters, and `-> name` says where its [return] value goes.
   */
  readonly subroutine?: boolean;
  /** Not offered in insert menus: internal, or written by another form. */
  readonly hidden?: boolean;
  /** Declared by a .pxextension manifest. */
  readonly extension?: boolean;
  /**
   * An author-defined command (`[macro]`); `source` is the file that defines
   * it (a storyMacros file, or the Story itself) and `line` its [macro] line.
   */
  readonly macro?: {readonly source: string; readonly line: number};
}

const maximumDurationMs = 2_147_483_647;
const maximumSafeInteger = Number.MAX_SAFE_INTEGER;

const duration = (maxMs = maximumDurationMs, minMs = 0): StoryValueKind =>
  ({type: "duration", minMs, maxMs});
const number = (extra: Omit<Extract<StoryValueKind, {type: "number"}>, "type"> = {}): StoryValueKind =>
  ({type: "number", ...extra});
const integer = (min?: number, max?: number,
  extra: Omit<Extract<StoryValueKind, {type: "integer"}>, "type" | "min" | "max"> = {}): StoryValueKind =>
  ({type: "integer", ...(min === undefined ? {} : {min}), ...(max === undefined ? {} : {max}), ...extra});
const boolean: StoryValueKind = {type: "boolean"};
const enumeration = (...values: string[]): StoryValueKind => ({type: "enum", values});
const zh = (label: string): StoryLabels => ({"zh-TW": label});
/** An enumeration whose values have labels: [value, zh-TW label] pairs. */
const labelledEnumeration = (...values: readonly (readonly [string, string])[]): StoryValueKind =>
  ({type: "enum", values: values.map(([value]) => value),
    labels: Object.fromEntries(values.map(([value, label]) => [value, zh(label)]))});
const onOff = labelledEnumeration(["on", "開"], ["off", "關"]);
const asset = (category: StoryAssetCategory): StoryValueKind => ({type: "asset", category});
const text: StoryValueKind = {type: "text"};
const identifier: StoryValueKind = {type: "identifier"};
const ease: StoryValueKind = {type: "ease", values: storyEaseNames};
const position: StoryValueKind = {type: "position", values: storyCharacterPositions};
const loopPoint: StoryValueKind = {type: "loopPoint"};

/**
 * transition= on a command (and its arguments): dissolve fades the command's
 * own change; the other styles play over the whole screen.
 */
function transitionParameters(withAuto: boolean, styleName = "transition",
  styleExtra: Omit<StoryCommandParameter, "name" | "kind"> = {}): StoryCommandParameter[] {
  return [
    p(styleName, enumeration(...storyTransitionStyleNames, ...(withAuto ? ["auto"] : [])), {
      default: withAuto ? "dissolve" : "dissolve", ...styleExtra,
      description: "dissolve fades this change itself; fade, slide, push, wipe and pixellate play over the whole screen."}),
    p("duration", duration(), {description: "How long the transition takes."}),
    p("color", {type: "color", alpha: false}, {default: "000000", requires: [styleName], advanced: true,
      description: "fade: the colour it goes through."}),
    p("hold", duration(), {requires: [styleName], advanced: true,
      description: "fade: how much of the duration stays on the colour."}),
    p("rule", {type: "asset", category: "rule", builtins: storyBuiltinRules}, {requires: [styleName], advanced: true,
      description: "wipe: the rule image; dark parts change first."}),
    p("softness", number({min: 0, max: 1}), {default: "0.25", advanced: true,
      description: "wipe: how soft the edge is, 0 (sharp) to 1."}),
    p("reverse", boolean, {default: "false", requires: [styleName], advanced: true,
      description: "wipe: light parts change first."}),
  ];
}

const p = (name: string, kind: StoryValueKind,
  extra: Omit<StoryCommandParameter, "name" | "kind"> = {}): StoryCommandParameter => ({name, kind, ...extra});

const command = (name: string, family: StoryCommandFamily, description: string,
  parameters: readonly StoryCommandParameter[] = [],
  extra: Omit<StoryCommandSchema, "name" | "family" | "description" | "parameters" | "positionals"> &
    {readonly positionals?: "fixed" | "shift"} = {}): StoryCommandSchema =>
  ({name, family, description, parameters, positionals: "fixed", ...extra});

/** [bg] and [image] framing: top-left position at zoom 1, zoom and rotation about an anchor. */
function framing(withAlpha: boolean): StoryCommandParameter[] {
  const coordinate = number({unit: "px"});
  const zoom = number({min: 0, exclusiveMin: true});
  const alpha = number({min: 0, max: 1});
  return [
    p("x", coordinate, {advanced: true}),
    p("y", coordinate, {advanced: true}),
    p("zoom", zoom, {advanced: true}),
    p("rotate", number({unit: "deg"}), {advanced: true}),
    p("anchor", {type: "vec2"}, {advanced: true, description: "Zoom and rotation centre in image pixels."}),
    ...(withAlpha ? [p("alpha", alpha, {advanced: true, default: "1"})] : []),
    p("ease", ease, {advanced: true, default: "outCubic"}),
    p("from-x", coordinate, {advanced: true}),
    p("from-y", coordinate, {advanced: true}),
    p("from-zoom", zoom, {advanced: true}),
    ...(withAlpha ? [p("from-alpha", alpha, {advanced: true})] : []),
  ];
}

const volume = p("volume", number({min: 0, max: 100, unit: "%"}), {default: "100",
  description: "Per-play gain in percent of the bus volume."});

const unlabelledBuiltinSchema: readonly StoryCommandSchema[] = [
  // Text -----------------------------------------------------------------------
  command("say", "text", "A dialogue line written as a command.", [
    p("speaker", text, {required: true}),
    p("text", {type: "text", multiline: true}, {required: true}),
    p("character", {type: "character"}),
  ], {hidden: true}),
  command("narrate", "text", "A narration line written as a command.", [
    p("text", {type: "text", multiline: true}, {required: true}),
  ], {hidden: true}),
  command("nvl", "text", "Full-screen text: following lines collect on a page."),
  command("nvl.clear", "text", "Starts a new full-screen text page."),
  command("adv", "text", "Returns to the message window."),
  command("credits", "text", "A staff roll: one text line, # heading or [image name] per line.", [
    p("duration", duration(600_000, 1_000), {positional: 0, default: "30s"}),
    p("skippable", boolean, {default: "true"}),
    p("size", integer(8, 200, {unit: "px"}), {default: "32"}),
    p("color", {type: "color", alpha: true}),
    p("font", {type: "resource", extensions: [".ttf", ".otf"]}),
  ], {block: "credits"}),
  command("endcredits", "text", "Closes a [credits] block.", [], {closes: "credits", hidden: true}),

  // Stage ----------------------------------------------------------------------
  command("bg", "stage", "Changes the background; transition= names how (the Story's [transition.default] when left out).", [
    p("asset", asset("bg"), {positional: 0, required: true}),
    ...transitionParameters(false).map((parameter) => parameter.name === "duration"
      ? {...parameter, default: "400ms", description: "How long the transition takes; also the time a reframing pans."}
      : parameter),
    ...framing(false),
  ]),
  command("image", "stage", "Shows or updates a named image layer above the background.", [
    p("name", identifier, {positional: 0, required: true}),
    p("asset", asset("bg"), {positional: 1, required: true}),
    p("duration", duration()),
    p("z", integer(-9999, 9999)),
    ...framing(true),
  ]),
  command("image.hide", "stage", "Hides an image layer, or all of them.", [
    p("name", {type: "imageLayer", allowAll: true}, {positional: 0, required: true}),
    p("duration", duration(), {positional: 1}),
  ]),
  command("show", "stage", "Shows a character, or changes its expression or position. Without a position a new character joins the others, spread evenly ([arrange off] turns that off).", [
    p("character", {type: "character"}, {positional: 0, positionalOnly: true, required: true}),
    p("expression", {type: "expression"}, {positional: 1, positionalOnly: true}),
    p("position", position, {positional: 2, positionalOnly: true}),
    p("z", integer(-99, 99), {description: "Who stands in front: higher is nearer. Kept until changed."}),
    p("flip", boolean, {description: "true faces the other way. Kept until changed."}),
    ...transitionParameters(true),
    p("x", number({unit: "px"}), {advanced: true}),
    p("y", number({unit: "px"}), {advanced: true}),
    p("scale", number({min: 0, exclusiveMin: true}), {advanced: true}),
    p("rotate", number({unit: "deg"}), {advanced: true}),
    p("asset", asset("sprite"), {advanced: true,
      description: "An image to show instead of the expression's."}),
  ], {positionals: "shift", anyOrder: ["expression", "position"]}),
  command("hide", "stage", "Hides a character (or all), or an image layer with image=.", [
    p("character", {type: "character", allowAll: true}, {positional: 0, positionalOnly: true, conflicts: ["image"]}),
    ...transitionParameters(false).map((parameter) => parameter.name === "duration"
      ? {...parameter, positional: 1}
      : {...parameter, conflicts: ["image"]}),
    p("image", {type: "imageLayer", allowAll: true}, {advanced: true, conflicts: ["character"]}),
  ], {positionals: "shift", requiresAnyOf: ["character", "image"]}),
  command("arrange", "stage", "Turns the even spreading of characters shown without a position on or off; it lasts until changed.", [
    p("mode", enumeration("on", "off"), {positional: 0, required: true}),
  ]),
  command("direction", "stage", "Automatic direction from here on: the speaker in focus, entrances and exits by side, a gentle camera. [direction off] turns it off, [direction camera=off] one part; on returns to the project's settings.", [
    p("mode", onOff, {positional: 0, description: "on: the project's automatic direction; off: none of it."}),
    p("focus", onOff, {labels: zh("聚焦"),
      description: "The speaking character in focus, the others a little dimmer and smaller."}),
    p("camera", onOff, {labels: zh("運鏡"),
      description: "A new background settles in; the camera leans gently towards someone joining the scene."}),
    p("motion", onOff, {labels: zh("進退場"),
      description: "Characters slide in and out by the side they stand on; the others make room unhurried."}),
  ], {requiresAnyOf: ["mode", "focus", "camera", "motion"], labels: zh("自動演出")}),
  command("move", "stage", "Moves, scales or turns a character on stage.", [
    p("character", {type: "character"}, {positional: 0, required: true}),
    p("position", position, {positional: 1, positionalOnly: true}),
    p("x", number({unit: "px"})),
    p("y", number({unit: "px"})),
    p("scale", number({min: 0, exclusiveMin: true})),
    p("rotate", number({unit: "deg"})),
    p("duration", duration(), {default: "600ms"}),
    p("ease", ease, {default: "outCubic"}),
    p("wait", boolean, {default: "false"}),
  ], {requiresAnyOf: ["position", "x", "y", "scale", "rotate"]}),
  command("face", "stage", "Changes only the face of a layered character.", [
    p("character", {type: "character"}, {positional: 0, required: true}),
    p("face", {type: "expression"}, {positional: 1, required: true}),
    ...transitionParameters(true).map((parameter) => parameter.name === "transition"
      ? {...parameter, default: "auto"} : parameter),
  ], {positionals: "shift"}),
  command("act", "stage", "Plays a relative action on a character, the window, the background or an image.", [
    p("character", {type: "character", allowTargets: true, targets: ["window", "bg"]},
      {positional: 0, conflicts: ["image"]}),
    p("preset", enumeration(...storyActorActions), {positional: 1, required: true}),
    p("size", number({min: -4096, max: 4096})),
    p("duration", duration(600_000)),
    p("loop", integer(-1, 1000, {excluded: [0]}), {default: "1",
      description: "-1 repeats until [act ... stop]."}),
    p("ease", {type: "ease", values: [...storyActorEaseAliases, ...storyEaseNames]}),
    p("image", {type: "imageLayer"}, {advanced: true, conflicts: ["character"]}),
  ], {positionals: "shift", requiresAnyOf: ["character", "image"]}),
  command("camera", "stage", "Moves the camera: a named move (push in, pull back, pan, rack focus, handheld sway), " +
    "or pan, zoom, roll and focus by values. Targets at a depth move less the farther they are.", [
    p("move", enumeration(...storyCameraMoves), {positional: 0,
      conflicts: ["value", "x", "y", "zoom", "rotate", "focus", "blur", "sway"],
      description: "A named move; each takes its own stock time when duration= is left out."}),
    p("target", {type: "character", allowTargets: true, targets: ["bg", "particles"]}, {positional: 1, requires: ["move"],
      conflicts: ["image"], description: "push-in: who the camera moves towards; rack-focus: who comes into focus."}),
    p("amount", number({min: 0, max: 4}), {default: "1", requires: ["move"],
      description: "How big the move is; 1 is the stock size."}),
    p("x", number({unit: "px"})),
    p("y", number({unit: "px"})),
    p("zoom", number({min: 0, exclusiveMin: true}), {default: "1"}),
    p("rotate", number({min: -360, max: 360, unit: "°"}), {default: "0", description: "Rolls the picture, clockwise."}),
    p("focus", text, {description: "The depth that is sharp (far, back, stage, near or a number), or who to focus on."}),
    p("blur", number({min: 0, max: 1}), {default: "0",
      description: "Depth of field: how much what is off the focus depth blurs, 0 (off) to 1."}),
    p("sway", number({min: 0, max: 1}), {default: "0", description: "Handheld sway, 0 (still) to 1."}),
    p("image", {type: "imageLayer"}, {advanced: true, conflicts: ["target"],
      description: "An [image] layer to move towards or focus on."}),
    p("duration", duration(), {default: "600ms"}),
    p("ease", ease, {default: "outCubic"}),
    p("wait", boolean, {default: "true"}),
    p("value", text, {advanced: true, conflicts: ["move", "x", "y", "zoom"],
      description: "A camera preset name."}),
  ], {requiresAnyOf: ["move", "value", "x", "y", "zoom", "rotate", "focus", "blur", "sway", "image"]}),
  command("depth", "stage", "Places a character, the background, an image or the weather nearer or farther: " +
    "the farther it is, the less it moves when the camera moves.", [
    p("target", {type: "character", allowTargets: true, targets: ["bg", "particles", "particles-front", "particles-back"]},
      {positional: 0, conflicts: ["image"]}),
    p("value", {type: "enum", values: Object.keys(storyDepthNames)}, {positional: 1, required: true,
      description: `far, back, stage (the characters' plane), near, or a number from ${storyDepthRange.min} to ${storyDepthRange.max}.`}),
    p("duration", duration(), {positional: 2, default: "0", description: "How long the move to the new depth takes."}),
    p("ease", ease, {default: "inOutCubic"}),
    p("wait", boolean, {default: "true"}),
    p("image", {type: "imageLayer"}, {advanced: true, conflicts: ["target"]}),
  ], {positionals: "shift", requiresAnyOf: ["target", "image"]}),
  command("perform", "stage", "Plays a performance: a named timeline of camera, shake, flash, tone and other stage " +
    "steps. A project adds its own with storyPerformances; storyPerformanceList() lists them for a picker.", [
    p("name", enumeration(...stockStoryPerformances.map((performance) => performance.name)), {positional: 0,
      required: true, description: "Which performance; a project's own are listed by storyPerformanceList()."}),
    p("who", {type: "character", allowTargets: true, targets: ["bg"]}, {positional: 1,
      description: "Who the performance is about, for those that take someone."}),
    p("wait", boolean, {default: "true", description: "false: the Story goes on once the last step has started."}),
  ]),

  // Audio ----------------------------------------------------------------------
  command("bgm", "audio", "Plays music: [bgm opening then theme] plays opening once, then loops theme. A playing track cross-fades into it over fade=.", [
    p("asset", asset("bgm"), {positional: 0, required: true, separator: "then",
      description: "One track, or several with then between them: each plays once, the last loops."}),
    p("fade", duration(), {description: "Fade in, or cross-fade from the music playing."}),
    p("loop", boolean, {default: "true"}),
    p("loop-start", loopPoint, {advanced: true,
      description: "Where the loop starts again; read from the file's LOOPSTART tag (or WAV smpl loop) when left out."}),
    p("loop-end", loopPoint, {advanced: true, description: "Where the loop goes back; the file's LOOPEND/LOOPLENGTH, else its end."}),
    volume,
  ]),
  command("bgm.queue", "audio", "Plays tracks after the current one's pass: [bgm.queue ending then credits].", [
    p("asset", asset("bgm"), {positional: 0, required: true, separator: "then"}),
    p("loop", boolean, {default: "true", description: "Whether the last track loops."}),
    p("loop-start", loopPoint, {advanced: true}),
    p("loop-end", loopPoint, {advanced: true}),
  ]),
  command("bgm.queue.clear", "audio", "Forgets the tracks waiting after the current one; it then loops."),
  command("bgm.next", "audio", "Goes on to the next queued track now.", [
    p("fade", duration(), {positional: 0, description: "Cross-fades over this time; cuts when left out."}),
  ]),
  command("bgm.pause", "audio", "Pauses the music where it is."),
  command("bgm.resume", "audio", "Plays paused music on from where it stopped."),
  command("bgm.stop", "audio", "Stops the music.", [p("duration", duration(), {positional: 0,
    description: "Fades out over this time; stops at once when left out."})]),
  command("se", "audio", "Plays a sound effect; channel= makes it loop- and fade-capable.", [
    p("asset", asset("se"), {positional: 0, required: true}),
    p("channel", integer(1, 64)),
    p("loop", boolean, {default: "false", requires: ["channel"]}),
    p("fade", duration(), {requires: ["channel"]}),
    volume,
  ]),
  command("se.stop", "audio", "Stops sound effects (one channel with channel=).", [
    p("duration", duration(), {positional: 0}),
    p("channel", integer(1, 64)),
  ]),
  command("voice", "audio", "Plays a voice line.", [
    p("asset", asset("voice"), {positional: 0, required: true}),
    volume,
  ]),
  command("voice.stop", "audio", "Stops the voice."),
  command("ambience", "audio", "Plays a looping ambient sound on its own channel, beside the music.", [
    p("asset", asset("ambience"), {positional: 0, required: true}),
    p("fade", duration()),
    p("loop", boolean, {default: "true"}),
    p("loop-start", loopPoint, {advanced: true}),
    p("loop-end", loopPoint, {advanced: true}),
    volume,
  ]),
  command("ambience.stop", "audio", "Stops the ambience.", [p("duration", duration(), {positional: 0})]),

  // Flow -----------------------------------------------------------------------
  command("choice", "flow", "A choice option; a bare [choice] opens a block of `- text` options, each with the lines after it, up to the next option or [endchoice], that run when it is picked (then the story goes on after [endchoice], or to `-> label`).", [
    p("text", text, {required: true}),
    p("goto", {type: "label"}, {positional: 0,
      description: "Where picking it goes. Left out (block: `- text`), the story goes on after the choice."}),
    p("scene", {type: "scene", values: ["next"]}),
    p("if", {type: "condition"}, {description: "Hides the option while false."}),
    p("else", enumeration("hide", "disabled"), {default: "hide", requires: ["if"],
      description: "disabled shows the option greyed out while its condition is false (block: `if <condition> else disabled \"reason\"`)."}),
    p("reason", text, {requires: ["else"], description: "Shown with the greyed-out option."}),
    p("duration", duration(600_000, 500), {requires: ["default"],
      description: "A timed choice: how long it waits. Written on the block's [choice] line or the first option."}),
    p("default", text, {requires: ["duration"],
      description: "What a timed choice takes when time runs out: an option number (1 is the first) or a label."}),
  ], {block: "choice"}),
  command("endchoice", "flow", "Closes a [choice] block, lined up with its [choice] line.", [], {closes: "choice", hidden: true}),
  command("choice.wait", "flow", "Waits for the choices written so far.", [], {hidden: true}),
  command("jump", "flow", "Continues at a label, or at another scene with scene=.", [
    p("target", {type: "label"}, {positional: 0}),
    p("scene", {type: "scene", values: ["next"]}),
  ], {requiresAnyOf: ["target", "scene"]}),
  command("call", "flow", "Runs a label (or scene) and comes back at its [return]: [call shop_price item=\"sword\" -> price].", [
    p("target", {type: "label"}, {positional: 0}),
    p("scene", {type: "scene", values: ["next"]}),
  ], {requiresAnyOf: ["target", "scene"], subroutine: true}),
  command("return", "flow", "Returns from a [call]; [return value] gives the call its result.", [
    p("value", {type: "formula", functions: storyExpressionFunctions}, {positional: 0, rest: true,
      description: "What the [call ... -> name] stores."}),
  ], {expression: true}),
  command("local", "system", "Declares a variable of the running subroutine: [local total=0].", [
    p("type", enumeration("boolean", "integer", "number", "string"),
      {description: "Inferred from the default when left out."}),
  ], {assignment: true}),
  command("end", "flow", "Ends the story."),
  command("if", "flow", "Runs the following lines while the condition holds.", [
    p("condition", {type: "condition"}, {positional: 0, rest: true, required: true}),
  ], {expression: true}),
  command("elseif", "flow", "Another condition in an open [if].", [
    p("condition", {type: "condition"}, {positional: 0, rest: true, required: true}),
  ], {expression: true}),
  command("else", "flow", "The lines run when no condition of the [if] held."),
  command("endif", "flow", "Closes an [if]."),
  command("while", "flow", "Repeats the lines up to [endwhile] while the condition holds.", [
    p("condition", {type: "condition"}, {positional: 0, rest: true, required: true}),
  ], {expression: true}),
  command("endwhile", "flow", "Closes a [while] loop."),
  command("break", "flow", "Leaves the innermost [while] loop."),
  command("continue", "flow", "Goes back to the innermost [while] loop's condition (or [for]'s next item)."),
  command("for", "flow", "Runs the lines up to [endfor] once per item of a list (or name of a table).", [
    p("loop", text, {positional: 0, rest: true, required: true,
      description: "`item in list`: item takes each item of the list (each name of a table) in turn. The loop makes item itself, for its lines only; it may not be the name of a variable, parameter, [local] or outer loop variable."}),
  ], {expression: true}),
  command("endfor", "flow", "Closes a [for] loop."),
  // Lists and tables (lowered to [set] calculations).
  command("list.add", "flow", "Adds an item at the end of a list.", [
    p("name", {type: "variable", varType: "list"}, {positional: 0, required: true}),
    p("value", {type: "formula", functions: storyExpressionFunctions}, {positional: 1, required: true,
      description: "Quoted text, a number, a variable or a calculation; text is always quoted (a bare word is a variable). Everything after the list (and the key) is this one calculation, spaces and all ([list.add L a + 3], [list.add L max(1, 2)]); commas count only inside parentheses and quotes, and words left over after a whole calculation are an error (PXSTORY1310)."}),
  ]),
  command("list.remove", "flow", "Takes the first equal item out of a list.", [
    p("name", {type: "variable", varType: "list"}, {positional: 0, required: true}),
    p("value", {type: "formula", functions: storyExpressionFunctions}, {positional: 1, required: true,
      description: "The item to take out: quoted text, a number, a variable or a calculation. Everything after the list (and the key) is this one calculation, spaces and all ([list.add L a + 3], [list.add L max(1, 2)]); commas count only inside parentheses and quotes, and words left over after a whole calculation are an error (PXSTORY1310)."}),
  ]),
  command("list.clear", "flow", "Empties a list.", [
    p("name", {type: "variable", varType: "list"}, {positional: 0, required: true}),
  ]),
  command("table.set", "flow", "Sets the value of a name in a table.", [
    p("name", {type: "variable", varType: "table"}, {positional: 0, required: true}),
    p("key", {type: "formula", functions: storyExpressionFunctions}, {positional: 1, required: true,
      description: "One word: quoted text or a variable holding text."}),
    p("value", {type: "formula", functions: storyExpressionFunctions}, {positional: 2, required: true,
      description: "Quoted text, a number, a variable or a calculation. Everything after the list (and the key) is this one calculation, spaces and all ([table.set T \"k\" n + 2]); commas count only inside parentheses and quotes, and words left over after a whole calculation are an error (PXSTORY1310)."}),
  ]),
  command("table.add", "flow", "Counts a name in a table up (a new name starts at 0).", [
    p("name", {type: "variable", varType: "table"}, {positional: 0, required: true}),
    p("key", {type: "formula", functions: storyExpressionFunctions}, {positional: 1, required: true}),
    p("amount", {type: "formula", functions: storyExpressionFunctions}, {positional: 2, default: "1",
      description: "A whole number, a variable or a calculation. Everything after the list (and the key) is this one calculation, spaces and all ([table.add T \"k\" n * 2]); commas count only inside parentheses and quotes, and words left over after a whole calculation are an error (PXSTORY1310)."}),
  ]),
  command("table.remove", "flow", "Takes a name out of a table.", [
    p("name", {type: "variable", varType: "table"}, {positional: 0, required: true}),
    p("key", {type: "formula", functions: storyExpressionFunctions}, {positional: 1, required: true}),
  ]),
  command("table.clear", "flow", "Empties a table.", [
    p("name", {type: "variable", varType: "table"}, {positional: 0, required: true}),
  ]),
  command("chapter", "flow", "Starts a chapter; every word is the title.", [
    p("title", text, {positional: 0, rest: true, required: true}),
  ]),
  command("wait", "flow", "Pauses the story; without a duration it waits for a click.", [
    p("duration", duration(), {positional: 0,
      description: "How long to pause. Left out, the story waits for a click (what is on screen stays)."}),
  ]),

  // Effect ---------------------------------------------------------------------
  command("transition", "effect", "Reveals every change since the last shown frame together: [transition wipe-left 1s].", [
    ...transitionParameters(false, "style", {positional: 0}).map((parameter) =>
      parameter.name === "duration" ? {...parameter, positional: 1, default: "500ms"} : parameter),
    p("wait", boolean, {default: "true"}),
    p("effect", identifier, {conflicts: ["style", "rule"],
      description: "A project transition effect (.pxeffect); its uniforms are further name=value arguments (softness=, color=... are then its own)."}),
  ], {positionals: "shift", anyOrder: ["style", "duration"]}),
  command("transition.default", "effect", "The transition a later [bg] in this Story uses when it names none.", [
    ...transitionParameters(false, "style", {positional: 0, required: true}).map((parameter) =>
      parameter.name === "duration" ? {...parameter, positional: 1} : parameter),
  ], {positionals: "shift", anyOrder: ["style", "duration"]}),
  command("shake", "effect", "Shakes the stage or the message window.", [
    p("duration", duration(), {positional: 0, required: true}),
    p("amplitude", integer(undefined, undefined, {unit: "px"}), {positional: 1, default: "12"}),
    p("target", enumeration("stage", "window"), {default: "stage"}),
    p("dir", enumeration("h", "v", "r"), {description: "Switches to a quake that swings count times."}),
    p("count", integer(1, 100), {requires: ["dir"]}),
  ]),
  command("flash", "effect", "Flashes the screen with a colour.", [
    p("color", {type: "color", alpha: false}, {default: "ffffff"}),
    p("alpha", number({min: 0, max: 1}), {default: "1"}),
    p("duration", duration(), {positional: 0, default: "200ms"}),
    p("loop", integer(1, 99), {default: "1"}),
  ]),
  command("tone", "effect", "Gives the whole Stage a look: [tone evening], [tone night], [tone memory], or [tone color=#FFB070]; [tone none] returns to the picture as drawn.", [
    p("mode", labelledEnumeration(["evening", "黃昏"], ["night", "夜晚"], ["sepia", "懷舊"], ["memory", "回憶"],
      ["gray", "灰階"], ["none", "無"]), {positional: 0, conflicts: ["color"],
      description: "gray needs graphicsTier gpu-effects; sepia and memory also desaturate there, elsewhere they tint."}),
    p("color", {type: "color", alpha: false}, {conflicts: ["mode"], labels: zh("顏色"),
      description: "A tone of your own: the picture multiplied halfway towards this colour."}),
    p("amount", number({min: 0, max: 1}), {default: "1", labels: zh("強度"), description: "How strong the tone is."}),
    p("duration", duration(60_000), {default: "800ms", description: "How long it takes to change."}),
  ], {requiresAnyOf: ["mode", "color"]}),
  command("particles", "effect", "Weather in front of the characters (or behind with layer=back): [particles snow]; [particles none] clears it.", [
    p("kind", labelledEnumeration(["snow", "雪"], ["rain", "雨"], ["petals", "花瓣"], ["dust", "塵埃"],
      ["embers", "火星"], ["none", "無"]), {positional: 0, required: true}),
    p("amount", labelledEnumeration(["light", "稀疏"], ["normal", "適中"], ["heavy", "濃密"]),
      {default: "normal", labels: zh("數量")}),
    p("wind", number({min: -3, max: 3}), {default: "0", labels: zh("風"),
      description: "-3 blows to the left, 3 to the right."}),
    p("layer", labelledEnumeration(["front", "角色前"], ["back", "角色後"]), {default: "front", labels: zh("層"),
      description: "front: before the characters; back: behind them, before the background. One field each."}),
    p("duration", duration(60_000), {positional: 1, default: "1s",
      description: "How long it takes to fade in (or out, for none; 1.5s then)."}),
  ], {labels: zh("粒子")}),
  command("mask", "effect", "Covers the Stage's edges or all but a shape: [mask vignette], [mask scope], [mask image=heart]; [mask none] takes it away.", [
    p("kind", labelledEnumeration(["vignette", "暗角"], ["memory", "回憶"], ["scope", "望遠鏡"],
      ["keyhole", "鑰匙孔"], ["none", "無"]), {positional: 0, conflicts: ["image"]}),
    p("image", asset("bg"), {conflicts: ["kind"], labels: zh("圖片"),
      description: "A picture of your own over the Stage: its dark parts cover, its white parts show."}),
    p("amount", number({min: 0, max: 1}), {default: "1", labels: zh("強度")}),
    p("duration", duration(60_000), {default: "800ms", description: "How long it takes to come in or go."}),
  ], {requiresAnyOf: ["kind", "image"], labels: zh("遮罩")}),
  command("letterbox", "effect", "Cinema bars at the top and bottom: [letterbox on], [letterbox off].", [
    p("mode", onOff, {positional: 0, required: true}),
    p("size", number({min: 0, max: 0.4}), {default: "0.12", labels: zh("高度"),
      description: "Each bar's height, a fraction of the screen's."}),
    p("color", {type: "color", alpha: false}, {default: "000000", labels: zh("顏色")}),
    p("duration", duration(60_000), {positional: 1, default: "800ms"}),
  ], {labels: zh("遮幅")}),
  command("curtain", "effect", "Fades the Stage to a colour and holds it: [curtain on], [curtain off]. Captions and the message window stay above it.", [
    p("mode", onOff, {positional: 0, required: true}),
    p("color", {type: "color", alpha: false}, {default: "000000", labels: zh("顏色")}),
    p("duration", duration(60_000), {positional: 1, default: "1s"}),
  ], {labels: zh("布幕")}),
  command("caption", "effect", "Words on screen: a place or time card ([caption 三年前 · 東京]) or a subtitle (style=subtitle); [caption none] clears it.", [
    p("text", text, {positional: 0, rest: true, required: true}),
    p("style", labelledEnumeration(["place", "地點時間"], ["subtitle", "字幕"]), {default: "place", labels: zh("樣式")}),
    p("at", labelledEnumeration(["top-left", "左上"], ["top", "上"], ["top-right", "右上"], ["center", "中"],
      ["bottom-left", "左下"], ["bottom", "下"], ["bottom-right", "右下"]), {labels: zh("位置"),
      description: "top-left for a place card, top for a subtitle when left out (captions stand under the message window; use bottom while it is hidden)."}),
    p("duration", duration(60_000), {description: "How long it stays: 4s for a place card; a subtitle stays until the next caption or [caption none]."}),
  ], {labels: zh("字幕")}),
  command("effect", "effect", "Plays a screen effect preset or a project Stage effect; none removes the project effect.", [
    p("value", text, {positional: 0, required: true}),
    p("duration", duration(), {positional: 1,
      description: "How long the effect takes to come in. A project effect takes its uniforms as name=value arguments."}),
  ]),
  command("motion", "effect", "Plays a .pxmotion clip on the stage.", [
    p("asset", {type: "resource", extensions: [".pxmotion"]}, {positional: 0, required: true}),
    p("await", boolean, {default: "false"}),
    p("speed", number({min: 0, max: 16, exclusiveMin: true}), {default: "1"}),
  ]),
  command("motion.stop", "effect", "Stops stage motion."),
  command("timeline", "effect", "Plays a timeline or animation clip.", [
    p("timeline", {type: "resource", extensions: [".pxtimeline", ".pxanim"]}, {positional: 0, required: true}),
    p("await", boolean, {default: "false"}),
    p("speed", number({min: 0, exclusiveMin: true}), {default: "1"}),
  ]),
  command("video", "effect", "Plays a full-screen video.", [
    p("asset", asset("video"), {positional: 0, required: true}),
    p("skippable", boolean, {default: "true"}),
  ]),

  // System ---------------------------------------------------------------------
  command("var", "system", "Declares a game variable: [var affection=0 scope=profile].", [
    p("type", enumeration("boolean", "integer", "number", "string", "list", "table"),
      {description: "Inferred from the default when left out."}),
    p("scope", enumeration("session", "profile"), {default: "session"}),
    p("min", number(), {description: "A number's lowest value: a meter's empty end."}),
    p("max", number(), {description: "A number's highest value: a meter's full end."}),
    p("clamp", boolean, {default: "false", description: "Keep every value set inside min and max."}),
    p("catalog", {type: "identifier"}, {description: "A list or table of this catalogue's ids: screens show each record."}),
  ], {assignment: true}),
  command("set", "system", "Sets a variable to a value or a calculation: [set gold = gold + random(1, 6)].", [
    p("name", {type: "variable"}),
    p("value", {type: "formula", functions: storyExpressionFunctions},
      {description: "A value, or a calculation with + - * / % ( ) and random(), chance(), min(), max(), abs(), floor(), ceil(), round()."}),
  ], {assignment: true}),
  command("add", "system", "Adds to an integer variable.", [
    p("name", {type: "variable", varType: "integer"}, {positional: 0, required: true}),
    p("amount", integer(-maximumSafeInteger, maximumSafeInteger), {positional: 1, required: true}),
  ]),
  command("input", "system", "Asks the player for text and stores it in a string variable.", [
    p("var", {type: "variable", varType: "string"}, {positional: 0, required: true}),
    p("prompt", text),
    p("default", text),
    p("max", integer(1, 256), {default: "32"}),
  ]),
  command("notice", "system", "Shows a short notice on the HUD ([notice 獲得了鑰匙]): the notice.text channel any screen can show. {name} fills in values; a load or rollback does not show it again.", [
    p("text", text, {positional: 0, rest: true, required: true}),
    p("duration", duration(60_000), {default: "2.5s", description: "How long the HUD's notice panel shows it."}),
  ]),
  command("hud", "system", "Shows or hides the message window and HUD.", [
    p("visible", boolean, {positional: 0, required: true}),
    p("duration", duration(10_000), {positional: 1, default: "200ms"}),
  ]),
  command("ui", "system", "Opens a Player UI route.", [
    p("route", {type: "route"}, {positional: 0, required: true}),
    p("operation", enumeration("push", "replace", "modal", "back"), {default: "push"}),
  ]),
  command("auto", "system", "Turns story-driven auto play on or off.", [
    p("mode", enumeration("on", "off"), {positional: 0, required: true}),
    p("speed", integer(0, 1000, {unit: "ms/char"})),
    p("wait", duration(60_000)),
    p("lock", boolean, {description: "Also ignores the player until [auto off]."}),
  ]),
  command("skip.stop", "system", "Stops skipping."),
  command("skip.disable", "system", "Disables skipping."),
  command("skip.enable", "system", "Enables skipping again."),
  command("unlock", "system", "Unlocks a gallery item, scene or other extra.", [
    p("kind", identifier, {positional: 0, required: true}),
    p("id", identifier, {positional: 1, required: true}),
  ]),
  command("macro", "system", "Defines a macro: [macro name param other=default] ... [endmacro].", [
    p("name", identifier, {positional: 0, required: true}),
  ], {block: "macro", variadic: true}),
  command("endmacro", "system", "Closes a [macro].", [], {closes: "macro", hidden: true}),
  command("id", "system", "Pins the save identity of the next operation; a build makes it from the .pxids.json sidecar, never written in Story (PXSTORY1419).", [
    p("value", identifier, {positional: 0, required: true}),
  ], {hidden: true}),
];

function extensionKind(parameter: ExtensionParameter): StoryValueKind {
  if (parameter.enum !== undefined)
    return {type: "enum", values: parameter.enum.map((value) => typeof value === "string" ? value : JSON.stringify(value))};
  const range = parameter.range;
  switch (parameter.type) {
    case "boolean": return boolean;
    case "integer":
    case "number":
      return {type: parameter.type,
        ...(range?.minimum === undefined ? {} : {min: range.minimum}),
        ...(range?.maximum === undefined ? {} : {max: range.maximum})};
    case "string": return text;
    case "token":
    case "uuid": return identifier;
    case "resource": return {type: "resource", extensions: [],
      ...(parameter.resourceFilter === undefined ? {} : {filter: parameter.resourceFilter})};
    case "vec2": return {type: "vec2"};
    case "color": return {type: "color", alpha: true};
    case "rect":
    case "array":
    case "object":
    case "null": return {type: "json"};
  }
}

function extensionDefault(value: JsonValue | undefined): string | undefined {
  if (value === undefined) return undefined;
  return typeof value === "string" ? value : JSON.stringify(value);
}

/** Describes a .pxextension command. Extension arguments are always named. */
// The built-in commands with every label the editors use (the schema's own
// zh-TW labels win; story-command-labels.ts adds the rest and the other
// languages).
const mergeLabels = (own: StoryLabels | undefined, found: StoryLabels | undefined): StoryLabels | undefined =>
  found === undefined ? own : own === undefined ? found : {...found, ...own};

function withLabels(command: StoryCommandSchema): StoryCommandSchema {
  const parameters = command.parameters.map((parameter): StoryCommandParameter => {
    const labels = mergeLabels(parameter.labels,
      storyParameterLabels[`${command.name}.${parameter.name}`] ?? storyParameterLabels[parameter.name]);
    const kind = parameter.kind;
    let labelledKind: StoryValueKind = kind;
    if (kind.type === "enum" || kind.type === "position") {
      const values = Object.fromEntries(kind.values.flatMap((value) => {
        const found = mergeLabels(kind.labels?.[value],
          storyValueLabels[`${command.name}.${parameter.name}.${value}`] ?? storyValueLabels[value]);
        return found === undefined ? [] : [[value, found] as const];
      }));
      if (Object.keys(values).length > 0) labelledKind = {...kind, labels: values};
    }
    return {...parameter, ...(labels === undefined ? {} : {labels}), kind: labelledKind};
  });
  const labels = mergeLabels(command.labels, storyCommandLabels[command.name]);
  return {...command, ...(labels === undefined ? {} : {labels}), parameters};
}

const builtinSchema: readonly StoryCommandSchema[] = unlabelledBuiltinSchema.map(withLabels);

/** A manifest's `labels` as StoryLabels (zh-TW first, else English, else the display name). */
function extensionLabels(labels: ExtensionLocalizedText | undefined, displayName: string | undefined): StoryLabels | undefined {
  if (labels === undefined) return undefined;
  const base = labels["zh-TW"] ?? labels.en ?? displayName;
  if (base === undefined) return undefined;
  return {...labels, "zh-TW": base};
}

function extensionDescriptions(descriptions: ExtensionLocalizedText | undefined): StoryDescriptions | undefined {
  return descriptions === undefined || Object.keys(descriptions).length === 0 ? undefined : {...descriptions};
}

export function extensionCommandSchema(descriptor: ExtensionCommand): StoryCommandSchema {
  const labels = extensionLabels(descriptor.labels, descriptor.displayName);
  const descriptions = extensionDescriptions(descriptor.descriptions);
  return {
    name: descriptor.id,
    family: "system",
    description: descriptor.description ?? descriptor.displayName ?? descriptor.id,
    ...(labels === undefined ? {} : {labels}),
    ...(descriptions === undefined ? {} : {descriptions}),
    positionals: "fixed",
    extension: true,
    parameters: descriptor.parameters.map((parameter) => {
      const fallback = extensionDefault(parameter.default);
      const parameterLabels = extensionLabels(parameter.labels, parameter.displayName);
      const parameterDescriptions = extensionDescriptions(parameter.descriptions);
      return {
        name: parameter.name,
        kind: extensionKind(parameter),
        ...(parameter.required === true ? {required: true} : {}),
        ...(fallback === undefined ? {} : {default: fallback}),
        ...(parameter.description === undefined ? {} : {description: parameter.description}),
        ...(parameterLabels === undefined ? {} : {labels: parameterLabels}),
        ...(parameterDescriptions === undefined ? {} : {descriptions: parameterDescriptions}),
        ...(parameter.optionsFrom === undefined ? {} : {optionsFrom: parameter.optionsFrom}),
      };
    }),
  };
}

function macroKind(type: StoryMacroParameterType | undefined): StoryValueKind {
  if (type === undefined) return text;
  switch (type.kind) {
    case "text": return text;
    case "number": return number();
    case "flag": return boolean;
    case "character": return {type: "character"};
    case "position": return position;
    case "transition": return enumeration(...storyTransitionStyleNames);
    case "choice": return enumeration(...type.values);
    case "asset": return type.category === "rule"
      ? {type: "asset", category: "rule", builtins: storyBuiltinRules} : asset(type.category);
  }
}

/**
 * Describes an author-defined command: its parameters in order (each may be
 * written without its name, in that order), their kinds and defaults, and the
 * comment above its [macro] line as the description.
 */
export function macroCommandSchema(definition: StoryMacroDefinition): StoryCommandSchema {
  return {
    name: definition.name,
    family: "system",
    description: definition.description ?? `[${definition.name}] (macro)`,
    ...(definition.labels === undefined ? {} : {labels: definition.labels}),
    positionals: "fixed",
    macro: {source: definition.origin ?? definition.node.span.path ?? "", line: definition.node.span.start.line},
    parameters: definition.parameters.map((parameter, index) => ({
      name: parameter.name,
      kind: macroKind(parameter.type),
      positional: index,
      ...(parameter.defaultValue === undefined ? {required: true} : {default: parameter.defaultValue}),
      ...(parameter.description === undefined ? {} : {description: parameter.description}),
      ...(parameter.labels === undefined ? {} : {labels: parameter.labels}),
    })),
  };
}

/**
 * Every built-in Story command, then the commands of the given extensions,
 * then author-defined commands (collectStoryMacros gives a Story's, with the
 * project's storyMacros). The result is plain JSON, safe to serialize.
 */
export function storyCommandSchema(extensions: readonly ExtensionCommand[] = [],
  options: {readonly macros?: Iterable<StoryMacroDefinition>} = {}): readonly StoryCommandSchema[] {
  return [...builtinSchema, ...extensions.map(extensionCommandSchema),
    ...[...options.macros ?? []].map(macroCommandSchema)];
}

export interface StoryCommandCompletion {
  readonly id: string;
  readonly parameters: readonly {readonly name: string; readonly required: boolean; readonly values?: readonly JsonValue[]}[];
}

function completionValues(kind: StoryValueKind): readonly JsonValue[] | undefined {
  switch (kind.type) {
    case "boolean": return [true, false];
    case "enum":
    case "ease":
    case "position":
    case "scene": return kind.values;
    default: return undefined;
  }
}

/** Command names and argument names for completion, derived from storyCommandSchema. */
export function storyCommandCompletions(extensions: readonly ExtensionCommand[] = []): readonly StoryCommandCompletion[] {
  return storyCommandSchema(extensions).map((schema) => ({
    id: schema.name,
    parameters: schema.parameters.map((parameter) => {
      const values = schema.extension === true
        ? extensions.find((item) => item.id === schema.name)?.parameters
          .find((item) => item.name === parameter.name)?.enum
        : completionValues(parameter.kind);
      return {name: parameter.name, required: parameter.required === true,
        ...(values === undefined ? {} : {values})};
    }),
  }));
}

/** One inline text tag, for editors that offer them inside dialogue. */
export interface StoryTextTagSchema {
  /** The tag as written, `[name]` or `[name=value]` or `[name value]`. */
  readonly name: string;
  /** How it is written, for an insert menu. */
  readonly form: string;
  /** The closing tag, when it has one. */
  readonly closes?: string;
  /** `start`: only at the start of a line; `end`: meant for the end. */
  readonly where?: "start" | "end";
  /** Whether a choice option's text may hold it (PXSTORY1197 otherwise). */
  readonly inChoice: boolean;
  /** Whether it must be closed on its line (PXSTORY1189 otherwise). */
  readonly mustClose?: true;
  readonly description: string;
}

/** Every inline tag dialogue and narration may hold. */
export const storyTextTags: readonly StoryTextTagSchema[] = [
  {name: "b", form: "[b]", closes: "[/b]", inChoice: true, description: "Bold."},
  {name: "i", form: "[i]", closes: "[/i]", inChoice: true, description: "Italic."},
  {name: "size", form: "[size=150%]", closes: "[/size]", inChoice: true, description: "Text size: 10%-400% or 1-400 pixels."},
  {name: "color", form: "[color=#RRGGBB]", closes: "[/color]", inChoice: true, description: "Text colour."},
  {name: "font", form: "[font=path]", closes: "[/font]", inChoice: true, description: "A project font file."},
  {name: "ruby", form: "[ruby=reading]", closes: "[/ruby]", inChoice: true, description: "A reading above its base text."},
  {name: "u", form: "[u]", closes: "[/u]", inChoice: true, mustClose: true, description: "Underlined."},
  {name: "s", form: "[s]", closes: "[/s]", inChoice: true, mustClose: true,
    description: "Struck through (to stop the story, write [end])."},
  {name: "link", form: "[link=tips:entry]", closes: "[/link]", inChoice: false, mustClose: true,
    description: "A link: tips:<entry> opens a TIPS entry, action:<id> runs a Player action, an http(s) address opens in the browser when the project allows it; any other name goes to extensions (text.link)."},
  {name: "wave", form: "[wave]", closes: "[/wave]", inChoice: false,
    description: "The glyphs rise and fall in a wave: [wave amp=4 speed=1 spread=0.5]. An extension's textTags add more."},
  {name: "shake", form: "[shake]", closes: "[/shake]", inChoice: false,
    description: "The glyphs tremble in place: [shake amp=2 speed=18]."},
  {name: "if", form: "[if condition]", closes: "[/if]", inChoice: true, mustClose: true,
    description: "Shows the enclosed text only while the condition is true; [else] inside it shows the rest otherwise."},
  {name: "{}", form: "{name}", inChoice: true,
    description: "Shows a variable's value, or a calculation's: {gold}, {gold * 2}, {count(list)}, {item(list, 1)}."},
  {name: "[[", form: "[[", inChoice: true, description: "A [ shown as text (] needs nothing)."},
  {name: "{{", form: "{{", inChoice: true, description: "A { shown as text (} needs nothing)."},
  {name: "br", form: "[br]", inChoice: true, description: "A line break."},
  {name: "w", form: "[w 500ms]", inChoice: false, description: "Pauses the typewriter before the next character (0-60s)."},
  {name: "w", form: "[w]", inChoice: false, description: "Waits for a click inside the line; the line goes on after it (a line of only [w] is [wait])."},
  {name: "speed", form: "[speed 50%]", closes: "[/speed]", inChoice: false, description: "Reveals at 10%-1000% of the player's speed."},
  {name: "nowait", form: "[nowait]", closes: "[/nowait]", inChoice: false, description: "Shows the enclosed text at once."},
  {name: "nw", form: "[nw]", where: "end", inChoice: false,
    description: "Once the whole line is shown, the story goes on without a click; with the lines it flows into, one rollback step."},
  {name: "extend", form: "[extend]", where: "start", inChoice: false,
    description: "The line goes on in the message on screen instead of replacing it; it keeps the speaker, so it names none."},
];

/** One option of a dialogue line, `@name[...]`; each applies to that line only. */
export interface StoryLineOptionSchema {
  readonly name: string;
  readonly kind: StoryValueKind;
  /** Written as a bare word (`@kei[smile left]`), never by name. */
  readonly bare?: boolean;
  readonly description: string;
  readonly labels?: StoryLabels;
}

/** The options a dialogue line takes: `@kei[smile left voice=k042 act=nod]`. */
export const storyLineOptions: readonly StoryLineOptionSchema[] = [
  {name: "expression", kind: {type: "expression"}, bare: true, description: "Shows the speaker with this expression."},
  {name: "position", kind: position, bare: true, description: "Shows the speaker at this position."},
  {name: "voice", kind: asset("voice"), description: "Plays this voice with the line."},
  {name: "act", kind: {type: "enum", values: [...storyActorActions], labels: Object.fromEntries(storyActorActions
    .flatMap((action) => { const found = storyValueLabels[`act.preset.${action}`]; return found ? [[action, found]] : []; }))},
  description: "Plays a character action with the line."},
  {name: "face", kind: {type: "expression"},
    description: "The face the message window shows for this line (none hides it)."},
  {name: "direction", kind: labelledEnumeration(["off", "關"]), labels: zh("自動演出"),
    description: "off: the line leaves automatic direction as it is (the focus stays where it was)."},
];
