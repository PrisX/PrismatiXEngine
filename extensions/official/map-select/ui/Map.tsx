// The map screen (route "map"). The extension publishes everything it shows
// under ext.map.*: the picture, the title, a hint, the places (ext.map.spots,
// placed where the map puts them, in this screen's pixels) and the options
// no place names (ext.map.others). Picking a place is picking that option of
// the Story's choice (choice.select). A project replaces this screen by
// naming its own "map" in uiEntryPoints.
import {Button, Group, Image, ItemsPlaced, Scene, Text, actions} from "@prisx/prismatix-authoring-sdk";

const plate = "#0B0F16C7";
const edge = "#FFFFFFD9";

export default (
  <Scene name="MapSelect" width={1920} height={1080}>
    <Group name="MapRoot" fill style={{background: "#05070AFF"}}>
      <Image name="MapPicture" fill scaleMode="Fill" bind={{path: "ext.map.picture"}} mouseFilter="Ignore" />
      {/* A soft dark band at the top keeps the title legible on any map. */}
      <Group name="TopShade" position={[0, 0]} size={[1920, 220]} fill={false}
        style={{background: "#05070AB3", gradient: ["#05070AB3", "#05070A00"]}} mouseFilter="Ignore" />
      <ItemsPlaced name="Spots" fill
        items={{path: "ext.map.spots", key: "key", placement: "rect"}}>
        <Group name="SpotTemplate" size={[240, 160]}>
          <Button name="Spot" fill bind={{text: "item.text", enabled: "item.enabled"}}
            action={actions.choice.select("$key")} focusMode="All"
            fontSize={30} verticalAlignment="Bottom" contentPadding={[0, 0, 0, 14]}
            style={{background: "#00000000", color: "#FFFFFF00", hoverBackground: "#0B0F1699",
              hoverTextColor: "#FFFFFFFF", pressedBackground: "#0B0F16CC", pressedTextColor: "#FFFFFFE6",
              radius: 10, border: [2, "#FFFFFF00"], hoverBorderColor: "#FFFFFFD9",
              disabledBackground: "#05070A80", disabledTextColor: "#FFFFFF8C", disabledOpacity: 1,
              focus: "#FFFFFFE6"}} />
          {/* The place marker: a ring with a dot, at the place's centre. */}
          <Group name="Marker" anchor="center" position={[-14, -14]} size={[28, 28]} mouseFilter="Ignore"
            style={{background: "#0B0F16A6", radius: 14, border: [2, "#FFFFFFE6"],
              shadow: {color: "#00000080", blur: 8, y: 2}}} bind={{visible: "item.enabled"}}>
            <Group name="MarkerDot" position={[9, 9]} size={[10, 10]} style={{background: "#FFFFFFF2", radius: 5}} />
          </Group>
          {/* A place the Story has not opened yet: its name and why, always shown. */}
          <Group name="Locked" anchor="bottom" position={[-130, -64]} size={[260, 56]} mouseFilter="Ignore"
            bind={{visible: "item.disabled"}}
            style={{background: "#05070AB8", radius: 8, border: [1, "#FFFFFF33"]}}>
            <Text name="LockedName" fill bind={{text: "item.text"}} fontSize={24} horizontalAlignment="Center"
              verticalAlignment="Top" position={[0, 4]} style={{color: "#FFFFFFB3"}} />
            <Text name="LockedReason" bind={{text: "item.reason"}} fontSize={18} horizontalAlignment="Center"
              position={[0, 30]} size={[260, 22]} style={{color: "#FFFFFF8C"}} />
          </Group>
        </Group>
      </ItemsPlaced>
      {/* Options the map has no place for, in a row along the bottom over a soft shade. */}
      <Group name="OthersShade" anchor="bottom" position={[-960, -160]} size={[1920, 160]} mouseFilter="Ignore"
        bind={{visible: "ext.map.hasOthers"}} style={{background: "#05070A00", gradient: ["#05070A00", "#05070ACC"]}} />
      <ItemsPlaced name="OtherList" fill items={{path: "ext.map.others", key: "key", placement: "rect"}}>
        <Group name="OtherTemplate" size={[360, 56]}>
          <Button name="Other" fill bind={{text: "item.text", enabled: "item.enabled"}}
            action={actions.choice.select("$key")} focusMode="All" fontSize={26}
            style={{background: plate, color: "#FFFFFFEB", hoverBackground: "#1A2230E6",
              hoverTextColor: "#FFFFFFFF", radius: 6, border: [1, "#FFFFFF2E"], hoverBorderColor: "#FFFFFFB3",
              disabledOpacity: 0.5, focus: "#FFFFFFE6"}} />
        </Group>
      </ItemsPlaced>
      {/* The title plate, in the stock HUD's name plate style. */}
      <Group name="TitlePlate" position={[64, 56]} size={[640, 96]} mouseFilter="Ignore">
        <Group name="TitleWash" position={[0, 0]} size={[640, 96]}
          style={{background: plate, gradient: [plate, "#0B0F1600", "horizontal"]}} />
        <Group name="TitleEdge" position={[0, 12]} size={[4, 72]} style={{background: edge}} />
        <Text name="MapTitle" position={[32, 10]} size={[600, 44]} fontSize={34} letterSpacing={3}
          bold bind={{text: "ext.map.title"}} style={{color: "#FFFFFFF2"}}
          textShadow={{color: "#000000A6", y: 2, blur: 3}} />
        <Text name="MapHint" position={[32, 56]} size={[600, 30]} fontSize={21} letterSpacing={1}
          bind={{text: "ext.map.hint"}} style={{color: "#FFFFFFB8"}}
          textShadow={{color: "#00000099", y: 1, blur: 2}} />
      </Group>
    </Group>
  </Scene>
);
