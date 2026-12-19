// The TIPS button in the stock HUD's quick menu (slot hud.quick-menu), in
// its words' style: shown once the Story has unlocked something to read.
// A game with a HUD of its own gets it where that screen names
// slot:quick-menu.
import {Button, Scene} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="TipsQuickMenu" width={1280} height={720}>
    <Button name="TipsOpen" size={[70, 32]} fontSize={14} font="|b" text="TIPS" textKey="ext.tips.button"
      action={{id: "tips.browse"}} focusMode="All" visibleWhen="ext.tips.unlockedCount > 0"
      accessibilityLabel="Open TIPS"
      style={{background: "#00000000", color: "#FFFFFFC7", hoverBackground: "#FFFFFF14", hoverTextColor: "#FFFFFFFF",
        pressedBackground: "#FFFFFF29", pressedTextColor: "#FFFFFFD9", radius: 3, focus: "#FFFFFFCC"}} />
  </Scene>
);
