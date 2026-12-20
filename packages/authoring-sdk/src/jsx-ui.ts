import {validateDocument} from "./contracts.js";
import {
  Fragment,
  isUiElement,
  uiElementMarker,
  uiJsxSourceMarker,
  uiLintMarker,
  type UiChild,
  type UiElement,
  type UiJsxSource,
} from "./jsx-runtime.js";
import {stableUuid} from "./stable-uuid.js";
import type {AuthoringDiagnostic, JsonValue, Result} from "./types.js";
import {
  lowerUiMotion,
  type UiAnimation,
  type UiHandlers,
  type UiInteractionStates,
  type UiMotionNode,
  type UiStateMachine,
  type UiStateTransition,
} from "./ui-animation.js";

export type UiNodeKind = "control" | "label" | "button" | "image" | "stack" |
  "hbox" | "vbox" | "grid" | "group" | "leaf";
export type UiAlignment = "start" | "center" | "end" | "fill";
export type UiSizeRule = "fixed" | "fill" | "content";

export interface UiLayout {
  readonly mode: "free" | "container";
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
  readonly anchorX: number;
  readonly anchorY: number;
  readonly anchorRight: number;
  readonly anchorBottom: number;
  readonly pivotX: number;
  readonly pivotY: number;
  readonly margin: number;
  readonly alignment: UiAlignment;
  readonly sizeRule: UiSizeRule;
}

export type UiLayoutProps = Partial<UiLayout>;

export interface UiPoint {
  readonly x: number;
  readonly y: number;
}

export interface UiSize {
  readonly width: number;
  readonly height: number;
}

export type UiAnchorPreset = "top-left" | "top" | "top-right" | "left" |
  "center" | "right" | "bottom-left" | "bottom" | "bottom-right" | "fill";

export interface UiAppearance {
  readonly backgroundColor?: string;
  readonly textColor?: string;
  readonly opacity?: number;
  readonly styleToken?: string | null;
  readonly hoverBackgroundColor?: string | null;
  readonly focusColor?: string | null;
  readonly disabledOpacity?: number;
  /** Box decoration, drawn behind the control without a texture. */
  readonly cornerRadius?: number;
  readonly borderWidth?: number;
  readonly borderColor?: string | null;
  readonly hoverBorderColor?: string | null;
  readonly hoverTextColor?: string | null;
  /**
   * While the pointer holds the button down. Left out: the hover colour a
   * shade deeper (a Button with hoverBackgroundColor), else as at rest.
   */
  readonly pressedBackgroundColor?: string | null;
  readonly pressedBorderColor?: string | null;
  readonly pressedTextColor?: string | null;
  /** While the control is disabled. Left out: its own colours at `disabledOpacity`. */
  readonly disabledBackgroundColor?: string | null;
  readonly disabledBorderColor?: string | null;
  readonly disabledTextColor?: string | null;
  /** The background fades from `backgroundColor` to this colour. */
  readonly gradientColor?: string | null;
  readonly gradientDirection?: "vertical" | "horizontal";
  readonly shadowColor?: string | null;
  readonly shadowBlur?: number;
  readonly shadowOffsetX?: number;
  readonly shadowOffsetY?: number;
}

/** Friendly authoring aliases; these are lowered to canonical appearance fields. */
export interface UiStyle extends UiAppearance {
  readonly background?: string;
  readonly color?: string;
  readonly token?: string | null;
  readonly hoverBackground?: string | null;
  /** `pressedBackgroundColor` */
  readonly pressedBackground?: string | null;
  /** `disabledBackgroundColor` */
  readonly disabledBackground?: string | null;
  readonly focus?: string | null;
  /** `cornerRadius` */
  readonly radius?: number;
  /** `[width, color]`: `borderWidth` and `borderColor` */
  readonly border?: readonly [number, string];
  /** `[from, to]` or `[from, to, "horizontal"]`: `backgroundColor` fading to `gradientColor` */
  readonly gradient?: readonly [string, string] | readonly [string, string, "vertical" | "horizontal"];
  /** `{color, blur, x, y}`: the soft drop shadow */
  readonly shadow?: {readonly color: string; readonly blur?: number; readonly x?: number; readonly y?: number};
}

const boxAppearanceKeys = ["cornerRadius", "borderWidth", "borderColor", "hoverBorderColor",
  "hoverTextColor", "pressedBorderColor", "pressedTextColor", "disabledBorderColor", "disabledTextColor",
  "gradientColor", "gradientDirection", "shadowColor", "shadowBlur",
  "shadowOffsetX", "shadowOffsetY"] as const;

/** How a bound number shows as text, with the separators of the player's language. */
export interface UiNumberFormat {
  /** Fixed decimals (0 to 10); left out, as many as the number needs (at most 6). */
  readonly decimals?: number;
  /** Thousands separator: `1,234,567` (`1.234.567` in German, `1 234 567` in French). */
  readonly grouping?: boolean;
  /** Multiplied first: 100 with `suffix: "%"` shows a 0..1 share as a percent. */
  readonly scale?: number;
  readonly prefix?: string;
  /** A unit: `" G"`, `"円"`, `"%"`. */
  readonly suffix?: string;
}

export interface UiBinding {
  /** The UI data path; with `template`, a localised template (`strings.<key>`) used when the locale has it. */
  readonly path?: string;
  readonly formatter?: string;
  /**
   * Text with values, updated live: `{name}` a Story variable as a line shows
   * it, `{a.b}` any UI data path (`{item.name}` in a list item), `{x:,.2}` a
   * number with thousands separators and 2 decimals, `{x:.0%}` a share as a
   * percent, `{{` a brace. A name nothing publishes stays as written.
   */
  readonly template?: string;
  /** Show the bound number as text in this format. */
  readonly format?: UiNumberFormat;
  /**
   * True while the number at `path` is `op` the `value`, or the number at
   * another `path`: for `visible`, `enabled` and other true-or-false
   * properties. Updated live. `visibleWhen="vars.coins > 0"` writes it.
   * @experimental
   */
  readonly compare?: UiBindingCompare;
}

/** A comparison of two numbers (a binding's `compare`). @experimental */
export type UiBindingCompare =
  | {readonly op: UiBindingCompareOp; readonly value: number; readonly path?: never}
  | {readonly op: UiBindingCompareOp; readonly path: string; readonly value?: never};

/** `==` equal, `!=` not equal, `<`, `<=`, `>`, `>=`. @experimental */
export type UiBindingCompareOp = "==" | "!=" | "<" | "<=" | ">" | ">=";

const comparisonPattern =
  /^\s*([A-Za-z0-9_\u0080-\uFFFF]+(?:\.[A-Za-z0-9_\u0080-\uFFFF]+|\[\d+\])*)\s*(==|!=|<=|>=|<|>|=|≠|≤|≥)\s*(.+?)\s*$/u;

/**
 * Reads a condition written as text: `"vars.coins > 0"`, `"vars.coins >= vars.price"`
 * (`=`, `≠`, `≤`, `≥` too), `"flag"` or `"!flag"`.
 * @experimental
 */
export function parseUiCondition(text: string): UiBinding {
  const compared = comparisonPattern.exec(text);
  if (compared === null) {
    const negated = text.trim().startsWith("!");
    const path = (negated ? text.trim().slice(1) : text).trim();
    return negated ? {path, formatter: "Not"} : {path};
  }
  const op = ({"=": "==", "≠": "!=", "≤": "<=", "≥": ">="} as Record<string, UiBindingCompareOp>)[compared[2]!] ??
    compared[2] as UiBindingCompareOp;
  const right = compared[3]!;
  const number = Number(right);
  if (right !== "" && Number.isFinite(number) && /^[-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?$/iu.test(right))
    return {path: compared[1]!, compare: {op, value: number}};
  if (/^[A-Za-z_\u0080-\uFFFF][A-Za-z0-9_\u0080-\uFFFF]*(?:\.[A-Za-z0-9_\u0080-\uFFFF]+|\[\d+\])*$/u.test(right))
    return {path: compared[1]!, compare: {op, path: right}};
  throw new TypeError(`The condition ${JSON.stringify(text)} compares with ${JSON.stringify(right)}, which is neither a number nor a path`);
}

export type UiBindings = Readonly<Record<string, UiBinding>>;

export interface UiAction {
  readonly id: string;
  readonly arguments?: Readonly<Record<string, JsonValue>>;
}

export interface UiItemSource {
  /** Typed ViewModel array. Template bindings use `item` as their root. */
  readonly path: string;
  /** Unique string or integer field within each item object. */
  readonly key: string;
  /** Per-item rectangle field for ItemsPlaced: {x, y, width, height}. */
  readonly placement?: string;
}

export interface UiComponentSignalBinding {
  readonly id: string;
  readonly arguments?: Readonly<Record<string, JsonValue>>;
  readonly argumentBindings?: Readonly<Record<string, string>>;
}

export interface UiComponentInstance {
  readonly componentId: string;
  readonly instanceRootId: string;
  readonly sourceNodeId: string;
  readonly sourcePath: readonly string[];
  readonly overrides?: readonly string[];
  readonly publicProperties?: Readonly<Record<string, JsonValue>>;
  readonly publicSignals?: Readonly<Record<string, UiComponentSignalBinding | null>>;
}

export interface UiComponentSlot {
  readonly instanceRootId: string;
  readonly slotId: string;
}

export interface UiNodeProps {
  /** A canonical UUID is preserved. Any other value is used as a stable ID seed. */
  readonly id?: string;
  /** Stable semantic seed for generated UUIDs. JSX key is also supported. */
  readonly stableId?: string;
  readonly key?: string | number;
  readonly name?: string;
  readonly visible?: boolean;
  readonly locked?: boolean;
  /** Canonical layout escape hatch. Prefer the direct shorthand props below. */
  readonly layout?: UiLayoutProps;
  readonly position?: UiPoint | readonly [x: number, y: number];
  readonly size?: UiSize | readonly [width: number, height: number];
  readonly x?: number;
  readonly y?: number;
  readonly width?: number;
  readonly height?: number;
  readonly margin?: number;
  readonly align?: UiAlignment;
  readonly fill?: boolean;
  readonly anchor?: UiAnchorPreset;
  readonly pivot?: UiPoint | readonly [x: number, y: number];
  /** Canonical appearance escape hatch. `style` offers concise CSS-like aliases. */
  readonly appearance?: UiAppearance;
  readonly style?: UiStyle;
  readonly runtimeProperties?: Readonly<Record<string, JsonValue>>;
  /** Common native Control interaction properties. */
  readonly focusMode?: "None" | "Click" | "All";
  readonly mouseFilter?: "Stop" | "Pass" | "Ignore";
  /** Capture pointer navigation and keyboard focus while visible. */
  readonly modalCapture?: boolean;
  readonly hoverSoundPath?: string;
  readonly activateSoundPath?: string;
  /** Clip children to this control's rectangle. */
  readonly clipContent?: boolean;
  /** Fade (and optionally slide from `offset`) when the control becomes visible. */
  readonly showTransition?: UiVisibilityTransition;
  /** Fade (and optionally slide to `offset`) when the control is hidden. */
  readonly hideTransition?: UiVisibilityTransition;
  /** Use linear instead of eased show/hide transitions. */
  readonly linearTransition?: boolean;
  /**
   * Seconds between the show transitions of consecutive visible children:
   * on a Group its children, on a list or grid its items (with
   * `itemShowTransition`), so they come in one after another.
   */
  readonly stagger?: number;
  /** Scale the control eases to while the pointer is over it (1.05 grows it 5%). */
  readonly hoverScale?: number;
  /** The show transition every item of a ListView/GridView plays when it fills. */
  readonly itemShowTransition?: UiVisibilityTransition;
  /** Hover scale of every item of a ListView/GridView. */
  readonly itemHoverScale?: number;
  /**
   * Sound played as the control appears: when its show transition starts,
   * after its `delay` and any parent `stagger` (once its parents have begun
   * to show), or at once without a transition, and the sound's own `delay`
   * after that. On a screen's root, `{path, delay: 1.5}` plays 1.5s after
   * the screen opens without holding the screen back.
   */
  readonly showSound?: string | UiSound;
  /** Sound played as the control starts to hide. */
  readonly hideSound?: string | UiSound;
  readonly bindings?: UiBindings;
  /** Shorthand bindings; a `"!path"` string applies the `Not` formatter. */
  readonly bind?: Readonly<Record<string, string | UiBinding>>;
  /** Shows the current locale's `strings[textKey]`, following language changes. */
  readonly textKey?: string;
  /**
   * Text with values in it, updated live: `"日期：{日期}"`, `"{gold:,} G"`
   * (see UiBinding.template). With `textKey`, the locale's `strings[textKey]`
   * is the template in that language and this one the source.
   */
  readonly template?: string;
  /** Visible only while the UI data path is true; `"!path"` negates it; `"vars.coins > 0"` compares numbers. */
  readonly visibleWhen?: string;
  /** Enabled only while the UI data path is true; `"!path"` negates it; `"vars.coins >= vars.price"` compares numbers. */
  readonly enabledWhen?: string;
  readonly onClick?: UiAction;
  readonly action?: string | UiAction;
  readonly accessibilityLabel?: string;
  readonly accessibilityRole?: string;
  readonly accessibilityDescription?: string;
  readonly accessibilityFocusOrder?: number;
  readonly componentInstance?: UiComponentInstance;
  readonly componentSlot?: UiComponentSlot;
  readonly itemSource?: UiItemSource;
  /**
   * Plays when the scene opens (its first state, `enter` without a state
   * machine): `animate={fadeIn(400)}`,
   * or several at once: `animate={[fadeIn(), slideIn("up")]}`.
   */
  readonly animate?: UiAnimation;
  /** Plays when the scene leaves (its `exit` state, which splash screens use). */
  readonly exit?: UiAnimation;
  /** Looks for interaction states: `states={{hover: {scale: 1.05}, pressed: {scale: 0.97}}}`. */
  readonly states?: UiInteractionStates;
  /** How `states` blend into each other (120ms, easeOut by default). */
  readonly transition?: UiStateTransition;
  /** Steps run when a signal fires: `on={{clicked: [goTo("out"), wait(300), actions.screen.title]}}`. */
  readonly on?: UiHandlers;
  readonly children?: UiChild;
}

export interface UiVisibilityTransition {
  readonly seconds: number;
  /**
   * Pixels the control slides from (show) or to (hide): `[x, y]`, or
   * `{x}` / `{y}` to set one axis and keep the Runtime default of the other
   * (a control slides up 8px on show and does not slide on hide).
   */
  readonly offset?: readonly [x: number, y: number] | {readonly x?: number; readonly y?: number};
  /** Slide curve: `quad` (default), `linear`, `cubic`, or `back`, which
   * overshoots and settles on show and pulls back before leaving on hide. */
  readonly ease?: "quad" | "linear" | "cubic" | "back";
  /** Seconds to wait, unseen, before the show starts (show only). */
  readonly delay?: number;
  /** Reveal from (show) or take away towards (hide) this edge: `left` wipes left to right. */
  readonly wipe?: "none" | "left" | "right" | "up" | "down";
  /** Scale it grows from (show) or ends at (hide); 1 is none. */
  readonly scale?: number;
  /** Fade the opacity too (default true); `false` with `wipe` is a pure wipe. */
  readonly fade?: boolean;
}

/** A UI sound, played on the SE channel at the player's SE volume. */
export interface UiSound {
  readonly path?: string;
  /** Files of which one is picked at random each time; they replace `path`. */
  readonly variants?: readonly string[];
  /** Volume before the player's SE volume, 0 to 1 (default 1). */
  readonly volume?: number;
  /** Seconds after the control begins to show (showSound only, 0 to 10). */
  readonly delay?: number;
}

export interface ItemsViewProps extends UiNodeProps {
  readonly items: UiItemSource;
  readonly columns?: number;
  readonly itemExtent?: readonly [width: number, height: number];
  readonly gap?: readonly [x: number, y: number];
  readonly overscan?: number;
}

export interface ItemsPlacedProps extends Omit<UiNodeProps, "itemSource"> {
  readonly items: UiItemSource & {readonly placement: string};
  /**
   * Where the Player puts story choices when this view lists
   * `dialogue.choices`: `area` is the middle choice bar `[x, y, width, height]`
   * in this view's space, and each choice moves down by `pitch` times its
   * offset. `rows` gives the offsets for a choice count, e.g.
   * `{2: [-1, 1], 3: [-1.5, 0, 1.5]}`; other counts sit one pitch apart.
   */
  readonly choiceLayout?: {
    readonly area: readonly [x: number, y: number, width: number, height: number];
    readonly pitch?: number;
    readonly rows?: Readonly<Record<number, readonly number[]>>;
  };
}

export interface ControlProps extends UiNodeProps {
  readonly kind?: UiNodeKind;
  readonly runtimeType?: string;
  /** Caption of a native control that shows one, such as a CheckBox. */
  readonly text?: string;
}

export interface ModalProps extends Omit<UiNodeProps, "children"> {
  /** The panel receives `children` in panel-local coordinates. */
  readonly panel: Readonly<{x: number; y: number; width: number; height: number}>;
  readonly children?: UiChild;
  /** Optional authored scrim image. Without one, a translucent color is used. */
  readonly backdropPath?: string;
  readonly backdropColor?: string;
  readonly backdropAction?: string | UiAction;
  readonly backdropLabel?: string;
}

/**
 * Text too long for its box. It first shrinks, a pixel size at a time, down
 * to `minFontSize`; if it still does not fit it is cut at the box's edge
 * (`textOverflow: "clip"`, the default) or ends in an ellipsis on its last
 * line (`"ellipsis"`). `maxLines` caps the lines it takes (0 or absent: as
 * many as the box holds). Decided on the whole text with the font it is
 * drawn in, the same in the Player and both Previews.
 */
export interface TextFitProps {
  /** The smallest size the text shrinks to, 1..512; absent or 0: it never shrinks. */
  readonly minFontSize?: number;
  readonly textOverflow?: "clip" | "ellipsis";
  /** The most lines the text takes, 1..64. A Button with a fit policy wraps its caption unless this is 1. */
  readonly maxLines?: number;
}

/** `minFontSize`, `textOverflow` and `maxLines` as runtime properties, checked. */
function textFitProperties(component: string, props: TextFitProps): Record<string, JsonValue> {
  const result: Record<string, JsonValue> = {};
  const {minFontSize, textOverflow, maxLines} = props;
  if (minFontSize !== undefined) {
    if (typeof minFontSize !== "number" || !Number.isInteger(minFontSize) || minFontSize < 0 || minFontSize > 512)
      throw new TypeError(`${component} minFontSize must be a whole number of pixels from 0 to 512`);
    result.minFontSize = minFontSize;
  }
  if (textOverflow !== undefined) {
    if (textOverflow !== "clip" && textOverflow !== "ellipsis")
      throw new TypeError(`${component} textOverflow must be "clip" or "ellipsis"`);
    result.textOverflow = textOverflow;
  }
  if (maxLines !== undefined) {
    if (typeof maxLines !== "number" || !Number.isInteger(maxLines) || maxLines < 0 || maxLines > 64)
      throw new TypeError(`${component} maxLines must be a whole number from 0 to 64`);
    result.maxLines = maxLines;
  }
  return result;
}

export interface TextProps extends Omit<UiNodeProps, "children">, TextFitProps {
  readonly text?: string;
  readonly fontSize?: number;
  /** Project font file for this label; the theme font is used otherwise. */
  readonly font?: string;
  /** Extra pixels between the characters of a single-line label. */
  readonly letterSpacing?: number;
  /**
   * The Player never recolours this label: on the HUD's `Speaker` label, a
   * speaking character's `nameColor` (and `nameStyle` colour or gradient) is
   * not applied, so the name keeps the screen's colour on its name plate.
   */
  readonly keepColor?: boolean;
  readonly wrap?: boolean;
  /** Outline width in pixels, 0..12. */
  readonly outlineSize?: number;
  readonly outlineColor?: string;
  /** Drop shadow under the glyphs and outline; x and y default to 2, blur (0..8 px) to 0. */
  readonly textShadow?: UiTextShadow;
  /**
   * Fill gradient replacing the text colour: `[top, bottom]`, or
   * `[from, to, "horizontal"]` across the text. The outline keeps its colour.
   */
  readonly textGradient?: UiTextGradient;
  /**
   * Faux bold for fonts without a bold face: `true` (about 4% of the font
   * size, at least a pixel; lowers to `fauxBold: -1`, resolved at runtime) or
   * pixels added on each side of the glyphs, 0..4.
   */
  readonly bold?: boolean | number;
  /** Faux italic: `true` (12 degrees) or a slant in degrees, -20..20, leaning right about the baseline. */
  readonly italic?: boolean | number;
  readonly horizontalAlignment?: "Left" | "Center" | "Right";
  readonly verticalAlignment?: "Top" | "Center" | "Bottom";
  readonly children?: string | number | readonly (string | number)[];
}

/** A text drop shadow. Colours are `#RRGGBB` or `#RRGGBBAA`. */
export interface UiTextShadow {
  readonly color: string;
  readonly x?: number;
  readonly y?: number;
  readonly blur?: number;
}

export type UiTextGradient = readonly [from: string, to: string] |
  readonly [from: string, to: string, direction: "vertical" | "horizontal"];

export interface ColorRectProps extends UiNodeProps {
  /** #RRGGBB or #RRGGBBAA. */
  readonly color: string;
}

/** Nine-slice margins in image pixels: one number for every side, or `[left, top, right, bottom]`. */
export type UiSlice = number | readonly [left: number, top: number, right: number, bottom: number];

export interface ImageProps extends UiNodeProps {
  readonly assetId?: string | null;
  readonly path?: string;
  readonly scaleMode?: "Stretch" | "Fit" | "Fill" | "Original";
  readonly lockAspectRatio?: boolean;
  readonly opacity?: number;
  /** Atlas cell `[x, y, width, height]` in image pixels; placed like a whole image of that size. */
  readonly region?: readonly [x: number, y: number, width: number, height: number];
  /**
   * Draw the image as a nine-slice: these image pixels at the edges keep
   * their size (corners) or stretch along one axis (sides) while the middle
   * fills the rest, so one frame or panel image fits any size.
   */
  readonly slice?: UiSlice;
  /** Drawn size of the slice border relative to the image: 0.5 for an image made at twice the layout's resolution. Default 1. */
  readonly sliceScale?: number;
  /** `false` leaves the middle of a nine-slice empty (a frame around children). Default true. */
  readonly sliceCenter?: boolean;
}

/** A layered, time-sampled .pxmotion clip rendered inside a UI layout box. */
export interface MotionProps extends UiNodeProps {
  readonly path: string;
  readonly autoplay?: boolean;
  readonly playing?: boolean;
  readonly speed?: number;
  /** Playback time in seconds; `position` remains the layout coordinate prop. */
  readonly playhead?: number;
}

export interface SpriteGlyph {
  readonly character: string;
  readonly path: string;
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** Data-driven sprite lettering without a hidden image node for every glyph. */
export interface SpriteTextProps extends Omit<UiNodeProps, "children"> {
  readonly text?: string;
  readonly glyphs: readonly SpriteGlyph[];
  readonly advance?: number;
}

/** Caption inset in layout pixels: one number for every side, or `[left, top, right, bottom]`. */
export type UiPadding = number | readonly [left: number, top: number, right: number, bottom: number];

export interface ButtonProps extends Omit<UiNodeProps, "children">, TextFitProps {
  readonly text?: string;
  readonly fontSize?: number;
  /** Project font file for the caption; the theme font is used otherwise. */
  readonly font?: string;
  readonly horizontalAlignment?: "Left" | "Center" | "Right";
  readonly verticalAlignment?: "Top" | "Center" | "Bottom";
  /**
   * Insets the caption from the button's edges (0-2048 layout pixels per
   * side), for every alignment. Centred text moves by (top - bottom) / 2, so
   * `[0, 0, 0, 8]` lifts it 4px above a face that has a drop shadow below it.
   */
  readonly contentPadding?: UiPadding;
  readonly children?: string | number | readonly (string | number)[];
}

/** Image states named `${base}-normal.png`, `${base}-hover.png`, ... */
export interface TextureButtonSkin {
  readonly base: string;
  /** States with their own image; pressed falls back to hover. Default: hover. */
  readonly states?: readonly ("hover" | "pressed" | "disabled")[];
  /** File extension including the dot. Default: `.png`. */
  readonly extension?: string;
}

export interface TextureButtonProps extends ButtonProps {
  /**
   * Derives state images from one path stem, for example
   * `skin="Assets/UI/save"` uses `save-normal.png` and `save-hover.png`
   * (also for pressed). Explicit `*Path` props win.
   */
  readonly skin?: string | TextureButtonSkin;
  readonly normalPath?: string;
  readonly hoverPath?: string;
  readonly pressedPath?: string;
  readonly disabledPath?: string;
  readonly scaleMode?: "Stretch" | "Fit" | "Fill" | "Original";
  /**
   * Draw every state image as a nine-slice (image pixels kept at the edges:
   * one number or `[left, top, right, bottom]`), so one skin fits buttons
   * of any size.
   */
  readonly slice?: UiSlice;
  /** Drawn size of the slice border relative to the image: 0.5 for images made at twice the layout's resolution. Default 1. */
  readonly sliceScale?: number;
  /**
   * Shown while the pointer is over this button, positioned relative to the
   * button. The button is wrapped in a `<name>Group` and needs a `name`.
   */
  readonly tooltip?: UiChild;
}

type StateButtonBase = Omit<TextureButtonProps, "skin" | "action" | "onClick" | "normalPath" |
  "hoverPath" | "pressedPath" | "disabledPath" | "tooltip" | "children" | "text" | "on">;

/**
 * Two-state image button. Either `option` names a `player.options` entry
 * (on = `onValue`, default 1; off = `offValue`, default 0) or `checked` names
 * a boolean UI data path and `action` flips it. Lowers to `<name>On` and
 * `<name>Off` buttons inside a `<name>` group.
 */
export interface ToggleProps extends StateButtonBase {
  readonly option?: string;
  readonly onValue?: number;
  readonly offValue?: number;
  readonly checked?: string;
  readonly action?: string | UiAction;
  /** Skin shown while on. */
  readonly on: string | TextureButtonSkin;
  /** Skin shown while off. */
  readonly off: string | TextureButtonSkin;
}

/** One choice of a `player.options` entry; `selected` is shown while it is chosen. */
export interface RadioProps extends StateButtonBase {
  readonly option: string;
  readonly value: number;
  readonly skin: string | TextureButtonSkin;
  readonly selected: string | TextureButtonSkin;
}

function optionAction(option: string, value: number): UiAction {
  return {id: "option.set", arguments: {argument: `${option}=${value}`}};
}

function stateButtons(props: StateButtonBase, role: string, states: readonly {
  readonly suffix: string; readonly skin: string | TextureButtonSkin;
  readonly visibleWhen: string; readonly action?: string | UiAction; readonly label?: string;
}[]): UiElement {
  if (props.name === undefined) throw new TypeError(`A ${role} needs a name`);
  const box = Object.fromEntries(layoutProps.filter((key) => props[key] !== undefined)
    .map((key) => [key, props[key]]));
  const inner = {...props} as Record<string, unknown>;
  for (const key of layoutProps) delete inner[key];
  return Group({...box, name: props.name, mouseFilter: "Ignore",
    ...(props.visibleWhen === undefined ? {} : {visibleWhen: props.visibleWhen}),
    children: states.map((state) => TextureButton({
      ...inner, name: `${props.name}${state.suffix}`, fill: true, skin: state.skin,
      visibleWhen: state.visibleWhen, accessibilityRole: props.accessibilityRole ?? role,
      ...(state.label === undefined ? {} : {accessibilityLabel: state.label}),
      ...(state.action === undefined ? {} : {action: state.action}),
    } as unknown as TextureButtonProps))});
}

export function Toggle(props: ToggleProps): UiElement {
  const {option, onValue = 1, offValue = 0, checked, action, on, off, ...rest} = props;
  if ((option === undefined) === (checked === undefined))
    throw new TypeError(`Toggle ${props.name ?? ""} needs exactly one of option or checked`);
  if (checked !== undefined && action === undefined)
    throw new TypeError(`Toggle ${props.name ?? ""} with checked needs the action that flips it`);
  const isOn = option !== undefined ? `options.${option}.is${onValue}` : checked!;
  return stateButtons(rest, "checkbox", [
    {suffix: "Off", skin: off, visibleWhen: `!${isOn}`,
      action: option !== undefined ? optionAction(option, onValue) : action!},
    {suffix: "On", skin: on, visibleWhen: isOn,
      action: option !== undefined ? optionAction(option, offValue) : action!},
  ]);
}

export function Radio(props: RadioProps): UiElement {
  const {option, value, skin, selected, ...rest} = props;
  const chosen = `options.${option}.is${value}`;
  return stateButtons(rest, "radio", [
    {suffix: "Button", skin, visibleWhen: `!${chosen}`, action: optionAction(option, value)},
    {suffix: "Selected", skin: selected, visibleWhen: chosen},
  ]);
}

/** Native numeric range input with optional image rail and knob. */
export interface SliderProps extends Omit<UiNodeProps, "children"> {
  readonly minimum?: number;
  readonly maximum?: number;
  readonly step?: number;
  readonly value?: number;
  readonly railPath?: string;
  readonly railHoverPath?: string;
  readonly railPressedPath?: string;
  readonly knobPath?: string;
  readonly knobHoverPath?: string;
  readonly knobPressedPath?: string;
  readonly railHeight?: number;
  readonly knobSize?: number;
  /** Clip the active rail image to the current value, preserving its full source scale. */
  readonly fillRailToValue?: boolean;
  /** The `player.options` entry this slider shows and edits. */
  readonly option?: string;
}

/** A skinnable button that displays and edits one registered keyboard action. */
export interface KeyBindingButtonProps extends Omit<TextureButtonProps,
  "onClick" | "action" | "text" | "children"> {
  readonly bindingAction: string;
  readonly bindingPrompt?: string;
  readonly unboundText?: string;
  readonly bindingConflictText?: string;
  readonly bindingConfirmText?: string;
  readonly bindingLimitText?: string;
  readonly escapeCancelsBinding?: boolean;
  readonly allowSharedBinding?: boolean;
  /** Ask for a second activation before intentionally sharing a conflicting key. */
  readonly confirmSharedBinding?: boolean;
  /** Delete during capture clears only keyboard keys, preserving gamepad/wheel. */
  readonly deleteClearsBinding?: boolean;
  /** Add the captured key instead of replacing all current keyboard keys. */
  readonly addCapturedBinding?: boolean;
  /** Select a displayed key with Page Up/Down or the wheel, then replace or delete it. */
  readonly selectableBindingKeys?: boolean;
}

/** A skinnable button that captures a physical scroll direction for one action. */
export interface WheelBindingButtonProps extends Omit<TextureButtonProps,
  "onClick" | "action" | "text" | "children"> {
  readonly bindingAction: string;
  readonly bindingPrompt?: string;
  readonly unboundText?: string;
  readonly wheelUpText?: string;
  readonly wheelDownText?: string;
  /** Action activation threshold, from 0 to 100; zero accepts any movement. */
  readonly wheelThreshold?: number;
  readonly escapeCancelsBinding?: boolean;
  /** Delete during capture clears only the wheel binding. */
  readonly deleteClearsBinding?: boolean;
}

export interface RichTextLabelProps extends TextProps {
  /** Ruby/markup source; takes precedence over text children. */
  readonly markup?: string;
  readonly vertical?: boolean;
  readonly verticalRows?: number;
  /** Line to line as a multiple of the font size (1.5 reads well in CJK and Latin); 0 or absent: the font's own spacing. */
  readonly lineHeight?: number;
}

export interface ThemeToken {
  readonly id: string;
  readonly name: string;
  readonly value: string;
}

export interface UiBehaviorGraph {
  readonly nodes: readonly JsonValue[];
  readonly links: readonly JsonValue[];
  readonly groups: readonly JsonValue[];
}

export interface UiComponentInterface {
  readonly metadata?: Readonly<Record<string, JsonValue>>;
  readonly properties: readonly JsonValue[];
  readonly signals: readonly JsonValue[];
  readonly slots: readonly JsonValue[];
}

interface DocumentProps {
  /** Advanced escape hatch for preserving an existing canonical document UUID. */
  readonly id?: string;
  /** Rename-safe semantic identity for an automatically generated UUID. */
  readonly stableId?: string;
  readonly name: string;
  readonly revision?: number;
  readonly width: number;
  readonly height: number;
  readonly theme?: readonly ThemeToken[];
  readonly children?: UiChild;
}

export interface SceneProps extends DocumentProps {
  /** Hand-written Behavior Graph; nodes from `on` and `states` are added to it. */
  readonly behaviorGraph?: UiBehaviorGraph;
  readonly behaviorTriggers?: readonly JsonValue[];
  readonly visualStateGroups?: readonly JsonValue[];
  /** `stateMachine({...})`, or a hand-written canonical `{clips, stateMachine}` block. */
  readonly animations?: UiStateMachine | JsonValue;
}

export interface ComponentProps extends DocumentProps {
  readonly componentInterface?: UiComponentInterface;
}

export interface PrismatiXUiNode {
  readonly id: string;
  readonly parentId: string | null;
  readonly order: number;
  readonly kind: UiNodeKind;
  readonly runtimeType?: string;
  readonly name: string;
  readonly visible: boolean;
  readonly locked: boolean;
  readonly layout: UiLayout;
  readonly text?: string;
  readonly assetId?: string | null;
  readonly appearance?: UiAppearance;
  readonly onClick?: {readonly id: string; readonly arguments: Readonly<Record<string, JsonValue>>};
  readonly accessibilityLabel?: string;
  readonly accessibilityRole?: string;
  readonly accessibilityDescription?: string;
  readonly accessibilityFocusOrder?: number;
  readonly runtimeProperties: Readonly<Record<string, JsonValue>>;
  readonly bindings: UiBindings;
  readonly componentInstance?: UiComponentInstance;
  readonly componentSlot?: UiComponentSlot;
  readonly itemSource?: UiItemSource;
}

interface PrismatiXUiDocumentBase {
  readonly schemaRevision: 1;
  readonly id: string;
  readonly revision: number;
  readonly name: string;
  readonly width: number;
  readonly height: number;
  readonly rootId: string;
  readonly nodes: readonly PrismatiXUiNode[];
  readonly theme: readonly ThemeToken[];
}

export interface PrismatiXUiScene extends PrismatiXUiDocumentBase {
  readonly format: "PrismatiXUIScene";
  readonly behaviorGraph: UiBehaviorGraph;
  readonly behaviorTriggers: readonly JsonValue[];
  readonly visualStateGroups: readonly JsonValue[];
  readonly animations?: JsonValue;
}

export interface PrismatiXUiComponent extends PrismatiXUiDocumentBase {
  readonly format: "PrismatiXUIComponent";
  readonly componentInterface: UiComponentInterface;
}

export type PrismatiXUiDocument = PrismatiXUiScene | PrismatiXUiComponent;

interface NodeDefinition {
  readonly category: "node";
  readonly kind: UiNodeKind;
  readonly runtimeType?: string;
  readonly props: UiNodeProps & {readonly text?: string; readonly assetId?: string | null};
}

interface DocumentDefinition {
  readonly category: "document";
  readonly format: PrismatiXUiDocument["format"];
  readonly props: SceneProps | ComponentProps;
}

const nodeType = Symbol.for("prismatix.ui.authoring.node");
const documentType = Symbol.for("prismatix.ui.authoring.document");
const uuidPattern = /^[0-9a-f]{8}-[0-9a-f]{4}-[1-5][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/iu;
const structuralNodeKinds = new Set<UiNodeKind>(["control", "stack", "hbox", "vbox", "grid", "group"]);

/** Node props the scene visitor reads; anything else left after lowering is unused. */
const consumedNodeProps = new Set(["placement", "arguments", "argumentBindings", "overrides", "publicProperties",
  "publicSignals", "id", "stableId", "key", "name", "visible", "locked", "layout", "position", "size", "x", "y",
  "width", "height", "margin", "align", "fill", "anchor", "pivot", "appearance", "style", "runtimeProperties",
  "bindings", "bind", "textKey", "template", "visibleWhen", "enabledWhen", "onClick", "action", "accessibilityLabel",
  "accessibilityRole", "accessibilityDescription", "accessibilityFocusOrder", "componentInstance",
  "componentSlot", "itemSource", "children", "text", "assetId", "kind", "runtimeType",
  "animate", "exit", "states", "transition", "on"]);

function definitionElement(type: symbol, definition: NodeDefinition | DocumentDefinition): UiElement {
  return {[uiElementMarker]: true, type, props: {definition}};
}

function textualChildren(value: TextProps["children"] | ButtonProps["children"]): string | undefined {
  if (value === undefined) return undefined;
  const values = Array.isArray(value) ? value : [value];
  if (!values.every((item) => typeof item === "string" || typeof item === "number")) {
    throw new TypeError("Text and Button children must be text or numbers");
  }
  return values.join("");
}

function offsetProperties(phase: "show" | "hide", offset: UiVisibilityTransition["offset"]):
  Record<string, number> {
  if (offset === undefined) return {};
  const pair = (value: unknown): value is readonly [number, number] => Array.isArray(value);
  const {x, y} = pair(offset) ? {x: offset[0], y: offset[1]} : offset;
  return {...(x === undefined ? {} : {[`${phase}OffsetX`]: x}),
    ...(y === undefined ? {} : {[`${phase}OffsetY`]: y})};
}

function soundProperties(phase: "show" | "hide", value: string | UiSound | undefined, owner: string | undefined):
  Record<string, JsonValue> {
  if (value === undefined) return {};
  const sound: UiSound = typeof value === "string" ? {path: value} : value;
  const label = `${owner ?? "A node"}'s ${phase}Sound`;
  if (sound.path !== undefined && (typeof sound.path !== "string" || sound.path === ""))
    throw new TypeError(`${label} path must be a file path`);
  if (sound.variants !== undefined && (!Array.isArray(sound.variants) ||
      sound.variants.some((variant) => typeof variant !== "string" || variant === "")))
    throw new TypeError(`${label} variants must be file paths`);
  if (sound.path === undefined && !sound.variants?.length)
    throw new TypeError(`${label} needs a path or variants`);
  if (sound.volume !== undefined && (!Number.isFinite(sound.volume) || sound.volume < 0 || sound.volume > 1))
    throw new TypeError(`${label} volume must be between 0 and 1`);
  if (sound.delay !== undefined && phase === "hide")
    throw new TypeError(`${label} has no delay; it plays as the control starts to hide`);
  if (sound.delay !== undefined && (!Number.isFinite(sound.delay) || sound.delay < 0 || sound.delay > 10))
    throw new TypeError(`${label} delay must be between 0 and 10 seconds`);
  return {
    ...(sound.path === undefined ? {} : {[`${phase}SoundPath`]: sound.path}),
    ...(sound.variants?.length ? {[`${phase}SoundVariants`]: [...sound.variants]} : {}),
    ...(sound.volume === undefined ? {} : {[`${phase}SoundVolume`]: sound.volume}),
    ...(sound.delay === undefined ? {} : {showSoundDelaySeconds: sound.delay}),
  };
}

function node(
  kind: UiNodeKind,
  runtimeType: string | undefined,
  props: UiNodeProps & {readonly text?: string; readonly assetId?: string | null},
): UiElement {
  const {focusMode, mouseFilter, modalCapture, hoverSoundPath, activateSoundPath,
    clipContent, showTransition, hideTransition, linearTransition, stagger, hoverScale,
    itemShowTransition, itemHoverScale, showSound, hideSound, ...rest} = props;
  const transition = (phase: "show" | "hide", value: UiVisibilityTransition | undefined) =>
    value === undefined ? {} : {
      [`${phase}TransitionSeconds`]: value.seconds,
      ...offsetProperties(phase, value.offset),
      ...(value.ease === undefined ? {} : {[`${phase}TransitionEase`]: value.ease}),
      ...(value.delay === undefined || phase === "hide" ? {} : {showDelaySeconds: value.delay}),
      ...(value.wipe === undefined ? {} : {[`${phase}Wipe`]: value.wipe}),
      ...(value.scale === undefined ? {} : {[`${phase}Scale`]: value.scale}),
      ...(value.fade === undefined ? {} : {[`${phase}Fade`]: value.fade}),
    };
  // A list's item transition: the same fields with an `item` prefix.
  const itemTransition = (value: UiVisibilityTransition | undefined) => {
    if (value === undefined) return {};
    const offset = offsetProperties("show", value.offset);
    return {
      itemShowTransitionSeconds: value.seconds,
      ...(offset.showOffsetX === undefined ? {} : {itemShowOffsetX: offset.showOffsetX}),
      ...(offset.showOffsetY === undefined ? {} : {itemShowOffsetY: offset.showOffsetY}),
      ...(value.ease === undefined ? {} : {itemShowTransitionEase: value.ease}),
      ...(value.delay === undefined ? {} : {itemShowDelaySeconds: value.delay}),
      ...(value.wipe === undefined ? {} : {itemShowWipe: value.wipe}),
      ...(value.scale === undefined ? {} : {itemShowScale: value.scale}),
      ...(value.fade === undefined ? {} : {itemShowFade: value.fade}),
    };
  };
  return definitionElement(nodeType, {
    category: "node", kind,
    ...(runtimeType === undefined ? {} : {runtimeType}),
    props: {...rest, runtimeProperties: {
      ...props.runtimeProperties,
      ...(focusMode === undefined ? {} : {focusMode}),
      ...(mouseFilter === undefined ? {} : {mouseFilter}),
      ...(modalCapture === undefined ? {} : {modalCapture}),
      ...(hoverSoundPath === undefined ? {} : {hoverSoundPath}),
      ...(activateSoundPath === undefined ? {} : {activateSoundPath}),
      ...(clipContent === undefined ? {} : {clipContent}),
      ...transition("show", showTransition),
      ...transition("hide", hideTransition),
      ...(linearTransition === undefined ? {} : {linearTransition}),
      ...(stagger === undefined ? {} : {staggerSeconds: stagger}),
      ...(hoverScale === undefined ? {} : {hoverScale}),
      ...itemTransition(itemShowTransition),
      ...(itemHoverScale === undefined ? {} : {itemHoverScale}),
      ...soundProperties("show", showSound, props.name),
      ...soundProperties("hide", hideSound, props.name),
    }},
  });
}

export function Scene(props: SceneProps): UiElement {
  return definitionElement(documentType, {category: "document", format: "PrismatiXUIScene", props});
}

/** Root authoring element for a reusable canonical PrismatiXUIComponent. */
export function Component(props: ComponentProps): UiElement {
  return definitionElement(documentType, {category: "document", format: "PrismatiXUIComponent", props});
}

export function Control(props: ControlProps): UiElement {
  return node(props.kind ?? "control", props.runtimeType ?? "Control", props);
}

/** Backdrop, blocking panel, and native modal focus/capture as one authored node. */
export function Modal(props: ModalProps): UiElement {
  const {panel, children, backdropPath, backdropColor, backdropAction,
    backdropLabel, ...rest} = props;
  const backdrop = backdropPath === undefined
    ? Button({name: "ModalBackdrop", fill: true, text: "", focusMode: "None",
      style: {background: backdropColor ?? "#00000099"},
      ...(backdropAction === undefined ? {} : {action: backdropAction}),
      ...(backdropLabel === undefined ? {} : {accessibilityLabel: backdropLabel})})
    : TextureButton({name: "ModalBackdrop", fill: true, focusMode: "None",
      normalPath: backdropPath, hoverPath: backdropPath, pressedPath: backdropPath,
      scaleMode: "Stretch",
      ...(backdropAction === undefined ? {} : {action: backdropAction}),
      ...(backdropLabel === undefined ? {} : {accessibilityLabel: backdropLabel})});
  const content = Control({name: "ModalPanel", ...panel, mouseFilter: "Stop", children});
  return node("control", "Control", {...rest, modalCapture: true,
    accessibilityRole: props.accessibilityRole ?? "dialog",
    children: [backdrop, content]});
}

export function Group(props: UiNodeProps): UiElement {
  return node("group", "Control", props);
}

export function VBox(props: UiNodeProps): UiElement {
  return node("vbox", "VBoxContainer", props);
}

export function HBox(props: UiNodeProps): UiElement {
  return node("hbox", "HBoxContainer", props);
}

export function Grid(props: UiNodeProps): UiElement {
  return node("grid", "GridView", props);
}

/** Runtime-keyed grid: author exactly one item subtree as `children`. */
export function ItemsGrid(props: ItemsViewProps): UiElement {
  const {items, columns, itemExtent, gap, overscan, ...rest} = props;
  return node("grid", "GridView", {...rest, itemSource: items,
    runtimeProperties: {...props.runtimeProperties,
      ...(columns === undefined ? {} : {columns}),
      ...(itemExtent === undefined ? {} : {itemExtent: {type: "vec2", x: itemExtent[0], y: itemExtent[1]}}),
      ...(gap === undefined ? {} : {gap: {type: "vec2", x: gap[0], y: gap[1]}}),
      ...(overscan === undefined ? {} : {overscan}),
    }});
}

/** Runtime-keyed vertical list with one authored item subtree. */
export function ItemsList(props: Omit<ItemsViewProps, "columns">): UiElement {
  const {items, itemExtent, gap, overscan, ...rest} = props;
  return node("control", "ListView", {...rest, itemSource: items,
    runtimeProperties: {...props.runtimeProperties,
      ...(itemExtent === undefined ? {} : {itemExtent: {type: "vec2", x: itemExtent[0], y: itemExtent[1]}}),
      ...(gap === undefined ? {} : {gap: {type: "vec2", x: gap[0], y: gap[1]}}),
      ...(overscan === undefined ? {} : {overscan}),
    }});
}

export interface TextFieldProps extends UiNodeProps {
  /** Initial text; a Story [input] replaces it with its default. */
  readonly text?: string;
  /** Hint shown while the field is empty. */
  readonly placeholder?: string;
  /** Text size in pixels (the theme's when absent). */
  readonly fontSize?: number;
  /** Most characters typing or pasting may leave; a Story [input] sets its `max`. */
  readonly maxLength?: number;
}

/**
 * A single-line text field. Name it `TextInput` in the HUD and a Story
 * `[input var=name]` uses it to ask the player for text; Enter or an
 * `input.accept` button stores the text. On a save or load screen, name it
 * `SlotComment` to edit slot comments (`actions.save.comment`).
 */
export function TextField(props: TextFieldProps): UiElement {
  const {text, placeholder, fontSize, maxLength, ...rest} = props;
  return node("control", "LineEdit", {...rest, runtimeProperties: {
    ...props.runtimeProperties,
    ...(text === undefined ? {} : {text}),
    ...(placeholder === undefined ? {} : {placeholder}),
    ...(fontSize === undefined ? {} : {fontSize}),
    ...(maxLength === undefined ? {} : {maxLength}),
  }});
}

/** Runtime-keyed items at data-authored local rectangles; one item subtree. */
export function ItemsPlaced(props: ItemsPlacedProps): UiElement {
  const {items, choiceLayout, ...rest} = props;
  if (choiceLayout === undefined)
    return node("control", "PlacedItemsView", {...rest, itemSource: items});
  const {area, pitch = 0, rows = {}} = choiceLayout;
  const label = `ItemsPlaced ${props.name ?? ""} choiceLayout`;
  if (area.length !== 4 || area.some((value) => !Number.isFinite(value)) || area[2] <= 0 || area[3] <= 0)
    throw new TypeError(`${label} area needs [x, y, width, height] with a positive size`);
  if (!Number.isFinite(pitch)) throw new TypeError(`${label} pitch must be a finite number`);
  const encoded = Object.entries(rows).map(([count, offsets]) => {
    if (!/^[1-9][0-9]?$/u.test(count) || Number(count) > 64 || offsets.length !== Number(count) ||
        offsets.some((offset) => !Number.isFinite(offset)))
      throw new TypeError(`${label} row ${count} needs ${count} finite offsets`);
    return `${count}:${offsets.join(",")}`;
  }).join(";");
  return node("control", "PlacedItemsView", {...rest, itemSource: items, runtimeProperties: {
    ...props.runtimeProperties,
    choiceArea: {type: "rect", x: area[0], y: area[1], width: area[2], height: area[3]},
    choicePitch: pitch,
    ...(encoded === "" ? {} : {choiceRows: encoded}),
  }});
}

const textColorPattern = /^#(?:[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$/u;

function textEffectNumber(owner: string, value: unknown, low: number, high: number): number {
  if (typeof value !== "number" || !Number.isFinite(value) || value < low || value > high)
    throw new TypeError(`${owner} must be a number from ${low} to ${high}`);
  return value;
}

function textEffectColor(owner: string, value: unknown): JsonValue {
  if (typeof value !== "string" || !textColorPattern.test(value))
    throw new TypeError(`${owner} must be #RRGGBB or #RRGGBBAA`);
  return {type: "color", value};
}

/**
 * The text effect props of Text and RichTextLabel as the Label's flat
 * runtime properties, checked: `textShadow`, `textGradient`, `bold` and
 * `italic`, and the 0..12 `outlineSize`.
 */
function textEffectProperties(component: string, props: TextProps): Record<string, JsonValue> {
  const result: Record<string, JsonValue> = {};
  if (props.outlineSize !== undefined)
    result.outlineSize = textEffectNumber(`${component} outlineSize`, props.outlineSize, 0, 12);
  const shadow: unknown = props.textShadow;
  if (shadow !== undefined) {
    if (shadow === null || typeof shadow !== "object" || Array.isArray(shadow))
      throw new TypeError(`${component} textShadow must be {color, x?, y?, blur?}`);
    const fields = shadow as Record<string, unknown>;
    for (const key of Object.keys(fields))
      if (!["color", "x", "y", "blur"].includes(key))
        throw new TypeError(`${component} textShadow has no ${key}; use color, x, y, blur`);
    result.textShadowColor = textEffectColor(`${component} textShadow.color`, fields.color);
    result.textShadowOffsetX = textEffectNumber(`${component} textShadow.x`, fields.x ?? 2, -64, 64);
    result.textShadowOffsetY = textEffectNumber(`${component} textShadow.y`, fields.y ?? 2, -64, 64);
    result.textShadowBlur = textEffectNumber(`${component} textShadow.blur`, fields.blur ?? 0, 0, 8);
  }
  const gradient: unknown = props.textGradient;
  if (gradient !== undefined) {
    if (!Array.isArray(gradient) || (gradient.length !== 2 && gradient.length !== 3) ||
        (gradient.length === 3 && gradient[2] !== "vertical" && gradient[2] !== "horizontal"))
      throw new TypeError(`${component} textGradient must be [from, to] or [from, to, "vertical" | "horizontal"]`);
    result.textGradientFrom = textEffectColor(`${component} textGradient[0]`, gradient[0]);
    result.textGradientTo = textEffectColor(`${component} textGradient[1]`, gradient[1]);
    result.textGradientDirection = (gradient[2] as string | undefined) ?? "vertical";
  }
  const bold: unknown = props.bold;
  // `true` is -1: the Player picks about 4% of the font size, at least a pixel.
  if (bold === true) result.fauxBold = -1;
  else if (bold === false) result.fauxBold = 0;
  else if (bold !== undefined) result.fauxBold = textEffectNumber(`${component} bold`, bold, 0, 4);
  const italic: unknown = props.italic;
  if (italic === true) result.fauxItalic = 12;
  else if (italic === false) result.fauxItalic = 0;
  else if (italic !== undefined) result.fauxItalic = textEffectNumber(`${component} italic`, italic, -20, 20);
  return result;
}

export function Text(props: TextProps): UiElement {
  const text = props.text ?? textualChildren(props.children);
  const {children: _children, fontSize, font, letterSpacing, keepColor, wrap, outlineSize: _outlineSize, outlineColor,
    textShadow: _textShadow, textGradient: _textGradient, bold: _bold, italic: _italic,
    minFontSize: _minFontSize, textOverflow: _textOverflow, maxLines: _maxLines,
    horizontalAlignment, verticalAlignment, ...rest} = props;
  return node("label", "Label", {...rest, ...(text === undefined ? {} : {text}),
    runtimeProperties: {...props.runtimeProperties,
      ...textFitProperties(`Text ${props.name ?? ""}`.trimEnd(), props),
      ...(fontSize === undefined ? {} : {fontSize}),
      ...(font === undefined ? {} : {fontPath: font}),
      ...(letterSpacing === undefined ? {} : {letterSpacing}),
      ...(keepColor === undefined ? {} : {keepColor}),
      ...(wrap === undefined ? {} : {wrap}),
      ...textEffectProperties("Text", props),
      ...(outlineColor === undefined ? {} : {outlineColor: {type: "color", value: outlineColor}}),
      ...(horizontalAlignment === undefined ? {} : {horizontalAlignment}),
      ...(verticalAlignment === undefined ? {} : {verticalAlignment})}});
}

/** A solid rectangle: backgrounds, scrims, separators. Ignores the mouse by default. */
export function ColorRect(props: ColorRectProps): UiElement {
  const {color, ...rest} = props;
  return node("control", "ColorRect", {...rest, mouseFilter: rest.mouseFilter ?? "Ignore",
    runtimeProperties: {...props.runtimeProperties, color: {type: "color", value: color}}});
}

/** Nine-slice runtime properties (`patchMargins`, `patchScale`), checked. */
function sliceProperties(owner: string, slice: UiSlice | undefined, scale: number | undefined): Record<string, JsonValue> {
  if (slice === undefined) {
    if (scale !== undefined) throw new TypeError(`${owner} sliceScale needs slice`);
    return {};
  }
  const sides = typeof slice === "number" ? [slice, slice, slice, slice] : [...slice];
  if (sides.length !== 4 || sides.some((value) => typeof value !== "number" || !Number.isFinite(value) || value < 0))
    throw new TypeError(`${owner} slice needs one non-negative number or [left, top, right, bottom]`);
  if (scale !== undefined && (!Number.isFinite(scale) || scale < 0.01 || scale > 16))
    throw new TypeError(`${owner} sliceScale must be between 0.01 and 16`);
  return {
    patchMargins: {type: "rect", x: sides[0]!, y: sides[1]!, width: sides[2]!, height: sides[3]!},
    ...(scale === undefined ? {} : {patchScale: scale}),
  };
}

export function Image(props: ImageProps): UiElement {
  const {path, scaleMode, lockAspectRatio, opacity, region, slice, sliceScale, sliceCenter, ...rest} = props;
  if (region !== undefined && region.some((value) => !Number.isFinite(value) || value < 0))
    throw new TypeError(`Image ${props.name ?? ""} region needs four non-negative numbers`);
  const owner = `Image ${props.name ?? ""}`.trimEnd();
  if (slice !== undefined) {
    // A nine-slice is the runtime's NinePatchRect: a plain stretched image
    // whose edges keep their size.
    if (path === undefined || path === "") throw new TypeError(`${owner} slice needs a path`);
    if (region !== undefined || (scaleMode !== undefined && scaleMode !== "Stretch") || lockAspectRatio === true)
      throw new TypeError(`${owner} slice stretches the image: it takes no region, scaleMode or lockAspectRatio`);
    return node("image", "NinePatchRect", {...rest,
      ...(opacity === undefined ? {} : {style: {...rest.style, opacity}}),
      runtimeProperties: {
        ...props.runtimeProperties,
        path,
        ...sliceProperties(owner, slice, sliceScale),
        ...(sliceCenter === undefined ? {} : {drawCenter: sliceCenter}),
      }});
  }
  if (sliceScale !== undefined || sliceCenter !== undefined)
    throw new TypeError(`${owner} sliceScale and sliceCenter need slice`);
  return node("image", "TextureRect", {...rest, runtimeProperties: {
    ...props.runtimeProperties,
    ...(path === undefined ? {} : {path}),
    ...(scaleMode === undefined ? {} : {scaleMode}),
    ...(lockAspectRatio === undefined ? {} : {lockAspectRatio}),
    ...(opacity === undefined ? {} : {opacity}),
    ...(region === undefined ? {} : {region: {type: "rect", x: region[0], y: region[1],
      width: region[2], height: region[3]}}),
  }});
}

export function Motion(props: MotionProps): UiElement {
  const {path, autoplay, playing, speed, playhead, ...rest} = props;
  return node("image", "MotionRect", {...rest, runtimeProperties: {
    ...props.runtimeProperties,
    path,
    ...(autoplay === undefined ? {} : {autoplay}),
    ...(playing === undefined ? {} : {playing}),
    ...(speed === undefined ? {} : {speed}),
    ...(playhead === undefined ? {} : {position: playhead}),
  }});
}

export function SpriteText(props: SpriteTextProps): UiElement {
  const {text, glyphs, advance, ...rest} = props;
  return node("image", "SpriteText", {...rest, runtimeProperties: {
    ...props.runtimeProperties,
    glyphs: glyphs.map((glyph) => ({...glyph})),
    ...(text === undefined ? {} : {text}),
    ...(advance === undefined ? {} : {advance}),
  }});
}

/** The runtime `contentPadding` rect for a button caption inset, checked. */
function contentPaddingProperty(owner: string, padding: UiPadding | undefined): Record<string, JsonValue> {
  if (padding === undefined) return {};
  const sides = typeof padding === "number" ? [padding, padding, padding, padding] : [...padding];
  if (sides.length !== 4 || sides.some((value) => typeof value !== "number" || !Number.isFinite(value) || value < 0 || value > 2048))
    throw new TypeError(`${owner} contentPadding needs one number or [left, top, right, bottom], each from 0 to 2048`);
  return {contentPadding: {type: "rect", x: sides[0]!, y: sides[1]!, width: sides[2]!, height: sides[3]!}};
}

function buttonNode(runtimeType: "Button" | "TextureButton", props: ButtonProps): UiElement {
  const text = props.text ?? textualChildren(props.children);
  const {children: _children, fontSize, font, horizontalAlignment, verticalAlignment, contentPadding,
    minFontSize: _minFontSize, textOverflow: _textOverflow, maxLines: _maxLines, ...rest} = props;
  const padding = contentPaddingProperty(`${runtimeType} ${props.name ?? ""}`.trimEnd(), contentPadding);
  return node("button", runtimeType, {...rest, ...(text === undefined ? {} : {text}),
    runtimeProperties: {...props.runtimeProperties,
      ...textFitProperties(`${runtimeType} ${props.name ?? ""}`.trimEnd(), props),
      ...(fontSize === undefined ? {} : {fontSize}),
      ...(font === undefined ? {} : {fontPath: font}),
      ...(horizontalAlignment === undefined ? {} : {horizontalAlignment}),
      ...(verticalAlignment === undefined ? {} : {verticalAlignment}),
      ...padding}});
}

export function Button(props: ButtonProps): UiElement {
  return buttonNode("Button", props);
}

function skinPaths(skin: TextureButtonProps["skin"]): {
  normalPath?: string; hoverPath?: string; pressedPath?: string; disabledPath?: string;
} {
  if (skin === undefined) return {};
  const {base, states = ["hover"], extension = ".png"} =
    typeof skin === "string" ? {base: skin} : skin;
  const state = (name: string) => `${base}-${name}${extension}`;
  const hover = states.includes("hover") ? state("hover") : undefined;
  const pressed = states.includes("pressed") ? state("pressed") : hover;
  return {
    normalPath: state("normal"),
    ...(hover === undefined ? {} : {hoverPath: hover}),
    ...(pressed === undefined ? {} : {pressedPath: pressed}),
    ...(states.includes("disabled") ? {disabledPath: state("disabled")} : {}),
  };
}

const layoutProps = ["layout", "position", "size", "x", "y", "width", "height", "margin",
  "align", "fill", "anchor", "pivot"] as const;

/** Image-state button without the generic Control runtimeType escape hatch. */
export function TextureButton(props: TextureButtonProps): UiElement {
  if (props.tooltip !== undefined) {
    // The Player publishes hover.<name> while the pointer is over a named
    // button; the tooltip rides beside the button inside one layout box.
    const {tooltip, ...button} = props;
    if (button.name === undefined) throw new TypeError("A TextureButton with a tooltip needs a name");
    const box = Object.fromEntries(layoutProps.filter((key) => button[key] !== undefined)
      .map((key) => [key, button[key]]));
    const inner = {...button} as Record<string, unknown>;
    for (const key of layoutProps) delete inner[key];
    return Group({...box, name: `${button.name}Group`, mouseFilter: "Ignore",
      ...(button.visibleWhen === undefined ? {} : {visibleWhen: button.visibleWhen}),
      children: [
        TextureButton({...inner, fill: true, visibleWhen: undefined} as unknown as TextureButtonProps),
        Group({name: `${button.name}Tooltip`, fill: true, mouseFilter: "Ignore",
          bind: {visible: `hover.${button.name}`}, children: tooltip}),
      ]});
  }
  const text = props.text ?? textualChildren(props.children);
  const {children: _children, skin, scaleMode, slice, sliceScale, ...rest} = props;
  if (slice !== undefined && scaleMode !== undefined && scaleMode !== "Stretch")
    throw new TypeError(`TextureButton ${props.name ?? ""} slice stretches its images: it takes no scaleMode`);
  const sliced = sliceProperties(`TextureButton ${props.name ?? ""}`.trimEnd(), slice, sliceScale);
  const derived = skinPaths(skin);
  const normalPath = props.normalPath ?? derived.normalPath;
  const hoverPath = props.hoverPath ?? derived.hoverPath;
  const pressedPath = props.pressedPath ?? derived.pressedPath;
  const disabledPath = props.disabledPath ?? derived.disabledPath;
  delete (rest as {normalPath?: string}).normalPath;
  delete (rest as {hoverPath?: string}).hoverPath;
  delete (rest as {pressedPath?: string}).pressedPath;
  delete (rest as {disabledPath?: string}).disabledPath;
  return buttonNode("TextureButton", {
    ...rest,
    ...(text === undefined ? {} : {text}),
    runtimeProperties: {
      ...props.runtimeProperties,
      ...(normalPath === undefined ? {} : {normalPath}),
      ...(hoverPath === undefined ? {} : {hoverPath}),
      ...(pressedPath === undefined ? {} : {pressedPath}),
      ...(disabledPath === undefined ? {} : {disabledPath}),
      ...(scaleMode === undefined ? {} : {scaleMode}),
      ...sliced,
    },
  });
}

/** Typed native Slider; replaces `<Control runtimeType="Slider">`. */
export function Slider(props: SliderProps): UiElement {
  const {minimum, maximum, step, value, railPath, railHoverPath,
    railPressedPath, knobPath, knobHoverPath, knobPressedPath, railHeight,
    knobSize, fillRailToValue, option, ...rest} = props;
  const optional = {minimum, maximum, step, value, railPath, railHoverPath,
    railPressedPath, knobPath, knobHoverPath, knobPressedPath, railHeight,
    knobSize, fillRailToValue, optionKey: option};
  return node("control", "Slider", {
    ...rest,
    accessibilityRole: props.accessibilityRole ?? "slider",
    runtimeProperties: {
      ...props.runtimeProperties,
      ...Object.fromEntries(Object.entries(optional)
        .filter((entry): entry is [string, string | number | boolean] => entry[1] !== undefined)),
    },
  });
}

/** Click to capture a physical key; the host persists successful changes. */
export function KeyBindingButton(props: KeyBindingButtonProps): UiElement {
  const {bindingAction, bindingPrompt, unboundText, bindingConflictText,
    bindingConfirmText, bindingLimitText, escapeCancelsBinding,
    allowSharedBinding, confirmSharedBinding,
    deleteClearsBinding, addCapturedBinding, selectableBindingKeys,
    ...rest} = props;
  return TextureButton({...rest, runtimeProperties: {
    ...props.runtimeProperties,
    bindingAction,
    ...(bindingPrompt === undefined ? {} : {bindingPrompt}),
    ...(unboundText === undefined ? {} : {unboundText}),
    ...(bindingConflictText === undefined ? {} : {bindingConflictText}),
    ...(bindingConfirmText === undefined ? {} : {bindingConfirmText}),
    ...(bindingLimitText === undefined ? {} : {bindingLimitText}),
    ...(escapeCancelsBinding === undefined ? {} : {escapeCancelsBinding}),
    ...(allowSharedBinding === undefined ? {} : {allowSharedBinding}),
    ...(confirmSharedBinding === undefined ? {} : {confirmSharedBinding}),
    ...(deleteClearsBinding === undefined ? {} : {deleteClearsBinding}),
    ...(addCapturedBinding === undefined ? {} : {addCapturedBinding}),
    ...(selectableBindingKeys === undefined ? {} : {selectableBindingKeys}),
  }});
}

/** Click to capture wheel up/down; the host persists successful changes. */
export function WheelBindingButton(props: WheelBindingButtonProps): UiElement {
  const {bindingAction, bindingPrompt, unboundText, wheelUpText,
    wheelDownText, wheelThreshold, escapeCancelsBinding,
    deleteClearsBinding, ...rest} = props;
  return TextureButton({...rest, runtimeProperties: {
    ...props.runtimeProperties,
    bindingAction,
    bindingDevice: "wheel",
    bindingPrompt: bindingPrompt ?? "Scroll up or down",
    ...(unboundText === undefined ? {} : {unboundText}),
    ...(wheelUpText === undefined ? {} : {wheelUpText}),
    ...(wheelDownText === undefined ? {} : {wheelDownText}),
    ...(wheelThreshold === undefined ? {} : {wheelThreshold}),
    ...(escapeCancelsBinding === undefined ? {} : {escapeCancelsBinding}),
    ...(deleteClearsBinding === undefined ? {} : {deleteClearsBinding}),
  }});
}

/** Rich text and ruby markup rendered by the native RichTextLabel control. */
export function RichTextLabel(props: RichTextLabelProps): UiElement {
  const text = props.markup ?? props.text ?? textualChildren(props.children);
  const {children: _children, markup: _markup, vertical, verticalRows, lineHeight,
    fontSize, font, letterSpacing, keepColor, wrap, outlineSize: _outlineSize, outlineColor, horizontalAlignment, verticalAlignment,
    textShadow: _textShadow, textGradient: _textGradient, bold: _bold, italic: _italic,
    minFontSize: _minFontSize, textOverflow: _textOverflow, maxLines: _maxLines,
    ...rest} = props;
  return node("label", "RichTextLabel", {
    ...rest,
    ...(text === undefined ? {} : {text}),
    runtimeProperties: {
      ...props.runtimeProperties,
      ...textFitProperties(`RichTextLabel ${props.name ?? ""}`.trimEnd(), props),
      ...(fontSize === undefined ? {} : {fontSize}),
      ...(font === undefined ? {} : {fontPath: font}),
      ...(letterSpacing === undefined ? {} : {letterSpacing}),
      ...(keepColor === undefined ? {} : {keepColor}),
      ...(wrap === undefined ? {} : {wrap}),
      ...textEffectProperties("RichTextLabel", props),
      ...(outlineColor === undefined ? {} : {outlineColor: {type: "color", value: outlineColor}}),
      ...(horizontalAlignment === undefined ? {} : {horizontalAlignment}),
      ...(verticalAlignment === undefined ? {} : {verticalAlignment}),
      ...(vertical === undefined ? {} : {vertical}),
      ...(verticalRows === undefined ? {} : {verticalRows}),
      ...(lineHeight === undefined ? {} : {lineHeight}),
    },
  });
}

/** A typed convenience node for already-authored canonical component metadata. */
export function ComponentInstance(props: UiNodeProps & {readonly componentInstance: UiComponentInstance}): UiElement {
  return node("group", "Control", props);
}

/** Marks a node as content supplied to a canonical component slot. */
export function Slot(props: UiNodeProps & {readonly componentSlot: UiComponentSlot}): UiElement {
  return node("group", "Control", props);
}

function diagnostic(code: string, message: string, path?: string, details?: string): AuthoringDiagnostic {
  return {severity: "error", code, message,
    ...(path === undefined ? {} : {path}),
    ...(details === undefined ? {} : {details})};
}

function flattenChildren(value: UiChild, output: UiElement[] = []): UiElement[] {
  if (value === null || value === undefined || typeof value === "boolean") return output;
  if (Array.isArray(value)) {
    for (const child of value) flattenChildren(child, output);
    return output;
  }
  if (typeof value === "string" || typeof value === "number") {
    if (String(value).trim().length === 0) return output;
    throw new TypeError("Text children are only valid inside Text or Button");
  }
  if (!isUiElement(value)) throw new TypeError("JSX children must be PrismatiX UI elements");
  if (value.type === Fragment) return flattenChildren(value.props.children as UiChild, output);
  output.push(value);
  return output;
}

function definition(value: UiElement): NodeDefinition | DocumentDefinition {
  const candidate = value.props.definition;
  if ((value.type !== nodeType && value.type !== documentType) ||
      candidate === null || typeof candidate !== "object") {
    throw new TypeError("Unexpected element in PrismatiX UI authoring tree");
  }
  return candidate as NodeDefinition | DocumentDefinition;
}

function nodeLayout(
  props: UiNodeProps,
  containerOwned: boolean,
  root: boolean,
  parentWidth: number,
  parentHeight: number,
): UiLayout {
  const point = (value: UiPoint | readonly [number, number] | undefined): UiPoint | undefined =>
    value === undefined ? undefined : Array.isArray(value)
      ? {x: value[0]!, y: value[1]!} : value as UiPoint;
  const size = (value: UiSize | readonly [number, number] | undefined): UiSize | undefined =>
    value === undefined ? undefined : Array.isArray(value)
      ? {width: value[0]!, height: value[1]!} : value as UiSize;
  const anchorPresets: Readonly<Record<UiAnchorPreset, readonly [number, number, number, number]>> = {
    "top-left": [0, 0, 0, 0], top: [0.5, 0, 0.5, 0], "top-right": [1, 0, 1, 0],
    left: [0, 0.5, 0, 0.5], center: [0.5, 0.5, 0.5, 0.5], right: [1, 0.5, 1, 0.5],
    "bottom-left": [0, 1, 0, 1], bottom: [0.5, 1, 0.5, 1],
    "bottom-right": [1, 1, 1, 1], fill: [0, 0, 1, 1],
  };
  const position = point(props.position);
  const authoredSize = size(props.size);
  const pivot = point(props.pivot);
  const anchors = props.anchor === undefined ? undefined : anchorPresets[props.anchor];
  const input: UiLayoutProps = {
    ...(props.fill === true ? {
      anchorX: 0, anchorY: 0, anchorRight: 1, anchorBottom: 1,
      alignment: "fill" as const, sizeRule: "fill" as const,
    } : {}),
    ...(anchors === undefined ? {} : {
      anchorX: anchors[0], anchorY: anchors[1],
      anchorRight: anchors[2], anchorBottom: anchors[3],
    }),
    ...props.layout,
    ...(position === undefined ? {} : {x: position.x, y: position.y}),
    ...(authoredSize === undefined ? {} : {width: authoredSize.width, height: authoredSize.height}),
    ...(pivot === undefined ? {} : {pivotX: pivot.x, pivotY: pivot.y}),
    ...(props.x === undefined ? {} : {x: props.x}),
    ...(props.y === undefined ? {} : {y: props.y}),
    ...(props.width === undefined ? {} : {width: props.width}),
    ...(props.height === undefined ? {} : {height: props.height}),
    ...(props.margin === undefined ? {} : {margin: props.margin}),
    ...(props.align === undefined ? {} : {alignment: props.align}),
  };
  return {
    mode: containerOwned ? "container" : input?.mode ?? "free",
    x: input?.x ?? 0,
    y: input?.y ?? 0,
    width: input?.width ?? (root || input?.sizeRule === "fill" ||
      (input?.anchorRight ?? 0) > (input?.anchorX ?? 0) ? parentWidth : 1),
    height: input?.height ?? (root || input?.sizeRule === "fill" ||
      (input?.anchorBottom ?? 0) > (input?.anchorY ?? 0) ? parentHeight : 1),
    anchorX: input?.anchorX ?? 0,
    anchorY: input?.anchorY ?? 0,
    anchorRight: input?.anchorRight ?? (root ? 1 : 0),
    anchorBottom: input?.anchorBottom ?? (root ? 1 : 0),
    pivotX: input?.pivotX ?? 0,
    pivotY: input?.pivotY ?? 0,
    margin: input?.margin ?? 0,
    alignment: input?.alignment ?? (root ? "fill" : "start"),
    // An explicit rectangle in free layout is exact. Leaving it as content
    // lets the native control's intrinsic measure silently enlarge it (for
    // example a 34px texture button becomes 88px wide).
    sizeRule: input?.sizeRule ?? (root ? "fill" :
      !containerOwned && input.width !== undefined && input.height !== undefined
        ? "fixed" : "content"),
  };
}

function nodeSeedBase(element: UiElement, item: NodeDefinition): string {
  const explicit = item.props.id ?? item.props.stableId ??
    (element.key === undefined ? undefined : String(element.key)) ??
    (item.props.key === undefined ? undefined : String(item.props.key));
  return explicit ?? item.props.name ?? item.runtimeType ?? item.kind;
}

function siblingSeeds(children: readonly UiElement[]): readonly string[] {
  const occurrences = new Map<string, number>();
  return children.map((child) => {
    const source = definition(child);
    if (source.category !== "node") throw new TypeError("Scene children must be UI nodes");
    const base = nodeSeedBase(child, source);
    const occurrence = occurrences.get(base) ?? 0;
    occurrences.set(base, occurrence + 1);
    // Length-prefixing avoids path ambiguity when semantic identifiers contain `/` or `#`.
    return `${base.length}:${base}#${occurrence}`;
  });
}

function nodeAppearance(props: UiNodeProps): UiAppearance | undefined {
  if (props.appearance === undefined && props.style === undefined) return undefined;
  const style = props.style;
  return {
    ...props.appearance,
    ...(style?.backgroundColor === undefined && style?.background === undefined
      ? {} : {backgroundColor: style.backgroundColor ?? style.background}),
    ...(style?.textColor === undefined && style?.color === undefined
      ? {} : {textColor: style.textColor ?? style.color}),
    ...(style?.opacity === undefined ? {} : {opacity: style.opacity}),
    ...(style?.styleToken === undefined && style?.token === undefined
      ? {} : {styleToken: style.styleToken ?? style.token}),
    ...(style?.hoverBackgroundColor === undefined && style?.hoverBackground === undefined
      ? {} : {hoverBackgroundColor: style.hoverBackgroundColor ?? style.hoverBackground}),
    ...(style?.pressedBackgroundColor === undefined && style?.pressedBackground === undefined
      ? {} : {pressedBackgroundColor: style.pressedBackgroundColor ?? style.pressedBackground}),
    ...(style?.disabledBackgroundColor === undefined && style?.disabledBackground === undefined
      ? {} : {disabledBackgroundColor: style.disabledBackgroundColor ?? style.disabledBackground}),
    ...(style?.focusColor === undefined && style?.focus === undefined
      ? {} : {focusColor: style.focusColor ?? style.focus}),
    ...(style?.disabledOpacity === undefined ? {} : {disabledOpacity: style.disabledOpacity}),
    ...Object.fromEntries(boxAppearanceKeys.filter((key) => style?.[key] !== undefined)
      .map((key) => [key, style![key]])),
    ...(style?.radius === undefined ? {} : {cornerRadius: style.radius}),
    ...(style?.border === undefined ? {} : {borderWidth: style.border[0], borderColor: style.border[1]}),
    ...(style?.gradient === undefined ? {} : {
      ...(style.backgroundColor === undefined && style.background === undefined
        ? {backgroundColor: style.gradient[0]} : {}),
      gradientColor: style.gradient[1],
      ...(style.gradient[2] === undefined ? {} : {gradientDirection: style.gradient[2]})}),
    ...(style?.shadow === undefined ? {} : {
      shadowColor: style.shadow.color, shadowBlur: style.shadow.blur ?? 12,
      shadowOffsetX: style.shadow.x ?? 0, shadowOffsetY: style.shadow.y ?? 4}),
  };
}

function nodeBindings(props: UiNodeProps): UiBindings {
  // `bind={{enabled: "!saveLoad.page1"}}` is the Not-formatted binding.
  const parse = (value: string | UiBinding): UiBinding => typeof value !== "string" ? value : parseUiCondition(value);
  const shorthand = Object.fromEntries(Object.entries(props.bind ?? {}).map(([key, value]) =>
    [key, parse(value)]));
  // visibleWhen/enabledWhen are separate props so a helper can pass either
  // without one `bind` object replacing the other.
  const conditions: Record<string, UiBinding> = {};
  for (const [property, value] of [["visible", props.visibleWhen], ["enabled", props.enabledWhen]] as const) {
    if (value === undefined) continue;
    if (props.bind?.[property] !== undefined || props.bindings?.[property] !== undefined)
      throw new TypeError(`${property}When and a ${property} binding cannot both be set on ${props.name ?? "a node"}`);
    conditions[property] = parse(value);
  }
  if (props.template !== undefined) {
    if (props.bind?.text !== undefined || props.bindings?.text !== undefined)
      throw new TypeError(`template and a text binding cannot both be set on ${props.name ?? "a node"}`);
    if (props.template === "") throw new TypeError(`template on ${props.name ?? "a node"} is empty`);
    conditions.text = {template: props.template,
      ...(props.textKey === undefined ? {} : {path: `strings.${props.textKey}`})};
  } else if (props.textKey !== undefined) {
    if (props.bind?.text !== undefined || props.bindings?.text !== undefined)
      throw new TypeError(`textKey and a text binding cannot both be set on ${props.name ?? "a node"}`);
    conditions.text = {path: `strings.${props.textKey}`};
  }
  return {...props.bindings, ...shorthand, ...conditions};
}

function lowerDocument(element: UiElement, path?: string,
  onNodeSource?: (index: number, source: UiJsxSource) => void,
  lints: AuthoringDiagnostic[] = [],
  onNodeIdentity?: (index: number, identity: UiNodeIdentity) => void,
  onDocumentIdentity?: (identity: UiDocumentIdentity) => void): PrismatiXUiDocument {
  const rootDefinition = definition(element);
  if (rootDefinition.category !== "document") {
    throw new TypeError("PrismatiX JSX must export a Scene or Component root");
  }
  const props = rootDefinition.props;
  const authoredSeed = props.id ?? props.stableId ??
    (element.key === undefined ? undefined : String(element.key));
  const documentId = props.id !== undefined && uuidPattern.test(props.id)
    ? props.id.toLowerCase()
    : stableUuid("prismatix-ui-document",
      authoredSeed ?? (path === undefined ? props.name : `${path}\0${props.name}`));
  onDocumentIdentity?.({id: documentId,
    basis: props.id !== undefined ? (uuidPattern.test(props.id) ? "uuid" : "id")
      : props.stableId !== undefined ? "stableId" : element.key !== undefined ? "key" : "name",
    authored: {...(props.id === undefined ? {} : {id: props.id}),
      ...(props.stableId === undefined ? {} : {stableId: props.stableId}),
      ...(element.key === undefined ? {} : {key: String(element.key)})}});
  const roots = flattenChildren(props.children);
  if (roots.length === 0) throw new TypeError("Scene and Component require at least one UI node");
  // The wire contract has one structural root. Keep an authored structural
  // root untouched, but let simple scenes and sibling elements omit boilerplate.
  const rootSource = roots.length === 1 ? definition(roots[0]!) : undefined;
  const authoredRoot = roots.length === 1 && rootSource?.category === "node" &&
    structuralNodeKinds.has(rootSource.kind)
    ? roots[0]!
    : Group({name: "Root", stableId: "__prismatix_implicit_root__", fill: true, children: roots});

  const nodes: PrismatiXUiNode[] = [];
  const motionNodes: UiMotionNode[] = [];
  const visit = (item: UiElement, parentId: string | null, order: number,
    parentSeed: string, seed: string, containerOwned: boolean,
    parentWidth: number, parentHeight: number): string => {
    const source = definition(item);
    if (source.category !== "node") throw new TypeError("Scene children must be UI nodes");
    const id = source.props.id !== undefined && uuidPattern.test(source.props.id)
      ? source.props.id.toLowerCase()
      : stableUuid(documentId, `${parentSeed}/${seed}`);
    const children = flattenChildren(source.props.children);
    if (children.length > 0 && !structuralNodeKinds.has(source.kind)) {
      throw new TypeError(`${source.kind} nodes cannot contain child nodes`);
    }
    const root = parentId === null;
    const actionInput = source.props.onClick ?? source.props.action;
    const action = typeof actionInput === "string" ? {id: actionInput} : actionInput;
    const appearance = nodeAppearance(source.props);
    const layout = nodeLayout(source.props, containerOwned, root,
      parentWidth, parentHeight);
    const jsxSource = item[uiJsxSourceMarker];
    if (jsxSource !== undefined) onNodeSource?.(nodes.length, jsxSource);
    if (onNodeIdentity !== undefined) {
      const key = item.key ?? source.props.key;
      onNodeIdentity(nodes.length, {id, seed: `${parentSeed}/${seed}`,
        basis: source.props.id !== undefined && uuidPattern.test(source.props.id) ? "uuid"
          : source.props.id !== undefined || source.props.stableId !== undefined ? "stableId"
            : key !== undefined ? "key" : source.props.name !== undefined ? "name" : "type"});
    }
    // A prop TypeScript accepted but no lowering consumed would silently do
    // nothing (a font on a label kind that ignores it, a misspelled key).
    for (const key of Object.keys(source.props))
      if (!consumedNodeProps.has(key) && (source.props as Record<string, unknown>)[key] !== undefined)
        lints.push({severity: "warning", code: "PXSDKJSX1103",
          message: `${source.runtimeType ?? source.kind} ignores the ${key} prop`,
          ...(path === undefined ? {} : {path}), details: `nodes[${nodes.length}].${key}`});
    for (const lint of item[uiLintMarker] ?? [])
      lints.push({severity: "warning", code: lint.code, message: lint.message,
        ...(path === undefined ? {} : {path}),
        details: `nodes[${nodes.length}].${lint.property}`});
    const {animate, exit, states, transition, on} = source.props;
    motionNodes.push({index: nodes.length, id, name: source.props.name ?? source.runtimeType ?? source.kind,
      kind: source.kind, animate, exit, states, transition, on});
    nodes.push({
      id, parentId, order, kind: source.kind,
      ...(source.runtimeType === undefined ? {} : {runtimeType: source.runtimeType}),
      name: source.props.name ?? source.runtimeType ?? source.kind,
      visible: source.props.visible ?? true,
      locked: source.props.locked ?? false,
      layout,
      ...(source.props.text === undefined ? {} : {text: source.props.text}),
      ...(source.props.assetId === undefined ? {} : {assetId: source.props.assetId}),
      ...(appearance === undefined ? {} : {appearance}),
      ...(action === undefined ? {} : {onClick: {id: action.id, arguments: action.arguments ?? {}}}),
      ...(source.props.accessibilityLabel === undefined ? {} : {accessibilityLabel: source.props.accessibilityLabel}),
      ...(source.props.accessibilityRole === undefined ? {} : {accessibilityRole: source.props.accessibilityRole}),
      ...(source.props.accessibilityDescription === undefined ? {} : {accessibilityDescription: source.props.accessibilityDescription}),
      ...(source.props.accessibilityFocusOrder === undefined ? {} : {accessibilityFocusOrder: source.props.accessibilityFocusOrder}),
      runtimeProperties: source.props.runtimeProperties ?? {},
      bindings: nodeBindings(source.props),
      ...(source.props.componentInstance === undefined ? {} : {componentInstance: {
        ...source.props.componentInstance,
        overrides: source.props.componentInstance.overrides ?? [],
      }}),
      ...(source.props.componentSlot === undefined ? {} : {componentSlot: source.props.componentSlot}),
      ...(source.props.itemSource === undefined ? {} : {itemSource: source.props.itemSource}),
    });
    const ownsLayout = source.kind === "stack" || source.kind === "hbox" ||
      source.kind === "vbox" || source.kind === "grid";
    const seeds = siblingSeeds(children);
    children.forEach((child, index) => visit(child, id, index,
      `${parentSeed}/${seed}`, seeds[index]!, ownsLayout,
      layout.width, layout.height));
    return id;
  };
  const rootId = visit(authoredRoot, null, 0, "root",
    siblingSeeds([authoredRoot])[0]!, false, props.width, props.height);
  const common: PrismatiXUiDocumentBase = {
    schemaRevision: 1,
    id: documentId,
    revision: props.revision ?? 1,
    name: props.name,
    width: props.width,
    height: props.height,
    rootId,
    nodes,
    theme: props.theme ?? [],
  };
  const scene = props as SceneProps;
  const motion = lowerUiMotion({documentId, rootId, nodes: motionNodes, ...(path === undefined ? {} : {path}),
    format: rootDefinition.format === "PrismatiXUIComponent" ? "component" : "scene",
    ...(scene.animations === undefined ? {} : {animations: scene.animations}),
    ...(scene.behaviorGraph === undefined ? {} : {behaviorGraph: scene.behaviorGraph}),
    ...(scene.behaviorTriggers === undefined ? {} : {behaviorTriggers: scene.behaviorTriggers}),
    ...(scene.visualStateGroups === undefined ? {} : {visualStateGroups: scene.visualStateGroups})});
  lints.push(...motion.diagnostics);
  if (rootDefinition.format === "PrismatiXUIComponent") {
    const component = props as ComponentProps;
    return {format: "PrismatiXUIComponent", ...common,
      componentInterface: component.componentInterface ?? {properties: [], signals: [], slots: []}};
  }
  return {
    format: "PrismatiXUIScene", ...common,
    behaviorGraph: motion.behaviorGraph,
    behaviorTriggers: motion.behaviorTriggers,
    visualStateGroups: motion.visualStateGroups,
    ...(motion.animations === undefined ? {} : {animations: motion.animations}),
  };
}

export interface CompileJsxUiOptions {
  readonly path?: string;
  readonly kind?: "scene" | "component";
  /** Reports authored JSX call sites for canonical node indices. */
  readonly onNodeSource?: (index: number, source: UiJsxSource) => void;
  /** Reports how each canonical node's id was derived, by node index. */
  readonly onNodeIdentity?: (index: number, identity: UiNodeIdentity) => void;
  /** Reports the document's id and what the author wrote for it. */
  readonly onDocumentIdentity?: (identity: UiDocumentIdentity) => void;
}

/**
 * Where a document's id comes from: an authored UUID `id` is kept
 * (`basis: "uuid"`); otherwise the id is derived, from the Scene's or
 * Component's `id`, `stableId` or JSX `key` when one is written, else from
 * the file path and `name` (`basis: "name"`, so renaming either changes it).
 */
export interface UiDocumentIdentity {
  readonly id: string;
  readonly basis: "uuid" | "id" | "stableId" | "key" | "name";
  /** What the root element writes, as written. */
  readonly authored: {readonly id?: string; readonly stableId?: string; readonly key?: string};
}

/**
 * Where a node's id comes from. An authored UUID is kept (`basis: "uuid"`);
 * otherwise the id is a stable UUID of the document id and `seed`, the path of
 * sibling seeds from the root. Each seed is the node's `id`/`stableId`, JSX
 * `key`, `name`, or runtime type/kind (`basis`), length-prefixed and
 * numbered among siblings with the same base (`5:Title#0`). Renaming a node
 * whose basis is `name` changes its id; give it a `stableId` to keep it.
 */
export interface UiNodeIdentity {
  readonly id: string;
  readonly seed: string;
  readonly basis: "uuid" | "stableId" | "key" | "name" | "type";
}

/** Lowers a React-free JSX authoring tree into the existing canonical UI contract. */
export function compileJsxUi(
  element: UiElement,
  options: CompileJsxUiOptions = {},
): Result<PrismatiXUiDocument> {
  let value: PrismatiXUiDocument;
  const lints: AuthoringDiagnostic[] = [];
  try {
    value = lowerDocument(element, options.path, options.onNodeSource, lints, options.onNodeIdentity,
      options.onDocumentIdentity);
  } catch (error) {
    return {valid: false, diagnostics: [diagnostic(
      "PXSDKJSX1001", "JSX UI could not be lowered", options.path, String(error),
    )]};
  }
  // Animation and behaviour mistakes are reported with their own codes and hints.
  if (lints.some((item) => item.severity === "error"))
    return {valid: false, diagnostics: lints};
  const actualKind = value.format === "PrismatiXUIScene" ? "scene" : "component";
  if (options.kind !== undefined && options.kind !== actualKind) {
    return {valid: false, diagnostics: [diagnostic(
      "PXSDKJSX1002", `Expected a JSX ${options.kind} document`, options.path, value.format,
    )]};
  }
  const validated = validateDocument<PrismatiXUiDocument>(
    actualKind === "scene" ? "ui" : "uiComponent", value, options.path,
  );
  return lints.length === 0 ? validated
    : {...validated, diagnostics: [...lints, ...validated.diagnostics]};
}

/** Convenience form for SDK integrations that prefer exceptions over Result. */
export function renderJsxUi(element: UiElement, options: CompileJsxUiOptions = {}): PrismatiXUiDocument {
  const result = compileJsxUi(element, options);
  if (!result.valid || result.value === undefined) {
    throw new Error(result.diagnostics.map((value) =>
      `${value.code}: ${value.message}${value.details === undefined ? "" : ` (${value.details})`}`).join("\n"));
  }
  return result.value;
}
