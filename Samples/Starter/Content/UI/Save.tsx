import {Button, Control, Group, RichTextLabel, Scene, Text} from "@prisx/prismatix-authoring-sdk";

// Ejected from the stock Player's built-in "save" screen (designed at
// 1280x720, scaled to this project). The Player finds controls by
// name (e.g. Dialogue, Slots) and fills the bound UI data, so keep those names
// and bindings when you restyle it; `prismatix validate` checks them.
const width = 1920;
const height = 1080;
const sx = (value: number) => value * width / 1280;
const sy = (value: number) => value * height / 720;
const sf = (value: number) => Math.sign(value) *
  Math.max(1, Math.round(Math.abs(value) * Math.min(width / 1280, height / 720)));

export default (
  <Scene name="PrismatiX Builtin Save" width={width} height={height}>
    <Group name="SaveRoot"
      position={[sx(0), sy(0)]}
      size={[sx(1280), sy(720)]}
      layout={{"mode":"free","anchorX":0,"anchorY":0,"anchorRight":1,"anchorBottom":1,"pivotX":0,"pivotY":0,"margin":0,"alignment":"fill","sizeRule":"fill"}}
      appearance={{backgroundColor: "#06060AE6", gradientColor: "#0A0A10F7"}}
      accessibilityLabel="Save"
      accessibilityRole="dialog"
      accessibilityFocusOrder={1}>
      <Text name="ScreenHeading"
        position={[sx(64), sy(34)]}
        size={[sx(640), sy(44)]}
        text="Save"
        appearance={{textColor: "#FFFFFFEB"}}
        accessibilityRole="heading"
        accessibilityFocusOrder={2}
        fontSize={sf(30)}
        runtimeProperties={{fontPath: "|b"}}
        bind={{"text": "stockText.save.title"}} />
      <Group name="HeadingRule"
        position={[sx(64), sy(90)]}
        size={[sx(1152), sy(1)]}
        appearance={{backgroundColor: "#FFFFFF24"}}
        accessibilityRole="group"
        accessibilityFocusOrder={3} />
      <Control name="Slots"
        kind="grid"
        runtimeType="GridView"
        position={[sx(64), sy(108)]}
        size={[sx(1152), sy(540)]}
        accessibilityLabel="Save entries"
        accessibilityRole="list"
        accessibilityFocusOrder={4}
        runtimeProperties={{columns: 3, itemExtent: {type: "vec2", x: sx(376), y: sy(100)}, gap: {type: "vec2", x: sx(12), y: sy(10)}}} />
      <Button name="Close"
        position={[sx(1136), sy(662)]}
        size={[sx(80), sy(34)]}
        text="Back"
        appearance={{textColor: "#FFFFFF99", hoverBackgroundColor: "#FFFFFF14", focusColor: "#FFFFFFCC", cornerRadius: sf(3), hoverTextColor: "#FFFFFFFF", pressedBackgroundColor: "#FFFFFF29", pressedTextColor: "#FFFFFFD9"}}
        action="overlay.close"
        accessibilityRole="button"
        accessibilityFocusOrder={5}
        focusMode="All"
        fontSize={sf(16)}
        runtimeProperties={{fontPath: "|b"}}
        bind={{"text": "stockText.back"}} />
      <Button name="DeleteMode"
        position={[sx(64), sy(662)]}
        size={[sx(80), sy(34)]}
        text="Delete"
        appearance={{textColor: "#FFFFFF99", hoverBackgroundColor: "#FFFFFF14", focusColor: "#FFFFFFCC", cornerRadius: sf(3), hoverTextColor: "#FFFFFFFF", pressedBackgroundColor: "#FFFFFF29", pressedTextColor: "#FFFFFFD9"}}
        action="saveLoad.deleteMode"
        accessibilityRole="button"
        accessibilityFocusOrder={6}
        focusMode="All"
        fontSize={sf(16)}
        runtimeProperties={{fontPath: "|b"}}
        bind={{"text": "stockText.save.delete"}} />
      <Group name="DeleteModeOn"
        visible={false}
        position={[sx(88), sy(694)]}
        size={[sx(32), sy(2)]}
        appearance={{backgroundColor: "#E5484DFF"}}
        accessibilityRole="group"
        accessibilityFocusOrder={7}
        bind={{"visible": "saveLoad.deleteMode"}} />
      <Text name="DeleteHint"
        visible={false}
        position={[sx(160), sy(662)]}
        size={[sx(700), sy(34)]}
        text="Choose a save to delete"
        appearance={{textColor: "#FF8A8EFF"}}
        accessibilityRole="status"
        accessibilityFocusOrder={8}
        fontSize={sf(15)}
        runtimeProperties={{verticalAlignment: "Center"}}
        bind={{"text": "stockText.save.deleteHint", "visible": "saveLoad.deleteMode"}} />
      <Group name="SlotConfirm"
        visible={false}
        position={[sx(0), sy(0)]}
        size={[sx(1280), sy(720)]}
        appearance={{backgroundColor: "#000000A6"}}
        accessibilityLabel="Confirm"
        accessibilityRole="dialog"
        accessibilityFocusOrder={9}
        modalCapture
        showTransition={{seconds: 0.15}}
        bind={{"visible": "saveLoad.confirm.visible"}}>
        <Group name="SlotConfirmCard"
          position={[sx(400), sy(276)]}
          size={[sx(480), sy(168)]}
          appearance={{backgroundColor: "#15151BF7", cornerRadius: sf(10), borderWidth: sf(1), borderColor: "#FFFFFF24", shadowColor: "#000000B3", shadowBlur: sf(48), shadowOffsetY: sf(16)}}
          accessibilityRole="group"
          accessibilityFocusOrder={10}
          showTransition={{seconds: 0.2, offset: {y: sf(8)}, ease: "cubic", scale: 0.98}}>
          <RichTextLabel name="SlotConfirmOverwrite"
            visible={false}
            position={[sx(32), sy(28)]}
            size={[sx(416), sy(60)]}
            text="Save over this save?"
            appearance={{textColor: "#FFFFFFEB"}}
            accessibilityRole="text"
            accessibilityFocusOrder={11}
            fontSize={sf(19)}
            wrap
            bind={{"text": "stockText.save.overwriteAsk", "visible": "saveLoad.confirm.overwrite"}} />
          <RichTextLabel name="SlotConfirmDeleteAsk"
            visible={false}
            position={[sx(32), sy(28)]}
            size={[sx(416), sy(60)]}
            text="Delete this save? This cannot be undone."
            appearance={{textColor: "#FFFFFFEB"}}
            accessibilityRole="text"
            accessibilityFocusOrder={12}
            fontSize={sf(19)}
            wrap
            bind={{"text": "stockText.save.deleteAsk", "visible": "saveLoad.confirm.delete"}} />
          <Button name="SlotConfirmCancel"
            position={[sx(212), sy(104)]}
            size={[sx(116), sy(40)]}
            text="Cancel"
            appearance={{textColor: "#FFFFFF99", hoverBackgroundColor: "#FFFFFF14", focusColor: "#FFFFFFCC", cornerRadius: sf(3), hoverTextColor: "#FFFFFFFF", pressedBackgroundColor: "#FFFFFF29", pressedTextColor: "#FFFFFFD9"}}
            action="saveLoad.confirm.cancel"
            accessibilityRole="button"
            accessibilityFocusOrder={13}
            focusMode="All"
            fontSize={sf(16)}
            runtimeProperties={{fontPath: "|b"}}
            bind={{"text": "stockText.input.cancel"}} />
          <Button name="SlotConfirmAccept"
            visible={false}
            position={[sx(340), sy(104)]}
            size={[sx(116), sy(40)]}
            text="Save over"
            appearance={{backgroundColor: "#FFFFFFE6", textColor: "#0C0C0EFF", hoverBackgroundColor: "#FFFFFFFF", focusColor: "#FFFFFF80", cornerRadius: sf(6), hoverTextColor: "#000000FF", pressedBackgroundColor: "#FFFFFFB3", pressedTextColor: "#000000FF"}}
            action="saveLoad.confirm.accept"
            accessibilityRole="button"
            accessibilityFocusOrder={14}
            focusMode="All"
            fontSize={sf(16)}
            runtimeProperties={{fontPath: "|b"}}
            bind={{"text": "stockText.save.overwrite", "visible": "saveLoad.confirm.overwrite"}} />
          <Button name="SlotConfirmDelete"
            visible={false}
            position={[sx(340), sy(104)]}
            size={[sx(116), sy(40)]}
            text="Delete"
            appearance={{backgroundColor: "#D93F45FF", hoverBackgroundColor: "#E5484DFF", focusColor: "#FFFFFFCC", cornerRadius: sf(6), hoverTextColor: "#FFFFFFFF", pressedBackgroundColor: "#B8353AFF", pressedTextColor: "#FFFFFFE6"}}
            action="saveLoad.confirm.accept"
            accessibilityRole="button"
            accessibilityFocusOrder={15}
            focusMode="All"
            fontSize={sf(16)}
            runtimeProperties={{fontPath: "|b"}}
            bind={{"text": "stockText.save.delete", "visible": "saveLoad.confirm.delete"}} />
        </Group>
      </Group>
    </Group>
  </Scene>
);
