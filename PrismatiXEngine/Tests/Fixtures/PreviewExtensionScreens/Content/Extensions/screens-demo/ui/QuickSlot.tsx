// The extension's control in the stock HUD's quick menu (slot
// hud.quick-menu): a button that runs its Action and shows the count.
import {Button, Scene} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="DemoQuickSlot" width={1280} height={720}>
    <Button name="SlotBump" size={[70, 32]} fontSize={14} text="Bump" action={{id: "demo.bump"}}
      accessibilityLabel="Bump the count" />
  </Scene>
);
