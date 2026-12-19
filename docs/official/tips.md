# TIPS and character profiles (`prisx/tips`)

A glossary the Story fills in as it goes, the way commercial visual novels
keep their TIPS, and character profile pages that grow as the Story
reveals more. Each new entry is announced in the HUD; the TIPS screen lists
everything by category, shows locked entries as ？？？ and marks unread ones
NEW. Unlocks belong to the player, like the gallery's: every save and every
new game shares them, and loading an older save or rolling back never takes
one away.

```sh
prismatix extension add prisx/tips
```

PrismatiX Studio installs it from Extensions > Explore (TIPS 與人物檔案).

## How it works

The glossary is one file, `Content/Tips/tips.json`
(`prismatix extension data --init` writes an empty one). The build ships
its folder with the game: pictures beside it go too.

- `[tips.unlock entry=蒼月]` unlocks an entry. The first time, the HUD
  says so where it shows chapter titles (TIPS 解鎖：蒼月); unlocks in a
  row share one notice. `notify=false` unlocks quietly.
- `[profile.reveal character=shirone]` opens a character's page with the
  facts marked `open`; `[profile.reveal character=shirone fact=secret]`
  adds one more. Facts not revealed yet keep their row as ？？？ / 尚未得知,
  so the player sees the page is not complete.
- `[tips.open]` opens the TIPS screen; `[tips.open entry=蒼月]` opens it at
  an entry or profile. For a menu or title button use the Action
  `tips.browse` (`action={{id: "tips.browse"}}`).
- `[link=tips:蒼月]蒼月[/link]` in a line opens the screen at that entry
  when the player clicks it (the Player opens the `tips` route; the pack
  shows the entry).

Unlocks are kept in the player's profile (`ctx.state.defineGlobal`), so
they are not in any save, are not rolled back, and survive a new game. An
entry is NEW until the player opens it; a profile is NEW again when it has
gained a fact the player has not seen.

Once something is unlocked, a TIPS button joins the HUD's quick menu (the
slot `hud.quick-menu`, left of Auto). A game with a HUD of its own gets it
where that screen names `slot:quick-menu`.

On the screen the arrow keys, a gamepad's stick or D-pad and Tab move
between the categories, the entries and the page buttons; Enter or A opens
one; Escape or a right click closes the screen.

## Worked example

`Content/Tips/tips.json`:

```json
{
  "format": "PrismatiXTips",
  "categories": [
    {"id": "people", "name": {"zh-TW": "人物", "zh-CN": "人物", "ja": "人物", "en": "People"}},
    {"id": "terms", "name": {"zh-TW": "用語", "zh-CN": "用语", "ja": "用語", "en": "Terms"}}
  ],
  "profiles": [
    {
      "id": "shirone",
      "name": {"zh-TW": "白音", "en": "Shirone"},
      "caption": {"zh-TW": "坂下咖啡館「月燈」的店員", "en": "Waitress at Tsukiakari"},
      "portrait": "Assets/Characters/shirone/normal.png",
      "facts": [
        {"id": "age", "open": true, "label": {"zh-TW": "年齡", "en": "Age"},
          "text": {"zh-TW": "十七歲。", "en": "Seventeen."}},
        {"id": "secret", "label": {"zh-TW": "秘密", "en": "Secret"},
          "text": {"zh-TW": "每到蒼月之夜，她都會在星見坂上等某個人。",
                   "en": "On every Blue Moon night she waits for someone on Hoshimi Slope."}}
      ]
    }
  ],
  "entries": [
    {"id": "蒼月", "category": "terms", "picture": "aogetsu.jpg",
      "title": {"zh-TW": "蒼月", "en": "Blue Moon"},
      "text": {"zh-TW": "每隔幾年才出現一次、泛著青白光芒的滿月。",
               "en": "A pale blue full moon that rises only once every few years."}}
  ]
}
```

- Every text is one string or the same words per language
  (`zh-TW`, `zh-CN`, `ja`, `en`, ...); the player's language is shown,
  else its base language, else English, else the first one.
- `picture` (an entry's, shown beside its text) and `portrait` (a
  profile's, a tall picture on the right) are beside `tips.json`, or a
  project path such as a character's sprite (`Assets/...`).
- A profile is listed in the category `people` unless it names another
  `category`. Entries and profiles keep the file's order.

The scene:

```pxstory
*開場
[bg street]
[show shirone normal left]
[profile.reveal character=shirone]
@白音 歡迎光臨，這裡是咖啡館「月燈」。
[tips.unlock entry=蒼月]
@白音 今晚是[link=tips:蒼月]蒼月[/link]呢。要不要一起去星見坂看看？
[tips.open entry=蒼月]
[profile.reveal character=shirone fact=secret]
白音望著月亮，好像在等著誰。
[end]
```

The pack's sample (`extensions/official/tips/sample/`) plays this with two
profiles, three categories and a journey that checks the notices, the
screen in zh-TW, ja and en, the keyboard, rollback, loading an older save
and a new game.

## The screen

The TIPS screen is the route `tips`, a dark page over the game in the stock
screens' look. To restyle it, copy `Extensions/prisx/tips/ui/tips.pxui`
into your project (or write your own TSX) and name it in `prismatix.json`:
`"uiEntryPoints": {"tips": "Content/UI/Tips.tsx"}`. The pack publishes,
under `ext.tips`:

| Path | |
|---|---|
| `ext.tips.categories` | the tabs: `key`, `text`, `open` and `total` (a label's `template="{item.open} / {item.total}"`; `count` is the same as text), `unread`, `selected`, `rect`; a button runs `{id: "tips.category", arguments: {id: "$key"}}` |
| `ext.tips.entries` | the category's entries, a page at a time: `key`, `text` (？？？ while locked), `enabled`, `unread`, `selected`, `rect`; `{id: "tips.select", arguments: {id: "$key"}}` |
| `ext.tips.hasPages`, `ext.tips.page`, `ext.tips.pages` | the page buttons (`{id: "tips.page", arguments: {delta: 1}}`) and the page of all (`template="{ext.tips.page} / {ext.tips.pages}"`; `ext.tips.pageText` is the same as text) |
| `ext.tips.unlockedCount` | entries and profiles unlocked (the quick menu button shows when it is `> 0`) |
| `ext.tips.hasSelection`, `ext.tips.isEntry`, `ext.tips.isProfile` | what the detail shows |
| `ext.tips.title`, `ext.tips.categoryName`, `ext.tips.body`, `ext.tips.picture`, `ext.tips.hasPicture`, `ext.tips.noPicture` | an entry |
| `ext.tips.caption`, `ext.tips.portrait`, `ext.tips.hasPortrait`, `ext.tips.facts` | a profile; each fact has `label`, `text`, `known`, `unknown`, `rect` |
| `ext.tips.heading`, `ext.tips.closeText`, `ext.tips.emptyText`, `ext.tips.emptyCategory` | the screen's words in the player's language |

`rect`s are in the game's pixels for a screen designed at 1920 × 1080. The
manifest declares every path (`uiData`), so `validate` checks a screen's
bindings against them. The words are the manifest's `strings`
(`ext.tips.*`): `prismatix l10n export` lists them for translators, and a
translation in the game's locale documents wins.

## Commands and Actions

| Command | | Parameters |
|---|---|---|
| `[tips.unlock entry=…]` | 解鎖 TIPS / 解锁 TIPS / TIPS 解放 / Unlock TIPS | `entry`; `notify` (default true) |
| `[profile.reveal character=… fact=…]` | 人物檔案 / 人物档案 / 人物紹介 / Reveal profile | `character`; `fact` (optional); `notify` (default true) |
| `[tips.open]` | 開啟 TIPS / 打开 TIPS / TIPS を開く / Open TIPS | `entry` (optional) |

| Action | |
|---|---|
| `tips.browse` | opens the TIPS screen (for menus and the title) |
| `tips.category`, `tips.select`, `tips.page` | the screen's own buttons |

An entry, profile or fact id the file does not have is an error naming it,
which `prismatix run` and Studio's 試玩 show at the command's line.
