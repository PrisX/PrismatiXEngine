// The TIPS screen (route "tips"), in the stock screens' look: a dark page
// over the game, the heading top left over a hairline, and three columns:
// the categories, the category's entries (locked ones as ？？？, unread
// ones marked NEW) and the selected entry or character profile. The
// extension publishes everything under ext.tips.*; the buttons run its
// Actions (tips.category, tips.select, tips.page). A project replaces the
// screen by naming its own "tips" in uiEntryPoints.
import {Button, Group, Image, ItemsPlaced, RichTextLabel, Scene, Text, actions} from "@prisx/prismatix-authoring-sdk";

const text = "#FFFFFFEB";
const dim = "#FFFFFF8C";
const faint = "#FFFFFF24";
const accent = "#E9CF94FF";

export default (
  <Scene name="Tips" width={1920} height={1080}>
    <Group name="TipsRoot" fill style={{background: "#05070AF0"}} accessibilityLabel="TIPS" accessibilityRole="dialog">
      <Text name="Heading" position={[96, 52]} size={[600, 56]} fontSize={40} letterSpacing={8} bold
        bind={{text: "ext.tips.heading"}} style={{color: text}} accessibilityRole="heading" />
      <Group name="HeadingRule" position={[96, 124]} size={[1728, 1]} style={{background: faint}} />

      {/* Categories: a column of tabs, the open one marked by a bar. */}
      <ItemsPlaced name="Categories" position={[96, 160]} size={[330, 760]}
        items={{path: "ext.tips.categories", key: "key", placement: "rect"}}>
        <Group name="CategoryTemplate" size={[330, 64]}>
          <Group name="CategorySelected" fill bind={{visible: "item.selected"}} mouseFilter="Ignore"
            style={{background: "#FFFFFF12", gradient: ["#FFFFFF17", "#FFFFFF00", "horizontal"]}} />
          <Group name="CategoryBar" position={[0, 12]} size={[4, 40]} bind={{visible: "item.selected"}}
            mouseFilter="Ignore" style={{background: text}} />
          <Button name="Category" fill bind={{text: "item.text"}}
            action={{id: "tips.category", arguments: {id: "$key"}}} focusMode="All"
            fontSize={28} horizontalAlignment="Left" contentPadding={[28, 0, 0, 0]}
            style={{background: "#00000000", color: text, hoverBackground: "#FFFFFF0F", hoverTextColor: "#FFFFFFFF",
              pressedBackground: "#FFFFFF1F", border: [1, "#FFFFFF00"], hoverBorderColor: "#FFFFFF33",
              focus: "#FFFFFFCC"}} />
          <Text name="CategoryCount" position={[190, 0]} size={[104, 64]} fontSize={22} horizontalAlignment="Right"
            verticalAlignment="Center" template="{item.open} / {item.total}" style={{color: dim}} mouseFilter="Ignore" />
          <Group name="CategoryUnread" position={[306, 27]} size={[10, 10]} bind={{visible: "item.unread"}}
            mouseFilter="Ignore" style={{background: accent, radius: 5}} />
        </Group>
      </ItemsPlaced>
      <Group name="ColumnRule1" position={[456, 160]} size={[1, 760]} style={{background: faint}} />

      {/* The category's entries, a page at a time. */}
      <Text name="EmptyCategory" position={[488, 172]} size={[420, 120]} fontSize={24} wrap
        bind={{text: "ext.tips.emptyCategory"}} style={{color: dim}} mouseFilter="Ignore" />
      <ItemsPlaced name="Entries" position={[488, 160]} size={[420, 730]}
        items={{path: "ext.tips.entries", key: "key", placement: "rect"}}>
        <Group name="EntryTemplate" size={[420, 58]}>
          <Group name="EntrySelected" fill bind={{visible: "item.selected"}} mouseFilter="Ignore"
            style={{background: "#FFFFFF14", border: [1, "#FFFFFF2E"]}} />
          <Button name="Entry" fill bind={{text: "item.text", enabled: "item.enabled"}}
            action={{id: "tips.select", arguments: {id: "$key"}}} focusMode="All"
            fontSize={26} horizontalAlignment="Left" contentPadding={[20, 0, 64, 0]}
            style={{background: "#00000000", color: text, hoverBackground: "#FFFFFF0F", hoverTextColor: "#FFFFFFFF",
              pressedBackground: "#FFFFFF1F", disabledTextColor: "#FFFFFF47", disabledOpacity: 1,
              border: [1, "#FFFFFF00"], hoverBorderColor: "#FFFFFF33", focus: "#FFFFFFCC"}} />
          <Text name="EntryNew" position={[330, 0]} size={[74, 58]} fontSize={19} letterSpacing={2} bold
            horizontalAlignment="Right" verticalAlignment="Center" bind={{visible: "item.unread"}}
            template="NEW" textKey="ext.tips.new" style={{color: accent}} mouseFilter="Ignore" />
        </Group>
      </ItemsPlaced>
      <Group name="Pager" position={[488, 900]} size={[420, 48]} bind={{visible: "ext.tips.hasPages"}}>
        <Button name="PagePrevious" position={[0, 0]} size={[64, 48]} text="◀" fontSize={22} focusMode="All"
          action={{id: "tips.page", arguments: {delta: -1}}}
          style={{background: "#00000000", color: dim, hoverBackground: "#FFFFFF14", hoverTextColor: text,
            radius: 3, border: [1, "#FFFFFF00"], focus: "#FFFFFFCC"}} />
        <Text name="PageText" position={[64, 0]} size={[292, 48]} fontSize={22} horizontalAlignment="Center"
          verticalAlignment="Center" template="{ext.tips.page} / {ext.tips.pages}" style={{color: dim}} />
        <Button name="PageNext" position={[356, 0]} size={[64, 48]} text="▶" fontSize={22} focusMode="All"
          action={{id: "tips.page", arguments: {delta: 1}}}
          style={{background: "#00000000", color: dim, hoverBackground: "#FFFFFF14", hoverTextColor: text,
            radius: 3, border: [1, "#FFFFFF00"], focus: "#FFFFFFCC"}} />
      </Group>
      <Group name="ColumnRule2" position={[940, 160]} size={[1, 760]} style={{background: faint}} />

      {/* Nothing picked yet. */}
      <Text name="EmptyText" position={[980, 172]} size={[844, 60]} fontSize={26}
        bind={{text: "ext.tips.emptyText"}} style={{color: dim}} mouseFilter="Ignore" />

      {/* The entry or profile: its category, its title over a hairline. */}
      <Group name="Detail" position={[980, 160]} size={[844, 800]} bind={{visible: "ext.tips.hasSelection"}}
        mouseFilter="Ignore">
        <Text name="DetailCategory" position={[0, 0]} size={[600, 30]} fontSize={22} letterSpacing={4}
          bind={{text: "ext.tips.categoryName"}} style={{color: accent}} />
        <Text name="DetailTitle" position={[0, 32]} size={[844, 64]} fontSize={46} bold letterSpacing={2}
          bind={{text: "ext.tips.title"}} style={{color: "#FFFFFFF5"}} accessibilityRole="heading" />

        {/* An entry: its text, beside its picture when it has one. */}
        <Group name="EntryDetail" position={[0, 0]} size={[844, 800]} bind={{visible: "ext.tips.isEntry"}}>
          <Group name="EntryRule" position={[0, 112]} size={[844, 1]} style={{background: faint}} />
          <RichTextLabel name="EntryBodyWide" position={[0, 140]} size={[844, 640]} fontSize={28} lineHeight={1.6}
            wrap bind={{text: "ext.tips.body", visible: "ext.tips.noPicture"}} style={{color: text}} />
          <RichTextLabel name="EntryBodyNarrow" position={[0, 140]} size={[400, 640]} fontSize={28} lineHeight={1.6}
            wrap bind={{text: "ext.tips.body", visible: "ext.tips.hasPicture"}} style={{color: text}} />
          <Group name="PictureFrame" position={[432, 146]} size={[412, 310]} bind={{visible: "ext.tips.hasPicture"}}
            style={{background: "#00000066", border: [1, "#FFFFFF33"]}}>
            <Image name="EntryPicture" position={[6, 6]} size={[400, 298]} scaleMode="Fill"
              bind={{path: "ext.tips.picture"}} />
          </Group>
        </Group>

        {/* A profile: the portrait on the right, the facts revealed so far. */}
        <Group name="ProfileDetail" position={[0, 0]} size={[844, 800]} bind={{visible: "ext.tips.isProfile"}}>
          <Image name="Portrait" position={[430, -40]} size={[440, 860]} scaleMode="Fit"
            bind={{path: "ext.tips.portrait", visible: "ext.tips.hasPortrait"}} />
          <Text name="ProfileCaption" position={[0, 100]} size={[480, 34]} fontSize={24}
            bind={{text: "ext.tips.caption"}} style={{color: dim}} />
          <Group name="ProfileRule" position={[0, 146]} size={[480, 1]} style={{background: faint}} />
          <ItemsPlaced name="Facts" position={[0, 172]} size={[480, 620]}
            items={{path: "ext.tips.facts", key: "key", placement: "rect"}}>
            <Group name="FactTemplate" size={[480, 74]}>
              <Text name="FactLabel" position={[0, 0]} size={[480, 30]} fontSize={22} letterSpacing={3}
                bind={{text: "item.label"}} style={{color: accent}} />
              <Text name="FactText" position={[0, 34]} size={[480, 400]} fontSize={26} wrap verticalAlignment="Top"
                bind={{text: "item.text", visible: "item.known"}} style={{color: text}} />
              <Text name="FactUnknown" position={[0, 34]} size={[480, 40]} fontSize={24}
                bind={{text: "item.text", visible: "item.unknown"}} style={{color: "#FFFFFF52"}} />
            </Group>
          </ItemsPlaced>
        </Group>
      </Group>

      <Group name="FooterRule" position={[96, 960]} size={[1728, 1]} style={{background: faint}} />
      <Button name="Close" position={[1680, 984]} size={[144, 52]} fontSize={24}
        bind={{text: "ext.tips.closeText"}} action={actions.screen.close} focusMode="All"
        style={{background: "#00000000", color: "#FFFFFF99", hoverBackground: "#FFFFFF14", hoverTextColor: "#FFFFFFFF",
          radius: 3, border: [1, "#FFFFFF00"], focus: "#FFFFFFCC"}} />
    </Group>
  </Scene>
);
