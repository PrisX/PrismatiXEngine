// The phone screen (route "phone", a story overlay: the Story runs beneath
// it). A phone in the middle of the screen with a chat app: the status bar,
// the thread's name, its messages (incoming on the left, sent on the right
// with the read mark and time), the typing indicator, and at the bottom the
// composer or, at a choice, the replies. Narration is shown beside the
// phone. The extension publishes everything under ext.phone.*; the reply
// buttons run its Action phone.answer. Every control that is not a button
// lets clicks through, so a click anywhere else advances the Story. A
// project replaces the screen by naming its own "phone" in uiEntryPoints.
import {Button, Group, ItemsPlaced, RichTextLabel, Scene, Text} from "@prisx/prismatix-authoring-sdk";

const ink = "#F2F4F7FF";
const muted = "#FFFFFF80";
const blue = "#3A73E8FF";

export default (
  <Scene name="Phone" width={1920} height={1080}>
    <Group name="PhoneRoot" fill mouseFilter="Ignore" style={{background: "#05070A8C"}}
      accessibilityLabel="Phone" accessibilityRole="dialog">

      {/* Narration and anyone not in the thread: beside the phone. */}
      <Group name="CaptionPanel" position={[96, 790]} size={[560, 210]} mouseFilter="Ignore"
        bind={{visible: "ext.phone.hasCaption"}}
        style={{background: "#05070AD9", gradient: ["#05070AD9", "#05070A00", "horizontal"]}}>
        <Group name="CaptionEdge" position={[0, 16]} size={[4, 178]} mouseFilter="Ignore" style={{background: "#FFFFFFD9"}} />
        <Text name="CaptionName" position={[28, 14]} size={[500, 36]} fontSize={26} bold letterSpacing={2}
          bind={{text: "ext.phone.captionName", visible: "ext.phone.hasCaptionName"}} style={{color: "#E9CF94FF"}}
          mouseFilter="Ignore" />
        <RichTextLabel name="CaptionUnderName" position={[28, 56]} size={[510, 146]} fontSize={28} lineHeight={1.5} wrap
          bind={{text: "ext.phone.caption", visible: "ext.phone.hasCaptionName"}} style={{color: ink}} mouseFilter="Ignore" />
        <RichTextLabel name="Caption" position={[28, 24]} size={[510, 176]} fontSize={28} lineHeight={1.5} wrap
          bind={{text: "ext.phone.caption", visible: "ext.phone.captionOnly"}} style={{color: ink}} mouseFilter="Ignore" />
      </Group>

      {/* The phone. */}
      <Group name="PhoneBody" position={[700, 24]} size={[520, 1032]} mouseFilter="Ignore"
        style={{background: "#0A0D12FF", radius: 64, border: [2, "#FFFFFF33"],
          shadow: {color: "#000000B3", blur: 40, y: 14}}} />
      <Group name="PhoneScreen" position={[714, 38]} size={[492, 1004]} mouseFilter="Ignore"
        style={{background: "#11161DFF", radius: 50}}>
        {/* Status bar. */}
        <Text name="Clock" position={[36, 9]} size={[120, 30]} fontSize={20} bold bind={{text: "ext.phone.clock"}}
          style={{color: "#FFFFFFE6"}} mouseFilter="Ignore" />
        <Group name="Island" position={[192, 11]} size={[108, 30]} mouseFilter="Ignore"
          style={{background: "#000000FF", radius: 15}} />
        <Group name="Signal1" position={[384, 27]} size={[5, 7]} mouseFilter="Ignore" style={{background: "#FFFFFFE6", radius: 1}} />
        <Group name="Signal2" position={[391, 23]} size={[5, 11]} mouseFilter="Ignore" style={{background: "#FFFFFFE6", radius: 1}} />
        <Group name="Signal3" position={[398, 19]} size={[5, 15]} mouseFilter="Ignore" style={{background: "#FFFFFFE6", radius: 1}} />
        <Group name="Battery" position={[414, 18]} size={[34, 17]} mouseFilter="Ignore"
          style={{background: "#00000000", radius: 4, border: [2, "#FFFFFFB3"]}}>
          <Group name="BatteryLevel" position={[3, 3]} size={[22, 11]} mouseFilter="Ignore" style={{background: "#FFFFFFE6", radius: 2}} />
        </Group>

        {/* The thread's header. */}
        <Text name="Back" position={[12, 54]} size={[40, 70]} fontSize={46} text="‹" verticalAlignment="Center"
          style={{color: "#5AA2FFFF"}} mouseFilter="Ignore" />
        <Group name="Avatar" position={[54, 62]} size={[54, 54]} mouseFilter="Ignore"
          style={{background: "#34465EFF", radius: 27, border: [2, "#5AA2FF66"]}}>
          <Text name="AvatarInitial" fill fontSize={24} bold horizontalAlignment="Center" verticalAlignment="Center"
            bind={{text: "ext.phone.initial"}} style={{color: "#FFFFFFF2"}} mouseFilter="Ignore" />
        </Group>
        <Text name="ThreadName" position={[122, 60]} size={[320, 34]} fontSize={26} bold
          bind={{text: "ext.phone.name"}} style={{color: ink}} mouseFilter="Ignore" />
        <Text name="ThreadStatus" position={[122, 94]} size={[320, 26]} fontSize={19}
          bind={{text: "ext.phone.status"}} style={{color: "#7FD49AFF"}} mouseFilter="Ignore" />
        <Group name="HeaderRule" position={[0, 132]} size={[492, 1]} mouseFilter="Ignore" style={{background: "#FFFFFF17"}} />

        {/* Messages: the extension lays them out (newest at the bottom). */}
        <ItemsPlaced name="Messages" position={[0, 0]} size={[492, 1004]} mouseFilter="Ignore"
          items={{path: "ext.phone.messages", key: "key", placement: "rect"}}>
          <Group name="MessageTemplate" size={[240, 58]} mouseFilter="Ignore">
            <Group name="BubbleIn" fill mouseFilter="Ignore" bind={{visible: "item.incoming"}}
              style={{background: "#262E39FF", radius: 22}} />
            <Group name="BubbleOut" fill mouseFilter="Ignore" bind={{visible: "item.outgoing"}}
              style={{background: "#4D8DF7FF", gradient: ["#4D8DF7FF", blue], radius: 22}} />
            <RichTextLabel name="MessageText" position={[18, 11]} size={[420, 700]} fontSize={25} lineHeight={1.4}
              bind={{text: "item.text"}} style={{color: ink}} mouseFilter="Ignore" />
            <Text name="Sender" anchor="top-left" position={[6, -31]} size={[300, 28]} fontSize={19}
              bind={{text: "item.sender", visible: "item.showSender"}} style={{color: "#FFFFFF99"}} mouseFilter="Ignore" />
            <Text name="TimeIn" anchor="bottom-right" position={[8, -25]} size={[80, 24]} fontSize={17}
              bind={{text: "item.time", visible: "item.incoming"}} style={{color: "#FFFFFF6B"}} mouseFilter="Ignore" />
            <Text name="ReadMark" anchor="bottom-left" position={[-88, -47]} size={[80, 24]} fontSize={17}
              horizontalAlignment="Right" bind={{text: "item.readMark", visible: "item.outgoing"}}
              style={{color: "#FFFFFF6B"}} mouseFilter="Ignore" />
            <Text name="TimeOut" anchor="bottom-left" position={[-88, -25]} size={[80, 24]} fontSize={17}
              horizontalAlignment="Right" bind={{text: "item.time", visible: "item.outgoing"}}
              style={{color: "#FFFFFF6B"}} mouseFilter="Ignore" />
          </Group>
        </ItemsPlaced>

        {/* The typing indicator: the contact's line still appearing. */}
        <ItemsPlaced name="Typing" position={[0, 0]} size={[492, 1004]} mouseFilter="Ignore"
          items={{path: "ext.phone.typing", key: "key", placement: "rect"}}>
          <Group name="TypingTemplate" size={[100, 56]} mouseFilter="Ignore" style={{background: "#262E39FF", radius: 22}}>
            {/* Markup, so the pack's [phone-typing] tag pulses the dots. */}
            <RichTextLabel name="Dots" fill fontSize={18} horizontalAlignment="Center" verticalAlignment="Center"
              wrap={false} bind={{markup: "item.dots"}} style={{color: "#FFFFFFB3"}} mouseFilter="Ignore" />
          </Group>
        </ItemsPlaced>

        {/* The composer, or the replies at a choice. */}
        <Group name="Composer" position={[16, 924]} size={[460, 62]} mouseFilter="Ignore"
          bind={{visible: "ext.phone.noReplies"}}
          style={{background: "#1B222BFF", radius: 31, border: [1, "#FFFFFF1F"]}}>
          <Text name="ComposerHint" position={[26, 0]} size={[330, 62]} fontSize={21} verticalAlignment="Center"
            bind={{text: "ext.phone.composer"}} style={{color: "#FFFFFF59"}} mouseFilter="Ignore" />
          <Group name="Send" position={[406, 8]} size={[46, 46]} mouseFilter="Ignore" style={{background: blue, radius: 23}}>
            <Text name="SendGlyph" fill fontSize={20} text="↑" bold horizontalAlignment="Center" verticalAlignment="Center"
              style={{color: "#FFFFFFFF"}} mouseFilter="Ignore" />
          </Group>
        </Group>
        <Group name="ReplyShade" position={[0, 600]} size={[492, 404]} mouseFilter="Ignore"
          bind={{visible: "ext.phone.hasReplies"}}
          style={{background: "#11161D00", gradient: ["#11161D00", "#11161DF2"], radius: 50}} />
        <ItemsPlaced name="ReplyHeading" position={[0, 0]} size={[492, 1004]} mouseFilter="Ignore"
          items={{path: "ext.phone.replyHeadingItems", key: "key", placement: "rect"}}>
          <Group name="ReplyHeadingTemplate" size={[460, 28]} mouseFilter="Ignore">
            <Text name="ReplyHeadingText" fill fontSize={18} letterSpacing={2} horizontalAlignment="Center"
              bind={{text: "item.text"}} style={{color: "#FFFFFF99"}} mouseFilter="Ignore" />
          </Group>
        </ItemsPlaced>
        <ItemsPlaced name="Replies" position={[0, 0]} size={[492, 1004]}
          items={{path: "ext.phone.replies", key: "key", placement: "rect"}}>
          <Group name="ReplyTemplate" size={[460, 60]}>
            <Button name="Reply" fill bind={{text: "item.text", enabled: "item.enabled"}}
              action={{id: "phone.answer", arguments: {index: "$key"}}} focusMode="All"
              fontSize={23} horizontalAlignment="Center" contentPadding={[24, 0, 24, 0]}
              style={{background: "#1E2A3AFF", color: "#DCEBFFFF", hoverBackground: "#2B3D55FF",
                hoverTextColor: "#FFFFFFFF", pressedBackground: "#3A73E8FF", radius: 30,
                border: [2, "#5AA2FFB3"], hoverBorderColor: "#8CC0FFFF",
                disabledBackground: "#161C24FF", disabledTextColor: "#FFFFFF59", disabledOpacity: 1,
                focus: "#FFFFFFE6"}} />
          </Group>
        </ItemsPlaced>
        <Group name="HomeBar" position={[176, 990]} size={[140, 5]} mouseFilter="Ignore"
          style={{background: "#FFFFFF59", radius: 3}} />
      </Group>
    </Group>
  </Scene>
);
