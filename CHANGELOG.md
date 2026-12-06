# Changelog

All notable changes to the published PrismatiX packages (`@prismatix/cli`,
`@prismatix/authoring-sdk`, `@prismatix/runtime`, the per-platform
`@prismatix/native-<platform>-<arch>` runtime packages and
`@prismatix/web-player`) are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). While the major
version is 0, a minor release (0.x.0) may break authoring APIs and is a new
release line; patch releases within a line stay compatible.

The packages always carry the same version and pin each other exactly.

## [Unreleased]

### Added

- `prismatix inspect-audio <file> [--loop-start] [--loop-end] [--json]` and the
  Authoring SDK's `readAudioLoopPoints`: the loop points the Player uses for a
  music file (comments in Ogg Vorbis, Opus and FLAC, a WAV's first forward
  `smpl` loop, the Story's overrides, the same range checks).
- The Authoring SDK's `arrangeStoryStage`, `storyStagePositionX`,
  `storyStageMoveX` and `storyEase`: where the Player puts characters
  (StagePlacement.cpp), for editors that draw a scene.
- `prismatix ui compile --json` reports `documentIdentity` (the id, and
  whether it is an authored UUID or derived from `id`, `stableId`, `key` or
  the path and name), the `typescript` version, `typeChecked` and
  `evaluated`; `--typecheck-only` checks a screen without running it and
  `--no-typecheck` runs it without the check. A CLI process keeps a standby
  screen evaluator started, so an editor's next compile skips starting one;
  each screen still runs in a process of its own.
- `storyLineWith` in the Authoring SDK: a hint that shows a corrected Story
  line changes only what is wrong and keeps every other argument as written.

- Transitions: `dissolve`, `fade` through a colour (`color=`, `hold=`),
  `slide-` and `push-left/right/up/down`, `wipe-left/right/up/down`, `wipe`
  through a rule image (`rule=`, `softness=`, `reverse=`), `pixellate` and
  `none`, on `[transition]` and on `[bg]`, `[show]`, `[hide]` and `[face]`
  (`transition=`). Every Player carries seven original CC0 rule images
  (`horizontal`, `vertical`, `diagonal`, `iris`, `blinds`, `checker`, `noise`,
  made by `scripts/generate-rule-images.mjs`). `[transition.default]` sets
  what later `[bg]` lines use. They run on every graphics tier, web basic
  included; skipping finishes them; a save made during one loads the finished
  picture.
- Positions: `far-left`, `left`, `center-left`, `center`, `center-right`,
  `right`, `far-right`, `offstage-left`, `offstage-right`, placed by the
  character's `stage.anchor`. Characters shown without a position share the
  stage evenly and make room when others come and go (`[arrange off]` /
  `[arrange on]`); `z=` and `flip=` on `[show]`; `[move name position]` with
  `duration=` and `ease=`. Saves and rollback keep moves in progress.
- Music: `[bgm intro then loop]` plays tracks back to back with no gap;
  loop points from `LOOPSTART`/`LOOPEND`/`LOOPLENGTH` comments (Ogg Vorbis,
  Opus, FLAC) or a WAV `smpl` loop, or `loop-start=`/`loop-end=` on the line,
  sample-accurate; `[bgm.queue]`, `[bgm.queue.clear]`, `[bgm.next]`,
  `[bgm.pause]`, `[bgm.resume]`. Saves keep the queue, loop points and pause;
  a loaded save starts an intro over or the loop from its start, and rollback
  returns to the exact sample. Distribution transcoding keeps music with loop
  points as authored.
- Typed macro parameters (`name:text`, `number`, `flag`, `character`,
  `position`, `transition`, an asset kind, or `a|b|c`): a wrong call is
  `PXSTORY1198` whose hint is the corrected call. The comment above `[macro]`
  is its description, and `storyCommandSchema(commands, {macros})` lists
  author-defined commands for editors (`collectStoryMacros`).
- Every diagnostic says what to type. Each `PXSTORY`, `PXBUILD` and `PXCLI`
  code has a hint in a catalogue (`diagnosticHints` from
  `@prismatix/authoring-sdk/diagnostic-hints`; the CLI's own codes in the
  CLI), used when a diagnostic has none of its own; a test reads every code in
  the sources and fails on one without a hint, a hint with a stack trace or an
  internal name, or a line a hint shows that does not parse. Warnings printed
  as progress carry theirs too. No message shows a name the compiler made up
  (`pxscene.label.…`, `pxchoice.…`, `pxloop.…`, `pxfor.…`): a project build
  shows the label as written (`Duplicate label: 合流`), others are described
  in words.
- Every desktop runtime (Windows, Linux, macOS) writes its notice map,
  `NOTICE.txt` and `LGPL-SOURCE.txt`. The Packager refuses a runtime without
  a map (`PXPKG1332`) and checks the notices against the library files the
  game really ships (`PXPKG1333`). Linux and macOS are written but not yet
  built here; CI packs a game on each and fails on a missing or stale map.
- Games ship FFmpeg's and FriBidi's complete source (`Notices/lgpl-source/`,
  about 19 MB) and their copyright holders. `LGPL-SOURCE.txt` names the vcpkg
  port version and the commit the binaries were built from, recorded at build
  time.
- Notices for third-party code bundled inside shipped libraries (SDL's
  yuv2rgb and hidapi, QOI, HarfBuzz's Microsoft USE data, FreeType's BDF/PCF,
  FFmpeg's BSD/MIT/ISC/IJG files, Unicode data and more) come from one list
  (`cmake/bundled-notices/`) shared by the native and Web builds.
- `release` ships the game's own licence files (fonts, art, native
  extensions) in `Notices/licenses/project/` and on the Licences screen. It
  warns for a font without a licence, quoting its name table (`PXCLI1233`),
  and for a native extension without a LICENSE (`PXCLI1234`). An extension's
  LICENSE also goes beside its libraries.
- `prismatix ids --sync` reports `movedOperations` (lines that kept their save
  ID in another place) and says how many it kept.
- `synchronizeStoryIdentityMap` takes a block move as one entry
  (`moves: [{from, to, lines}]`) and honours moves even when the moved lines
  read the same.
- Story warns `PXSTORY1294` for input-method slips that would change the story
  silently: a line in an option's lines starting with a dash that is not the
  hyphen (`－ 雨`, `— 雨`; hint `- 雨`), and a command in full-width brackets
  (`［set x = 1］`; hint `[set x = 1]`).
- The SDK tests run the independent review's differential oracle: random
  Stories, interpreted from their source and walked as compiled, must agree.
- Every game ships a `Notices/` folder made for what it ships: the licence
  of each library its Player loads (and of what those libraries carry
  compiled in), `NOTICE.txt` (the engine's MIT licence holder, the FreeType
  credit, the IJG sentence, the codec-patent note), `LGPL-SOURCE.txt` (the
  written offer, the exact vcpkg port and baseline of FFmpeg and FriBidi,
  and how to replace their DLLs) and `notice-map.json`. A library without a
  notice refuses the pack (`PXPKG1330`); a release packed with a Player that
  has no notices beside it is refused with a hint (`PXPKG1331`). The Windows
  runtime installs only the DLLs its executables load (no yasm, pkgconf,
  mpg123 or unused FFmpeg libraries). The Web package adds the Emscripten,
  musl, libc++, libc++abi, libunwind and compiler-rt licences and an LGPL
  offer for the FriBidi it links, and its build fails when a fetched library
  has no notice.
- A Licenses screen (授權資訊 / 授权信息 / ライセンス / Licenses) reads the
  game's `Notices/`; the stock title and settings open it (`licenses.open`,
  `actions.screen.licenses`), and so does the starter's title. Keys, d-pad
  and stick scroll it a line, Page Up/Down and the focus keys a page, the
  wheel and touch drag as any list. `pack` warns when nothing opens it
  (`PXCLI1229`).
- Korean: Noto Sans KR (variable) is the stock font of `ko` locales. The
  stock fonts are the upstream Noto Sans CJK 2.004 files
  (`templates/fonts/PROVENANCE.json` records each URL and SHA-256), with
  their OFL beside them.
- `build --artifact-only --placeholder-images` (SDK `missingImages:
  "placeholder"`) for an editor's Preview; pack, release and create-overlay
  refuse such an artifact (`PXCLI1151`).
- `synchronizeStoryIdentityMap` accepts `moves` (old line -> new line, with
  `previousSource`) from a caller that knows what it moved.
- `"player.clickWaitMark": "corner"` keeps the click-wait mark where the HUD
  puts it; by default it now sits right after the last glyph of the line.

- Each language draws in its own font: `create`, the importers and the new
  `prismatix add fonts` put Noto Sans TC, SC, JP or KR (variable fonts, Regular
  to Black in one file) in `Content/Fonts` and first in the locale's
  `fontChain`. The Player draws reading text in the font's Regular and
  names, buttons, headings and `[b]` in its own Bold (a control's `font="|b"`
  asks for the theme font's bold). `create --locale ja-JP` (or any non-Chinese
  locale) writes the sample story and title menu in Japanese (or English).
  `PXCLI1060` says which command fixes the missing characters.
- The stock HUD's quick menu speaks the player's language (stock text
  `hud.*`), is larger and AA-readable, and marks Auto and Skip while on; an
  empty save slot reads "#3  Empty" in the player's language, and a save
  without chapters shows when it was made.
- Packager failures carry a one-sentence `hint` saying what to do.
- The runtime manifest names the compiled-story format it reads
  (`contentFormat`); the CLI refuses a Player and Packager from another
  build with that one sentence instead of `PXPKG1223`/`PXPKG1239`.

- Names in any language: labels, variables, macros and their parameters,
  character and expression aliases and scene ids may be written in any
  script (`*公園`, `[var 好感度=0]`, `{名前}`, `[macro 叫ぶ 誰]`), read in
  NFKC as Python and Ren'Py read them (`ＨＰ` is `HP`, `ｶﾈ` is `カネ`). Spaces,
  punctuation and invisible characters (zero-width joiners, variation
  selectors, direction marks) are refused with a hint saying what and where
  (`PXSTORY1010`, `PXSTORY1121`, `PXSTORY1191`, `PXSTORY1250`); two variables
  that only look alike are the warning `PXSTORY1256`. A name a calculation
  reads (variables, parameters, `[local]`s, loop variables, macro
  parameters) has no `-` or `.`, so `hp-1` is subtraction; labels, scene ids
  and aliases keep them. The `variableName` contract definition says so for
  `game.pxgame`. `prismatix import kag` and `import
  renpy` keep such labels, variables and aliases instead of spelling them
  out ([story-reference.md](docs/story-reference.md#names-in-any-language)).
- Click waits inside a line and messages that go on: `[w]` waits for a click
  in the middle of a line, `[nw]` lets a fully shown line go on by itself, a
  line opening with `[extend]` goes on in the message on screen, and
  `[wait]` without a time waits for a click without text. The backlog shows
  an extended message as one entry; saves keep where the reveal rests.
  `import kag` converts `[l]` inside a page and `[waitclick]`, `import
  renpy` converts `{w}`, `{p}`, `{nw}`, `extend` and a bare `pause`
  ([story-reference.md](docs/story-reference.md#waiting-for-a-click-inside-a-line-and-going-on-in-the-same-message)).
  `storyTextTags` lists every inline tag for editors.
- Choice options with a body, the way to branch: the lines after a
  `- text` option in a `[choice]` block, up to the next option or
  `[endchoice]` (any lines a scene holds: dialogue, `[set]`, `[if]`,
  `[for]`, `[call]`, another `[choice]` … `[endchoice]` with bodies of its
  own) run when it is picked, then the story goes on after `[endchoice]`;
  `- text -> label` goes to a label after its body, for long branches. The
  `[set]`/`[add]` lines after an option are simply its body (one
  mechanism). Indentation means nothing anywhere in a Story: an option
  starts with `-` and a space, a nested choice ends at its own
  `[endchoice]`, and leading half-width spaces, tabs and full-width spaces
  are never meaningful and never an error. Text starting with `- ` is
  written `-- ` (as `[[` writes `[`). A line between `[choice]` and its
  first option is `PXSTORY1240` with a hint; a label in a body is
  `PXSTORY1336` and an `[if]`/`[while]`/`[for]` crossing a body's edge
  `PXSTORY1337`. Bodies compile to the labels and jumps the Runtime IR
  already has, named after the option's own save identity, so body lines
  keep ordinary identities through edits to other options; saves, rollback,
  read marks, skip, auto, the backlog and Play from a line (`dev --at`
  finds the options to pick) work inside them. The editor syntax
  (`storySyntaxRevision` 4) gives each `StoryChoiceItem` its `body` blocks
  and `line`, and `StoryChoiceBlock` its `closed`; `StoryNode.choiceBody`
  replaces `choiceAssignment`, and the `choiceOption` operation no longer
  carries `set`. `import renpy` writes a `menu:` option's block as its
  body; `import kag` puts a link's `exp=` in the option's body; both write
  exactly what the formatter writes
  ([story-reference.md](docs/story-reference.md#scripts-labels-and-choices)).
- Pictures you have not drawn yet: while writing (dev, run --dev) a missing
  background or character picture is a warning with a "did you mean", and
  the game draws a neutral stand-in labelled with its name where the picture
  would stand. An editor's Preview asks for the same with
  `build --artifact-only --placeholder-images` (the SDK's
  `missingImages: "placeholder"`); pack, release and create-overlay refuse
  such an artifact (`PXCLI1151`). `validate` is the check before a release,
  so a missing picture stays an error there (`PXSTORY1160`) unless
  `--placeholder-images` is given; build, pack and release always refuse
  it. `prismatix create --placeholder-art` starts a project with built-in
  placeholder art (three backgrounds, two mannequins with four expressions;
  original, CC0, drawn by scripts/generate-placeholder-art.mjs).
- The starter story branches the way the reference leads: options carry
  their lines, one long branch keeps its `-> label`, names are Chinese like
  the story, and it carries no English developer note.
- QA: `setting assumeFocused` lets a journey's timed choice count down
  behind other windows, `setting` reaches every setting a screen can change
  (textScale, timedChoices, ...), and `rollbackStats` reports what the
  rollback ring would cost in a save.
- `prismatix format [files] [--check]` and the SDK's `formatStory` lay a
  Story out canonically: an option's lines two spaces under it per nesting
  level, everything else at its choice's depth. Only leading whitespace
  changes (comments, blank lines, line endings and text stay); generated
  save identities and sidecar fingerprints leave leading whitespace out, so
  formatting never changes a save identity or a byte of the compiled
  program. `storyIndentationAfter` gives an editor the indentation for a
  new line on Enter; the VS Code extension formats documents and indents on
  Enter with them.
- Text that could not be written: `[[` and `{{` show a bracket and a brace,
  `[u]` and `[s]` underline and strike through, `[link=target]` makes a
  link (`tips:`, `action:`, a web address when `player.allowWebLinks` is
  set, or a name for extensions through the new `text.link` event), and
  `[if x]...[else]...[/if]` shows part of a line by a condition
  (`PXSTORY1187`, `PXSTORY1188`). The importers write `[[`/`{{` instead of
  full-width brackets, Ren'Py `{u}`, `{s}` and `{a=...}`, and KAG `cond=`
  on `[ch]`/`[emb]`
  ([story-reference.md](docs/story-reference.md#brackets-links-and-conditional-text)).
- Lists and tables: `[var 所持品=[]]` and `[var 回数={}]` declare them;
  `[list.add]`, `[list.remove]`, `[list.clear]`, `[table.set]`,
  `[table.add]` (a counter), `[table.remove]` and `[table.clear]` change
  them; `count()`, `has()`, `item()`, `get()`, `keys()` and `pick()` read
  them; `[for item in list]` ... `[endfor]` loops over them with a loop
  variable it makes itself; `{list}` shows them, joined by the player's
  language's separator. Text is quoted (`[list.add 所持品 "薬草"]`), a list
  holds no list, and `[set L = []]` points to `[list.clear L]`. Saved and
  rolled back like any variable, at most 10000 items, and published to
  screens as `vars.<name>.items` / `vars.<name>.count` (`PXSTORY1310`,
  `PXSTORY1311`, `PXSTORY1312`)
  ([story-reference.md](docs/story-reference.md#lists-and-tables)).
- Subroutines with parameters and results: `*price item="" count=1`
  declares parameters, `[call price item="sword" -> cost]` passes values and
  stores what `[return value]` gives, and `[local x=0]` variables do not
  leak. Each subroutine has its own scope and every call starts afresh;
  arguments and results are type-checked; a subroutine is entered only by
  `[call]` and left by `[return]`, and a `[for]` inside one keeps its place
  per call. Saves and rollback keep calls in progress; calls nest at most
  256 deep (`PXVM7604`; `PXSTORY1320`-`1326`). `import renpy` converts labels
  with literal defaults and keyword call arguments
  ([story-reference.md](docs/story-reference.md#subroutines-call-with-values-and-a-result)).
- Values in text: `{…}` shows a variable or a calculation in the
  `[set]`/`[if]` language (`{gold * 2}`, `{count(所持品)}`,
  `{item(所持品, 1)}`), compiled and checked at build time and worked out by
  the Player when the line or option is shown. Anything else in braces is
  shown as written, with a warning and the spelling to use when it looks
  like a mistake (`PXSTORY1253`)
  ([story-reference.md](docs/story-reference.md#showing-values-in-text-)).
- One spelling for each thing, checked: text is always quoted (a bare word
  is a variable; `PXSTORY1257` shows the quoted line); an arrow that only
  looks like `->` in a choice or `[call]` is an error with the line as it
  should be; an unclosed `[s]`, `[u]` or `[link]` is `PXSTORY1189` (`[end]`
  stops the story); a line of only `[w]` is `PXSTORY1179` (`[wait]`); a
  speaker on an `[extend]` line is `PXSTORY1186`; `[w]`, `[nw]`, `[extend]`
  and `[link]` in an option's text are `PXSTORY1197`, while styles, inline
  `[if]` and `{…}` work there. Hints for the commonest habits from other
  engines (`len()`, `x in L`, `L[1]`, `L.count`, `*Chapter One`,
  `*start|Title`), and a "Coming from Ren'Py or KAG" table
  ([story-reference.md](docs/story-reference.md#coming-from-renpy-or-kag)).
- Rollback treats a line ending in `[nw]` and the lines it flows into as one
  step, as Ren'Py does; loading a save at a choice reads every option (text,
  condition, greyed-out state, label, `[set]` lines) from the current Story;
  a language switch rebuilds inline `[if]`, `{…}` and `[extend]` messages;
  Play from a line through `[extend]` no longer replays the first part's
  waits. Reading a list no longer copies it (a 10,000-item `[for]` went from
  about 4.8 s to about 10 ms), and `PXRUNTIME7311` says how to fix a loop
  that runs too long.
- Several optional packs at once: the Player mounts the base, then
  `Package/updates/update.pdx`, then every enabled pack in ascending ID order;
  a later layer wins a resource or manifest setting both change.
  `PrismatiXPlayer --optional-pack <id> on|off` toggles one pack and
  `optional-pack.txt` lists any number (a 0.1.0 file with one ID still reads).
  A pack is built on the update (`create-overlay --optional-id <id> --update
  <update.pdx>`) or on the released base; one built on the base keeps loading
  after updates unless an update changes what it changes
  ([shipping.md](docs/shipping.md#updates-and-optional-packs)).
- A save whose line an update removed continues a little earlier instead of
  being refused: at the label a choice read last led to, a label passed right
  after the last line read that still exists, the nearest earlier label or
  scene start, or the start of the story. A pending choice takes its targets
  from the current Story, so renamed labels keep working, and images or sounds
  the update removed are left out of the restored scene. The player sees a
  short notice (`notice.text`, wording from the `player.saveResumedEarlier`
  and `player.saveUpdated` locale strings) and the log records `PXSAVE6116`
  ([shipping.md](docs/shipping.md#keeping-players-saves)).

- Binary Runtime IR and source maps (format revision 2): `build` writes
  `Runtime/*.pxir` and `*.pxmap` as a versioned, length-prefixed format
  with one string table, so each text, speaker, asset id and argument name is
  stored once and each compiled identity takes 9 bytes. On a 300-scene,
  110k-operation story the IR is 3.0 MiB instead of 34.6 MiB (11x smaller)
  and the source map 2.7 MiB instead of 25.1 MiB; on 100k unique dialogue
  lines, 8.1 MiB instead of 40.0 MiB. The JSON documents stay the model and
  the debug and interchange form: the Player, Packager, native and WASM
  Preview read both, a revision they do not know is refused by number
  (`PXSDKIR1003`, `PXSDKMAP1103`) and a damaged file with `PXSDKIR1030` /
  `PXSDKMAP1130`. The Authoring SDK exports `encodeRuntimeIr`,
  `decodeRuntimeIr`, `encodeSourceMap` and `decodeSourceMap`
  ([shipping.md](docs/shipping.md#runtime-ir-format)).
- Story pipeline benchmarks: `scripts/make-story-bench-project.mjs` (a
  100k-line project), `scripts/bench-story-pipeline.mjs` (parseStory and
  compile), `packages/authoring-sdk/bench/parse-story.mjs` (parseStory
  against the parser before the lossless Story syntax) and
  `PrismatiXRuntimeIrLoadBenchmark` (the Player's Runtime IR load, without a
  window).

- Play keeps the game open: a Player started by `prismatix run --dev` opens a
  development session (loopback, development packages only, guarded by a
  per-launch secret), and `run --dev --reuse [--at <position>]` reloads that
  game in its own process with what it rebuilt, keeping its window, graphics
  device and audio device: about 70 ms instead of starting a Player.
  `--reuse-only` never starts one (exit code 3), `--keep-open` hides the game
  when its window is closed, and `--prepare` leaves an open game's package
  alone ([shipping.md](docs/shipping.md#keeping-the-game-open-between-plays)).
- `run.at` and `run.reuse` report the Player's boot timeline up to the first
  frame at the position.

- The Studio's WASM Preview draws without a page: `px_preview_create` takes
  `"surface": "memory"` (SDL's dummy drivers and software renderer, so it runs
  in a Web Worker) and `px_preview_frame` returns each frame's RGBA pixels.
  `preview-contract.json` names the `engineVersion` and the `surfaces`, and
  `pnpm run build:wasm-preview` builds and checks the module
  ([studio-preview.md](docs/studio-preview.md)).
- Code signing for game makers: `distribution.signing` in `prismatix.json`
  makes `pack` and `release` sign the game. Windows builds get Authenticode
  signatures (SHA-256, RFC 3161 timestamp) on the executable and unsigned
  libraries with signtool, Azure Trusted Signing, or osslsigncode on any
  host, so Linux and macOS CI can sign Windows builds; macOS builds are
  signed on a Mac with a Developer ID identity and the hardened runtime,
  notarized with notarytool and stapled. Certificates, passwords and API
  keys come only from environment variables (`PRISMATIX_WINDOWS_PFX`,
  `PRISMATIX_WINDOWS_PFX_PASSWORD`, `PRISMATIX_NOTARY_*`, ...); the project
  file refuses anything that looks like a secret. `--no-sign` builds an
  unsigned test build, and `doctor` checks the signing tools and variables.
- The release workflow signs the native runtime when it has the
  credentials: Authenticode on Windows (a PFX or Azure Trusted Signing),
  Developer ID with the hardened runtime and notarization on macOS
  (RELEASING.md, Code signing). Without them the runtime stays unsigned.
- Windows on Arm and Linux arm64 native runtimes,
  `@prismatix/native-win32-arm64` and `@prismatix/native-linux-arm64`,
  built and tested natively on GitHub's Arm64 runners; `pack --platform`
  and `add platform` take `win32-arm64` and `linux-arm64`, and
  `--platform all` includes them.
- Extensions can name the arm64 desktop platforms: `platforms` in an
  extension manifest takes `win32-arm64` and `linux-arm64`, and
  `native.libraries` takes a `.dll` for `win32-arm64` and a `.so` for
  `linux-arm64`, packed, signed, installed and verified like every other
  platform's (`extension pack` writes a native pack for each,
  `extension add --platform win32-arm64,linux-arm64`, `all` includes them),
  and the arm64 Players load them (`PXCLIEXT1104` no longer refuses native
  extensions on arm64). A JavaScript extension whose `platforms` list only
  `win32-x64` or `linux-x64` still runs on that system's arm64 platform; a
  native one needs its arm64 library named. The extension contract keeps
  `schemaRevision` 2: the two names only widen the `platform` and
  `nativePlatform` values, and an older CLI or SDK rejects a manifest that
  uses them as outside the contract, so such an extension sets
  `requiredEngineVersion` to this release or later
  ([native-extensions.md](docs/native-extensions.md)).
- `pack --target ios` (experimental, on a Mac with Xcode): the iOS Player
  from the `ios-arm64` or `ios-simulator-arm64` preset becomes the game's
  `.app` and, for devices, `.ipa`, with its Info.plist from
  `distribution.ios`, a launch screen, an app icon made from the project's
  PNG and signing from `distribution.signing.ios`. CI boots the Starter
  sample to its title screen in the iOS Simulator; devices are untested.
- A Mac (and arm64 Linux) packs Windows builds of projects with custom
  effects when a `dxc` is installed (`PRISMATIX_DXC`, the Vulkan SDK's, or
  `PATH`): the Packager compiles their DXIL with it. `PRISMATIX_DXC` also
  replaces the built-in compiler elsewhere.
- CI launches cross-packed games on their own systems (Windows and Apple
  silicon packed on Linux, Linux packed on Windows) until the title screen
  is idle.

- `prismatix --version` (also `-v` and `version`, `--json`) shows the
  CLI, the authoring SDK and the native runtime it would use.
- Did-you-mean for mistyped commands, subcommands and options
  (`prismatix validte` suggests `prismatix validate`), `prismatix help
  <command>`, short options (`-h`, `-o`, `-p`, `-t`, `-y`, `-f`) and
  `prismatix play` as another name for `run`. Exit codes are documented:
  0 success, 1 failed, 2 invalid command line, 130 cancelled.
- `prismatix doctor [project] [--json] [--offline]`: Node.js, package
  managers, which CLI runs (global or the project's pin), the Player,
  Packager and PreviewHost and the other platforms' runtimes, the Web
  Player, the Android tools when configured, disk space, Windows
  `LongPathsEnabled` and project path length, a quick validation and the
  extension registry, each with ok/warn/fail and a fix.
- `prismatix completion <bash|zsh|fish|powershell>` prints a completion
  script for commands, subcommands, options, choice values and paths.
- `@prismatix/cli/api`: `runCommand(args, {cwd, onOutput, onRecord,
  signal})` runs a CLI command inside a long-lived process and returns its
  exit code and NDJSON records, without exiting the process or sharing
  state between calls; `locateProjectCli` finds a project's pinned CLI.
- `docs/cli.md`, the command line reference, generated from the CLI's
  specification (`pnpm --filter @prismatix/cli run docs`; a test fails
  when it is stale).
- `@prismatix/authoring-sdk/build-freshness` exports the workspace build
  check on its own, so the CLI checks itself without loading the SDK.
- `PrismatiX.Integration.Runtime.VmRegistry`: every built-in command is
  executed from the samples its descriptor declares and checked for schema
  validity, the layer that runs it, execute/capture/restore, seek (for
  `seekSafe` commands) and rollback (for `rollbackSafe` ones). Saves written
  by the previous engine (`Tests/Fixtures/Saves/vm-registry-v0.1.0`) must
  load and the same story must save to the same bytes. The authoring SDK's
  `native-command-registry.test.ts` fails when a Story command emits Runtime
  IR the engine does not map, an argument the adapter would drop, or a value
  the native parameter rejects; `PrismatiXVmRegistryTests --write-manifest`
  regenerates its fixture from the engine.
- `PrismatiX.Performance.VmDispatch` (`PRISMATIX_PERFORMANCE_TESTS`): VM
  instructions per second, load time and heap of a 100k-line story, and seek
  time in a 10k-line scene.

- `@prismatix/authoring-sdk/story-syntax`: a lossless, browser-safe Story
  syntax for editors. `parseStoryCst` reads a `.pxstory` into the blocks an
  editor shows (labels, dialogue, speaker blocks, prose, commands with their
  arguments as written, choice blocks, macro and credits bodies, comments,
  blank lines) and `printStoryCst` writes it back byte for byte, keeping the
  BOM and each line's own ending. `reparseStoryCst` re-parses only the lines
  around an edit and always equals a full parse; `withStoryBlockChanges`,
  `readStoryParam` and `writeStoryParam` edit one block or argument and keep
  the author's spelling; `storySpeakerScopes` says whose line each prose
  block is.
- Play without packing media: `run --dev` and `run --at` leave pictures,
  sound, video and other non-document resources in the project folder and
  the Player reads them from there (`PRISMATIX_CONTENT_FALLBACK`, searched
  after every archive so it can only add files). The Packager accepts
  `externalInputs` for such a development package (`PXPKG1290`,
  `PXPKG1291`). `--pack-media` packs everything as before.
- Play without packing at all: `run --dev` and `run --at` ask the Packager
  for a loose development package (request `looseContent`, `PXPKG1292`):
  the Player and a manifest marked `looseContent` with no archives, without
  validating again what the build just compiled. The Player reads the
  compiled artifact and then the project folder in place
  (`PRISMATIX_CONTENT_FALLBACK=<artifact>;<project>`); started any other way
  it stops with `PXPLAYER5032`. A Story edit on a 352-scene port went from a
  40 s Play to about 21 s.
- `run --dev` skips the build when nothing it read last time has changed
  (files by size and modification time, the directories it looked into,
  the paths it found absent) and starts the existing artifact in about a
  second. `run --dev --prepare` builds without starting the game; the
  Studio uses it after each save. A development build updates its artifact
  in place, writing only what changed, and keeps the loose package while
  its manifest inputs are unchanged, so a Story edit no longer runs the
  Packager: about 12 s instead of 21 s on the same port.
- `io::ListedFileSource`: the Player's development content folders list each
  directory once instead of asking the file system about every resource
  reference. A large game read from folders loaded its Runtime IR in 8.4 s
  and its characters in 1.4 s; now 3.7 s and 0.3 s.
- `run --at` opens the game right at a Story position. The Player skips its
  splashes and title and replays the story there at once with nothing drawn
  (`PRISMATIX_START_AT`, `VM::SetPassWaits`, `VM::RestartAt`): first from the
  story's start along the options that lead there, then from the first line
  of the target's scene, which reaches a scene the story opens only from a
  screen such as a chapter menu. When nothing reaches the line, the scene
  plays from its first line (`PXCLI1315`). It uses the same development pack
  as `run --dev`, so an unchanged project starts without building and the
  Studio's background build covers it; the Player boots while the CLI works
  out the position, and the story starts loading during boot. A mid-game line
  of a 352-scene port went from 22 s (clicking through from the title, and
  unreachable behind a chapter menu) to about 6 s.

- `resourceBundle: "directory"` on an extension command's `resource`
  parameter: the build ships every file in the folder of the file Story
  names (a Live2D `.model3.json` with its `.moc3`, textures and motions),
  with no `resourceIncludes` entry. `PXSDKSEM1140` reports it on another
  type; `PXBUILD1056` warns about a file at the project root.
- Studio extension importers (`studio.contributes.importers`): items in
  Studio's Assets import menu that plan how a picked folder or files land in
  the project. `extension inspect` lists them; `PXSDKSEM1130` and
  `PXSDKSEM1141` check them.

- Text effects on `Text` and `RichTextLabel`: `textShadow` (`{color, x, y,
  blur}`), `textGradient` (`[top, bottom]` or `[from, to, "horizontal"]`),
  faux `bold` and faux `italic`, on every renderer the Player ships. They
  lower to the Label runtime properties `textShadowColor`,
  `textShadowOffsetX`, `textShadowOffsetY`, `textShadowBlur`,
  `textGradientFrom`, `textGradientTo`, `textGradientDirection`, `fauxBold`
  and `fauxItalic`. `outlineSize` now goes up to 12 pixels.
- `nameStyle` in a `.pxcharacter`: the speaker name's colour, gradient,
  outline, shadow, font, bold, italic and name plate picture. The Player
  applies it to the HUD's `Speaker` label for that character's lines and
  publishes the plate as `dialogue.speakerPlate` / `dialogue.hasSpeakerPlate`.
  `validate` reports a missing nameStyle font or plate (`PXSDKRES2012`,
  `PXSDKRES2013`); the Player refuses an invalid nameStyle (`PXCHAR1033`).

- The official extension registry, `https://illyasviel.dev`, is the default
  when neither `--registry`, `PRISMATIX_EXTENSION_REGISTRY` nor the project's
  `settings["extensions.registry"]` names one. `prismatix extension registry
  none` now turns registries off for the project (the setting becomes
  `false`; `PRISMATIX_EXTENSION_REGISTRY=none` does the same for a shell),
  `prismatix extension registry default` removes the setting, and the
  registry's `source` can be `default`.
- Studio extensions (docs/studio-extensions.md): an extension can have a
  Studio side, a `studio` object in a `schemaRevision: 2` manifest with an
  `entry` (built ES module JavaScript), `requiredStudioVersion`,
  `permissions` (`project.read`, `project.write`) and `contributes`
  (`assetTypes` matched by file-name globs, `inspectors` for an asset type,
  `parameterOptions` providers). The game side (`entry` and its fields) is
  optional in revision 2, so an extension can be Studio-only; one id,
  version, package, lock entry and install consent cover both sides. Games
  use only the game side: `validate`, `build`, `run` and `pack` skip a
  Studio-only extension, and a two-sided manifest reaches the Player as
  revision 1 without `studio`. New diagnostics `PXSDKSEM1126` to
  `PXSDKSEM1132` explain revision and shape mistakes (a revision-1 manifest
  with `studio` is told to raise `schemaRevision` to 2).
- `prismatix extension create --side game|studio|both` scaffolds a Studio
  side (`studio.ts`, bundled into `dist/studio.js`), the new `prismatix
  extension build` rebuilds Studio sides from their TypeScript, and `pack`
  puts `studio.entry` in the package's `dist/`. `extension inspect --json`
  adds `sides` and a `studio` summary (permissions and contributions),
  `extension list --json` adds `sides`, and the install summary shows the
  Studio side and says when a package adds nothing to the game; `update`
  asks again for a new Studio permission. Registry search results and
  extension documents may carry `sides` and `requiredStudioVersion`.
- Extension parameters: `resourceFilter` takes a comma-separated list of
  media kinds (`image/*`, `audio/ogg`) and file-name globs (`*.model3.json`),
  and `optionsFrom` (string and token parameters) tells Studio where a
  dropdown's choices come from, the keys or values at a JSON pointer in the
  file a sibling resource parameter names or a Studio side's
  `parameterOptions` provider. The engine treats the value as an ordinary
  string. `storyCommandSchema` passes `optionsFrom` on to editors
  (`PXSDKSEM1133` to `PXSDKSEM1138`).
- Native extensions run on Android: `native.libraries` takes `android-arm64`
  (a `.so`), `extension pack` writes its native pack, `extension add/update
  --platform android-arm64` installs it, and `pack --target android` puts
  each extension's files and user files into the APK's `assets/Plugins/`
  instead of refusing them (`PXCLIEXT1102` is gone). The Android Player
  copies them to the app's code cache, checks the pinned SHA-256s and the
  signature there and loads the library; `plugin_directory` is that folder.
  The Android Player's log now goes to logcat (tag `PrismatiX`).

- Native extensions can name files the game's maker supplies, such as a
  vendor runtime that may not be redistributed (Live2D's Cubism Core):
  `native.libraries.<platform>.userFiles: [{name, hint?, sha256s?}]`. They
  are never packaged, not pinned and not covered by the signature (`sha256s`
  is an optional allow list); packing a game copies them from
  `PRISMATIX_NATIVE_USER_FILES` or the project's `NativeUserFiles/` into
  `Plugins/<extension id>/` and fails with the hint when one is missing
  (`PXCLIEXT1106`, `PXCLIEXT1107`); `extension inspect` and `add` list them.

- Extension building blocks from the first Live2D-style extension.
  `ctx.random` (`next`, `int`, `range`, `chance`, `pick`, `shuffle`; the new
  `Engine.Random`): a per-extension generator the engine seeds each session
  and saves with the game, so loads and rollbacks repeat the same draws
  (`ScriptServices::randomSeed` fixes the seed for QA and tests).
  `ctx.assets.readBytes` (`Engine.ReadResourceBytes`, up to 64 MiB).
  `@prismatix/runtime/text`: UTF-8, base64 and hex without TextEncoder or
  atob. Raw drawing: `mesh.geometry(vertices, indices)` and
  `raw.upload([...])` (`EngineRaw.UploadGeometry`, `EngineRaw.UploadBatch`)
  send vertices and indices together, a batch of meshes as one upload that
  applies all or nothing; `mask` takes a list of up to 16 meshes whose
  coverage is united, and `maskInverted` flips it. A screen mesh's
  `effect: {id, parameters, progress, seed}` draws it through a packaged
  node `.pxeffect` on the GPU (a render target holding a whole model shown
  through an outline, glow or dissolve, without doubling its alpha), with
  the values `ctx.stage.nodeEffect` takes checked against the effect's
  uniforms (`PXJS7803`); the effect applies first, then the mask. Without
  the GPU-effects tier, past the new `maxEffectsPerFrame` or when an effect
  fails, the mesh draws plain and counts in `stats().skippedEffects`.
  Native ABI 1.1:
  `respond_error` fails a request with a message the script sees, and
  `plugin_directory` names the library's folder.

- Two lower extension layers ([docs/native-extensions.md](docs/native-extensions.md)).
  Layer 1, `@prismatix/runtime/raw` (experimental, every Player including the
  WebGL2 and WebGPU Web Players): `createPrismatiXRaw()` over the new
  `EngineRaw` global draws meshes from typed-array vertices and indices with
  blend modes and masks, writes pixels into textures and draws into render
  targets, under the new `raw.mesh`, `raw.texture` and `raw.target`
  capabilities, per-frame vertex and upload budgets, and never in saves or
  rollback. Layer 2: signed C ABI libraries (`PxPluginAbi.h`,
  `px_plugin_init(const PxHostApi*)` with ABI version checks) register named
  services that scripts call with bytes (`@prismatix/runtime/native`, the
  `native` capability). Manifests gain `platforms` and `native`; packs write a
  native pack per platform, `extension keygen` and `pack --signing-key` sign
  them, `extension add --allow-native [--platform]` installs them with
  per-platform hashes in the lock, registries and the static index serve
  `platformDownloads` and filter search and resolve by `platform`, and
  `pack --target web` / `validate --target web` refuse native extensions.

- Sharing extensions ([docs/extensions-sharing.md](docs/extensions-sharing.md)).
  `prismatix extension pack [--owner <owner>] [--include-source]` writes a
  reproducible `<owner>-<name>-<version>.pxext` (a canonical stored ZIP with
  `pxext.json`, the manifest, the bundled `dist/` script, generated types,
  README and LICENSE), type-checking and checking capabilities and size limits.
  `prismatix extension add <owner/name[@range] | file.pxext | https URL |
  npm:<package>>` resolves the newest version for the project's engine,
  checks the SHA-256, size, archive form, engine range and command/Action id
  conflicts, shows the capabilities and asks (`--yes` in scripts), installs
  into `Extensions/<owner>/<name>/`, registers it and records it in
  `prismatix-extensions.lock`; nothing in a package runs at install time.
  `remove`, `update [id] [--to <range> | --reinstall]`, `outdated`, `verify`
  (re-hashes the installed files against the lock), `inspect`, `search`, `info`, `publish`
  (presigned upload; token from `PRISMATIX_REGISTRY_TOKEN`), `yank` and
  `registry [<url>]`. The registry comes from `--registry`,
  `PRISMATIX_EXTENSION_REGISTRY` or the project's
  `settings["extensions.registry"]`; there is no default. The client also
  works against a static index, which `scripts/extension-index.mjs` builds
  from entry files. `@prismatix/authoring-sdk` exports
  `validateExtensionPackage` (also as the Node-free subpath
  `@prismatix/authoring-sdk/extension-package`), `writeExtensionPackage`,
  `resolveExtensionVersion`, SemVer range helpers and the registry document
  types; new contracts `extension-package`, `extension-lock` and
  `extension-registry`.
- Packing for other platforms: `prismatix pack --platform
  <win32-x64|linux-x64|darwin-x64|darwin-arm64|all>` (a comma list, may
  repeat) compiles the project once and packs it for each platform into
  `dist/<platform>/`, from any computer. `prismatix add platform <platform>`
  downloads that platform's `@prismatix/native-<platform>` at exactly the
  CLI's version from the npm registry, checks it against the registry's
  SHA-512 integrity and keeps it in `.prismatix/platforms/` without running
  anything in it (`--from` installs an `npm pack` tarball or a runtime bundle;
  `--check` lists what the project can pack for). A missing runtime fails
  before anything is built, with the command that adds it. `--archive` writes
  `<name>-<platform>.zip` (Windows, macOS) or `.tar.gz` (Linux) with Unix
  permissions; a macOS or Linux pack made on Windows always gets one, since
  only the archive keeps the executable bit. The Packager takes a
  `targetPlatform` and checks the Player is that platform's executable
  (PXPKG1277, PXPKG1278).
- macOS signing from any computer: off a Mac, `pack` signs the `.app` ad hoc
  with rcodesign (apple-codesign) when it is installed (`PATH` or
  `PRISMATIX_RCODESIGN`; never downloaded), and with `PRISMATIX_MACOS_P12`,
  `PRISMATIX_MACOS_P12_PASSWORD` and `PRISMATIX_MACOS_NOTARY_KEY` it signs
  with a Developer ID and the hardened runtime, notarizes and staples, on any
  computer. An unsigned `.app` is reported (PXCLI1227) with what players
  will see. docs/shipping.md, Packing for other platforms, has the details.
- Extension handlers can be cancelled cleanly. Every command and Action
  handler gets `context.abortSignal` (a command's new second argument is
  `{abortSignal}`), an AbortSignal-like token with `aborted`, `reason`,
  `onabort`, `addEventListener("abort")`, `onAbort` and `throwIfAborted`.
  When an Action is restarted (`reentry: "restart"`), its scene (route) is
  replaced or closed, Skip reaches a command that holds the Story, or a load,
  rollback, Preview restart, extension reload or shutdown replaces the running
  handlers, the signal aborts, the engine wait the handler awaits rejects with
  an `AbortError` (`code` `PXJS7301`, `kind` `restart`, `closed`, `skip`,
  `load`, ...; a generator gets it thrown at its `yield`) and its `finally`
  blocks run before the Player continues. `isAbortError` tests for it.
- Native event listener removal: `Engine.on` returns a listener id and
  `Engine.off(id)` removes it from the Player. The function `ctx.events.on`,
  `once`, `ctx.frame.onUpdate`, `ctx.animation.onMarker` (which now returns
  one) and the `observe*` functions return removes the native listener, and
  `ctx.events.listenerCount(event?)` / `Engine.listenerCount` count the live
  ones.
- `prismatix run` (and so Studio's 試玩) passes the Player's output through
  the CLI and shows extension errors, warnings and log lines at the `.ts`
  file and line, using the build's source maps like `prismatix test`; with
  `--json` each is a `run.extension` record with a `span`.

- Player profile traces: `--profile-trace <file>` or `PRISMATIX_PROFILE_TRACE`
  writes every frame, its phases, notes and counters as Chrome trace-event
  JSON for Perfetto or `chrome://tracing` (docs/shipping.md, Profiling the
  Player). `PRISMATIX_PERF` summaries now include the text cache.

- Frame pacing: the Player sleeps while the screen is still (two identical
  frames, no input, nothing typing, waiting on a timer, transitioning or
  loading) until input or the next due event (a voice line ending, a music
  intro reaching its loop), caps frames without vsync at the display rate and
  in the background at 30 (unfocused) or 10 (minimized) fps.
  `player.framePacing` (`vsync`, `maxFps`, `unfocusedFps`, `minimizedFps`,
  `idleSleep`) changes it and `PRISMATIX_CONTINUOUS_RENDER=1` turns the
  sleeping off for a run (docs/shipping.md, Frame rate and power). An idle
  Starter title or dialogue line went from 5-11% of a core to under 1%.

- `[set]` calculates: `[set gold = gold - price * 2]`, `[set title = hero +
  "さん"]`, in the grammar `[if]` uses. The result is checked against the
  variable's type (`PXSTORY1123`, with a `round()`/`floor()` hint for a
  division into an integer); other mistakes are `PXSTORY1254`. One word the
  type accepts still compiles to the same plain value as before (a word that
  names a variable warns, `PXSTORY1255`), so existing Stories keep their IR.
  The Runtime IR carries it as the `setVariable` argument `expression`; the
  Player logs `PXVM7603` and leaves the variable unchanged when a calculation
  fails at run time. Words left over after the value (`[set x=1 y=2]`,
  `[set title=Hello World]`), which were silently dropped, are now an error
  with a hint. `storyCommandSchema()` describes the value as kind
  `formula` (docs/story-reference.md, Variables and conditions).
- Functions in Story expressions: `random(min, max)`, `chance(percent)`,
  `min`, `max`, `abs`, `floor`, `ceil` and `round`, in `[set]`, `[if]`,
  `[elseif]` and choice conditions. Random numbers come from the Story's own
  generator (SplitMix64, like an extension's `ctx.random`), which saves and
  rollback checkpoints keep from the start in a Story that calls `random()`
  or `chance()` (other Stories keep saving the same bytes), so rolling back
  and reading on, or loading, gives the same numbers. `PRISMATIX_RANDOM_SEED`
  (or `prismatix run --random-seed <n>`) seeds it, and extensions'
  `ctx.random`, for reproducible QA, Play from here and Preview runs. Whole-
  number arithmetic is checked: overflow is `PXEXPR7207` at run time and a
  compile error when the compiler sees it. `storyExpressionFunctions` lists
  the names for editors.
- Timed choices: `[choice duration=5s default=2]` (or `default=<label>`)
  takes option 2, or goes to the label, when time runs out; a default option
  that is hidden or greyed out then is not taken and the Story goes on after
  the choice (`PXSTORY1284` warns). The countdown stops while a menu, the
  backlog or a dialog is open, while the window is not in front and while a
  mobile app is in the background, never runs out during rollback or a seek,
  and is saved with the choice (a load gives at least 1.5 s). HUDs read
  `dialogue.choiceTimed`, `dialogue.choiceTimeLeft`,
  `dialogue.choiceTimePercent` and `dialogue.choiceSecondsLeft`; the stock HUD
  draws a bar (`ChoiceTimer`), and a `ProgressBar` takes its track and fill
  colours from `background` and `focus`. Extensions see `disabled`,
  `reason`, `timed`, `timeLeftMs` and `timeTotalMs` on `ctx.session.choices()`.
  The Preview records a timed-out choice as `-1` in its branch path, refuses
  greyed-out options (`PXPREVIEW1005`) and draws both like the Player. Each
  `[choice]` block is now its own choice also when a label stands between two.
  A new accessibility setting, `settings.timedChoices` (`set.timedchoices.*`,
  a check box on the stock Config screen, `timedChoices` for scripts), lets
  players turn timed choices off. Mistakes are `PXSTORY1246`/`PXSTORY1247`
  (docs/story-reference.md, Timed choices).
- Greyed-out options: `- text -> label if <condition> else disabled "reason"`
  (long form `else=disabled reason=...`) shows the option greyed out and
  unselectable while the condition is false. Items of `dialogue.choices` gain
  `enabled`, `disabled` and `reason`; the stock choice bar shows the reason
  and focus skips the option. When every option is hidden or greyed out the
  Story goes on after the choice; `validate` warns about such a choice
  (`PXSTORY1249`) and reports misuse (`PXSTORY1248`). The CST's
  `StoryChoiceOption` gains `disabled`/`reason` and `StoryChoiceBlock` the
  header's `args`.
- Loops: `[while <condition>] ... [endwhile]`, with `[break]` and
  `[continue]`. They compile to the label, condition and jump operations
  `[if]` and `[jump]` already use, so they need no newer Player, and lines
  inside keep their save identities. An endless loop is stopped as before
  (`PXRUNTIME7311`), now naming the loop's `[while]` line; `validate` warns
  about a loop whose condition nothing inside it changes (`PXSTORY1293`).
  Mistakes are `PXSTORY1290` (also an `[else]`/`[elseif]` inside a loop for
  an `[if]` opened before it) and `PXSTORY1292` (docs/story-reference.md,
  Loops). A seek or Play from here through a long loop no longer gives up.
- `prismatix validate --strict-ids` reports Story lines without a saved ID as
  errors, as `pack` does, for CI. `prismatix build --artifact-only
  --provisional-ids` gives them temporary IDs (a `PXSTORY1405` warning) for a
  Preview build; the artifact carries `Runtime/provisional-ids.json`, and
  `pack --artifact` and `create-overlay --artifact` refuse it (`PXCLI1150`).
  The flag needs `--artifact-only`.
- The Player's own notices and stock labels (`player.saveUpdated`,
  `player.saveResumedEarlier`, `player.saveRestoredPrevious`,
  `player.profileRestoredPrevious`, the backlog, gallery, save-slot and
  settings-preview strings) come in Traditional Chinese, Simplified Chinese,
  Japanese and English, chosen by the active locale's language, so a game
  whose locales leave `strings` empty no longer shows English notices to
  Chinese or Japanese players (or Chinese labels to English ones). A locale's
  own `strings` still win (docs/ui-reference.md). Chinese is read as CLDR
  does: the script subtag first (`zh-Hans-TW` is Simplified), then the region.

### Changed

- One spelling each in Story: `[move kei right]` (not `position=`);
  `duration=` on `[act]`, `[hud]` and the stops (not `time=` or `fade=`); the
  numbers 1, 2 and 3 are no longer suggested as positions. `centre`,
  `middle`, `transition=false`, `intro=`, `time=` and a stop's `fade=` are
  errors whose hint is the line as this language writes it; `vague=` is an
  ordinary unknown argument whose hint lists what the command takes.
- A background's own dissolve runs on real elapsed time, as whole-screen
  transitions do; rule masks of wipes are cached by rule, size and
  direction (four, at most 48 MiB). QA's `musicPhase` reports `single` for a
  track that plays once.
- Distribution transcoding keeps every file with loop points the Player
  reads, also FLAC whose comments follow a picture and `LOOP_START`-style
  names.

- A whole-screen transition (and the fade into the game after a jump or a
  load) starts once every new picture is decoded and uploaded, showing the
  frame before the change until then, and advances on real time: a slow
  frame is one larger step, not a pause that also makes it end late. Before,
  a cold 4K background let a push run on the old picture for 150 ms and then
  pop in. Without worker threads (the WASM preview) read-ahead decoding waits
  for a running transition to end instead of stalling it.
- The QA Player's `frames` request records per-frame times, phases, notes
  (decode, upload, rule build, audio start, saves) and the transition drawn.
- `transition=false` is `transition=none`; `[show]` takes any transition
  style (`transition=auto` stays for faces). `[move]` takes the position as
  its second word and moves over `duration=` (600 ms) with `ease=`; a
  `[move]` of 0 ms is instant.
- Characters shown without a position are arranged instead of all going to
  the centre. The Ren'Py and KAG importers write `center` where those engines
  would, and map `fade`, `Fade`, `pixellate`, `wipe*`, `slide*`, `push*`,
  `iris*`, `ImageDissolve` and KAG `universal`/`scroll` to the new styles
  instead of approximating them; `pos=lc`/`rc` become `center-left`/`right`.
- A default written with a decimal point is a number: `[var speed=1.0]`, a
  subroutine parameter `rate=0.0` and `[local]` take fractions (they were
  integers).
- `validate` reports a missing picture as the error pack reports
  (`PXSTORY1160`) unless `--placeholder-images`; dev and `run --dev` warn.
- The Web test server applies the export's own `_headers` (Cloudflare Pages
  rules: every matching rule, `! Header` to drop one); `_data/` drops the
  shell's `no-cache` before its immutable caching.
- Licences: MP3 plays through SDL_mixer's built-in dr_mp3 (libmpg123, LGPL,
  is no longer used; overlay port `vcpkg/overlay-ports/sdl3-mixer`). FFmpeg and
  FriBidi are shared libraries on Linux and macOS too (overlay triplets
  `*-linux-prismatix`, `*-osx-prismatix`) and FriBidi on Android; CI fails if
  either is linked statically (`scripts/check-lgpl-linkage.mjs`). The native
  and Web Player packages declare `SEE LICENSE IN LICENSES.md`, the CLI
  `MIT AND CC0-1.0 AND OFL-1.1`. The sample street and characters are the
  owner's CC0-1.0 work; `Resources/Branding/logo.wav` is an original chime
  from `scripts/generate-logo-chime.mjs`. The copyright holder is Owen Liu.
- `PXRUNTIME7320`–`7323` are the session's own codes (Runtime IR or source map
  could not be read, restore unrecoverable); `7310` and `7312`–`7314` stay
  the asset resolver's.


- Text without an outline or effects is drawn from a glyph atlas: each glyph is
  rasterized once per font, size and text density into shared 1024x1024
  pages, and a string is a batch of quads laid out by SDL_ttf exactly as its
  texture was (same line breaks, alignment, metrics and colours). A
  scrolled CJK backlog uploads about a quarter of the texture bytes, a
  wrapped typewriter line no longer re-rasterizes for every character, and
  it reveals in its final line breaks. Outlined and styled text, vertical
  text and glyphs larger than a page keep their per-string textures. The
  Web Players, the WASM Preview and SDL's software renderer keep them too
  for now; `PRISMATIX_TEXT_ATLAS=0` (or `1`) overrides the choice
  ([shipping.md](docs/shipping.md#profiling-the-player)).
- `prismatix help workflows` prints which command to use when (`dev`,
  `run --dev`, `run --at`, `build`, `pack`, `release`, `create-overlay`), and
  `prismatix --help` points to it instead of listing what each makes. The
  command list groups `dev` with `validate`, `build` and `run` under
  "Develop", and the help of `dev`, `run`, `build`, `pack` and `release` says
  when to use it and points to the others.
- Every release of a game loads the saves of every earlier release. The Player
  refuses only a save of another game (`PXSAVE6115`) or of a save format
  revision newer than it reads; `PXSAVE6111` (same version, unknown
  fingerprint) and the refusal of a save with no migration path are gone. A
  migration declared from the save's version still runs.
- Updates are cumulative: build each against the released base and install it
  as `Package/updates/update.pdx`, replacing the previous one. Another
  non-optional overlay in that folder is left out with a warning.
- Overlay signing is optional and off by default. A game packed with
  `--publisher-key` still loads only overlays signed with it, and
  `create-overlay` refuses to write an unsigned one for it; any other game
  loads unsigned updates and packs. Optional packs no longer need a signature
  of their own.
- `.prismatix-release/lineage.json` records only the last release's
  fingerprint and content/save version; it no longer decides which saves load.
  `PXCLI1223` is an information hint that a version changed without a
  migration, and `PXCLI1222` is gone.

- The CLI checks only the ownership marker (`.prismatix-output.json`) of a
  folder it replaces, instead of hashing every file in it first: a marked
  artifact, distribution or Web export is rebuilt in a temporary folder and
  renamed over the old one, so anything edited inside it is discarded, and an
  unmarked non-empty folder is still refused. Repacking or keeping an
  unchanged large game no longer reads all of it again. The `verify-existing`
  and `verify-before-publish` progress phases are gone.
- `.pxtimeline` is the one timeline format: it takes `"loop": true`, so it
  says everything a `.pxanim` does, and `schemaRevision` is its only version.
  `.pxanim` files keep playing; their `version` (always 4) may now be left
  out.
- The native PreviewHost and the WASM Preview share one runtime layer
  (`Engine/Preview/PreviewRuntime`): the script host and its services, the
  Preview session with script checkpoints, Story and script breakpoints,
  watches, the runtime snapshot, the dialogue view and the frame's script and
  render steps. Each keeps its own transport and wire format, unchanged. The
  WASM Preview now shows the click-wait glyph at the end of a line, like the
  Player and the native Preview.
- The Player loads a large story about four times as fast with a third less
  memory. 300 scenes (110k operations): first story frame 979 -> 249 ms,
  peak load heap 181 -> 114 MiB, the loaded program 91 -> 79 MiB; 100k
  dialogue lines: 894 -> 220 ms, 185 -> 117 MiB. It compiles a binary
  Runtime IR straight from views of the file's bytes (no intermediate
  document of strings), the asset resolver asks the file system about each
  asset once instead of once per reference, and a command without typed
  arguments no longer allocates an empty map. The source map the Player
  reads on its first diagnostic parses in 66 ms instead of 448 ms and needs
  46 MiB instead of 160 MiB at its peak. A JSON Runtime IR still loads (in
  about 800 ms on the same story).
- `BuildArtifact.files` holds the text inputs; the binary Runtime IR and
  source maps are in the new `BuildArtifact.binaryFiles`.
- PreviewHost reports `runtimeIrSchemaRevision` 2 (it reads binary Runtime
  IR), and `prismatix dev` requires it; the engine's Runtime IR contract
  revision (`kRuntimeIrContractRevision`) is 2.

- `--json` progress follows long steps input by input. Copying, comparing,
  transcoding and checking an artifact report every file (in a new `input`
  field) and Story compilation every scene, at most ten records a second per
  phase with each phase's first and last always present, instead of one
  record per 512 files or 2 seconds. The Packager reports every archive entry
  at the same rate, so compressing large media no longer goes quiet for
  minutes. Existing fields are unchanged ([cli.md](docs/cli.md#progress-records)).
- Play starts faster: a development pack checks its tools by file identity
  instead of hashing them three times per start (0.5-1 s), the Player creates
  its speech voice only when self-voicing speaks, and stopping a process watch
  no longer waits out its poll.
- `prismatix dev` keeps the Preview's place when an edit changes only the
  text of Story lines: the running PreviewHost takes the new program in place
  instead of restarting the scene; the Studio's Live preview does the same.
- The CLI is declared once (`packages/cli/src/cli/spec.ts`): every
  command, subcommand, option (type, description, default, choices, short
  alias, environment variable) and constraint. Parsing, validation, help,
  shell completions and `docs/cli.md` are generated from it; the old
  conflict checks became declared rules with the same messages.
  `prismatix --help` groups the commands by task with a "Most used" list
  and explains what `dev`, `run`, `run --dev`, `build`, `pack` and
  `release` each produce; `<command> --help` lists every option with its
  description, choices, default and constraints, then examples. Help is
  printed on stdout, in colour only on a terminal (`NO_COLOR`,
  `FORCE_COLOR`).
- `cli.ts` is split into `src/cli/` (spec, parse, help, completion,
  delegation) and one module per command under `src/commands/` and
  `src/project/`, each imported only when its command runs. `prismatix
  --help` and `--version` start in about 100 ms instead of about 300 ms
  (Node.js alone takes 60 ms), and the global CLI decides to hand a command
  to the project's pinned CLI before loading the SDK, so that handoff no
  longer pays the full startup twice (a small project's `validate` through
  the global CLI: about 520 ms instead of 750 ms).
  The handoff passes long option names, which every CLI version reads.
- `eject` hands over to the pinned CLI of the project `--project` names
  (it used the current folder).
- The VM dispatches every built-in command through the command registry.
  Built-ins are one shared, immutable table in `vn::CommandRegistry` with
  each command's opcode, the layer that runs it (`vn::CommandHost`: VM,
  Session or Player), its safety flags and sample invocations; Program
  loading resolves the opcode and parses the operands once, so executing an
  instruction compares no strings and parses no numbers. About 6x more VM
  instructions per second (8.7 to 51 million on the benchmark loop).
- Each `RuntimeSession` owns its extension command registry
  (`Commands()`, or `Services::commands` to pass one), so two sessions in
  one process no longer share extensions. `ScriptServices::commands` names
  the registry a script host registers manifests into; the Player and both
  Preview hosts pass the session's. Hosts that pass nothing keep
  `vn::CommandRegistry::Global()`.
- An extension command descriptor's `executor` now runs: the VM calls it
  with the session as context (`Suspended` holds the Story until
  `NotifyExternalDone`); without one the command still goes to the
  session's extension handler.
- Loading a 100k-line story: the VM shares the session's compiled program
  instead of copying it (also on every restore), the Runtime IR adapter moves
  argument strings out of the parsed document, and the parser releases each
  operation's JSON once read. Session start 0.79 s to 0.52 s, heap kept
  112 to 64 MiB, peak heap while loading 174 to 130 MiB.

- `parseStory` reads its nodes from the Story syntax blocks, so the compiler
  and editors share one grammar; its nodes and diagnostics are unchanged.
- `run --at` no longer packs or drives `PrismatiXPlayerQA`: it starts the
  shipped Player from the `run --dev` pack (`.prismatix/run-qa`, and `run`'s
  `--player-qa` and `PXCLI1314`, are gone).
- The Runtime IR parser moves strings out of the parsed JSON instead of
  copying them: a 125,000-operation story parses in 1.2 s instead of 1.5 s.

- Builds keep compiled TSX screens in `.prismatix/cache/jsx-ui-v1.json` and
  reuse one while every module it read has the same text and every import
  resolves to the same file (with the same CLI, SDK, Node, TypeScript and
  project folder); a screen importing a package or a Node module is always
  compiled. A port's 13 screens took 5.5 s of every Play to type-check and
  evaluate.
- The default locale's Runtime IR and source map are serialized once for
  both of their artifact paths instead of twice.
- Video decoding uses every core instead of FFmpeg's single-thread default.
  The Player logs each video's presentation pacing when it ends (frames
  shown, frames decoded too late, the longest pause).
- The Windows executable's icon, version information and manifest are written
  by the Packager itself instead of Windows' resource API, so Linux and macOS
  pack the same Windows build as Windows does. It rebuilds the resource
  section, moves the relocation table behind it, drops a stale Authenticode
  signature and recomputes the PE checksum.
- A Mac refuses to pack a Windows build of a project with custom effects
  (PXPKG1511): Windows Players need DXIL, which the DirectX Shader Compiler
  cannot produce on macOS. Windows and Linux compile SPIR-V, DXIL and MSL for
  every platform.
- The CLI no longer carries every platform's runtime (272 MB packed). Each
  platform's native Player, Packager and Preview Host is its own package,
  `@prismatix/native-win32-x64`, `-linux-x64`, `-darwin-x64` and
  `-darwin-arm64`, which `@prismatix/cli` lists as exact-version optional
  dependencies so pnpm and npm install only the matching one; the CLI names
  the missing package when it was left out (`--no-optional`) or the platform
  has none. The Web Player is the separate `@prismatix/web-player`, installed
  on demand: `pack --target web` without it prints the exact install command,
  and `prismatix add web-player [--check]` installs (or reports) it with the
  project's package manager. `create` does not add it.
- The Linux and macOS runtime binaries are stripped (the Linux Player went
  from 131 MB to 48 MB); the removed symbols are a separate
  `-debug-symbols.tar.gz` asset on the GitHub Release.

- `prismatix create` (without `--empty`): the sample story is new. Two
  characters, 白音 (`shirone`) and 小春 (`koharu`), meet on a street; it
  shows show/hide/move, a background zoom, a choice between two routes and a
  variable that picks the closing line. The template's earlier pictures are
  removed. The street and both portraits are AI-generated images supplied by
  the project owner for use in samples only; replace them before releasing a
  game.
- `Samples/Starter` now has the same two characters on its street, as
  PrismatiX Studio's new projects do. `scripts/check-sample-provenance.mjs`
  accepts the owner's `sample-only` pictures, for their exact bytes only.

- The typewriter lays out and rasterizes a dialogue line once and reveals it
  in place, instead of rasterizing and uploading the growing prefix for every
  character (a long paragraph cost a full raster per character). Centred,
  right-aligned and bottom- or centre-anchored text now sits where it ends
  from the first character, and the start of a styled line is laid out as the
  styled line it becomes. Byte-bounded text cache: rasterized text is evicted
  least recently drawn first within 64 MiB (32 MiB on mobile) instead of
  being dropped wholesale at 600 entries.
- An outlined label draws its edge from one cached texture: the glyphs
  stamped at every offset within the outline width are composited once when
  the text is rasterized, instead of drawn as up to 440 quads every frame
  (width 12). The result matches the old edge to 1/255; at width 12 a label
  costs 2 quads instead of 441 (0.23 ms to 0.03 ms of CPU a frame on a test
  machine) and rasterizing it the first time about 5 ms more. A fading
  outlined label now fades its edge with it instead of overlapping stamps
  staying more opaque.
- `parseStory` is faster than before it was rebuilt on the Story syntax:
  on a 1 MB story about 150 ms instead of 206 ms (dialogue) and 198 ms
  instead of 225 ms (commands and choices). It classifies blocks without
  building what only editors use (ids, arguments, choice items, bodies) and
  reuses each block's command or speaker head instead of reading the line
  twice. Stable IDs hash about 40% faster on CJK text (20% on ASCII), with
  the same values.
- `prismatix validate` on a new project takes about 400 ms instead of
  770 ms (on a loaded test machine): the authoring SDK's contract validators
  are compiled with ajv when the SDK is built (`dist/src/generated/
  validators/*.cjs`, 1.4 MB) and each is loaded the first time it is used,
  instead of importing ajv and compiling the schemas at startup. They report
  the same errors.
- Text layouts share their result: a cached layout lookup no longer copies
  the text and every glyph cluster (about 500 ns to 300 ns for a paragraph).

### Removed

Nothing has been released, so nothing removed here is kept for compatibility:
a removed name, option, command or format is unknown, not "was removed".

- `vague=` (use `softness=`, 0–1), `rule=` on `[bg]` without
  `transition=wipe`, and `[bgm intro=]` (write `[bgm intro then loop]`). The
  importers no longer generate rule images.
- `prismatix create-patch` and `apply-patch`, the whole-file update bundle
  (use `create-overlay`), and overlay update chains (`create-overlay` and
  `verify-overlay --updates-dir`; an optional pack names the update it sits on
  with `--update`).
- `--previous-package` on `build`, `run`, `release` and `pack`: saves do not
  need it, and packing into the previous release's `--output` reuses its
  unchanged archives. `prismatix dev --smoke` (use `--once`), `prismatix build
  --distribution` (a distribution is the default), `prismatix ids --inline`,
  `--prefix` and `--external` (identities are always kept in `.pxids.json`
  maps), and the `prismatix play` alias of `prismatix run`.
- `prismatix inspect-save --secret` and the Player's `--inspect-save
  --secret`, with the engine's read-only fallback persistence keys: a save,
  settings or profile file opens with its game's key or not at all.
- `persistence.compatibleSaveFingerprints` and `legacyReaders` in the package
  manifest, `saveLineage` in the Packager request, and the
  `legacy-archive-v1` / `legacy-fingerprint-v1` save key readers. A package
  manifest needs its `persistence` section.
- The PDX4 archive reader (the Packager writes PDX5 only), and overlays on a
  distribution without `Package/runtime-identity.json`.
- Save fields from earlier builds: a save needs timeline `status`, `ui`,
  backlog `sequence` and call-frame `callSourceId`; the integer `variables`
  view is no longer written beside `values`.
- The `.pxperformance` preview format, PreviewHost `seekPerformance`, the WASM
  preview's `seek` control and the `performance` apply payload.
- `SetBackgroundRule` / `ctx.stage.backgroundRule` and its `vague`: extensions
  use `SetBackgroundWipe` / `ctx.stage.backgroundWipe` with `softness`, the
  same whole-screen wipe as `[bg transition=wipe]`. The `rule-dissolve` screen
  effect and preset are gone.
- `player.titleBgmAfter` (use `player.titleBgm` rules), `player.choiceLayout`
  (`choiceLayout` on the HUD's `ItemsPlaced`) and `player.dockArea` (a
  `DockArea` control); the per-slot `saveLoad.slotN.*` data and `SlotNButton`
  controls (use the `saveLoad.slots` list in a GridView named `Slots`); the
  `ChapterGlyph*` HUD controls (use `ChapterNumber`).
- The `Enter` key name (write `Return`; validation suggests it), the
  `name_expr.png` character picture fallback (an expression missing from the
  catalog is error PXVN6101), the route transition's `duration` alias of
  `durationSeconds`, bare-UUID resource references (write `asset:<uuid>`),
  and the `PrismatiXPackageRetention/1` record (one record format remains).
- The installable CMake SDK, which no release published: the
  `PrismatiXSDK` install component (headers, `PrismatiXSDKConfig.cmake`,
  `PrismatiXSDKManifest.json`), `finalize-sdk-manifest.ps1`, the installed-SDK
  consumer test and its CI job. `cmake --install` installs the
  `PrismatiXRuntime` and `PrismatiXQA` components. Also removed:
  `Contracts/contracts.lock.json` and the Authoring SDK's `contractHashes`
  export, which only a format test read; `scripts/build-wasm-preview.ps1` and
  `finalize-wasm-preview-manifest.ps1` (use `pnpm run build:wasm-preview`).
  `ScriptHost` and the Preview session are concrete classes instead of
  interfaces with one implementation each.
- The packaged Player's one-time import of saves from a `Save` folder beside
  it, the Authoring SDK's `legacyLabelSourceIds` import option, and the
  engine's typed-document readers that only tests called (`TypedDocument`,
  `AssetRegistry`, `UISceneLoader`, `UIResourceResolver`,
  `GameCatalog::LoadLegacy*`, the typed `Game.pxres` reader).

### Fixed

- Hints that were missing or wrong: `[endchoice] ; done` (more after
  `[endchoice]`) is reported at that line with `[endchoice]` alone as the fix;
  `[choice]` then `[endchoice]` with no option is `PXSTORY1242` (was "closes no
  block" and "choice requires text"); a stray `[endchoice]`, `[endcredits]` or
  `[endmacro]` says to delete it; a missing `]`, an unclosed quote, a speaker
  name in 「」, `[elseif]` without `[if]` or after `[else]`, a duplicate
  label (names the first one's line), `[add]` with a fraction or a
  non-integer variable and `[var]` in a macro each show the line to write.
  `[break]`/`[continue]` name `[while]` and `[for]`, and `[else]`/`[elseif]`/
  `[endif]` mistakes in a `[for]` name `[endfor]`. An unknown `[jump]` target
  never suggests a name holding an invisible character.
- A label named `if` is a conditional option's target:
  `- 行く -> if if 好感度 > 3`. A `[var]` line between `[end]` and a
  subroutine no longer counts as the story running into it (`PXSTORY1324`).
  The result variable of `[call … -> 結果]` counts as set (no false
  `PXBUILD1141`). `[list.clear L x]` and `[table.clear T x]` report the
  words left over (`PXSTORY1310`) instead of ignoring them.
- The Story reference said a name may start with an ASCII digit; a label,
  scene id or alias may, a variable may not (`[var 2nd=0]` is `PXSTORY1250`
  with the hint `_2nd`).
- A save made inside a `[call]` loads after lines were added or removed above
  the call: each call frame records its `[call]` by stable identity and is
  placed after it. When a frame or the saved line is gone, the subroutine runs
  again from the outermost `[call]`; a save never resumes inside a subroutine
  without its frame (was `PXEXPR7203 Unknown variable 'pxfor.…'` and the end
  of the game). A frame whose `[call]` is in another scene file is placed the
  same way in that file as it ships now.
- Switching language inside a `[call]` no longer ends the story at the next
  `[return]`: every call frame moves to the new language's program (also for a
  save made in another language, and rollback after a switch). A save
  migration's `setScript` moves the call frames too.
- A save at a menu loads after an update removed one of its options (was
  `PXSAVE6114`): the option is dropped and the menu asked again.
- A save inside an option's lines whose line an update deleted no longer runs
  the option's `[add]` again: it goes on at the next surviving line of those
  lines, else at the menu (when nothing before the save changed a variable),
  else after the choice (`docs/story-reference.md`).
- Right after loading the save the running game just made (a quick-load, same
  Story), rollback goes back past the load; it still does not cross a load
  from disk otherwise.
- Story: a `[var]` (or a comment, or anything that compiles to nothing) between
  two choice blocks no longer merges them into one menu.
- Story: `[list.add]`, `[list.remove]`, `[table.set]` and `[table.add]` take
  everything after the list (and the key) as one calculation (`[list.add L a +
  3]`, `[list.add L max(1, 2)]`); words left over are `PXSTORY1310` with a hint
  (they were dropped silently).
- Story: a `\` on the last line of an option's lines no longer swallows the
  next option or `[endchoice]`.
- Story: words after an option's label (`- yes -> x else disabled`) and an
  arrow look-alike before `if` (`- 行く → shop if 星`) are `PXSTORY1240` with
  the line as meant (they were accepted or misread).
- Story: a file with a UTF-8 BOM compiles (was `PXSTORY1002`), and line
  endings, a BOM and trailing spaces no longer change any line's save identity.
- `pack --artifact` refuses a development build's artifact (`PXCLI1150`,
  `PXCLI1151`): development artifacts always carry the temporary-ID and
  stand-in markers.
- `prismatix ids --sync --write` keeps every identity when options are
  reordered, also options with the same text in one or several choices:
  options are matched as units within their choice. Moving a line into an
  option's lines keeps the option's identity. Ambiguous edits (`PXSTORY1413`,
  `PXSTORY1414`, `PXSTORY1416`) name the lines in their hint; `PXSTORY1415`
  and `PXSTORY1417` have hints too.
- The starter's title menu follows the player's language (it was fixed in the
  language the project was created in).
- import kag: `cond=` on `[jump]`, `[call]`, `[return]` and `[s]` is honoured
  (it was dropped). A link inside `[if]`/`[elsif]`/`[else]` shows only in its
  branch. KAG variables that Story would read as one name (`f.ＨＰ`, `f.HP`)
  stay separate, and the rename is listed in the report.
- import renpy: a menu with no choices no longer aborts the import.
  `1 < x < 5` is translated as `1 < x && x < 5`. A comparison with `None` is
  left untranslated and reported instead of becoming `== 0`, and `None`
  defaults are reported. Hub loops are `[jump]`s and no longer stop after
  about 128 rounds. Jumps to `menu name:` labels are kept. A label parameter
  renamed after a game variable keeps its type.
- import renpy: `not a == b` means `not (a == b)`, as in Python. Label
  parameters are typed per label, and labels returning text, numbers or
  true/false keep them in `_return`, `_return_text`, `_return_number` or
  `_return_flag` (a line after the call reads the right one; where that
  cannot be told it is listed). Parameters without a default are passed (they
  start empty); a call that leaves out one whose default is a calculation
  passes it, or stays untranslated when Story cannot work it out. A called
  label first in its file, and a called `start`, validate. Labels Story reads
  as one name (`ｓｔａｒｔ２`, `start2`) and labels defined twice get names of
  their own, listed under `renamed`; variables read as one name are listed.
  `tl/` translation ids in any script are read. A label inside a called
  label's lines sees its parameters; a label reached by a jump that reads a
  caller's parameter (Ren'Py keeps them while the call lasts) is listed.
- import kag: an `[s]` whose links all go nowhere ends the story instead of
  aborting the import. `[cm]`, `[er]` and `[ct]` erase the links collected
  so far. A jump into a called label, and called labels sharing a tail by
  `[jump]`, validate (the jump calls it and returns, reported). `void` and
  `null` are listed; `=== void` stays untranslated. After a jump the
  importer cannot follow (a computed or missing target) the story stops with
  `[end]`. A label defined twice gets a name of its own. TyranoScript
  `[glink]` becomes a choice option and `#name` lines set the speaker.
- The conversion report gives each untranslated block the `reason` it stays
  untranslated, in plain words. A calculation with text or true/false
  (Python's `"x" * 2`, `True + 1`) stays untranslated instead of breaking
  the build.
- Licences: no font licence ships without its font, the Web package no longer
  carries IJG without libjpeg and its `LGPL-SOURCE.txt` paths are right, the
  starter art is CC0 in `ASSET_PROVENANCE.json`, the CLI's licence field names
  the logo's terms and the Zlib Android files, `RuntimeSource.tar.gz` packs
  only tracked files, and GCC, Clang and Emscripten builds map build paths out
  of the binaries.
- Two `[choice]` blocks with nothing (or only blank lines or comments)
  between them were one menu, and a second timed block was refused
  (`PXSTORY1246`): each block is now its own menu, shown one after the other.
- Reordering options (or moving any block of lines) renewed the save
  identities of lines nobody touched: identities follow the longest run of
  lines that kept their order, and moved lines keep theirs.
- `-- ` (and the new `-->`) is undone on `\` continuation lines too, so an
  option body can continue a line that starts with `- ` or `->`.
- `add scene`, `add character` take names in any language, as Story does
  (`prismatix add scene 測試場景`); an alias may be the character's name.
  `import renpy` keeps `define 小春 = Character("小春")` as 小春.
- Imports follow no symbolic link or junction in the source game; the
  conversion report lists each.
- `PXBUILD1141` is no longer reported for a list or table declared with
  items (read-only data); it now sees names in any script in text,
  `{count(所持品)}` included.
- `[list.add L pick(pool)]` draws once even when the list is full.
- No diagnostic carries a stack trace in its message or hint
  (`PRISMATIX_DEBUG=1` keeps it under `debug`).
- `add fonts` on a project whose older font holds the stock asset id.
- Synthesized italic no longer leaves a gap after the `[i]` run.
- The stock HUD measures WCAG AA against a white picture behind the message
  window (quick menu 5.7:1, dialogue 9.5:1); links are light blue as well
  as underlined; sliders show their value; the timed-choice bar is a 10 px
  bar with a rim; save slots have names and accessible names of their own.
- A save made on the story's last screen works and loads back to it
  (`PXSAVE6101` refused it for an empty anchor).
- Building a list with `[list.add]` is linear: 10,000 items no longer take
  seconds.
- Importing into a project made with `create --empty` no longer leaves the
  starter's `Story/main.pxstory` behind (an authored one stays, as a scene);
  a Ren'Py image tag that never speaks gets a display name besides its alias
  (`PXSDKRES2014` refused the import's release).
- `create --placeholder-art` stages its sky background, so a fresh project
  has no unused-file warning.
- The Web Player's source archive builds on Windows with Git's tar on PATH.


- Games made by `import renpy`, `import kag` and `import artemis` would not
  pack (`PXCHAR1030`): their characters list each expression's name among
  its aliases. A build now drops an expression alias that repeats the
  expression's name or id.
- Player notices (a refused web link, a save that resumes at an earlier
  point) were never seen with the stock HUD, which had nowhere to show
  them; it now shows them, and a new chapter's title, in a pill at the top
  for a few seconds. A text link with no screen to show it no longer logs
  `PXUI2108` errors: `link.target`, `link.kind` and `link.value` are always
  UI data.
- Found on screen (wave 3 QA): the stock screens (title, settings, save,
  load, backlog, gallery, input card) spoke Traditional Chinese in every
  language; they now follow the player's language (English, Traditional and
  Simplified Chinese, Japanese; a locale string `ui.<key>` replaces any
  word). The language list shows each language by its own name (日本語, not
  `ja-JP`). Settings check boxes show their state at a glance (filled with a
  tick, words after the box). A choice option's `[b]`, `[i]`, `[u]`, `[s]`,
  `[color]` and `[size]` are drawn styled in the stock choice bar instead of
  showing their tags. Ruby readings wider than their base no longer run into
  each other. A link under the pointer lights up; a web link the game does
  not allow tells the player so instead of doing nothing. Switching the
  language while a choice is up also changes the line above it. Each line
  skip passes is its own rollback step (skip went back up to twelve lines at
  once). A Story that stops itself (`PXRUNTIME7311`) shows the message, the
  line and what to do in a development or QA game instead of an empty
  window. UI bindings take variable names in any language
  (`vars.所持品.items`). A translation may word a greyed-out reason, put
  `{…}` calculations in another order and translate an `[input]` prompt
  (was PXBUILD1031). `[list.add]` and `[table.*]` count as changing a loop's
  condition (no false PXSTORY1293). PXRUNTIME7311 meant two things; the
  project document errors are now PXRUNTIME7319.
- The importers no longer write lines that compile but mean something
  else, or that break the build. `$ a = b` / `[eval exp="f.a = f.b"]`
  copies the variable; `a or b` used as a value (Python and TJS pick one of
  the two) and a value of another type than the variable's stay
  untranslated and reported. Ren'Py: a label's parameters are its own
  (renamed with `_` when a game variable has the name), call arguments are
  passed by name or position, `return value` sets `_return`, a jump into or
  out of a called label (or running into one) calls it and returns, as
  Ren'Py's `return` does (reported), names in any script are read (`default
  好感度`, full-width `ＨＰ` as `HP`), `{a=...}` keeps every `=` of an address,
  `{nw}` in the middle of a line goes on at its end (reported), `extend`
  lines are translated from `tl/`, and `while` is `[while]`. KAG: text right
  after `[l]` is `[w]` in the line, each branch of an `[if]` goes on from
  the message as it stood at the `[if]` (text after `[l]` before `[else]`
  no longer extends the other branch), a `[s]` whose links all have `cond=`
  ends the story instead of running on, and full-width labels are read in
  NFKC (`*ＥＮＤ` is `END`).
- A translated Story's hidden names (an option body's and a loop's labels,
  a `[for]` counter) take the default locale's, so translations with option
  bodies or loops build (`PXBUILD1031`) and a save holds the same counter in
  every language. `dev --at` finds the way to a line after an option
  without a target.
- The release journey (`PrismatiX.SDK.ReleaseJourney`) read the packaged
  Runtime IR as JSON and failed since the compiler writes the binary form.
- `create-overlay --artifact` refused a base packed without a publisher key.

- `prismatix add scene` works on a project fresh from `create`: the first
  scene added writes `Story/story.pxindex`, with the existing story as its
  first scene. `prismatix add character <alias>` without `--name` now names
  the character with the alias capitalized (`hero` is shown as `Hero`)
  instead of writing an alias equal to the display name, which the Packager
  refused (`PXCHAR1027`); `validate` now reports such an alias too
  (`PXSDKRES2014`). `prismatix dev --route <screen>` for a built-in screen
  that is not ejected says to run `prismatix eject ui <screen>`. The engine's
  test extension no longer waits on a timer inside an event listener
  (`PXJS7203`).
- Native extension libraries load on Windows from folders more than 260
  characters deep, as in a game installed deep in a folder tree. Windows'
  loader maps no library past MAX_PATH even in a longPathAware process, with
  or without a `\\?\` path; the Player now loads such a library, and the
  files beside it that it imports, through a short-lived junction in the
  temporary folder and checks that it loaded the verified file.
- An idle or paused WASM Preview on the memory surface (the Studio's) runs
  nothing between ticks. Its audio went to SDL's dummy device, whose timer
  fired about 48 times a second whether or not anything played; the mixer
  now advances with the ticks instead (no device, no timer), and stops while
  every track is stopped or paused.
- Packed games no longer carry build tools. `pack` and `build` copied every
  library beside the Player except a short deny list, so a game packed from
  a build tree or an installed runtime shipped the DirectX Shader Compiler,
  SDL_shadercross, Lua, the Vorbis encoder and the native-extension test
  library. The Packager now ships exactly the libraries the Player imports,
  directly or through each other (read from its PE, ELF or Mach-O tables),
  and fails with PXPKG1309 when it cannot read them; overlays and the CLI's
  runtime refresh compare the same set.
- `create-overlay` works against a Windows game in the default layout. It
  compared the Player with the distribution's top-level executable, which is
  branded and sits in front of the `Engine/` folder that holds the runtime,
  so every overlay failed with PXPKG1517 "Player or runtime libraries differ
  from the base distribution". `pack` now records the Player and runtime
  libraries it packed, hashed before branding, layout or signing changed
  them, in `Package/runtime-identity.json`, and overlays compare that record:
  an overlay still needs exactly the base's runtime, and two distributions
  whose binaries were signed separately still match. A distribution packed
  before the record is compared by its shipped files as before. The native
  end-to-end overlay test (artifact and distribution overlays, chained
  overlays, `create-patch` and `apply-patch` on the default layout) runs in
  CTest as `PrismatiX.CLI.NativeOverlay` instead of being skipped.
- Windows long paths: the Player, PreviewHost, Packager and the other
  executables declare `longPathAware` in their application manifest (kept
  when a game is branded), so a project whose files lie more than 260
  characters deep is validated, previewed, played and packed, and a game
  installed in a deep folder reads its data. Windows needs
  `LongPathsEnabled` on for this. `prismatix doctor` no longer fails such
  a project when it is on; it checks that the project folder leaves room to
  start the Player and PreviewHost inside it, which Windows never does past
  260 characters. `PrismatiX.Windows.LongPaths` covers it.
- Overlays on FAT32 and exFAT drives (USB sticks, game drives):
  `create-overlay` from an artifact refused every changed file as "Planned
  source escapes the artifact", and the check that keeps the output out of
  the base distribution and artifact always passed there. Both compared
  folders with a file-identity query those file systems do not answer;
  they now fall back to the volume serial and file index.
- The WASM Preview applies the compiled project's authored UI routes, its
  resolution for built-in screens and its default locale's strings and font
  chain, as the native Preview does, and no longer runs out of stack on large
  inputs (1 MiB stack, as the Web Player). A pointer click in the WASM Preview
  hovers for a frame before it presses, so buttons and choices take it.

- The CLI reads `--json` from its parsed options, so a `--json` after `--`
  is a positional value instead of switching the whole command to NDJSON.
- New projects ignore `.prismatix-studio/` (PrismatiX Studio's trash and
  temporary files) in their `.gitignore`, as does `Samples/Starter`.
- "Play from a line" in a long scene: a seek no longer lays out every
  dialogue line it passes, only the one it stops on. Seeking to the end of a
  10k-line scene took 330 ms; it takes 3 ms.
- Preview rejected `[credits]`, `[face]` and `[motion]`/`[motion.stop]` as
  having no safety contract (`PXPREVIEW1701`): the commands they compile to
  were executed but not registered. They are built-in commands now.

- Large projects: publication checks resolve their protected inputs in
  batches instead of one at a time (a 46,000-file project spent about 40 s
  per Play there), and a development run's artifact trusts an unchanged
  size and modification time instead of re-hashing every copy. They now
  resolve each directory once and list it instead of every file: the 7.7 s
  an unchanged Play of that project spent there is under 2 s. With the TSX
  cache, its unchanged Play builds in about 12 s instead of 28 s.
- Directory mounts no longer canonicalize every path they look up: a plain
  file below plain directories resolves directly, and only a link or
  junction takes the full check that keeps it inside the mount. A game read
  from folders started over 10 s slower than from its archives.
- A development run reuses its artifact's unchanged files by size and
  modification time when copying, as it already did when comparing, instead
  of hashing every source again (11.5 s of a Story edit's Play on a
  46,000-file port), and writes a large document shared by two paths (the
  default locale's IR and source map) once, linking the second.
- Videos whose audio decoder stamps its first frames late (WMA Lossless:
  1.3 s in one game's opening movie) started that far into the movie,
  threw the first second of pictures away, and stuttered whenever the
  audio clock stepped back. Decoded audio is now timed by its sample count
  from the first audio packet. Picture decoding also no longer stops while
  one audio packet's sound waits for room: audio packets are held like
  video ones, and nothing is read ahead while both queues are full.
- The Player refused a Story whose extension command passed a `resource`
  parameter as a plain path the project's asset catalog does not list
  (`PXRUNTIME7317`, "unknown asset UUID"): such a value is a path, not a
  catalog identity, and now reaches the handler as one.
- After a speaker with a `nameColor`, a speaker without one gets the HUD
  `Speaker` label's theme colour back when the label sets no colour of its
  own, instead of keeping the last name colour. The Preview hosts now colour
  and style speaker names as the Player does.
- A placed-items view (`ItemsPlaced`, the usual `ChoiceList` that fills the
  HUD) no longer swallows every click on the screen: only its items take
  clicks (`mouseFilter` `Ignore` by default), so a click advances the
  dialogue again and reaches the buttons below it, such as the quick menu,
  in HUDs built from PrismatiX Studio's presets.
- `frame.update`, `scenario.started`, `save.loaded` and `save.written`
  reached scripts as an array (`["delta", "0.016"]`) instead of an object
  (`{delta: "0.016"}`), so `ctx.frame.onUpdate` and `raw.onFrame` saw 0
  seconds every frame and listeners read no `slot` or `resource`.
- A project created on another drive than the engine checkout it links
  (`link:C:/...` with pnpm) lost its pinned CLI (`PXCLI0002`): pnpm joins
  the project folder with the absolute path whenever it installs from the
  lockfile. `create` and every later command point those links back at the
  checkout.
- `validate` reports a `resourceFilter` on a command parameter that is not a
  `resource` (`PXSDKSEM1139`); the Player refused the whole extension for it
  (`PXSCHEMA7017`).
- Packing a game with native extensions no longer deletes the whole
  `Plugins/` folder of the output: it replaces only the files an earlier pack
  copied there (listed in `Plugins/.prismatix-managed.json`), so files put
  there by hand stay.
- On Windows, packing no longer fails with PXPKG1315 when a virus scanner or
  the search indexer still has the new Player open; the Packager waits up to
  five seconds before giving up.
- A game that cannot start no longer crashes the Player (access violation
  0xC0000005) while it closes. Whatever stops the boot (an extension's
  `engine.ready` handler that throws, a missing UI template, a damaged or
  missing `Content.pdx`, ...), the Player logs `PXPLAYER5031 The game could
  not start` with the cause, releases what it had started and exits with
  code 1. A double-clicked game shows the cause in a message box; launched by
  a tool (output to a pipe or file, `prismatix run`, the QA Player or
  `PRISMATIX_NO_ERROR_DIALOG=1`) it shows none. A runtime that cannot start
  says why in `PXPLAYER5007`. `prismatix test` reports such a journey as
  "The game could not start" with the Player's report (`bootFailure` in
  `--json`), extension lines at their `.ts` file and line.
- Saves: the Player no longer has an engine-wide fallback persistence key
  (`prismatix-demo-secret`). Every package names its own key (the game ID,
  or for an older package its archive key or fingerprint), so the constant
  was never used by a valid package; a manifest without one now stops with
  `PXPLAYER5033` instead of sharing a key with every other game. The Player
  and `--inspect-save` choose keys in one place
  (`progress::SelectPersistenceKeys`). docs/shipping.md ("What save
  encryption protects") states what save encryption does and does not
  protect against.
- A `step` ease (UI animation clips, timelines, visual states) reaches its
  end value at the end of its segment, as CSS `steps(1, jump-end)`; it
  returned 0 even there. All three now share `support::EaseStep`.
- A style state override whose key is not a decimal state mask (`+8`,
  `0x8`, `8abc`, out of range) is reported with `PXSTYLE3251` instead of
  being dropped silently, or read as another mask.

### Security

- An extension's TypeScript build reads every file it bundles by its real
  path inside the project (its own folders and the project's node_modules):
  an import that reaches a file outside through a symlink or junction is an
  error (PXCLIEXT1001), never read.
- Tools the CLI starts by name (codesign, xcrun, ditto, signtool,
  osslsigncode, gradle, cmd.exe) are resolved to an absolute path first,
  from absolute PATH entries outside the project, and started from a neutral
  folder, so a same-named program in a project folder never runs.
- A game folder in a project (dist/<id>, .prismatix/run) is reused,
  refreshed in place or started by `prismatix test` only when a record in the
  user's own state folder says this user's CLI published it with the same
  key and the same file inventory. Records inside the project (its
  provenance, its ownership marker, the old loose key file) travel with a
  shared project and are no longer trusted; without the user's record the
  folder is staged again.
- TSX screens run in a child Node process under Node's permission model.
  They read only the compiled screen and the CLI's own SDK, write only their
  result, and start no programs, workers or addons. `PRISMATIX_UI_INPROCESS=1`
  keeps the old in-process evaluation for a trusted project. A screen may
  import only `@prismatix/authoring-sdk` and the project's own modules
  (`PXCLIJSX1004`); [security.md](docs/security.md) says what runs and what
  is limited.
- Every module a screen imports, `prismatix ui compile`, an extension's
  `entry` and `modules` and its native library files must be in the
  project's own folders by real path (`PXCLIJSX1003`). Links count, also to a
  folder that does not exist yet; `.prismatix` joins `node_modules`, `.git`,
  `.svn` and `.hg` as a refused folder. A folder named `..foo` is fine.
- `PRISMATIX_NO_DELEGATE` is read once at start and fails closed: any value
  but empty, `0`, `false`, `no` or `off` turns delegation off (only `1` did).
  `create` still repairs its own links while it is set. The docs no longer
  call it safe for a project you have not trusted: it is not a sandbox.
- pnpm installs pass `--ignore-pnpmfile` and do not switch pnpm versions.
  `add web-player` refuses a project with its own `.npmrc`, `.pnpmfile.cjs`
  or pnpm config dependencies.
- `pack --target web` no longer runs `spirv-cross` or `naga` from the
  project's `@prismatix/web-player`, a PATH entry inside the project or the
  working folder; `doctor` starts its probes from Node's folder.

## [0.1.0] - 2026-10-21

First public release. See [docs/releases/0.1.0.md](docs/releases/0.1.0.md) for
supported platforms, verification status and known limitations.

### Added

- `@prismatix/cli`: `create` (interactive or scripted, minimal and ADV
  templates, pnpm or npm), `dev` live Preview with edit/error/repair, `validate`,
  `build`, `pack` (desktop; `--target web`, experimental, with
  `--web-renderer webgl2|webgpu`; `--target android`, experimental), `release`,
  `add character`/`add scene`,
  `extension create`, `eject ui`, `import artemis`, `ids --sync`, signed
  `create-patch`/`create-overlay`, and `test` journeys against a QA Player.
  The native Player, Packager and Preview Host for Windows x64, Linux x64,
  macOS x64 and macOS arm64 come from `@prismatix/native-<platform>-<arch>`
  (an optional dependency per platform), and the experimental Web Player
  (WebGL2 and WebGPU renderers, one version with the CLI) from
  `@prismatix/web-player`, which a project adds when it exports for the web.
- Web Player (experimental): the C++ Player in WebAssembly with a WebGL2
  renderer (SDL 3.4.10; effects on WebGL 2) or a WebGPU renderer (SDL's GPU
  renderer and the desktop compositor on one WebGPU device, built from the
  unmerged SDL WebGPU backend of libsdl-org/SDL#16020 pinned to one commit).
  `scripts/build-wasm-player.mjs` builds both on Windows, Linux and macOS;
  CI builds them on Linux and plays the Starter sample in headless Chrome.
- Desktop distributions are branded and laid out per platform
  (`prismatix.json` `distribution`): `icon` takes a square PNG as well as an
  `.ico` and becomes a 16-256 px Windows icon, a macOS `.icns` and Linux icon
  theme sizes; `productName`, `companyName`, `copyright` and `version` become
  the Windows version information (Explorer's Details tab) and the macOS
  `Info.plist`. macOS packs a `.app` bundle (`distribution.macos.bundleIdentifier`,
  ad-hoc signed when packed on a Mac); Linux ships `lib/` and a `.desktop`
  entry. A Windows distribution keeps only the executable at the top level,
  with the runtime and game data in an `Engine` folder that Windows loads as a
  private assembly (`"layout": "bundled"`, the default); `"layout": "flat"`
  keeps everything beside the executable.
- The shipped Windows Player is a GUI program, so a game opens no console
  window. Started from a terminal it prints to that console, and `--console`
  opens one; the log file is unchanged. `PrismatiXPlayerQA` stays a console
  program.
- `@prismatix/authoring-sdk`: `.pxstory` parsing with source spans and
  recovery, project compilation to Runtime IR and source maps, stable save
  identities, validation of every canonical document (revision 1), a React-free
  JSX runtime for TSX screens, layered portraits, motion and input actions.
- `@prismatix/runtime`: typed API for sandboxed JavaScript/TypeScript runtime
  extensions (commands, Actions, events, saved state, logging), with handler
  types generated from the extension manifest.
- Native runtime: SDL3 Player with GPU stage, effects and transitions, text
  layout with bidi and line breaking, backlog, save/load with migrations,
  galleries, replay, accessibility adapters, PDX5 archives (optional
  encryption, sharding, WebP/Opus transcoding) and QuickJS-NG extensions.
- VS Code extension source (`packages/vscode-pxstory`, not published to the
  Marketplace in this release).
- Repository sample `Samples/Starter`, the project PrismatiX Studio creates
  by default, with a provenance inventory checked before every release (not
  part of the npm packages).

### Changed

- The release line is renumbered to 0.1.0. Development builds called
  themselves 0.2.0, but nothing was published under that number. Extension
  manifests must declare a range that includes 0.1.0, for example
  `"requiredEngineVersion": ">=0.1.0 <0.2.0"`; `prismatix extension create`
  writes that range. Document formats and wire contracts are unchanged
  (revision 1, PDX5).
- `prismatix create` uses pnpm when it was not launched by a package manager
  and pnpm is installed (previously npm). `--package-manager npm` keeps npm.
- The CLI loads the TypeScript compiler only when a command needs it, so
  commands that do not build TSX screens or TypeScript extensions start
  faster; project commands load the CLI twice (global, then the project's
  pinned copy) and gain twice.

### Fixed

- Preview sampling of performance timelines looked up every track for every
  node; dense timelines (2,048 tracks on 256 nodes) sample about 25 times
  faster.

[Unreleased]: https://github.com/PrisX/PrismatiXEngine/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/PrisX/PrismatiXEngine/releases/tag/v0.1.0
