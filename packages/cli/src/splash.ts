/**
 * The PrismatiX startup screen every new project starts with: the engine's
 * logo (Resources/Branding/PrismatiXEngine_Logo.png, unmodified) on black,
 * revealed in time with the startup chime (Resources/Branding/logo.wav): a
 * beam of white light enters, splits at the crossing into the cyan and the
 * magenta beam that draw the X stroke by stroke, the letters resolve outward
 * from it, the star ignites, and the logo disperses into its two colours.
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

/** The soft light sprites the beams, bloom, glints and motes are drawn with (scripts/generate-splash-light.mjs, CC0). */
export const splashLight = {
  glow: "Content/UI/PrismatiX/light-glow.png",
  beam: "Content/UI/PrismatiX/light-beam.png",
  mote: "Content/UI/PrismatiX/light-mote.png",
} as const;

/**
 * When things happen, in milliseconds from the start of the screen. The
 * chime starts at `chime`; its two strikes sound 0 ms and 120 ms into the
 * file (measured from the WAV's envelope: a test keeps them in step): the
 * cyan beam draws the first stroke of the X on the first, the magenta beam
 * the second on the second.
 */
export const splashCues = {
  /** A thin beam of white light enters from the left. */
  beamEnters: 120,
  /** The chime starts; its first strike: the beam reaches the crossing and splits, the first stroke draws. */
  chime: 500,
  firstStrike: 500,
  /** The second strike: the second stroke draws. */
  secondStrike: 620,
  /** The letters resolve outward from the X, nearest first. */
  letters: 860,
  /** A light passes over the letters. */
  sweep: 1250,
  /** The star ignites with a glint and a few sparks. */
  star: 1780,
  /** The parts give way to the logo image itself (invisibly: they draw the same pixels). */
  whole: 2050,
  /** The hold: the bloom breathes down, motes drift, a faint light passes; all gone by `enterEnd`. */
  hold: 2150,
  /** The logo alone, exactly as drawn. */
  enterEnd: 3000,
  /** The ending: the logo disperses into its two colours and the light collapses. */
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
/** Where the two strokes of the X cross. */
const crossing = [526.5, 147] as const;
/** The X's bounds, the strokes' angle (clockwise from right) and length. */
const xMark = {x: 450, y: 48, w: 155, h: 222, angle: 55.2, length: 270};
/** Each letter's columns, left to right, and the star. Rows 124-218 hold every letter. */
const letterColumns: readonly (readonly [number, number])[] = [
  [22, 70], [88, 119], [138, 149], [168, 208], [227, 298], [316, 370], [388, 422], [436, 448],
  [606, 645], [675, 721], [750, 803], [834, 845], [876, 922], [951, 1004],
];
const star = {x: 983, y: 84, w: 41, h: 46};
/** Motes of dust in the light: where each starts (0-1 across the logo) and drifts, fixed so every run is the same. */
const motes: readonly (readonly [number, number, number, number, number])[] = [
  // x, y (fractions of the logo), drift x, drift y (pixels at 1080p), opacity
  [0.08, 0.42, 14, -22, 0.22], [0.17, 0.61, -9, -30, 0.16], [0.24, 0.35, 21, -16, 0.2],
  [0.31, 0.7, 6, -34, 0.14], [0.39, 0.28, -15, -19, 0.24], [0.47, 0.83, 12, -27, 0.15],
  [0.55, 0.22, -8, -24, 0.2], [0.62, 0.66, 18, -31, 0.18], [0.69, 0.4, -20, -14, 0.22],
  [0.76, 0.78, 9, -29, 0.13], [0.83, 0.31, -12, -21, 0.2], [0.9, 0.58, 16, -25, 0.17],
  [0.13, 0.86, -6, -18, 0.12], [0.95, 0.18, -10, -28, 0.15],
];
/** Sparks off the star: angle (degrees) and distance (pixels at 1080p). */
const sparks: readonly (readonly [number, number])[] = [
  [-150, 52], [-105, 38], [-60, 60], [-20, 44], [25, 56], [70, 36], [115, 46], [160, 34],
];

const cyan = "#42CAFF";
const magenta = "#FF83D9";
const lavender = "#C9B8FF";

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
  const c = at(crossing[0], crossing[1]);
  const letters = letterColumns.map(([left, right], index) => {
    const top = index === letterColumns.length - 1 ? 131 : 124;
    const middle = (left + right) / 2;
    return {region: [left, top, right - left + 1, 218 - top + 1], position: at(left, top),
      size: [n((right - left + 1) * s), n((218 - top + 1) * s)],
      // Nearest the X first; each starts closer to it (tracking opens up).
      rank: Math.abs(middle - crossing[0]), from: n((crossing[0] - middle) * 0.1 * s),
      // The light passes left to right.
      lit: Math.round((middle / splashLogo.size[0]) * 420)};
  });
  const ranks = [...letters].sort((a, b) => a.rank - b.rank);
  return {k, s, logo: {position: [x, y] as const, size: [w, h] as const}, crossing: c,
    xMark: {position: at(xMark.x, xMark.y), size: [n(xMark.w * s), n(xMark.h * s)],
      region: [xMark.x, xMark.y, xMark.w, xMark.h]},
    letters: letters.map((letter) => ({...letter, order: ranks.indexOf(letter)})),
    star: {position: at(star.x, star.y), size: [n(star.w * s), n(star.h * s)], region: [star.x, star.y, star.w, star.h],
      centre: at(star.x + star.w / 2, star.y + star.h / 2)},
    // The four quarters of the X, each a black mask that slides out along its diagonal.
    masks: [
      {name: "MaskTopLeft", from: at(xMark.x, xMark.y), to: at(crossing[0] + 1, crossing[1] + 1), move: [-82, -102], cue: "first"},
      {name: "MaskBottomRight", from: at(crossing[0] - 1, crossing[1] - 1), to: at(xMark.x + xMark.w, xMark.y + xMark.h), move: [82, 126], cue: "first"},
      {name: "MaskTopRight", from: at(crossing[0] - 1, xMark.y), to: at(xMark.x + xMark.w, crossing[1] + 1), move: [82, -102], cue: "second"},
      {name: "MaskBottomLeft", from: at(xMark.x, crossing[1] - 1), to: at(crossing[0] + 1, xMark.y + xMark.h), move: [-82, 126], cue: "second"},
    ].map((mask) => ({...mask, position: mask.from, size: [n(mask.to[0]! - mask.from[0]!), n(mask.to[1]! - mask.from[1]!)],
      move: [n(mask.move[0]! * s), n(mask.move[1]! * s)]})),
    motes: motes.map(([fx, fy, dx, dy, opacity], index) => ({
      position: [n(x + fx * w - 6 * k), n(y + fy * h - 6 * k)], size: n(12 * k), drift: [n(dx * k), n(dy * k)],
      opacity: n(Math.min(0.4, opacity * 1.5)),
      appear: 900 + ((index * 137) % 500)})),
  };
}

const pair = (value: readonly number[]) => `[${value.join(", ")}]`;

/** Its TSX (Content/UI/Splash.tsx). */
export function splashTsx(width: number, height: number): string {
  const at = layout(width, height);
  const c = splashCues;
  const k = at.k;
  const beamHeight = n(26 * k);
  const enter = n(at.crossing[0] + 30 * k);
  const strokeLength = n(xMark.length * at.s);
  const glow = n(320 * k);
  const centred = (size: readonly [number, number], centre: readonly [number, number]) =>
    pair([n(centre[0] - size[0] / 2), n(centre[1] - size[1] / 2)]);
  const letters = at.letters.map((letter) =>
    `  {region: ${pair(letter.region)}, position: ${pair(letter.position)}, size: ${pair(letter.size)}, ` +
    `from: ${letter.from}, delay: ${c.letters + letter.order * 38}, lit: ${c.sweep + letter.lit}},`).join("\n");
  const motesTsx = at.motes.map((mote) =>
    `  {position: ${pair(mote.position)}, drift: ${pair(mote.drift)}, opacity: ${mote.opacity}, appear: ${mote.appear}},`).join("\n");
  const sparksTsx = sparks.map(([angle, distance]) =>
    `  [${n(Math.cos(angle * Math.PI / 180) * distance * k)}, ${n(Math.sin(angle * Math.PI / 180) * distance * k)}],`).join("\n");
  const masks = at.masks.map((mask) =>
    `          <ColorRect name="${mask.name}" position={${pair(mask.position)}} size={${pair(mask.size)}} color="#000000FF"
            style={{opacity: 0}} animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: ${pair(mask.move)}},
              {delay: ${mask.cue === "first" ? c.firstStrike : c.secondStrike}, duration: 190, ease: "easeOut"})} />`).join("\n");
  return `import {ColorRect, Group, Image, Scene, fade, tween} from "@prisx/prismatix-authoring-sdk";

// PrismatiX: a prism, light split into colour. A beam of white light enters
// and, on the chime's first strike (it starts ${c.chime / 1000} s in), splits at the crossing
// into the cyan beam that draws the first stroke of the X; the magenta beam
// draws the second on the second strike (${c.secondStrike} ms). The letters resolve
// outward from the X, a light passes over them, the star ignites, and the
// logo holds, alive, until it disperses into its two colours.
//
// Every part is the logo image itself (a region of it), so the settled
// frame is the logo, pixel for pixel. player.splashes plays animate, holds,
// then plays exit; with reduced motion it shows the screen as written: the
// logo alone, still (what only animates is written unseen, opacity 0).
// See docs/ui-reference.md, "How the logo splash is made".
const logo = "${splashLogo.path}";
const light = {glow: "${splashLight.glow}", beam: "${splashLight.beam}", mote: "${splashLight.mote}"};

// Each letter: its region of the logo, where it is drawn, how far it starts
// toward the X, when it appears (nearest the X first) and when the light reaches it.
const letters = [
${letters}
] as const;
// Motes of dust in the light, each drifting once (nothing loops).
const motes = [
${motesTsx}
] as const;
// Sparks off the star: where each flies.
const sparks = [
${sparksTsx}
] as const;

export default (
  <Scene name="Splash" width={${width}} height={${height}}>
    <Group name="SplashRoot" fill pivot={[0.5, 0.5]}>
      <ColorRect name="Backdrop" fill color="#000000FF" />

      {/* Bloom behind the X once it is drawn: it breathes up and down once and is gone before the logo settles. */}
      <Group name="Bloom" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 700, duration: 300, ease: "easeOut"})}>
        <Group name="BloomSettle" fill animate={tween({opacity: 1}, {opacity: 0.45}, {delay: 1000, duration: 500, ease: "easeOut"})}>
          <Group name="BloomBreathe" fill animate={tween({opacity: 0.7}, {opacity: 1}, {delay: 1200, duration: 1000, ease: "easeInOut"})}>
            <Group name="BloomFade" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 2200, duration: 750, ease: "easeIn"})}>
              <Image name="BloomLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
                position={${centred([glow, glow], at.crossing)}} size={${pair([glow, glow])}}
                animate={tween({scale: 0.8, tint: "${lavender}"}, {scale: 1.2, tint: "${lavender}"},
                  {delay: ${c.firstStrike}, duration: 2450, ease: "easeOut"})} />
            </Group>
          </Group>
        </Group>
      </Group>

      {/* The logo in parts, each a region of the image: shown until the whole image takes over. */}
      <Group name="Parts" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: ${c.whole}, duration: 16, ease: "step"})}>
        <Group name="Cross" fill>
          {/* Shown from the start under the masks (written unseen, so reduced motion shows only the logo). */}
          <Image name="X" path={logo} region={${pair(at.xMark.region)}} scaleMode="Stretch" opacity={0}
            position={${pair(at.xMark.position)}} size={${pair(at.xMark.size)}}
            animate={tween({opacity: 1}, {opacity: 1}, {duration: 16})} />
          {/* Dispersion at the crossing: the X in each colour, apart, closing in as the second stroke lands. */}
          <Group name="Dispersion" fill style={{opacity: 0}}
            animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.secondStrike - 16}, duration: 16, ease: "step"})}>
          <Image name="XCyan" path={logo} region={${pair(at.xMark.region)}} scaleMode="Stretch" opacity={0}
            position={${pair(at.xMark.position)}} size={${pair(at.xMark.size)}}
            animate={tween({opacity: 0.7, offset: [${n(-5 * k)}, 0], tint: "${cyan}"}, {opacity: 0, offset: [0, 0], tint: "${cyan}"},
              {delay: ${c.secondStrike}, duration: 420, ease: "easeOut"})} />
          <Image name="XMagenta" path={logo} region={${pair(at.xMark.region)}} scaleMode="Stretch" opacity={0}
            position={${pair(at.xMark.position)}} size={${pair(at.xMark.size)}}
            animate={tween({opacity: 0.7, offset: [${n(5 * k)}, 0], tint: "${magenta}"}, {opacity: 0, offset: [0, 0], tint: "${magenta}"},
              {delay: ${c.secondStrike}, duration: 420, ease: "easeOut"})} />
          </Group>
        </Group>
        {/* The letters resolve outward from the X, dim, and brighten as the light passes. */}
        {letters.map((letter, index) =>
          <Image name={\`Letter\${index + 1}\`} path={logo} region={letter.region} scaleMode="Stretch" opacity={0}
            position={letter.position} size={letter.size}
            animate={[tween({opacity: 0, offset: [letter.from, 0]}, {opacity: 1, offset: [0, 0]},
                {delay: letter.delay, duration: 460, ease: "easeOut"}),
              tween({tint: "#8C8C99"}, {tint: "#FFFFFF"}, {delay: letter.lit, duration: 200, ease: "easeInOut"})]} />)}
        {/* The star ignites last. */}
        <Image name="Star" path={logo} region={${pair(at.star.region)}} scaleMode="Stretch" opacity={0} pivot={[0.5, 0.5]}
          position={${pair(at.star.position)}} size={${pair(at.star.size)}}
          animate={tween({opacity: 0, scale: 0.2}, {opacity: 1, scale: 1}, {delay: ${c.star}, duration: 260, ease: "easeOut"})} />
      </Group>

      {/* The logo image itself, from the moment the parts have settled. */}
      <Image name="Logo" path={logo} scaleMode="Fit" pivot={[0.5, 0.5]}
        position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.whole}, duration: 16, ease: "step"})}
        exit={tween({opacity: 1, scale: 1}, {opacity: 0, scale: 1.015}, {duration: ${c.exit}, ease: "easeIn"})} />

      {/* Masks: a black quarter over each arm of the X slides out along its diagonal, so each
          stroke is drawn from the crossing outward as its beam passes, not faded in. */}
      <Group name="Masks" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 1000, duration: 16, ease: "step"})}>
${masks}
      </Group>

      {/* The flare on the first strike, over the masks so their edges never cut it. */}
      <Group name="Flare" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.firstStrike}, duration: 70, ease: "easeOut"})}>
        <Group name="FlareFade" fill animate={tween({opacity: 0.85}, {opacity: 0}, {delay: ${c.firstStrike + 70}, duration: 520, ease: "easeOut"})}>
          <Image name="FlareLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
            position={${centred([n(glow * 0.75), n(glow * 0.75)], at.crossing)}} size={${pair([n(glow * 0.75), n(glow * 0.75)])}}
            animate={tween({scale: 0.5, tint: "#FFFFFF"}, {scale: 1.3, tint: "${lavender}"},
              {delay: ${c.firstStrike}, duration: 590, ease: "easeOut"})} />
        </Group>
      </Group>

      {/* The white beam enters from the left and reaches the crossing on the first strike. */}
      <Group name="BeamIn" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: ${c.firstStrike - 20}, duration: 160, ease: "easeOut"})}>
        <Image name="BeamInLight" path={light.beam} scaleMode="Stretch" pivot={[0, 0.5]} opacity={0}
          position={${pair([0, n(at.crossing[1] - beamHeight / 2)])}} size={${pair([enter, beamHeight])}}
          animate={tween({opacity: 1, scale: [0, 1]}, {opacity: 1, scale: [1, 1]},
            {delay: ${c.beamEnters}, duration: ${c.firstStrike - c.beamEnters}, ease: "easeIn"})} />
      </Group>
      {/* At the crossing it splits: cyan along the first stroke, magenta along the second. */}
      <Group name="Beams" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 760, duration: 320, ease: "easeIn"})}>
        <Image name="BeamCyan" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
          position={${centred([strokeLength, beamHeight], at.crossing)}} size={${pair([strokeLength, beamHeight])}}
          animate={tween({opacity: 1, scale: [0, 1], rotation: ${xMark.angle}, tint: "${cyan}"},
            {opacity: 1, scale: [1, 1], rotation: ${xMark.angle}, tint: "${cyan}"},
            {delay: ${c.firstStrike}, duration: 190, ease: "easeOut"})} />
        <Image name="BeamMagenta" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
          position={${centred([strokeLength, beamHeight], at.crossing)}} size={${pair([strokeLength, beamHeight])}}
          animate={tween({opacity: 1, scale: [0, 1], rotation: ${n(180 - xMark.angle)}, tint: "${magenta}"},
            {opacity: 1, scale: [1, 1], rotation: ${n(180 - xMark.angle)}, tint: "${magenta}"},
            {delay: ${c.secondStrike}, duration: 190, ease: "easeOut"})} />
      </Group>

      {/* The light passing over the letters, and again, fainter, while the logo holds. */}
      <Group name="Sweep" position={${pair(at.logo.position)}} size={${pair(at.logo.size)}} clipContent style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.hold - 16}, duration: 16, ease: "step"})}>
        <Image name="SweepLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
          position={${pair([n(-110 * k), n(-at.logo.size[1] * 0.3)])}} size={${pair([n(110 * k), n(at.logo.size[1] * 1.6)])}}
          animate={tween({opacity: 0.2, offset: [0, 0], rotation: 14, tint: "${lavender}"},
            {opacity: 0.2, offset: [${n(at.logo.size[0] + 220 * k)}, 0], rotation: 14, tint: "${lavender}"},
            {delay: ${c.hold}, duration: 760, ease: "easeInOut"})} />
      </Group>

      {/* The star's glint and sparks. */}
      <Group name="Glint" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: ${c.star + 110}, duration: 380, ease: "easeOut"})}>
        {[0, 90].map((angle) =>
          <Image name={\`Glint\${angle}\`} path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
            position={${centred([n(130 * k), n(18 * k)], at.star.centre)}} size={${pair([n(130 * k), n(18 * k)])}}
            animate={tween({opacity: 1, scale: [0, 1], rotation: angle}, {opacity: 1, scale: [angle === 0 ? 1 : 0.6, 1], rotation: angle},
              {delay: ${c.star}, duration: 120, ease: "easeOut"})} />)}
      </Group>
      <Group name="Sparks" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: ${c.star + 24}, duration: 16, ease: "step"})}>
        {sparks.map(([x, y], index) =>
          <Image name={\`Spark\${index + 1}\`} path={light.mote} scaleMode="Stretch"
            position={${centred([n(10 * k), n(10 * k)], at.star.centre)}} size={${pair([n(10 * k), n(10 * k)])}}
            animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 0, offset: [x, y]},
              {delay: ${c.star + 40}, duration: 700, ease: "easeOut"})} />)}
      </Group>

      {/* Dust in the light: each mote fades in, drifts up once, and is gone before the logo settles. */}
      {motes.map((mote, index) =>
        <Group name={\`Mote\${index + 1}\`} fill style={{opacity: 0}}
          animate={tween({opacity: 0}, {opacity: 1}, {delay: mote.appear, duration: 500, ease: "easeOut"})}>
          <Image name="MoteLight" path={light.mote} scaleMode="Stretch" position={mote.position} size={${pair([n(12 * k), n(12 * k)])}}
            animate={tween({opacity: mote.opacity, offset: [0, 0]}, {opacity: 0, offset: mote.drift},
              {delay: mote.appear, duration: ${c.enterEnd - 60} - mote.appear, ease: "easeIn"})} />
        </Group>)}

      {/* The ending: the logo disperses into its two colours while the light collapses to the crossing. */}
      {([["Cyan", "${cyan}", ${n(-20 * k)}], ["Magenta", "${magenta}", ${n(20 * k)}]] as const).map(([name, tint, x]) =>
        <Group name={\`Disperse\${name}\`} fill style={{opacity: 0}}
          exit={tween({opacity: 0}, {opacity: 1}, {duration: 120, ease: "easeOut"})}>
          <Image name={\`Logo\${name}\`} path={logo} scaleMode="Fit"
            position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
            exit={tween({opacity: 0.6, offset: [0, 0], tint}, {opacity: 0, offset: [x, 0], tint},
              {duration: ${c.exit}, ease: "easeIn"})} />
        </Group>)}
      <Group name="BeamOut" fill style={{opacity: 0}} exit={tween({opacity: 0}, {opacity: 1}, {duration: 90, ease: "easeOut"})}>
        <Image name="BeamOutLight" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]}
          position={${centred([n(at.logo.size[0] * 0.45), beamHeight], at.crossing)}} size={${pair([n(at.logo.size[0] * 0.45), beamHeight])}}
          exit={tween({opacity: 0.5, scale: [1, 1]}, {opacity: 0, scale: [0, 1]}, {duration: ${c.exit - 150}, ease: "easeOut"})} />
      </Group>
    </Group>
  </Scene>
);
`;
}
