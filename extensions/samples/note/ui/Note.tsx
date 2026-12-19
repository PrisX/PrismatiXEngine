// The note screen (route "note"): the text the command was given and a
// button that closes it.
import {Button, Group, Scene, Text, actions} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="Note" width={1920} height={1080}>
    <Group name="NoteShade" fill style={{background: "#05070A99"}}>
      <Group name="NotePaper" position={[560, 300]} size={[800, 480]}
        style={{background: "#F4EEDCFF", radius: 12, shadow: {color: "#00000080", blur: 16, y: 4}}}>
        <Text name="NoteText" position={[56, 56]} size={[688, 280]} fontSize={36} wrap
          bind={{text: "ext.note.text"}} style={{color: "#2B2620FF"}} />
        <Button name="Close" position={[576, 384]} size={[168, 56]} fontSize={26}
          bind={{text: "ext.note.closeText"}} action={actions.screen.close} focusMode="All"
          style={{background: "#2B2620FF", color: "#F4EEDCFF", hoverBackground: "#463E34FF", radius: 8,
            focus: "#2B2620FF"}} />
      </Group>
    </Group>
  </Scene>
);
