# Story reference

Everything a `.pxstory` script can say, how scenes fit together, and the
assets the Stage shows. Start with [Getting started](getting-started.md) if
you have not made a project yet. Run `prismatix validate my-game` after
changing declarations; diagnostics name the line and the code (`PXSTORY…`).

- [Scripts, labels and choices](#scripts-labels-and-choices)
- [Coming from Ren'Py or KAG](#coming-from-renpy-or-kag)
- [Keeping saves working while you edit](#keeping-saves-working-while-you-edit)
- [One name for timing](#one-name-for-timing)
- [Short forms and asset names](#short-forms-and-asset-names)
- [Text](#text): styles, ruby, typewriter timing, NVL pages, staff roll, faces
- [Macros](#macros)
- [Characters, backgrounds and sound](#characters-backgrounds-and-sound)
- [Variables and conditions](#variables-and-conditions)
- [Scenes and the story index](#scenes-and-the-story-index)
- [Importing a writers' draft](#importing-a-writers-draft)
- [Layered portraits](#layered-portraits)
- [Camera and layered motion](#camera-and-layered-motion)
- [Scripts, saves and rollback](#scripts-saves-and-rollback)
- [Command schema for editors](#command-schema-for-editors)

## Scripts, labels and choices

```pxstory
[var 星=false]
*start
@guide
今天想去哪裡呢？

[choice]
- 看看星星
  @guide 第一顆星亮起了。
  [set 星 = true]
- 聽個故事
  很久很久以前，有一個小小的願望。
- 回家 -> home
[endchoice]
@guide 明天見。
[end]

*home
回家了。
[end]
```

A `[choice]` block lists what the player may pick, one option per line
starting with `-` and a space. The lines after an option, up to the next
option or `[endchoice]`, are what happens when it is picked; then the story
goes on after `[endchoice]`. An option with no lines after it goes straight
on. `- text -> label` goes to a label instead: use it when a branch is long,
or when several options share it. An empty line ends speaker scope, labels
use `*name`, and `[jump home]` is short for `[jump target=home]`.

**Indentation is for reading only.** No line in a Story needs to be
indented, and indenting never changes what a line means: the example above
reads the same with every line starting at the left edge, with tabs, or with
full-width spaces from a Japanese or Chinese input method. `prismatix format`
(and the Studio's and VS Code's Format command) indents each option's lines
two spaces under it for you; it changes nothing else, and no save is
affected.

### Options and what they do

```pxstory
[var mood=0]
[choice]
- 撐傘
  @白音 「一起撐吧。」
  [set mood = 1]
- 淋雨 -> rain
- 什麼都不說
[endchoice]
雨還在下。
[end]

*rain
淋濕了。
[end]
```

- **An option's lines** are every line after it up to the next line that
  starts with `-` and a space, or the choice's `[endchoice]`. Any line a
  scene may hold can be there: dialogue, narration, commands, `[set]`,
  `[if]`, `[for]`, `[call]`, and another `[choice]` … `[endchoice]` with
  options and lines of its own: a nested choice ends at its own
  `[endchoice]`, so nesting needs no indentation either. Blank lines and
  comments between them are fine; blank lines and comments just before
  the next option belong to no option.
- When the option is picked its lines run, then the story goes on after
  `[endchoice]`, unless they leave by `[jump]`, `[end]` or `[return]`.
  An option may have both: `- 淋雨 -> rain` with lines after it runs them,
  then goes to `*rain`.
- **Text that starts with `- `**: inside a choice such a line would be the
  next option, so write the hyphen twice, as `[[` writes a `[`: `-- 3 is
  the answer` shows `- 3 is the answer` (`--- ` shows `-- `). Text that
  starts with `->` is written `-->` the same way (`-->次へ` shows `->次へ`).
  Both mean the same outside a choice and on a line continued with `\`, so a
  line reads alike wherever it moves. A line starting with `-` and no space
  (`-3度の朝`) or with `―` or `ー` is text as it stands.
- Inside a subroutine an option's lines see its parameters and
  `[local]`s. A label cannot be among them (`PXSTORY1336`, nothing may
  jump into an option): put the label below `[endchoice]` and end the
  option's lines with `[jump]`. Jumping out is fine. An `[if]`,
  `[while]` or `[for]` opened in an option's lines closes there, before
  the next option (`PXSTORY1337`).
- Each of an option's lines is an ordinary Story line: its own save
  identity in the `.pxids.json` sidecar, read marks, the backlog, skipping,
  auto mode and rollback work as on any line. A save made there loads
  there, also after options were added, removed or reordered elsewhere in
  the choice (once `prismatix ids --sync --write` has recorded the edit);
  Play from a line finds the options to pick on the way.
- <a id="a-save-inside-an-options-lines"></a>**A save inside an option's
  lines** whose line a game update deleted goes on without running again
  what already ran (an `[add]` would add twice): at the nearest following
  line of the option's lines that is still there; else, when nothing before
  the saved line in the option's lines changed a variable (no `[set]`,
  `[add]`, list or table command, `[call]` or `[input]`), at the choice
  itself, asked again with the variables as saved, which are the ones it
  was answered with; else where the option's lines go on (after the choice,
  or the option's `-> label`). The save records which lines follow it and
  whether anything before it changed a variable, so the rule needs only the
  save and today's Story.
- Compiled, a choice with such lines is its options, then each option's
  lines after a hidden label named after the option's own save identity,
  ending in a jump on, so it needs no newer Player.

A line between `[choice]` and its first option is `PXSTORY1240` (move it
after the option it belongs to, or above `[choice]`), and so is `-text`
there (an option starts with `-` and a space). A missing `[endchoice]` is
`PXSTORY1241`: without it the choice would take every line after it.

- Two choice blocks are two menus, one after the other, whatever stands
  between them: a `[var]`, a comment or nothing at all.
- A `\` at the end of an option's last line never continues onto the next
  option or `[endchoice]`: the line ends there.
- After `-> label` come only `scene=` and `if <condition>`; other words are
  `PXSTORY1240` (`- yes -> x else disabled` hints
  `- yes -> x if <condition> else disabled`). An arrow look-alike (`→`, `=>`,
  `ー＞`) is `PXSTORY1240` with the line as meant, its `if` kept:
  `- 行く → shop if 星` hints `- 行く -> shop if 星`.
- Slips of an input method are warned (`PXSTORY1294`) with the line as
  meant, never accepted silently: in an option's lines, a line starting with
  a dash that is not the hyphen (`－ 雨`, `— 雨`) is text, and the warning
  hints `- 雨`; anywhere, a command in full-width brackets (`［set x = 1］`)
  is shown as text, and the warning hints `[set x = 1]`. `［endchoice］`
  leaves the block open, so the `PXSTORY1241` error names its line.

### Names in any language

Labels, variables, macros and their parameters, character and expression
aliases and scene ids are names, and a name may be written in any language:

```pxstory
[var 好感度=0]
[macro 叫ぶ 誰 台詞]
@%誰 [size=150%]%台詞[/size]
[endmacro]

*公園
[set 好感度 = 好感度 + 1]
[叫ぶ 湊 「待って！」]
@湊 今の好感度は{好感度}。
[jump 合流 scene=第二章]
```

- A name starts with a letter of any script (Unicode `ID_Start`) or `_`,
  and goes on with letters, marks and digits of any script (`ID_Continue`,
  which includes `_`).
- Labels, scene ids and character and expression aliases may also start
  with an ASCII digit (`*1章`) and use `.` and `-` (`*chapter-1.intro`);
  they never appear in a calculation. A name a calculation reads has none
  of these: variables, `[local]`s, a subroutine's parameters, a `[for]`
  loop's variable and macro parameters. `hp-1` is `hp` minus 1, and
  `[var hp-max=10]` is `PXSTORY1250` with the hint `hp_max`; `[var 2nd=0]`
  is `PXSTORY1250` with the hint `_2nd` (a calculation would read `2` as a
  number).
- A label may have the name of a command (`*if`, `*end`): `[jump if]` and an
  option's `- text -> if if 好感度 > 3` go to it (the first `if` after `->`
  is the label, the second starts the condition).
- Names are read in Unicode normalisation form KC (NFKC), as Python and
  Ren'Py read them: `が` typed as one character or as `か` plus a combining
  mark, full-width `ＨＰ` and `HP`, half-width `ｶﾈ` and `カネ`, and `ﬁ` and `fi`
  are the same name. The compiled game holds the NFKC spelling, and the
  Player matches names exactly as compiled, so an extension or screen that
  names a variable writes that spelling (`カネ`, not `ｶﾈ`).
- A name with an invisible character in it (a zero-width joiner, a variation
  selector, a soft hyphen, a direction mark) is refused, and the hint says
  which character and after what, so two names that look the same are never
  two names.
- Spaces (also the ideographic space `　`) and punctuation (`、。「」` and
  full-width brackets) are text, not name characters: `*公園　夜` is
  `PXSTORY1010` with the hint to write `公園_夜`, and `*Chapter One` the hint
  `*Chapter_One`.
- Two variables whose names look alike but differ (a Cyrillic `а` beside a
  Latin `a`) are the warning `PXSTORY1256`, which names both places.
- A label may share a command's name (`*end`, `*if`): `[jump end]` goes to
  `*end`, while `[end]` ends the story. Without a `*end`, `[jump end]` is
  `PXSTORY1118` with that hint.
- A speaker `@湊` speaks as the character whose alias or display name is
  `湊`, and is a plain label otherwise.

A generated project's adjacent `.pxids.json` keeps save identities without `[id ...]` in the prose. Prose rewrites retain their identities. Added or removed lines are only a warning (`PXSTORY1405`) in `validate` and `dev`, which play them with temporary IDs; before `pack` or `release`, which fail until it is done, review `prismatix ids <project> --sync` and then run `--sync --write`. For CI,
`prismatix validate --strict-ids` makes them the error `pack` reports; a
tool previewing the Story (PrismatiX Studio) builds with `build --artifact-only
--provisional-ids`, whose artifact `pack` and `create-overlay` refuse
(`PXCLI1150`). Removing an old operation requires `--accept-removals` when writing the sidecar, after reviewing old saves and migration. Do not delete the Story's `; @prismatix-ids` marker or the sidecar. Changing routes, resources or variable schemas still requires a deliberate migration test against old saves. Identity stability does not by itself prove compatibility.

## Coming from Ren'Py or KAG

The habits that differ most, and what to write instead. `validate` points
to the right-hand column when it meets the left-hand one.

| Ren'Py | Story |
| --- | --- |
| `label start:` | `*start` |
| `e "Hello"` | `@e Hello` |
| `"Hello [name]"` | `Hello {name}` |
| `"[len(inventory)]"` | `{count(inventory)}` |
| `$ name = "Aoi"` | `[set name="Aoi"]` (text is always quoted) |
| `$ gold += 1` | `[add gold 1]` or `[set gold = gold + 1]` |
| `default hp = 10` | `[var hp=10]` |
| `if "key" in inventory:` | `[if has(inventory, "key")]` |
| `inventory.append("key")` | `[list.add inventory "key"]` |
| `inventory[0]` | `item(inventory, 1)` (the first item is 1) |
| `len(inventory)` | `count(inventory)` |
| `for x in inventory:` | `[for x in inventory]` ... `[endfor]` (`x` needs no declaration) |
| `menu:` / `"Go":` with an indented block | `[choice]` / `- Go` with its lines after it / `[endchoice]` (no indentation needed) |
| `"Go" if x:` / `jump shop` in the block | `- Go -> shop if x` |
| `call shop(item="sword")` | `[call shop item="sword"]` |
| `return count * 10` / `_return` | `[return count * 10]` / `[call shop -> price]` |
| `label shop(count=1):` | `*shop count=1` |
| `{w}` / `{nw}` / `extend "..."` / `pause` | `[w]` / `[nw]` at the end / `[extend]...` / `[wait]` |
| `{s}...{/s}` / `{u}...{/u}` | `[s]...[/s]` / `[u]...[/u]` |
| `[[` / `{{` | `[[` / `{{` (the same) |
| `show eileen at left` | `[show eileen left]` |
| `show eileen` (no `at`) | `[show eileen center]`; `[show eileen]` lets the Player space everyone evenly |
| `with dissolve` / `with fade` | `[transition dissolve 500ms]` / `[transition fade 1s]` |
| `with Fade(0.5, 1.0, 0.5, color="#fff")` | `[transition fade 2s hold=1s color=#FFFFFF]` |
| `with wipeleft` / `slideleft` / `pushleft` / `pixellate` | `[transition wipe-left 1s]` / `slide-left` / `push-left` / `pixellate` |
| `with irisout` / `ImageDissolve("rule.png", 1.0)` | `[transition wipe 1s rule=iris]` / `[transition wipe 1s rule=rule]` |
| `define config.default_transition` (roughly) | `[transition.default fade 1s]` |
| `play music "a.ogg"` / `queue music "b.ogg"` | `[bgm a.ogg]` / `[bgm.queue b.ogg]` |
| `play music ["intro.ogg", "loop.ogg"]` | `[bgm intro.ogg then loop.ogg]` (the last one loops) |
| `play music "a.ogg" loop` with `<loop 12.5>` | `[bgm a.ogg loop-start=12.5s]` |

| KAG / TyranoScript | Story |
| --- | --- |
| `*start\|Title` | `*start` (name chapters with `[chapter Title]`) |
| `[l]` inside a page | `[w]` |
| `[p]` | the end of the line (one line is one click) |
| text after `[l]` | an `[extend]...` line |
| `[s]` (stop) | `[end]` (`[s]` is strikethrough and must be closed) |
| `[waitclick]` | `[wait]` |
| `[jump target=*a]` | `[jump a]` |
| `[link target=*a]Go[endlink]` ... `[s]`, `*a` ... | `[choice]` / `- Go` with `*a`'s lines after it / `[endchoice]`, or `- Go -> a` |
| `[eval exp="f.gold = f.gold + 1"]` | `[set gold = gold + 1]` |
| `[eval exp="f.name = 'Aoi'"]` | `[set name="Aoi"]` |
| `[if exp="f.gold > 3"]` | `[if gold > 3]` |
| `[emb exp="f.name"]` | `{name}` |
| `f.hp-max`, `sf.flag` | `hp_max`, `[var flag=false scope=profile]` (no `-` or `.` in a variable name) |
| `[trans method=crossfade time=500]` | `[transition dissolve 500ms]` |
| `[trans method=universal rule=r vague=64 time=1000]` | `[transition wipe 1s rule=r softness=0.25]` (`vague` ÷ 255) |
| `[trans method=scroll from=right stay=nostay]` | `[transition push-left]` (`stay=stayfore`: `slide-left`) |
| `pos=lc` / `pos=rc` | `center-left` / `center-right` |
| `[playbgm storage=a]` / `[fadeoutbgm time=1000]` | `[bgm a]` / `[bgm.stop duration=1s]` |

## Keeping saves working while you edit

`create` already prepares an identity sidecar for the starter Story. The
sidecar is the one place a line's save identity is kept: an `[id ...]` line
written in a Story is `PXSTORY1419`. For an older or separately authored Story
(with or without such lines), run `prismatix ids my-game --write` once to move
its `[id]` lines and the identities of its other lines into adjacent
`.pxstory.pxids.json` files while keeping the prose readable. The command backs up original Story sources. `prismatix ids my-game
--check` then audits coverage.

The same command moves `[id]` lines written into a Story that already has a
sidecar (every project `create` or the editor made): each name becomes the
identity of the line it names, and the `[id]` lines leave the Story, which
keeps its BOM and line endings. Errors elsewhere in the Story do not stop it.
When the sidecar already gives that line another identity, saves made by
earlier builds use that one, so the line is reported (`PXSTORY1422`) and
nothing is written: delete the `[id]` line to keep the identity, or rerun with
`--write --replace-ids` to use the name instead. A name another line already
has is `PXSTORY1423`. If the sidecar is behind the Story (lines added or
removed since it was written), it is brought in line as `--sync` does, and
removals need `--accept-removals`.

Do not delete a sidecar: the source marker makes
the compiler reject a missing one rather than silently changing save ids.
After adding or removing executable Story lines, preview the identity update
with `prismatix ids my-game --sync`. The JSON report includes each new
operation's Story path, one-based line and short source preview, plus each
removed anchor's original operation position and identity. Check these against
your edit; if the preserved/added/removed operations match your intent, use
`--sync --write` to update only the sidecars with a backup. When old anchors
were removed, the write is refused until you review their effect on old saves;
then pass `--sync --write --accept-removals` to acknowledge those removals.
This flag does not migrate saves or prove compatibility.

Lines rewritten in the same place where others were added or removed (a
Story replaced as a whole, or rewritten from scratch) cannot be paired with
their old lines, so `--sync` stops with `PXSTORY1414` (or `1413`, `1415`,
`1416`) and says how many save IDs it could drop and how many lines it would
give new ones (`PXCLI1702`). When the lines really were written anew,
`--sync --write --accept-removals` does that: lines that still read as before
keep their IDs, every other old ID is dropped (listed in `removedOperations`)
and the new lines get new ones, the same IDs checks and playtests already
used for them. Only the Story and its sidecar decide: nothing kept under
`.prismatix` (caches, the last run's copy) is read.

What `--sync` guarantees: a line keeps its save identity when it can be
told which line it was. Options are matched as units, an option with its
lines, within their choice (by the option's text and its lines, then by its
text, the earlier one first), so reordering options, also options with the
same text, keeps every identity; so does moving any line whose text occurs
once, or a block of lines around such a line. The report's
`movedOperations` lists every line that kept its identity in another place,
and `--sync --write` writes them. Its one limit: a line whose text repeats
(two `[add 好感度 1]` outside options, two equal narration lines) cannot be
told from its twin when it moves or is rewritten in the same edit as lines
around it; `--sync` then refuses with `PXSTORY1413`, `PXSTORY1414` or
`PXSTORY1416`, naming the lines. Make that edit in two steps, syncing in
between (for a rewrite beside an insertion: sync the rewrite first, then
insert and sync again), because the sidecar stores fingerprints, not the old
prose. An editor that knows what it moved passes the moves to
`synchronizeStoryIdentityMap` (`moves`, a block as one entry with `lines`). Test existing saves
before shipping a revised story. For explicit cross-version anchor changes,
see [save migration anchors](shipping.md#save-migration-anchors), including the sparse
`map-or-preserve` policy for large Stories.

## One name for timing

`duration=` is how long a command takes, on every command that takes time:
`[bg]`, `[image]`, `[transition]`, `[move]`, `[camera]`, `[effect]`, `[flash]`,
`[shake]`, `[wait]`, `[credits]`, `[act]`, `[hud]`, the [stage
dressing](#stage-dressing) commands and the fade-out of `[bgm.stop]`,
`[ambience.stop]` and `[se.stop]`. `time=` (as KAG writes it) and `fade=` on
a stop are `PXSTORY1017`, whose hint is the line with `duration=`.
Starting music or sound fades in with `fade=`, since its `duration` would
read as how long it plays.

## Short forms and asset names

Every short form below compiles to the same operations as its long form, so
save identities and the Runtime IR do not depend on which spelling you use.

```pxstory
@湊「ふう……少し歩きすぎたか……」
@guide 今天想去哪裡呢？
@guide[smile left voice=g0042] 一起去吧！
今日は朝から雨が降っていた。\
傘を忘れたと気づいたのは、駅に着いてからだった。
[show guide smile right]
[bg street transition=wipe rule=083r duration=1000ms softness=0.16]
[bgm bgm004]
```

- `@name text` speaks one line and returns to narration; `@name` on its own
  line still starts a block that ends at the next empty line. Text may follow
  the name directly when it opens with `「`, `『`, `（`, `(` or `“`.
- A name that is not an identifier (`@湊`) is a display name: it speaks as
  the registered character whose `displayName` it is, otherwise as a plain
  label like `@"湊"`. Character commands (`[show 湊 ...]`,
  `[act 湊 nod]`, `[hide 湊]`) accept the same display names. A quoted
  `@"..."` is always a plain label.
- `@alias[...]` options apply to that line only: a bare word is an expression
  alias or a position (`left`, `center-right`, ...: see
  [where characters stand](#where-characters-stand)), and `voice=` plays with the
  line. Expression and position require a registered character alias.
- A prose line ending in `\` continues on the next line; both lines are shown
  in one advance with a line break. Write `\\` for a literal trailing
  backslash. In a choice, a continuation stops at the next option or
  `[endchoice]`.
- A Story file is UTF-8, with or without a byte order mark (BOM); `format`
  keeps the one it read. Line endings (LF or CRLF), indentation and spaces
  at the end of a line change no line's save identity.
- An expression is addressed by its name or any of its aliases
  (`[show kei smile]` for an expression named `smile`).
- Command arguments are separated by ASCII spaces only, so a CJK title keeps
  its ideographic space, and `[chapter 第一章 天台]` takes every word as the
  chapter title (shown in the HUD notice and in save slots).
- In `[show alias ...]`, words after the alias are the expression or the
  position in either order. The alias, expression and position are written
  only by place: `[show kei position=left]` is `PXSTORY1017`, whose hint gives
  `[show kei left]`. Showing a visible character again without a
  position keeps its slot, offset and scale, so expression changes no longer
  snap it back to the center. Giving a position starts a fresh placement:
  omitted `x`, `y`, `scale` and `rotate` return to their defaults (the
  character's [stage size](#stage-size) for `scale` and `y`). `[move]` only
  changes what it names; the rest stays as it is on stage.
- `rotate=` turns a character about its centre in degrees (`[show aka z2
  left rotate=-90]` lays it down, as Artemis `fg rotate=` does); an expression
  change keeps the turn. `[move alias rotate=0 duration=1s]` animates it. The
  turn and a turn in progress are saved. A non-numeric value is
  `PXSTORY1155`.

Short resource names come from author-only search roots in `prismatix.json`:

```json
"storyAssets": {
  "bg": ["Assets/bg", "Assets/cg"],
  "rule": ["Assets/rule"],
  "sprite": ["Assets/Portraits"],
  "voice": ["Assets/voice"],
  "bgm": ["Assets/bgm"],
  "se": ["Assets/se"]
}
```

Kinds are `bg`, `rule`, `sprite`, `voice`, `bgm`, `se`, `ambience` and `video`.
A name is looked up among the files under these roots (and among
`resourceIncludes` and cataloged `assets`); only the files Story actually
names are packaged, so a root needs no matching `resourceIncludes` entry.
Roots are tried in order; inside
one root an exact relative path wins over a path without its extension, then a
file name, then a file name without its extension (`kei/k001` or `k001` for
`Assets/voice/kei/k001.ogg`). Several matches at the same level are an error
(`PXSTORY1161`) listing every candidate rather than a guess, and a bare name
with no match is `PXSTORY1160` instead of a missing project-root file. Values
containing `/` or an extension that match no root still work as ordinary
project paths.

**Pictures you have not drawn yet.** While you write (`prismatix dev`,
`run --dev`, `run --at`, the Studio's Preview), a background or
character picture that is not there is a warning, not an error: `PXSTORY1160`
for a short name (with "Did you mean …?" when a file's name is close) and
`PXBUILD1044` for a path. The game draws a neutral grey stand-in labelled with
the name where the picture would be: a background fills the stage, a
character stands at its position at nine tenths of the screen's height, so
you can rehearse the staging. `validate`, `build`, `pack` and `release`
refuse a missing picture, so a game you ship never has a stand-in. To start with placeholder
art instead of the sample's, `prismatix create my-game --placeholder-art`
adds three backgrounds (`[bg room]`, `[bg street]`, `[bg sky]`) and two
mannequins with the expressions `neutral`, `happy`, `sad` and `angry`
(original pictures under CC0 1.0); replace them with your own art under the
same names.

## Text

### Inline text styles

Dialogue and narration text may change font, size and colour mid-line, next
to `[ruby=...]` and `[br]`:

```pxstory
@湊「[size=150%]ぎゃあああ[/size]」
[b]Stop[/b], she said, [color=#C04040]quietly[/color].
[font=Assets/Fonts/hand.otf][i]a note in the margin[/i][/font]
@guide [size=75%]（小声で）[/size][ruby=きおく]記憶[/ruby]がない。
```

| Tag | Effect |
| --- | --- |
| `[size=150%]` | percent of the enclosing size, 10%–400%; nested percentages multiply |
| `[size=40]` | absolute size in logical pixels, 1–400 |
| `[color=#RRGGBB]`, `[color=#RRGGBBAA]` | text colour; the control's outline is kept |
| `[font=path]` | a font file by its project-relative path; the build packages it |
| `[b]`, `[i]` | bold and italic, synthesized when the font has no such face |
| `[u]`, `[s]` | underlined and struck through, a line in the text's colour |
| `[link=target]` | a link (below); drawn underlined |

Each tag ends at its `[/size]`, `[/color]`, `[/font]`, `[/b]` or `[/i]`, or at
the end of the line when left open (`PXSTORY1182`). `[u]`, `[s]` and
`[link=...]` must be closed on their line (`PXSTORY1189`): KAG and TyranoScript
write `[s]` to stop the story, which is `[end]` here, so a lone `[s]` says so. Closing tags need not nest
strictly: `[/b]` ends the most recent `[b]`. Runs on one line share a
baseline, and a ruby reading is drawn at half its base's size in the base's
colour. The tags take no typewriter step, so revealed text never shows half a
tag; the backlog and saves keep the markup, so a loaded game shows the same
styles. A line may open with a text tag and still be prose.

Text tags move or fade each glyph of what they enclose, drawn by the Player
every frame in the message window, NVL pages and any `RichTextLabel`:

```pxstory
The ground is [shake amp=3]shaking[/shake]!
@湊「[wave]ふわふわ[/wave]してる」
```

| Tag | Effect |
| --- | --- |
| `[wave]` | the glyphs rise and fall in a wave: `amp` (pixels, 4), `speed` (cycles a second, 1), `spread` (0.5) |
| `[shake]` | the glyphs tremble: `amp` (pixels, 2), `speed` (18) |
| an extension's tag | declared in its manifest's `textTags`, with its own parameters |

Arguments are written `name=number` (`[wave amp=6 speed=2]`); an unknown
parameter or a word that is not one is `PXSTORY1214`, and a value outside a
parameter's range is clamped. The backlog shows the line still, and under
the player's reduced motion the tags draw the text plain. A line may open
with any of these tags when the line also closes it: `[shake]Earthquake![/shake]`
and an extension's `[bounce]hop![/bounce] she said.` are text. `[wave]` may
also stay open to the end of the line. Without the closing tag a line
opening with `[shake]` is the screen-shake command, and text after its `]`
is an error that says to close the tag (`PXSTORY1012`/`PXSTORY1013`). An
extension's tag may not share a name with a Story command
(`PXSDKSEM1143`). The tags do not work in a choice option's text
(`PXSTORY1197`).

An extension declares a tag as numbers computed per glyph, the way the
engine's own `[wave]` is declared:

```json
"textTags": [{
  "name": "bounce",
  "parameters": [{"name": "height", "default": 10, "range": {"minimum": 0, "maximum": 40}}],
  "y": "-height * abs(sin(2 * pi * t * 1.5 - i * 0.35))",
  "alpha": "clamp(t * 4 - i * 0.15, 0, 1)"
}]
```

`x` and `y` are pixels added to the glyph's place and `alpha` its opacity
(0–1, times the text's); left out they are 0, 0 and 1. An expression sees
`i` (the glyph's index in the tag, from 0), `n` (the tag's glyph count), `t`
(seconds since the text appeared), `pi` and the parameters, with `+ - * / %`,
parentheses and `sin`, `cos`, `tan`, `abs`, `min`, `max`, `floor`, `ceil`,
`round`, `fract`, `sqrt`, `pow`, `clamp(x, low, high)`, `mix(a, b, f)` and
`noise(x)` (smooth, -1 to 1, the same on every Player). `validate` checks the
expressions (`PXSDKSEM1143`); the Player refuses a manifest whose tag does not
compile. A tag cannot take the name of a Story text tag or one the engine
has.

Three more tags only time the typewriter:

```pxstory
@湊「待って[w 500ms]……[speed 50%]ゆっくり[/speed]、[nowait]一気に！[/nowait]」
[w 1s]間を置いてから話す。
```

| Tag | Effect |
| --- | --- |
| `[w 500ms]`, `[w 1.5s]` | pause before the next character, 0–60s (`ms` when no unit) |
| `[speed 50%]`…`[/speed]` | reveal at 10%–1000% of the player's text speed; nested tags use the innermost |
| `[nowait]`…`[/nowait]` | show the enclosed text at once |

The Player removes them from the text it shows, so the backlog, NVL pages
and saves hold the plain line, and a click still shows the whole line at
once (up to its next `[w]`, below). Instant text speed ignores them. A malformed pause or speed is
`PXSTORY1185`; an unclosed `[speed]` or `[nowait]` lasts to the end of the
line (`PXSTORY1182`). A line may open with one of them and still be prose.
They are not yet supported inside a ruby base (`PXSTORY1184`).

### Brackets, links and conditional text

```pxstory
Press [[Enter] to go on; {{name} is shown as written.
[link=tips:蒼月]蒼月[/link]のことは、まだ知らない。
@湊「[if 好感度 > 3]ずっと一緒にいたい[else]……またね[/if]」
```

- `[[` shows a `[` and `{{` shows a `{`; `]` and `}` need nothing. A line
  may open with `[[` and still be text. This is how KAG and Ren'Py write
  them, and `import kag` / `import renpy` now write these instead of
  full-width brackets.
- `[link=target]text[/link]` makes the text a link, underlined. A click on
  it does not advance the story; instead:
  - `tips:<entry>` sets the UI data `link.kind` (`tips`), `link.value`
    (the entry) and `link.target`, and opens the project's `tips` screen if
    it has one, which binds those to show the entry;
  - `action:<id>` runs that [Player action](ui-reference.md#player-actions)
    (`action:mode.auto`, `action:backlog.open`, ...);
  - an `http://` or `https://` address opens in the browser only when
    `prismatix.json` sets `"player.allowWebLinks": true`; otherwise it is
    logged and ignored;
  - every click, whatever the target, is the `text.link` event for
    extensions (`ctx.events.on("text.link", ({kind, value}) => ...)`), so
    any other name (`[link=myFx.open]`) is for an extension to handle.
  A target with a space or bracket is `PXSTORY1187`.
- `[if <condition>]...[/if]` shows its text only while the condition is
  true when the line is shown, and `[else]` inside it shows the rest
  otherwise. The condition is the one `[if]` lines take; it may nest. A
  bad condition, an `[else]` or `[/if]` without its `[if]` and a missing
  `[/if]` are `PXSTORY1188`. The backlog and saves keep the text as shown.
  A line that opens with `[if ...]` is the `[if]` command unless the same
  line holds its `[/if]`. `import kag` writes `[ch]` and `[emb]` with
  `cond=` this way.

### Waiting for a click inside a line, and going on in the same message

```pxstory
@湊「待って[w]……やっぱり、なんでもない。」
@湊「行こうか。」[nw]
[extend]と言いかけて、彼は黙った。
[wait]
```

| Tag | Effect | KAG / Ren'Py |
| --- | --- | --- |
| `[w]` | waits for a click there; the line goes on after it in the same message | `[l]` in a page, `{w}` |
| `[w][br]` | waits, then goes on on a new line of the message | `{p}` |
| `[nw]` at the end of a line | once the whole line is shown, the story goes on without a click | `{nw}` |
| `[extend]` opening a line | the line goes on in the message on screen instead of replacing it | text after `[l]`, `extend` |
| `[wait]` (no time) | a click wait without text; what is on screen stays | `[waitclick]`, `pause` |

- A click while the line types shows the text up to the next `[w]`, never
  past it; the click indicator shows at a `[w]` as at the end of a line.
  With instant text speed each click shows the next part at once.
- One line with `[w]`s is one Story line: one save identity, one backlog
  entry with its whole text, one read mark and one rollback step (rolling
  back goes to the start of the line). Its voice starts with the line and
  keeps playing through the waits.
- Auto mode waits its usual time at each `[w]` and goes on; skipping passes
  the waits like the end of a line, and stops at an unread line as usual.
- An `[extend]` line is a line of its own for saves, read marks, skipping
  and the backlog's jump. It keeps the message's speaker, name colour and
  face, types on after the text already shown, and plays its own voice if it
  has one. The backlog shows the message once, with the whole text; an NVL
  page puts it on the same paragraph. With no message on screen (after a
  choice, say) it is an ordinary line. Since it keeps the speaker on screen
  it takes none: `@aoi [extend] text` and `Bob: [extend] hi` are
  `PXSTORY1186`, with the line to write instead.
- Rollback: a line ending in `[nw]` and the line or lines it flows into are
  one rollback step, as in Ren'Py. Rolling back from `Y` in `X[nw]` /
  `[extend]Y` lands before `X`; a line without `[nw]` before an `[extend]`
  line is its own step. A choice picked after an `[nw]` line ends the step.
- A save made at a `[w]` loads at that `[w]`. `[nw]` is not for a line that
  waits for the player's reading: auto and skip treat it as already read.
- Play from a line through an `[extend]` shows the message as it was built:
  the first part's `[w]`s and `[nw]` are not replayed.
- A line holding only `[w]` is `PXSTORY1179`: write `[wait]`.
- `[extend]` anywhere but at the start of a line is `PXSTORY1186` (an
  error); `[nw]` before the end is a `PXSTORY1186` warning. `{w=300}` is
  not a pause in Story text (`PXSTORY1185`, hint `[w 300ms]`). `[wait 500ms]`
  still pauses; a `[wait]` value that is not a time is `PXSTORY1120`.
- `[w]` and `[nw]` take the place of `{w}` and `{nw}` that an import wrote as
  separate lines before; `prismatix import kag` writes text right after `[l]`
  as `[w]` in the line, text after `[l]` and a command as an `[extend]` line,
  and `[waitclick]` as `[wait]`.

The Player hides any other bracketed text in dialogue; `prismatix validate`
warns about it (`PXSTORY1180`) and about style tags inside a ruby base, which
are shown as written (`PXSTORY1184`); put them around `[ruby]` instead. An
invalid size or colour is `PXSTORY1181` and a font path outside the project is
`PXSTORY1183`. Styled and ruby lines wrap at Unicode line-break opportunities
with the same 禁則 as plain text, and are laid out left to right;
right-to-left scripts keep to unstyled text.


### Text wrapping and missing glyphs

Wrapped text breaks at Unicode line-break opportunities with 禁則: closing
punctuation and small kana never start a line and opening brackets never end
one. The message window decides the breaks on the whole line, so characters
do not jump to the next line while the typewriter reveals them.

`validate` and `build` warn (`PXCLI1060`) about characters that no font of a
locale's `fontChain` can draw, listing each with its first use: Story text
(dialogue, speakers, choices, chapter titles), UI text (TSX `text`, button
captions and `TextField` placeholders, checked in every locale, since UI text
shows whatever the language) and the locale's own `strings`. A node's own
`font` and `player.uiFont` are tried first; `SpriteText` draws image glyphs
and is skipped. Add a covering font to the chain (for example a Japanese font
for 凪 in a Traditional Chinese project).

### Speaker name colours

`"nameColor": "#F4BFD0"` in a `.pxcharacter` colours that character's name in
the HUD's `Speaker` label while they speak; other lines keep the label's own
colour. Lines already read are drawn halfway to grey (`dimReadText`), which
stays legible on light and dark message windows.

`nameStyle` gives the name a whole look. Every field is optional and
overrides only that part of the label's authored look; the next speaker
without a style gets the authored look back:

```json
"nameStyle": {
  "color": "#E0688AFF",
  "gradient": ["#FFFFFF", "#FFC6D6"],
  "outlineColor": "#4E3A52FF",
  "outlineSize": 3,
  "shadow": {"color": "#00000080", "x": 2, "y": 2, "blur": 2},
  "font": "Content/Fonts/Name.ttf",
  "bold": true,
  "italic": false,
  "plate": "Content/UI/Plates/shirone.png"
}
```

`color` wins over `nameColor`. `gradient`, `shadow`, `bold` and `italic` work
as the `Text` props `textGradient`, `textShadow`, `bold` and `italic` (see
the UI reference, Text effects); `outlineSize` is 0 to 12 pixels. `font` is
a project font for the name only. `plate` is the character's name plate
picture: the Player publishes it as `dialogue.speakerPlate`, for an Image the
HUD binds to it (UI reference, Per-character name plates). Colours are
`#RRGGBB` or `#RRGGBBAA`; `validate` reports a missing `font` (`PXSDKRES2012`)
or `plate` (`PXSDKRES2013`), and the Player refuses an invalid `nameStyle`
(`PXCHAR1033`).

### Stage size

A sprite is drawn at its native pixels, standing on the bottom edge. A
character whose art is larger or smaller than the screen sets its own size
once in its `.pxcharacter`:

```json
"stage": {"scale": 0.5, "y": 40}
```

`scale` (above 0) and `y` (pixels, positive is down) are used by every
`[show]` and `@alias[...]` that places the character afresh (not on stage
yet, or given a position) without its own `scale=` / `y=`. A character
already on stage keeps its scale and offset, so an expression change does not
undo a `[move alias scale=1.2]`. A `scale=` written on a line is the actual
scale, not a multiple of the character's.

### Message-window face

An expression may name a face image, shown inside the message window while
that character speaks. Give it in the `.pxcharacter` as `facePath` (lowered
to a cataloged `faceAssetId`, like `assetPath`):

```json
{"name": "微笑", "aliases": ["smile"], "assetPath": "Assets/Characters/guide/smile.png",
 "facePath": "Assets/Faces/guide-smile.png"}
```

The HUD shows it in an image control named `Face` (hidden when there is no
face and in NVL mode); `dialogue.face` holds the path for other bindings.

```pxstory
@guide 立ち絵がないので、既定の表情の顔。
[show guide sad center]
@guide 顔は立ち絵に合わせて sad になる。
@guide[face=smile] この一行だけ smile の顔。
@guide[face=none] この一行は顔なし。
```

- Without `face=` the face follows the expression shown on stage (the one
  whose image the character is showing), else the character's default
  expression. Expressions that share one image resolve to the first of them.
- `face=` takes an expression alias for that line only, or `none`. An unknown
  expression is `PXSTORY1114`; one without a face is warned about
  (`PXSTORY1163`) and shows none.
- A `player.options` entry with `"binds": "messageFace"` chooses when faces
  appear, as the Artemis `mwface` setting does: 0 never, 1 always (the default
  without such an option), 2 only while the speaker is not on stage.
- The face is part of the line's dialogue state, so saves, loads and rollback
  show the same face.

### Full-screen (NVL) text

`[nvl]` switches from the message window to a full-screen page: each line
that follows is added to the page under the previous ones instead of
replacing them. `[nvl.clear]` starts a new page, and `[adv]` returns to the
message window and discards the page.

```pxstory
[nvl]
桜の季節が、また巡ってきた。
@湊 「……ああ」
[nvl.clear]
新しい頁。
[adv]
```

- The HUD needs a `RichTextLabel` named `NVLText`. The Player shows it (or a
  group named `NVLPanel` around it) in NVL mode and hides `Dialogue`,
  `Speaker` and `MessageWindow` (or a group named `ADVPanel`); `dialogue.nvl`
  is bindable UI data for anything else that should follow the mode.
- A speaker's line appears as `【name】text`; lines are separated by an empty
  line, the newest one types out like ADV text, and inline styles and ruby
  work as in the message window.
- A line that would overflow `NVLText` at its font size starts a new page by
  itself, so long passages need no manual `[nvl.clear]`.
- Every line also goes to the backlog as usual. The page and the mode are
  saved, restored after loading and rolled back with the line they belong to.


### Staff roll

`[credits]` scrolls a staff roll from below the screen to above it, then the
Story continues:

```pxstory
[hud visible=false]
[bg black]
[credits duration=60s skippable=false size=32 color=#FFFFFF]
# シナリオ
Owen Liu

# 原画
[image logo]
[endcredits]
[hud visible=true]
```

- Each line of the block is one centred item: text, a `#` heading (1.5x
  the size), `[image name]` (a `storyAssets.bg` name or a path; images wider
  than the screen are scaled down), or an empty line as a gap. `;` lines are
  comments; leading and trailing empty lines are dropped. Text is drawn as
  written: inline tags are not read inside a roll.
- `duration` is the whole scroll, 1s–600s (default 30s). With the default
  `skippable=true` a click or skip ends the roll; `skippable=false` ignores
  them until it has finished. `size` is 8–200 pixels (default 32), `color`
  is `#RRGGBB(AA)` (default white) and `font` a project font file (default:
  the locale's first `fontChain` font).
- The roll is drawn over the Stage, under the HUD and message window, so
  hide the HUD first as above and choose the background behind it.
- The whole block is one operation and one `.pxids.json` entry; a locale may
  change its lines and images. A save made during the roll resumes after it.
- Errors: a missing `[endcredits]` (or one without a block) is
  `PXSTORY1270`, a bad option `PXSTORY1271`, and an unsupported or empty
  body `PXSTORY1272`.


## Macros

A macro names a block of Story lines that repeats with small changes. It is
expanded where it is called when the Story compiles, so it needs no
JavaScript (use a `.pxextension` command when the Player itself must do
something new):

```pxstory
[macro scream who line volume=150%]
[se se9022]
[shake 1320ms 6 target=window]
@%who [size=%volume]%line[/size]
[endmacro]

[scream 湊 「ぎゃああああ」]
[scream who=雫 line=「うるさい！」 volume=200%]
```

- `[macro name ...]` lists parameters: a bare word is required, `name=value`
  has a default, and `name:type` says what it takes (below). The body runs to
  the next line that is exactly `[endmacro]`; a missing one is `PXSTORY1190`.
- A comment line directly above `[macro]` is the command's one-line
  description: editors show it beside the command.
- A call passes values in order or by name. In the body `%param` is replaced
  by the value as written and `%%` by `%`; any other `%` is left alone. A value
  used inside a command argument should be quoted there if it may contain
  spaces (`[say speaker=%who text="%line"]`).
- A macro may call other macros; a call cycle is `PXSTORY1194`. Its name may
  not be a built-in command, an extension command or an inline text tag
  (`PXSTORY1191`), parameters must be unique names with a known type
  (`PXSTORY1192`), and a call with a missing, extra or unknown value is
  `PXSTORY1195`; its hint is the call written in full. A body cannot
  hold labels, `[id]` or `[macro]` (`PXSTORY1193`): every call would repeat
  them.
- Definitions are local to their Story file and may come after their calls,
  unless they live in a shared macro file (below).
- Diagnostics and the source map point at the call; the diagnostic details
  name the macro, where it is defined and, for a syntax error inside the
  expanded body, its body line.
- Each expanded operation takes the call's identity plus its line in the body
  (`<call>/m0`, `<call>/m1`, ...). The call's entry in the file's
  `.pxids.json` pins the whole expansion, so saves and read-text
  marks survive edits elsewhere. Changing a macro's body renumbers the lines
  of every call, like editing those lines in place.

### Typed parameters: your own commands

Give each parameter a type and a macro becomes a command of your own: a call
with a wrong value is a build error (`PXSTORY1198`) whose hint is the call
as it should be, and editors offer the same pickers as for built-in commands.
Two commands a beginner might write:

```pxstory
; 角色登場：角色從左邊走進來，站好，播放音效
[macro 角色登場 誰:character 表情:text=smile 位置:position=center 音效:se=door 音量:number=80]
[show %誰 %表情 offstage-left transition=none]
[move %誰 %位置 duration=800ms]
[se %音效 volume=%音量]
[endmacro]

; 章節標題：換到標題卡，停一下
[macro 章節標題 標題:text 停留:text=2s 樣式:fade|dissolve=fade]
[transition %樣式 1s]
[chapter %標題]
[wait %停留]
[endmacro]

[角色登場 白音 位置=left]
[角色登場 小春 happy center-right 音效=bell]
[章節標題 第一章]
```

| Type | Takes | Example |
| --- | --- | --- |
| `text` | anything (the default) | `第一章` |
| `number` | a number | `80`, `-1.5` |
| `flag` | `true` or `false` | `true` |
| `character` | a character's alias or display name | `白音` |
| `position` | a [stage position](#where-characters-stand) | `center-right` |
| `transition` | a [transition](#transitions) style | `fade` |
| `bg`, `sprite`, `bgm`, `se`, `voice`, `ambience`, `rule`, `video` | a file of that kind, by its short name | `door` |
| `a\|b\|c` | one of the listed words | `fade` |

`[角色登場 白音 位置=centre]` is `PXSTORY1198` with the hint
`Write the call as [角色登場 誰=白音 位置=center]`; an unknown character or
file suggests the closest one. A default must fit its type (`PXSTORY1192`,
hint `[macro greet times:number=1]`). Types are checked where the macro is
called, so a call another macro makes is checked too. A misspelt name
(`[角色登塲 白音]`) is `PXSTORY1199` with `Did you mean [角色登場]?`, as for a
built-in command.

A typed macro is the Story language's one way to make a command of your
own: there is no separate "custom command" construct. A complete example on
the Starter's characters, with a shared command file and a subroutine, is
[docs/examples/custom-commands](examples/custom-commands/main.pxstory). Use a
[subroutine](#subroutines-call-with-values-and-a-result) instead when the
lines compute a value to give back (`[call] … -> result`) or must keep their
own local variables.

#### What an editor shows for your command

The `;` comment lines right above `[macro]` document it. A line that starts
with a parameter's name and `:` (or `：`) describes that field; a name with
`@en`, `@ja`, `@zh-CN` or `@zh-TW` labels it in that language, and `@en:`
alone labels the command; every other line is the description:

```pxstory
; 角色登場：角色從左邊走進來，站好，播放音效
; 誰：登場的角色
; 誰@en: Who enters
; 音效：登場時的聲音
; @en: Character enters
[macro 角色登場 誰:character 表情:text=smile 位置:position=center 音效:se=door]
```

PrismatiX Studio (and anything reading the [command schema](#command-schema-for-editors))
then shows `[角色登場]` as a block like a built-in command's: a character
picker labelled 登場的角色, a position picker, a sound picker with `door`
already chosen.

#### Saving lines as a command

An editor can turn selected lines into a command in one step (存成自訂指令,
save as command): the characters, stage positions and files the lines name
become typed parameters (characters are passed at the call, the rest default
to what the lines used), the lines become a `[macro]`, and a call that does
exactly what they did takes their place. `extractStoryCommand` from the
Authoring SDK does it:

```ts
import {extractStoryCommand} from "@prisx/prismatix-authoring-sdk";

const {extraction, diagnostics} = extractStoryCommand(source, {
  startLine: 12, endLine: 15, name: "登場", description: "白音走進來",
  parameterNames: {character: "誰"},   // default names: who, where, bg, sound, music, ...
  characters,                          // the project's characters: @小春 and koharu are one 誰
});
// extraction.call       "[登場 誰=白音]"
// extraction.definition "; 白音走進來\n[macro 登場 誰:character where:position=left sound:se=door]\n…[endmacro]\n"
// extraction.source     the Story with the call in place and the definition at its end
```

Values are lifted wherever the lines name them: built-in commands, extension
commands, your own commands (their typed fields) and `[call]` arguments (a
registered character, or a value the other lines name). One character is one
parameter however the lines spell it (its id, an alias, its display name in
any language) when `characters` is given, and the call passes its id; without
them, each spelling is a character of its own.

Put `extraction.definition` in a [shared macro file](#typed-parameters-your-own-commands)
instead to let every scene call it. The selection must be whole lines and
whole blocks (`[if]` with its `[endif]`), without labels, `[id]` or
`[macro]`, and the name must be free; otherwise `diagnostics` says what to
select (`PXSTORY1442`, `PXSTORY1193`, `PXSTORY1191`). As with editing the
lines in place, the replaced lines get new save identities: a save made on
one of them resumes nearby.

Macros every scene repeats belong in shared macro files, listed in
`prismatix.json` (author-only, like `storyAssets`):

```json
"storyMacros": ["Story/_macros.pxstory"]
```

```pxstory
; Story/_macros.pxstory
; 換場：先暗下來，再透過轉場圖換到新背景
[macro scene_change bg:bg rule:rule=083r time:text=1000ms]
[image.hide all]
[hud visible=false]
[bg black transition=wipe rule=%rule duration=%time]
[wait %time]
[hide all transition=none]
[bg %bg transition=none]
[transition wipe %time rule=%rule]
[endmacro]
```

```pxstory
; Story/day1.pxstory
[scene_change bg006a]
[scene_change bg012 rule=iris]
```

- Every Story in the project may call these macros. A shared macro file holds
  only `[macro]` definitions, comments and blank lines; anything else is
  `PXSTORY1196`, because it would never run. The file emits no operations
  and is not a scene.
- Names are unique across all shared files and may not be redefined by a
  Story's own `[macro]` (`PXSTORY1191`, naming the first definition).
- Calls behave exactly like calls to local macros: identities come from the
  call, so editing or moving the shared file keeps saves valid, and the
  diagnostics point at the call with the shared file and line in the
  details (`in macro scene_change (Story/_macros.pxstory:2)`).
- `storyMacros` lists 1-64 distinct project-relative `.pxstory` files
  (`PXBUILD1120`); a listed file that does not exist is `PXBUILD1121`.
  `compileStory` and `compileStoryProject` callers pass the result of
  `createStoryMacroLibrary(files)` as `storyMacros`.
- Shared macros are the place for a project's own commands: every scene
  sees them, `storyCommandSchema(commands, {macros})` lists them for editors
  (see [command schema](#command-schema-for-editors)), and
  `collectStoryMacros(document, {storyMacros})` returns the macros one Story
  can call, its own first.

## Characters, backgrounds and sound

The sample story `prismatix create` makes registers two characters, `shirone` (白音) and `koharu` (小春), each with one expression, `normal`, and one background, `street`. Reuse these without hand-writing another UUID:

```pxstory
[bg street]
[show shirone normal left x=0 y=0 scale=0.5]
@shirone
這裡就是新的背景。
[move shirone right duration=400 wait=true]
[hide shirone]
```

A new background dissolves from the previous one over `duration` (400 ms
when omitted); the first background on an empty Stage fades in the same way.
`transition=none` shows it at once, and any other [transition](#transitions)
style plays on the change.

Use `[hide all]` to fade out every character without listing its aliases.
`[hide all transition=none]` removes them immediately. Neither form clears
the background or independent stage layers. The same operation is available
to runtime scripts as `Engine.ClearCharacters(false)` or through the typed
runtime SDK as `ctx.stage.clearCharacters(false)`.

`[bg street]` works because the starter's `prismatix.json` declares
`"storyAssets": {"bg": ["Assets"]}`; `[bg Assets/Backgrounds/street.jpg]` is the
same operation.

Characters and image layers are hidden with the same verb:

| Hides | Short form | Long form |
| --- | --- | --- |
| one character | `[hide guide]` | `[hide guide transition=dissolve]` |
| every character | `[hide all]` | — |
| one `[image]` layer | `[hide image=cg1 400ms]` | `[image.hide cg1 400ms]` |
| every image layer | `[hide image=all]` | `[image.hide all]` |

`[hide image=...]` takes only a duration (`PXSTORY1245` otherwise) and
compiles to exactly the `[image.hide]` operation.

### Where characters stand

```pxstory
[show 白音 normal]
[show 小春 normal]
[show 千夏 normal]
[hide 小春]
[show 白音 left]
[move 千夏 far-right duration=1.2s ease=inOutSine]
[show 小春 normal offstage-left]
[move 小春 center-left]
[show 千夏 flip=true z=1]
```

- Positions, left to right: `far-left`, `left`, `center-left`, `center`,
  `center-right`, `right`, `far-right` (1/8 to 7/8 of the screen width), and
  `offstage-left`/`offstage-right` just outside the screen, to walk on or off
  from. They are fractions, so they hold at any resolution. The character's
  `stage.anchor` (0–1 across the picture, 0.5 when left out) in its
  `.pxcharacter` file is the point set on the position, so a picture with
  space on one side still stands where it should.
- A character shown without a position is *arranged*: everyone arranged
  shares the stage evenly, in the order they came on, and slides aside
  (0.45 s, eased at both ends; 0.3 s with automatic motion off) when someone
  arrives or leaves. A character given a position stays
  there. `[arrange off]` stops this: characters shown without a position go to
  `center` and nobody moves for others; `[arrange on]` turns it back on. The
  setting holds from that line on, across scenes, and is saved.
- Showing a visible character at another position moves it there (0.4 s).
  `[move name position]` moves with `duration=` (600 ms when left out) and
  `ease=` (`outCubic`; the names `[bg]` takes); `wait=true` holds the Story
  until it arrives. A newcomer comes in as [automatic
  direction](#automatic-direction) has it.
- `x=`/`y=` shift a character by that many pixels from its position, `z=`
  (−99 to 99, 0 when left out) puts it in front of characters with a lower
  `z`, and `flip=true` mirrors it to face the other way (`flip=false` turns it
  back). Each stays until changed.
- Saves and rollback keep every position, offset, `z`, facing, the
  arrangement and a move in progress: loading a save made mid-move goes on
  with the move from where it was. Skipping finishes moves at once.
- Spellings from elsewhere are errors with the line to write:
  `[show kei centre]` is `PXSTORY1128` with the hint `[show kei center]`.

### Automatic direction

With no staging written, the Player directs a scene the way a commercial VN
does. Everything is small, eased at both ends and finished at once while
skipping:

- **Focus.** While two or more characters stand on stage, the one speaking
  is drawn as usual and the others a little dimmer (78%, a touch cool) and
  1.5% smaller, changing over 0.3 s. It follows whoever speaks, also someone
  who was not the last speaker; narration, or a voice from off stage, lights
  everyone. A newcomer who is not speaking comes in already dimmed.
- **Entrances and exits.** A character comes in from the side it stands on
  (2% of the stage width over 0.5 s; at the centre it rises 1.2% of the
  height) while it fades in, and drifts 1.5% towards the nearer edge as it
  fades out. The others make room as described above.
- **Camera.** A new background (with its own dissolve) settles in from 3.5%
  closer over 2.6 s. When someone joins a scene already under way, the
  camera leans 1.5% closer and 3% of the way towards them, holds, and
  returns (4.4 s in all).
- **Expressions** cross-fade without the character going see-through: the
  old picture stays opaque under the new one until that is mostly in.

```pxstory
[direction off]
[direction camera=off]
[direction on]
@白音[direction=off] （小聲）……。
```

| Write | 中文 | What it does |
| --- | --- | --- |
| `[direction off]` / `[direction on]` | 自動演出 關／開 | from this line on, across scenes, saved; `on` returns to the project's settings |
| `focus=on\|off` | 聚焦 | the speaker in focus |
| `camera=on\|off` | 運鏡 | the settle and the lean |
| `motion=on\|off` | 進退場 | slides in and out, unhurried making room |
| `@name[direction=off]` | 自動演出 關 | this line leaves the focus where it is |

- Per project: `"player.direction": false` in `prismatix.json`'s `settings`
  turns it all off, `{"camera": false}` a part; on when left out. Every Player,
  the Preview Host and the Web Preview read it.
- Explicit staging wins: a `[camera]` move (the lean eases out of its way and
  waits until the camera is back at rest), a framed `[bg]` (no settle),
  `transition=none` or another `transition=` style (no slide, no settle), an
  offstage position (no slide).
- The player's **reduced motion** setting keeps the focus but drops the
  camera and the slides: characters only fade.
- Saves and rollback keep `[direction]` and whom the focus is on; a loaded
  save or a rolled-back line shows the focus and the camera settled. Mistakes
  are `PXSTORY1430`–`PXSTORY1433`, with the line to write.

### Stage dressing

One line each, with tasteful defaults; each fades in and out eased,
finishes at once while skipping, is saved by what it is going to (a loaded
save or a rolled-back line shows it settled) and draws with the 2D renderer
alone, so it looks the same on every graphics tier and in the Web Player
(only `[tone gray]` needs `graphicsTier: "gpu-effects"`). A worked example
on the Starter's art is [docs/examples/stage-direction.pxstory](examples/stage-direction.pxstory).

```pxstory
[particles snow]
[particles rain amount=heavy wind=-1 layer=back]
[particles none]
[tone evening]
[tone color=#FFB070 amount=0.5 2s]
[tone none]
[mask vignette]
[mask image=heart]
[mask none]
[letterbox on]
[curtain on color=#FFFFFF]
[caption 三年前 · 東京]
[caption 遠い日の歌 style=subtitle]
[caption none]
```

| Write | 中文 | Values (default first) | Takes |
| --- | --- | --- | --- |
| `[particles kind]` | 粒子 | `snow` 雪, `rain` 雨, `petals` 花瓣, `dust` 塵埃, `embers` 火星, `none` 無 | `amount=` 數量 `normal` 適中 / `light` 稀疏 / `heavy` 濃密; `wind=` 風 −3…3 (0); `layer=` 層 `front` 角色前 / `back` 角色後; `duration=` (1s; 1.5s for `none`) |
| `[tone look]` | 色調 | `evening` 黃昏, `night` 夜晚, `sepia` 懷舊, `memory` 回憶, `gray` 灰階, `none` 無 | `color=` 顏色 instead of a look; `amount=` 強度 0…1 (1); `duration=` (800ms) |
| `[mask shape]` | 遮罩 | `vignette` 暗角, `memory` 回憶, `scope` 望遠鏡, `keyhole` 鑰匙孔, `none` 無 | `image=` 圖片 instead of a shape; `amount=` 強度 0…1 (1); `duration=` (800ms) |
| `[letterbox on\|off]` | 遮幅 | | `size=` 高度, each bar, 0…0.4 of the screen (0.12); `color=` (black); `duration=` (800ms) |
| `[curtain on\|off]` | 布幕 | | `color=` (black); `duration=` (1s) |
| `[caption words]` | 字幕 | `none` clears it | `style=` 樣式 `place` 地點時間 / `subtitle` 字幕; `at=` 位置 `top-left`…`bottom-right` (top-left for a card, top for a subtitle; every place keeps clear of the message window and of where the HUD shows `[notice]`s); `duration=` how long it stays (4s for a card; a subtitle stays until the next caption) |

- **Particles** are the Player's own sprites (a soft flake, a rain streak, a
  petal, a glow), in depth: nearer ones are bigger, faster and brighter. A
  field starts already full and fades in. One field per layer: `front` is in
  front of the characters, `back` behind them and in front of the
  background. Caps at `heavy`: rain 828, snow 810, petals 297, embers 198,
  dust 108 particles per layer (about half at `normal`), one draw call per
  layer, worked out from a seed, so a replay, a save and a rollback show the
  same flakes.
- **Tone** grades the Stage, darker or warmer towards the ground: evening is
  a low sun (a warm glow from the sky, blue pulled down), night dark and cool,
  sepia an old brown photograph, memory pale and hazy with lifted blacks.
  Where the game has `graphicsTier: "gpu-effects"`, `sepia` and `memory` also
  desaturate; elsewhere they flatten the colours under their wash.
  `gray` desaturates only, so it needs that tier (`PXBUILD1025`).
- **Masks** draw over the Stage and particles, under captions and the
  message window: `vignette` darkens the edges (most at the corners),
  `memory` washes them out white, `scope` and `keyhole` cover all but their
  shape. `image=` is your own picture: its dark parts cover, its white parts
  show the Stage.
- **Letterbox** bars and the **curtain** cover the Stage; captions and the
  message window stay above them, so `[curtain on]` then a caption or
  narration is text on a black screen. With the stock HUD the message window
  becomes a film subtitle while the bars are up: the line centred in the
  bottom bar (at least 12% of the screen, two lines), the speaker's name
  before it, the quick menu away (keys and the right-click menu still work).
  A HUD of your own follows the bars through `stage.letterbox` and
  `stage.letterboxOn` (ui-reference.md).
- A **caption** card rises a little into place with a thin rule under it and
  leaves by itself; a subtitle sits on a soft band. Its words are Story text,
  filled in as a line is: `{name}` values, `{gold * 2}`, inline `[if]` and
  tags such as `[b]`; a translated Story translates them, and a caption on
  screen when the player switches language (or loads a save in another
  language) changes to that language at once. Every `at=` keeps
  clear of the message window. Screen readers read it (`stage.caption`, the
  stock HUD's status label) and self-voicing reads it aloud. Quote words that
  hold `=`: `[caption "1 = 2"]`.
- Mistakes are `PXSTORY1142` and `PXSTORY1434`–`PXSTORY1441`, each with the
  line to write (`[particles sakura]` hints `[particles petals]`,
  `[mask off]` hints `[mask none]`).

Character actions move a visible character relative to where it stands and
always return it to rest, so they never change its slot or saved placement:

```pxstory
[act guide nod]
[act guide jump size=30 duration=250ms loop=2]
[act guide float loop=-1]
@guide[act=hop] わっ！
[act guide stop]
```

Presets are `hop`, `jump`, `startle`, `yawn`, `bow`, `nod`, `nods`,
`tremble`, `shake-head`, `sway`, `float`, `wiggle`, `dip`, `lift`,
`nudge-right`, `nudge-left`, `bob` and `waver`. `size` is pixels (percent
for `startle`/`wiggle`, degrees for `sway`), `duration` is one segment (at most
600s), `loop=-1` repeats until `[act alias stop]`, and `ease` is `linear`,
`in`, `out` or `inout`. A looping action is saved and resumes after loading.
The same presets play on the background and image layers (see below).
`wiggle` stretches in anti-phase like Artemis ウゴウゴ: while the width
shrinks by `size` percent the height grows by the same amount, and back.

`[se.stop duration=500ms]` stops every playing sound effect (fading out over that time), `[se.stop channel=2]`
only channel 2 (see below), and `[voice.stop]` stops the current voice.
`[shake 300ms 5 target=window]` shakes only the message window layer instead
of the Stage.

With `dir=` a shake follows the Artemis `quake` curve instead: the view jumps
`amplitude` pixels one way, then swings across `count` times (default 10),
each swing 0.85 times the last and rounded up to whole pixels, and settles.
`dir=h` moves horizontally, `dir=v` vertically, and `dir=r` vertically on that
curve and horizontally at twice its rate. Each swing lasts
`duration / (count + 0.5)`, the first half as long, so the Artemis default
(size 6, 60 ms per swing, 10 swings) is:

```pxstory
[shake 630ms 6 dir=r]
[shake 330ms 4 dir=h count=5 target=window]
```

A running shake of either kind is saved with the Stage. A bad `dir` or a
`count` outside 1–100 (or without `dir`) is `PXSTORY1154`.

`[auto on]` makes the Story read itself until `[auto off]`, like Artemis
`autoplay`: `speed=` sets milliseconds per character (0–1000) and `wait=` the
pause after each line (at most 60 s); either left out keeps the player's
setting. `lock=true` also ignores the player: clicks, keys, the HUD menus,
backlog, rollback and skip do nothing until `[auto off]`. Without a lock a
click advances at once and reading continues. `[skip.stop]` ends skipping,
and `[skip.disable]` refuses skip (Ctrl included) until `[skip.enable]`.
A choice ends an auto section, as it would otherwise wait for a click the
lock refuses.
The auto section and the skip lock are saved with the game. Invalid values
are `PXSTORY1156`.

```pxstory
[auto on speed=20 wait=2500ms lock=true]
……静かな夜だった。
[auto off]
```

`[hud visible=false]` hides the message window and HUD until the next line
shows them again; `[hud visible=true]` shows them at once. Both fade over
200 ms unless `duration=` says otherwise (`[hud visible=false duration=1s]`, at most
10 s, `duration=0` switches instantly, as Artemis `msgoff`/`msgon time=`). The
Story does not wait for the fade, and later automatic fades use 200 ms again.

`bgm`, `ambience`, `se` and `voice` accept `volume=0..100`, the level of that
one cue in percent of its bus (the Config volume stays in charge).

Sound effects without a channel overlap freely and are forgotten by saves.
`channel=1..64` gives a cue its own channel, as Artemis `se id=` does: a new
cue on a channel replaces the one playing there, the cue's `volume` applies to
that channel only, and a channel may `loop=true` and `fade` in. A looping
channel is saved with its position and resumes after loading or rollback;
one-shot channel cues are transient like any sound effect. While skipping,
one-shot cues are dropped but loops still start.

```pxstory
[se rain channel=2 loop=true fade=500ms volume=40]
[se door channel=1 volume=60]
; the knock cuts the door off
[se knock channel=1]
; the rain only, then everything (pool and channels)
[se.stop channel=2 duration=1s]
[se.stop]
```

A channel outside 1–64 is `PXSTORY1177`; `loop` and `fade` on an `se` without
a channel stay errors (`PXSTORY1147`, `PXSTORY1146`). The ambience bus remains
for a single background loop that follows the ambience volume setting.

`[flash color=af4154 alpha=0.6 duration=300ms loop=2]` washes the screen with
a colour: it rises to `alpha` and falls back, `loop` times, each taking
`duration`. It is skipped while fast-forwarding.

### Framing, image layers and whole-screen transitions

A background can be framed instead of filling the screen. `x`/`y` place the
image's top-left corner as if it were unscaled, `zoom` and `rotate` apply
about `anchor` (image pixels; the image centre when omitted), and the
`from-*` values start an eased move over `duration`. Repeating `[bg]` with
the same image pans or zooms it; omitted framing values are kept:

```pxstory
[bg street-wide x=-800 y=-473 zoom=0.9 anchor=1920,1126]
[bg street-wide x=-200 duration=4s ease=inOutSine]
```

`[image]` places a named layer with the same framing, plus `alpha` (0–1) and
`z` (below 0 is behind characters, 0 and above in front). A new layer with a
`duration` fades in; `[image.hide name]` or `[image.hide all]` fades out and
removes it:

```pxstory
[image cg1 ev_park_01 x=-300 y=-616 zoom=0.35 anchor=960,947 z=10 duration=400ms]
[image.hide cg1 400ms]
```

`[act]` plays the character presets on the background and on image layers
too: `bg` is the background and `image=` names a layer placed by `[image]`:

```pxstory
[act bg shake-head size=10 duration=100ms loop=-1]
[image smoke fog x=-768 zoom=1.5 anchor=1728,540 z=11]
[act image=smoke float size=100 duration=5s loop=-1]
[act image=smoke stop]
```

The image keeps its framing. Movement is in image pixels, so it follows the
image's `zoom`; `sway`, `startle` and `wiggle` turn and scale about the
image's `anchor` (its centre when unanchored), and a background that fills the
screen turns about the screen centre. Another image in the layer, or a new
background, ends the action; reframing the same image keeps it running. A
looping action is saved with its layer and resumes after loading. Only one
action runs per target: a new `[act]` replaces the running one from its
current pose. `[act character=bg nod]` still reaches a character aliased
`bg`. An `image=` name that no `[image]` in the same Story shows is a warning
(PXSTORY1176), since another Story may have placed that layer.

`[act window hop size=5]` plays any character action preset on the message
window.

### Transitions

`[bg]`, `[show]`, `[hide]` and `[face]` take a transition with `transition=`;
`[transition]` reveals every Stage change since the last displayed frame at
once. Stage the changes with `transition=none`, then transition; `[transition]`
waits unless `wait=false`, and a click or skip moves on:

```pxstory
[bg classroom transition=fade duration=1.5s]
[bg night transition=fade color=#FFFFFF hold=300ms duration=2s]
[bg park transition=slide-left duration=800ms]
[hide all transition=none]
[bg sky transition=none]
[show guide smile center transition=none]
[transition wipe 1s rule=iris softness=0.3]
[transition.default fade 1s]
[bg street]
```

| Style | What it does | Takes |
| --- | --- | --- |
| `dissolve` | the new picture fades in over the old (the default) | |
| `fade` | the old picture fades to a colour, stays, and the new one fades in | `color=#RRGGBB` (black), `hold=` (time on the colour, part of `duration`) |
| `slide-left`, `-right`, `-up`, `-down` | the new picture slides in that way over the old one | |
| `push-left`, `-right`, `-up`, `-down` | the new picture pushes the old one out that way | |
| `wipe-left`, `-right`, `-up`, `-down` | an edge sweeps across that way | `softness=` |
| `wipe` | reveals through a rule image, its dark parts first | `rule=` (needed), `softness=` (0–1, 0.25), `reverse=true` |
| `pixellate` | the old picture breaks into blocks, the new one forms from them | |
| `none` | at once | |

- `duration=` is the whole transition, 500 ms when left out (400 ms for the
  dissolve of `[bg]`); `[transition]` also takes the style and the time
  without names, in either order: `[transition 1s fade]`.
- Every Player carries seven rule images for `wipe`: `horizontal`,
  `vertical`, `diagonal`, `iris`, `blinds`, `checker` and `noise` (original
  pictures generated by `scripts/generate-rule-images.mjs`, CC0). Your own are
  grayscale pictures under `storyAssets.rule`, any size; a built-in name
  wins over a file of the same short name, which its path still reaches.
- `[transition.default style ...]` is what every later `[bg]` of the same
  Story file uses when it names no transition; `duration=` and the style's
  arguments on the `[bg]` line still apply. `[transition.default dissolve]`
  goes back to the default.
- On `[bg]`, `[show]`, `[hide]` and `[face]`, `dissolve` is the command's own
  fade and the Story goes on while it plays; any other style plays over the
  whole screen, message window included (as Ren'Py's `with` does), and the
  Story waits for it like `[transition]`: a click or skip finishes it. `transition=auto` on `[show]` and `[face]`
  crossfades only the face of a layered portrait (see below).
- A transition starts once every new picture is decoded and on the GPU:
  until then the screen keeps the frame before the change, so a large image
  never appears partway through. It then runs on real time, so a slow frame
  shows as one larger step and the transition still ends on time. The only
  pause inside a transition is a `fade`'s `hold=`.
- Skipping finishes a transition at once. A save made during one loads the
  finished picture, and rollback returns to the line's finished picture.
- Every style runs on every graphics tier, the web Player's basic tier
  included; if a rule image cannot be read the transition is a dissolve.
- Names from other engines are errors with the line to write:
  `[transition crossfade 1s]` is `PXSTORY1285` with the hint
  `[transition dissolve]`, `transition=wipeleft` suggests `wipe-left`, and a
  `wipe` without `rule=` is `PXSTORY1287`.

A [custom render effect](ui-reference.md#custom-render-effects) plays from
Story too (it needs `graphicsTier: "gpu-effects"`). A `transition` effect
reveals the change through its shader with `[transition effect=...]` instead of
a style, and the line's other arguments are its uniforms; a
`stage` effect comes in over `duration` (500ms by default) and stays until
`[effect none]`. Either takes its uniforms by name: one number, `x,y` for a
`vec2`, or `#RRGGBB(AA)` for a `color`. The build checks each name, its
number of values and its declared range (`PXBUILD1027`), and that the effect
has the right `targetLayer` (`PXBUILD1026`):

```pxstory
[bg street transition=none]
[transition 1.2s effect=ink-wipe softness=0.2]
[effect dream-tone 1s amount=0.8 tint=#FFE0C0]
@guide 夢の中みたい。
[effect none]
```

### Changing only the face of a layered character

When a character's expressions are role-tagged `.pxportrait` descriptors
(see [layered portraits](#layered-portraits)), each expression is a body
(`base` layers) plus a face (`expression` layers), and an alias such as
`body01_e0022` names both. `[face]` changes only the face and keeps the
body, pose, position, offset, scale and turn on stage:

```pxstory
[show 雫 body01_e0022 center]
@雫「……」
[face 雫 e0023]
@雫「えへへ」
[face 雫 body00_e0001]
```

- The face is the file name, without extension, of the expression layer
  image (`e0023` for `.../e0023.png`; several layers join with `+`), or an
  expression alias whose face to use.
- The compiler lists, for every body of that character, the expression that
  shows this face; the Player picks the one whose `base` layers match the
  portrait on stage and switches with `transition=auto` (only the face
  crossfades). Any other [transition](#transitions) works as for `[show]`.
- A character without layered expressions is `PXSTORY1261`; a face no
  expression shows is `PXSTORY1262`; `[face]` without a character and a face
  is `PXSTORY1260`. At run time a body with no such face, or a character not
  on stage, leaves the image unchanged and logs warning `PXVN6102`.
- The message-window face option `@雫[face=...]` is a different feature: it
  picks the face image shown inside the message window for one line.

### Expressions and image files

To add an expression, add a source image and an expression with `assetPath` in the character's file (`Characters/shirone.pxcharacter` in the sample story), then select its alias with `expression=...`. The Authoring project compiler generates canonical character, expression, and asset UUIDs when omitted; no catalog entry is needed for that image. For example, `{"name":"Happy","aliases":["happy"],"assetPath":"Assets/Characters/shirone/happy.png"}` is enough inside `expressions`. TypeScript generators can use the exported `CharacterSourceDocument` type; the stricter `CharacterDocument` type describes the published canonical file. Validate this shorthand with `compileProject` or `prismatix validate`, not the low-level `validateDocument("character")` canonical checker. The generated IDs follow the character file, the expression's first alias and its image path: keep those stable across save-compatible releases, or pin `id`/`assetId` explicitly before renaming; a file move is not automatically a save migration. Positions are listed under [where characters stand](#where-characters-stand).

For a dynamically selected family of UI/media files, put the containing
directory in the project's `resourceIncludes`, for example
`"resourceIncludes": ["Assets/UI/Original"]`. UI controls can still use
ordinary paths; do not also list every file in `assets` unless it needs a
stable catalog identity. `prismatix validate` reports `catalogIncludeOverlap`
so large duplicate inventories are visible.

### Music, sound and voice

After registering suitable decodable media, the compiler accepts:

```pxstory
[bg Assets/garden.png]
[bgm Assets/evening-intro.wav then Assets/evening-loop.wav fade=250ms]
[ambience Assets/rain.wav loop=false fade=100ms]
[se Assets/bell.wav]
[voice Assets/greeting.wav]
@guide
歡迎回來。
```

`bgm` and `ambience` accept `fade` (milliseconds by default, or a `ms`/`s`
suffix) and `loop=true|false`; `bgm.stop` and `ambience.stop` take
`duration=` for their fade-out.

A line without a voice of its own plays the recording named by its line ID,
`Content/Audio/Voice/<line ID>.ogg` (or `Content/Audio/Voice/<locale>/…`
for a language's own voice set); `prismatix voice script` lists the file
each line expects and `prismatix voice check` what is missing
([Translation and voice](localization.md#voice)).

#### Music that loops like a soundtrack

```pxstory
[bgm theme]
[bgm battle fade=2s volume=80]
[bgm opening then theme]
[bgm theme loop-start=12.5s loop-end=60s]
[bgm.queue ending loop=false]
[bgm.next fade=1s]
[bgm.queue.clear]
[bgm.pause]
[bgm.resume]
[bgm.stop duration=3s]
```

- `fade=` on `[bgm]` cross-fades: the playing track fades out while the new
  one fades in. `[bgm x]` while `x` already plays alone changes nothing, so
  it does not restart after a jump, a skip or a repeated line.
- `[bgm a then b then c]` plays each track once and loops the last, with no
  gap between them. `[bgm.queue b]` adds tracks after the current one: a
  looping track finishes its pass first. `[bgm.next]` goes on to the next
  queued track now (with `fade=`, cross-fading), and `[bgm.queue.clear]`
  forgets the queue, so the current track loops again.
- Loop points come from the file: `LOOPSTART` and `LOOPEND` or `LOOPLENGTH`
  comments in Ogg Vorbis, Opus or FLAC, or the first forward loop of a WAV
  `smpl` chunk. The track plays from the start, then repeats from the loop
  start to the loop end, sample for sample. `loop-start=` and `loop-end=` on
  the line (`12.5s`, `800ms`, or a whole number of samples) override them,
  each on its own; the same works on `[ambience]` and `[bgm.queue]`.
  `prismatix inspect-audio <file>` prints the points the Player will use.
  - Comment names ignore case, and `LOOP_START` or `LOOP-START` reads as
    `LOOPSTART`. A value is a whole number of samples (as RPG Maker and most
    loop tools write it) or a time `SS.sss`, `MM:SS.sss` or `HH:MM:SS.sss`,
    turned into samples at the file's rate (Opus counts at 48 kHz). A value
    that is neither is ignored.
  - `LOOPEND` wins over `LOOPLENGTH`; `LOOPLENGTH` counts from the file's
    own `LOOPSTART`. If a comment appears twice, the later one counts.
  - In a WAV file, the first `smpl` loop of type forward (0) whose end is
    after its start counts; its end sample is included. Other loop types and
    later loops are not read.
  - A start at or past the end of the track becomes 0; an end past the track,
    or not after the start, becomes the end of the track.
- MP3 has no loop comments: give the points on the line. MP3 encoders also
  add a little silence at the start and the end, so a whole-file MP3 loop and
  MP3 tracks queued one after another can have a short gap, and sample
  numbers count that silence. Use Ogg (Vorbis or Opus) or FLAC for music that
  loops. Distribution transcoding keeps files with loop points as they are.
- `[bgm.pause]` holds the music where it is and `[bgm.resume]` goes on from
  there; a pause is saved.
- Saves keep the track, the queue, the loop points and whether it is
  paused. Loading a save made before the loop start (during the intro)
  starts the track again from its beginning; a save made in the loop resumes
  from the loop start. Either way the music fades in over 250 ms. Rollback
  and switching the language return to the exact sample, and leave music that
  is already right playing. Skipping never restarts music.
- Every track that plays is recorded for the music room, queued ones
  included.
The Player plays `.ogg` (Vorbis or Opus), `.opus`, `.flac`, `.mp3`, `.wav`,
`.aiff`/`.aif`, `.voc` and `.au`; any file name works, including spaces, dots
and non-Latin characters. Other formats (`.m4a`, `.aac`, `.wma`, `.mid`) are
build error `PXSTORY1178`: convert them first.
Unsupported options on `voice` and on `se` without `channel=`, invalid timing, and unsafe paths are
authoring errors instead of silently changing playback. A missing reference is a build diagnostic.

### Opening UI routes and timelines

`[ui route=save operation=push]` opens a Player route from the Story;
buttons use [Player actions](ui-reference.md#player-actions) instead. A
screen of the project's pushed over the HUD this way, such as a chapter card
right after `[chapter 第一章 天台]`, binds that title as `chapter.title`, and
goes back to the HUD with a button running `overlay.close`, Escape or a
right click. It may be the Story's first command.

`[notice 獲得了鑰匙]` (顯示提示) shows a short notice on the HUD for 2.5
seconds (`duration=` up to 60s): the `notice.text` channel any screen can
bind, the same one variable notices use. Its words are filled in as a line's
are (`[notice 得到了 {道具}]`) and translated with the Story. A seek to a
later line, a load or a rollback does not show it again.

```pxstory
[notice 獲得了鑰匙]
[notice "Found {item}" duration=4s]
```

A registered `.pxtimeline` plays with its resource reference, and
`[timeline Content/Motion/intro.pxtimeline await=true speed=1.25]` waits for
it and sets its playback rate:

```pxstory
[timeline Animations/greeting.pxtimeline]
```

`.pxtimeline` (`PrismatiXTimeline`, versioned by `schemaRevision`) is the
timeline format; `"loop": true` repeats it. A `.pxanim` (`PrismatiXAnimation`,
the same clip with UUID ids) from 0.1.0 still plays, and its `version` field
may be left out; write new timelines as `.pxtimeline`.

## Variables and conditions

Declare a variable in Story with `[var]`; no JSON is needed:

```pxstory
[var affection=0]
[var met_aoi=false scope=profile]
[var nickname="湊"]
[var ratio=0 type=number]
```

- `name=default` gives the name and default value. The type follows the
  default (`0` integer, `0.5` or `0.0` number, `true`/`false` boolean,
  anything else string) unless `type=boolean|integer|number|string` says otherwise; `scope`
  is `session` (the default) or `profile`.
- A declaration emits no operation and takes no entry in the `.pxids.json`
  sidecar. The build merges every Story's declarations into the compiled
  `game.pxgame`, so the Player, saves and UI bindings see an ordinary catalog
  variable. `[set]`, `[add]`, `[input]`, `[if]` and choice conditions check
  names and types against it; an unknown name is `PXSTORY1122` (`PXSTORY1133`
  in a condition), reported on the name itself. `{name}` in a line or choice
  text shows the value (below).
- Declaring the same variable again (in another scene, for example) is fine
  when it agrees; a different type, scope or default, including one that
  disagrees with the `.pxgame` file, is `PXSTORY1251` naming the first
  declaration. A malformed `[var]` is `PXSTORY1250`, and `[var]` inside a
  macro is `PXSTORY1252` (declarations are read before macros expand).
  `scope`, `type`, `min`, `max`, `clamp` and `catalog` cannot be variable names in `[var]`.

A number may have a range: `min=` and `max=` give its ends, and `clamp` keeps
every value the Story sets inside them (`[set]`, `[add]`, a command's result;
an integer stays whole):

```pxstory
[var 體力=80 min=0 max=100 clamp]
[var 好感度=0 min=-50 max=50]
```

A list or table may hold the ids of a project catalogue's records (an
inventory): `[var 背包=[] catalog=items]`, then `[list.add 背包 "herb"]`.
Screens show each item's picture, name and description from the catalogue
([UI reference](ui-reference.md#catalogues-an-inventory-with-pictures-names-and-descriptions)).
A catalogue the game catalog does not have is `PXSTORY1258`.

Screens bind `vars.體力.percent` (0 at `min`, 1 at `max`), `.minimum` and
`.maximum` ([UI reference](ui-reference.md#story-variables-on-any-screen)), so
a meter needs no script. Without `clamp` the range only describes the meter
and the value may leave it (the share stays 0 to 1). `min` above `max`, a
range on text, a flag or a list, `clamp` without `min` or `max`, and a clamped
variable that starts outside its range are `PXSTORY1250`. In
`Content/game.pxgame` the same is `"minimum"`, `"maximum"` and `"clamp"`.

A hand-written catalog still works and may be combined with `[var]`, for
example by setting `"gameCatalog":"Content/game.pxgame"` in the project and
creating:

```json
{"format":"PrismatiXGame","schemaRevision":1,"variables":[{"name":"affection","type":"integer","default":0,"scope":"session"}],"gallery":[],"unlockables":[]}
```

```pxstory
[set affection=1]
[if affection > 0]
白音記得這個約定。
[else]
故事才剛開始。
[endif]
```

`[set]` stores a value or a calculation. After `=` comes either a value
(`[set affection=3]`, `[set route="aoi"]`) or an expression in the grammar
conditions use:

```pxstory
[var gold=100]
[var price=30]
[var hero="湊"]
[var title=""]
[var rich=false]
[set gold = gold - price * 2]
[set title = hero + "さん"]
[set rich = gold >= 1000]
[set gold = max(gold, 0)]
```

- `+ - * / %`, comparisons, `&& || !` and parentheses work as in `[if]`;
  `+` also joins text. `gold-1` is `gold` minus 1 (no variable name has a
  `-`).
- The result must fit the variable: `PXSTORY1123` otherwise. `/` always
  gives a fraction, so an integer variable needs `round()`, `floor()` or
  `ceil()` around a division (`[set half = floor(gold / 2)]`). A division by
  a literal `0` is `PXSTORY1254`, like any other expression mistake.
- When the Player meets a calculation that fails (a variable whose type the
  compiler could not see, a division by zero at run time), it logs
  `PXVM7603` and leaves the variable unchanged. An integer variable takes a
  whole result such as `4.0` as `4` and refuses `2.5`.
- Text is always quoted. A bare word is a variable: `[set route=common]`
  copies the variable `common`, and when no variable has that name it is
  `PXSTORY1257` with the hint `[set route="common"]`. This holds wherever a
  value is written: `[set]`, `[if]`, `[list.add]`, table keys and `[call]`
  arguments. (Names of assets, positions, times and labels are not values
  and need no quotes.) `[set title=]` stores the empty text.
- One `[set]` sets one variable to one value. Words left over are an error
  (`PXSTORY1254`) instead of being dropped: quote text with spaces (`[set
  title="Hello World"]`), give a second variable its own `[set]`, and write
  `scope=` on the `[var]` declaration.
- To count up or down, `[add affection 1]` or `[add affection -1]` still
  works.

#### Showing values in text: `{…}`

```pxstory
[var gold=120]
[var 所持品=["薬草", "古い鍵"]]
@店主 {gold}ゴールド、倍なら{gold * 2}。
持ち物は{所持品}、{count(所持品)}個。最初は{item(所持品, 1)}。
値段は{{gold}と書きます。
```

- `{name}` shows a variable, a parameter or `[local]` of the running
  subroutine, or a loop's variable. `{…}` holding a calculation in the
  `[set]`/`[if]` language shows its result (`{gold * 2}`, `{count(所持品)}`,
  `{item(所持品, 1)}`); it is compiled and checked like `[set]` and worked
  out by the Player when the line is shown. It changes nothing, so saves and
  rollback are not affected; a `random()` in it draws from the saved
  generator.
- `{{` shows a `{`. Anything else in braces (`（{笑}）`) is shown as written.
  `validate` warns (`PXSTORY1253`) when it is one letter off a name in
  reach, or looks like a calculation gone wrong, with what to write:
  `{所持品[1]}` → `{item(所持品, 1)}`, `{所持品.count}` →
  `{count(所持品)}`, a name that is a parameter of another subroutine →
  where it lives.
- A list shows its items joined by the player's language's list separator
  (`、` in Japanese and Chinese, `, ` otherwise), and again after a language
  switch; a table shows `name: value` pairs.
- In a translated Story (`Story/<locale>/…`) `{…}` is compiled the same way.
  A line translated by ID (`strings` in `Content/Localization/<locale>.json`,
  written by `prismatix l10n import`, [Translation and voice](localization.md))
  keeps the line's own calculations and inline `[if]`s: the translator writes
  `{gold * 2}` where the value goes and the import stores it as the line's
  compiled one. A calculation the source line does not have is refused.

#### Functions and random numbers

Expressions, in `[set]`, `[if]`, `[elseif]` and choice conditions, may call
these functions:

| Function | Gives |
| --- | --- |
| `random(min, max)` | a whole number from `min` to `max`, both included: `random(1, 6)` is a die |
| `chance(percent)` | `true` that percentage of the time: `chance(30)` |
| `min(a, b, ...)`, `max(a, b, ...)` | the smallest or largest of two or more numbers |
| `abs(x)` | `x` without its sign |
| `floor(x)`, `ceil(x)`, `round(x)` | a whole number: down, up, or to the nearest (halves away from 0, `round(2.5)` is 3) |

```pxstory
[set dice = random(1, 6)]
[if chance(20)]
黒猫が横切った。
[endif]
[choice]
- 宝箱を開ける -> chest if random(1, 10) > 3
[endchoice]
```

Random numbers come from the game's own generator, which is saved with the
game and taken back by rollback: rolling back past a `[set dice =
random(1, 6)]` and reading on gives the same number, and so does loading a
save. A Story that calls `random()` or `chance()` saves the generator from
the start, so even a save made before the first draw goes on with the same
numbers. A new game starts the generator from a fresh seed; set the
environment variable `PRISMATIX_RANDOM_SEED` to a number (or `prismatix run
--random-seed <n>`) for the same numbers in every run, in QA journeys, Play
from here and the Preview hosts. A whole-number calculation that would pass
±9223372036854775807 fails (`PXEXPR7207` at run time, `PXSTORY1254` when the
compiler sees it), and so does a whole-number literal past 9007199254740991.
An unknown function
or a wrong number of arguments is `PXSTORY1133` (`PXSTORY1254` in `[set]`).

A variable a Story reads (in `[if]`, a choice `if=` or `{name}`) that no
`[set]`, `[add]`, `[input]` or screen ever sets is the warning `PXBUILD1141`:
it always keeps its starting value. A list or table declared with items
(`[var 果物=["林檎", "梨"]]`) and never changed is read-only data, so it is
not warned about. Projects with extension scripts are not checked, since a
script can set any variable.

Use `session` for story state that belongs to a checkpoint; use `profile` intentionally for cross-session progression. Do not treat profile unlocks or preferences as ordinary rollback variables.

### Subroutines: `[call]` with values and a result

A label followed by `name=default` pairs is a subroutine: a `[call]` passes
values to it by name and may take what its `[return]` gives back.

```pxstory
[var 値段=0]
[var 所持金=500]
[call 値段を出す 品物="剣" 個数=所持金 / 250 -> 値段]
@店主 {値段}ゴールドになります。
[end]

*値段を出す 品物="" 個数=1
[local 単価=50]
[if 品物 == "剣"]
[set 単価 = 120]
[endif]
[return 単価 * 個数]
```

- A label is a subroutine when it has parameters, when a `[call]` in its
  Story names it, or when its lines hold a `[local]` or a `[return value]`
  (for a label another scene calls). Its lines run from the label to its
  first `[return]` outside an `[if]` or loop; labels before that are inside
  it.
- Each subroutine has its own scope: its parameters and `[local]`s, typed
  by their defaults. Two subroutines may each have an `n`, of different
  types. Using one outside its subroutine is an error whose hint says where
  it lives; `[local]` outside a subroutine is `PXSTORY1326` (use `[var]`).
- Every `[call]` starts afresh: the subroutine sees its arguments, its own
  `[local]`s and the game variables, never the caller's parameters or
  `[local]`s. Values go in as arguments and come out through
  `[return value]` and `-> name`. Game variables are shared.
- Arguments are written `name=value`, checked against the parameter's type
  (`PXSTORY1123`), and may be calculations with spaces (`count=gold + 1`).
  A value without a name (`[call price 5]`), `( )` (`[call price("剣")]`),
  an arrow other than `->` (`→`, `=>`) and an unknown name are
  `PXSTORY1320`, each with the line as it should be. Text is quoted
  (`品物="剣"`).
- `-> name` stores the result in a variable the caller can reach, checked
  against what the subroutine's `[return value]`s give (`PXSTORY1123`);
  `->` on a subroutine that returns nothing is `PXSTORY1320`.
- A subroutine is entered only by `[call]`: a `[jump]` or a choice to its
  label or a label inside it, and running into it from the line above, are
  `PXSTORY1324` (put `[end]` before it). Leaving it by `[jump]` or a choice
  to a label outside it is `PXSTORY1324` too: leave with `[return]`, and the
  story goes on after the `[call]`. `[return value]` outside a subroutine is
  `PXSTORY1325`; a plain `[return]` there does nothing.
- A save or rollback in the middle of a call keeps every active call's
  values, loops and where its result goes. Calls nest at most 256 deep; a
  subroutine that keeps calling itself stops the story with `PXVM7604`.
- A parameter or local may not reuse a game variable's name (`PXSTORY1321`);
  it holds a value, not a list (`PXSTORY1322`, also for one name given two
  types in one subroutine).
- `prismatix import renpy` turns `label shop(item="", count=1):` and
  `call shop(item="sword")` into these; a parameter without a default
  starts empty, and a call that leaves out one whose default is a
  calculation passes it.

### Lists and tables

A list holds items in order; a table holds a value (a number or text) for
each name, so it also counts things. Both are variables like any other:
saved, rolled back and seen by screens and extensions.

```pxstory
[var 所持品=[]]
[var 回数={}]
[var 持ち物=""]

[list.add 所持品 "薬草"]
[list.add 所持品 "古い鍵"]
[table.add 回数 "会話"]
[table.set 回数 "ルート" "葵"]

[if has(所持品, "古い鍵") && count(所持品) >= 2]
鍵を使った。持っているのは{所持品}（{count(所持品)}個）。
[list.remove 所持品 "古い鍵"]
[endif]

[for もの in 所持品]
@guide {もの}を確かめた。
[endfor]
[set 持ち物 = pick(所持品)]
```

| Command | Does |
| --- | --- |
| `[list.add L item]`, `[list.remove L item]` | adds at the end; takes out the first equal item |
| `[list.clear L]`, `[table.clear T]` | empties it |
| `[table.set T name value]` | sets that name's value |
| `[table.add T name]`, `[table.add T name 5]` | counts up by 1 (or the amount); a new name starts at 0 |
| `[table.remove T name]` | takes the name out |
| `[for x in L]` ... `[endfor]` | runs the lines once per item (a table: per name, in order), with the item in `x` |

| Function | Gives |
| --- | --- |
| `count(x)` | how many items (or names) |
| `has(x, item)` | whether the list holds the item (the table the name) |
| `item(L, n)` | the n-th item, the first being 1 |
| `get(T, name)`, `get(T, name, default)` | the value, or the default (else 0) for a name it does not have |
| `keys(T)` | the names, as a list |
| `pick(L)` | an item at random, from the game's saved generator like `random()` |

- `[var x=[]]` declares a list and `[var x={}]` a table; a default may hold
  items (`[var 所持品=["薬草"]]`). Items and values are text or numbers.
- An item, key or value is quoted text, a number, a variable or a
  calculation. A bare word is a variable: `[list.add 所持品 薬草]` is
  `PXSTORY1257` with the hint `[list.add 所持品 "薬草"]`. The list comes
  first, without commas or `=` (`PXSTORY1310` shows the line as it should
  be).
- A key is one word. After the list (and the key), everything is one
  calculation, spaces and all: `[list.add 所持品 a + 3]` adds `a + 3`,
  `[list.add 所持品 max(1, 2)]` adds 2 and `[table.add 回数 "会話" n * 2]`
  counts up by `n * 2`. Commas count only outside parentheses and quotes.
  Words left over after a whole calculation are `PXSTORY1310`:
  `[list.add 所持品 "a" "b"]` hints `[list.add 所持品 "a"] [list.add 所持品 "b"]`. A list or table holds text and numbers, not a list (`PXSTORY1123`);
  a table key is text; `[table.add]` adds whole numbers.
- `count(L)` is the one way to get a size, in text too (`{count(L)}`).
  `[set L = []]` is `PXSTORY1254` pointing to `[list.clear L]` (and
  `[table.clear T]`); `L + ["x"]` points to `[list.add L "x"]`.
- `{L}` in text shows the items joined by the player's language's
  separator (`、` in Japanese and Chinese, `, ` otherwise); a table shows
  `name: value` pairs.
- `[for x in L]` makes `x` itself, for the loop's lines only: it is not
  declared, and a name that is already a variable, a parameter, a `[local]`
  or an outer loop's variable is `PXSTORY1312` with a rename hint (as is
  `[set x = ...]` inside the loop). `[break]` and `[continue]` work as in
  `[while]`; items added during the loop are reached too. The loop's place
  in the list and `x` live in the running subroutine's call (or in the saved
  game at the top level), so a subroutine that calls itself inside a
  `[for]` keeps each call's place, and a save in the middle of a loop
  resumes at the same item.
- Jumping into a `[for]` loop from outside it is `PXSTORY1324` (its place in
  the list would not be set); `[break]` or a `[jump]` out of one is fine.
- How much a loop may do: the Player runs at most 10,000 steps a frame, and
  stops the story (`PXRUNTIME7311`, naming the loop's first line) after
  1,000,000 steps without showing a line, a choice or a `[wait]`. A `[for]`
  pass costs about 6 steps plus one per line of its body, so a loop over the
  largest list (10,000 items) fits about 90 lines per pass. For more, show a
  line or a `[wait]` inside the loop, or split the work into several loops
  with a line between them. Reading a list does not copy it, so a 10,000-item
  loop takes milliseconds.
- A list or table holds at most 10000 items; adding more leaves it as it was
  and logs `PXVM7603`. Order is the order items were added (a table's names
  in sorted order), the same after loading.
- Errors: a command on a variable that is not a list or table, or without
  its item, is `PXSTORY1310`; a malformed `[for]` is `PXSTORY1311`; an
  unknown variable is `PXSTORY1122` with the declaration to add.
- Screens bind `vars.<name>.items` (one item each, with `key`, `text` and
  `value`, for a list control such as `ItemsList`), `vars.<name>.count` and
  `vars.<name>.text`; the Player writes them again whenever the variable
  changes. Every other variable is `vars.<name>` and `vars.<name>.text` too
  ([Story variables on any screen](ui-reference.md#story-variables-on-any-screen)). Extensions
  read and write them as arrays and objects (`ctx.variables.get("所持品")`).

### Asking for a name: `[input]`

```pxstory
[var hero="湊" type=string scope=profile]
[input var=hero prompt="名前を入力してください" default=湊 max=8]
@hero 俺は{hero}だ。
```

The Player dims the game and shows the HUD's text input panel: the prompt, a
field holding the default (selected, so typing replaces it) and Cancel / OK.
It waits, then stores the trimmed text (or the default, when the field is left
empty) in the string variable; `{hero}` in a line shows it. `max` counts
characters (1-256, default 32): the field takes no more while typing or
pasting. Enter (or OK) accepts; Escape, a gamepad's cancel button or Cancel
stores the default. While the field has focus the platform's text input (and
an IME, whose composition and candidate window open at the caret) is on.
While the prompt is open the Player ignores other UI actions and clicks.
Preview has no prompt and stores the default.

The built-in HUD has the panel. To restyle it, eject the HUD
(`prismatix eject ui hud`, or a HUD from PrismatiX Studio's preset library,
which comes with an input dialog in its style) and edit the `TextInputPanel`
group in `Content/UI/HUD.tsx`. In your own HUD add one, bound to the Player's
data:

```tsx
<Group name="NamePanel" visible={false} bind={{visible: "input.visible"}} fill modalCapture
  style={{background: "#00000099"}} showTransition={{seconds: 0.2}}>
  <Group name="NameCard" position={[570, 378]} size={[780, 324]}
    style={{background: "#111113F7", radius: 12, border: [1, "#FFFFFF1F"]}}
    showTransition={{seconds: 0.34, offset: [0, 14], scale: 0.97, ease: "cubic"}}>
    <Text name="NamePrompt" bind={{text: "input.prompt"}} position={[48, 42]} size={[684, 44]} fontSize={30} />
    <TextField name="TextInput" position={[48, 108]} size={[684, 76]} fontSize={32}
      style={{background: "#FFFFFF0A", radius: 8, border: [1, "#FFFFFF29"], focus: "#FFFFFFB3"}} />
    <Button name="NameCancel" text="Cancel" action={actions.input.cancel} position={[408, 216]} size={[156, 60]} />
    <Button name="NameOk" text="OK" action={actions.input.accept} position={[576, 216]} size={[156, 60]} />
  </Group>
</Group>
```

The field must be named `TextInput`. A `TextField`'s `fontSize` sets its text
size, `style` its box (with `radius` or a `border`, the focused field shows a
ring in the `focus` colour) and `color` its text, placeholder and caret.

### `[elseif]`, conditional choices and choice blocks

```pxstory
[if affection > 5]
「ずっと一緒にいたい」
[elseif affection > 2]
「また明日ね」
[else]
「……じゃあ」
[endif]

[choice]
- 一起看看星星 -> stars
- 告白する -> confess if affection > 3
- 次の日へ -> scene=day2
[endchoice]
```

- `[elseif expr]` may repeat between `[if]` and an optional `[else]`. It
  compiles to `[else]` plus a nested `[if]`, and the one `[endif]` closes
  them all, so older Players run it unchanged. `[elseif]` without an open
  `[if]` is `PXSTORY1243`; after `[else]` it is `PXSTORY1244`; a bad
  expression is `PXSTORY1133` as for `[if]`.
- `[choice text="告白する" goto=confess if="affection > 3"]` shows the option
  only while the expression is true when the choices appear. The others keep
  their order; if every option is hidden, the Story continues after the
  choices instead of waiting. Saves keep the options that were offered.
- A `[choice]` block lists one option per line, `- text` with the lines
  under it (above), or `- text -> label`. After the label, `scene=id` jumps
  to another scene (`-> scene=day2` alone jumps to its start,
  `-> scene=next` to the following scene) and `if <expression>` runs to the
  end of the line. Quote the text when it contains `->`
  (`- "A -> B" -> label`). Blank lines and `;` comments are allowed;
  `[choice.wait]` is not needed. An option without lines under it compiles
  to exactly the operation of the equivalent `[choice text=... goto=...]`
  line; every option is its own entry in the `.pxids.json` sidecar.
- Block mistakes: a malformed option is `PXSTORY1240`, a missing
  `[endchoice]` (or one without a block) is `PXSTORY1241`, and an empty block
  is `PXSTORY1242`. An arrow that only looks like `->` (`=>`, `→`, `- >`,
  `＞`, `ー＞`, `−>`) and `->` without its label are `PXSTORY1240` with the
  line as it should be, instead of becoming an option's text.
- Option text takes `[b] [i] [u] [s]`, inline `[if]…[else]…[/if]`, `{…}`
  values and `[[`/`{{`, worked out when the choice is shown (and again on a
  language switch). `[w]`, `[nw]`, `[extend]` and `[link]` are
  `PXSTORY1197`: an option is shown whole and clicked.
- Loading a save made while a choice is up asks the choice again from the
  current Story: each option's text, condition, greyed-out state and label
  (or lines) are read anew by its line identity, so an option removed since
  is no longer offered and an added one is.

#### Options that set something, and options that go on

```pxstory
[choice]
- 公園へ行く -> park
  [set route = "park"]
  [add 好感度 1]
- 告白する -> confess if 好感度 > 3 else disabled "もう少し仲良くなってから"
  [set confessed = true]
- 何もしない
  [add 好感度 -1]
[endchoice]
```

- `[set]` and `[add]` lines under an option are its lines like any other:
  they run when it is picked, before the story goes to its label. Rollback
  to the choice undoes them like any `[set]`.
- An option without `->` (or `- text -> if <condition>`) has no label:
  picking it goes on after the `[endchoice]` (after its lines). The long
  form may leave out `goto=` the same way. A timed choice's
  `default=<n>` may name such an option, and its lines run when time runs
  out.
- Only a block's options have lines; after `[choice text=...]` lines a
  `[set]` is an ordinary command that ends the choice.
- Imports use this: a Ren'Py `menu:` option's block and a KAG `[link exp=...]`
  become an option's lines instead of a label of their own.

#### Loops: `[while]`

`[while <condition>]` runs the lines up to its `[endwhile]` again and again
while the condition holds. `[break]` leaves the loop at once and
`[continue]` goes back to the condition:

```pxstory
[var tries=0]
[var found=false]
[while tries < 3 && !found]
[add tries 1]
@guide 探してみる…（{tries}回目）
[set found = chance(40)]
[endwhile]
[if !found]
見つからなかった。
[endif]
```

- The condition is the one `[if]` takes. A loop may hold any lines,
  choices, `[if]` blocks and other loops; `[break]` and `[continue]` act on
  the innermost loop, also from inside an `[if]`.
- It compiles to the same labels, conditions and jumps `[if]` and `[jump]`
  use, so it needs no newer Player, and every line inside it keeps its own
  save identity like any other line.
- A loop that goes round a million steps without showing a line, a choice or
  a `[wait]` is stopped by the Player (`PXRUNTIME7311`), which names the
  loop's `[while]` line. `validate` warns (`PXSTORY1293`) when nothing in a
  loop changes a variable its condition reads and nothing leaves it, since
  such a loop never ends once it starts.
- A missing `[endwhile]` (or one without a `[while]`, or crossing an
  `[if]`, including an `[else]` or `[elseif]` inside the loop for an `[if]`
  opened before it) is `PXSTORY1290`; `[break]` or `[continue]` outside a loop is
  `PXSTORY1292`; a bad condition is `PXSTORY1133`.

#### Greyed-out options

An option whose condition ends with `else disabled` is shown greyed out
instead of hidden while the condition is false, with an optional reason:

```pxstory
[choice]
- 告白する -> confess if affection > 3 else disabled "もう少し仲良くなってから"
- 一緒に帰る -> walk
[endchoice]
```

- The long form is `[choice text=告白する goto=confess if="affection > 3"
  else=disabled reason="..."]`; `else=hide` (the default) hides it as before.
  The reason may show variables (`{name}`).
- The player sees the option but cannot pick it: clicks, keys and gamepad
  focus pass it by. The stock choice bar shows the reason after the text; a
  HUD's own choice template gets `enabled`, `disabled` and `reason` for each
  item (UI reference, Where choices appear).
- When every option is hidden or greyed out, an untimed choice is passed by
  and the Story goes on after it, as it always has; `validate` warns
  (`PXSTORY1249`) about a choice whose every option can be greyed out. A
  timed choice stays up with its countdown and then follows its `default`.
- `else` without `if`, an `else` other than `disabled`/`hide`, or a `reason`
  without `else=disabled` is `PXSTORY1248`. A Player from before this feature
  hides such an option instead.

#### Timed choices

`duration=` on the block's `[choice]` line gives the player that long to
choose; `default=` says what happens when time runs out: an option number
(1 is the first) taken as if the player had picked it, or a label to go to
without choosing:

```pxstory
[choice duration=5s default=2]
- 手を伸ばす -> reach
- 何もしない -> freeze
[endchoice]

[choice duration=8s default=too_late]
- 「待って！」 -> wait
- 見送る -> leave
[endchoice]
```

- `duration` is 500ms to 600s. A timed choice needs `default=`
  (`PXSTORY1247`, also for an option number the choice does not have or an
  unknown label); `duration` and `default` go on the block line, or on the
  first `[choice text=...]` of the long form (`PXSTORY1246`).
- If the default option is hidden or greyed out when time runs out, nothing
  is chosen and the Story goes on after the choice, so waiting never gets
  past an option's condition; `validate` warns (`PXSTORY1284`) when
  `default=<n>` names an option with `if`. A `default=<label>` always goes
  to its label.
- The time counts only while the story itself runs: it stops while a menu,
  the backlog or a confirmation is open, while the game window is not in
  front and while a phone or tablet app is in the background, so a player
  who switches away never comes back to a choice made for them. A frame
  never counts more than a quarter of a second, so a stall cannot run it
  out. Skip and auto stop at a timed choice as at any choice, and the
  countdown runs at its normal speed. Rollback and seeking never run it out.
- A save made while it is up (the choice autosave, for one) keeps the time it
  had left. Loading it gives the player at least 1.5 s, and the frame the
  load took is not counted. After a game update the default label is read
  again from the Story; if it is gone, the choice waits without a countdown.
- Each `[choice]` block is its own choice, also when only a label stands
  between two blocks.
- Players who need more time can turn timed choices off in the settings
  (`settings.timedChoices`, the stock Config screen's 限時選項 box): the
  choice then waits like any other.
- The HUD shows a countdown from `dialogue.choiceTimed`,
  `dialogue.choiceTimeLeft` (1 down to 0) and `dialogue.choiceSecondsLeft`;
  the stock HUD draws a thin bar above the options (UI reference).

## Scenes and the story index

A larger story is split into scenes listed in `Story/story.pxindex`, grouped
into chapters. `prismatix add scene <id> --chapter <chapter> --title <title>`
writes a scene for every locale and lists it. In a project with a single
Story file (as `create` makes), the first `add scene` writes the index, with
that story as its first scene (`main`) in the chapter you name.

`add scene` ends a new scene with
`[jump scene=next]`. `scene=next` (in `[jump]`, `[call]` and choice options)
is the scene after this one in reading order: the chapters in order, each
chapter's scenes in order, then scenes no chapter lists. After the last
scene, `[jump scene=next]` ends the story; a choice or `[call]` there is
`PXSTORY1309`. Reordering scenes in the index therefore reorders the story
without editing jumps. A scene that runs off its end without a jump or
`[end]` still stops there: the compiler never continues into the next scene
on its own, so one of several route endings in a chapter cannot run into the
next by accident. A scene really named `next` is reached by that name.

When the Story stops, at `[end]` or past the end of its last scene, the
Player returns to the title once the reader clicks past the last line.
`player.navigation.afterStoryEnd` can keep that line on screen instead, quit,
or show another screen (credits, an after-ending screen); see
[Game flow](ui-reference.md#game-flow).

## Importing a writers' draft

Writers often draft in Markdown (HackMD, Google Docs exports): a heading per
scene, the speaker's name before what they say, struck-out passages that were
cut. `prismatix import screenplay` turns such a draft into scenes, and stays
re-runnable after the writers edit it:

```bash
prismatix import screenplay docs/source/chapter1.md
prismatix import screenplay https://hackmd.io/<note>/download
```

Settings and staging live in `screenplay-import.json` beside `prismatix.json`
(or `--config <file>`):

```json
{
  "chapter": {"id": "chapter1", "title": "第一章"},
  "speakers": {"黑澤 凪": "nagi", "千明 栞": "shiori"},
  "narrators": ["系統"],
  "entryLabel": "top",
  "scenes": [
    {"id": "ch1_01_funeral", "title": "教堂葬禮", "chapterTitle": "第一章　教堂葬禮",
     "start": ["[bg church duration=2s]", "[bgm requiem fade=2s]"],
     "cues": [
       {"at": "「不能哭啊」", "commands": ["[show father normal center]"]},
       {"after": "我們要不要交換書來看?", "commands": ["[choice]", "- 好啊 -> swap_yes", "[endchoice]"]}
     ],
     "end": ["[w 1s]"]}
  ]
}
```

| Field | Default | Meaning |
| --- | --- | --- |
| `sceneHeading` | `^#{1,3}\s+(.+?)\s*$` | a line that starts a scene; group 1 is its heading (the scene title unless `title` is set) |
| `speakerTag` | `^\[text speaker="([^"]*)"\]\s*$` | a line naming who speaks the following lines |
| `speakerLine` | none | a line holding a name and what they say, such as `^(\S{1,8})：(.+)$` |
| `speakers` | `{}` | names → character aliases; other names stay literal (`@"路人"`), without a trailing `（…）` note |
| `narrators` | `[]` | names whose lines are narration |
| `cut` | `["~~", "~~"]` | text between the two markers is dropped, across lines; `null` keeps it |
| `letter` | `"` | a line holding only this opens and closes a letter, shown as an NVL page; a blank line in it turns the page; `null` turns this off |
| `scenes` | ids `scene01`, … | staging per scene in draft order (the count must match); `id`, `title`, `chapterTitle` (`[chapter]`), `start`, `cues`, `end` |
| `idPrefix` | `scene` | ids when `scenes` names none |
| `entryLabel` | none | a label at the top of every scene, for journeys and jumps |
| `locale` | the project's default | where scenes are written: `Story/<locale>/<id>.pxstory` |

A cue's `at` inserts its Story lines before the first line containing that
text, `after` right after it; cues are taken in draft order, and one the
draft no longer contains is reported. Prose is escaped so it is always text
(`[`, `{` and a leading `@`, `;` or `*` become their fullwidth forms), and a
line opened by `*` (or wrapped in `_..._`) is shown in italics. Each scene
ends with `[jump scene=next]`. The chapter's scenes replace their earlier
import in the story index; other chapters stay. On a re-import, operations on
unchanged lines keep their save identities even when lines were added or
rewritten around them, so saves still resume; a scene whose edits cannot be
matched is reported and gets fresh identities.

## Layered portraits

`.pxportrait` is a public, versioned resource contract for compositing shared
transparent texture layers. Reuse the same body and clothing PNGs across face
variants instead of exporting a complete image for each expression.

```ts
import {serializeLayeredPortrait} from "@prisx/prismatix-authoring-sdk";

const authored = serializeLayeredPortrait({
  width: 691,
  height: 1450,
  layers: [
    {path: "Assets/Characters/Layers/body.png", width: 691, height: 1450,
      role: "base"},
    {path: "Assets/Characters/Layers/face-smile.png", x: 302, y: 153,
      width: 174, height: 74, opacity: 217, role: "expression"},
  ],
});
if (!authored.valid) throw new Error(JSON.stringify(authored.diagnostics));
// Write authored.value as UTF-8 to Assets/Characters/Smile.pxportrait.
```

Layers are drawn in array order on the portrait's unscaled canvas. `x` and
`y` default to zero; `opacity` defaults to 255. Width and height are required
for the canvas and every layer, and must be positive. Paths are safe
project-relative texture paths; a layer cannot reference another `.pxportrait`.
`defineLayeredPortrait` returns the typed validated document when an importer
needs to inspect or transform it before serialization.

Mark every layer `base` or
`expression`: `base` includes body, dress, pose, and overlays that must not
change during a facial transition. A partial role table is rejected.

An artist's layered PSD becomes such portraits, one per outfit and face,
with `prismatix import psd` ([PSD sprite import](psd-sprites.md)).

Reference the saved descriptor in Story just like a sprite:

```pxstory
[show hero center asset=Assets/Characters/Smile.pxportrait transition=auto]
```

With `transition=auto`, a new actor uses the ordinary entrance fade. An
existing actor with the same portrait simply updates position; a replacement
crossfades only if both role-tagged descriptors have the same canvas, layer
count, roles, and all `base` layers are identical while at least one
`expression` layer differs. Otherwise it switches immediately. `true` and
`false` retain their explicit behavior, including on portraits without roles. This makes a changed outfit or pose safe without per-story-line
transition flags; it does not infer semantic roles from filenames.

### Blinking and lip sync

An `expression` layer can carry `blink` and `mouth` frame lists. Each frame
is a texture drawn over the expression, in canvas coordinates (`x`/`y`
default to the layer's own):

```ts
{path: "Assets/Characters/Layers/face-smile.png", x: 302, y: 153,
  width: 174, height: 74, role: "expression",
  blink: [
    {path: "Assets/Characters/Layers/eyes-half.png", width: 174, height: 40},
    {path: "Assets/Characters/Layers/eyes-shut.png", width: 174, height: 40},
  ],
  mouth: [
    {path: "Assets/Characters/Layers/mouth-ajar.png", x: 372, y: 205, width: 34, height: 18},
    {path: "Assets/Characters/Layers/mouth-open.png", x: 372, y: 205, width: 34, height: 18},
  ]}
```

- **Blink** frames go from half-closed to closed. Every 2.5–6 seconds (at
  random, per character) the Stage plays them in order and back, 50 ms each.
- **Mouth** frames go from slightly to fully open. While a line's voice
  plays, the character named by the line (`hero: ...` or `char=`) opens its
  mouth with the voice's loudness; quiet passages show the expression's own
  closed mouth. Other characters on stage keep their mouths shut.

Frames are drawn only on the expression currently shown (an expression that
is fading out keeps its still face), stop while skipping, and are not saved:
a loaded game simply starts a new blink timer. Frames need the layer to be
an `expression` layer (`PXSDKSEM1351`), and their textures are packaged with
the descriptor.

When a character's expressions are role-tagged descriptors, `[face alias
e0023]` changes only the face: the compiler finds, for each set of `base`
layers, the expression whose `expression` layer file is named `e0023`, and
the Player picks the one matching the body on stage. See [changing only the face](#changing-only-the-face-of-a-layered-character).

The Authoring project compiler validates reachable descriptors and includes
their layer textures from Story, UI action arguments, locale resources,
explicit includes, or asset-catalog references. A UI `TextureRect` can use a
`.pxportrait` as its `path` (including JSX `<Image path="...pxportrait" />`)
or use an `assetId` / `texture` resource reference to the descriptor.
It fits the portrait canvas into the control and draws ordered layers with
their authored opacity; `scaleMode` and alignment work as for ordinary images.
The Player and preview hosts load the descriptor through their UI text asset
loader and preload its layer textures before showing a new scene. Dynamic
`path` changes also resolve the descriptor, retaining the previous image if
the new layer textures are still loading. Missing or malformed descriptors
fail before packaging or UI installation.

## Camera and layered motion

For a simple camera pan or zoom, write it directly in Story:

```text
[camera x=120 y=-30 zoom=1.2 duration=800ms ease=outCubic]
[camera x=0 y=0 zoom=1 duration=600ms]
```

Coordinates and zoom are absolute; omitted values retain their current value.
The default duration is 600 ms, and `wait=true` is the default so the next
Story operation starts after the move. Use `duration=0` to snap immediately or
`wait=false` to let the next operation run while the camera moves. A `.pxmotion`
resource is useful for composed, multi-track motion.

### Depth and camera moves

`[depth]` 遠近 says how far from the camera something stands; `[camera]` then
moves like a camera in a room: far things move and grow less, near things
more, and depth of field softens what is off the focus. A worked example on
the Starter's art is
[docs/examples/camera-depth.pxstory](examples/camera-depth.pxstory).

```pxstory
[depth bg far]
[depth shirone back]
[camera push-in koharu]
[camera blur=0.6 focus=koharu]
[camera rack-focus shirone 1s]
[camera sway]
[camera pull-back]
```

| Write | 中文 | Takes |
| --- | --- | --- |
| `[depth who how-far]` | 遠近 | who: a character, `bg`, `particles` (`particles-front`, `particles-back`) or `image=` a layer; how far: `far` 遠景 (3), `back` 後方 (1), `stage` 舞台 (0), `near` 近前 (-0.3), or a number from -0.9 to 50; a time after it moves there (`[depth koharu near 800ms]`); `ease=`, `wait=` |
| `[camera move who time]` | 運鏡 | moves: `push-in` 推近 (towards who, or straight in), `pull-back` 拉遠 (back to rest), `pan-left` / `pan-right` / `pan-up` / `pan-down` 搖鏡, `rack-focus` 轉焦 (who is required), `sway` 手持晃動, `still` 停止晃動, `reset` 復位; `amount=` 0…4 (1); who and the time in either order; `ease=`, `wait=` |
| `[camera values]` | 運鏡 | `x=` `y=` `zoom=` as before; `rotate=` degrees; `focus=` a depth (`far`, a number) or who; `blur=` 0…1, how soft the off-focus layers get (0 is off); `sway=` 0…1; a time anywhere on the line, or `duration=` (`[camera 300ms zoom=1.2]`); `ease=`, `wait=` |

- **Nothing changes until the camera moves.** At rest every depth draws
  exactly as without one, so `[depth]` can be added to a finished scene. A
  game that never writes `[depth]`, `rotate=`, `blur=` or `sway` draws as it
  always did.
- Depth 0 is the characters' plane. A layer at depth 3 moves a quarter as
  far as the characters when the camera pans and grows far less on a push-in;
  a layer close to the camera (below 0) moves more, fades as the camera comes
  right up to it and is gone if the camera passes it. The background keeps
  its edges off screen whenever the camera is not zoomed out, rolled or not.
- Default times: `push-in` 1.2 s, `pull-back` 1 s, pans 1.5 s, `rack-focus`
  800 ms, the rest 600 ms; `[depth]` is instant unless given a time. The
  next line waits for the move unless `wait=false`. A new `x`/`y`/`zoom`
  move takes over one still running.
- **Depth of field** blurs each layer by how far it is from `focus=`, more
  for a larger `blur=`, on every graphics tier and in the Web Player. Where
  a renderer cannot draw into textures the layers stay sharp (one line in
  the log says so); nothing else changes. A layer with its own `effect=`
  shader draws sharp.
- **Saves, rollback, skipping.** The camera, the depths and any move still
  running are saved; a load or a rolled-back line continues the move from
  where it was. Skipping lands every move at once. With the player's
  *reduced motion* setting the camera does not move: each move lands at once
  and the handheld sway stays still; a rack focus still eases, as it moves
  nothing.
- Runtime extensions have the same camera: `ctx.stage.cameraTo`,
  `ctx.stage.cameraMove`, `ctx.stage.depth` and `ctx.stage.cameraView`.
  Journeys read `state.stage.camera` (`x`, `y`, `zoom`, `rotation`,
  `focus`, `blur`, `sway`, `moving`), `state.stage.depths` and whether this
  renderer draws depth of field (`state.stage.depthOfField`); `busy.camera`
  is set while a move runs.

### Performances

`[perform]` 演出 plays a performance: a named timeline of stage commands,
each starting at its own time, as one Story command. The Story goes on when
the performance is over (`wait=false`: once its last step has started).

```pxstory
[perform impact koharu]
[perform heartbeat]
[perform reveal shirone]
[perform flashback-in]
[perform flashback-out]
[perform tension koharu]
```

| Performance | 中文 | What it does | Takes |
| --- | --- | --- | --- |
| `impact` | 衝擊 | a shake and a white flash; the camera jolts in and settles back (0.95 s) | who (optional) |
| `heartbeat` | 心跳 | the picture pulses twice, a dark red wash with each beat (0.9 s) | |
| `reveal` | 揭示 | from a blur the focus finds who it names while the camera eases in; then all is sharp (2.4 s) | who |
| `flashback-in` | 進入回憶 | a white flash, then the memory tone and edges (0.6 s) | |
| `flashback-out` | 結束回憶 | a white flash, back to the present (0.6 s) | |
| `tension` | 緊張推近 | a slow push-in with a handheld sway; it stays close until `[camera reset]` (4 s) | who (optional) |

A project adds its own, or replaces a stock one, with `.pxperform` files
listed in prismatix.json (`"storyPerformances": ["Story/door-slam.pxperform"]`):

```json
{
  "format": "PrismatiXPerformance",
  "schemaRevision": 1,
  "name": "door-slam",
  "labels": {"zh-TW": "甩門", "zh-CN": "甩门", "ja": "ドアを閉める", "en": "Door slam"},
  "parameters": [{"name": "who", "kind": "who", "default": "",
    "labels": {"zh-TW": "對象", "zh-CN": "对象", "ja": "対象", "en": "Who"}}],
  "length": "1.2s",
  "steps": [
    {"at": "0ms", "do": "[se door-slam]"},
    {"at": "0ms", "do": "[shake 250ms 6]"},
    {"at": "300ms", "do": "[camera push-in %who amount=0.4 duration=500ms]"},
    {"at": "900ms", "do": "[camera pull-back 300ms]"}
  ]
}
```

- A step is one stage command: `[camera]`, `[depth]`, `[shake]`, `[flash]`,
  `[act]`, `[move]`, `[tone]`, `[mask]`, `[letterbox]`, `[particles]` or
  `[se]`, with its own `duration=` and `ease=`. Steps never wait (`wait=` in
  a step is `PXSTORY1454`); the times keep the rhythm. `%name` is a
  parameter, as in a macro; a parameter without `default` is required.
- `length` is how long the performance lasts, up to 60 s; each step starts
  within it.
- A performance is its steps written out: saved and loaded mid-way, rolled
  back, landed at its end while skipping, played in auto mode and with the
  camera still under reduced motion exactly as those commands are, on every
  renderer and on the web.
- The Preview jumps past a performance (and past `[camera]`, `[depth]`,
  `[move]` and other timed stage commands) to any later line, with each at
  its end, as playing through leaves it.
- Mistakes say what to write: an unknown name is `PXSTORY1451` and names the
  nearest performance (“the nearest is “Door slam””), a missing or unknown
  value `PXSTORY1453`, a broken file `PXSTORY1450`.
- Editors: `storyPerformanceList(library)` lists the stock and project
  performances with their names, descriptions and parameters in Traditional
  and Simplified Chinese, Japanese and English, for a picker and a preview;
  `createStoryPerformanceLibrary(files)` reads the project's files (pass the
  library as `performances` to `compileStory` or `compileStoryProject`);
  `findStoryPerformanceUses(files, name)` finds every `[perform name]` in the
  project's Stories, with its place, to rename a performance.

`.pxmotion` is a UTF-8 JSON resource, not a TypeScript program. It contains a
logical canvas, image layers, and keyed tracks. TypeScript authors can use
`defineMotion` or `serializeMotion` from `@prisx/prismatix-authoring-sdk` to create and
validate that JSON; a TSX UI references the saved resource with `<Motion>`.

Each layer may be an image (optionally an atlas `frames` list selected by a
`frame` track) or a non-drawing `group`. Tracks key position, scale, rotation,
opacity, visibility, atlas frame and an RGB `tint`; numeric keys may use a
`cubicBezier` timing curve. Layers can be parented, blended (`normal`,
`additive`, `multiply`), masked by another layer's alpha, given their own
clock (`timeOffset`, `timeScale`) and told not to inherit their parent's
rotation or scale (`inheritRotation`, `inheritScale`). Timed `se`/`voice` audio
markers play when playback crosses them. Times are seconds, or ticks when the
document declares a `tickRate`.

In TypeScript, `MotionTrack` is property-discriminated: `visible` keys take
booleans, `tint` keys take `{r, g, b}`, and position/scale/rotation/opacity/
atlas-frame keys take numbers. `visible` and `frame` keys only allow `step`;
`cubicBezier` keys require control points, which other curves reject. The
editor and `tsc` catch these structural mistakes before building the game.
Runtime schema and semantic checks still validate external JSON, numeric
ranges, frame indices, key times, and layer references.

```ts
import {writeFile} from "node:fs/promises";
import {serializeMotion} from "@prisx/prismatix-authoring-sdk";

const motion = serializeMotion({
  id: "logo-reveal",
  canvas: {width: 1280, height: 720},
  duration: 1,
  layers: [{
    id: "logo",
    image: "Assets/UI/logo-atlas.png",
    blendMode: "additive",
    x: 480, y: 300, width: 320, height: 120,
    frames: [
      {x: 0, y: 0, width: 320, height: 120},
      {x: 320, y: 0, width: 320, height: 120},
    ],
  }],
  tracks: [{
    layer: "logo", property: "frame",
    keys: [{time: 0, value: 0}, {time: 0.5, value: 1}],
  }],
  markers: [{time: 0.5,
    audio: "Assets/Audio/logo-pop.ogg", bus: "se"}],
});
if (!motion.valid) throw new Error(JSON.stringify(motion.diagnostics));
await writeFile("Content/Motion/logo-reveal.pxmotion", motion.value!, "utf8");
```

For a source whose rate is independently verified as 60 ticks per second,
the same authoring API can keep its original time coordinates:

```ts
const tickMotion = serializeMotion({
  id: "tick-reveal", canvas: {width: 1280, height: 720},
  tickRate: 60, duration: 90, // 1.5 seconds
  layers: [{id: "logo", image: "Assets/UI/logo.png",
    width: 320, height: 120, timeOffset: -15}],
  tracks: [{layer: "logo", property: "opacity", keys: [
    {time: 0, value: 0}, {time: 60, value: 1},
  ]}],
  markers: [{time: 30, audio: "Assets/Audio/logo-pop.ogg", bus: "se"}],
});
```

`inlineMotion` composes clips, also with different tick rates; the result
keeps the outer clip's rate. Its `at` option is in the parent's local seconds,
`atTicks` in the outer clip's ticks.

An image `anchorX`/`anchorY` may lie outside the image (-16 to 16 image
sizes). `withPixelPivot` sets them from a pivot in image pixels:

```ts
import {withPixelPivot} from "@prisx/prismatix-authoring-sdk";

const glyph = withPixelPivot({
  id: "glyph", image: "Assets/Motion/glyph.png",
  width: 16, height: 3, x: 500, y: 300,
}, 8, -1);
// glyph.anchorX === 0.5; glyph.anchorY === -1 / 3
```

```tsx
import {Motion, Scene} from "@prisx/prismatix-authoring-sdk";

export default <Scene name="Title" width={1280} height={720}>
  <Motion name="Logo" path="Content/Motion/logo-reveal.pxmotion"
    position={[0, 0]} size={[1280, 720]} autoplay />
</Scene>;
```

The Authoring SDK inserts an invisible, full-scene structural root when the
scene contains a leaf or multiple top-level children. An explicit `<Group>`
still works and is preserved as authored.

`canvas` and layer `x`/`y`/`width`/`height` use logical UI coordinates;
`frames` use pixels of the source image. A `frame` track is discrete, so
interpolating curves and indices outside the frame array are rejected. Before
the first key, frame 0 is selected. Keep rectangles inside the atlas image.

Audio marker IDs are unique within a clip; times must be ordered and fall
between zero and `duration`. `bus` is `se` or `voice`. `compileProject`
includes marker audio in the package dependency graph, while visual preloading
still requests only layer images. Marker IDs are generated when omitted.

Blend modes are scoped per draw, so two layers can share one atlas without
leaking the previous layer's mode. `additive` adds source light to what is
already drawn; `multiply` darkens the overlap. Neither mode is an alpha mask.

For an animated reveal, author a normal image layer and a separate mask image
layer. Key the mask's transform or opacity on the same timeline:

```ts
layers: [
  {id: "logo", image: "Assets/Motion/logo.png", width: 640, height: 220,
    mask: "reveal"},
  {id: "reveal", image: "Assets/Motion/reveal-alpha.png", width: 640,
    height: 220},
],
tracks: [{layer: "reveal", property: "x", keys: [
  {time: 0, value: -640}, {time: 1, value: 0},
]}],
```

Mask images use their alpha channel, not brightness. Their transform, atlas
frame, inherited visibility and opacity are sampled with the content at the
same seek position. Both image files are validated as package dependencies.

To place an animated subpart under a parent transform and delay its own
timeline, write a group and parent an image layer to it:

```ts
layers: [
  {id: "logo-group", kind: "group", x: 320, y: 180,
    timeOffset: -0.25, timeScale: 2},
  {id: "letter", parent: "logo-group", image: "Assets/Motion/letter.png",
    width: 120, height: 80},
],
tracks: [{layer: "letter", property: "opacity", keys: [
  {time: 0, value: 0}, {time: 0.5, value: 1},
]}],
```

At the clip's 0.5-second mark, `letter` is sampled at local time 0.75. A
group can also have transform tracks.

For offline composition, `inlineMotion` performs the ID, parent, mask, track,
and audio-marker rebasing and adds a transform group for you:

```ts
import {inlineMotion, serializeMotion} from "@prisx/prismatix-authoring-sdk";

const combined = inlineMotion(outerMotion, letterMotion, {
  id: "letter-intro", parent: "logo-group", at: 0.25, speed: 2,
  x: 120, y: 30,
});
if (!combined.valid) throw new Error(JSON.stringify(combined.diagnostics));
const json = serializeMotion(combined.value!);
```

`outerMotion` may start with `layers: []`; the final combined resource is still
validated as a normal motion document. The child must be non-looping. It is
hidden before `at`, begins at child-local time zero, and holds its final pose
after its last key. `at` uses the named parent's local clock; audio markers
are converted to the outer clock. The helper rejects a clip that would start
before or finish after the outer duration, since that would otherwise silently
truncate animation. Set `allowTruncate: true` only when intentional; markers
outside the outer interval are then discarded, and a clip wholly outside is
still rejected. The child canvas stays in its original logical units;
explicitly scale it when embedding a different-sized canvas.

For a non-linear key interval, put the timing curve on the first key:

```ts
{time: 0, value: 0, curve: "cubicBezier",
  bezier: {x1: 0.1, y1: 0.8, x2: 0.4, y2: 0.9}}
```

The next key supplies the interval's destination value. `x1` and `x2` must
be in `[0, 1]`; `y1` and `y2` may be in `[-8, 8]` to permit overshoot. Boolean
visibility and atlas-frame tracks remain discrete `step` tracks.

An animated source color can be expressed without splitting it into three
separate tracks:

```ts
layers: [
  {id: "group", kind: "group", tint: {r: 1, g: 0.5, b: 1}},
  {id: "logo", parent: "group", image: "Assets/Motion/logo.png",
    width: 320, height: 120},
],
tracks: [{layer: "logo", property: "tint", keys: [
  {time: 0, value: {r: 1, g: 1, b: 1}},
  {time: 1, value: {r: 1, g: 0, b: 0}},
]}],
```

Each channel is in `[0, 1]`. Values interpolate with the numeric-track
easing curves, with overshoot clamped to valid channels.

For a sublayer that should follow a rotating parent's position and zoom but
not its angle, set `inheritRotation: false`:

```ts
layers: [
  {id: "parent", kind: "group", x: 320, y: 180,
    rotation: 90, scaleX: 2, scaleY: 2},
  {id: "letter", parent: "parent", image: "Assets/Motion/letter.png",
    width: 80, height: 80, x: 40, inheritRotation: false},
],
```

For a full-canvas composition on the Stage:

```text
[motion Content/Motion/intro.pxmotion await=true speed=1.25]
[motion.stop]
```

Stage motion appears above Stage actors and below dialogue/UI. The Runtime
checks that the descriptor and referenced images/audio exist, preloads images
before advancing, and plays audio markers on the SE or voice bus. `await=true`
pauses Story until a non-looping motion completes; awaiting a looping motion is
rejected. Starting another motion replaces the current composition, and
`[motion.stop]` removes it. Save/load restores the descriptor, playback speed,
sampled position and pending wait without replaying earlier markers. TSX
`<Motion>` remains available for motion inside UI layouts.

## Scripts, saves and rollback

The runtime has checkpoint state for VM/Stage, routes/UI, backlog and Timeline; pending JavaScript commands and Actions have separate replay journals. Extension state must use a versioned synchronous JSON provider. Arbitrary closures, globals, promises or the entire QuickJS heap are not saved. See the provider API in [runtime-sdk/README.md](../runtime-sdk/README.md), including its migration callback.

Checkpoint restore can re-enter command/Action code to reconstruct a suspended continuation. Keep persistent state in providers, and do not rely on external side effects being exactly-once across load/rollback. Provider capture/restore/migrate callbacks must be deterministic and must not call engine operations.

`ctx.stage.animate(target, spec)` tweens a character, an image layer, `$bg`
or `$camera` (`x`, `y`, `scale`, `alpha`; `rotation` in degrees for characters
and image layers) over `duration` milliseconds with `ease`. `loop` plays that
many passes (`-1` until another tween replaces it) and `yoyo: true` runs every
other pass back, so `{rotation: 8, duration: 1000, loop: -1, yoyo: true}`
rocks a layer. Running tweens, their pass and direction are Stage state:
saves, loads and rollback resume them where they were.

Runtime extensions run in QuickJS, without Node filesystem/process/network modules or unrestricted time/random/eval APIs. Installing a Node package does not make it a runtime dependency. TSX authoring is evaluated during the build in Node and is a separate trust boundary: only build projects and dependencies you trust. Runtime sandbox limits do not make arbitrary build-time project code safe.

## Debugging a story

While a game runs in a preview or from `prismatix run --dev`, an editor that
speaks the [Story debugger](studio-preview.md#story-debugger) can stop it at
a line of a scene, of a subroutine or of one of your own commands, and then:

- go on to the next line (`next`), into the command or `[call]` on this line
  (`stepIn`), or back out to the line that called it (`stepOut`);
- show where the story is: the scene, the subroutines called and the
  commands running, innermost first, each with its file and line;
- show every variable with its type and where it lives (a game variable, a
  profile one that every save shares, or a parameter or `[local]` of a
  running call), and change one while the story is stopped (it keeps its
  type, as `[set]` does);
- show watched values (`gold`, `gold * 2`, `count(所持品)`) every time it
  stops;
- stop only when something is true (a breakpoint with `gold > 100`).

[docs/examples/custom-commands](examples/custom-commands/main.pxstory) is a
story to try it on.

A breakpoint can also follow a line by its save identity, so it stays on that
line however the file is edited. A line that waits for the player waits as
usual: stepping past dialogue finishes when the player clicks. A shipped game
can never be stopped this way: only previews and a development Play
(`prismatix run --dev`) carry the debugger.

## Extension commands

A Story command the Player does not have comes from an extension: a
`.pxextension` manifest that declares the command and its parameters, and a
script that handles it. Create one, in TypeScript by default:

```sh
prismatix extension create my-fx --command greet
```

```pxstory
[myFx.greet name="Aoi"]
```

The command is written like a built-in one, with the parameters its manifest
declares (`validate` checks names, types, enum choices and ranges). `main.ts`
handles it with `defineCommand("myFx.greet", ({name}) => ...)` from
`@prisx/prismatix-runtime`; its arguments are typed from the manifest. The build
bundles the TypeScript and what it imports into one JavaScript file for the
Player and reports TypeScript errors as `PXCLIEXT2001` warnings at their line;
a Node.js import or a syntax error stops it (`PXCLIEXT1001`). A command whose
manifest has `"await": true` holds the Story until its handler finishes (await
only engine waits such as `ctx.time.wait`). `prismatix extension add-command
my-fx shout` declares another. See
[runtime-sdk/README.md](../runtime-sdk/README.md) for handler rules, events
and saved state.

A command that holds the Story is cancelled when Skip reaches it (the skip
mode or held Ctrl; the Story then moves on, taking a jump the command
already asked for; skip stops at a command waiting on a prompt, as at a
choice), when rollback or loading a save
replaces it, and when the game closes. Its handler's second argument carries
the signal, `defineCommand("myFx.charge", async (args, {abortSignal}) => ...)`:
the signal aborts, the engine wait it awaits rejects with an `AbortError` whose
`kind` says why (`skip`, `rollback`, `load`, `reset`, `reload`, `shutdown`),
and its `finally` blocks run before the Story continues. For rollback and load
whatever they write is then overwritten by the restored state. While the game
runs from `prismatix run` (and Studio's 試玩), an error or log line of the
extension is shown at its `.ts` file and line.

A command whose manifest declares a `result` type (`boolean`, `integer`,
`number`, `string`, `list` or `table`) gives a value back, written like a
subroutine's: `[inv.present prompt="Show what?" -> presented]` stores what
the handler returns in `presented`, which must be a variable of that type
(`PXSTORY1208` without a declared result, `PXSTORY1122` for an unknown
variable, `PXSTORY1123` for another type). A handler that holds the Story
on `ctx.ui.prompt` returns what the player picked there. A parameter with
`"editorHint": "target"` names a label of the Story: `validate` checks it
(`PXSTORY1209`), and a command with `"rollback": "boundary"` can move the
Story there when it ends (`ctx.session.jump(label)`, or `call` to come back
after it at `[return]`).

To share an extension, or use one someone else published, see
[Sharing extensions](extensions-sharing.md): `prismatix extension pack`
makes a `.pxext` and `prismatix extension add owner/name` installs one. An
extension can also add to PrismatiX Studio (asset types, inspectors, choices
for a parameter's dropdown) through a Studio side that games never include:
see [Studio extensions](studio-extensions.md).

## Command schema for editors

Tools that edit Story scripts (the VS Code extension, PrismatiX Studio, your
own) can read every command's arguments from the Authoring SDK instead of
copying them:

```ts
import {storyCommandSchema} from "@prisx/prismatix-authoring-sdk";

const show = storyCommandSchema().find((command) => command.name === "show")!;
// {name: "show", family: "stage", positionals: "shift", anyOrder: ["expression", "position"],
//  parameters: [{name: "character", kind: {type: "character"}, positional: 0, required: true}, ...]}
```

Each command has a `family` (`text`, `stage`, `audio`, `flow`, `effect`,
`system`), a `block` kind for `[choice]`, `[macro]` and `[credits]` (and
`closes` on their end tags), and its parameters. A parameter has a value
`kind` (an asset category, a resource with extensions, a character,
expression, stage position, label, scene, duration with `minMs`/`maxMs`,
number or integer with its range, boolean, enum, colour, condition, formula (a
`[set]` value or calculation, with the functions it may call), variable,
text, `x,y` pair, easing name, image layer, UI route or identifier), its
`default`, and `requires`/`conflicts` with other arguments. Every argument has
one name (`[choice ... goto=]`, `[jump target=]`, `[show ... asset=]`).
`positional` says where the short form writes it without a name, and
`positionalOnly` that it is never written by name (`[show kei smile left]`): with `positionals: "fixed"` it is the index among unnamed
words (`[image.hide cg 300ms]`); with `"shift"` unnamed words fill the
positional parameters in order, skipping the ones written by name
(`[act image=cg float]`). Ranges are the ones `compileStory` checks (values
outside them are build errors). A `rule` parameter lists the Player's
built-in rule images in `builtins`, and a loop point has its own kind,
`loopPoint`. Pass a project's extension commands to include them:
`storyCommandSchema(commands)`. The result is plain JSON.

An extension's manifest gives its commands and their parameters the same
`labels` and also `descriptions` (`{"zh-TW": ..., "zh-CN": ..., "ja": ...,
"en": ...}`), which the schema passes on (an editor shows the one for its
language, else `description`).

Newer commands carry `labels` (`{"zh-TW": "自動演出"}`) on the command, on
each argument and, for an `enum`, on its values, the terms an editor shows in
Traditional Chinese. `storyLineOptions` describes the options of a dialogue
line (`@kei[smile left voice=k042 act=nod direction=off]`) the same way.

Author-defined commands (typed [macros](#typed-parameters-your-own-commands))
are listed too with `storyCommandSchema(commands, {macros})`, where `macros`
comes from `collectStoryMacros(document, {storyMacros})`. Each is a block
like a built-in command: its parameters with kinds from their types
(`character`, `position`, an asset category, `enum` for `a|b`, `boolean` for
`flag`), positions, defaults and `required`, the comment lines above
`[macro]` as its `description` and `labels` and each field's `description`
and `labels` ([what an editor shows](#what-an-editor-shows-for-your-command)),
and `macro: {source, line}` saying where it is defined.
`storyCommandCompletions` (command and argument names for completion) is
derived from the same schema.
