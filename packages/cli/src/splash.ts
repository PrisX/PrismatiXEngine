/**
 * The PrismatiX startup screen every new project starts with: the engine's
 * logo (Resources/Branding/PrismatiXEngine_Logo.png) centred on pure black,
 * fading in and out. `create` writes it as hand-owned TSX
 * (Content/UI/Splash.tsx) using the typed animation API: `animate` is the
 * scene's `enter` state and `exit` its `exit` state, which
 * `player.splashes` plays and times.
 */

export const splashRoute = "splash";
export const splashSource = "Content/UI/Splash.tsx";
export const splashLogo = {
  path: "Content/UI/PrismatiX/PrismatiXEngine_Logo.png",
  size: [1024, 320] as const,
};

/** The `player.splashes` entry that shows it. */
export const splashEntry = {scene: splashSource, minimumDuration: 2.8, skippable: true, skipAllowedAfter: 0.4} as const;

/** The logo at its own size for 1920x1080, scaled to the project's resolution, centred. */
function layout(width: number, height: number) {
  const k = Math.min(width / 1920, height / 1080);
  const w = Math.round(splashLogo.size[0] * k);
  const h = Math.round(splashLogo.size[1] * k);
  return {logo: {position: [Math.round((width - w) / 2), Math.round((height - h) / 2)], size: [w, h]}};
}

/** Its TSX (Content/UI/Splash.tsx). */
export function splashTsx(width: number, height: number): string {
  const at = layout(width, height);
  const pair = (value: readonly number[]) => `[${value.join(", ")}]`;
  return `import {ColorRect, Group, Image, Scene, fadeIn, fadeOut} from "@prisx/prismatix-authoring-sdk";

// The engine logo on black. player.splashes plays animate, holds, then plays exit.
export default (
  <Scene name="Splash" width={${width}} height={${height}}>
    <Group name="SplashRoot" fill>
      <ColorRect name="Backdrop" fill color="#000000FF" />
      <Group name="Logo" fill animate={fadeIn(600, {ease: "linear"})} exit={fadeOut(700, {ease: "linear"})}>
        <Image name="LogoImage" position={${pair(at.logo.position)}} size={${pair(at.logo.size)}}
          path="${splashLogo.path}" scaleMode="Fit" />
      </Group>
    </Group>
  </Scene>
);
`;
}
