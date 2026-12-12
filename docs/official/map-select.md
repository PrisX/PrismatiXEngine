# Map select (`prisx/map-select`)

A choice shown as places on a picture map: the town, the school grounds, a
dungeon floor. Each place is a hotspot that goes where the Story says, can be
hidden or locked by a variable, shows its name when the pointer or the
keyboard/gamepad focus is on it, and is picked like any choice option.

```sh
prismatix extension add prisx/map-select
```

PrismatiX Studio installs it from Extensions > Explore (地圖選擇).

## How it works

`[map.open]` names a map file; the `[choice]` after it is drawn on the map.
An option becomes a place when a place of the map has the option's jump
target (`- 學校 -> school` goes to `school`):

- an option hidden by its condition (`- 神社 -> shrine if 知道神社`) is not
  on the map;
- an option written `else disabled` is a locked place, with its name and
  the reason under it, and cannot be picked;
- the place's name is the option's text (translated with the Story), unless
  the map gives the place a `name`;
- an option no place names is listed at the right of the map, so the Story
  never loses one.

Picking a place picks the option: saves, loads, rollback and skip behave as
at any choice, and the option's lines run as usual. Arrow keys, a gamepad's
stick or D-pad and Tab move between the places; Enter or A picks.

## Worked example

`Content/Maps/town/town.map.json` (the picture is in the same folder; the
whole folder ships with the game):

```json
{
  "format": "PrismatiXMap",
  "picture": "town.png",
  "width": 1920,
  "height": 1080,
  "title": {"zh-TW": "櫻丘町", "ja": "桜丘町", "en": "Sakuragaoka"},
  "spots": [
    {"target": "school", "x": 300, "y": 420, "width": 320, "height": 220},
    {"target": "shops", "x": 980, "y": 520, "width": 300, "height": 200},
    {"target": "shrine", "x": 1440, "y": 220, "width": 260, "height": 240}
  ]
}
```

`x`, `y`, `width` and `height` are in the picture's own pixels (`width` and
`height` of the file, 1920 × 1080 when left out); the map is drawn filling
the screen and the places are scaled with it.

The scene:

```pxstory
[var 商店街開門=false]
[var 知道神社=true]

*放學後
[map.open map=Content/Maps/town/town.map.json]
[choice]
- 學校 -> school
- 商店街 -> shops if 商店街開門 else disabled "今天公休"
- 神社 -> shrine if 知道神社
- 直接回家 -> home
[endchoice]

*school
回到教室拿忘了的筆記。
[end]
*shops
商店街很熱鬧。
[end]
*shrine
神社的鈴聲。
[end]
*home
今天就早點回家吧。
[end]
```

Here 學校 and 神社 are places on the map, 商店街 is a locked place reading
今天公休, and 直接回家 (no place has `home`) is listed at the right.

`[map.close]` cancels a `[map.open]` whose choice has not come yet.

## The screen

The map screen is the route `map`. To restyle it, copy
`Extensions/prisx/map-select/ui/map.pxui` into your project (or write your
own TSX) and name it in `prismatix.json`:
`"uiEntryPoints": {"map": "Content/UI/Map.tsx"}`. The project's screen wins
over the extension's. The extension publishes, under `ext.map`:

| Path | |
|---|---|
| `ext.map.picture` | the map picture |
| `ext.map.title`, `ext.map.hint` | the map's title and "Choose where to go" in the player's language |
| `ext.map.spots` | the places: `key` (for `actions.choice.select("$key")`), `text`, `enabled`, `disabled`, `reason`, `rect` |
| `ext.map.others`, `ext.map.hasOthers`, `ext.map.otherTitle` | the options without a place |

## Commands

| Command | | Parameters |
|---|---|---|
| `[map.open map=…]` | 地圖選擇 / 地图选择 / マップ選択 / Map select | `map`: the `.map.json` file |
| `[map.close]` | 關閉地圖 / 关闭地图 / マップを閉じる / Close map | |
