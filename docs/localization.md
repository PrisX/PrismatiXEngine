# Translation and voice

A game is written in one language and translated line by line. Every Story
line, choice option, caption, notice, greyed-out option's reason, character
name and UI string is a **unit** keyed by its line ID (the
stable IDs `prismatix ids` keeps in the `.pxids.json` file beside each
Story), so a translation follows its line when lines are added, moved or
reworded around it. Translators never open a `.pxstory` file: they get a
CSV or XLIFF file, and `prismatix l10n import` checks what comes back before
anything reaches the game. Voice recordings are bound to lines the same way,
by a file name made of the line ID.

## A worked example

Mika's café game is written in English. A Japanese translator will work in a
CAT tool; a voice actor will record Mika.

**1. Give every line its ID** (once, and after editing lines; see
[`ids`](cli.md#ids)):

```sh
prismatix ids --sync --write
```

Lines without written IDs still translate, but `l10n` warns (`PXCLI1706`):
if such a line moved before its ID was written, its translation would be
found again only by its text.

**2. Add the language:**

```sh
prismatix l10n add ja
```

This lists `ja` in `supportedLocales`, writes
`Content/Localization/ja.json` (its `strings` hold the translations; its
`fontChain` starts as the source language's) and, if
the project has a `Story/story.pxindex`, plays each scene's Story in `ja`
too. If Japanese needs other glyphs, run `prismatix add fonts` next.

**3. Export for the translator:**

```sh
prismatix l10n export --locale ja --output translations/ja.xlf
```

`.xlf` is XLIFF 1.2, the version OmegaT, Trados Studio, memoQ, Crowdin and
Weblate all read; `--format xliff2` writes XLIFF 2.0 (memoQ, Trados Studio
2022 and later, Crowdin, Weblate 5.15 and later, OmegaT through its Okapi
plugin); `.csv` (the default) opens in any spreadsheet. Each unit carries:

| What | XLIFF 2.0 | XLIFF 1.2 | CSV column |
| --- | --- | --- | --- |
| the line ID | `<unit id>` | `<trans-unit id resname>` | `id` |
| where it is | `<note category="location">` | `<note from="location">` | `file`, `line` |
| who says it | `<note category="speaker">` | `<note from="speaker">` | `speaker` |
| the lines before and after | `context-before`, `context-after` notes | the same | `before`, `after` |
| its choice menu | `<group name="choice">` | `<group restype="x-choice">` | `group` |
| the screen's character limit | `slr:sizeRestriction` | `maxwidth` `size-unit="char"` | `max_characters` |
| translated, stale, missing | segment `state` (`translated`, `initial`; stale: `subState="prismatix:stale"`) | target `state` (`translated`, `needs-review-translation`, `needs-translation`) | `state` |
| new or changed since the last export | `<note category="changed">` | `<note from="changed">` | `changed` |
| a stale line's old source | `<note category="previous-source">` | `<note from="previous-source">` | `previous_source` |

Tags and placeholders are inline codes a CAT tool protects: `[b]…[/b]` and
the other paired tags are `<pc>` (2.0) or `<bpt>`/`<ept>` (1.2), and `{name}`,
`{gold * 2}`, `[w]`, `[if gold > 2]`, `[else]`, `[/if]` are `<ph>`. A CSV
shows them as the author wrote them. `--only missing` exports only what is
untranslated or stale; `--only changed` adds what changed since the last
export.

**4. The translator works** in the tool and saves the file. A line left
empty stays untranslated.

**5. Import:**

```sh
prismatix l10n import translations/ja.xlf
```

Each line is checked, and every problem is reported with what is wrong and
what to do:

| Code | Problem | Result |
| --- | --- | --- |
| `PXL10N1101` | a tag or placeholder the source line lacks | line rejected |
| `PXL10N1102` | a placeholder or inline condition lost | line rejected |
| `PXL10N1103` | a formatting tag left out | warning, line imported |
| `PXL10N1104` | tags out of order, `[else]` outside its `[if]`, a tag never closed | line rejected |
| `PXL10N1105` | longer than the screen's character limit | warning, line imported |
| `PXCLI1707` | an ID no line has (the line was deleted), or a line twice | line rejected |
| `PXCLI1708` | an ID that changed, found by the line's text | warning, imported under the new ID |
| `PXCLI1709` | translated from an older version of the line | warning, imported and marked stale |

Good lines are stored even when others are rejected; the command then exits
with 1. `--check` reports without writing. An empty cell leaves a line's
translation as it is; `--clear-empty` removes it instead, so the line shows
the source again. Translations go to
`Content/Localization/ja.json` under each line's ID, as the Player reads
them (`{gold * 2}` becomes the line's own `{=0}`, `[if gold > 2]` its
`[if=0]`). `Content/Localization/ja.l10n.json` records, per line, the source
text each translation was made for and what the last export contained; it
is not shipped. Commit both.

**6. Status:**

```sh
prismatix l10n status
```

```text
ja: 96% translated (241/251), 3 stale, 7 missing
  Story/cafe.pxstory: 199/207, 3 stale, 5 missing
  Content/Localization/en.json: 42/44, 2 missing
```

`--fail-under 100` makes it exit 1 while a language is not finished (for
CI). `validate`, `dev` and `build` warn (`PXCLI1710`) about every language
that still has lines without a translation.

**7. The Story changes.** Rewording a line keeps its ID
(`prismatix ids --sync --write`), and its translation becomes **stale**: the
game still shows it, `status` counts it, and the next export gives the
translator the old translation, the old source and the new one. Lines that
merely moved keep their translations.

## What the player sees

- A line without a translation, or with an empty one, shows in the source
  language: never an empty box. So does a UI string the language lacks
  (a development Player says how many, `PXPLAYER5034`).
- Speaker names come from the characters' `displayNames` per language
  ([Story reference](story-reference.md)).
- A language may still have Story files of its own (`Story/<locale>/…` in
  the story index): their lines count as translated, and a translation in
  `strings` replaces one of their lines.

## Captions, notices, reasons and names

A `[caption]` and a `[notice]` are units keyed by their own line ID, like a
line. The reason a greyed-out option gives (`- Open -> if … else disabled
"Needs the key"`) is a unit keyed `<option's line ID>.reason`, in the
option's menu. A character's name is a unit keyed `character.<alias>` (its
first alias that is letters, digits, `.`, `_` or `-`), listed under its
`.pxcharacter` file: its source is the name in the source language
(`displayNames`, else `displayName`), and a name the file already gives a
language (`displayNames.<locale>`) counts as translated. An imported name
is stored in the locale document's `strings` and wins over the file's; the
build writes it into that language's lines, so the message window, the
backlog and saves show it. A speaker written out in a line
(`[say speaker="…"]`) is the line's own text, not the character's name.

## UI strings

Screens show the locale documents' `strings` (a TSX `textKey="menu.start"`
binds `strings.menu.start`; see the [UI reference](ui-reference.md)). Every
key of the source language's `Content/Localization/<locale>.json` is a unit
of its own, exported and imported with the Story's lines; `ui.<key>`
replaces a stock screen's wording.

## Extensions' own text

An extension's words (a button's label, a notice) are declared once in its
`.pxextension`, by key and language:

```json
"strings": {
  "ext.phone.typing": {"en": "typing…", "ja": "入力中…", "zh-TW": "輸入中…"}
}
```

and shown with `ctx.ui.text("ext.phone.typing")`. They are units like the
game's own strings: `l10n export` lists them under the manifest's path, a
language the extension already speaks counts as translated, and an imported
translation (stored in the game's locale document) wins over the
extension's. A build writes each language's text into its locale document;
a language neither has shows the source language's.

## Character limits

A screen that fits only so many characters says so in `prismatix.json`:

```json
"localization": {"maxCharacters": {"choice": 28, "menu.start": 10}}
```

Keys are a unit kind (`dialogue`, `narration`, `choice`, `caption`,
`notice`, `reason`, `name`, `string`) or one unit's ID. The limit goes to the translator with the line, and import warns
when a translation shows more characters.

## Pseudo-localisation

```sh
prismatix build --pseudo-localize
```

builds the game with every line, option, caption, notice, reason,
character name and UI string accented, about 40%
longer and bracketed (`［Hélló {name}······］`) in every language, tags and
placeholders kept. The Player's stock screens (title, settings, save and
load, HUD buttons) are pseudo-localised too, from the words they show in
that language, unless the project's `ui.<key>` string replaces them. Text that overflows its box, or that the game does not
translate (it stays plain), shows before a translator is paid. Use it with
`--artifact-only` for an editor's Preview; never ship it. The accented
letters are ones every font the Player and `prismatix create` bundle can
draw (Latin-1 and the Vietnamese and pinyin letters), so a packaged
pseudo-localised build passes the glyph check with the stock fonts; a font of
the project's own without them is `PXPKG1268`, which names the letters.

## Voice

A line plays the recording named by its line ID:

| File | Plays |
| --- | --- |
| `Content/Audio/Voice/<line ID>.ogg` | in every language |
| `Content/Audio/Voice/<locale>/<line ID>.ogg` | in that language, instead |

`.opus`, `.wav` and `.mp3` work too (`.ogg` is looked for first). A line's
own `@Mika[voice=…]` file or a `[voice …]` command still wins. A language
without its own recording of a line plays the first set's, so a Japanese
dub can serve every language until an English one exists. The
`Content/Audio/Voice` folder ships whole.

**The script for the actors:**

```sh
prismatix voice script --format html
prismatix voice script --character mika --output mika.csv
```

lists each character's lines with the line before, how to read it (a
`; voice:` comment right above the line), and the file to record. The HTML
page prints one character per page with a box to tick; the CSV has
`character, speaker, id, file, line, text, notes, before, voice_file,
recorded`. `--locale ja` writes the Japanese text and the `ja/` file names;
`--narration` adds narration.

```text
; voice: whispering, half asleep
@Mika It's late...
```

**Checking the recordings:**

```sh
prismatix voice check
```

reports, per voice set:

- lines of voiced characters (a character with at least one recording; all
  speaking lines with `--all`) without a recording;
- files that belong to no line (`PXCLI1711`), and lines with two files
  (`PXCLI1712`);
- recordings that are silent, clip, start or end with long silence, or have
  another sample rate than most (`PXCLI1713`): WAV files are read in full,
  Ogg Vorbis and Opus by their header.

## For editors

Every command takes `--json` and prints one JSON object on stdout; problems
are NDJSON diagnostics on stderr (`{severity, code, message, hint, path,
details}`).

- `l10n status`: `{sourceLocale, units, provisionalIds, locales: [{locale,
  total, translated, stale, missing, orphaned, files: [{file, total,
  translated, stale, missing}]}]}`
- `l10n units`: every unit as an editor shows it, read only (nothing is
  written, the last-export record included): `{locale, sourceLocale,
  provisionalIds, units: [{id, kind, file, line, speaker?, group?, source,
  before?, after?, maxCharacters?, state, translation?, previousSource?,
  changedSinceExport, movedFrom?}]}`; `--only missing|changed` as for export
- `l10n export`: `{exported, recorded, locale, sourceLocale, format, units,
  translated, stale, missing, changedSinceLastExport}`; `--no-record` writes
  the file without marking it as the last export (`recorded: false`)
- `l10n import`: `{imported, unchanged, empty, cleared, moved, rejected,
  errors, warnings, locale, file, written, problems: [{id, severity, code,
  message}]}` (`valid` instead of `imported` with `--check`); each problem's
  diagnostic on stderr carries the line's `id` too
- `l10n add`: `{added, sourceLocale, written}`
- `voice script`: `{script, format, locale, lines, recorded, characters}`
- `voice check`: `{sourceLocale, sets: [{locale, folder, fallback, lines,
  expected, recorded, missing: [{id, character, file, source}], orphaned,
  duplicates: [{id, files}], problems: [{file, kind, message}],
  sampleRates}]}`; `kind` is `unreadable`, `silent`, `clipping`,
  `sampleRate`, `leadingSilence` or `trailingSilence`.

The SDK exports what these use (`storyTranslationUnits`,
`compileTranslation`, `writeXliff2`, `readXliff`, `pseudoLocalize`, …) for an
editor that translates in place.
