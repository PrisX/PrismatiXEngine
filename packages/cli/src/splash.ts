/**
 * The PrismatiX startup screen every new project starts with: the engine's
 * logo (Resources/Branding/PrismatiXEngine_Logo.png, unmodified) on black,
 * revealed in time with the startup chime (Resources/Branding/logo.wav).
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
 * file (measured from the WAV's envelope: a test keeps them in step), so the
 * logo appears on the first and its echo leaves on the second.
 */
export const splashCues = {
  /** A thin line of light draws out from the centre before the sound. */
  lineDraw: 0,
  /** The chime starts, and its first strike: the line opens into the logo. */
  chime: 500,
  firstStrike: 500,
  /** The second strike: a faint copy of the logo swells away from it. */
  secondStrike: 620,
  /** The logo has settled; it drifts closer, barely, until the screen leaves. */
  settled: 1200,
  /** The whole entrance, the slow drift included. */
  enterEnd: 3000,
  /** The screen fades out over this long at the end. */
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

/** The logo at its own size for 1920x1080, scaled to the project's resolution, centred. */
function layout(width: number, height: number) {
  const k = Math.min(width / 1920, height / 1080);
  const w = Math.round(splashLogo.size[0] * k);
  const h = Math.round(splashLogo.size[1] * k);
  const x = Math.round((width - w) / 2);
  const y = Math.round((height - h) / 2);
  const line = Math.max(1, Math.round(2 * k));
  // The line lies under the wordmark, where the logo rises from.
  return {logo: {position: [x, y], size: [w, h]}, rise: Math.round(18 * k),
    line: {position: [x, y + h + Math.round(12 * k)], size: [w, line]}};
}

/** Its TSX (Content/UI/Splash.tsx). */
export function splashTsx(width: number, height: number): string {
  const at = layout(width, height);
  const pair = (value: readonly number[]) => `[${value.join(", ")}]`;
  const c = splashCues;
  return `import {ColorRect, Group, Image, Scene, fade, fadeOut, tween} from "@prisx/prismatix-authoring-sdk";

// The engine logo on black, timed to the chime player.splashes plays
// ${c.chime / 1000} s in (its strikes sound at ${c.firstStrike} ms and ${c.secondStrike} ms).
// player.splashes plays animate, holds, then plays exit. With reduced motion
// it shows the screen as written, so what only animates is written unseen
// (opacity={0}) and the logo still. See docs/ui-reference.md.
export default (
  <Scene name="Splash" width={${width}} height={${height}}>
    <Group name="SplashRoot" fill>
      <ColorRect name="Backdrop" fill color="#000000FF" />
      <Group name="Mark" fill exit={fadeOut(${c.exit}, {ease: "easeIn"})}>
        {/* A line of light draws out from the centre and, on the first strike, spreads and fades. */}
        <Group name="LineOpen" fill animate={tween({opacity: 1, scale: [1, 1]}, {opacity: 0, scale: [1.3, 1]},
          {delay: ${c.firstStrike}, duration: 450, ease: "easeOut"})}>
          <ColorRect name="Line" position={${pair(at.line.position)}} size={${pair(at.line.size)}} color="#FFFFFFE6" style={{opacity: 0}}
            animate={tween({opacity: 0, scale: [0.02, 1]}, {opacity: 1, scale: [1, 1]},
              {duration: ${c.firstStrike - c.lineDraw}, ease: "easeInOut"})} />
        </Group>
        {/* On the first strike the logo rises from the line; it drifts closer until the end. */}
        <Group name="Drift" fill animate={tween({scale: 1}, {scale: 1.025}, {duration: ${c.enterEnd}, ease: "linear"})}>
          <Image name="Logo" position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
            path="${splashLogo.path}" scaleMode="Fit"
            animate={tween({opacity: 0, offset: [0, ${at.rise}]}, {opacity: 1, offset: [0, 0]},
              {delay: ${c.firstStrike}, duration: ${c.settled - c.firstStrike}, ease: "easeOut"})} />
          {/* On the second strike a faint copy swells away from the logo. */}
          <Group name="EchoGate" fill animate={fade({from: 0, to: 1, delay: ${c.secondStrike}, duration: 16, ease: "step"})}>
            <Image name="Echo" position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
              path="${splashLogo.path}" scaleMode="Fit" opacity={0}
              animate={tween({opacity: 0.35, scale: 1}, {opacity: 0, scale: 1.05},
                {delay: ${c.secondStrike}, duration: 600, ease: "easeOut"})} />
          </Group>
        </Group>
      </Group>
    </Group>
  </Scene>
);
`;
}
