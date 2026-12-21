# Changelog

All notable changes to the published PrismatiX packages (`@prisx/prismatix-cli`,
`@prisx/prismatix-authoring-sdk`, `@prisx/prismatix-runtime`, the per-platform
`@prisx/prismatix-native-<platform>-<arch>` runtime packages and
`@prisx/prismatix-web-player`) are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). While the major
version is 0, a minor release (0.x.0) may break authoring APIs and is a new
release line; patch releases within a line stay compatible.

The packages always carry the same version and pin each other exactly.

## [Unreleased]

The first release; nothing has been published yet. Everything below is what
it contains. Platforms, verification status and known limitations are in the
draft release notes, [docs/releases/0.1.0.md](docs/releases/0.1.0.md).

### Packages

- `@prisx/prismatix-cli`: the `prismatix` command. It installs the native Player,
  Packager and Preview Host for the machine from one of
  `@prisx/prismatix-native-win32-x64`, `-win32-arm64`, `-linux-x64`,
  `-linux-arm64`, `-darwin-x64` and `-darwin-arm64` (exact-version optional
  dependencies), and names the missing package when there is none.
- `@prisx/prismatix-web-player`: the experimental Web Player, added on demand
  (`prismatix add web-player`).
- `@prisx/prismatix-authoring-sdk`: Story compiler, validators, the JSX runtime for
  TSX screens and the editor APIs below.
- `@prisx/prismatix-runtime`: types and a thin facade for runtime extensions.
- The WASM Preview, the Preview PrismatiX Studio draws a project in, is a
  release asset (`prismatix-wasm-preview-<version>.tgz`, in `SHA256SUMS`),
  built at the release commit; its `preview-contract.json` names the version
  and commit, which the release checks.

### Story language (`.pxstory`)

- Dialogue, speakers, characters with expressions and layered portraits,
  labels and scenes, conditions, variables, macros, input prompts and
  credits. Indentation never means anything; `prismatix format` lays a Story
  out canonically.
- Choices: an option's lines run when it is picked, then the story goes on
  after `[endchoice]`; `- text -> label` jumps for long branches; choices
  nest. Options can be conditional, or greyed out with a reason
  (`if <condition> else disabled "reason"`). Timed choices
  (`[choice duration=5s default=2]`) pause while a menu or the backlog is
  open or the window is in the background, and players can turn them off.
- Calculations: `[set gold = gold - price * 2]`, the same grammar in `[if]`,
  and `random`, `chance`, `min`, `max`, `abs`, `floor`, `ceil`, `round`.
  Random numbers come from a seeded generator kept in saves and rollback;
  whole-number overflow is an error. `[var speed=1.0]` is a number.
- Lists and tables (`[var 所持品=[]]`, `[list.add]`, `[table.set]`,
  `count()`, `has()`, `pick()` ...), `[for item in list]` loops and
  `[while]` loops with `[break]`/`[continue]`; a runaway loop stops with its
  line named.
- Subroutines with typed parameters and results:
  `[call price item="sword" -> cost]`, `[return value]`, `[local x=0]`.
- Values in text (`{gold * 2}`), conditional text (`[if x]...[else]...[/if]`),
  `[u]`, `[s]`, `[link=...]` (tips, Actions, allowed web addresses or an
  extension's `text.link` event), and `[[`/`{{` for a literal bracket.
- Click waits inside a line (`[w]`), lines that go on by themselves
  (`[nw]`), `[extend]` to continue the message on screen, and `[wait]`.
- Names in any language (`*公園`, `[var 好感度=0]`), read in NFKC like
  Python and Ren'Py; invisible characters and look-alike names are caught.
- Typed macro parameters (`name:text`, `number`, `character`, `a|b|c` ...):
  your own commands. The comment lines above `[macro]` are its description,
  its fields' descriptions (`; 誰：登場的角色`) and labels in the Studio's
  languages (`; 誰@en: Who`, `; @en: Character enters`), which editors show
  as a block with pickers. `extractStoryCommand` turns selected lines into
  such a command and a call that does what they did (lifting values from
  built-in, extension and author commands and `[call]`s, one parameter per
  character however it is spelt); a misspelt call
  suggests the command. Source maps say which command lines each operation
  runs in (`macroFrames`), so debuggers step into commands.
- Stable save identities: every executable line keeps an ID in
  `.pxids.json`, so saves survive edits, reordered options and moved blocks
  (`prismatix ids --sync`). Formatting, line endings and a BOM never change
  an ID. A Story replaced as a whole gets new IDs with `ids --sync --write
  --accept-removals` (lines that read as before keep theirs); only the Story
  and its sidecar decide, never what `.prismatix` keeps.
- Every diagnostic has a hint showing the line to write, including the
  common habits from Ren'Py and KAG; warnings catch input-method slips such
  as full-width brackets.
- Pictures not drawn yet: while writing, a missing background or character
  is a warning and the game draws a labelled stand-in. Release builds refuse
  it.

### Stage, transitions and motion

- A custom effect that reads `input.uv` but not `input.color` drew one
  colour over the whole screen on Direct3D 12 (Windows): the Packager
  dropped the unused colour input, so the texture coordinate arrived in the
  colour's place. The colour input now always keeps its place in DXIL;
  Vulkan, Metal and the Web were not affected. Found by playing an
  extension's transition in a real run.
- Transitions on `[transition]`, `[bg]`, `[show]`, `[hide]` and `[face]`:
  `dissolve`, `fade` through a colour, `slide-*`, `push-*`, `wipe-*`, `wipe`
  through a rule image (seven CC0 rules included), `pixellate`, `none`, and
  a default with `[transition.default]`. They run on every graphics tier,
  start once the new picture is ready and advance on real time.
- Named positions (`far-left` ... `far-right`, `offstage-*`); characters
  shown without one share the stage and make room automatically
  (`[arrange off|on]`). `z=`, `flip=`, and `[move name position]` with
  `duration=` and `ease=`.
- Automatic direction, on unless a project says otherwise: the speaker in
  focus and the others a little dimmer, entrances and exits by side, a new
  background settling in and a gentle lean towards someone joining a scene,
  expressions that cross-fade without turning see-through. `[direction
  off|on]`, `focus=`, `camera=`, `motion=`, `@name[direction=off]` for one
  line, `"player.direction"` per project; explicit staging and the reduced
  motion setting take the automatic part away.
- Stage dressing in one line each, the same on every graphics tier and on
  the web: `[particles snow|rain|petals|dust|embers]`, `[tone evening|night|
  sepia|memory|gray]` or `color=`, `[mask vignette|memory|scope|keyhole]` or
  `image=`, `[letterbox on]`, `[curtain on]`, and `[caption]` place cards and
  subtitles; saved, kept by rollback and finished at once while skipping.
  Evening reads as a low sun and sepia and memory as old and faded on every
  tier; under letterbox the stock window becomes a film subtitle in the
  bottom bar; captions fill in `{values}` and tags, keep clear of the
  message window and of the HUD's notices (a caption that would stand on the
  stock top-left notice plate, or the Starter's top band, sits just below it)
  and are read by screen readers and self-voicing.
- Depth and a 2.5D camera: `[depth bg far]` places the background,
  characters, image layers and particles at a distance (nothing changes at
  rest); `[camera push-in hero]`, `pull-back`, `pan-*`, `rack-focus`,
  `sway`, `still` and `reset` are named moves, and `[camera rotate= focus=
  blur= sway=]` sets roll, focus and depth of field by value, with
  `duration=`, `ease=` and `wait=` (a time alone also works:
  `[camera 300ms zoom=1.2]`). Far layers move and grow less, near ones
  more and fade when the camera reaches them; the background keeps its edges
  off screen. Depth of field draws on every graphics tier and in the Web
  Player (sharp, with one log line, where a renderer has no render
  targets). Saved with moves in progress, kept by rollback, landed by
  skipping, still under reduced motion. Extensions have
  `ctx.stage.cameraTo`, `cameraMove`, `depth` and `cameraView`; journeys
  read `state.stage.camera`, `depths` and `depthOfField`.
- Performances (演出): `[perform impact koharu]` plays a named timeline of
  stage commands, each at its own time, as one Story command that waits for
  the end (`wait=false`: once the last step has started). Stock:
  `impact`, `heartbeat`, `reveal`, `flashback-in`, `flashback-out` and
  `tension`; a project adds its own in `.pxperform` files
  (`storyPerformances`), whose steps are `[camera]`, `[shake]`, `[flash]`,
  `[tone]` and other stage commands with `%parameters`. A performance is
  its steps written out, so saves, rollback, skipping, auto mode and reduced
  motion treat it as those commands; the Preview jumps past it with each
  step at its end. `storyPerformanceList()` gives editors the names,
  descriptions and parameters in four languages, `findStoryPerformanceUses()`
  every use of one to rename it; a misspelt name is told the nearest one.
- GPU stage with effects, camera motion, layered portraits and timelines
  (`.pxtimeline`; `.pxanim` files also play).
- Saves and rollback keep moves in progress; a save made during a
  transition loads the finished picture.

### Audio and video

- Music: `[bgm intro then loop]` with no gap; sample-accurate loop points
  from Ogg Vorbis, Opus and FLAC comments, a WAV `smpl` loop or the line;
  `[bgm.queue]`, `[bgm.next]`, `[bgm.pause]`, `[bgm.resume]`. Saves keep the
  queue; rollback returns to the exact sample.
- Voice, sound effects and MP3 (built-in decoder). Video through FFmpeg on
  every core.
- `prismatix inspect-audio` shows the loop points the Player will use.

### Text

- Text layout with bidirectional text, line breaking and ruby; a glyph
  atlas for plain text; the typewriter reveals a line in its final layout.
- Text effects on `Text` and `RichTextLabel`: shadow, gradient, faux bold
  and italic, outline up to 12 px.
- `nameStyle` per character: the speaker name's colour, gradient, outline,
  shadow, font and name-plate picture. A screen's `Speaker` label with
  `keepColor` keeps its own colour (and gradient) for every speaker, for a
  name plate that only one colour suits.
- Each language draws in its own font: `create`, the importers and
  `prismatix add fonts` install Noto Sans TC, SC, JP or KR (variable fonts,
  OFL) first in the locale's font chain; reading text uses Regular, names
  and headings Bold.
- The click-wait mark sits after the last glyph (`"player.clickWaitMark":
  "corner"` keeps it where the HUD puts it).
- Text that fits its box: `Text`, `RichTextLabel`, `Button` and
  `TextureButton` take `minFontSize` (shrink to the largest size that fits,
  down to this), `textOverflow` (`"clip"`, the default, or `"ellipsis"`) and
  `maxLines`. Wrapped text, ruby, inline styles, text tags and vertical text
  fit as drawn; a cut never splits a grapheme; a typewriter never changes the
  size. The stock title, HUD (name plate, chapter notice, quick menu,
  choices), Save and Load, Settings and Backlog, the default title and the
  templates' title screens use it, so long English and Japanese strings no
  longer spill. The QA Player's `controls` reports each fitted control's
  `fit` (`fontSize`, `cut`, `shownText`).

### UI and screens

- A screen the Story opens over the HUD (`[ui route=chapter operation=push]`,
  a chapter card) shows `chapter.title` of the `[chapter]` just run; it was
  set only when the next line showed, so the card opened empty. Its
  `overlay.close` button, Escape and a right click go back to the HUD (they
  did nothing, and the player was stuck), and as the Story's first command
  it shows (starting the game replaced it with the HUD). In the Player, the
  Preview Host and the WASM Preview.
- A button whose action replaces its own screen (an extension's command
  opening a screen, a route change) no longer touches the destroyed button
  afterwards: a replaced screen is kept until the next frame. Seen as a
  heap-use-after-free under AddressSanitizer and an occasional crash on
  Linux.
- `validate` refuses a control whose action nothing has (`nosuch.act`):
  `PXBUILD1079` names the element, points at its TSX line and suggests the
  nearest known action (the Player's, the UI runtime's, the extensions' and
  the project's `authoring.actionContract`). It was accepted and did nothing
  when pressed.
- A diagnostic about a screen's element carries `element: {id, name?}` (a
  new optional field of `AuthoringDiagnostic` and of `validate --json`
  lines), for TSX screens and screens made in the Studio alike.

- `validate` checks where `story.start` and `replay.launch` buttons start the
  Story: a scene of the story index, `scene:label` for a label in it, or a
  label as written, on `onClick` and in behavior graphs. A target nothing has
  is PXBUILD1078, naming the closest scene (`story.start chapter3`: did you
  mean chapter2?) or the missing label; an argument filled in per item is
  checked when the button runs.
- Screen previews show values, not `{…}`: Story variables at the Story's
  current values once the Preview has run it to a line, before that the
  sample data's new `variables` (else the declared defaults); extension data
  as the loaded extensions publish it, else the sample's `data` (`ext.*`).
  WASM Preview (`uiSampleData`) and the native Preview Host (`applyUiScene`
  `sampleData`, `sampleDiagnostics`), whose one-screen preview now binds
  `vars.*`, `ext.*` and `ui.locale` at all.
- `[notice 獲得了鑰匙]` (顯示提示 / 显示提示 / 通知を表示 / Show notice): a
  short HUD notice from the Story on the `notice.text` channel, `duration=`
  2.5s by default, filled in and translated as a line; a seek, load or
  rollback does not show it again. Player, Preview Host and WASM Preview.
- Catalogues: a project's items (places, people) in the game catalog's
  `catalogs` (id, name and description per language, picture, free fields);
  `[var 背包=[] catalog=items]` makes each of `vars.背包.items` carry its
  record (`id`, `name`, `description`, `picture`, `hasPicture`, `known`,
  `fields.*`) in the player's language, so an inventory screen needs no
  script; pictures ship with the game; `validate` checks the references.
- Text with values on any label, updated live: `template="日期：{日期}"`
  (`{name}` a Story variable, `{a.b}` any UI data path, `{gold:,.2}` a
  formatted number, `{x:.0%}` a share), localised through `textKey`
  (`strings[textKey]` is the template in that language); `validate` checks
  the placeholders. A bound number shows as text with `format` (`decimals`,
  `grouping`, `scale`, `prefix`, `suffix`), with the thousands and decimal
  separators of the player's language (`ui.locale`). Both work in list items.
- Story numbers with a range: `[var 體力=80 min=0 max=100 clamp]` (in
  `game.pxgame` `minimum`, `maximum`, `clamp`); `clamp` keeps every value
  set inside it. Screens bind `vars.<name>.percent` (0 to 1 across the range),
  `.minimum` and `.maximum`; `ProgressBar` takes `minimum` and `maximum`
  (runtime properties or bindings), keeping a value bound before its range.
- `vars.<name>.empty` (Bool) for lists, tables and text variables.
- `story.start` (`actions.story.start("scene")` or `"scene:label"`) starts
  the game at any scene or label; it and `replay.launch` now find a
  multi-scene project's scenes and labels by the names the compiler gives
  them instead of failing with "story entry label does not exist".
- UI binding paths and `player.uiData` keys take names in any language,
  so a screen binds `vars.學力.text` for a variable named 學力.
- Export logs: the stock settings' **Export logs** (`logs.export`) saves
  the recent logs and crash reports in one text file the player can send
  (home folder written `~`, nothing uploaded): Downloads or Documents on a
  computer (and the folder opens), the app's shared folder on Android, a
  download on the Web. After a crash the title offers it once
  (`system.crashReport`, `logs.dismiss`). Four languages; the template's
  and the Starter's title and settings carry it.
- Every Story variable is UI data on any screen, the HUD included, in the
  Player and both Previews: `vars.<name>` (number as Number, text as
  String, flag as Bool), `vars.<name>.text`, and for lists and tables
  `vars.<name>.items` (`{key, text, value}`) and `.count`; `validate`
  checks `vars.` bindings. `player.variableNotices` shows a HUD notice when
  the Story changes a variable (text per language, `{value}`, `{old}`,
  `{change}`, `when` change/increase/decrease), never after a load or
  rollback. The SDK exports `storyVariableUiPaths` for editors. A
  variable's value (`vars.<name>`) follows every change, load and rollback
  while a screen also binds its `.text` or `.percent`; it used to keep its
  first value there, so meters, `format`, `{name:spec}` templates and
  conditions on it stood still (`PrismatiX.Unit.UI.StoryVariableData`).
- A Story line may open with any text tag it also closes:
  `[shake]Earthquake![/shake]` and an extension's `[bounce]hop![/bounce]`
  are text, where they were read as commands. `[shake]text` without the
  closing tag says how to write it; an extension text tag named like a
  Story command is refused (`PXSDKSEM1143`).
- Screen conditions on numbers: `visibleWhen="vars.coins > 0"`,
  `enabledWhen="vars.coins >= vars.price"` (`==`, `!=`, `<`, `<=`, `>`,
  `>=`; a number or another path), written as a binding's
  `compare: {op, value | path}`. They follow every change, a load and a
  rollback, in the Player and both Previews, and in list items
  (`item.<field>`). `validate` checks them (`PXSDKSEM1327`, `PXBUILD1109`)
  and says to compare a number variable bound alone to `visible` or
  `enabled` (`PXBUILD2109`), which the Player drops with only a run-time warning.
  `parseUiCondition` reads the text form.
- A field of an extension's data file can be chosen from another file's
  records: `optionsFrom: {data, pointer, key, label}` on the field in the
  `data` entry's schema, checked by `validate` (`PXSDKSEM1148`);
  `dataFieldOptions` gives the choices. The phone pack's group members are
  chosen from its contacts.
- `extension inspect --json` says whether this engine runs the
  extension's API line (`api.status`: `accepted`, `tooNew`, `tooOld`,
  `invalid`, `unspecified`, with `oldest`/`newest`) and which experimental
  members it uses (`experimental`: `{member, path, line}`), which `pack` now
  records in the package's `pxext.json`; `displayNames` and `descriptions`
  are top-level too. An `apiVersion` before `0.1` is refused by the Player
  and `validate` (`PXBUILD1015`).
- A screen previewed with sample values (the WASM Preview and the Preview
  Host) keeps showing them after the Story has played lines; the Story's
  values fill the variables the sample does not name. They used to be
  dropped once the first line was shown.
- A locale's translated-line keys (`story-<id>`) are no longer published
  as screen strings, so the Player, the QA Player and both Previews stop
  logging a false `PXUI2102` for each of them.
- docs/extensions.md says honestly how far extensions reach: a table of
  every built-in Story command and what an extension uses to do the same
  (28 fully, 28 in part, 16 not yet; the rest are the Story's own control
  flow), kept true by a test that fails when a built-in command or
  parameter appears without a row or a row names a call the public API
  lacks. `[bg]` and `[bgm]` re-expressed on the public facade alone are
  played against the built-ins and leave the same game, saved, loaded and
  rolled back (ctest `PrismatiX.Player.FacadeBuiltinsJourney`). The gaps an
  outside test game found are listed with them.
- The HUD's music title names the track the music bus plays, so music an
  extension plays with `ctx.audio.playBGM` is announced like the Story's
  `[bgm]` (it used to show only the Story's).
- Extension manifests give a `uiData` path's description, and a data file
  field's label and description, in each editor language (`descriptions`
  on a `uiData` path; `labels` and `descriptions` beside `title` and
  `description` on a field's node in a `data` schema), like `displayNames`;
  `validate` checks the field texts (`PXSDKSEM1149`). `extension inspect
  --json` returns them (`uiData`, and `data` with each file's `fields`),
  with or without `--project`; `dataFieldTexts` in the authoring SDK.
- An extension whose declared data file the game lacks no longer stops the
  Player: the file reads as its declared `default` (`ctx.assets.exists` is
  true, `readText` returns it) with one warning, `PXJS7002`, and every
  `uiData` path it declares holds its type's empty value until it publishes
  one, so a screen bound to it shows that instead of failing on `PXUI2116`
  (which closed the Player and the QA connection with it).
- The startup screen new projects start with (and the Starter's) is the
  logo drawn in time with the startup chime it now plays, on pure black
  with nothing but the logo's own parts: the X in two pen strokes on the
  chime's two strikes (each stroke an image of the logo's X cut by stroke
  by `scripts/generate-splash-strokes.mjs`, so the first is whole across
  the crossing, with a black cover sliding down it), the letters appearing
  nearest the X first and drifting out to their places, the star turning
  into place, the logo still, then the letters and the star fading before
  the X. It runs 3.7 seconds (`minimumDuration`), built only from the typed
  UI animation API and the logo's own pixels (docs/ui-reference.md, "How
  the logo splash is made"); the cue times are tested against the sound's
  measured strikes, and the settled frame is the logo image pixel for
  pixel, as is the reduced-motion frame.
- UI tweens take `easeOutCubic`, `easeOutQuint` and `easeOutExpo` besides
  the quadratic `easeIn`, `easeOut` and `easeInOut`, `linear` and `step`
  (`ui.schema.json`, the TSX `tween`/preset `ease`, the Player and both
  Previews).
- Screens in TSX: title, HUD, save/load, settings, backlog, gallery and
  custom routes, from typed components and typed Player actions (`validate`
  rejects a misspelled action). Nine-slice skins, transitions, hover scaling
  and data bindings. `create --template adv` or `prismatix eject ui` gives
  editable copies of the stock screens.
- Buttons have pressed and disabled looks (`pressedBackgroundColor`,
  `disabledTextColor`, ...; a styled button presses a shade deeper without
  them; a disabled caption without `disabledTextColor` is its own colour at
  `disabledOpacity`, the same in every drawing path). Keyboard or gamepad
  focus shows the hover look, background, border and caption colour alike,
  as a TextureButton shows its hover skin. A screen naming stock words an older engine lacks keeps its own text
  (`PXUI2124`) instead of failing.
- Stock screens in English, Traditional and Simplified Chinese and Japanese,
  following the player's language (`ui.<key>` overrides any word).
- A binding in an item template whose value has the wrong type (a condition
  on a text field) is left out with a warning (`PXUISTUDIO2146`/`2147`); the
  screen shows and the game goes on. The same holds outside item templates:
  a control's condition or value of another type, or an unknown formatter,
  leaves that one binding out with a warning (`PXUI2117`/`2118`/`2119`).
- Save slots in `saveLoad.slots` carry `isQuick` and `isAuto` (booleans for
  conditions) and `groupLabel` (the QUICK / AUTO tag in the player's
  language), so a screen's own slot look can show the tag; the build's
  check of a screen's item bindings knows them (it rejected them with
  `PXBUILD1102`).
- A Licences screen that reads the game's `Notices/`, opened from the stock
  title and settings; `pack` warns when nothing opens it.
- The stock HUD: a message window that fades in from the picture and is
  deep enough under the words that a white sprite or sky stays a quiet dark
  grey behind them (dialogue at least 11.7:1 over white), a name plate, a
  soft shadow under the name and the line, dialogue at 36 px with 1.5 line
  height (at 1080p), a click-wait mark that bobs gently (still with reduced
  motion), the quick menu on the name's row marking Auto and Skip, WCAG AA
  contrast, a timed-choice bar, greyed-out options with their reason, styled
  option text, and notices and chapter titles on a plate in the name plate's
  style that slides in at the top left.
- `RichTextLabel` takes `lineHeight`, line to line as a multiple of the
  font size.
- The stock Save and Load screens: slots with the save's picture, number
  (QUICK and AUTO tags), date and time, chapter and the line on screen; an
  outlined empty slot and a numbered plate for a save without a picture;
  page tabs; hover, pressed, focus-ring and disabled looks; a question
  before saving over a save; delete mode with its own question
  (`saveLoad.deleteMode`). `saveLoad.slots` items gain `date`, `chapter`,
  `line`, `speaker` and `group`, read from every save, old ones included.
- Accessibility: accessibility adapters, self-voicing, text scale and a
  setting to turn timed choices off.
- Keys: named input actions in `Content/game.pxgame` (`inputActions`) set
  default keys and wheel gestures, open a screen by route or run a UI
  command; players rebind them in settings.
- `validate` accepts what the Player shows: a text template in a list
  item (`template="{item.open} / {item.total}"`, or a fixed word with
  `textKey`) was refused (`PXSDKUI1193`), and a screen binding an
  extension's own `strings` (`textKey="ext.tips.button"`) was reported as
  data nothing publishes (`PXBUILD1100`).

### Saves, rollback and updates

- Save/load, backlog, galleries and replay. Saves are encrypted with the
  game's own key (docs/shipping.md says what that protects).
- Rollback, with a `[nw]` chain as one step. A step is kept as the change
  from the step before (about 4 to 8 KB in memory instead of a 28 KB
  snapshot). A save keeps the last 24 steps (`player.rollbackStepsInSaves`,
  0 to 64), so a loaded game rolls back past the save, across choices and
  language switches; in an updated Story a step whose line is gone is left
  out. Clicked past a line while what follows it still plays (a
  performance, a wait), rollback first returns to that line, with the stage
  as it was when it showed.
- Every release of a game loads the saves of every earlier release; declared
  migrations run. A save whose line an update removed continues a little
  earlier with a short notice; saves inside subroutines and at menus follow
  edits and language switches.
- Updates: a cumulative `Package/updates/update.pdx` built with
  `create-overlay`, plus any number of optional packs (later layers win;
  `--optional-pack <id> on|off`). Overlay signing is optional
  (`--publisher-key`).
- Tools: `inspect-save`, `verify-package`, `plan-patch`, `verify-overlay`,
  `overlay-keygen`.

### Localisation

- Translated Stories per locale; switching language at any time rebuilds the
  message on screen and keeps the place, also inside subroutines, with the
  stock HUD or a screen of the project's own (the text cache is emptied
  without reading the keys of freed entries, which crashed the Player).
- The Player's own notices and stock labels in English, Traditional and
  Simplified Chinese and Japanese, chosen by the locale as CLDR does; a
  locale's own strings win.
- `create --locale` writes the sample story in Chinese, Japanese or English.
- Translation by line ID (`prismatix l10n`, docs/localization.md): `add`
  sets up a language (one Story plays in every language, its lines translated
  in the locale's `strings`); `export` writes every Story line, choice option,
  UI string and extension string as CSV, XLIFF 1.2 or XLIFF 2.0 with the
  speaker, the lines around it, its choice menu, the screen's character limit
  (`localization.maxCharacters`), protected tags and placeholders, and its
  state (translated, stale with the old source and translation, missing; new
  or changed since the last export); `import` checks each line (IDs,
  placeholders and inline conditions kept, no new tag, tags in order, the
  limit) and reports what is wrong and what to do (`PXL10N1101`-`1105`,
  `PXCLI1707`-`1709`), stores the good ones as the Player reads them, finds a
  line whose ID changed by its text, and marks a translation stale when its
  source changed; `status --json` counts translated, stale, missing and
  orphaned per language and file. `validate`, `dev` and `build` warn
  (`PXCLI1710`) about languages with untranslated lines.
- A line with no or an empty translation shows in the source language, and a
  UI string a language lacks shows the source language's (a development
  Player says how many, `PXPLAYER5034`): never an empty box.
- Voice by line ID: a line plays `Content/Audio/Voice/<line ID>.ogg` (or
  `.opus`, `.wav`, `.mp3`), a language's own set in
  `Content/Audio/Voice/<locale>/` first; the folder ships whole. `prismatix
  voice script` writes each character's lines with context, `; voice:`
  direction notes and the file to record (CSV, or a page to print); `voice
  check` reports missing, orphaned and duplicate recordings and ones that are
  silent, clip, start or end with long silence or differ in sample rate.
- `prismatix build --pseudo-localize` shows every line, option, caption,
  notice, reason, character name and UI string accented and about 40% longer in every language, to find overflow before
  translating.
  Its accents are letters every bundled font draws (Latin-1 and the
  Vietnamese and pinyin letters of the Noto CJK fonts), so a packaged
  pseudo-localised game builds with the stock fonts (it failed `PXPKG1268`).
- Extensions declare their own UI text per language (`strings` in the
  manifest) and show it with `ctx.ui.text(key)`; games translate it with the
  rest.
- Captions, notices, the reason a greyed-out option gives and character names
  are translation units too (`l10n units`, `export`, `import`, `status`,
  `build --pseudo-localize`; kinds `caption`, `notice`, `reason`, `name`):
  a reason is keyed `<option's line ID>.reason` and the Player and both
  Previews show its translation; a name is keyed `character.<alias>`, listed
  under its `.pxcharacter` file, and the build writes the translated name into
  that language's lines. `l10n add` gives the new language the source
  language's `fontChain`: a locale without one drew no `[caption]`.
- A project without a story index plays its Story in every supported
  language.

### Extensions

- A project switches off what an extension puts in a slot: a `uiSlots`
  entry `{"slot": "hud.quick-menu", "extension": "<manifest id>", "off": true}`
  in `prismatix.json` (`Contracts/project.schema.json`); `validate` refuses an
  extension the project does not list or a slot it does not fill
  (`PXBUILD1147`). Experimental.

- `prismatix extension create <id> --template command|screen|hud|effect|text-tag|native`
  (`--native` for the last) starts a TypeScript extension made for one
  job, which plays as created: a Story command with a result, a screen
  that asks the Story's next `[choice]` (its buttons pick the options, so
  saves, loads and rollback keep it; stable calls only, so `validate`
  reports nothing experimental), an always-on element in
  the `hud.corner` slot, a Stage effect (`.pxeffect` and HLSL; `create`
  sets `"graphicsTier": "gpu-effects"` when the project has no tier, and
  names the change when it has another), a text tag,
  or a C library behind a named service with `PxPluginAbi.h` and a
  `CMakeLists.txt` that builds it into `native/<platform>/` on Windows,
  Linux and macOS. Labels and words in zh-TW, zh-CN, ja and en. ctest
  `PrismatiX.Player.ExtensionTemplates` creates all six, builds the
  library with CMake, validates, packs and plays them in the QA Player,
  and checks that `[wave]`, `[shake]` and the template's tag move their
  glyphs between captured frames while a plain line does not.
- The WASM Preview loads the extensions `project.pxproject` lists, in its
  order, as the Preview Host and the Player do, installed packages
  (`Content/Extensions/<owner>/<name>/`) included. It loaded only the
  manifests the apply named in `runtimeFiles`, sorted by path, and refused
  any outside `Content/Extensions/<file>`; a manifest `runtimeFiles` names
  that the project does not list is now refused (`PXWASM-SCRIPT-009`).
- The Preview (Preview Host, WASM Preview, Studio) says it loads no native
  library: a native extension's services are missing there and a request
  throws `PXJS7901` naming the Preview, where it reported a signature
  failure; `prismatix dev` warns once per set of native extensions
  (`PXCLI1617`).
- API stability you can see: every runtime export says `@since` its API
  line; a manifest's `apiVersion` ("0.1", written by `extension create`) is
  refused by an earlier Player and reported by `validate` (`PXBUILD1015`);
  `validate` and `pack` warn where an extension uses an experimental member
  (`PXCLIEXT2005`).
- Data for screens: a manifest's `uiData` declares the `ext.<name>.*` paths
  an extension publishes (type, a list's item fields); `validate` checks
  screens' bindings under a declared name (`PXBUILD1100`, `PXBUILD1102`) and
  `extension inspect` shows them (`uiData` in `--json`).
- Drawing inside the Stage: render nodes and raw meshes with `phase:
  "stage-back"` (over the background) or `"stage-front"` (over the
  characters) are drawn in Stage coordinates, moved by `[camera]` and
  `[shake]` and under the Stage's effects, in the Player and the previews.
- Line filters: `ctx.session.filterLines((line) => text)` (raw
  `Engine.FilterLines`) rewrites every Story line before the message shows
  it and the backlog keeps it, with its text tags kept (the backlog shows
  them still). It runs at once without engine access; saves and rollback
  keep what it gave, and a language switch filters the new language's line
  again. Filters chain in load order; one that fails leaves lines as they
  were (`PXJS7120`). Choice options, a greyed-out option's reason,
  captions and `[notice]` texts pass through the same filter, named by
  `line.kind` (`line`, `choice`, `reason`, `caption`, `notice`), kept by
  saves and filtered again on a language switch.
- A running game proves the facade end to end
  (`PrismatiX.Player.ExtensionRuntimeJourney`): an extension's
  `ctx.net.fetch` reaches a local HTTP server, its `stage-back` and
  `stage-front` drawing sits behind and in front of a character and
  doubles with `[camera zoom=2]`, and its filtered line shows in the
  message and on the backlog screen with the text tag drawn, not printed;
  its buttons in the `title.menu` and `hud.quick-menu` slots sit under Quit
  and left of the quick menu, and the HUD one runs its Action.
- UI slots (experimental): named places on a screen where an extension
  (manifest `slots`) or the project (`uiSlots` in `prismatix.json`) adds
  controls without replacing the screen. The stock screens have
  `hud.quick-menu`, `hud.corner`, `title.menu` and `settings.extra`; a
  screen of the project's own has the places it names (`slot:<place>`
  nodes, kept by `eject ui` and in the template title screen). The controls
  keep their actions, bindings, focus order and accessibility, and follow
  their neighbours in focus order. `stockUiSlots` in the authoring SDK
  labels the stock slots in four languages; `extension inspect --json` and
  `extension add` list an extension's slots; `pack` compiles them to
  `ui/slot-<n>.pxui`. Boxes gain `contentAlignment` (`Start`, `Center`,
  `End`), and `validate` checks an `HBox` or `VBox`'s `runtimeProperties`
  against its box's (it refused them all before, `PXSDKSEM1320`). Checked in the Preview Host (`scripts/test-preview-extension-screens.mjs`)
  and in a running game.
- An extension's own transition effect and its `ctx.audio.playBytes` are
  checked in a running game (`PrismatiX.Player.ExtensionEffectAudio`): the
  Packager compiles the effect from the extension's `effects`, the Player
  draws it where the screenshot expects it, and the generated WAV plays on
  the voice bus.
- Native code hands sound to the engine (ABI 1.2): `play_audio(host, bus,
  data, size, channels, sample_rate)` plays 16-bit PCM or a whole WAV, Ogg
  or FLAC file on the voice or sound-effect bus from the next frame, at
  that bus's volume, as `ctx.audio.playBytes` does. Thread-safe, needs
  the `audio` capability, never saved. Libraries built for ABI 1.0 and 1.1
  load unchanged.
- The network, off unless declared (experimental): the `net` capability
  with the manifest's `net.origins` (whole `https://` origins, at most 16)
  lets an async command or Action call `ctx.net.fetch(url, {method, headers,
  body})`, answered with `{status, ok, text, contentType, error}` and
  `json()`. `extension add` and `inspect` show the origins (`netOrigins` in
  `--json`) and an update that adds one asks again; other origins, cookies,
  credentials and Cookie/Host/Proxy-* headers are refused. The answer is
  journaled, so a load or rollback resumes with it instead of asking again.
  Windows (WinHTTP), macOS and iOS (`NSURLSession`), Linux (the system's
  libcurl, loaded on first use) and the Web Player (`fetch`, CORS applies);
  on Android, on Linux without libcurl and in previews the answer's `error`
  says it is not available. `inspect` lists where it works (`netPlatforms`
  in `--json`).

- Runtime extensions in JavaScript or TypeScript (`prismatix extension
  create`) run in a QuickJS sandbox: Story commands, Actions, events, saved
  state, logging, a seeded `ctx.random`, resource bytes, cancellation through
  `abortSignal`, and handler types generated from the manifest. Errors point
  at the `.ts` file and line in `run` and `test`.
- Extensions can bring screens (`ui.routes`: TSX in a project, compiled
  `.pxui` in a package; the project's own screen for a route wins), fill
  them with `ctx.ui.setData("ext.…")`, label commands and parameters in
  zh-TW, zh-CN, ja and en (`labels`, `descriptions`), and read the authored
  `label` of each choice option. A game gets an extension's screens scaled
  from their design size to its resolution, as the stock screens are.
- Extensions keep player-global values (`ctx.state.defineGlobal`: in the
  profile, like gallery unlocks, never in a save or rolled back), show a
  short HUD notice (`ctx.ui.notify`) and hear `state.restored` (`load`,
  `rollback`, `start`) to publish their screens again. A new game starts
  every extension's saved state from where its entry left it, not from the
  last game's.
- `pxext.json` names and describes a pack in the editor languages
  (`displayNames`, `descriptions`: zh-TW, zh-CN, ja, en), which registry
  search results, extension pages and static indexes carry; the official
  packs fill them and list preview `screenshots`.
- The Preview (native and WASM) jumps to a line after timed stage commands
  (`[camera]`, `[depth]`, `[move]`, `[anim]`, a tween, `[flash]`, `[tone]`,
  a transition, a `[perform]`) instead of refusing (`PXPREVIEW1704`): each
  lands at its end, the stage the same as playing through. Two animations of
  one target in a row both land while skipping, and a built-in command given
  typed numbers or switches in Runtime IR now uses them.
- A line the Preview (native and WASM) jumps to shows as it rests, as in
  the Player: the HUD's show transitions have ended (a message window that
  slides in was left translucent and low) and the wait mark follows the last
  character. Its stock screens use the project's UI font (`player.uiFont`,
  else its language's first font) instead of the built-in bold face. CI
  compares the WASM Preview's message window with the QA Player's.
- `prismatix dev` builds again at once when the project changes while a
  build reads it, instead of waiting for another save the watcher may not
  report: the Preview never stays on an older Story than the files. That
  build is set aside (`dev.rebuild` done with `superseded`), not an error.
- The Preview (native and WASM) knows the project's screens as routes and
  draws one where the Story or an extension opens it (Map select's map at
  the choice after `[map.open]`), and back to the HUD when it closes. An
  extension's screen plays there as in the Player: its buttons run the
  extension's Actions (TIPS), and under a story overlay (the phone) the Story
  runs on and a click no control takes advances it. The native Preview Host
  takes clicks as the request `pointerClick`.
- Official extension packs (`prisx/<name>`): Map select, a choice shown
  as places on a picture map; TIPS and character profiles, a glossary and
  profile pages the Story unlocks for the player; Phone messages, a chat app
  whose messages are the Story's own lines; Live2D (Cubism). They are
  ordinary extensions built against the released packages alone, in their
  own repository, [PrisX/prismatix-extensions](https://github.com/PrisX/prismatix-extensions),
  which packs them with an index for installers. This repository keeps a
  small sample extension (`extensions/samples/note/`) and the PSD import
  sample: `scripts/sample-extensions.mjs` refuses a sample that imports
  anything but the public packages' entry points or names a path outside
  itself, then packs, installs, validates and plays each one copied out of
  the tree; Windows CI plays their journeys in the QA Player on every push.
- The QA Player (`PrismatiXPlayerQA`, the Player with the test interface
  `prismatix test` drives) ships with each release as
  `prismatix-qa-player-<version>-<platform>.tar.gz`, to unpack beside the
  runtime's Player, so an extension or game author can play journeys
  without building the engine.
- `prismatix import psd <file.psd> --character <alias>`: an artist's
  layered PSD becomes the character's layered portraits (sets named
  `*name`, the `*face` set as expressions with blink and mouth frames,
  every outfit × face combination a `.pxportrait`, cropped PNG layers, the
  character file), with the engine's own PSD reader (`readPsd`,
  `psdToPortraits` in the authoring SDK).
- Awaited UI and Story flow (experimental): `ctx.ui.prompt(route)` shows a
  screen and waits until an Action answers with `ctx.ui.resolve(value)`
  (null when the screen closes otherwise); a command's return value goes to
  the Story's `[command ... -> name]` when its manifest declares `result`;
  `ctx.session.jump/call(label)` from a `"rollback": "boundary"` command
  moves the Story when it ends, and a label parameter (`editorHint:
  "target"`) is checked when the Story is built (`PXSTORY1207`-`1209`);
  `ctx.input.waitFor(actions)` takes the next press, never missing a
  one-frame one; `ctx.session.onLine` (`dialogue.line`) hears every line
  once, even several in one frame. All of them are saved, loaded and rolled
  back like the other engine waits (a value already given is replayed, not
  asked again); skip stops at a prompt. `ctx.ui.isOpen(route)` and
  `ctx.ui.closeModal(route)` close any open modal, not only the top one.
- Text tags that move or fade each glyph: `[wave]` and `[shake]` in any line,
  and an extension's own declared in its manifest (`textTags`: per-glyph
  `x`, `y` and `alpha` expressions of the glyph's index, the time and the
  tag's parameters), checked by `validate` and when the Story is built,
  evaluated natively in the message window and every `RichTextLabel` on
  every Player; reduced motion draws the text plain. The engine's own tags
  are declared the same way.
- `ctx.audio.playBytes()` plays a sound file held as bytes on the
  sound-effect or voice bus (never saved, journaled by digest), and
  `ctx.audio.voiceLevel()` gives the voice line's loudness for lip sync.
- An extension is self-contained: an `assets/` folder beside its manifest
  ships with the game and in its `.pxext` (`ctx.assets.path()` names its
  files wherever it is installed), and the manifest's `effects` bring
  `.pxeffect` render effects that join the project's, so Story
  `[transition effect=…]` and `[effect …]` name them.
- An extension declares the data files it reads (`data`: path, JSON
  Schema, default document, folder to ship); `validate` warns when one is
  missing (`PXBUILD1145`), `prismatix extension data [--init]` lists them
  and writes missing ones from their default, and the phone and TIPS packs
  declare theirs. The build ships a declared file with the folder it names
  (`include`), or alone, so `resourceIncludes` needs no entry for it:
  `extension data` reports it `included` and `--init` no longer edits
  `prismatix.json` (`updated` is empty).
- An extension command declares what a Preview does at it (`preview`:
  `"run"`, `"skip"`, or `{mode, effect, result}` with the effect it does
  not show and a stand-in for `-> name`). Without it the Preview passes a
  command its safety flags would refuse with a warning (`PXPREVIEW1706`)
  instead of making every later line unframeable, and a namespaced command
  no loaded extension declares is passed the same way. The official packs
  declare `"preview": "run"`.
- `ctx.extensions.has(id)`/`list()`, manifest `events` (`provides`,
  `consumes`) checked across the project (`PXBUILD1144`), layout helpers
  (`layoutRow`, `layoutColumn`, `layoutGrid`, `insetRect`, `placeRect`) and
  `tweenValue`. `ctx.ui.setData` keeps a JavaScript number a Number, so a
  `ProgressBar` bound to a path first written whole no longer fails, and an
  Integer property takes a whole Number. A failing `ctx.session.say` names
  the condition it misses. Builds rewrite a stale `prismatix-extension.d.ts`
  instead of warning (`validate` still warns, `PXCLIEXT2003`).
- `ctx.session.say` works before a command handler's first `await` right
  after a choice, a timer or the previous command (it failed with
  `PXVM7602` there, the Story still being in the wait it came from), and the
  line survives save, load and rollback.
- A replay that makes a different engine call than the handler first made
  (`PXJS7515`) says which call (its number, the call replayed and the one
  recorded, with arguments) and that a replayed handler must repeat its calls;
  the message was cut at 256 bytes before it got there.
- A data file's field naming a project file elsewhere (a picture under
  `Assets/`) ships the files it names when its schema node has
  `resourceFilter` (`"image/*"`); a path-shaped value in an unmarked field,
  naming a file nothing else ships, is a warning (`PXBUILD1148`).
- A load or rollback replays the saved extension handlers after the saved
  `ctx.state` is back, so they read the values the save kept (they read the
  state being left before), and puts it back again afterwards.
- A command, Action or listener that throws fails the `prismatix test`
  journey it happened in (`export const allowScriptErrors = true` accepts
  it) and shows on screen in `prismatix run --dev`; a module in
  `tests/journeys` without a default export is a helper, not a journey.
- Story overlays (`ctx.ui.defineOverlay`): an extension's screen shown as a
  modal that takes the HUD's place while the Story keeps running beneath
  it (clicks, auto, skip, rollback, menus work as on the HUD).
- Raw drawing (experimental, every Player including the Web Players):
  meshes, textures, render targets, masks and GPU node effects, under
  per-frame budgets.
- Native extensions: signed C ABI libraries per platform (desktop x64 and
  arm64, Android arm64), with files the game's maker supplies (such as
  Live2D's Cubism Core) copied in at pack time.
- Studio extensions: a Studio side with asset types, inspectors, parameter
  option providers and importers, under `project.read`/`project.write`
  permissions. An extension can be game-only, Studio-only or both.
- Sharing: `extension pack` writes a reproducible `.pxext`; `add`, `remove`,
  `update`, `outdated`, `verify`, `inspect`, `search`, `info`, `publish`,
  `yank`, `registry` and `keygen`. Installs are hashed into
  `prismatix-extensions.lock` and run nothing. The default registry is
  `https://illyasviel.dev` (`extension registry none` turns it off).
- Extensions declare `requiredEngineVersion`, for example
  `">=0.1.0 <0.2.0"` (what `extension create` writes).

### Command line and authoring loop

- A UI check about one element names it: `validate`, `build` and `dev`
  add the element's name to the message and point at its line in a TSX
  screen (a screen made in the Studio: its name), where they gave only the
  node's id; the id stays in `details`. Property checks name the property
  (`UI property bogus is not writable`). A binding the Player cannot make
  says which screen, element and property.
- `build --pseudo-localize` pseudo-localises the Player's stock screen
  words too (title, settings, save and load, HUD buttons); the SDK exports
  them (`stockTexts`, `stockText(key, locale)`), generated from the
  engine's `StockText.h` and checked by `contracts:check`.
- `l10n units` lists every translation unit with its state as JSON and
  writes nothing; `l10n export --no-record` leaves the last-export record
  alone; `l10n import` problems carry their line `id` (in the diagnostic
  and in the result's `problems`), and `--clear-empty` lets an empty cell
  remove a translation.
- `create` (pnpm or npm, `--template minimal|adv`, `--empty`,
  `--placeholder-art`), `dev` (live Preview; keeps its place on text-only
  edits), `validate`, `build`, `run`, `pack`, `release`, `test`, `format`,
  `ids`, `add character|scene|fonts|platform|web-player`, `eject`, `import`,
  `ui compile`, `extension`, `doctor`, `completion`, `help`, `version`.
  `create` and `add` find pnpm in every shape a PATH holds it on Windows
  (`pnpm.exe`, npm's or Corepack's shim, pnpm's own global bin under
  `PNPM_HOME`), and name a shim whose target is missing.
- Play fast: `run --dev` plays from the project folder without packing, skips
  the build when nothing changed, and `--reuse` reloads an open game in about
  70 ms; `run --at chapter2:120` opens the game at a line.
- `prismatix doctor` checks Node.js, package managers, runtimes, signing
  tools, disk space and Windows long paths, each with a fix.
- Did-you-mean for commands and options, `help workflows`, shell
  completions, documented exit codes, NDJSON progress with `--json`, and
  `docs/cli.md` generated from the CLI's own specification.
- `@prisx/prismatix-cli/api` runs CLI commands inside a long-lived process; a
  project's pinned CLI takes over from the global one.
- `prismatix extension pack` (and the other `extension` commands) name a
  screen's or script's own error with its file and line, where they said
  only that the type check failed.
- QA: `prismatix test` drives a QA Player with journey scripts (`click`,
  `jump`, `choose`, `screenshot`, `setting`, `rollbackStats`).
- Profiling: `--profile-trace` writes Chrome trace-event JSON;
  `player.framePacing` controls the frame rate and idle sleep.

### Importers

- `prismatix import renpy`, `import kag` (KiriKiri KAG3, TyranoScript),
  `import artemis` and `import screenplay` (a writers' Markdown draft).
- Imports keep names in any language. What cannot be translated faithfully
  stays untranslated and is listed, with the reason, in the conversion
  report.

### Editor support (PrismatiX Studio, VS Code)

- The native Preview Host's `uiRuntime` debug event lists the previewed
  screen's controls as they show (`uiControls`, `uiControlsTruncated`), and a
  property-only edit (a patch) no longer resets a bound property to its
  authored value: a bound text went blank and a condition on a number
  (`visibleWhen="vars.coins >= vars.price"`) showed its authored visibility
  after the edit. ctest `PrismatiX.Preview.ScreenValuesWhilePlaying` plays
  lines, then previews a screen with the line's values, the sample's over
  them and conditions comparing both.
- The WASM Preview's `uiLocale` shows a UI string the language lacks (or
  leaves empty) in the project's source language, as the Player does, where
  it showed an empty label; `PXWASM-LOCALE-003` (info) counts them.
- A journey's `advanceUntil` clicks past a line a command's handler shows
  with `ctx.session.say`, as a player does; it stopped there and timed out.
- `prismatix test` with `--data-root` reads each journey's own part of the
  Player log, so an earlier journey's script error no longer fails the
  journeys after it.
- The Previews' HUD music title follows the music bus as the Player's does
  (an extension's `ctx.audio.playBGM` too), named by the language's
  `bgm.<name>` string.
- The Packager's "staging directory could not be created" (`PXPKG1304`) and
  "output parent directory" (`PXPKG1301`) failures name the folder and the
  system's error number.
- `prismatix test`: a failed journey's result carries the end of what the
  Player wrote to stderr (`stderrTail`, also printed), so a crash or a
  sanitizer report is seen where the Player's own log stops (its last
  64 KiB).
- QA journeys: `px.controls()` says which control has keyboard and gamepad
  focus (`focused`); the TIPS journey moves focus onto its quick-menu button
  with Tab and the d-pad and opens it with accept.
- `@prisx/prismatix-authoring-sdk/story-syntax`: a lossless Story syntax tree that
  prints back byte for byte, re-parses only the edited lines and edits one
  block or argument keeping the author's spelling.
- Schemas and helpers for editors: `storyCommandSchema` (author macros
  included; every built-in command, argument and value, transition styles
  and `[act]` actions included, labelled in zh-TW, zh-CN, ja and en), `storyTextTags`, `storyExpressionFunctions`,
  `storyIndentationAfter`, `storyLineWith`, `diagnosticHints`, stage layout
  (`arrangeStoryStage`), `readAudioLoopPoints` and
  `synchronizeStoryIdentityMap`.
- `prismatix ui compile --json` with `--typecheck-only` and
  `--no-typecheck`.
- The Story debugger: breakpoints by file and line or by a line's save
  identity (with conditions), pause, continue, step to the next line, into
  and out of your own commands and subroutine calls, the call stack, every
  variable with its type and scope, setting one while paused, and watches at
  every stop. One protocol in the WASM Preview, the native Preview Host and
  the development Player of `run --dev`; a shipped game has no way in. The
  authoring SDK has the editor's side (`parseStoryDebugMessage`,
  `storyDebugExpression`); both are tested against one recorded session.
  Breakpoints belong to the debugger: sent before the story loads they wait
  (`pending`), and every apply or reload binds them again by itself (a
  `breakpoints` event says when that changed them, and `state` lists every
  breakpoint as bound, pending or unbound with the reason, for an editor
  that connects late); `run --dev --debug <file>` sets them before the
  first line runs, also for `--at` (a breakpoint on the line opened at
  stops there, a line that does not wait such as `[bg]` or `[set]`
  included) and `--reuse`.
- Previews: the native Preview Host and the WASM Preview (which can draw to
  memory inside a Web Worker) share breakpoints, watches and checkpoints.
  Preview builds can use temporary IDs and stand-in pictures; pack and
  release refuse such builds. The WASM Preview shows one UI screen with
  sample data (saves with their full date, line, speaker and quick or auto
  group; backlog, choices, dialogue, settings, gallery) in any
  UI language (with the page data page tabs bind, `saveLoad.page<N>`; the
  native Preview Host publishes it too, for `player.saveLayout`'s pages), the
  HUD in each passing state (the `[input]` panel, a
  confirmation, auto, skip, hidden), and draws any project of its major.minor line
  (`previewCompatibility`), saying which side is older otherwise; a
  `preview-contract.json` with no `format` is an older or unknown build
  (`PXPREVIEW-VERSION-004`), not a version mismatch.
- `prismatix publish web` builds the web version and makes it ready to put
  online as it is: one folder and one `.zip` with `index.html` at its root,
  the game's title, icon and language on the page, `.nojekyll` for GitHub
  Pages, no headers needed by any host; it reports the size and what makes
  it heavy (fonts, movies) with what to do, checks itch.io's HTML5 limits
  (PXCLI1825) and the licences and notices the build must carry, and
  `--serve` tries the exact folder locally (on 8080, else any free port when
  8080 is taken or refused, as in Windows' reserved port ranges, saying which:
  in use by another program or reserved by Windows; a port
  chosen with `--port` is used or fails with `PXCLI1828`); the author uploads it
  ([Publishing your game](docs/publishing.md)).
- A VS Code extension for `.pxstory` (diagnostics, completion, navigation,
  formatting) in `packages/vscode-pxstory`; not on the Marketplace.

### Packaging, shipping and platforms

- `build`, `pack` and `release` make a desktop game with the native Player:
  PDX5 archives (optional encryption and sharding), WebP/Opus transcoding
  (loop points kept) and a compact binary Runtime IR.
- Branded executables: the game's name, icon (PNG or `.ico`) and version
  information; a macOS `.app`, Linux `lib/` and `.desktop` entry, and a
  Windows game with only its executable at the top level (`"layout":
  "flat"` keeps one folder). Windows games open no console window.
- A game ships exactly the libraries its Player loads.
- `prismatix licenses [--project <dir>] [--json]`: what a game ships with
  licence obligations (engine notices, starter art, the logo and its notice,
  fonts, extensions, licence assets, the codecs of every movie and sound, with
  H.264, HEVC, AAC and AC-3 marked as the author's to check) and whether the
  Licenses screen shows each. A script extension's `LICENSE` next to its
  manifest now reaches the Licenses screen by itself, as a native one's does.
- `pack --platform <list|all>` packs for every desktop platform from any
  computer (`prismatix add platform` fetches the runtimes; `--archive` keeps
  the executable bit). Off a Mac, rcodesign signs the `.app`.
- Code signing (`distribution.signing`): Authenticode through signtool,
  Azure Trusted Signing or osslsigncode, and macOS Developer ID with
  notarization. Secrets come only from environment variables.
- Web export (experimental): `pack --target web` with a WebGL2 or WebGPU
  renderer. Android (experimental) and iOS (experimental, on a Mac with
  Xcode).
- Licences: every game gets a `Notices/` folder made for what it ships
  (each library's licence, `NOTICE.txt`, the LGPL source and written offer
  for FFmpeg and FriBidi, which are always shared libraries), plus the
  project's own font, art and extension licences. A library without a
  notice refuses the pack.
- Windows long paths work when `LongPathsEnabled` is on.
- A game that cannot start says why (in a message box when double-clicked)
  instead of crashing.

### Performance

- A 300-scene story (110k operations) reaches its first frame in about
  250 ms; its binary Runtime IR is 3 MiB (34.6 MiB as JSON).
- The VM runs about 51 million instructions a second; Play from a line seeks
  to the end of a 10k-line scene in about 3 ms.
- An idle title or dialogue line uses under 1% of a core (the Player sleeps
  while nothing changes).

### Security

- TSX screens run in a child Node process under Node's permission model and
  may import only the Authoring SDK and the project's own modules.
- Screens, extension modules and native libraries must lie inside the
  project by real path; links out of it are refused.
- Tools the CLI starts (codesign, signtool, gradle ...) are resolved to
  absolute paths outside the project; `pack --target web` never runs tools
  from the project.
- A game folder in a project is reused only when the user's own state
  records that their CLI wrote it.
- pnpm installs ignore pnpmfiles; `add web-player` refuses projects with
  their own `.npmrc` or pnpm hooks.
- `PRISMATIX_NO_DELEGATE` fails closed. [docs/security.md](docs/security.md)
  says what runs and what is limited.

### Samples

- `prismatix create` starts with a short scene: 白音 and 小春 meet on a
  street, with a choice and a variable. `Samples/Starter` is the project
  PrismatiX Studio creates by default; its pictures are the project owner's,
  released under CC0-1.0. `--placeholder-art` adds CC0 placeholder
  backgrounds and mannequins.
- The PrismatiX names and logo are outside the MIT and CC0 licences:
  [TRADEMARKS.md](TRADEMARKS.md) lets any game, commercial ones included,
  show the unmodified logo or "Made with PrismatiX"; forks take another
  name and logo.

## [0.1.0-rc.7] - 2026-12-21

A seventh release candidate on GitHub only, for testing PrismatiX Studio's
installers and building the official extension packs against; not published
to npm and not for making games. It contains what [Unreleased] lists above,
as of its tag. Its notes are
[docs/releases/0.1.0-rc.7.md](docs/releases/0.1.0-rc.7.md).

## [0.1.0-rc.6] - 2026-12-21

A sixth release candidate on GitHub only, for testing PrismatiX Studio's
installers and building the official extension packs against; not published
to npm and not for making games. It contains what [Unreleased] lists above,
as of its tag. Its notes are
[docs/releases/0.1.0-rc.6.md](docs/releases/0.1.0-rc.6.md).

## [0.1.0-rc.5] - 2026-12-21

A fifth release candidate on GitHub only, for testing PrismatiX Studio's
installers and building the official extension packs against; not published
to npm and not for making games. It contains what [Unreleased] lists above,
as of its tag. Its notes are
[docs/releases/0.1.0-rc.5.md](docs/releases/0.1.0-rc.5.md).

## [0.1.0-rc.4] - 2026-12-20

A fourth release candidate on GitHub only, for testing PrismatiX Studio's
installers and building the official extension packs against; not published
to npm and not for making games. It contains what [Unreleased] lists above,
as of its tag. Its notes are
[docs/releases/0.1.0-rc.4.md](docs/releases/0.1.0-rc.4.md).

## [0.1.0-rc.3] - 2026-12-20

A third release candidate on GitHub only, for testing PrismatiX Studio's
installers and building the official extension packs against; not published
to npm and not for making games. It contains what [Unreleased] lists above,
as of its tag. Its notes are
[docs/releases/0.1.0-rc.3.md](docs/releases/0.1.0-rc.3.md).

## [0.1.0-rc.2] - 2026-12-07

A second release candidate on GitHub only, for testing PrismatiX Studio's
installers; not published to npm and not for making games. It contains what
[Unreleased] lists above, as of its tag. Its notes are
[docs/releases/0.1.0-rc.2.md](docs/releases/0.1.0-rc.2.md).

## [0.1.0-rc.1] - 2026-12-06

A release candidate on GitHub only, for testing PrismatiX Studio's
installers; not published to npm and not for making games. It contains what
[Unreleased] lists above, as of its tag. Its notes are
[docs/releases/0.1.0-rc.1.md](docs/releases/0.1.0-rc.1.md).
