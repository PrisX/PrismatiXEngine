import {ColorRect, Group, Image, Scene, fadeIn, fadeOut} from "@prisx/prismatix-authoring-sdk";
// The Starter's first splash, kept as the fixture the typed animation API is checked against.

// The engine logo on black. player.splashes plays animate, holds, then plays exit.
export default (
  <Scene name="Splash" width={1920} height={1080}>
    <Group name="SplashRoot" fill>
      <ColorRect name="Backdrop" fill color="#000000FF" />
      <Group name="Logo" fill animate={fadeIn(600, {ease: "linear"})} exit={fadeOut(700, {ease: "linear"})}>
        <Image name="LogoImage" position={[448, 380]} size={[1024, 320]}
          path="Content/UI/PrismatiX/PrismatiXEngine_Logo.png" scaleMode="Fit" />
      </Group>
    </Group>
  </Scene>
);
