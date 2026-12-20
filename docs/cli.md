# Command line reference

<!-- Generated from packages/cli/src/cli/spec.ts by `pnpm --filter @prisx/prismatix-cli run docs`; do not edit by hand. -->

`prismatix <command> --help` (or `prismatix help <command>`) prints the same information in the terminal.
[Getting started](getting-started.md) walks through the usual commands in order.

## Commands

**Start**

| Command | What it does |
| --- | --- |
| [`create`](#prismatix-create) | Create a new project with a starter story, title screen and pinned tools |
| [`add`](#prismatix-add) | Add a character, a scene, the languages' fonts, another platform's runtime or the Web Player |
| [`eject`](#prismatix-eject) | Copy a built-in Player screen into the project as editable TSX |
| [`import`](#prismatix-import) | Convert another engine's game or a writers' Markdown draft into Story |

**Develop**

| Command | What it does |
| --- | --- |
| [`dev`](#prismatix-dev) | Live Preview that rebuilds and replays the story after every save |
| [`validate`](#prismatix-validate) | Check Story, UI, catalog and resources |
| [`build`](#prismatix-build) | Build a playable game folder for this computer (or only the compiled artifact) |
| [`run`](#prismatix-run) | Build the game and start the real Player (--dev: fast, for this computer) |
| [`test`](#prismatix-test) | Run journey scripts against a packaged QA Player |
| [`ids`](#prismatix-ids) | Write or check the stable save identities of Story lines |
| [`l10n`](#prismatix-l10n) | Translate by line ID: export for translators, import, status |
| [`voice`](#prismatix-voice) | Voice scripts per character and a check of the recordings |
| [`format`](#prismatix-format) | Lay out Story files: indent each choice option's lines under it |
| [`ui`](#prismatix-ui) | Compile one TSX screen or component the way build does, for editors |

**Ship**

| Command | What it does |
| --- | --- |
| [`release`](#prismatix-release) | Validate, build, pack and verify a release in one step |
| [`licenses`](#prismatix-licenses) | List what the game ships under a licence and whether its Licenses screen shows it |
| [`pack`](#prismatix-pack) | Package a game for desktop platforms, Android or the web |
| [`publish`](#prismatix-publish) | Build the web version to upload: checked and zipped for itch.io or any static host |
| [`verify-package`](#prismatix-verify-package) | Verify every archive and resource hash of a distribution |
| [`plan-patch`](#prismatix-plan-patch) | Compare two distributions and report what a patch would carry |
| [`create-overlay`](#prismatix-create-overlay) | Create an update.pdx or an optional pack for an installed distribution |
| [`verify-overlay`](#prismatix-verify-overlay) | Verify an overlay against its base distribution |
| [`overlay-keygen`](#prismatix-overlay-keygen) | Create an overlay signing key pair |

**Extensions**

| Command | What it does |
| --- | --- |
| [`extension`](#prismatix-extension) | Create, build, pack, share and install runtime extensions |

**Advanced**

| Command | What it does |
| --- | --- |
| [`augment`](#prismatix-augment) | Add declared files to a built artifact without editing ownership by hand |
| [`inspect-save`](#prismatix-inspect-save) | Decode a player's save file for support |
| [`inspect-audio`](#prismatix-inspect-audio) | Show the loop points the Player uses for a music or ambience file |

**Help & setup**

| Command | What it does |
| --- | --- |
| [`doctor`](#prismatix-doctor) | Check Node, the native runtime, disk, paths and the project; for bug reports |
| [`completion`](#prismatix-completion) | Print a shell completion script |
| [`version`](#prismatix-version) | Show the CLI version and the engine and runtime versions it finds |
| [`help`](#prismatix-help) | Show help for a command, or which command to use when |

## Which command when?

`prismatix help workflows` prints this table in the terminal.

| To | Run |
| --- | --- |
| Try the game while you write | `prismatix dev` |
| Play the real game on this computer | `prismatix run --dev` |
| Open the real game at a line | `prismatix run --at <scene:line>` |
| Make a playable build for this computer | `prismatix build` |
| Package for other platforms, Android or the web | `prismatix pack` |
| Ship a version, with every archive verified | `prismatix release` |
| Update a version players already have | `prismatix create-overlay` |

dev plays in the Preview window and writes nothing to ship.
run --dev and run --at start the real Player, for this computer only.
build, pack and release write what players get, under dist/ by default.

## Global options

| Option | Description |
| --- | --- |
| `-h, --help` | Show this help |
| `--json` | Machine-readable output: results on stdout, NDJSON records on stderr |

`--json` is read only before `--`: after `--`, every argument is a positional value.
Short options take their value as the next argument (`-o dist`) or after `=` (`-o=dist`).

## Progress records

With `--json`, long steps write `progress` records on stderr: `phase`, `current`, `total` when known,
`bytes`, `done` and a readable `message`. A step that works through inputs (`compare-unchanged`,
`copy`, `transcode-scan`, `transcode`, `scan-artifact`, the output checks, and `story-parse` and
`story-compile` per scene) reports each one, at most ten records a second per phase, naming it in
`input` (story records: `sceneId` and `sourcePath`); the first and last record of a phase always
appear. The Packager's own records, which `build` and `pack` pass on to stdout, follow the same rate,
one per archive entry. New fields may appear; existing ones keep their meaning.

`create` (code `PXCLI1505`) writes `create-template` (`done` true) once the starter template is
copied, then `create-install` with `packageManager` (`npm` or `pnpm`) when the tools' install starts
(`done` false) and when it has finished (`done` true). The readable "Preparing the project's pinned
PrismatiX tools" line on stderr is still written.

`add web-player` (`PXCLI1241`) and `add platform` (`PXCLI1274`, with `platform`) name the package in
`package` and `version`. `add-source` says where it comes from: `source` is `local` (a tarball or,
for a platform, a runtime folder), `registry` or `release` (the GitHub Release), `location` the path
or URL, and `totalBytes` its size when known (not for a registry package that the package manager
downloads). While the CLI downloads a tarball itself (the GitHub Release; for a platform also the
registry), `add-download` records carry `current` and `bytes` (bytes received so far), `total`
(the size, when the server states it) and `done`. The earlier records of these commands, with only
`message`, are still written.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | The command failed (diagnostics, a failed build or check) |
| 2 | Invalid command line (unknown command or option, missing or bad value) |
| 3 | Nothing to reload (run --reuse-only started no game) |
| 130 | Cancelled or interrupted (Ctrl+C) |

## Colour

Help and doctor use colour only on a terminal. `NO_COLOR=1` turns it off and `FORCE_COLOR=1` turns it on.

## Command reference

### prismatix create

Create a new project with a starter story, title screen and pinned tools.

```text
prismatix create [folder] [options]
```

```text
In a terminal, without a folder, create asks for the title, folder, template, resolution, language
and package manager. Options you pass are not asked again; scripts, CI and --json never prompt.
The project's tools install with the package manager that ran the CLI, else pnpm when it is
installed, else npm, or the one --package-manager names.
```

| Option | Description |
| --- | --- |
| `--name <title>` | The game's title |
| `--id <id>` | Project id (default: from the folder name) |
| `--locale <tag>` | Story locale tag; it does not translate the template (default zh-TW) |
| `--width <px>` | Screen width (default 1280) |
| `--height <px>` | Screen height (default 720) |
| `--template <name>` | adv also copies the stock screens as editable TSX (minimal\|adv; default minimal) |
| `--empty` | Start without the sample story, character and backgrounds |
| `--placeholder-art` | No art yet: built-in placeholder backgrounds (room, street, sky) and two mannequins with four expressions |
| `--package-manager <pm>` | Install the project's tools with pnpm or npm (pnpm\|npm) |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |

```bash
prismatix create   # asks for everything
prismatix create my-game --template adv   # also editable HUD, Save, Load, Settings and Backlog TSX
prismatix create my-game --name "My Game" --locale zh-TW --width 1920 --height 1080
prismatix create my-game --empty   # no sample character, backgrounds or story
```

See also: [dev](#prismatix-dev), [add](#prismatix-add).

### prismatix dev

Live Preview that rebuilds and replays the story after every save.

Use it when you are writing: each save shows up in the Preview window at once.

```text
prismatix dev [project] [options]
```

```text
Watches the project and replays it in the Preview window after every successful edit. A syntax error
keeps the last good version playing and shows the error. Nothing is packaged; Save and Load slots last
until the next rebuild. Press Ctrl+C to stop.
--json: stderr carries NDJSON records (event diagnostic, progress, dev.rebuild start/done,
dev.preview start/exit, dev.watching); stdout carries the PreviewHost protocol.
```

| Option | Description |
| --- | --- |
| `--at <scene:line>` | Start at a scene, line or label and stay there across edits |
| `--route <route>` | Show this uiEntryPoints screen instead of the title (eject ui <route> makes one of a built-in screen) |
| `--debounce <ms>` | Wait this long after a save before rebuilding (default 150) |
| `--once` | Build, show once and exit (checks apply/play and shutdown) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--preview-host <file>` | PrismatiXPreviewHost executable to use (env PRISMATIX_PREVIEW_HOST) |

<!-- doc-test: exit 1 "prismatix dev my-game --at chapter2:120" — a project made by create has no chapter2 scene -->
<!-- doc-test: exit 1 "prismatix dev --route settings" — a project made by create has not ejected settings, and dev says to run eject ui settings -->
```bash
prismatix dev   # the project in this folder
prismatix dev my-game --at chapter2:120   # start at a line; also a label or Story/zh-TW/chapter2.pxstory:120
prismatix dev --route settings   # show a screen of the project instead of the title (eject ui settings first for a built-in one)
```

See also: [run](#prismatix-run), [validate](#prismatix-validate), [which command when](#which-command-when).

### prismatix add

Add a character, a scene, the languages' fonts, another platform's runtime or the Web Player.

```text
prismatix add character <alias> [--from <folder>] [--name <display name>]
prismatix add scene <id> [--chapter <chapter-id>] [--title <title>]
prismatix add fonts
prismatix add platform <platform...|all> [--from <tarball|dir>]
prismatix add platform --check
prismatix add web-player [--from <tarball|dir>] [--check]
```

```text
character: normal.png (or default/neutral) becomes the default expression; without --from the
character has no sprite. scene: writes the scene for every locale and lists it in the story index
(a project with a single Story file gets Story/story.pxindex, with that story as its first scene).
fonts: gives every supported language its own font (Noto Sans TC, SC, JP or KR) in Content/Fonts and
first in its fontChain; run it after adding a language.
platform: installs other platforms' runtimes (@prisx/prismatix-native-<platform> at exactly this CLI's
version) into .prismatix/platforms/ for pack --platform; --check lists what the project can pack for.
web-player: adds @prisx/prismatix-web-player at exactly this CLI's version with the project's package
manager, for pack --target web; --check only reports whether it is there.
Both take the package from, in order: --from (its npm pack tarball, or a folder holding it; for
platform also a runtime folder or .tar.gz), else a tarball beside those the project's package.json
already references (file:); the npm registry, checked against its integrity; the GitHub Release
v<version> of PrisX/PrismatiXEngine, checked against its SHA256SUMS (a Web Player from there is kept
in vendor/prismatix/). PRISMATIX_NPM_REGISTRY and PRISMATIX_RELEASE_BASE replace the two addresses.
```

| Subcommand | What it does |
| --- | --- |
| `character <alias>` | Register a character from a folder of expression images |
| `scene <id>` | Add a scene to every locale and the story index |
| `fonts` | Give every language of the project its own font |
| `platform [platform...]` | Install another desktop platform's runtime for pack --platform |
| `web-player` | Add @prisx/prismatix-web-player for pack --target web |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--from <path>` | character: folder of expression images; platform, web-player: package tarball or its folder (platform: or a runtime) |
| `--name <name>` | character: display name (default: the alias capitalized) |
| `--chapter <chapter-id>` | scene: chapter of the story index to list it in |
| `--title <title>` | scene: its title |
| `--check` | platform, web-player: only report what is installed (needs web-player or platform) |

<!-- doc-test: skip "prismatix add platform linux-x64" — downloads that platform's runtime package from the npm registry -->
```bash
prismatix add character hero --from art/hero
prismatix add scene chapter2 --chapter chapter-1 --title "After school"
prismatix add platform linux-x64   # then pack --platform linux-x64
```

See also: [eject](#prismatix-eject), [import](#prismatix-import).

### prismatix eject

Copy a built-in Player screen into the project as editable TSX.

```text
prismatix eject ui <title|hud|backlog|save|load|gallery|settings|video|all> [--force]
```

```text
Writes Content/UI/<Route>.tsx, scaled to the project's resolution, and registers it in uiEntryPoints.
It lowers to exactly the built-in screen, so you restyle from a working screen.
```

| Subcommand | What it does |
| --- | --- |
| `ui <route>` | Copy a stock screen as TSX |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `-f, --force` | Overwrite a screen ejected before |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |

```bash
prismatix eject ui hud
prismatix eject ui all --force   # overwrite earlier copies
```

### prismatix import

Convert another engine's game or a writers' Markdown draft into Story.

```text
prismatix import artemis <extracted-game> [project] [--config <file>] [--long-forms]
prismatix import screenplay <draft.md | https://...> [project] [--config <file>]
prismatix import kag <data-folder> [project] [--config <file>] [--encoding <name>]
prismatix import renpy <game-folder> [project] [--config <file>]
prismatix import psd <file.psd> [project] --character <alias> [--name <display name>] [--folder <dir>]
```

```text
artemis: <extracted-game> holds script/*.ast and system/table/list_windows.tbl. The project's
assets.original folder (default Assets/Original) must already mirror the game's image/, sound/ and
movie files. Game-specific tables come from <project>/artemis-import.json; stock tags need none.
Writes Story/<locale>/*.pxstory with .pxids.json sidecars, the story index, Characters/, layered
portraits, the game catalog, prismatix.json characters/storyAssets and a conversion report.
Re-running keeps earlier save IDs when only command spellings changed; --long-forms spells every
argument by name, as the first importers did.

screenplay: a heading per scene, a speaker tag before what someone says, ~~cut passages~~ dropped.
Names map to character aliases and staging is inserted before the line whose text it names; both
come from <project>/screenplay-import.json. Each scene ends with [jump scene=next]. Re-import after
the writers edit the draft: a save on an unchanged line keeps resuming.

kag: <data-folder> is a KiriKiri game's extracted data folder (scenario/*.ks, bgimage/, fgimage/,
bgm/, ...). Scripts may be Shift_JIS, UTF-8 or UTF-16; --encoding overrides the guess. Macros are
expanded, the media the scripts name are copied to Assets/KAG, speakers become characters.
renpy: <game-folder> is a Ren'Py project's game/ folder with its .rpy sources (no .rpyc or .rpa).
Labels, menus, characters, images, audio and tl/<language> translations become scenes and locales.
Both keep TJS/Python they cannot translate as marked comments and list it, with approximations and
missing or unreadable media, in the conversion report. Settings: <project>/<format>-import.json.

psd: a layered character PSD becomes layered portraits: groups named *name are sets (one option
shows at a time), the *face set holds the expressions, every outfit x face combination is a
.pxportrait in Assets/Characters/<alias> (or --folder) with its layers as PNG, and the character
file lists them (the PSD's visible options are the default). #name layers are left out. Running
it again after the PSD changes rewrites what it wrote. See docs/psd-sprites.md.
```

| Subcommand | What it does |
| --- | --- |
| `artemis <extracted-game> [project]` | Convert an extracted Artemis game |
| `screenplay <draft> [project]` | Turn a writers' Markdown draft into scenes |
| `kag <data-folder> [project]` | Convert a KiriKiri KAG3 game's scenarios and media |
| `renpy <game-folder> [project]` | Convert a Ren'Py game's .rpy scripts, images and translations |
| `psd <file.psd> [project]` | Make a character's layered portraits from a layered PSD |

| Option | Description |
| --- | --- |
| `--config <file>` | Import settings (default <project>/<format>-import.json) |
| `--long-forms` | artemis: spell every command argument by name |
| `--encoding <name>` | kag: script encoding (shift_jis, utf-8, utf-16le; default: detected) |
| `--character <alias>` | psd: the character's Story alias |
| `--name <display name>` | psd: a new character's display name (default: the alias) |
| `--folder <dir>` | psd: where pictures and portraits go (default Assets/Characters/<alias>) |

### prismatix validate

Check Story, UI, catalog and resources.

```text
prismatix validate [project] [options]
```

```text
Prints {valid, engineVersion, project, resourceFiles, ...} on stdout when the project is valid;
diagnostics go to stderr. --target also checks the extensions against a build target, as pack does.
New Story lines without a save ID are a warning here (and in dev); pack and release need them:
run prismatix ids --sync --write first. --strict-ids makes them an error, as pack does (for CI).
A missing background or character picture is an error, as in pack; --placeholder-images makes it
a warning (dev and run --dev always warn and draw a labelled stand-in).
It writes only its Story cache under .prismatix/cache.
```

| Option | Description |
| --- | --- |
| `-t, --target <target>` | What to build for (desktop\|android\|ios\|web; default desktop) |
| `--platform <list>` | With --target desktop: the desktop platforms to check native extensions for (repeatable; needs --target desktop) |
| `--strict-ids` | Story lines without a saved ID are errors, as in pack and release |
| `--placeholder-images` | Missing pictures are warnings, as in dev (an editor's check, not for a release) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |

```bash
prismatix validate
prismatix validate my-game --target android
prismatix validate my-game --strict-ids
```

See also: [dev](#prismatix-dev), [build](#prismatix-build).

### prismatix build

Build a playable game folder for this computer (or only the compiled artifact).

Use it when you want a game folder to play or hand over on this kind of computer.

```text
prismatix build [project] [options]
prismatix build [project] --artifact-only [--output <dir>]
```

```text
Writes a desktop distribution (Player, game content and its libraries) in dist/<project id>; players
need neither Node.js nor the SDK. --artifact-only writes just the compiled game (default
.prismatix/build) for a later pack --artifact. With --provisional-ids, Story lines without a
saved ID get temporary ones (a warning) for a Preview; pack refuses that artifact. With
--placeholder-images, a missing picture is a labelled stand-in (a warning) for a Preview; pack,
release and create-overlay refuse that artifact too.
--pseudo-localize shows every Story line, option and UI string accented and about 40% longer in
every language, so text that overflows its box shows before anything is translated.

With distribution.transcode in prismatix.json, PNG is stored as WebP and Ogg/WAV as Opus or
Vorbis under the same paths; only new or changed media is encoded (cache: .prismatix/transcode-cache).
  "transcode": {"images": {"format": "webp", "quality": 90}, "audio": {"format": "opus", "bitrate": 96},
                "exclude": ["Assets/UI/**"]}   quality 1-100 or "lossless"; --no-transcode packs originals
```

| Option | Description |
| --- | --- |
| `--artifact-only` | Write only the compiled game, not a distribution (not with --artifact; not with --archive-shards; not with --publisher-key) |
| `--provisional-ids` | With --artifact-only: temporary save IDs for unsynced Story lines (development only) (needs --artifact-only) |
| `--placeholder-images` | With --artifact-only: labelled stand-ins for missing pictures (development only) (needs --artifact-only) |
| `--pseudo-localize` | Every language shows accented, 40% longer text, to find lines that overflow (testing only) |
| `-o, --output <dir>` | Where to write the game |
| `--artifact <dir>` | Pack this compiled artifact (from build --artifact-only) instead of compiling (not with --ui-registry) |
| `--compression <level>` | Archive compression (default from prismatix.json distribution) (none\|fast\|balanced\|maximum; default balanced) |
| `--archive-shards <n>` | Split the game into this many PDX archives |
| `--encrypt` | Encrypt the PDX archives |
| `--publisher-key <file>` | Public overlay key (overlay-keygen) that later signed overlays must match |
| `--ignore-disk-space` | Pack even when the output drive looks too full |
| `--no-transcode` | Pack the original media, ignoring distribution.transcode |
| `--no-sign` | Skip distribution.signing and signing certificates in the environment (an unsigned test build) |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

```bash
prismatix build
prismatix build my-game --output "release/First Light"
prismatix build --artifact-only -o .prismatix/artifact
```

See also: [run](#prismatix-run), [pack](#prismatix-pack), [release](#prismatix-release), [which command when](#which-command-when).

### prismatix run

Build the game and start the real Player (--dev: fast, for this computer).

Use it when you want the real Player: --dev to play here, --at to open a line, alone to play the full build.

```text
prismatix run [project] [options]
prismatix run [project] --dev [--json]                 an editor's Play button
prismatix run [project] --at <scene|scene:line|scene:label|Story/file.pxstory:line> [--json]
prismatix run [project] --dev --reuse [--at <position>]   reload the game a dev run left open
```

```text
Without --dev, run builds a full distribution in dist/<project id> (as build does) and starts it.

--dev compiles into <project>/.prismatix/run-artifact and starts the Player from <project>/.prismatix/run
without packing: that folder holds only the Player and its manifest (Packager looseContent), and the
Player reads the compiled game from the artifact and every image, sound and font from the project
folder (PRISMATIX_CONTENT_FALLBACK). The Packager does not validate again what the build just compiled.
When nothing changed since the last run the previous one is kept and the game starts at once. An --output
inside <project>/.prismatix implies --dev. Dev packages are for this machine only: they never record
release lineage and do not run on their own. A dev game keeps saves, settings and progress of its own,
apart from the shipped game's. --pack-media packs everything into archives instead, as a distribution
does (without compression unless --compression says so), and then uses the shipped game's saves.
When no file the last --dev build read has changed (sizes and times, and the folders it looked into),
the build is skipped and the game starts from the existing artifact. --prepare builds without starting
the game, so an editor can bring Play up to date after a save and the next run starts at once.
--at opens the real game at a Story position (implies --dev): the Player skips its splashes and title
and replays the story there at once, choosing the options that lead there, so background, characters,
music and variables are what playing there shows. A scene reached only from a screen (a chapter menu)
is replayed from its own first line; when nothing reaches the line, PXCLI1315 says why and the scene
plays from its first line.
The game closes when this command exits or is killed (PRISMATIX_EXIT_WITH_PROCESS), so an editor's
Stop needs only to end this process.
A --dev game stays reachable for this project's next dev run (a loopback development session that
only a development package opens, guarded by a secret in .prismatix/play-session.json). --reuse
reloads that game in its own process with what this run built and opens it at --at, which skips
starting a Player; it starts a new one when no game is open or the change needs one (another
resolution, graphics tier, effects or native extensions, or a new Player build). --reuse-only never
starts one: it exits with 3 instead. --keep-open: closing the window hides the game until the next
--reuse. --prepare leaves an open game's package alone.
--debug <file>: a JSON array of Story debug requests (setBreakpoints, setWatches; docs/studio-preview.md,
Story debugger) the game applies before its story's first line runs, so a breakpoint on that line stops;
with --reuse they are sent with the reload. The debugger then answers on the development session (ops
debug and debugEvents) and keeps its breakpoints through later reloads.
--json: stderr is NDJSON: event diagnostic, progress, run.build start/done (output, retained,
    durationMs), run.player start (pid, qa)/exit (pid, exitCode)/hidden/shown, run.reuse
    done (durationMs, timeline)/unavailable (reason) and run.at (reached, line, branchPath, timeline:
    the Player's steps in ms up to the first frame at the line).
```

| Option | Description |
| --- | --- |
| `--dev` | Fast build for this computer in .prismatix/run; media stays in the project |
| `--at <scene:line>` | Open the game at a Story position (implies --dev) |
| `--random-seed <n>` | Start random() and chance() (and extensions' ctx.random) from this seed, for a reproducible run |
| `--pack-media` | With --dev: pack media into archives as a distribution does |
| `--prepare` | With --dev: build without starting the game |
| `--reuse` | With --dev: reload the game a dev run left open instead of starting one |
| `--reuse-only` | Like --reuse, but never start a game: exit 3 when none can reload |
| `--keep-open` | With --dev: closing the window hides the game for the next --reuse |
| `--debug <file>` | With --dev: Story debug requests (breakpoints, watches) applied before the first line runs |
| `-o, --output <dir>` | Where to write the game |
| `--artifact <dir>` | Pack this compiled artifact (from build --artifact-only) instead of compiling (not with --ui-registry) |
| `--compression <level>` | Archive compression (default from prismatix.json distribution) (none\|fast\|balanced\|maximum; default balanced) |
| `--archive-shards <n>` | Split the game into this many PDX archives |
| `--encrypt` | Encrypt the PDX archives |
| `--publisher-key <file>` | Public overlay key (overlay-keygen) that later signed overlays must match |
| `--ignore-disk-space` | Pack even when the output drive looks too full |
| `--no-transcode` | Pack the original media, ignoring distribution.transcode |
| `--no-sign` | Skip distribution.signing and signing certificates in the environment (an unsigned test build) |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

<!-- doc-test: skip "prismatix run --dev" — starts the game in a window -->
<!-- doc-test: skip "prismatix run --at chapter2:after_school" — starts the game in a window -->
<!-- doc-test: skip "prismatix run" — starts the game in a window -->
```bash
prismatix run --dev   # build quickly and play on this computer
prismatix run --at chapter2:after_school   # open the real game at a label
prismatix run   # build the full distribution and play it
```

See also: [dev](#prismatix-dev), [build](#prismatix-build), [which command when](#which-command-when).

### prismatix test

Run journey scripts against a packaged QA Player.

```text
prismatix test [journey...] [options]
```

```text

Journeys are tests/journeys/*.ts|.js|.mjs of the project (all of them when none is named), or
paths. Each exports `default async function (px, context)` (a module there without a default
export is a helper the journeys import and is not run); px is the PrismatixTestClient that
`import type {PrismatixTestClient} from "@prisx/prismatix-cli/test"` describes:
  await px.click("Start"); await px.waitFor({route: "hud", idle: true});
  await px.jump("01_scene:label"); await px.choose(0); await px.screenshot("choice.png");
The Player must be PrismatiXPlayerQA: pack with --player <build>/PrismatiXPlayerQA.exe. By default
the package is dist/<project id>. Every journey starts a fresh Player with its own user data
(kept on failure or with --keep-data). Screenshots with relative paths go to
<output>/<journey> (default .prismatix/test-results). A journey fails when it throws, exceeds its
time limit or the Player exits uncleanly, and when an extension's command, Action or listener
threw (PXJS7001 in the Player log; `export const allowScriptErrors = true` accepts it); the
report then shows the tail of the Player log. The
limit is --timeout when given, else the journey's own `export const timeoutMs = 600_000`, else
180000 ms. The exit code is 1 when any journey failed. A game that cannot start fails with the
Player's own report (PXPLAYER5031, also `bootFailure` in --json), extension lines at their .ts source.
Protocol: newline-delimited JSON {id, op, ...} -> {id, ok, result|error} on 127.0.0.1; operations
state, controls, click, action, key, tap, input, bindings, uiData, variable, jump, advance,
advanceUntil, choose, waitFor, screenshot, save, load, setting, route, resource, log, batch, quit, frames.
```

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--package <dir>` | The QA distribution (default dist/<project id>) |
| `--player <file>` | PrismatiXPlayerQA executable to run instead of a package (env PRISMATIX_PLAYER) |
| `-o, --output <dir>` | Where screenshots go (default .prismatix/test-results) |
| `--timeout <ms>` | Time limit per journey (default 180000) |
| `--data-root <dir>` | Share one user-data folder between journeys |
| `--working-directory <dir>` | The Player's working folder |
| `--keep-data` | Keep each journey's user data |

<!-- doc-test: skip "prismatix test" — plays the journeys in the QA Player's window -->
<!-- doc-test: skip "prismatix test tests/journeys/choice.ts --keep-data" — plays the journeys in the QA Player's window -->
```bash
prismatix test   # every tests/journeys/* script
prismatix test tests/journeys/choice.ts --keep-data
```

### prismatix ids

Write or check the stable save identities of Story lines.

```text
prismatix ids [project] [--check | --write [--replace-ids] [--accept-removals]]
prismatix ids [project] --sync [--write] [--accept-removals]
```

```text
Every executable Story line has a stable ID so saves keep loading across releases. --write moves
[id] lines into the .pxids.json file beside the Story (made if missing). --sync reviews the files
after adding or removing lines (a dry run unless --write). Lines rewritten while others were added or
removed (a Story replaced as a whole) cannot keep their old IDs: --sync --write --accept-removals gives
them new ones. validate and dev only warn about lines without IDs; pack and release fail until
--sync --write has run.
```

| Option | Description |
| --- | --- |
| `--check` | Fail when identities are missing or stale |
| `--write` | Write the identities |
| `--sync` | Update external identity maps after editing lines |
| `--accept-removals` | With --write: accept removed lines (and new IDs for lines too rewritten to pair up) |
| `--replace-ids` | With --write: an [id] wins over the ID the file already gives its line |
| `--document-id <id>` | Document id the identities belong to |
| `--backup <dir>` | Where to keep the replaced files |

### prismatix l10n

Translate by line ID: export for translators, import, status.

Use it when the game gets another language: translators work on a CSV or XLIFF file, never on the Story.

```text
prismatix l10n add <locale>
prismatix l10n export [--locale <locale>] [--format csv|xliff|xliff2] [--output <file>] [--no-record]
prismatix l10n import <file> [--locale <locale>] [--check] [--clear-empty]
prismatix l10n status [--locale <locale>] [--json]
prismatix l10n units [--locale <locale>] [--only <which>]
```

```text
Every Story line, choice option, caption, notice, greyed-out option's reason (<line ID>.reason),
character name (character.<alias>) and UI string is one unit, keyed by its line ID (prismatix ids). export
writes them with the speaker, the lines around each, its choice menu, the screen's character limit and
its state: translated, stale (the source changed since; the old translation and source are given) or
missing, and whether it changed since the last export. Tags and placeholders ({name}, [b], [if ...]) are
protected codes in XLIFF; a CSV shows them as written. --format xliff is XLIFF 1.2 (OmegaT, Trados, memoQ,
Crowdin, Weblate), xliff2 is XLIFF 2.0. import checks each line (its ID, every placeholder and condition
kept, no new tag, tags closed in order, the character limit) and stores the good ones in
Content/Localization/<locale>.json; a line whose ID changed is found by its text. The game shows a line
without a translation in the source language. An empty translation leaves a line as it is; with
--clear-empty it removes the line's translation. units prints every unit with its source, translation
and state as JSON and writes nothing; export --no-record writes the file without marking it as the
last export (for editors).
```

| Subcommand | What it does |
| --- | --- |
| `add <locale>` | Add a language to translate into |
| `export` | Write the lines for translators |
| `import <file>` | Check and store a translated file |
| `status` | Count translated, stale and missing lines |
| `units` | Print every unit with its translation and state as JSON; writes nothing |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--locale <locale>` | The language (default: the only one besides the source) |
| `--format <format>` | export: csv, xliff (1.2) or xliff2 (default from --output, else csv) (csv\|xliff\|xliff2) |
| `-o, --output <file>` | export: the file to write (default translations/<locale>.csv) |
| `--only <which>` | export, units: every line (default), the untranslated and stale ones, or those and the changed ones (all\|missing\|changed) |
| `--check` | import: check the file and write nothing |
| `--clear-empty` | import: an empty translation removes the line's translation |
| `--no-record` | export: do not mark this as the last export (changed-since marks stay) |
| `--fail-under <percent>` | status: exit 1 when a language is less translated |

```bash
prismatix l10n add ja
prismatix l10n export --locale ja
prismatix l10n import translations/ja.csv
prismatix l10n status --json
```

See also: [ids](#prismatix-ids), [voice](#prismatix-voice).

### prismatix voice

Voice scripts per character and a check of the recordings.

Use it when lines are being recorded: what each actor reads, which file each line expects, what is missing.

```text
prismatix voice script [--locale <locale>] [--character <id>] [--format csv|html] [--output <file>]
prismatix voice check [--locale <locale>] [--all] [--json]
```

```text
A line plays the file named by its line ID: Content/Audio/Voice/<line ID>.ogg (.opus, .wav or .mp3), or a
language's own set in Content/Audio/Voice/<locale>/, which falls back to the first set line by line. script
lists each character's lines with the line before, `; voice:` notes written above a line, and the file to
record (html: a page to print). check reports lines of voiced characters without a recording, files that
belong to no line, a line with two files, and recordings that are silent, clip, start or end with long
silence or differ in sample rate (WAV in full; Ogg and Opus by their header).
```

| Subcommand | What it does |
| --- | --- |
| `script` | Write the voice script |
| `check` | Check the recordings against the lines |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--locale <locale>` | The language's voice set (default: the source language's) |
| `--character <id>` | script: one character's lines |
| `--format <format>` | script: csv (default) or html (csv\|html) |
| `-o, --output <file>` | script: the file to write (default translations/voice-script.csv) |
| `--narration` | script: narration too |
| `--all` | check: expect every speaking line recorded, and exit 1 when one is not |

```bash
prismatix voice script --format html
prismatix voice check --json
```

See also: [l10n](#prismatix-l10n).

### prismatix format

Lay out Story files: indent each choice option's lines under it.

```text
prismatix format [file-or-folder...] [--check]
```

```text
Indentation means nothing to Story; format writes it so the structure shows: the lines of an option's
body two spaces deeper than the option, everything else at its choice's depth. Only leading whitespace
changes: text, comments, blank lines and line endings stay, save identities and the compiled game do
not change, and the .pxids.json sidecars are not touched. Without files: every .pxstory of the project
in this folder (or --project). --check changes nothing and exits 1 when a file is not formatted.
```

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--check` | Change nothing; exit 1 when a file is not formatted |

```bash
prismatix format
prismatix format Story/main.pxstory --check
```

See also: [validate](#prismatix-validate).

### prismatix ui

Compile one TSX screen or component the way build does, for editors.

```text
prismatix ui compile <file.tsx> --json [--project <dir>] [--kind scene|component] [--no-typecheck | --typecheck-only]
```

```text
Prints {valid, path, kind, typescript, typeChecked, evaluated, document, documentIdentity, nodes: [{index, id,
name, span, identity}], diagnostics, dependencies}: the canonical UI document; how its id was derived
(documentIdentity {id, basis: uuid|id|stableId|key|name, authored {id, stableId, key}}: basis uuid is
an authored id kept, the others derive it); each node's JSX element span and how its id was derived;
the TypeScript version that checked it. --typecheck-only checks without running the screen;
--no-typecheck runs it without TypeScript's check (a build always does both).
```

| Subcommand | What it does |
| --- | --- |
| `compile <file>` | Compile a TSX file |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project (default: the nearest folder above the file with prismatix.json) |
| `--kind <kind>` | What the file defines (scene\|component) |
| `--no-typecheck` | Run the screen without TypeScript's type check (not with --typecheck-only) |
| `--typecheck-only` | Type-check the screen without running it |

### prismatix release

Validate, build, pack and verify a release in one step.

Use it when you ship a version: after packing it checks every archive and resource it wrote.

```text
prismatix release [project] [options]
```

```text
What you ship: a verified distribution in dist/<project id>, with the release recorded in
.prismatix-release/lineage.json. Saves of every earlier release of the game load in it.
Defaults for --output, --compression and --archive-shards come from prismatix.json distribution.
distribution.signing signs it (Windows Authenticode, macOS Developer ID and notarization); --no-sign skips that.
```

| Option | Description |
| --- | --- |
| `-o, --output <dir>` | Where to write the game |
| `--compression <level>` | Archive compression (default from prismatix.json distribution) (none\|fast\|balanced\|maximum; default balanced) |
| `--archive-shards <n>` | Split the game into this many PDX archives |
| `--encrypt` | Encrypt the PDX archives |
| `--publisher-key <file>` | Public overlay key (overlay-keygen) that later signed overlays must match |
| `--ignore-disk-space` | Pack even when the output drive looks too full |
| `--no-transcode` | Pack the original media, ignoring distribution.transcode |
| `--no-sign` | Skip distribution.signing and signing certificates in the environment (an unsigned test build) |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

```bash
prismatix release
prismatix release my-game -o "release/First Light"
```

See also: [pack](#prismatix-pack), [build](#prismatix-build), [create-overlay](#prismatix-create-overlay), [which command when](#which-command-when).

### prismatix licenses

List what the game ships under a licence and whether its Licenses screen shows it.

Use it when before you sell or share a game: fonts, extensions, art, codecs and the Licenses screen at a glance.

```text
prismatix licenses [--project <dir>] [--json]
```

```text
The engine's notices, starter art, the PrismatiX logo, fonts, extensions, licence assets, and every
movie and sound with its codecs, by the rules release applies. Coverage: shown (on the Licenses
screen), missing (release warns PXCLI1233/PXCLI1234), author (a codec such as H.264 or AAC may need
a patent licence: the game author's responsibility) or free. --json prints one
PrismatiXLicenceInventory object (docs/shipping.md, Licences and media formats).
```

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |

```bash
prismatix licenses --project my-game
prismatix licenses --project my-game --json   # the same as one JSON object, for tools
```

See also: [release](#prismatix-release).

### prismatix pack

Package a game for desktop platforms, Android or the web.

Use it when you need other platforms, a .zip to upload, Android, iOS or the web.

```text
prismatix pack [project] [--artifact <dir>] [--output <dir>]
prismatix pack [project] --artifact <dir> --check [--verify-media]
prismatix pack [project] --platform <platform|all>[,...] [--archive]
prismatix pack [project] --target android --android-player <arm64-v8a dir> [--debug]
prismatix pack [project] --target ios --ios-player <ios/shipped dir>
prismatix pack [project] --target web [--web-renderer webgl2|webgpu]
```

```text
Without --artifact, pack builds first. --platform packs for other desktop platforms too: it compiles
once, then writes <output>/<platform> (default dist/<platform>) for each; --platform may repeat.
Another platform's runtime comes from `prismatix add platform <platform>`. --archive also writes
<name>-<platform>.zip (.tar.gz for Linux) beside each folder; a macOS or Linux pack made on Windows
always gets one, since only the archive keeps the executable bit. macOS .apps are signed ad hoc
(codesign on a Mac, rcodesign elsewhere) or with PRISMATIX_MACOS_P12 by Developer ID.
distribution.signing signs your game: Windows with signtool or osslsigncode (any host) and the
certificate in PRISMATIX_WINDOWS_PFX, macOS with your codesign identity and notarytool on a Mac.
Secrets only ever come from the environment; --no-sign skips signing for a test build.
--target android writes an APK, plus an AAB when distribution.android.keystore is set; it needs
JAVA_HOME (JDK 17+), Gradle 8.9+ and an Android SDK with platform 35 (ANDROID_HOME). Experimental.
--target ios (experimental, on a Mac with Xcode) makes <name>.app from the prebuilt iOS Player
(--ios-player), and <name>.ipa for devices, signed with distribution.signing.ios when set.
--target web exports the WASM Player (webgl2 by default, or webgpu) with the project's
@prisx/prismatix-web-player (prismatix add web-player) unless --web-player names another. Experimental.

With distribution.transcode in prismatix.json, PNG is stored as WebP and Ogg/WAV as Opus or
Vorbis under the same paths; only new or changed media is encoded (cache: .prismatix/transcode-cache).
  "transcode": {"images": {"format": "webp", "quality": 90}, "audio": {"format": "opus", "bitrate": 96},
                "exclude": ["Assets/UI/**"]}   quality 1-100 or "lossless"; --no-transcode packs originals
```

| Option | Description |
| --- | --- |
| `-t, --target <target>` | What to build for (desktop\|android\|ios\|web; default desktop) |
| `--platform <list>` | Desktop platforms to pack for (win32-x64, win32-arm64, linux-x64, linux-arm64, darwin-x64, darwin-arm64, all) (repeatable; not with --target web\|android\|ios) |
| `--archive` | Also write a .zip (.tar.gz for Linux) of each platform folder (not with --target web\|android\|ios) |
| `--check` | Validate the artifact as packing would, without writing |
| `--verify-media` | With --check: also decode every image and sound (needs --check) |
| `-o, --output <dir>` | Where to write the game |
| `--artifact <dir>` | Pack this compiled artifact (from build --artifact-only) instead of compiling (not with --ui-registry) |
| `--compression <level>` | Archive compression (default from prismatix.json distribution) (none\|fast\|balanced\|maximum; default balanced) |
| `--archive-shards <n>` | Split the game into this many PDX archives |
| `--encrypt` | Encrypt the PDX archives |
| `--publisher-key <file>` | Public overlay key (overlay-keygen) that later signed overlays must match |
| `--ignore-disk-space` | Pack even when the output drive looks too full |
| `--no-transcode` | Pack the original media, ignoring distribution.transcode |
| `--no-sign` | Skip distribution.signing and signing certificates in the environment (an unsigned test build) |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |
| `--android-player <dir>` | Android: the prebuilt arm64-v8a Player (needs --target android) |
| `--gradle <file>` | Android: the Gradle executable (needs --target android) |
| `--android-sdk <dir>` | Android: the Android SDK (env ANDROID_HOME; needs --target android) |
| `--debug` | Android: a debug APK even when a release keystore is set (needs --target android) |
| `--ios-player <dir>` | iOS: the prebuilt Player (out/build/<preset>/ios/shipped) (needs --target ios) |
| `--web-player <dir>` | Web: a WASM Player folder to use (needs --target web) |
| `--web-renderer <renderer>` | Web: the renderer (webgl2\|webgpu; default webgl2; needs --target web) |
| `--web-package <dir>` | Web: export this desktop distribution instead of packing one (needs --target web) |
| `--ffmpeg <file>` | Web: ffmpeg for movie conversion (needs --target web) |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

<!-- doc-test: skip "prismatix pack --platform all --archive" — needs every other platform's runtime (prismatix add platform, from the npm registry) -->
<!-- doc-test: skip "prismatix pack -t web" — needs the Web Player, which prismatix add web-player downloads -->
```bash
prismatix pack --platform all --archive   # every desktop platform, zipped
prismatix pack --artifact .prismatix/artifact --check   # validate without writing a distribution
prismatix pack -t web   # browser version (docs/web-export.md)
```

See also: [build](#prismatix-build), [release](#prismatix-release), [add](#prismatix-add), [which command when](#which-command-when).

### prismatix publish

Build the web version to upload: checked and zipped for itch.io or any static host.

Use it when the game is ready for players and you will host it on the web (itch.io, GitHub Pages, any static host).

```text
prismatix publish web [--project <dir>] [--output <dir>] [--zip <file>] [--serve [--port <n>]] [--json]
prismatix publish web --from <web build> --serve [--no-headers]   try the exact folder you will upload
```

```text
web: builds the web version (as pack --target web, into dist/web), checks it for hosting and writes
dist/<game id>-web.zip with index.html at its root. It reports the size, what makes it heavy (fonts,
movies) with what to do, whether itch.io takes it as an HTML5 game (at most 1,000 files, 500 MB, no file
over 200 MB; PXCLI1825 names what is too big) and checks the licences and notices a web build must carry
(PXCLI1827 otherwise). The folder works as it is on itch.io (upload the .zip), GitHub Pages (it has
.nojekyll), Netlify and Cloudflare Pages (they read its _headers) or any static host: paths are
relative and the game needs no SharedArrayBuffer or special headers. --from checks and zips an existing
web build instead of building. --serve then serves the folder on http://127.0.0.1:<port>/ (8080, else a
free port when 8080 cannot be used; a --port that cannot be used fails, PXCLI1828) until stopped;
--no-headers serves it as GitHub Pages and itch.io do, without _headers.
Nothing goes online: you upload the .zip or the folder yourself; docs/publishing.md walks through
itch.io's settings and the other hosts.
--json: stdout is one result object; stderr has progress records: web-build (PXCLI1820), web-check
(PXCLI1821, sizes), web-zip (PXCLI1822, current/total bytes) and serve (PXCLI1823, url; requestedPort
and portProblem when another port was used).
```

| Subcommand | What it does |
| --- | --- |
| `web` | Build, check and zip the web version (--serve to try it) |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `-o, --output <dir>` | Where to write the game |
| `--artifact <dir>` | Pack this compiled artifact (from build --artifact-only) instead of compiling |
| `--compression <level>` | Archive compression (default from prismatix.json distribution) (none\|fast\|balanced\|maximum; default balanced) |
| `--archive-shards <n>` | Split the game into this many PDX archives |
| `--encrypt` | Encrypt the PDX archives |
| `--publisher-key <file>` | Public overlay key (overlay-keygen) that later signed overlays must match |
| `--ignore-disk-space` | Pack even when the output drive looks too full |
| `--no-transcode` | Pack the original media, ignoring distribution.transcode |
| `--no-sign` | Skip distribution.signing and signing certificates in the environment (an unsigned test build) |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |
| `--zip <file>` | web: where to write the .zip (default dist/<game id>-web.zip) (needs web; not with --no-zip) |
| `--no-zip` | web: do not write the .zip (needs web) |
| `--from <dir>` | An existing web build to check and zip instead of building one |
| `--serve` | web: serve the folder on 127.0.0.1 afterwards (needs web) |
| `--port <n>` | web --serve: the port (default 8080, else a free one; 0 any free one) (needs web; needs --serve) |
| `--no-headers` | web --serve: answer without _headers, as GitHub Pages and itch.io do (needs web; needs --serve) |
| `--web-player <dir>` | A WASM Player folder to use |
| `--web-renderer <renderer>` | The web renderer (webgl2\|webgpu; default webgl2) |
| `--web-package <dir>` | Export this desktop distribution instead of packing one |
| `--ffmpeg <file>` | ffmpeg for movie conversion |

Developer options:

| Option | Description |
| --- | --- |
| `--ui-registry <file>` | PrismatiXUiTypeRegistry.json to check screens against |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

<!-- doc-test: skip "prismatix publish web" — needs the Web Player, which prismatix add web-player downloads -->
<!-- doc-test: skip "prismatix publish web --from dist/web --serve" — serves until stopped -->
```bash
prismatix publish web   # the web version and its .zip, checked for itch.io
prismatix publish web --from dist/web --serve   # play the exact folder you will upload
```

See also: [pack](#prismatix-pack), [add](#prismatix-add), [which command when](#which-command-when).

### prismatix verify-package

Verify every archive and resource hash of a distribution.

```text
prismatix verify-package <distribution>
```

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

### prismatix plan-patch

Compare two distributions and report what a patch would carry.

```text
prismatix plan-patch --base <old> --target <new> [--verify-contents]
```

| Option | Description |
| --- | --- |
| `--base <dir>` | The shipped distribution |
| `--target <dir>` | The new distribution |
| `--verify-contents` | Verify both distributions' archives first |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

### prismatix create-overlay

Create an update.pdx or an optional pack for an installed distribution.

```text
prismatix create-overlay --base <released distribution> --artifact <artifact> --output <update.pdx> [--signing-key <key>]
prismatix create-overlay --base <released distribution> --target <distribution> --output <update.pdx>
prismatix create-overlay --base <released distribution> --artifact <artifact> --check
prismatix create-overlay --base <released distribution> --artifact <artifact> --optional-id <id> [--update <update.pdx>] --output <id>.pdx
```

```text
An update is cumulative: build it against the released base every time; players install it as
Package/updates/update.pdx, replacing the previous one. An optional pack (--optional-id) is built
against the base, or against an update with --update. A game packed with --publisher-key needs
--signing-key; otherwise signing is optional. --check verifies and counts the changes without writing a PDX.
```

| Option | Description |
| --- | --- |
| `--base <dir>` | The released distribution players installed |
| `--target <dir>` | A newer distribution to diff against |
| `--artifact <dir>` | A newer compiled artifact (no target distribution needed) |
| `--update <update.pdx>` | With --optional-id: the update the pack sits on |
| `-o, --output <update.pdx>` | Where to write the overlay |
| `--signing-key <file>` | Private overlay key (overlay-keygen) |
| `--optional-id <id>` | Make this an optional pack with this id |
| `--check` | With --artifact: count the changes without writing |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

### prismatix verify-overlay

Verify an overlay against its base distribution.

```text
prismatix verify-overlay --base <distribution> --patch <overlay.pdx> [--update <update.pdx>] [--require-signature]
```

```text
Checks what the Player checks: the exact base, every changed resource, and a signature when the game
pins a publisher key. --update verifies an optional pack built on that update.
```

| Option | Description |
| --- | --- |
| `--base <dir>` | The installed distribution |
| `--patch <overlay.pdx>` | The overlay |
| `--update <update.pdx>` | The update an optional pack sits on |
| `--require-signature` | Fail on an unsigned overlay even when the game pins no key |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

### prismatix overlay-keygen

Create an overlay signing key pair.

```text
prismatix overlay-keygen --private <file> --public <file>
```

| Option | Description |
| --- | --- |
| `--private <file>` | Where to write the private key (keep it secret) |
| `--public <file>` | Where to write the public key (for --publisher-key) |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |

### prismatix extension

Create, build, pack, share and install runtime extensions.

```text
prismatix extension create <id> [--lang ts|js] [--side game|studio|both] [--command <id,...>] [--action <id,...>]
prismatix extension add-command <extension> <id> [--await] [--project <dir>]
prismatix extension add-action <extension> <id> [--project <dir>]
prismatix extension types [extension] [--project <dir>]
prismatix extension build [extension] [--project <dir>]
prismatix extension list [--project <dir>]
```

```text

create writes <dir>/<id>.pxextension and its entry script (default dir Content/Extensions/<id>) and
registers the manifest in the project's `extensions`; it never overwrites a file. TypeScript (the
default) also writes tsconfig.json and prismatix-extension.d.ts, which types each handler's arguments
from the manifest. Builds bundle main.ts with its imports ("@prisx/prismatix-runtime", relative files,
pure-JavaScript npm packages) into main.js and report TypeScript errors as PXCLIEXT2001 warnings.
A command or Action id without a dot gets the extension's namespace (`--command greet` in `my-fx`
declares myFx.greet). <extension> is an extension id or its manifest path. add-command/add-action
declare one more id and append a handler stub to the entry; types rewrites prismatix-extension.d.ts
after a hand edit of the manifest. --json prints {created, updated, manifest, entry, extension}.
--side studio creates a Studio-only extension and --side both adds a Studio side (a module PrismatiX Studio
loads in a sandboxed frame; docs/studio-extensions.md). build bundles each Studio side's TypeScript source
into its studio.entry; games never include it.
--template starts from a TypeScript extension made for one purpose, which plays as created: command (a Story
command whose value the Story stores), screen (a screen of its own that asks the player), hud (an always-on HUD
element in the hud.corner slot), effect (a Stage effect: .pxeffect and HLSL), text-tag (a tag that moves each
glyph) or native (a C library behind a named service, with PxPluginAbi.h and a CMakeLists.txt that builds it
into native/<platform>/; --native is short for it). Its labels and words come in zh-TW, zh-CN, ja and en.

Sharing (docs/extensions-sharing.md):

pack writes dist/extensions/<owner>-<name>-<version>.pxext from the extension's folder and its pxext.json
(--owner creates pxext.json). add checks the package's SHA-256, form and engine range, shows what it may
do and installs it into Extensions/<owner>/<name>/, registered and recorded in prismatix-extensions.lock;
nothing in a package runs at install time. The registry is --registry, PRISMATIX_EXTENSION_REGISTRY or
the project's settings["extensions.registry"], else https://illyasviel.dev ("none" turns registries off).
An extension with native libraries (docs/native-extensions.md) installs only with --allow-native, which
accepts code that runs outside the sandbox; --platform picks the native packs to fetch (this computer's
by default; or win32-x64, win32-arm64, linux-x64, linux-arm64, darwin-x64, darwin-arm64, android-arm64
(an Android build), all). pack signs its libraries with --signing-key or PRISMATIX_EXTENSION_SIGNING_KEY.
```

| Subcommand | What it does |
| --- | --- |
| `create <id>` | Create an extension |
| `add-command <extension> <id>` | Declare one more Story command |
| `add-action <extension> <id>` | Declare one more UI Action |
| `types [extension]` | Rewrite prismatix-extension.d.ts |
| `build [extension]` | Bundle Studio sides |
| `list` | List the project's extensions |
| `data [extension]` | List the data files extensions read; --init writes missing ones |
| `pack [extension]` | Pack an extension as a .pxext |
| `add <source>` | Install a shared extension |
| `remove <id>` | Remove an installed extension |
| `update [id]` | Update installed extensions |
| `outdated` | List extensions with newer versions |
| `verify` | Verify installed extensions against the lock |
| `inspect <source>` | Show what a package contains and may do |
| `search [query]` | Search the registry |
| `info <id>` | Show a registry package |
| `publish [file]` | Publish a package to the registry |
| `yank <id@version>` | Yank a published version |
| `registry [url]` | Show or set the project's registry |
| `keygen <key.pem>` | Create a key that signs native libraries |

| Option | Description |
| --- | --- |
| `-p, --project <dir>` | The project folder (default: the current folder) |
| `--lang <ts\|js>` | create: TypeScript (default) or JavaScript (ts\|js) |
| `--side <side>` | create: game, studio or both (game\|studio\|both) |
| `--command <id,...>` | create: Story commands to declare |
| `--action <id,...>` | create: UI Actions to declare |
| `--template <purpose>` | create: start from a template made for one purpose (command\|screen\|hud\|effect\|text-tag\|native) |
| `--native` | create: same as --template native (a C library, layer 2) |
| `--dir <folder>` | create: folder (default Content/Extensions/<id>) |
| `--no-register` | create: do not add it to the project's extensions |
| `--await` | add-command: the command waits for its handler |
| `--init` | data: write each missing data file from its declared default |
| `--owner <owner>` | pack, publish: the package owner |
| `-o, --output <dir>` | pack: where to write the .pxext |
| `--include-source` | pack: include TypeScript sources |
| `--signing-key <key.pem>` | pack: key that signs native libraries (env PRISMATIX_EXTENSION_SIGNING_KEY) |
| `--registry <url>` | The extension registry (env PRISMATIX_EXTENSION_REGISTRY) |
| `--sha256 <hex>` | add: the expected package hash |
| `-y, --yes` | add, update: install without asking |
| `--allow-native` | add, update: accept native libraries (run outside the sandbox) |
| `--platform <list>` | add, update, inspect, search: native platforms |
| `--to <range>` | update: the version range to move to |
| `--reinstall` | update: reinstall the locked version |
| `--capability <name>` | search: only packages with this capability |
| `--page <n>` | search: result page |
| `--undo` | yank: restore the version |
| `--reason <text>` | yank: why |

<!-- doc-test: skip "prismatix extension add owner/name" — owner/name stands for a published package -->
```bash
prismatix extension create my-fx --command greet
prismatix extension create my-hud --template hud   # a HUD element in the hud.corner slot
prismatix extension add owner/name   # install a shared extension
prismatix extension pack my-fx --owner me
```

See also: [validate](#prismatix-validate).

### prismatix augment

Add declared files to a built artifact without editing ownership by hand.

```text
prismatix augment [project] --artifact <dir> --manifest <augmentation.json>
```

| Option | Description |
| --- | --- |
| `--artifact <dir>` | The compiled artifact to add to |
| `--manifest <file>` | The augmentation manifest |

### prismatix inspect-save

Decode a player's save file for support.

```text
prismatix inspect-save <save> [--package <distribution folder | its Package folder | Package/manifest.json>]
```

| Option | Description |
| --- | --- |
| `--package <dir>` | The distribution the save belongs to |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |

### prismatix inspect-audio

Show the loop points the Player uses for a music or ambience file.

```text
prismatix inspect-audio <file> [--loop-start <time>] [--loop-end <time>] [--json]
```

```text
Reads LOOPSTART with LOOPEND or LOOPLENGTH comments (Ogg Vorbis, Opus, FLAC) and a WAV's
first forward smpl loop as the Player does; --loop-start and --loop-end are a Story line's
loop-start= and loop-end=. --json: format, sampleRate, frames, tags, smpl, start, end (null:
the end of the file), from and carriesLoopPoints.
```

| Option | Description |
| --- | --- |
| `--loop-start <time>` | A Story line's loop-start= (12.5s, 800ms or samples) |
| `--loop-end <time>` | A Story line's loop-end= |

<!-- doc-test: skip "prismatix inspect-audio Assets/Music/theme.ogg" — needs a music file -->
```bash
prismatix inspect-audio Assets/Music/theme.ogg
```

### prismatix doctor

Check Node, the native runtime, disk, paths and the project; for bug reports.

```text
prismatix doctor [project] [--json] [--offline]
```

```text
Each check reports ok, warn or fail with a fix. --json prints one JSON object to attach to a bug
report. The exit code is 1 when a check fails.
```

| Option | Description |
| --- | --- |
| `--offline` | Skip the network checks |
| `--no-validate` | Skip the project validation |
| `--player <file>` | Player executable to pack (PrismatiXPlayerQA for `prismatix test`) (env PRISMATIX_PLAYER) |

Developer options:

| Option | Description |
| --- | --- |
| `--runtime <dir>` | Engine build or install folder to take the Player, Packager and PreviewHost from (env PRISMATIX_RUNTIME_DIR) |
| `--packager <file>` | PrismatiXPackager executable to use (env PRISMATIX_PACKAGER) |
| `--preview-host <file>` | PrismatiXPreviewHost executable to use (env PRISMATIX_PREVIEW_HOST) |

```bash
prismatix doctor
prismatix doctor my-game --json > doctor.json   # for a bug report
```

### prismatix completion

Print a shell completion script.

```text
prismatix completion <bash|zsh|fish|powershell>
```

```text
bash:        prismatix completion bash > ~/.local/share/bash-completion/completions/prismatix
zsh:         prismatix completion zsh > "${fpath[1]}/_prismatix"
fish:        prismatix completion fish > ~/.config/fish/completions/prismatix.fish
PowerShell:  prismatix completion powershell | Out-String | Invoke-Expression   (add it to $PROFILE)
```

| Subcommand | What it does |
| --- | --- |
| `bash` | bash completion script |
| `zsh` | zsh completion script |
| `fish` | fish completion script |
| `powershell` | powershell completion script |

### prismatix version

Show the CLI version and the engine and runtime versions it finds.

```text
prismatix version [--json]
prismatix --version
prismatix -v
```

### prismatix help

Show help for a command, or which command to use when.

```text
prismatix help [command]
prismatix help workflows
```
