// Where characters stand on the Player's stage, computed as the Player does
// (Engine/VN/Runtime/StagePlacement.cpp), so an editor can draw a scene
// without mirroring C++. Named positions are fractions of the stage width;
// characters shown without one spread evenly in the order they came on and
// close up when one leaves; moves ease over their duration.
//
// Browser-safe: no Node.js imports.
import {storyPositionFractions, type StoryCharacterPosition} from "./story-staging.js";

/** How long the others take to close up or make room, and how. */
export const storyArrangeSeconds = 0.3;
export const storyArrangeEase = "outCubic";

/** An eased fraction for a time fraction `t`, as Engine/Support/Easing.h Ease (unknown names are linear). */
export function storyEase(name: string, t: number): number {
  if (t <= 0) return 0;
  if (t >= 1) return 1;
  const pi = Math.PI;
  const outBounce = (value: number): number => {
    const n1 = 7.5625, d1 = 2.75;
    if (value < 1 / d1) return n1 * value * value;
    if (value < 2 / d1) { value -= 1.5 / d1; return n1 * value * value + 0.75; }
    if (value < 2.5 / d1) { value -= 2.25 / d1; return n1 * value * value + 0.9375; }
    value -= 2.625 / d1;
    return n1 * value * value + 0.984375;
  };
  const c1 = 1.70158, c3 = c1 + 1, c2 = c1 * 1.525, c4 = 2 * pi / 3;
  switch (name) {
    case "inQuad": return t * t;
    case "outQuad": return t * (2 - t);
    case "inOutQuad": return t < 0.5 ? 2 * t * t : -1 + (4 - 2 * t) * t;
    case "inCubic": return t * t * t;
    case "outCubic": return (t - 1) ** 3 + 1;
    case "inOutCubic": return t < 0.5 ? 4 * t * t * t : (t - 1) * (2 * t - 2) * (2 * t - 2) + 1;
    case "inQuart": return t ** 4;
    case "outQuart": return 1 - (t - 1) ** 4;
    case "inOutQuart": return t < 0.5 ? 8 * t ** 4 : 1 - 8 * (t - 1) ** 4;
    case "inSine": return 1 - Math.cos(t * pi * 0.5);
    case "outSine": return Math.sin(t * pi * 0.5);
    case "inOutSine": return -(Math.cos(pi * t) - 1) * 0.5;
    case "inExpo": return 2 ** (10 * t - 10);
    case "outExpo": return 1 - 2 ** (-10 * t);
    case "inOutExpo": return t < 0.5 ? 2 ** (20 * t - 10) * 0.5 : (2 - 2 ** (-20 * t + 10)) * 0.5;
    case "inBack": return c3 * t * t * t - c1 * t * t;
    case "outBack": return 1 + c3 * (t - 1) ** 3 + c1 * (t - 1) ** 2;
    case "inOutBack": return t < 0.5
      ? ((2 * t) ** 2 * ((c2 + 1) * 2 * t - c2)) * 0.5
      : ((2 * t - 2) ** 2 * ((c2 + 1) * (2 * t - 2) + c2) + 2) * 0.5;
    case "inElastic": return -(2 ** (10 * t - 10)) * Math.sin((t * 10 - 10.75) * c4);
    case "outElastic": return 2 ** (-10 * t) * Math.sin((t * 10 - 0.75) * c4) + 1;
    case "inBounce": return 1 - outBounce(1 - t);
    case "outBounce": return outBounce(t);
    case "smoothstep": return t * t * (3 - 2 * t);
    default: return t;
  }
}

export interface StoryStageActor {
  readonly id: string;
  /** Its named position; none for a character the stage arranges. */
  readonly position?: StoryCharacterPosition | undefined;
  /** The order it came on stage (earlier is further left when arranged). */
  readonly order: number;
  /** Where its anchor stands now, for one the stage does not move (arranging off). */
  readonly x?: number | undefined;
  /** The point across its picture that stands on the position, 0-1 (default 0.5). */
  readonly anchor?: number | undefined;
  /** Its picture's width on stage (width × scale); unknown: 0.6 of the stage, so an entrance starts out of sight. */
  readonly width?: number | undefined;
  /** It is leaving: it keeps its place and others close up. */
  readonly exiting?: boolean | undefined;
}

export interface StoryStagePlacement {
  readonly id: string;
  /** Where its anchor ends up, in stage pixels. */
  readonly targetX: number;
  /** It goes there at once (a newcomer, a named position), or eases over storyArrangeSeconds. */
  readonly eases: boolean;
}

/** Where a named position (or the centre, for none) puts an actor's anchor. */
export function storyStagePositionX(position: StoryCharacterPosition | undefined, stageWidth: number,
  actor: {readonly anchor?: number | undefined; readonly width?: number | undefined} = {}): number {
  const anchor = actor.anchor ?? 0.5;
  const width = actor.width !== undefined && actor.width > 0 ? actor.width : stageWidth * 0.6;
  if (position === "offstage-left") return -(1 - anchor) * width;
  if (position === "offstage-right") return stageWidth + anchor * width;
  return stageWidth * (position === undefined ? 0.5 : storyPositionFractions[position]);
}

/**
 * Where every actor stands after `entering` comes on stage (or after one
 * left, with `entering` undefined). Arranged actors (no position) share the
 * stage evenly, W·(i+1)/(n+1) in the order they came on; the newcomer is
 * placed at once and the others ease there unless they already stand within
 * half a pixel. With `autoArrange` off an arranged newcomer stands at the
 * centre and nobody else moves.
 */
export function arrangeStoryStage(stageWidth: number, actors: readonly StoryStageActor[],
  options: {readonly autoArrange?: boolean; readonly entering?: string} = {}): StoryStagePlacement[] {
  const autoArrange = options.autoArrange ?? true;
  const arranged = actors.filter((actor) => actor.position === undefined && actor.exiting !== true)
    .sort((a, b) => a.order - b.order || (a.id < b.id ? -1 : a.id > b.id ? 1 : 0));
  const index = new Map(arranged.map((actor, at) => [actor.id, at]));
  return actors.map((actor) => {
    if (actor.position !== undefined)
      return {id: actor.id, targetX: storyStagePositionX(actor.position, stageWidth, actor), eases: false};
    if (!autoArrange || actor.exiting === true) {
      const stays = actor.id !== options.entering && actor.x !== undefined;
      return {id: actor.id, targetX: stays ? actor.x! : storyStagePositionX("center", stageWidth, actor), eases: false};
    }
    const targetX = stageWidth * (index.get(actor.id)! + 1) / (arranged.length + 1);
    const eases = actor.id !== options.entering && (actor.x === undefined || Math.abs(actor.x - targetX) >= 0.5);
    return {id: actor.id, targetX, eases};
  });
}

/** Where a move from `from` to `to` over `duration` seconds stands after `elapsed` seconds. */
export function storyStageMoveX(from: number, to: number, elapsed: number, duration: number,
  ease = "outCubic"): number {
  if (duration <= 0 || elapsed >= duration) return to;
  return from + (to - from) * storyEase(ease, Math.max(0, elapsed) / duration);
}
