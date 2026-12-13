// A screen of buttons: Bump runs the extension's Action, Close closes it.
import {Button, Group, Scene, Text, actions} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="DemoPanel" width={1280} height={720}>
    <Group name="PanelRoot" fill style={{background: "#05070AF0"}}>
      <Text name="Count" position={[96, 80]} size={[400, 60]} fontSize={40} bind={{text: "ext.demo.count"}} />
      <Button name="Bump" position={[96, 200]} size={[240, 64]} fontSize={28} text="Bump" action={{id: "demo.bump"}} />
      <Button name="Close" position={[96, 320]} size={[240, 64]} fontSize={28} text="Close" action={actions.screen.close} />
    </Group>
  </Scene>
);
