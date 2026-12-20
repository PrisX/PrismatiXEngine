# UI reference

Screens are TSX files (`Content/UI/*.tsx`) built with
`@prisx/prismatix-authoring-sdk`. `prismatix eject ui <route>` copies a stock screen
to start from (see [Getting started](getting-started.md#add-characters-scenes-and-screens)).
The [examples](examples/jsx-ui-authoring.tsx) show a complete scene.

- [Player actions](#player-actions)
- [Controls and styling](#controls-and-styling)
- [Data the Player publishes](#data-the-player-publishes)
- [Settings and options](#settings-and-options)
- [Saving and loading](#saving-and-loading)
- [Sound settings](#sound-settings)
- [Language](#language)
- [Startup screens](#startup-screens)
- [Animation and behaviour](ui-animation.md) (its own page)
- [Game flow](#game-flow)
- [Input actions and key bindings](#input-actions-and-key-bindings)
- [Sprite lettering](#sprite-lettering)
- [Placed items](#placed-items)
- [Modal dialogs](#modal-dialogs)
- [Host Actions](#host-actions)
- [Custom render effects](#custom-render-effects)

## Player actions

Buttons run Player actions (`save.open`, `set.bgm.value`, ...). Build them with
the typed `actions` builders instead of spelling ids:

```tsx
import {actions} from "@prisx/prismatix-authoring-sdk";

<TextureButton name="Save" skin="ui/save" action={actions.screen.save} />
<TextureButton name="Extras" skin="ui/extra" action={actions.screen.open("chapter3")} />
<TextureButton name="Slot" skin="ui/slot" action={actions.save.slot("$key")} />
```

`validate` rejects an id in a Player namespace that the Player does not have
(`PXSDKUI1026`, e.g. `set.bgm.vaule`) and an argument with the wrong name or
type (`PXSDKUI1025` says what the action takes). An action no one has (not
the Player's, not the UI runtime's `animation.*` and `visualState.set`, not
one an extension's manifest or the project's `authoring.actionContract`
declares), such as `nosuch.act`, is `PXBUILD1079`: the message names the
element, a TSX screen's problem points at its line, and the nearest known
name is suggested. A problem about a screen's element, whether the screen
is TSX or a `.pxui` made in the Studio, carries `element: {id, name}` (the
node id, and its name when it has one) in `validate --json`.
`screen.open` opens any route declared in `uiEntryPoints`.

Extension-declared Actions use the parameter names and types in their `.pxextension` manifest; give them their own namespace, because the Player's namespaces (`game.`, `set.`, `music.`, ...) are reserved. For a `resource` parameter, wrap a path so it reaches the Runtime as a ResourceRef, not an ordinary string:

```json
{"id":"jukebox.play","arguments":{"media":{"type":"resource","value":"Assets/Audio/theme.ogg"},"volume":0.8}}
```

The same typed UI argument bridge accepts `color`, `uuid`, `token`, `vec2`, `rect`, arrays and objects. `prismatix validate` checks extension-declared Action arguments (required names, types, enum choices and ranges) and includes static resource paths, including manifest resource defaults, in the artifact. Actions registered only by a Player/host at runtime have no authoring manifest to check and remain runtime-validated. A bare string path is still a string, so it cannot satisfy a declared `resource` parameter.

`prismatix extension create my-fx --action open` scaffolds such an extension in TypeScript (`--lang js` for plain JavaScript): the manifest, a `main.ts` handler stub `defineAction("myFx.open", (args, context) => ...)` typed from the manifest, and the registration in `prismatix.json`. `prismatix extension add-action my-fx close` declares another. The handler's `context` carries `preview`, `scene`, `node`, `signal` (the control signal, such as `pressed`), `route` and `abortSignal`; the manifest's `reentry` (`allow`, `ignoreWhileRunning`, `restart`) decides what a second press does while it runs. A running Action is cancelled when `restart` starts it again, when the scene (route) that started it is replaced or closed, and when a load, rollback or shutdown replaces the running handlers: `abortSignal` aborts with an `AbortError` whose `kind` says why (`restart`, `closed`, ...), the engine wait it awaits rejects, and its `finally` blocks run before the new run starts or the next screen appears. Every build bundles the TypeScript for the Player and reports type errors as `PXCLIEXT2001` warnings (see [runtime-sdk/README.md](../runtime-sdk/README.md)).

## Controls and styling

### Panels without textures

Any group, button or image can be a rounded, bordered, gradient or shadowed
panel; the engine draws it behind the control's content:

```tsx
<Group name="Card" position={[120, 180]} size={[820, 420]}
  style={{gradient: ["#FFFFFFCC", "#F2F5FDB8"], radius: 22, border: [1.5, "#FFFFFFF0"],
    shadow: {color: "#2A3A7A2E", blur: 26, y: 8}}} />
<Button name="Start" text="開始遊戲" font="Content/Fonts/NotoSerifTC-Bold.ttf"
  style={{background: "#FFFFFF10", hoverBackground: "#E9CF942E", radius: 21,
    border: [1, "#FFFFFF33"], hoverBorderColor: "#E9CF94FF", hoverTextColor: "#F6E6BEFF"}} />
```

`radius`, `border`, `gradient` (`[from, to]`, or `[from, to, "horizontal"]`) and
`shadow` are shorthands for the appearance fields `cornerRadius`,
`borderWidth`/`borderColor`, `backgroundColor`/`gradientColor`/`gradientDirection`
and `shadowColor`/`shadowBlur`/`shadowOffsetX`/`shadowOffsetY`;
`hoverBackgroundColor`, `hoverBorderColor` and `hoverTextColor` style the
pointer-over state; `pressedBackgroundColor`, `pressedBorderColor` and
`pressedTextColor` the moment a button is held down (left out: the hover
colour a shade denser and darker, so every styled button gives feedback);
`disabledBackgroundColor`, `disabledBorderColor` and `disabledTextColor` a
disabled control (left out: its own colours at `disabledOpacity`, default
0.5). A disabled button's caption follows that one rule on every path, stock
or authored: `disabledTextColor` if set, else its own `textColor` at
`disabledOpacity`; only a button with no text colour of its own (a stock
button drawn by the theme) takes the theme's disabled text colour. In TSX,
`pressedBackground` and `disabledBackground` are shorthands. The stock
screens' buttons have a pressed look of their own.

A transparent circle with only a large `shadow` makes a
soft ambient glow. The stock Player screens are built this way. `Button`,
`TextureButton`, `Text` and `RichTextLabel` take `font` for their caption.

A prop that TypeScript accepts but no lowering uses is warned about
(`PXSDKJSX1103`) instead of being dropped silently.

### Typed props

Prefer the typed props below to `runtimeProperties`; TypeScript checks them,
and `prismatix validate` warns about the old spelling at the authored line
(`PXSDKJSX1100`), about `<Control runtimeType="Slider">` (`PXSDKJSX1101`) and
about four hand-written state images that `skin` would derive (`PXSDKJSX1102`):

```tsx
<TextureButton name="Save" skin="Assets/UI/mw/bt_save" disabledPath="Assets/UI/mw/bt_save-off.png"
  position={[780, 776]} size={[96, 47]} action="save.open" />
<Slider name="TextSpeed" option="mspeed" position={[919, 300]} size={[400, 18]}
  railPath="Assets/UI/conf/rail.png" fillRailToValue />
<Group name="Dialog" fill clipContent linearTransition
  showTransition={{seconds: 0.2, offset: [0, -50]}} hideTransition={{seconds: 0.2}} />
```

`<Image path="Assets/UI/conf/char.png" region={[208, 192, 208, 96]} />` shows
one cell of an atlas (in image pixels) as if it were a whole image of that
size, so sprite sheets need neither pre-cut files nor a clipping group with a
negative offset.

`slice` draws an image as a nine-slice, so one frame, panel or button skin fits
any size: the image pixels it names at the left, top, right and bottom keep
their size at the corners and stretch along one axis at the sides, and the
middle fills the rest. `sliceScale` sets the drawn size of that border
relative to the image (`0.5` for art made at twice the layout's resolution),
and `sliceCenter={false}` leaves the middle empty, for a frame drawn around
other controls. On a `TextureButton` every state image is sliced the same way:

```tsx
<Image name="WindowFrame" path="Assets/UI/window.png" slice={[96, 80, 96, 80]} sliceScale={0.5}
  position={[160, 790]} size={[1600, 260]} />
<TextureButton name="Choice" skin="Assets/UI/choice" slice={[60, 0, 60, 0]} sliceScale={0.5}
  text="一起去看星星" position={[480, 500]} size={[960, 84]} action={actions.choice.select(0)} />
```

A sliced image stretches by definition, so it takes no `region`, `scaleMode` or
`lockAspectRatio`; `validate` reports a negative margin or a `sliceScale`
outside 0.01–16.

A `RichTextLabel`'s `lineHeight` sets the distance from one line to the next
as a multiple of the font size, the extra space split above and below the
letters; 1.5 reads well in Chinese, Japanese and Latin text alike. Without it
the font's own spacing applies (about 1.2 for Noto Sans). The stock HUD's
dialogue and NVL page use 1.5:

```tsx
<RichTextLabel name="Dialogue" fontSize={36} lineHeight={1.5} wrap
  position={[246, 645]} size={[1428, 177]} />
```

### Text effects

`Text` and `RichTextLabel` take a drop shadow, a gradient fill, faux bold and
faux italic on top of `outlineSize` (0 to 12 pixels) and `outlineColor`:

```tsx
<Text name="Title" text="星降る夜に" fontSize={64} font="Content/Fonts/Title.ttf"
  outlineSize={3} outlineColor="#4E3A52"
  textShadow={{color: "#00000080", x: 2, y: 3, blur: 4}}
  textGradient={["#FFFFFF", "#FFC6D6"]} bold italic
  position={[0, 200]} size={[1920, 120]} horizontalAlignment="Center" />
```

- `textShadow` is drawn under the glyphs and their outline. `x` and `y`
  default to 2; `blur` (0 to 8 pixels) softens it.
- `textGradient` replaces the text colour: `[top, bottom]` runs down each
  line, `[from, to, "horizontal"]` runs across the text (across the label's
  box when it wraps, so the colours stay put while a typewriter reveals the
  line). The outline keeps its own colour. In a `RichTextLabel`, a run with
  its own `[color]` keeps that colour.
- `bold` thickens the glyphs for a font without a bold face: `true` adds about
  4% of the font size (at least a pixel) on each side, a number adds that
  many pixels (0 to 4). The shadow and outline grow with it.
- `italic` slants the glyphs right about each line's baseline: `true` is 12°,
  a number is the angle (-20 to 20, negative leans left).

The order is shadow, outline, fill. Shadow, outline and bold are baked into
the cached text texture and the slant and gradient are in the quad, so a
label with every effect still costs three draws a frame, on every renderer
the Player ships; a label without effects draws as before. They apply to
horizontal text; vertical `RichTextLabel` columns ignore them.

The runtime properties are flat, as in a `.pxui` file or `runtimeProperties`:
`textShadowColor`, `textShadowOffsetX`, `textShadowOffsetY`,
`textShadowBlur`, `textGradientFrom`, `textGradientTo`,
`textGradientDirection` (`"vertical"` or `"horizontal"`), `fauxBold` (pixels
per side, `-1` for `bold: true`) and `fauxItalic` (degrees). Colours are
`#RRGGBB` or `#RRGGBBAA`; a shadow or gradient shows while its colour has
alpha. A value out of range stops the build at the `Text` that has it, and
`validate` points `runtimeProperties.fauxBold` and the rest at the typed prop
(`PXSDKJSX1100`).

### Text that fits

A title, a name plate or a button caption that is long in one language and
short in another fits its box with an overflow policy on `Text`,
`RichTextLabel`, `Button` and `TextureButton`:

```tsx
<Text name="ChapterTitle" bind={{text: "chapter.title"}} fontSize={36}
  minFontSize={22} textOverflow="ellipsis" maxLines={1}
  position={[80, 60]} size={[720, 52]} />
<Button name="Start" text="はじめから" fontSize={20} minFontSize={14} textOverflow="ellipsis" maxLines={1}
  position={[80, 400]} size={[220, 40]} action="game.start" />
```

- Too long for the box, the text first shrinks, a pixel size at a time, down
  to `minFontSize` (absent or 0: it never shrinks), using the largest size
  that fits.
- Still too long at that size, `textOverflow="ellipsis"` ends it with `…`
  where it is cut, on its last line; `"clip"` (the default) cuts it at the
  box's edge, as before. A cut never splits a character made of several code
  points (an emoji, a letter and its accent).
- `maxLines` caps the lines the text takes (1 to 64; absent or 0: as many as
  the box is tall enough for). One line always counts as fitting the
  height, so a box drawn tight around its text keeps its size. With
  `"clip"`, `maxLines` keeps the first lines and ends on a whole word.
- A `Button` with a policy wraps its caption to the button's width unless
  `maxLines={1}`; without one it stays on one line as before.
- Wrapped text (`wrap`), ruby, inline styles (`[b]`, `[size]`, `[color]`,
  links) and text tags (`[wave]`, an extension's `textTags`) fit as they are
  drawn; a reading whose base is cut off is not drawn. Vertical
  `RichTextLabel` text fits across its columns (a column counts as a line).
- It is decided on the whole text, so a typewriter revealing a line never
  changes its size, and in the font the control draws with. The Player, the
  Preview Host and the WASM Preview share these controls and show the same.
- Screen readers and `controls` in a test journey still get the whole text;
  a journey sees what was drawn in `fit`: `{fontSize, cut, shownText}`.

The Player's stock screens use it: every label and text button shrinks to
70% of its size (never under 10 px) and then ends in an ellipsis, the game
title on the title screen to 28 px, Story choices take up to two lines down
to 15 px, and save slots cut the chapter and the line with an ellipsis. The
templates' title screens do the same. In `.pxui` and `runtimeProperties`
the properties are `minFontSize` (number), `textOverflow` (`"clip"` or
`"ellipsis"`) and `maxLines` (number).

A caption is laid out in the whole button and centred on its letters, so on
art whose face is not the middle of the image (a drop shadow or glow below it)
the text looks low. `contentPadding` insets the caption's area in layout
pixels, one number for every side or `[left, top, right, bottom]`, for every
alignment of every `Button`, `TextureButton`, `KeyBindingButton` and
`WheelBindingButton`. Centred text moves by half the difference of top and
bottom, so a face with 8px of shadow under it takes:

```tsx
<TextureButton name="Start" skin="Assets/UI/start" contentPadding={[0, 0, 0, 8]}
  text="開始遊戲" position={[760, 600]} size={[400, 88]} action="game.start" />
```

The default is no padding. Each side is 0–2048; `validate` reports a negative
or larger value. Narrow buttons still keep a small side inset inside the
padding so their caption is not clipped.

`visibleWhen="profileFlags.cleared"` and `enabledWhen="!saveLoad.page1"` bind
one condition each, so a helper can pass either without one `bind` object
replacing the other. `tooltip={<Image path="Assets/UI/help-save.png"
position={[-100, -45]} size={[313, 43]} />}` on a named `TextureButton` shows
the element (positioned relative to the button) while the pointer is over it;
the build declares the `hover.<name>` data it needs, so `player.uiData` needs
no `hover.*` entries.

Two-state and one-of-many controls need no pair of hand-bound buttons:

```tsx
import {Radio, Toggle, actions} from "@prisx/prismatix-authoring-sdk";

<Toggle name="DockLock" option="dock" on="Assets/UI/mw/bt_lock" off="Assets/UI/mw/bt_unlock"
  position={[1864, 783]} size={[41, 38]} />
<Toggle name="MuteBGM" checked="settings.muted.bgm" action={actions.setting.toggleMute("bgm")}
  on="Assets/UI/conf/mute-on" off="Assets/UI/conf/mute-off" position={[1405, 256]} size={[80, 32]} />
<Radio name="FontSerif" option="font" value={2} skin="Assets/UI/conf/radio34"
  selected="Assets/UI/conf/radio34-on" position={[913, 354]} size={[34, 34]} />
<TextureButton name="Slot" skin="Assets/UI/save/slot" action={actions.save.slot("$key")} />
```

`Toggle` lowers to `<name>On` / `<name>Off` buttons and `Radio` to
`<name>Button` / `<name>Selected`, bound to `options.<key>.is<value>` or the
`checked` path. `actions` builds every stock Player action with the right id
and argument key (`actions.option.set("dock", 0)`, `actions.setting.volume("bgm",
80)`, `actions.screen.close`, ...), so a typo is a TypeScript error rather than
a button that does nothing.

`skin="stem"` uses `stem-normal.png`, `stem-hover.png` (also for pressed) and,
with `skin={{base: "stem", states: ["hover", "pressed", "disabled"]}}`, the
other states; an explicit `*Path` wins. Button sounds need no per-button
props: `player.uiActivateSound` plays for every button and
`player.uiCancelSound` for `overlay.close`, `route.back` and `*.cancel`
actions; `activateSoundPath=` overrides one button.

Any control can also sound as it appears: `showSound` plays when its show
transition starts, after its `delay` and any parent `stagger` and once its
parents have begun to show (at once without a transition), and `hideSound`
as it starts to hide. They play on the SE channel at the player's SE volume;
`variants` picks one file at random each time (and replaces `path`),
`volume` (0 to 1) scales it and `delay` (show only, up to 10 s) waits that
long after the control begins to show. On a screen's root that plays a sound
seconds after the screen opens without holding the screen back (a show
transition's `delay` would keep the whole screen unseen); a staggered list of
cards sounds card by card. A re-layout does not play it again; showing the
control again does:

```tsx
<Group name="Root" fill showSound={{path: "Assets/Audio/se/chime.ogg", delay: 1.5}}>
  <Group name="Cards" stagger={0.12}>
    <Image name="Card1" path="Assets/UI/card.png" position={[200, 300]} size={[240, 320]}
      showTransition={{seconds: 0.3, delay: 0.4, offset: [0, 40]}}
      showSound={{variants: ["Assets/Audio/se/flip-a.ogg", "Assets/Audio/se/flip-b.ogg"], volume: 0.7}} />
  </Group>
</Group>
```

The compiler packages every file (variants included) and reports missing ones.

Any control can fade out when hidden instead of vanishing:
`showTransition={{seconds: 0.2, offset: [0, -50]}}`,
`hideTransition={{seconds: 0.2, offset: [0, 50]}}` and `linearTransition`
slide and fade it (`translation` and the slide move the whole control, its
panel and children with it). `ease` picks the slide curve: `quad` (default), `linear`,
`cubic`, or `back`, which overshoots and settles on show and pulls back before
leaving on hide. `offset: {y: -50}` or `{x: 40}` sets one axis and keeps the
Runtime default of the other: without an offset a control slides up 8px as it
appears and does not slide as it hides. A toolbar that springs up from the
bottom edge:

```tsx
<Group name="HudDock" fill bind={{visible: "hud.dockShown"}}
  showTransition={{seconds: 0.45, offset: [0, 96], ease: "back"}}
  hideTransition={{seconds: 0.22, offset: [0, 96], ease: "cubic"}} />
```

A transition can also wait, wipe and scale. `delay` keeps a control unseen
for that many seconds before it shows (it applies to a screen opening, too);
`wipe: "left" | "right" | "up" | "down"` reveals the control from that edge
(and on hide takes it away towards it), clipping its panel and children;
`scale` is the size it grows from (show) or ends at (hide); `fade: false`
keeps it opaque, for a pure wipe or slide. `stagger` on a parent starts each
visible child that many seconds after the previous one, and `hoverScale`
eases a control to that scale under the pointer:

```tsx
<Group name="Menu" stagger={0.06}>
  <Button name="Start" text="開始" hoverScale={1.05}
    showTransition={{seconds: 0.35, delay: 0.2, offset: [-40, 0], ease: "cubic"}} />
  <Button name="Load" text="讀取" hoverScale={1.05}
    showTransition={{seconds: 0.35, delay: 0.2, offset: [-40, 0], ease: "cubic"}} />
</Group>
```

The Player makes the items of a `ListView` or `GridView` itself (save slots,
backlog lines), so the view carries their animation: `itemShowTransition`
takes the same fields and plays on every item when the view fills (when the
screen opens or its data is replaced; items scrolled into view later appear
at once), `stagger` spaces them out in order and `itemHoverScale` sets their
hover scale. Save slots that wipe in from the left one after another:

```tsx
<Control name="Slots" kind="grid" runtimeType="GridView"
  itemShowTransition={{seconds: 0.5, wipe: "left", offset: [0, 0], ease: "cubic"}}
  stagger={0.08} itemHoverScale={1.03}
  runtimeProperties={{columns: 3, itemExtent: {type: "vec2", x: 564, y: 150}}} />
```

## Data the Player publishes

Controls bind to UI data with `bind={{text: "..."}}`, `visibleWhen` and
`enabledWhen`. Besides the screens' own data (save slots, backlog entries,
settings values), the Player publishes booleans for HUD details that would
otherwise need code: `dialogue.hasSpeaker` (a name plate that hides during narration),
`dialogue.waiting` (the line is complete and waits for a click: bind a
click-wait glyph's `visible` to it), and `hud.auto` / `hud.skip`. A control
named `WaitGlyph` moves to just after the last glyph of the shown line while
the line waits; `"player.clickWaitMark": "corner"` in `prismatix.json` keeps
it where the HUD places it.

### Story variables on any screen

Every variable the game declares (`[var]` in a Story, or `Content/game.pxgame`)
is UI data, on the HUD and on every other screen, in the Player and both
Previews, written again whenever it changes:

| Path | For | Type |
| --- | --- | --- |
| `vars.<name>` | a number, text or flag (not a list or table) | a number is a Number (also when whole), text a String, a flag a Bool |
| `vars.<name>.text` | any variable | String: the value as `{name}` shows it in a line (a list joined with `, ` or `、`) |
| `vars.<name>.items` | a list or table | array of `{key, text, value}` (a list's `key` is 1, 2, ...; a table's is the entry's name) |
| `vars.<name>.count` | a list or table | Integer |
| `vars.<name>.empty` | a list, table or text | Bool: it holds nothing (`visibleWhen="vars.bag.empty"` for "nothing here yet") |
| `vars.<name>.percent` | a number declared with `min=` and `max=` | Number: where the value sits, 0 at the minimum to 1 at the maximum (kept inside) |
| `vars.<name>.minimum`, `.maximum` | the same | Number: the range's ends |

```tsx
<Text bind={{text: "vars.gold.text"}} ... />
<Control runtimeType="ProgressBar" bind={{value: "vars.trust"}} ... />  {/* 0 to 100 */}
{/* [var 體力=80 min=0 max=100 clamp]: the bar spans the declared range */}
<Control runtimeType="ProgressBar" runtimeProperties={{minimum: 0, maximum: 1}}
  bind={{value: "vars.體力.percent"}} ... />
<Control runtimeType="ProgressBar"
  bind={{value: "vars.體力", minimum: "vars.體力.minimum", maximum: "vars.體力.maximum"}} ... />
<Text text="Met" visibleWhen="vars.met_aoi" ... />
<ItemsList items={{path: "vars.bag.items", key: "key"}} ...>
  <Group name="Row" ...><Text bind={{text: "item.text"}} ... /></Group>
</ItemsList>
```

#### Conditions on numbers

`visible`, `enabled` and other true-or-false properties take a comparison of
two numbers: `visibleWhen="vars.coins > 0"`, `enabledWhen="vars.coins >= vars.price"`.
The operators are `==`, `!=`, `<`, `<=`, `>`, `>=` (`=`, `≠`, `≤`, `≥` are
read as those), and the right side is a number or another path. In a
`.pxui` document it is the binding's `compare`:

```json
"visible": {"path": "vars.coins", "compare": {"op": ">", "value": 0}},
"enabled": {"path": "vars.coins", "compare": {"op": ">=", "path": "vars.price"}}
```

- It follows both numbers as they change, and after a load or a rollback,
  in the Player and both Previews. In a list item it compares the item's own
  fields (`item.price >= 100`, or a number).
- It goes without `formatter`, `template` and `format` (`PXSDKSEM1327`, which
  also reports a property that is not true-or-false). `validate` reports a
  side that is a Story variable but not a number (`PXBUILD1109`), a path
  nothing publishes (`PXBUILD1100`), and a number variable bound alone to
  `visible` or `enabled`, which the Player leaves unbound (`PXBUILD2109`).
- When a side is not a number while the game runs, the comparison is false;
  a side that is never a number leaves the binding out with a warning
  (`PXUI2125`).

A `ProgressBar` spans `minimum` to `maximum` (0 to 100 unless set, as
`runtimeProperties` or bindings); a value bound before its range is kept and
shown inside it.

### Catalogues: an inventory with pictures, names and descriptions

A project's catalogues (items, places, people) live in its game catalog,
`Content/game.pxgame`, under `catalogs` (schema `Contracts/game.schema.json`):

```json
"catalogs": {
  "items": {"records": [
    {"id": "herb", "name": {"zh-TW": "藥草", "ja": "薬草", "en": "Herb"},
     "description": {"zh-TW": "稍微恢復體力。", "en": "Heals a little."},
     "picture": "Assets/Items/herb.png", "fields": {"price": 12, "kind": {"en": "Plant", "ja": "植物"}}}
  ]}
}
```

`name` and `description` are text or text per language; `picture` is a
project picture (it ships with the game); `fields` are free: text, a number,
a flag or text per language. A list or table names the catalogue its ids
are in, `[var 背包=[] catalog=items]` (in the `.pxgame`, `"catalog":
"items"`), and the Story adds ids: `[list.add 背包 "herb"]` (a table's keys
are ids, its values a count or anything else). Each of
`vars.背包.items` then carries the record, in the player's language:

| Field | Value |
| --- | --- |
| `id` | the id |
| `name`, `text` | the record's name (the id when the catalogue lacks it) |
| `description`, `picture`, `hasPicture` | as the record says (`""` and false without) |
| `known` | the catalogue has this id |
| `fields.<name>` | each free field |
| `key`, `value` | as for any list or table (a table's count is `value`) |

`vars.背包.text` names the items (`藥草、鍵`). An inventory screen needs no
script:

```tsx
<ItemsList items={{path: "vars.背包.items", key: "key"}} ...>
  <Group name="Row" ...>
    <Image bind={{path: "item.picture", visible: "item.hasPicture"}} ... />
    <Text bind={{text: "item.name"}} ... />
    <Text bind={{text: "item.description"}} ... />
    <Text template="{item.fields.price:,} G" ... />
  </Group>
</ItemsList>
```

`validate` reports a variable naming a catalogue the game lacks
(`PXSTORY1258` in a Story, `PXBUILD1076` in the `.pxgame`) and an id given
twice (`PXBUILD1077`).

### Text with values, and formatted numbers

A label's text may mix words and values, updated whenever a value changes,
with `template` (in TSX a prop, or a binding `{template: "..."}`):

```tsx
<Text name="Date" template="日期：{日期}" textKey="hud.date" ... />
<Text name="Gold" template="{gold:,} G" ... />
<Text name="Health" template="{體力} / {vars.體力.maximum} ({vars.體力.percent:.0%})" ... />
```

| In a template | Shows |
| --- | --- |
| `{name}` | the Story variable as a line shows it (`vars.<name>.text`) |
| `{a.b}` | any UI data path: `{vars.gold.percent}`, `{ext.phone.unread}`, `{item.name}` in a list item |
| `{x:spec}` | a number: `,` groups thousands, `.N` gives N decimals, `%` shows a 0..1 share as a percent (a bare name with a spec reads `vars.<name>`) |
| `{{`, `}}` | a brace |

A name nothing publishes stays as written. With `textKey`, the locale's
`strings[textKey]` is the template in that language (a unit for
translators like any string) and `template` the source; a translation
keeps the source's placeholders. `validate` checks each placeholder like a
binding (`PXBUILD1100`, detail `bindings.text.template:<path>`).

A single bound number becomes text with `format`:

```tsx
<Text bind={{text: {path: "vars.gold", format: {grouping: true, suffix: " G"}}}} ... />
<Text bind={{text: {path: "vars.體力.percent", format: {decimals: 0, scale: 100, suffix: "%"}}}} ... />
```

`decimals` (0 to 10; left out, as many as the number needs up to 6),
`grouping`, `scale` (multiplied first), `prefix` and `suffix`. Numbers
follow the player's language: `1,234.5` in English, Chinese, Japanese and
Korean, `1.234,5` in German, Spanish, Italian, Dutch, Portuguese and
others, `1 234,5` in French (a narrow no-break space) and in Russian,
Polish, Swedish and others (a no-break space). The language is UI data at
`ui.locale`. Templates and formats work in list items too
(`{item.name} ×{item.count}`).

`validate` checks each `vars.` binding against the declared variables
(`PXBUILD1100`, with the closest path). A notice when the Story changes a
variable needs no script either: `player.variableNotices` maps a variable
to its text, one string or one per language, with `{value}`, `{old}`,
`{change}` (signed, for numbers) and any `{name}` filled in, and `when`
(`change`, the default, `increase` or `decrease`):

```json
"player.variableNotices": {
  "trust_aoi": {"text": {"en": "Aoi trusts you more", "ja": "葵の信頼が上がった"}, "when": "increase"},
  "gold": "Gold {change} ({value})"
}
```

It shows in `notice.text` (and the HUD's `NoticePanel`) for 2.5 seconds;
a load, a rollback, a new game or a language switch shows none.

The Story can show one itself where it happens: `[notice 獲得了鑰匙]`
(`[notice "Found the key" duration=4s]`) writes the same `notice.text`
channel, filled in as a line is (`{name}`, inline `[if]`, its translation).
A seek, a load or a rollback does not show it again.

The Stage's dressing is UI data too: `stage.letterbox` (each letterbox bar's
height, a share of the screen, 0 to 0.4, as it slides in), `stage.letterboxOn`
and `stage.caption` (the `[caption]` on screen; bind a `status` label's text to
it so screen readers read it). The stock HUD turns its window into a subtitle
band in the bottom bar while `[letterbox on]` lasts; a HUD of your own can do
the same with `visibleWhen="stage.letterboxOn"`, or name a group `CinemaBand`
holding a label `CinemaLine` to get the stock behaviour. Captions keep clear
of the HUD's `ADVPanel` (or `MessageWindow`).

The stock title (bottom right) and settings (bottom left) open the Licenses
screen (`licenses.open`, `actions.screen.licenses`): the licence texts in the
game's `Notices/` folder, one line per row, scrolled by keyboard, gamepad,
wheel or touch. A project that replaces both screens should keep a button for
it; `pack` warns when nothing opens it (`PXCLI1229`).

### Per-character name plates

A character's `nameStyle` (see the Story reference) styles the HUD's
`Speaker` label while they speak, and its `plate` picture is published as
`dialogue.speakerPlate` (`""` for a speaker without one), with
`dialogue.hasSpeakerPlate` saying whether there is one. Show it with an Image
bound to the path, and hide the default plate art meanwhile:

```tsx
<Image name="NamePlateArt" path="Content/UI/Library/Pastel/nameplate.png"
  visibleWhen="!dialogue.hasSpeakerPlate" position={[150, 770]} size={[360, 64]} />
<Image name="NamePlateCustom" bind={{path: "dialogue.speakerPlate"}}
  visibleWhen="dialogue.hasSpeakerPlate" position={[150, 770]} size={[360, 64]} />
```

A name plate with a strong colour of its own (a pink plate with white
names, say) may not suit every character's name colour. Give the `Speaker`
label `keepColor` and it keeps the screen's colour for every speaker: the
character's `nameColor`, and the colour and gradient of its `nameStyle`, are
not applied (its outline, shadow, font and plate still are):

```tsx
<Text name="Speaker" keepColor style={{color: "#FFFFFF"}}
  position={[170, 772]} size={[320, 60]} fontSize={30} />
```

### Where choices appear

The HUD's `ItemsPlaced` over `dialogue.choices` decides where choice bars go:

```tsx
<ItemsPlaced name="ChoiceList" items={{path: "dialogue.choices", key: "key", placement: "rect"}}
  choiceLayout={{area: [0, 497, 1920, 86], pitch: 60,
    rows: {2: [-1, 1], 3: [-1.5, 0, 1.5], 4: [-2, -0.6666, 0.6666, 2]}}}>
  ...one choice template...
</ItemsPlaced>
```

`area` is the middle bar's rectangle. Each choice moves down by `pitch` times its
offset; `rows` sets the offsets for a choice count, and other counts sit one
pitch apart around the middle. The toolbar that appears when the pointer comes
near is controlled the same way: put an invisible control named `DockArea` in
the HUD.

Each item of `dialogue.choices` has `key`, `text`, `rect`, and for a Story
option written `else disabled` (greyed out while its condition is false)
`enabled: false`, `disabled: true` and its `reason` (`""` without one). Bind
the template's button to them; a disabled control takes no clicks and
keyboard and gamepad focus skip it:

```tsx
<Button name="ChoiceButton" bind={{text: "item.text", enabled: "item.enabled"}}
  action={actions.choice.select("$key")} position={[0, 0]} size={[960, 72]}
  style={{disabledOpacity: 0.45}} />
<Text name="ChoiceReason" bind={{text: "item.reason", visible: "item.disabled"}}
  position={[0, 72]} size={[960, 28]} fontSize={18} />
```

A timed choice (`[choice duration=5s default=1]`) publishes
`dialogue.choiceTimed` (true while one is up and counting),
`dialogue.choiceTimeLeft` (the share of its time left, 1 down to 0), the same
as `dialogue.choiceTimePercent` (100 down to 0, the range a `ProgressBar`
shows) and `dialogue.choiceSecondsLeft` (whole seconds, rounded up). The countdown stops
while a menu, the backlog or a dialog is open, while the window is not in
front and while a mobile app is in the background. The stock HUD draws a
`ProgressBar` named `ChoiceTimer` above the options (a `ProgressBar` draws
its track in the `background` colour and its fill in the `focus` colour); in
your own HUD:

```tsx
<Control name="ChoiceTimer" runtimeType="ProgressBar" visibleWhen="dialogue.choiceTimed"
  bind={{value: "dialogue.choiceTimePercent"}} position={[480, 600]} size={[960, 6]}
  style={{background: "#00000080", focus: "#FFFFFFE6"}} />
<Text name="ChoiceSeconds" visibleWhen="dialogue.choiceTimed"
  bind={{text: "dialogue.choiceSecondsLeft"}} position={[1450, 590]} size={[60, 28]} />
```

`settings.timedChoices` is the player's setting (true unless turned off);
`set.timedchoices.value`, `.on` and `.off` change it, and the stock Config
screen has a check box for it (`TimedChoices`). Turned off, timed choices
wait like any other, for players who need more time to read.

### Screens that change with progress

Title buttons that unlock as the player clears routes are rules over the
global profile's flags, not code:

```json
"player.profileUiData": {
  "title.extraOpen": {"any": ["clear_a", "clear_b"]},
  "title.ending": {"cases": [
    {"when": {"all": ["clear_a", "clear_b"]}, "value": 2},
    {"when": "clear_a", "value": 1}
  ], "default": 0}
},
"player.titleBgm": [
  {"when": "clear_true_end", "path": "Assets/Music/title_after.ogg"},
  {"path": "Assets/Music/title.ogg"}
]
```

A condition is a flag name (true when the profile variable is `true` or `1`),
or `all`, `any` or `not` of conditions. A plain condition publishes a boolean
at its key (`bind={{visible: "title.extraOpen"}}`). A `cases` rule publishes the
first matching value as an integer, plus `title.ending.is0`, `.is1`, `.is2`
booleans. `player.titleBgm` plays the first rule that matches; it is always a
list, so one track is `[{"path": "Assets/Music/title.ogg"}]` (a bare path is
`PXBUILD1112`). `validate`
checks the rules and warns about a `player.*` key the Player does not read.

## Settings and options

`player.options` in `prismatix.json` declares small integer settings the Player
stores with the player's preferences. Each entry has a `default` and either
`min`/`max` or a list of `choices`. An option does nothing on its own; one that
declares `binds` drives a Player behaviour with `value * scale + offset`
(`scale` defaults to 1, `offset` to 0):

```json
"player.options": {
  "textSpeed": {"default": 80, "min": 0, "max": 100,
                "binds": "textSpeed", "scale": -1, "offset": 100},
  "autoSpeed": {"default": 50, "min": 0, "max": 100,
                "binds": "autoWait", "scale": -60, "offset": 6600},
  "windowAlpha": {"default": 70, "min": 0, "max": 100, "binds": "messageWindowOpacity"},
  "font": {"default": 1, "choices": [1, 2, 3], "binds": "font"},
  "askQuickSave": {"default": 0, "choices": [0, 1]}
}
```

Here slider 100 shows text at once (0 ms per character) and each point below
adds a millisecond; auto-reading waits 600 ms at 100 and 6.6 s at 0.

| `binds` | The Player receives |
| --- | --- |
| `textSpeed` | milliseconds per character, 0–120 (0 shows the line at once) |
| `autoWait` | auto-reading wait in milliseconds, 0–60000 |
| `skipUnread` | non-zero: skip also skips unread text |
| `messageWindowOpacity` | message window opacity in percent, 0–100 |
| `dimReadText` | non-zero: grey out text already read |
| `uiEffects` | 0: show screens without transitions |
| `font` | 1-based index into `player.fonts`; other values keep the theme font |
| `keepSkipAfterChoice`, `keepAutoAfterChoice` | non-zero: resume skip / auto-reading after a choice |
| `cursorHideDelay` | hide an idle cursor after this many milliseconds; 0 never hides it |
| `dialogCursorWarp` | non-zero: move the cursor onto the control named `DialogYes` when a dialog opens |
| `dockPinned` | 0: the HUD toolbar (`hud.dockShown`) shows only while the pointer is over the HUD control named `DockArea` or a choice is up |
| `messageFace` | 0: never show message-window faces; 2: only while the speaker is off stage; otherwise always |

Behaviours no option binds keep their defaults (the toolbar is pinned, the
cursor never hides). Two options binding one behaviour is warned about
(`PXBUILD1105`); whichever the player set last wins. A misspelled `binds` is a
validation error.

`<Slider option="autoSpeed" />` edits an option and needs no host code. `{id: "option.set", arguments: {argument: "font=2"}}`
sets one, and `options.<name>` (text) and `options.<name>.is<value>` (boolean)
are bindable UI data.

While the settings screen is open, `settings.preview` types a sample line at
the current text speed, holds it for the auto-advance wait (at least 0.3 s)
with `settings.previewWaiting` true, and starts again; moving either slider
restarts it. Bind a label to it to let players try their settings:

```tsx
<Text name="Preview" bind={{text: "settings.preview"}} position={[120, 820]} size={[900, 48]} />
<Text name="PreviewGlyph" text="▼" visibleWhen="settings.previewWaiting" position={[1030, 832]} size={[24, 24]} />
```

The locale string `player.settings.preview` replaces the sample line. The
stock settings screen shows it under the sliders.

### Confirmation dialogs

`player.confirmations` lists the Player operations that ask before they run.
Each names the `kind` its dialog shows (the operation's own name when left out)
and, optionally, the option that stores "do not ask again":

```json
"player.confirmations": {
  "quickSave": {"kind": "qsave", "dontAskOption": "askQuickSave"},
  "save": {"kind": "save"},
  "overwrite": {"kind": "save2"},
  "exit": {}
}
```

Operations: `quickSave`, `quickLoad`, `save` (into an empty slot), `overwrite`
(an occupied slot), `load`, `returnToTitle`, `exit`, `backlogJump`,
`previousChoice`, `nextChoice`, `resetSettings`, `deleteSave`, and `copySave` /
`moveSave` (asked only when the target slot holds a save). Several operations may share
a kind. An operation asks only while the mounted route has a control named
`ConfirmDialog` and its `dontAskOption` is 0; unlisted operations run at once.
The dialog reads `dialog.visible`, `dialog.skipNext` and
`dialog.kind.<kind>` (one boolean per declared kind) and answers with
`dialog.accept`, `dialog.cancel` and `dialog.toggleSkip`; accepting with
`dialog.skipNext` set stores 1 in the `dontAskOption`. `prismatix validate`
rejects a `dontAskOption` that `player.options` does not declare
(`PXBUILD1104`), a binding to an undeclared `dialog.kind.<kind>`
(`PXBUILD1100`) and warns about a `ConfirmDialog` when nothing is listed
(`PXBUILD1103`).

## Saving and loading

Every save's picture is the Stage as the player left it, without the
message window or a menu: a quick save and the autosave take it from the
frame they are made in, and the Save screen, however it is opened, from the
frame before it opens. A game with nothing on its Stage saves a black
picture.

The stock Save and Load screens show three columns of slots. Each slot has the
save's picture, its number (or a `QUICK` / `AUTO` tag for the quick save in
slot 0 and the autosave), when it was saved, the chapter and the line that was
on screen with its speaker. An empty slot shows an outlined frame; a save from
before pictures were kept shows its number on a dark plate. Page tabs appear
from two pages on (`player.saveLayout`), arrows and `3 / 24` past ten. The
Save screen asks before it writes over a save. **Delete** at the bottom left
turns on delete mode: the next save picked is deleted after a question, and
Escape or Delete again leaves it. Keyboard and gamepad focus shows as a ring
around the slot.

Every slot in `saveLoad.slots` carries, besides `title`, `subtitle`,
`image`, `occupied`, `comment`, `pending` and `enabled`: `date`
(`2026/12/13 21:04`), `chapter`, `line` and `speaker` (the line on screen as
plain text, or the newest backlog line for a save made at a choice) and
`group` (`"auto"`, `"quick"` or empty), with `isQuick` and `isAuto` (booleans,
for conditions: `visibleWhen="item.isQuick"`) and `groupLabel` (the tag in
the player's language: QUICK / 快速 / AUTO / 自動, or empty, for a text
binding). Saves made by older versions have all
of these except the picture when they had none. `saveLoad.deleteMode`
(`actions.saveLoad.deleteMode` toggles it), `saveLoad.confirm.delete` and
`saveLoad.pageText` serve screens of your own as well; `actions.save.page("next")`
and `("previous")` step through the pages.

Save and load screens can delete, copy and move saves and let the player
write a comment on a slot:

```tsx
<ItemsGrid name="Slots" items={{path: "saveLoad.slots", key: "key"}} ...>
  <Group name="Cell" size={[420, 120]}>
    <TextureButton name="SlotButton" skin="Assets/UI/save/slot" action={actions.save.slot("$key")} />
    <Text name="Note" bind={{text: "item.comment", visible: "item.occupied"}} ... />
    <TextureButton name="Copy" skin="Assets/UI/save/copy" action={actions.save.copy("$key")} ... />
    <TextureButton name="Move" skin="Assets/UI/save/move" action={actions.save.move("$key")} ... />
    <TextureButton name="Erase" skin="Assets/UI/save/erase" action={actions.save.delete("$key")} ... />
    <TextureButton name="Comment" skin="Assets/UI/save/note" action={actions.save.comment("$key")} ... />
  </Group>
</ItemsGrid>
<Group name="Picking" visibleWhen="saveLoad.pending.visible" ...>
  <Text text="Choose where to copy it" visibleWhen="saveLoad.pending.copy" ... />
  <Button text="Cancel" action={actions.saveLoad.cancelPending} ... />
</Group>
<Group name="CommentEditor" visibleWhen="saveLoad.comment.visible" ...>
  <TextField name="SlotComment" placeholder="A note on this save" ... />
  <Button text="OK" action={actions.saveLoad.acceptComment} ... />
  <Button text="Cancel" action={actions.saveLoad.cancelComment} ... />
</Group>
```

- `save.delete` removes the save (ask first with `deleteSave`).
- `save.copy` / `save.move` pick the source; the next slot the player
  activates is the target, whether through its ordinary `save.slot` /
  `load.slot` button or the same action. While a copy or move waits, every
  slot except the autosave accepts it, on both screens and across pages;
  `item.pending` marks the source, and `saveLoad.pending.visible`, `.copy`,
  `.move` and `.slot` describe the wait. Choosing the source again,
  `saveLoad.pending.cancel` or leaving the screen drops it. A copy replaces
  the target; a move onto another save swaps the two. The autosave can be
  copied but not moved.
- `save.comment` fills the screen's `TextField` named `SlotComment` with the
  slot's comment and focuses it; Enter or `saveLoad.comment.accept` stores up
  to 64 characters (empty removes the comment). `saveLoad.comment.visible`
  and `.slot` show the editor. The comment is `item.comment` (and
  `saveLoad.slot<N>.comment`); saving into a slot starts it without one.

A failed operation shows `saveLoad.error.visible`.

A quick save (`save.quick`, F5) says so once it is on disk, and a quick load
(`load.quick`, F9) once the game is back: the stock HUD shows the words for a
moment in a small tag above its quick menu (an `EdgeRevealContainer` named
`SaveNotice` holding a label `SaveNoticeText`); a HUD of your own gets them
in `notice.text`, and in its `NoticePanel` for two seconds when it has one.
With no quick save yet, `load.quick` says so instead of asking to load. The
words are stock text, in the locale's language unless a locale string
`ui.<key>` replaces them: `hud.quickSaved` (Quick saved), `hud.quickLoaded`
(Quick loaded), `hud.noQuickSave` (No quick save yet), `hud.saveFailed`
(Could not save) and `hud.loadFailed` (Could not load).

When a game update changed the Story since a save was made, loading it shows
a short message in `notice.text` (and, on a HUD with a `NoticePanel`, in its
`ChapterNotice` label for a few seconds): `player.saveResumedEarlier` when
the save continues a little earlier, `player.saveUpdated` when it continues
at its line but an image or sound it showed is gone. The same notice tells
the player when a damaged file was replaced by its previous version (see
[user data](shipping.md#packaged-player-user-data)):
`player.saveRestoredPrevious` for a save and `player.profileRestoredPrevious`
for the game progress.

The Player has its own wording for these and for the other text it shows
itself, in Traditional Chinese, Simplified Chinese, Japanese and English,
picked by the active locale's language (`zh-TW`, `zh-HK`, `zh-Hant`: 繁體;
other `zh`: 简体; `ja`: 日本語; anything else: English). A locale's own
`strings` entry with the same key replaces it:

| Key | Shown | English wording |
| --- | --- | --- |
| `player.saveUpdated` | loading a save the update changed at its line | The game was updated after this save. Parts of the scene may look different. |
| `player.saveResumedEarlier` | loading a save that continues earlier | The game was updated after this save. The story picks up a little earlier. |
| `player.saveRestoredPrevious` | a damaged save replaced by its previous version | This save was damaged, so its previous version was loaded. |
| `player.profileRestoredPrevious` | damaged game progress replaced likewise | Your game progress was damaged, so its previous version was loaded. |
| `player.backlog.choice` | the speaker of a choice in the backlog | ▶ Choice |
| `player.backlog.replayVoice` | the stock backlog's voice button | ♪ Replay voice |
| `player.gallery.locked`, `player.gallery.unlocked`, `player.gallery.lockedTitle` | stock gallery items | Locked, Unlocked, ??? |
| `player.save.untitled` | a save slot without a chapter | Untitled |
| `player.settings.preview` | the settings screen's sample line | Text appears at this speed, and auto mode waits this long at the end of a line. |

```json
{"strings": {"player.saveResumedEarlier": "物語が更新されたため、少し前から再開します。"}}
```

## Sound settings

A fresh install (and `settings.reset`) starts from the engine's volumes unless
the project sets its own, as percentages the settings screen shows:

```json
"player.defaultVolumes": {"master": 100, "bgm": 80, "se": 100, "voice": 100},
"player.voiceProfiles": {
  "ids": ["hikari", "guide", "other"],
  "fallbackByFilePrefix": {"npc_": "other"}
}
```

A voice file belongs to the profile named by its folder
(`Assets/Voice/hikari/001.ogg`); files in other folders use the first matching
file-name prefix. A settings screen binds `settings.profileMuted.<id>` and uses
`Slider`s named `VoiceProfile_<id>` with `VoiceProfileValue_<id>` labels; a
muted bus or profile keeps its level and its number reads `mute`.

`Text` accepts `font="Assets/Fonts/Number.otf"` for a label that must not use
the theme font, such as the digits beside a slider.

## Language

UI text follows the language too: `textKey` binds a label to the current
locale's `strings` entry and updates it when the player switches language.

```tsx
<Text name="LoadError" textKey="save.incompatible" text="This save cannot be loaded." />
```

```json
{"format": "PrismatiXLocale", "schemaRevision": 1, "locale": "ja-JP",
 "strings": {"save.incompatible": "このセーブデータは読み込めません。"}}
```

The Player publishes every locale string as `strings.<key>` UI data; `text`
is shown until the locale loads. `prismatix validate` reports a key that no
locale defines (`PXBUILD1100`).

Declare locale resources and `fontChain` in `Content/Localization/<locale>.json`. The starter already includes its Traditional Chinese font. Validate every locale's images/voices and test real text rendering. The Player's live language change requires aligned document/operation identities and types; splitting or merging translated dialogue is not automatically a valid live-switch mapping. Keep topology aligned or redesign the scene/update and test its save anchors. Do not silently omit missing voice to make validation pass.

## Startup screens

A new project (`prismatix create`, with or without `--empty`) opens with a
"Made with PrismatiX" screen: the `splash` route, `Content/UI/Splash.tsx`
(laid out for the project's resolution), listed first in `player.splashes`
with the startup chime `Content/UI/PrismatiX/logo.wav` (CC0). It lasts 3.6
seconds and a click or a key skips it after 0.4 s. Edit it like any screen,
point the entry's `scene` (and `audio`) at your own logo screen, or delete
the entry (and, if you like, the route and `Content/UI/PrismatiX/`) to start
at the title: showing the PrismatiX logo is never required.

### How the logo splash is made

PrismatiX is a prism: light split into colour. The splash tells that in
3.6 seconds, built only from what any game's screens use, so it doubles as a
worked example (`packages/cli/src/splash.ts` writes it for each resolution):

| Time | What happens | How |
| --- | --- | --- |
| 0.12–0.5 s | Darkness; a thin beam of white light enters from the left | `light-beam.png` grown with `tween({scale: [0, 1]}, {scale: [1, 1]})` about a left pivot |
| 0.5 s | First strike of the chime (`"audioDelay": 0.5`): at the crossing the beam splits; the cyan beam draws the first stroke of the X, a white flare flashes | the beam rotated to the stroke (`rotation: 55.2`, `tint`); the stroke is revealed by black masks over the X's quarters sliding out along their diagonals, so it is drawn from the crossing outward, not faded |
| 0.62 s | Second strike, 120 ms in: the magenta beam draws the second stroke; the X in cyan and in magenta, apart, closes in (dispersion) | the same, with copies of the X region tinted and offset |
| 0.86–1.4 s | The letters resolve outward from the X, nearest first, starting closer to it (tracking opens up), dim | each letter is a `region` of the logo image with its own delay and `offset` |
| 1.25–1.7 s | A light passes over the letters, left to right | each letter's `tint` from grey to white, staggered |
| 1.78 s | The star ignites with a glint and a few sparks | the star's region scales up; two crossed beams; motes flying out (`light-mote.png`) |
| 2.05 s | The parts give way to the logo image itself | a one-frame `step` swap; the parts draw the same pixels |
| 2.15–2.95 s | The logo holds, alive: the bloom breathes, motes of dust drift up once, a faint light passes | nested groups, each with one `tween`; nothing loops |
| 2.95–3.0 s | The logo alone, exactly the image | everything else has reached zero |
| 3.0–3.6 s | The ending: the logo disperses into its cyan and magenta while the light collapses to the crossing | `exit` tweens on tinted copies and a beam |

The strike times are measured from the WAV's envelope, not guessed: a test
(`packages/cli/test/splash.test.ts`) finds the rises in its energy and fails
when a cue drifts more than one frame (17 ms) from the sound. The animation
and the sound share the screen's clock (`audioDelay` counts from the moment
the screen appears, as `delay` does). The light is three small generated
sprites (`light-glow.png`, `light-beam.png`, `light-mote.png`, CC0,
`scripts/generate-splash-light.mjs`) coloured with `tint`; the only colours
are the logo's cyan and magenta, its lavender and white.

What only animates is written unseen (`opacity={0}`), so under reduced
motion the Player shows the screen as written: the logo alone, still, while
the chime plays; that frame and the settled frame are the same pixels. The
logo artwork is never changed: its parts are regions of the same image. On
the Web Player the game starts from the page's Play button, which unlocks
the sound, so the chime plays once and on time. `prismatix create` lays the
screen out for the project's resolution, centred, at the logo's own
proportions.

The splash uses only the basic graphics tier on purpose: a `.pxeffect`
shader would make every new project require the `gpu-effects` tier (and the
WASM Preview, which has no custom-effect backend, could not show it), and
raw particles need a script extension. A game that already uses those can
add them to its own splash. To make your own, keep the structure and change
the picture, the sound and the cue times; the same entries (`audio`,
`audioDelay`, `minimumDuration`) time any startup screen.

## Game flow

How the stock Player moves between screens, and what decides each step:

1. **Launch**: each `player.splashes` entry in order (see
   [Startup screens](#startup-screens)), while the title's images load.
2. **Title**: the route `entry.ui` names (`title` unless the project says
   otherwise). Its buttons decide what comes next.
3. **Buttons**: `game.start` starts the Story at its entry scene (the story
   index's `entryScene`); `story.start` (`actions.story.start("chapter2")`,
   or `"chapter2:night"` for a label in it) starts it at any scene or label
   of a multi-scene project, as `replay.launch` does for replay screens
   (`validate` reports a written target no scene or label has, PXBUILD1078;
   one filled in per item, such as `$key`, is checked when the button runs);
   `game.continue` loads the newest save, or opens `load` when there is none;
   `<route>.open` and `screen.open` open a screen over the current one;
   `overlay.close` returns to the screen underneath (from a screen the Story
   pushed over the HUD, to the HUD); `title.open` returns to
   the title (asking first when `player.confirmations.returnToTitle` is set);
   `app.quit` quits (asking first when `player.confirmations.exit` is set).
4. **In the game**: the `hud` route shows the Story. Keys open screens
   through `inputActions` in `Content/game.pxgame` (B opens the backlog and F6
   the save screen by default; give the built-in `menu` action, Escape, a
   `route` to open a menu with it). A key's or gamepad button's `route` opens
   its screen; a right click does what `player.navigation.gameRightClick`
   says. Escape or a right click closes an open menu.
5. **The end**: when the Story reaches `[end]` or runs off its last line
   (the reader has clicked past it), `player.navigation.afterStoryEnd`
   decides what follows: by default the game returns to the title. The Story can also
   leave earlier with `[ui route=... operation=replace]`. A save made on the
   last screen, before `[end]` runs or after it while the game stays on screen,
   loads back to that screen. On the title there is no game to save:
   `save.open` and `save.quick` do nothing there, also after the story ended
   and returned to it.

`player.navigation` sets what no button decides. Every field left out keeps
the Player's own behaviour:

```json
"settings": {
  "player.navigation": {
    "afterStoryEnd": "credits",
    "gameRightClick": "menu"
  }
}
```

| Field | Values | Default |
| --- | --- | --- |
| `afterStoryEnd` | `title` (as `title.open`, without asking), `stay` (the last line stays on screen), `quit`, or a route shown in place of the HUD | `title` |
| `gameRightClick` | `hideHud`, `none`, or a route opened as a menu (not `title`) | `hideHud`: a right click hides or shows the message window |

A route here must be one the Player can show: a `uiEntryPoints` route or a
stock screen, never `hud`, `game` or `video`. `prismatix validate` reports
anything else as `PXBUILD1111`. An after-ending screen (staff roll, thanks)
leads back with a `title.open` button; a right-click menu closes with
`overlay.close`, Escape or another right click.

## Input actions and key bindings

Keys are bound by named actions in the project's `Content/game.pxgame`
document, its `inputActions` list; this is the only way a game binds keys.
It is versioned JSON, but the `GameInputAction` TypeScript type can be used
by generators. One entry declares the action identity, input context,
default keyboard keys, wheel gesture, and an optional Player route or UI
command together:

```json
{
  "format": "PrismatiXGame",
  "schemaRevision": 1,
  "variables": [],
  "gallery": [],
  "unlockables": [],
  "inputActions": [
    {"id": "quick-save", "context": "game", "keys": ["F8"]},
    {"id": "screen.open.gallery", "context": "game", "keys": ["G"],
     "route": "gallery"},
    {"id": "backlog", "context": "game", "wheel": {"direction": "up", "threshold": 1}},
    {"id": "advance", "context": "game", "wheel": {"direction": "down"}},
    {"id": "photo-mode", "context": "game", "keys": ["P"]},
    {"id": "settings.keys", "context": "ui", "keys": ["F2"],
     "uiAction": {"command": "settings.page7"}}
  ]
}
```

An authored `uiAction` shortcut calls the same Player UI command handler
as a button, with an optional string `argument`. It is active only in the
declared input context (`ui` while in menus, `game` during gameplay), and is
suppressed during splash, preload, video, and full-screen CG presentation.
One action may have a `route` or a `uiAction`, not both.

The two things a key can do besides a built-in action:

| A key that... | Entry |
| --- | --- |
| opens a screen by its route | `{"id": "screen.open.gallery", "context": "game", "keys": ["G"], "route": "gallery"}` |
| runs a UI command (with an optional argument) | `{"id": "settings.keys", "context": "ui", "keys": ["F2"], "uiAction": {"command": "settings.page7"}}` |

A catalogue with an `inputBindings` field is rejected (`PXSDKSEM1121` in
`validate`, `PXCAT1116` in the Player); the hint is the same keys written as
`inputActions` entries. A misspelled command
cannot be checked against every host extension at build time; an unhandled
Player command emits `PXPLAYER5023` when pressed. Authors should still
exercise the resulting shortcut in a packaged Player test.

The Player registers each action in the native input system. The built-in
`quick-save` action is therefore remapped to F8 without a Player-specific
configuration branch. The built-in `save.open` action opens the save screen
from gameplay with F6 by default; unlike the former raw F6 check, it respects
input contexts, can be rebound, and returns to F6 on Reset. A `route` opens a
registered screen while gameplay is active; it requires `context: "game"`.
An action without a route or UI command can be read
by an extension or host using the named-action input API. `keys` may be
omitted: a new custom action starts unbound, while an engine built-in keeps
its engine default. Set `keys: []` explicitly to remove a built-in's default
keyboard keys without removing its gamepad or wheel binding. Saved user
keyboard and wheel choices override authored defaults. A `route` answers the
action's keys and gamepad buttons, not a mouse button that also fires it (a
right click fires `menu`; see [Game flow](#game-flow)). Reset restores the
authored keyboard defaults. Gamepad bindings are left intact.
The order in `keys` is preserved for UI captions and saved settings (for
example, `F2 / S` stays in that order rather than scancode order).
Wheel `direction` is `up`, `down`, or `none`; `none` disables an engine default.
The optional `threshold` is accumulated within one frame (0..100); omitting it
fires on any movement. The UI still receives its independent raw Scroll event.
The equivalent typed authoring example is
[input-actions.ts](examples/input-actions.ts).

The project compiler checks route names and duplicate action IDs.
With `--runtime` (or a Packager selected for a fresh distribution build),
`prismatix validate` and `build` check `inputActions[].keys` against that
table before Player starts. A misspelled key
is `PXBUILD1068`; a runtime without the manifest emits `PXCLI1043`, so it is
clear that only structural validation ran. Native builds that have the exporter
but lack a current manifest fail rather than silently skipping this check.
The manifest lists SDL's key names (`Return` for the Enter key); use one of
those spellings for portable authored defaults. A distribution smoke
test is still needed to verify actual keyboard behavior and user remapping.

Runtime extensions can now start a one-shot physical key capture with
`ctx.input.beginKeyCapture()`, poll `takeCapturedKey()`, and pass the resulting
scancode to `rebindKey()`. The captured key is withheld from ordinary actions
and text input; `cancelKeyCapture()` should be called when the settings page
closes. See the [Runtime SDK example](../runtime-sdk/README.md) for conflict
handling. Escape is returned as an ordinary key so the author's UI decides
whether it means cancel or a binding.

For keyboard settings, the Authoring SDK also provides `KeyBindingButton`.
It uses the normal `TextureButton` skins and text styling, but displays the
current key(s) for `bindingAction`, captures the next physical key on click,
and reports a conflicting key in the caption without changing the binding.
Escape cancels by default; the prompt, unbound caption, conflict caption,
Escape behavior, and shared-binding policy are authorable props. Set
`deleteClearsBinding` to let Delete during capture clear only that action's
keyboard keys; gamepad and wheel bindings remain intact. It is opt-in so a
game that uses Delete as a normal shortcut can still bind it. Set
`addCapturedBinding` to append a captured key while keeping the existing
ordered keys instead of replacing them. Conflict checks apply to the new key;
32 keys per action is the persisted-map limit. With `selectableBindingKeys`,
the selected key appears in brackets. Page Up/Down changes the selection while
the button is focused; the pointer wheel does so while hovered. Delete removes
just the selected key while focused.
Capturing a new key replaces the selected key in place unless
`addCapturedBinding` is set. `confirmSharedBinding` holds a conflicting key for
four seconds and requires another activation before sharing it with a second
action. The confirmation caption is configurable with `bindingConfirmText`.
For example:

```tsx
import {KeyBindingButton, Scene} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="Keys" width={800} height={600}>
  <KeyBindingButton name="PhotoModeKey" bindingAction="photo-mode"
    x={280} y={180} width={240} height={56}
    normalPath="Assets/UI/key.png" bindingPrompt="Press a key"
    selectableBindingKeys confirmSharedBinding
    bindingConfirmText="Key in use; press again to share" />
</Scene>;
```

`bindingAction` must name an action registered by the game or host. The
Player saves a successful rebind with the player's settings in its
[user-data directory](shipping.md#packaged-player-user-data). The Runtime SDK exposes
`ctx.input.addKeyBinding(action, key)` as the same atomic append operation;
it returns `limit-reached` if the save-compatible maximum is reached. This
button can append, replace one selected key, or replace the whole keyboard set.
Wheel bindings can also be edited at runtime:

```ts
ctx.input.setWheelBinding("backlog", "up", 1.5);
ctx.input.setWheelBinding("advance", "none");
const binding = ctx.input.wheelBinding("backlog");
```

For a stock settings control, use `WheelBindingButton`:

```tsx
import {Scene, WheelBindingButton} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="Wheel Settings" width={800} height={600}>
  <WheelBindingButton name="BacklogWheel" bindingAction="backlog"
    x={280} y={180} width={240} height={56}
    normalPath="Assets/UI/wheel.png" wheelThreshold={1.5}
    wheelUpText="Scroll up" wheelDownText="Scroll down"
    deleteClearsBinding />
</Scene>;
```

Clicking the control captures the next physical scroll direction. That gesture
does not activate the old action or scroll the underlying UI. Escape cancels
capture by default; clicking again also cancels. With `deleteClearsBinding`,
Delete during capture clears only the wheel binding. `wheelThreshold` accepts
0–100 and defaults to zero, which triggers on any nonzero movement. The button
displays the bound direction and asks the host to persist successful changes.


`wheelBinding` returns `null` for an unknown action. `setWheelBinding` returns
`false` for an unknown action or invalid threshold. Player saves these choices
alongside keyboard bindings in per-user `config.dat` and restores them before
game actions register.

Project compilation checks `bindingAction` in UI scenes and components. An
empty or non-string value is an error (`PXBUILD1071`). A name absent from both
`game.inputActions` and the built-in Input actions produces `PXBUILD1072`
with the UI node location; it is a warning because a custom host may register
the action later. A `wheelThreshold` outside 0–100, or one that is not a finite
number, is an error (`PXBUILD1073`) even when no native UI registry is selected.
For Player projects, treat the unknown-action warning as a likely typo and
exercise the binding in a packaged Player before release.

## Sprite lettering

`SpriteText` displays short text using a declared set of image glyphs. It is a
typed TSX UI control; no separate descriptor format is required.

```tsx
import {Scene, SpriteText} from "@prisx/prismatix-authoring-sdk";

const digits = [
  {character: "1", path: "Assets/UI/digit-1.png",
   x: 0, y: 0, width: 18, height: 30},
  {character: "-", path: "Assets/UI/dash.png",
   x: 0, y: 8, width: 19, height: 10},
];

export default <Scene name="Chapter" width={420} height={143}>
  <SpriteText name="ChapterNumber" glyphs={digits} advance={24}
    size={[420, 143]} bind={{text: "chapter.number"}} />
</Scene>;
```

Each `character` is one Unicode grapheme. `x` and `y` are offsets within the
control, and `width`/`height` are the rendered dimensions. `advance` moves the
next glyph's origin by a fixed logical-pixel distance; zero uses each glyph's
width. Missing characters are left blank. Playback renders at most 64 graphemes
per control, so this is for badges, counters and decorative labels, not long
dialogue or general text shaping.

Authoring validates unique glyphs, bounds and safe image paths. Project builds
package every glyph image, even if it is not in the initial text. Native UI
preloading likewise includes the full glyph set before showing the page.
`text` is bindable and can change without rebuilding the UI tree. Glyphs are
separate image resources; atlas source rectangles and kerning are not yet part
of this control.

## Placed items

`ItemsGrid` and `ItemsList` are for regular layouts. When one authored item
template must appear at irregular source-defined coordinates, use
`ItemsPlaced`. It retains the same stable-key, `item.<field>` binding, and
`$index` / `$key` Action behavior without generating a separate authored node
for every row.

```tsx
import {Control, ItemsPlaced, Scene, TextureButton} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="Settings" width={1920} height={1080}>
  <Control name="Root" fill>
    <ItemsPlaced name="ConfirmationRows" x={950} y={200}
      width={500} height={700}
      items={{path: "settings.confirmations", key: "key", placement: "rect"}}>
      <Control name="ConfirmationTemplate" width={388} height={35}>
        <TextureButton name="On" x={0} y={0} width={184} height={34}
          normalPath="Assets/UI/on.png" />
        <TextureButton name="Off" x={204} y={0} width={184} height={34}
          normalPath="Assets/UI/off.png" />
      </Control>
    </ItemsPlaced>
  </Control>
</Scene>;
```

For a packaged Player, define initial UI data in the project manifest's
`settings["player.uiData"]` map. The key is the same ViewModel path used in
`items.path`; values may be arrays, objects, or scalar JSON values. The Player
registers them before mounting the first UI route. Other hosts can register
equivalent values with `GalgameUI::DefineUiData`.

```json
{
  "settings": {
    "player.uiData": {
      "settings.confirmations": [
        {"key":"confirm-voice","rect":{"x":0,"y":0,"width":388,"height":35}},
        {"key":"confirm-exit","rect":{"x":0,"y":48,"width":388,"height":35}}
      ]
    }
  }
}
```

Each item needs a unique nonempty string or integer `key`
and a `rect` object with finite numeric `x`, `y`, `width`, and `height`.
Coordinates are local to `ItemsPlaced`; width and height must be positive.
When the item's source path resolves to an initial array declared in
`player.uiData`, the SDK checks every stable key and placement, and every `item.<field>`
binding before packaging. With a selected native UI TypeRegistry it also
checks binding output types, including the built-in `Not`, `Percent`, and
`BoolToVisibility` formatters. Paths and custom formatters supplied only by a
runtime host can be declared in `settings["authoring.uiContract"]` so the SDK
can check them before packaging:

```json
{
  "settings": {
    "authoring.uiContract": {
      "format": "PrismatiXUiContract",
      "schemaRevision": 1,
      "roots": ["settings.confirmations"],
      "values": {
        "settings.confirmations": "array",
        "settings.confirmations[].key": "string",
        "settings.confirmations[].rect.x": "number",
        "settings.confirmations[].rect.y": "number",
        "settings.confirmations[].rect.width": "number",
        "settings.confirmations[].rect.height": "number",
        "settings.confirmations[].caption": "string"
      },
      "formatters": {
        "CaptionCase": {"input": "string", "output": "string"}
      }
    }
  }
}
```

`roots` lists the exact ViewModel paths the host registers, and each root
must have a type in `values`. Other `values` entries declare fields beneath
those roots. Use `[]`
for an array item's type and the item's nested fields; the UI binding itself
continues to use `item.caption`. Declared item sources must be arrays, stable
keys must be strings or integers, and an `ItemsPlaced` rectangle needs numeric
`x`, `y`, `width`, and `height` declarations. A declared ViewModel root with a
missing binding path or undeclared custom formatter fails validation. The SDK
checks formatter input and output against the selected native UI TypeRegistry.
The host must register matching runtime ViewModel values and formatter
implementations. `GalgameUI::RegisterUiFormatter` exposes custom formatter
registration, and `GalgameUI::ValidateUiContract` checks registered roots,
current values (including populated array items), and formatter signatures.
Stock Player runs this check when it loads `project.pxproject`, after defining
`player.uiData` and before mounting an authored route. The check retains a
successful contract. A host can then call `GalgameUI::UpdateUiData(path, value)`
for later changes, including an array that was empty at boot. It validates
declared item fields in a candidate ViewModel before notifying mounted UI;
a contract-invalid update keeps the previous value. A declared root must be registered
as an exact ViewModel property. Other hosts should run the check after
registering their own data and formatters, then use `UpdateUiData` for changes.
Paths outside declared roots remain the host's responsibility.

Resource paths supplied only through dynamic item bindings still need explicit
asset inclusion (for example `resourceIncludes`) until the compiler can infer
those runtime dependencies.

The view realizes every item; unlike `ItemsGrid` and `ItemsList`, it does not
scroll or virtualize a long collection. Reordering an array or changing a
rectangle retains the control identity for an unchanged key. An invalid
update leaves the previous visible item snapshot in place and emits a
diagnostic. As with the regular repeaters, one structural child is the item
template, nested item sources are not supported, and item bindings must use
`item.<field>`.

## UI slots

A slot is a named place on a screen where an extension or the project adds
controls without replacing the screen. The stock screens have four:

| Slot | Where | Lays out |
| --- | --- | --- |
| `hud.quick-menu` | the message window's quick menu row, left of its first word; room for one word | a row, growing to the left |
| `hud.corner` | the top right of the screen while playing | a row, growing to the left |
| `title.menu` | the title menu, under Quit | a column |
| `settings.extra` | the settings screen, under the sliders on the left | a column |

Controls for a slot are an ordinary screen: its root's children go into the
place, with their own actions, bindings, `visibleWhen`, focus order and
accessibility labels; the place's layout positions them, so they need only
a size.

```tsx
// Content/UI/PhoneButton.tsx
import {Button, Scene} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="PhoneButton" width={1280} height={720}>
  <Button name="Phone" size={[70, 32]} fontSize={14} text="Phone"
    bind={{text: "strings.ui.phone"}} action={{id: "phone.open"}}
    accessibilityLabel="Open the phone" />
</Scene>;
```

An extension lists them in its manifest's `slots` (it needs the `ui`
capability); the project lists its own in `prismatix.json`, and they come
after the extensions' in the same place:

```json
"slots": [{"slot": "hud.quick-menu", "screen": "ui/PhoneButton.tsx"}]
"uiSlots": [{"slot": "hud.corner", "screen": "Content/UI/Gold.tsx"}]
```

- The project switches off what an extension puts in a slot with an entry
  `{"slot": "hud.quick-menu", "extension": "tips", "off": true}`
  (`extension` is the manifest's `id`); its own entries stay. An extension
  the project does not list, or a slot that extension does not fill, is
  `PXBUILD1147`.
- A screen of the project's own (one it ejected, one the Studio made from a
  preset, one written by hand) has the places it names: a node named
  `slot:<place>`, usually an `HBox` or `VBox`. `prismatix eject ui` keeps
  the stock screens' slots, and the template title screen has `slot:menu`.
  A screen without the place puts the controls on its root, at the
  positions they were written with.
- Keyboard and gamepad focus reaches the controls after the place's
  neighbours (after the quick menu on the HUD, after Quit on the title).
- A box's `contentAlignment` (`Start`, `Center`, `End`) places children that
  do not fill it; the stock rows use `End`, so they grow towards the start.
- A slot is `<route>.<place>` (`PXBUILD1146` otherwise). A place the stock
  screen does not have is a warning (`PXBUILD2146`); the controls go on its
  root. An extension needs the `ui` capability for `slots` (`PXSDKSEM1146`). An extension
  route starting `slot.` is refused (`PXSDKSEM1142`); the build compiles the
  slots' screens into those routes. A control whose node id the screen
  already has is left out (`PXUI2830`), and a slot screen's behaviour graph
  is not run (`PXUI2831`, a warning).
- `stockUiSlots` in `@prisx/prismatix-authoring-sdk` lists the stock slots
  with labels and descriptions in zh-TW, zh-CN, ja and en, for editors.
  `extension inspect --json` lists an extension's slots (`slots`), and
  `extension add` shows them. Experimental.

## Modal dialogs

`<Modal>` creates a full-screen backdrop and a blocking panel while native UI
input keeps focus inside the visible dialog. Its children use coordinates
relative to `panel`; the backdrop may use an image or the default translucent
color. `backdropAction` is optional: without it, clicks outside the panel are
still consumed, but do not dismiss the dialog.

```tsx
import {Button, Modal, Scene, Text} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="Settings" width={1280} height={720}>
  <Modal name="Confirm" fill visible={false}
    bind={{visible: "confirm.open"}}
    panel={{x: 390, y: 240, width: 500, height: 240}}
    backdropAction="confirm.cancel">
    <Text name="Prompt" x={20} y={24} width={460} height={60}>
      Save these settings?
    </Text>
    <Button name="Yes" x={20} y={170} width={120} height={40}
      action="confirm.accept">Yes</Button>
  </Modal>
</Scene>;
```

When `visible` becomes true, pointer events outside the dialog cannot reach
the underlying screen, and keyboard/gamepad focus moves to the first focusable
child. Hiding the dialog restores the previous focus if that control still
exists. The last visible modal in render order owns capture; a nested modal
can temporarily supersede its parent. The panel itself blocks backdrop clicks
within its rectangle. This is an in-scene dialog; route-level modal navigation
uses the separate UI router API.

## Host Actions

An application embedding `GalgameUI` can expose its own Actions to authored
UI. Declare their signatures in `prismatix.json` so `compileProject` checks
button clicks, component signals, and Behavior Graph Action arguments before
publishing the artifact:

```json
{
  "settings": {
    "authoring.actionContract": {
      "format": "PrismatiXActionContract",
      "schemaRevision": 1,
      "actions": [{
        "id": "host.open",
        "parameters": [{"name": "target", "type": "string", "required": true}],
        "safety": {
          "previewSafe": true,
          "deterministic": true,
          "seekSafe": true,
          "rollbackSafe": true
        }
      }]
    }
  }
}
```

An authored button can then use `{"id":"host.open","arguments":{"target":"settings"}}`
as its `onClick`. Supported parameter types are `boolean`, `integer`,
`number`, `string`, and `resource`. Action and parameter names must be unique;
an Action ID cannot also be declared by an extension. The SDK rejects missing,
unknown, or mistyped static arguments and checks dynamic bindings against the
declared parameter names. Other Actions remain available through their existing
providers.

The host registers a typed handler and validates the packaged contract before
mounting authored routes. This example assumes `project` is the parsed
`project.pxproject` JSON:

```cpp
px::Status PrepareHostActions(px::ui::GalgameUI& ui,
                              const nlohmann::json& project) {
    px::ui::ActionDescriptor descriptor;
    descriptor.id = "host.open";
    descriptor.arguments = {{.name = "target", .type = px::VariantType::String,
                             .required = true}};
    descriptor.previewSafe = true;
    descriptor.deterministic = true;
    descriptor.seekSafe = true;
    descriptor.rollbackSafe = true;
    auto status = ui.RegisterHostAction(std::move(descriptor),
        [](const px::ui::ActionInvocation& invocation) {
            const auto* target = invocation.arguments.at("target")
                .TryGet<std::string>();
            return OpenHostScreen(*target); // Replace with the host's operation.
        });
    if (!status) return status;
    return ui.ValidateActionContract(
        project.at("settings").at("authoring.actionContract").dump());
}
```

`ValidateActionContract` requires an exact registered handler, parameter
signature, and four matching safety flags for every declared Action. A generic
`RegisterActionCommand` fallback does not satisfy this check. A failed check
must stop that host from mounting the authored UI; it reports `PXUI2824`.
The catalog removes the host descriptors when `GalgameUI` is destroyed.
Preview dispatch also applies the native Action safety gate, so a handler
marked destructive in Preview or non-deterministic is blocked there.

Stock Player does not register application-specific handlers from this
declaration. A project using these Actions must provide a host integration
that registers them. The contract describes the host interface; it cannot
implement an Action by itself.

## Custom render effects

A `.pxeffect` adds an HLSL fragment shader to the Stage, a Stage node or a
transition. The Packager compiles it for every target when the game is packed;
the HLSL source is not shipped.

### Descriptor

```json
{
  "format": "PrismatiXEffect",
  "schemaRevision": 1,
  "id": "dream-tone",
  "targetLayer": "stage",
  "shader": "Effects/dream-tone.frag.hlsl",
  "uniforms": [
    {
      "name": "amount",
      "type": "number",
      "slot": 0,
      "default": 0.5,
      "minimum": 0,
      "maximum": 1
    }
  ]
}
```

The `targetLayer` is `stage`, `node` or `transition`; the shader receives a
controlled viewport input. An effect may
declare at most eight uniquely named uniforms in unique slots.
Supported types are `number`, `vec2`, and `color`; defaults must be finite and
inside the declared range. Colors also remain in normalized `[0, 1]` space.

### Fixed HLSL interface

```hlsl
cbuffer PrismatiXEffectContext : register(b0, space3) {
  float2 texelSize;
  float progress;
  float randomSeed;
  float4 parameters[8];
  float4 viewport; // logical x, y, width, height
};
Texture2D stageTexture : register(t0, space2);
SamplerState stageSampler : register(s0, space2);
struct Input { float4 color : COLOR0; float2 uv : TEXCOORD0; };
float4 main(Input input) : SV_Target { /* ... */ }
```

`input.uv` is the position on the source (0 to 1) and `input.color` the
draw's tint; a shader may ignore either. The entry point is `main`.

Stage and node effects bind their source at `t0`/`s0`. Transition effects bind
the immutable outgoing frame at `t0`/`s0` and incoming frame at `t1`/`s1`.
Reflection must report exactly one sampler for Stage/node or two for transition,
one uniform buffer, one output, and no storage textures or buffers. The runtime
provides only those textures, normalized progress, logical viewport and texel
size, deterministic seed, and declared parameter slots. Raw renderer objects,
GPU pointers, filesystem, network, wall-clock, and unrestricted randomness are
never exposed.

An extension may bring effects too: its manifest's `effects` lists
`{"id", "source"}` (a `.pxeffect` beside the manifest, its `shader` beside
the `.pxeffect`), and they join the project's effects by id; a `.pxext`
carries them in `effects/`.

### Story

`[effect dream-tone 1s amount=0.8]`, `[effect none]` and
`[transition 1s effect=ink-wipe softness=0.2]` play Stage and transition
effects from a Story line; see
[whole-screen transitions](story-reference.md#framing-image-layers-and-whole-screen-transitions).

### JavaScript

```ts
ctx.stage.customEffect("dream-tone", 0.65, {amount: 0.8});
ctx.stage.nodeEffect("portrait", "character-outline", 1, {width: 2});
ctx.stage.clearCustomEffect();
ctx.stage.clearNodeEffect("portrait");

const transition = ctx.effects.play("ink-wipe", 0.8, {softness: 0.12});
await ctx.effects.wait(transition);
```

Layer-1 raw meshes take the same `node` effects through their `effect`
option ([raw drawing](native-extensions.md#layer-1-raw-drawing)); like every
raw call, that is presentation only and never saved.

Named values are checked against the packaged schema before native uniform
updates. The positional `vec4[]` form remains available for compatibility with
older extensions. Per-frame progress sampling and rendering stay native; Stage
effect state, parameters, and deterministic seed participate in save, seek, and
rollback capture.

### Capability and fallback

Custom effects require `graphicsTier: "gpu-effects"`; a device without a
compatible shader format rejects the package rather than drawing a different
image.

The WASM Preview currently has no custom GPU-effect backend and fails the GPU
tier explicitly instead of silently rendering a different image. Use basic-tier
built-in effects where a software/WASM fallback is required.
