import {ColorRect, Group, Image, Scene, fade, fadeOut, tween} from "@prisx/prismatix-authoring-sdk";

// The engine logo on black, timed to the chime player.splashes plays
// 0.5 s in (its strikes sound at 500 ms and 620 ms).
// player.splashes plays animate, holds, then plays exit. With reduced motion
// it shows the screen as written, so what only animates is written unseen
// (opacity={0}) and the logo still. See docs/ui-reference.md.
export default (
  <Scene name="Splash" width={1920} height={1080}>
    <Group name="SplashRoot" fill>
      <ColorRect name="Backdrop" fill color="#000000FF" />
      <Group name="Mark" fill exit={fadeOut(600, {ease: "easeIn"})}>
        {/* A line of light draws out from the centre and, on the first strike, spreads and fades. */}
        <Group name="LineOpen" fill animate={tween({opacity: 1, scale: [1, 1]}, {opacity: 0, scale: [1.3, 1]},
          {delay: 500, duration: 450, ease: "easeOut"})}>
          <ColorRect name="Line" position={[448, 712]} size={[1024, 2]} color="#FFFFFFE6" style={{opacity: 0}}
            animate={tween({opacity: 0, scale: [0.02, 1]}, {opacity: 1, scale: [1, 1]},
              {duration: 500, ease: "easeInOut"})} />
        </Group>
        {/* On the first strike the logo rises from the line; it drifts closer until the end. */}
        <Group name="Drift" fill animate={tween({scale: 1}, {scale: 1.025}, {duration: 3000, ease: "linear"})}>
          <Image name="Logo" position={[448, 380]} size={[1024, 320]}
            path="Content/UI/PrismatiX/PrismatiXEngine_Logo.png" scaleMode="Fit"
            animate={tween({opacity: 0, offset: [0, 18]}, {opacity: 1, offset: [0, 0]},
              {delay: 500, duration: 700, ease: "easeOut"})} />
          {/* On the second strike a faint copy swells away from the logo. */}
          <Group name="EchoGate" fill animate={fade({from: 0, to: 1, delay: 620, duration: 16, ease: "step"})}>
            <Image name="Echo" position={[448, 380]} size={[1024, 320]}
              path="Content/UI/PrismatiX/PrismatiXEngine_Logo.png" scaleMode="Fit" opacity={0}
              animate={tween({opacity: 0.35, scale: 1}, {opacity: 0, scale: 1.05},
                {delay: 620, duration: 600, ease: "easeOut"})} />
          </Group>
        </Group>
      </Group>
    </Group>
  </Scene>
);
