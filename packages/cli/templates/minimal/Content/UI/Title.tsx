import {Button, ColorRect, Group, Image, Scene, Text, actions} from "@prisx/prismatix-authoring-sdk";

// The title screen. Positions are fractions of the game resolution and sizes
// scale with it, so the layout holds at 1280x720, 1920x1080 or anything else.
// `font="|b"` draws the language's font in its bold; plain text uses its regular.
const width = {{WIDTH}};
const height = {{HEIGHT}};
const title = "{{PROJECT_NAME}}";
const x = (fraction: number) => Math.round(fraction * width);
const y = (fraction: number) => Math.round(fraction * height);
const px = (value: number) => Math.round(value * Math.min(width / 1280, height / 720));

// Each label follows the player's language: it shows the Player's own words
// for it (stockText.*), or the project's locale string ui.<key> when there is
// one; the text written here is shown only until those load.
const menu = [
  {name: "Start", label: "{{TITLE_START}}", key: "title.start", action: actions.game.start},
  {name: "Continue", label: "{{TITLE_CONTINUE}}", key: "title.continue", action: actions.game.continue},
  {name: "Load", label: "{{TITLE_LOAD}}", key: "title.load", action: actions.screen.load},
  {name: "Settings", label: "{{TITLE_SETTINGS}}", key: "title.settings", action: actions.screen.settings},
  {name: "Quit", label: "{{TITLE_QUIT}}", key: "title.quit", action: actions.app.quit},
];

export default (
  <Scene name={`${title} Title`} width={width} height={height}>
    <Group name="TitleRoot" fill accessibilityRole="window" accessibilityLabel={title}>
      <Image name="Backdrop" path="Assets/Backgrounds/street.jpg" fill scaleMode="Fill" />
      {/* Darkens the left third, where the title and menu sit. */}
      <ColorRect name="Scrim" fill color="#000000B3"
        style={{gradient: ["#000000B3", "#00000000", "horizontal"]}} />
      <Text name="Title" text={title} position={[x(0.075), y(0.33)]}
        size={[x(0.8), px(70)]} fontSize={px(48)} font="|b"
        appearance={{textColor: "#FFFFFFF2"}} accessibilityRole="heading" />
      {menu.map((entry, index) =>
        <Button name={entry.name} text={entry.label} bind={{text: `stockText.${entry.key}`}} action={entry.action}
          position={[x(0.075) - px(8), y(0.33) + px(100 + index * 44)]}
          size={[px(220), px(36)]} fontSize={px(18)} font="|b" horizontalAlignment="Left"
          style={{background: "#00000000", hoverBackground: "#FFFFFF14", radius: px(3),
            color: "#FFFFFFA6", hoverTextColor: "#FFFFFFFF"}}
          accessibilityFocusOrder={index + 1} />)}
      <Text name="Credit" text="Made with PrismatiX"
        position={[x(0.075), height - px(44)]} size={[px(400), px(20)]}
        fontSize={px(12)} appearance={{textColor: "#FFFFFF66"}} />
      {/* The licences the game ships (its Notices folder), where players look for them. */}
      <Button name="Licenses" text="{{TITLE_LICENSES}}" bind={{text: "stockText.licenses.title"}}
        action={actions.screen.licenses}
        position={[width - px(224), height - px(52)]} size={[px(200), px(32)]} fontSize={px(15)}
        horizontalAlignment="Right"
        style={{background: "#00000000", hoverBackground: "#FFFFFF14", radius: px(3),
          color: "#FFFFFFA6", hoverTextColor: "#FFFFFFFF"}}
        accessibilityFocusOrder={menu.length + 1} />
    </Group>
  </Scene>
);
