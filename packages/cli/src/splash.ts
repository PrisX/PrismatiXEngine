/**
 * The PrismatiX startup screen every new project starts with: the engine's
 * logo (Resources/Branding/PrismatiXEngine_Logo.png, unmodified) on black,
 * drawn in time with the startup chime (Resources/Branding/logo.wav): the X
 * in two pen strokes on the chime's two strikes, the letters drifting out
 * from it as they appear, the star turning into place, then the logo still
 * until it fades. Nothing but the logo's own parts.
 * `create` writes it as hand-owned TSX (Content/UI/Splash.tsx) built only
 * from the typed animation API a game's own screens use: `animate` is the
 * scene's `enter` state and `exit` its `exit` state, which
 * `player.splashes` plays and times, and the entry's `audio` plays the
 * chime `audioDelay` seconds in. docs/ui-reference.md ("How the logo splash
 * is made") walks through it.
 */

export const splashRoute = "splash";
export const splashSource = "Content/UI/Splash.tsx";
export const splashLogo = {
  path: "Content/UI/PrismatiX/PrismatiXEngine_Logo.png",
  size: [1024, 320] as const,
};
/** The chime, copied beside the logo (CC0). */
export const splashSound = "Content/UI/PrismatiX/logo.wav";

/**
 * When things happen, in milliseconds from the start of the screen. The
 * chime starts at `chime`; its two strikes sound 0 ms and 120 ms into the
 * file (measured from the WAV's envelope: a test keeps them in step): the
 * first stroke of the X is drawn on the first, the second on the second.
 */
export const splashCues = {
  /** The chime starts; its first strike: the first stroke (top left, then bottom right) draws. */
  chime: 500,
  firstStrike: 500,
  /** The second strike: the second stroke (top right, then bottom left) draws. */
  secondStrike: 620,
  /** How long a stroke takes, top to bottom of the X. */
  stroke: 150,
  /** The letters appear, nearest the X first, and drift out to their places. */
  letters: 780,
  /** The star turns into place. */
  star: 1800,
  /** The parts give way to the logo image itself (invisibly: they draw the same pixels). */
  whole: 2250,
  /** The logo holds, still, until here; then the ending. */
  enterEnd: 3100,
  /** The ending: the letters and the star fade, then the X. */
  exit: 600,
} as const;

/** The `player.splashes` entry that shows it. */
export const splashEntry = {
  scene: splashSource,
  audio: splashSound,
  audioDelay: splashCues.chime / 1000,
  minimumDuration: (splashCues.enterEnd + splashCues.exit) / 1000,
  skippable: true,
  skipAllowedAfter: 0.4,
} as const;

// Where things are in the logo image (1024x320 pixels), measured from it.
/** The X's bounds, and where its two strokes cross inside them. */
const xMark = {x: 450, y: 48, w: 155, h: 222, cross: [77.5, 100] as const};
/** Each letter's columns, left to right. Rows 124-218 hold every letter (the last starts at 131). */
const letterColumns: readonly (readonly [number, number])[] = [
  [22, 70], [88, 119], [138, 149], [168, 208], [227, 298], [316, 370], [388, 422], [436, 448],
  [606, 645], [675, 721], [750, 803], [834, 845], [876, 922], [951, 1004],
];
const star = {x: 983, y: 84, w: 41, h: 46};
/** Each letter starts this share of its distance from the X closer to it. */
const travel = 0.07;
/** A letter appears this many milliseconds later per logo pixel between its centre and the X's. */
const stagger = 0.55;

const n = (value: number) => Number(value.toFixed(2));

/** Everything placed for the project's resolution: the logo at its own size for 1920x1080, scaled, centred. */
function layout(width: number, height: number) {
  const k = Math.min(width / 1920, height / 1080);
  const w = Math.round(splashLogo.size[0] * k);
  const h = Math.round(splashLogo.size[1] * k);
  const x = Math.round((width - w) / 2);
  const y = Math.round((height - h) / 2);
  const s = w / splashLogo.size[0];
  const at = (px: number, py: number) => [n(x + px * s), n(y + py * s)] as const;
  const centre = xMark.x + xMark.cross[0];
  const [cx, cy] = xMark.cross;
  const quarters = ([
    // The first stroke: its top end, then its bottom end; the second stroke likewise.
    ["TopLeft", splashCues.firstStrike, [0, 0, cx, cy]],
    ["BottomRight", splashCues.firstStrike, [cx, cy, xMark.w - cx, xMark.h - cy]],
    ["TopRight", splashCues.secondStrike, [cx, 0, xMark.w - cx, cy]],
    ["BottomLeft", splashCues.secondStrike, [0, cy, cx, xMark.h - cy]],
  ] as const).map(([name, delay, [qx, qy, qw, qh]]) => ({name, delay, position: at(xMark.x + qx, xMark.y + qy),
    size: [n(qw * s), n(qh * s)], x: [n(-qx * s), n(-qy * s)]}));
  return {s, logo: {position: [x, y] as const, size: [w, h] as const},
    xMark: {position: at(xMark.x, xMark.y), size: [n(xMark.w * s), n(xMark.h * s)],
      region: [xMark.x, xMark.y, xMark.w, xMark.h]},
    quarters,
    letters: letterColumns.map(([left, right], index) => {
      const top = index === letterColumns.length - 1 ? 131 : 124;
      const columns = right - left + 1;
      const distance = left + columns / 2 - centre;
      return {region: [left, top, columns, 218 - top + 1], position: at(left, top),
        size: [n(columns * s), n((218 - top + 1) * s)], from: n(-distance * travel * s),
        appear: Math.round(splashCues.letters + Math.abs(distance) * stagger)};
    }),
    star: {position: at(star.x, star.y), size: [n(star.w * s), n(star.h * s)], region: [star.x, star.y, star.w, star.h]},
  };
}

const pair = (value: readonly number[]) => `[${value.join(", ")}]`;

/** Its TSX (Content/UI/Splash.tsx). */
export function splashTsx(width: number, height: number): string {
  const at = layout(width, height);
  const c = splashCues;
  const strokesEnd = c.secondStrike + c.stroke;
  const quarters = at.quarters.map((quarter) =>
    `  {name: "${quarter.name}", position: ${pair(quarter.position)}, size: ${pair(quarter.size)}, ` +
    `x: ${pair(quarter.x)}, delay: ${quarter.delay}},`).join("\n");
  const letters = at.letters.map((letter) =>
    `  {region: ${pair(letter.region)}, position: ${pair(letter.position)}, size: ${pair(letter.size)}, ` +
    `from: ${letter.from}, appear: ${letter.appear}},`).join("\n");
  return `import {ColorRect, Group, Image, Scene, tween} from "@prisx/prismatix-authoring-sdk";

// PrismatiX, drawn in time with its chime (it starts ${c.chime / 1000} s in): the X in
// two pen strokes on the chime's two strikes, the letters appearing nearest
// the X first and drifting out to their places, the star turning into
// place; then the logo, still, until the letters and the star fade, then
// the X. Pure black, and nothing but the logo's own parts.
//
// Every part is the logo image itself (a region of it), and once they have
// settled the whole image takes over, so the settled frame is the logo,
// pixel for pixel. player.splashes plays animate, holds, then plays exit;
// with reduced motion it shows the screen as written: the logo alone, still
// (what only animates is written unseen, opacity 0).
// See docs/ui-reference.md, "How the logo splash is made".
const logo = "${splashLogo.path}";
const x = {region: ${pair(at.xMark.region)}, position: ${pair(at.xMark.position)}, size: ${pair(at.xMark.size)}} as const;

// The X in four quarters, split where its strokes cross. Each stroke is one
// pen stroke from its top end to its bottom end: on its strike a black cover
// slides down the X's full height, so the quarter above the crossing is
// uncovered first, then the one below; each quarter clips its own cover.
const quarters = [
${quarters}
] as const;
// Each letter: its region of the logo, where it is drawn, how far toward
// the X it starts, and when it appears (nearest the X first).
const letters = [
${letters}
] as const;

export default (
  <Scene name="Splash" width={${width}} height={${height}}>
    <Group name="SplashRoot" fill pivot={[0.5, 0.5]}>
      <ColorRect name="Backdrop" fill color="#000000FF" />

      {/* The logo in parts, each a region of the image: shown until the whole image takes over, and again for the ending. */}
      <Group name="Parts" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: ${c.whole}, duration: 16, ease: "step"})}
        exit={tween({opacity: 1}, {opacity: 1}, {duration: 16})}>
        {/* The X drawn stroke by stroke, then whole. */}
        <Group name="Strokes" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: ${strokesEnd}, duration: 16, ease: "step"})}>
          {quarters.map((quarter) =>
            <Group name={\`Quarter\${quarter.name}\`} position={quarter.position} size={quarter.size} clipContent>
              <Image name="XQuarter" path={logo} region={x.region} scaleMode="Stretch" opacity={0}
                position={quarter.x} size={x.size} animate={tween({opacity: 1}, {opacity: 1}, {duration: 16})} />
              <ColorRect name="Cover" position={quarter.x} size={x.size} color="#000000FF" style={{opacity: 0}}
                animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [0, x.size[1]]},
                  {delay: quarter.delay, duration: ${c.stroke}, ease: "easeOutCubic"})} />
            </Group>)}
        </Group>
        <Image name="X" path={logo} region={x.region} scaleMode="Stretch" opacity={0} position={x.position} size={x.size}
          animate={tween({opacity: 0}, {opacity: 1}, {delay: ${strokesEnd}, duration: 16, ease: "step"})}
          exit={tween({opacity: 1}, {opacity: 0}, {delay: 140, duration: 460, ease: "easeIn"})} />
        {letters.map((letter, index) =>
          <Image name={\`Letter\${index + 1}\`} path={logo} region={letter.region} scaleMode="Stretch" opacity={0}
            position={letter.position} size={letter.size}
            animate={[tween({offset: [letter.from, 0]}, {offset: [0, 0]}, {delay: ${c.letters}, duration: 1100, ease: "easeOutExpo"}),
              tween({opacity: 0}, {opacity: 1}, {delay: letter.appear, duration: 520, ease: "easeOutCubic"})]}
            exit={tween({opacity: 1}, {opacity: 0}, {duration: 300, ease: "easeIn"})} />)}
        <Image name="Star" path={logo} region={${pair(at.star.region)}} scaleMode="Stretch" opacity={0} pivot={[0.5, 0.5]}
          position={${pair(at.star.position)}} size={${pair(at.star.size)}}
          animate={[tween({opacity: 0}, {opacity: 1}, {delay: ${c.star}, duration: 160, ease: "linear"}),
            tween({rotation: -45, scale: 0.55}, {rotation: 0, scale: 1}, {delay: ${c.star}, duration: 420, ease: "easeOutQuint"})]}
          exit={tween({opacity: 1}, {opacity: 0}, {duration: 300, ease: "easeIn"})} />
      </Group>

      {/* The logo image itself while it holds: the same pixels as the settled parts. */}
      <Image name="Logo" path={logo} scaleMode="Fit" pivot={[0.5, 0.5]}
        position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.whole}, duration: 16, ease: "step"})}
        exit={tween({opacity: 0}, {opacity: 0}, {duration: 16})} />
    </Group>
  </Scene>
);
`;
}
