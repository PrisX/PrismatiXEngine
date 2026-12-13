// A story overlay: nothing on it takes a click, so a click reaches the Story.
import {Group, Scene, Text} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="DemoOverlay" width={1280} height={720}>
    <Group name="OverlayRoot" fill mouseFilter="Ignore" style={{background: "#05070A8C"}}>
      <Text name="OverlayTitle" position={[880, 40]} size={[360, 48]} fontSize={28} text="Overlay" mouseFilter="Ignore" />
    </Group>
  </Scene>
);
