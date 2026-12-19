// The screen the test previews: two numbers and two conditions on them.
import {Group, Scene, Text} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="ShopValues" width={1280} height={720}>
    <Group name="ShopRoot" fill>
      <Text name="Coins" position={[40, 40]} size={[200, 40]} fontSize={24} bind={{text: "vars.coins.text"}} />
      <Text name="Price" position={[40, 90]} size={[200, 40]} fontSize={24} bind={{text: "vars.price.text"}} />
      <Text name="Affordable" position={[40, 140]} size={[200, 40]} fontSize={24} text="Affordable"
        visibleWhen="vars.coins >= vars.price" />
      <Text name="HasCoins" position={[40, 190]} size={[200, 40]} fontSize={24} text="Has coins"
        visibleWhen="vars.coins > 0" />
    </Group>
  </Scene>
);
