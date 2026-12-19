// The project's own control in the stock HUD's top right corner (slot
// hud.corner): the extension's count, bound to its data.
import {Scene, Text} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="CornerSlot" width={1280} height={720}>
    <Text name="CornerCount" size={[120, 40]} fontSize={20} bind={{text: "ext.demo.count"}} />
  </Scene>
);
