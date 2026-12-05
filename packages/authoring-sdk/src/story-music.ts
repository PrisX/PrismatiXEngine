// Music that behaves like a soundtrack: `[bgm opening then theme]` plays
// the first track once and loops the last, loop points come from the file's
// tags or from loop-start=/loop-end=, and [bgm.queue], [bgm.next],
// [bgm.pause] and [bgm.resume] steer what plays.
//
// Browser-safe: no Node.js imports, so editors can use it in a webview.

export interface StoryMusicProblem {
  readonly code: string;
  readonly message: string;
  readonly hint: string;
  readonly severity?: "warning";
}

/**
 * The tracks of `[bgm a then b then c]`, as written, or a problem: every
 * `then` stands between two tracks.
 */
export function storyMusicTracks(words: readonly string[], command: string): readonly string[] | StoryMusicProblem {
  const tracks: string[] = [];
  let expectTrack = true;
  for (const word of words) {
    if (word === "then") {
      if (expectTrack) break;
      expectTrack = true;
      continue;
    }
    if (!expectTrack) {
      return {code: "PXSTORY1148", message: `${command} lists tracks with then between them`,
        hint: `[${command} ${[...tracks, word].join(" then ")}]`};
    }
    tracks.push(word);
    expectTrack = false;
  }
  if (tracks.length === 0 || expectTrack) {
    const shown = tracks.length === 0 ? "opening then theme" : `${tracks.join(" then ")} then theme`;
    return {code: "PXSTORY1148", message: `${command} needs a track${tracks.length === 0 ? "" : " after then"}`,
      hint: `[${command} ${shown}]`};
  }
  return tracks;
}

export function isStoryMusicProblem(value: unknown): value is StoryMusicProblem {
  return typeof value === "object" && value !== null && "code" in value;
}

const loopPointPattern = /^(?:(\d+)|(\d+(?:\.\d+)?)(ms|s))$/u;

/** A loop point in milliseconds, or in samples of the file, as written. */
export function storyLoopPoint(value: string): {readonly ms: number} | {readonly samples: number} | undefined {
  const match = loopPointPattern.exec(value);
  if (match === null) return undefined;
  if (match[1] !== undefined) {
    const samples = Number(match[1]);
    return Number.isSafeInteger(samples) ? {samples} : undefined;
  }
  const amount = Number(match[2]);
  const ms = match[3] === "s" ? amount * 1000 : amount;
  return Number.isFinite(ms) && ms <= 2_147_483_647 ? {ms} : undefined;
}

/**
 * Checks loop-start= and loop-end= (seconds with s, milliseconds with ms, or
 * a whole number of samples as the file's LOOPSTART tag counts them).
 */
export function storyLoopPointsProblem(start: string | undefined, end: string | undefined,
  loop: string | undefined, command: string): StoryMusicProblem | undefined {
  if (start === undefined && end === undefined) return undefined;
  if (loop === "false")
    return {code: "PXSTORY1143", message: "loop points need a looping track; loop=false plays it once",
      hint: `[${command} loop-start=${start ?? "12.5s"}]`};
  for (const [name, value] of [["loop-start", start], ["loop-end", end]] as const) {
    if (value === undefined) continue;
    if (storyLoopPoint(value) === undefined)
      return {code: "PXSTORY1143", message: `${name} must be a time (12.5s, 800ms) or a number of samples, not ${value}`,
        hint: `[${command} ${name}=${/^\d+(?:\.\d+)?$/u.test(value) ? `${value}s` : "12.5s"}]`};
  }
  const first = start === undefined ? undefined : storyLoopPoint(start);
  const last = end === undefined ? undefined : storyLoopPoint(end);
  if (first !== undefined && last !== undefined && "ms" in first === "ms" in last) {
    const from = "ms" in first ? first.ms : first.samples;
    const to = "ms" in last ? last.ms : last.samples;
    if (to <= from)
      return {code: "PXSTORY1143", message: "loop-end must come after loop-start",
        hint: `Swap them, or give loop-end a later point: [${command} loop-start=${end} loop-end=${start}]`};
  }
  // A bare small number is samples, a few hundredths of a second: a slip for seconds.
  for (const [name, value] of [["loop-start", start], ["loop-end", end]] as const) {
    const point = value === undefined ? undefined : storyLoopPoint(value);
    if (point !== undefined && "samples" in point && point.samples > 0 && point.samples < 1000)
      return {code: "PXSTORY1143", severity: "warning",
        message: `${name}=${value} is ${value} samples, a small fraction of a second; a time needs s or ms`,
        hint: `[${command} ${name}=${value}s]`};
  }
  return undefined;
}
