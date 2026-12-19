# Shipping reference

Building, releasing and maintaining a game: distributions, keeping players'
saves working, updates and optional packs, user data, automated play tests,
importing an existing game, and the Android build.

- [Building a distribution](#building-a-distribution)
- [Packing for other platforms](#packing-for-other-platforms)
- [Signing your game](#signing-your-game)
- [Keeping players' saves](#keeping-players-saves)
- [Comparing distributions](#comparing-distributions)
- [Updates and optional packs](#updates-and-optional-packs)
- [Save migration anchors](#save-migration-anchors)
- [Augmenting a published artifact](#augmenting-a-published-artifact)
- [Packaged Player user data](#packaged-player-user-data)
- [Crash reports](#crash-reports)
- [Testing with journeys](#testing-with-journeys)
- [Tool versions and engine checkouts](#tool-versions-and-engine-checkouts)
- [Importing stories from other formats](#importing-stories-from-other-formats)
- [Resolving assets while importing Story](#resolving-assets-while-importing-story)
- [Android (experimental)](#android-experimental)
- [iOS (experimental)](#ios-experimental)
- [Verifying a runtime bundle release](#verifying-a-runtime-bundle-release)
- [Web export](web-export.md)
- [Publishing your game](publishing.md) (itch.io, static hosts)

## Building a distribution

```bash
prismatix dev my-game
prismatix validate my-game
prismatix build my-game
prismatix build my-game --output "release/First Light"
```

`build` creates a desktop distribution with Player, game content and redistributable dependencies in `my-game/dist/<project-id>/`. Players need neither Node.js nor the SDK. `--output` changes only the location. `--artifact-only` writes just the compiled game, for a later `pack`:

```bash
prismatix build my-game --artifact-only --output my-game/.prismatix/artifact
```

For a release candidate, `release` validates, builds, packs and verifies every
archive in one step, then reminds you to commit `.prismatix-release/lineage.json`
so later releases keep loading players' saves. Put the settings every build of
the project should use in `prismatix.json` instead of repeating flags:

```json
"distribution": {"executableName": "first-light", "icon": "Assets/icon.png",
  "output": "release/First Light", "compression": "fast", "archiveShards": 4}
```

```bash
prismatix release my-game
```

Command-line options still win over these defaults. `"linkMedia": true`
hard-links the project's media into the build artifact instead of copying it
when both are on the same volume, so a multi-GiB game is not stored twice
(the artifact then shares those files with the project).

`"transcode"` makes distributions smaller: `build` and `pack` (not `dev`)
store PNG as WebP and Ogg Vorbis/WAV as Opus or Vorbis under the same paths,
which the Player recognises by content, so Story, UI and saves are unchanged.
Alpha is kept exactly; a file that would grow or fails to decode ships as
authored. Encodings are cached in `.prismatix/transcode-cache`, so only new or
edited media is encoded again, and `--no-transcode` packs the originals:

```json
"transcode": {"images": {"format": "webp", "quality": 90},
  "audio": {"format": "opus", "bitrate": 64},
  "exclude": ["Assets/Music/**"]}
```

`quality` is 1-100 or `"lossless"`, `effort` (0-6, default 4) trades encode
time for size, Opus `bitrate` is in kbit/s (default 96), and Vorbis takes
`quality` from -1 to 10 instead.

For media selected by a dynamic runtime path rather than a static Story/UI
reference, add `"resourceIncludes": ["Assets/MyFamily", "Assets/Audio/confirm.ogg"]`
to `prismatix.json`. Directories are expanded during validate/build; the files
are packaged as owned dependencies, while this author-only field is omitted
from the runtime project document. Missing or empty roots fail validation.
An extension command whose `resource` parameter has `"resourceBundle":
"directory"` (Live2D's `live2d.show model=...`) ships the folder of the file
Story names by itself, with no `resourceIncludes` entry
([studio-extensions.md](studio-extensions.md#files-a-resource-brings-along)).

### Executable name, icon and version information

`prismatix pack` names and brands the game's executable after `distribution`,
which is read only when packaging and never shipped as content:

```json
"distribution": {
  "executableName": "Hikari",
  "icon": "Assets/Branding/icon.png",
  "productName": "光之軌跡",
  "companyName": "Hikari Works",
  "copyright": "© 2026 Hikari Works",
  "version": "1.2.0"
}
```

- `executableName` replaces `PrismatiXPlayer`; the platform extension is kept
  (`Hikari.exe` on Windows).
- `icon` is a square PNG (at least 256x256; 1024x1024 for the sharpest macOS
  icon) or a Windows `.ico`. From a PNG, `pack` makes a Windows icon with 16,
  24, 32, 48, 64, 128 and 256 px frames, a macOS `.icns` and the Linux icon
  theme sizes. A PNG that is not square is centered on a transparent square,
  and `pack` warns when it is not square or smaller than 256 px. An `.ico` is
  used on Windows as authored; macOS and Linux use its largest frame.
- `productName` (default: the project name), `companyName`, `copyright` and
  `version` (default: the project's `version`) become the executable's
  version information, which Explorer shows in **Properties → Details** and
  Task Manager shows as the process description, and the macOS `Info.plist`.
  `version` may carry a pre-release suffix (`1.2.0-beta.1`): it is shown as
  written, and the numeric part (`1.2.0.0`) is the Windows file version and
  the macOS bundle version.

Every value is limited to 256 bytes on one line. Changing any of them, or the
icon file, rebuilds the package.

### Distribution layout

On Windows a distribution keeps only the executable at the top of its folder
and moves the runtime DLLs, notices and game data (`Content.pdx`, `Package/`)
into an engine folder, `Engine` unless `engineFolder` names another. This is
the default, `"layout": "bundled"`:

```text
Hikari.exe
Engine/
  Engine.manifest   SDL3.dll  avcodec-62.dll  ...
  Content.pdx  Package/  Notices/
```

`"layout": "flat"` keeps everything beside the executable instead, as a single
folder of files:

```json
"distribution": {"executableName": "Hikari", "layout": "flat"}
```

The engine folder is a Windows *private side-by-side assembly*:
`Engine.manifest` lists the DLLs, and the executable's application manifest
depends on an assembly of that name, so the Windows loader itself resolves
every DLL (the executable's imports, the DLLs' imports of each other, and
libraries loaded by name at run time) from that folder before the game's code
runs. It is still a single game process, so the taskbar, window icon, exit
code, command-line arguments and overlays such as Steam's behave exactly as in
the flat layout. The executable records the folder name, finds its game data
there and uses the same per-user save and log folders. `engineFolder` takes
1 to 64 letters, digits, `.`, `_` and `-` (it is also the assembly name) and
cannot be `Package`, `Save`, `Updates` or `Notices`. Rename the folder only by
repacking: the name is written into the executable. Besides the executable,
the top level holds only the CLI's `.prismatix-output.json` ownership marker,
which lets later packs replace the folder safely.

Every folder the CLI writes (an artifact, a distribution, a Web export) is
built complete in a temporary folder beside it and renamed into place. A
folder that already carries the marker is replaced whole, without hashing its
files again, so anything edited or added inside it is discarded; a non-empty
folder without the marker is never replaced. Keep your own files elsewhere.

macOS and Linux have their own conventions and ignore `layout`:

- **macOS** packs a `<executableName>.app` bundle (the product name when
  there is no `executableName`): `Contents/MacOS/<executable>`,
  `Contents/Resources/` with the game data and `<executable>.icns`,
  `Contents/Frameworks/` for any runtime `.dylib`, and an `Info.plist` with
  `CFBundleName`, `CFBundleIdentifier`, `CFBundleShortVersionString`,
  `CFBundleVersion`, `CFBundleIconFile`, `LSMinimumSystemVersion` (the
  Player's deployment target) and `NSHighResolutionCapable`. The identifier
  comes from `distribution.macos.bundleIdentifier`, by default
  `com.example.<project id>` (an id that already contains a dot is used as
  is). Set your own reverse-DNS identifier before releasing: macOS keeps
  per-app permissions and preferences under it.

  ```json
  "distribution": {"executableName": "Hikari", "macos": {"bundleIdentifier": "jp.hikari-works.hikari"}}
  ```

  When `pack` runs on a Mac it relinks bundled libraries through
  `@rpath` (`install_name_tool`) and signs the bundle ad hoc
  (`codesign --sign -`), which Apple Silicon requires before anything runs;
  on Windows and Linux it signs with rcodesign when that is installed.
  An ad-hoc signature is enough for your own testing, not for players:
  Gatekeeper blocks downloaded apps that are not signed with a Developer ID
  and notarized. `pack` does both on any computer when it is given your
  certificate and API key
  ([Signing macOS apps from any computer](#signing-macos-apps-from-any-computer));
  on a Mac you can also do it yourself after `pack`, with your Apple
  Developer account:

  <!-- doc-test: skip — signs and notarizes on macOS with an Apple Developer ID (codesign, ditto, xcrun) -->
  ```sh
  codesign --force --deep --options runtime --timestamp \
    --sign "Developer ID Application: Your Name (TEAMID)" "dist/Hikari/Hikari.app"
  ditto -c -k --keepParent "dist/Hikari/Hikari.app" Hikari.zip
  xcrun notarytool submit Hikari.zip --keychain-profile "notary" --wait
  xcrun stapler staple "dist/Hikari/Hikari.app"
  ```

  Re-sign and re-notarize after every repack.
- **Linux** keeps the executable (mode 755) and game data at the top, moves
  shared libraries into `lib/` (the Player searches `$ORIGIN/lib`), and adds
  `<executable>.desktop` and `icons/hicolor/<size>/apps/<executable>.png`
  (16 to 256 px). The `.desktop` entry uses the executable and icon theme
  names, so it works once an installer, a launcher or the player puts the
  executable on `PATH` and the `icons` tree under `~/.local/share/icons` or
  `/usr/share/icons`; the game itself runs from any folder without them.

### Deep folders on Windows

The Player, PreviewHost and Packager are long-path aware: a project whose
files lie more than 260 characters deep is checked, previewed, played and
packed, and an installed game reads data files past 260 characters. Windows
honours this only while `LongPathsEnabled` is on (Group Policy *Enable Win32
long paths*, or `LongPathsEnabled` = 1 under
`HKLM\SYSTEM\CurrentControlSet\Control\FileSystem`); `prismatix doctor`
reports it. Without it every path stays limited to 260 characters.

Windows never starts a program from deeper than that, whatever the setting.
Play and Preview start the Player and PreviewHost up to about 60 characters
inside the project folder (`.prismatix/run`, `.prismatix/dev/<revision>`), so
keep the project folder itself under about 200 characters. A game in the
default layout starts from a folder of up to 226 characters (the loader looks
for `Engine/Engine.manifest` under language folders, so it needs more room
than the executable's own path); a deeper installation fails to start with
`STATUS_NAME_TOO_LONG` (0xC0000106).

`run --dev` and the packages that the Android and Web exports convert always
use the plain flat layout. Tools that take a distribution folder
(`verify-package`, `plan-patch`, `create-overlay`, `inspect-save --package`,
`pack --target web --web-package`) find the game data in any of these
layouts.

### Console output on Windows

The shipped Windows Player is a GUI program: double-clicking a game opens only
its window, never a console. Diagnostics always go to the log file in the
per-user data folder ([Packaged Player user data](#packaged-player-user-data)).
Started from a terminal (Command Prompt, PowerShell, Windows Terminal), the
Player attaches to that console and prints its log there too; the prompt
returns at once because Windows does not wait for GUI programs, so use
`start /wait Hikari.exe` in Command Prompt or
`Start-Process -Wait .\Hikari.exe` in PowerShell to wait for it. Pass
`--console` to open a console window of its own when there is no terminal, for
example from a shortcut:

```text
Hikari.exe --console
```

Output that is redirected to a file or pipe (scripts, CI, the CLI) is written
there unchanged. `PrismatiXPlayerQA`, the Packager and PreviewHost stay
console programs.

### Packing an artifact you already built

To distribute an artifact that has already been built, pass it to `pack`,
`build`, or `run` with `--artifact`. This skips author-source compilation and
the intermediate artifact copy; the native Packager still checks every input's
size and SHA-256 before accepting it. The artifact must be an intact CLI-owned
build directory with its `.prismatix-output.json` marker. Changes to Story or
UI source are **not** included until you build or otherwise update the artifact.

```bash
prismatix pack my-game --artifact my-game/.prismatix/artifact
```

If a post-build tool must add or replace artifact files, use
[`augment`](#augmenting-a-published-artifact) before `pack --artifact`;
ordinary media should instead be declared with `resourceIncludes`.

### Checks before packing

Before starting native packaging, the CLI checks free space on the output
volume against the artifact's indexed input sizes. With `--compression none`,
it stops early if the inputs already exceed the available space. Compressed
packages only get an advisory warning because the final archive size cannot
be known in advance. The check includes a small allowance for the Player and
archive metadata, but is an estimate, not a guarantee of a successful pack.
Use `--output` to select a volume with more space; `--ignore-disk-space` skips
this preflight if you have independently verified the package will fit.

Use `prismatix pack <project> --artifact <artifact> --check` to run that
native request and Story/UI/resource-contract preflight without writing a
distribution. Without `--artifact`, the CLI compiles a temporary artifact
first. The command reports a distinct `validated` result, never `packed`.
Media fingerprints intentionally deferred by normal Packager are also
deferred by `--check`; a successful preflight is not a verified PDX or a
guarantee that all media bytes will remain unchanged during packaging.
Add `--verify-media` to `pack --check` when you want SHA-256 verification of
every current artifact input without producing PDX. The `validated` event
reports `deferredMediaCount` (zero in this mode). Even full-input preflight
does not replace `verify-package` for a completed distribution.

### Playing without packing

`run --dev` (an editor's Play button) and `run --at` do not pack the game.
The build compiles into `<project>/.prismatix/run-artifact` as usual; the
Packager then writes a *loose* development package (request
`looseContent: true`) into `.prismatix/run`: the Player, its libraries and
`Package/manifest.json` with `"looseContent": true` and no archives. It
checks the request and that every input exists, but does not validate the
Story, UI, locales or characters again (the CLI compiled and checked them
moments before) and writes no PDX. Shaders it compiles go to the package's
own `Content/` folder.

The CLI starts the Player with
`PRISMATIX_CONTENT_FALLBACK=<run-artifact>;<project folder>` (`:` between
them outside Windows): the Player reads the compiled game from the artifact
and every picture, sound, video and font from the project folder in place,
so editing one needs no rebuild. A loose package started any other way stops
with `PXPLAYER5032`. Directory lookups resolve a plain file below plain
directories without canonicalizing the whole path; a link or junction still
gets the full check, so nothing inside a mount can reach outside it.

The Player lists each of those folders' directories once
(`io::ListedFileSource`) instead of asking the file system about every
resource reference, so a large game boots and loads its Runtime IR about as
fast as from archives. A file added while the game runs is seen on the next
run.

The artifact is the CLI's own: a development run updates it in place
(`updateOwnedDirectoryInPlace`), writing only the files whose content changed
(a resource whose source is no newer than its copy, with the same size,
counts as unchanged) and rewriting the ownership marker last. The loose
package is kept while the request, the tools and the few inputs its manifest
reads (the project document, route scenes and effects) are the same, so a
Story edit does not run the Packager at all.

Each development build also records what it read: every file (size and
modification time), the directories it listed or looked into, and the paths it
found absent (`.prismatix/.run-artifact.inputs.json`). When none of them has
changed, the next `run --dev` skips the build and starts the game from the
existing artifact. `run --dev --prepare` builds without starting the game;
the Studio runs it in the background a moment after an edit is saved, once
the project has been played, so pressing Play usually has nothing to build.

A development pack checks its tools (the Player, the Packager and their
libraries) by file identity (volume, file id, size and modification time),
remembered in `.prismatix/.prismatix-tool-fingerprints.json`, so an unchanged
Play no longer reads tens of MiB of executables on every start.

### Keeping the game open between Plays

A Player that `run --dev` starts opens a *development session*: a loopback
channel (127.0.0.1, a port the system picks) through which a later run
reloads that game in its own process instead of starting another Player. The
window, graphics device, shaders and audio device stay; the Player reads its
package again and builds the game anew around them, then opens it at the
Story position (about 70 ms, where a new Player takes one to several seconds
to create its window and device). The session is never on in a shipped game:
the Player opens it only for a development package (`looseContent`), only
when `PRISMATIX_DEV_SESSION` names its port file and
`PRISMATIX_DEV_SESSION_TOKEN` holds a secret of 32 to 256 URL-safe characters,
which it then removes from its environment. Every request must carry the
secret; one without it is refused and its connection closed, and a line that
is not a JSON object (an HTTP request a web page sent to the port) closes the
connection unanswered. The CLI makes a random secret per launch and records
the session in `.prismatix/play-session.json` (owner-only on POSIX) while the
run that started the game lasts.

- `run --dev --reuse [--at <position>]` reloads the open game with what it
  built. It starts a new Player when none is open, or when the change needs
  one: a rebuilt Player or Packager, another resolution, graphics tier or set
  of effects, native extensions, or a project document change that the loose
  package must be rebuilt for (`PXPLAYER5043`).
- `--reuse-only` does only the reload and exits with 3 when it cannot
  (`run.reuse` `unavailable`, `PXCLI1318`); with no game open it does that at
  once, without building or touching `.prismatix/run`. An editor runs it in
  its warm CLI process and starts a new game itself then. Exit 1 is a failure: the build failed, and an open game
  stays as it was.
- A run that is ended while it packs (an editor's Stop terminates it on
  Windows) leaves its output lock and staging folders in `.prismatix`. The
  lock names its owner; the next run takes it over once that process has
  ended (or after two minutes without word from it) and removes the staging.
- `--keep-open`: closing the window hides the game (the run reports
  `run.player` `hidden`) until the next reload shows it again. It still quits
  when the run that started it ends.
- `--prepare` leaves an open game's package alone (`PXCLI1319` when the
  package needs rebuilding: the next Play starts a new Player).

`run.at` and `run.reuse` carry the Player's `timeline`: milliseconds since the
process started (or since the reload was asked for) at each step up to the
first frame at the position, so an editor can show where the time went.

On a 46,000-file port (352 scenes), a Play after a Story edit went from 40 s
(a 222 MB package validated and archived each time) to about 12 s when built
on demand, and about 1.3 s of building once the Studio has prepared it.

`run --at <position>` plays the same pack and opens the game right at a
Story line. The CLI starts the Player with `PRISMATIX_START_AT=<request>`
and, while it boots, writes the request: the target operation and the
starts to try, each an operation and the options to choose on the way. The
Player skips its splashes and title and replays the story to the target at
once, with nothing drawn: backgrounds, characters and tweens land in their
final state, voices and one-shot sounds are not played, a `[video]` is passed
and an awaitable extension command is cancelled as Skip does. The first
start tried is the story's own, so variables and the stage are what playing
there produces; the last is the first line of the target's scene, for a
scene the story reaches only from a screen (a chapter menu). When none
reaches the line, the scene plays from its first line and the CLI warns
(`PXCLI1315`). The Player writes the outcome to the file the request names,
and the CLI reports it (`PXCLI1310`).
`--pack-media` packs everything into archives instead. A loose package is
not a distribution and does not run on its own: `pack` and distribution
`build` always pack and validate every resource.

### Large games

For large games, `pack`, `run`, and distribution `build` accept
`--archive-shards N` (1–64). The default `1` keeps `Content.pdx`; larger
values assign each resource to a stable URI-hash shard and emit
`Content-00.pdx`, `Content-01.pdx`, etc. The manifest lists only nonempty
shards, and Player mounts all listed files. Each compressed shard has its own
`Package/entry-cache-XX.json`. Keeping the same shard count preserves a
resource's shard when other resources are added; changing the count
repartitions the package and its cache. In an unencrypted package, unchanged
shards can be reused without rewriting their PDX. Encrypted packages also
reuse shards when the entire content identity is unchanged, but changing any
content rotates the current package-derived archive key and rebuilds all
encrypted shards. This is
split packaging, not update delivery; updates are
[overlays](#updates-and-optional-packs) in `Package/updates`.

### Runtime IR format

`build` compiles Story into `Runtime/main.pxir` (the Runtime IR the Player
runs) and `Runtime/main.pxmap` (its source map back to Story lines), plus one
pair per locale under `Runtime/Locales/<locale>/`. Both are written in their
binary form, format revision 2: several times smaller than the JSON form
(revision 1) and faster to load. On a 300-scene, 110k-operation story the IR
is 3.0 MiB instead of 34.6 MiB and the source map 2.7 MiB instead of 25.1 MiB;
the Player reaches the story's first frame in a quarter of the time (249 ms
instead of 979 ms) with a third less peak memory (114 MiB instead of 181
MiB): it compiles the program straight from views of the file's bytes. The
source map it reads for its first diagnostic parses in 66 ms instead of
448 ms.

The JSON documents (`format` `PrismatiXRuntimeIR` / `PrismatiXSourceMap`,
`schemaRevision` 1, `Contracts/runtime-ir.schema.json` and
`source-map.schema.json`) stay the model and the debug and interchange form.
The binary form encodes exactly the same document:

```ts
import {decodeRuntimeIr, decodeSourceMap, encodeRuntimeIr} from "@prisx/prismatix-authoring-sdk";
import {readFileSync, writeFileSync} from "node:fs";

// Binary or JSON alike; throws RuntimeBinaryError (PXSDKIR10xx) if corrupt.
const ir = decodeRuntimeIr(readFileSync(".prismatix/build/Runtime/main.pxir"));
writeFileSync("main.json", JSON.stringify(ir, null, 2));     // to read or diff
writeFileSync("main.pxir", encodeRuntimeIr(ir));             // and back
```

`compileProject` returns the binary files in `artifact.binaryFiles` (text
files stay in `artifact.files`) and the documents in `artifact.runtimeIr`,
`artifact.sourceMap` and `artifact.localeArtifacts`.

Readers: the Player, the Packager, the native Preview and the WASM Preview
(including `px_preview_stage_runtime_ir`) read both revisions, telling them
apart by the first byte. A revision they do not know is refused by number:
`PXSDKIR1003 Unsupported Runtime IR format revision 3; this runtime reads
revision 1 (JSON) and revision 2 (binary)` (`PXSDKMAP1103` for a source map).
A JSON document with another `schemaRevision` is refused the same way. A
Player from before revision 2 cannot read a binary file (it reports
`PXSDKIR1001`); games ship with their own Player, and a content-only overlay
must match the Player of the distribution it patches, so this only matters
when copying a new artifact onto an old Player by hand.

The binary layout (all integers little-endian; `varint` is unsigned LEB128):

| Part | Bytes |
| --- | --- |
| Signature | `89 50 58 49 52 0D 0A 1A` (`\x89PXIR\r\n\x1a`; a source map: `89 50 58 4D 50 0D 0A 1A`, `\x89PXMP\r\n\x1a`) |
| Format revision | u32, `2` |
| Flags | u32. Runtime IR: `0`. Source map: bit 0 (`1`) when mappings carry macro frames, else `0`. Any other bit is refused (`PXSDKIR1031`, `PXSDKMAP1131`) |
| String table | varint count, then each string as a varint byte length and UTF-8 |
| Document | `documentId` (string index); Runtime IR only: `committedRevision` (varint) |
| Count | varint number of operations (mappings) |
| Each operation | `kind`, identity `operationId`, identity `sourceId`, `sourceLine` (varint), `text`, varint argument count, then each argument's key and value (string indexes, keys in UTF-8 byte order) |
| Each mapping | identity `operationId`, identity `sourceId`, `sourceUri` (string index), `startLine`, `startColumn`, `endLine - startLine`, `endColumn` (varints); with flag bit 0, then a varint frame count (0-16) and each frame's `name` and `sourceUri` (string indexes) and `line` (varint) |

A string index is a varint into the table. An identity is a varint
`index * 2 + form`: form 0 is the table string itself; form 1 is the table
string (a prefix such as `op-` or `story-`) followed by 16 lowercase hex
digits stored as an 8-byte u64, so a compiled identity takes 9 bytes and no
table entry. The table lists strings in the order the body first uses them,
and each string once: a dialogue line's `text` and its `text` argument, every
speaker name and asset id are stored once however often they occur. The same
document always encodes to the same bytes (the TypeScript encoder and the
engine's `SerializeRuntimeIr` agree byte for byte, checked against
`Contracts/fixtures/story-compiler-golden.binary.pxir`), so an unchanged
story keeps its archive in an update overlay or a repack into the same folder.
The file ends after the last operation. Readers check every count against the
bytes left, every index against the table and every string's UTF-8, and
refuse a damaged file with `PXSDKIR1030` (`PXSDKMAP1130`) before allocating
for it. The size limits are those of the JSON form (64 MiB, 1,000,000
operations, 1,024 arguments, 1 MiB strings).

A source map mapping of an operation that comes from an author-defined
command (a [typed macro](story-reference.md#typed-parameters-your-own-commands))
has `macroFrames`: the command bodies it runs in, outermost first, each
`{name, sourceUri, line}` with the line of the body in the file that defines
it (the mapping's own place stays the call). Debuggers step into a command
with them ([story debugger](studio-preview.md#story-debugger)). A map without
any keeps flags `0`, the same bytes as before; `Contracts/fixtures/
source-map-macro-frames.*` are the fixture both encoders are checked against.

To measure a project's pipeline, `node scripts/make-story-bench-project.mjs
<dir>` writes a 100k-line project, `node scripts/bench-story-pipeline.mjs
<dir>` times parseStory and the compile, and the engine's
`PrismatiXRuntimeIrLoadBenchmark <artifact dir>` times the Player's load
without a window (a build with `-DPRISMATIX_PERFORMANCE_TESTS=ON` makes it, or
`cmake --build <build dir> --target PrismatiXRuntimeIrLoadBenchmark`).

### Output folders and progress

Never choose Story, Assets, another source input or an unrelated existing folder as output. `pack` is an explicit distribution command; `run` packages and launches. Quote paths containing spaces.

Output replacement verifies the previous build's inventory. If you have played a distribution and it now contains saves/logs, or edited its files, use a new output directory; do not delete player data to bypass the guard. Test migration with a copy of the old saves before distributing an update.
Saves, settings and the profile are keyed by the game ID, so every release of a game reads what earlier releases wrote, whichever output directory it was packed into. When a release changes the content or save version, declare a save migration (see [Save migration anchors](#save-migration-anchors)) so older saves are converted on load.

Long builds report loading, per-scene Story parse/compile counts across locales,
copy counts and bytes, fingerprinting, and publication on stderr. Packaging also forwards throttled native phase/count
updates as they happen. With `--json`, CLI progress is NDJSON on stderr and
native Packager events are streamed on stdout; neither waits for the whole
archive to finish before showing progress.

### Licences and media formats

Every package carries `Notices/`: the engine's MIT licence, `NOTICE.txt`
(credits and the codec note) and, under `licenses/`, the licence of exactly
the libraries that game's Player loads and the code they carry compiled in
(with the notices of code bundled inside them). FFmpeg and FriBidi are under
the LGPL and ship as separate shared libraries a player may replace;
`LGPL-SOURCE.txt` names them and `lgpl-source/` holds their complete source
(about 19 MB: the upstream archives, the vcpkg ports with their patches, how
to rebuild), so you need not host it yourself. The Packager refuses a runtime
without its notice map (`PXPKG1332`) and checks the notices against the
libraries the game really holds (`PXPKG1333`).

Your own licences go in too: every asset of kind `license` in
`prismatix.json` (your fonts' OFL text, an art pack's terms) and the
`LICENSE`/`COPYING`/`NOTICE` file next to an extension's manifest, script or
native, are copied into `Notices/licenses/project/` (a native extension's also
beside its libraries in `Plugins/<id>/`). `release` warns (`PXCLI1233`) for each shipped
font with no licence next to it that names it, and says what the font's own
name table claims (licence, copyright holder); it warns (`PXCLI1234`) for a
native extension without a licence file. Players read it all on the Licenses
screen, which the stock title and settings open. Some audio and video
formats the Player can decode (H.264, HEVC, AAC, AC-3 and others) may need
patent licences in some countries; checking that is the game author's
responsibility, and WebM movies (VP9 or AV1 video with Opus or Vorbis audio)
avoid the question.

`prismatix licenses` lists all of this for a project before you ship: the
engine's notices, the starter art (CC0) and the PrismatiX logo with its
notice, each font and the licence that covers it, each extension and its
licence file, your other licence assets, every movie and sound with the codecs
it uses (`author` where a codec may need a patent licence, `free` where none
does), and whether players can reach the Licenses screen. Each item says
whether the Licenses screen shows it (`shown`), lacks it (`missing`, with the
warning `release` gives), needs your own check (`author`) or needs nothing
(`free`). `--json` prints one object, `{"format": "PrismatiXLicenceInventory",
"schemaRevision": 1, "items": [...], "screen": {...}, "attention", "authorChecks"}`,
for tools such as PrismatiX Studio's Ship page:

```bash
prismatix licenses --project my-game
prismatix licenses --project my-game --json > licences.json
```

Every item has `kind` and `coverage`; the rest by kind (paths are relative to
the project):

| `kind` | Fields |
| --- | --- |
| `engine` | none: the engine's notices are always on screen |
| `starterArt` | `paths`: pictures `create` copied, unchanged, and PrismatiX Studio's preset looks under `Content/UI/Library/` |
| `logo` | `path`, `notice` (the licence asset beside it, or `null`) |
| `font` | `path`, `licence` (or `null`), `names` (copyright, family, licence, licenceUrl from its name table), `bundled` (a Noto font PrismatiX supplies), `diagnostic` when missing |
| `movie`, `sound` | `path`, `codecs` (`[{name, patents}]`), `identified` (false when no codec could be named) |
| `extension` | `id`, `manifest`, `native`, `licenceFiles`, `diagnostic` when missing |
| `licence` | `path`, `name`: a licence asset that belongs to none of the above |

`screen` is `{reachable, via: "stock" | "own" | null}` with a `diagnostic`
when unreachable; `attention` counts the `missing` items plus an unreachable
screen, `authorChecks` the `author` items. A `diagnostic` is
`{code, severity, message}` worded as `release` words it.

## Packing for other platforms

`pack` lays out a distribution for the computer it runs on unless `--platform`
names others. Any computer packs for any of `win32-x64`, `win32-arm64`
(Windows on Arm), `linux-x64`, `linux-arm64`, `darwin-x64` (Intel Macs) and
`darwin-arm64` (Apple silicon):

<!-- doc-test: skip "prismatix add platform" — downloads the runtime packages from the npm registry -->
<!-- doc-test: skip "prismatix pack my-game --platform" — needs the other platforms' runtimes that add platform downloads -->
```bash
prismatix add platform darwin-arm64 linux-x64     # once per project and CLI version
prismatix pack my-game --platform win32-x64,darwin-arm64,linux-x64
prismatix pack my-game --platform all --archive
```

`--platform` takes a platform, a comma list, `all` or `host`, and may repeat.
The project is compiled once; each platform then gets its own folder,
`<output>/<platform>` (by default `dist/<platform>`, beside `dist/web`), laid
out by that platform's rules ([Distribution layout](#distribution-layout))
with that platform's Player. Game content (the PDX archives, Runtime IR,
fonts and media) is the same for every platform. `--output` names the folder
that holds the platform folders and cannot be a packed distribution itself;
`distribution.output`, the folder of a plain `pack`, is not used.

`--archive` also writes the file players download beside each folder:
`<name>-<platform>.zip` for Windows and macOS, `<name>-<platform>.tar.gz` for
Linux, where `<name>` is `executableName` (else the project id). A Windows or
Linux archive holds one folder of that name; a macOS archive holds the `.app`.
Archives store Unix permissions, so the Player and libraries keep mode 755
whichever computer made them. A Windows file system does not keep the
executable bit, so a macOS or Linux distribution packed on Windows always gets
its archive, and the folder next to it is only for inspection: ship the
archive, and do not re-zip the folder with Explorer. Distributions contain no
symbolic links (runtime libraries are copied as files), so nothing else is
lost between file systems.

### Getting another platform's runtime

The CLI's npm package installs only this computer's native runtime
(`@prisx/prismatix-native-<platform>` carries `os` and `cpu` fields, so npm and pnpm
skip the others). `prismatix add platform <platform...>` adds the others to the
project:

1. It looks for `@prisx/prismatix-native-<platform>` at exactly the CLI's version:
   first as `prisx-prismatix-native-<platform>-<version>.tgz` beside the tarballs
   the project's `package.json` already references (a project PrismatiX
   Studio created points at the ones it ships), then in the npm registry
   the project's package manager installs it from (`PRISMATIX_NPM_REGISTRY`,
   else npm's `@prisx:registry` and then `registry` settings, from
   `npm_config_*` variables, the project's `.npmrc` or your own, else
   `https://registry.npmjs.org/`), then in the GitHub
   Release `v<version>` of PrisX/PrismatiXEngine (`PRISMATIX_RELEASE_BASE`
   replaces that address, for a mirror).
2. A tarball from the registry must match the SHA-512 `integrity` the
   registry lists, one from the release the `SHA256SUMS` of that release; a
   mismatch installs nothing. When no source has it, the message lists what
   each answered.
3. It extracts it into `.prismatix/platforms/<platform>/` in the project (the
   starter's `.gitignore` already ignores `.prismatix/`), checks that its
   runtime manifest names that platform and the CLI's version, and records
   every file's size and SHA-256 in `platform.json`.

Nothing in the package runs: the host's own Packager copies that platform's
Player and libraries into the distribution. `pack` checks the recorded hashes
before using a runtime, and checks every requested platform before compiling,
so a missing one fails at once with the command that adds it (PXCLI1270).
After updating `@prisx/prismatix-cli`, run `add platform` again; a runtime of
another version is never used.

`prismatix add platform --check` lists which platforms the project can pack
for. Behind a proxy or private registry, download the tarball with npm's own
configuration and install that file:

<!-- doc-test: skip — downloads the runtime package from the npm registry -->
```bash
npm pack @prisx/prismatix-native-darwin-arm64@0.1.0
prismatix add platform darwin-arm64 --from prisx-prismatix-native-darwin-arm64-0.1.0.tgz
```

`--from` also takes a folder holding that tarball (a release's downloads),
or a runtime bundle as a `.tar.gz` or a folder (a release's
`prismatix-native-runtime-<version>-<platform>.tar.gz`, or a CMake install of
the `PrismatiXRuntime` component); it must still be that platform at exactly
the CLI's version. For engine development, `PRISMATIX_PLATFORM_RUNTIMES=<dir>`
uses `<dir>/<platform>/` runtime bundles directly, and a CLI running from an
engine checkout also finds `out/platforms/<platform>/`; both accept
pre-releases of the same line.

### What every host can produce

| | Packed on Windows | Packed on Linux | Packed on a Mac |
| --- | --- | --- | --- |
| Windows: icon, version information, manifest, `Engine/` | yes | yes | yes |
| macOS `.app`: Info.plist, `.icns`, signature | yes, signed with rcodesign | yes, signed with rcodesign | yes, `codesign` |
| Linux `lib/`, `.desktop`, icons, mode 755 | yes (in the archive) | yes | yes |
| Custom effect shaders | SPIR-V, DXIL, MSL | SPIR-V, DXIL, MSL (arm64 Linux: DXIL with an external dxc) | SPIR-V, MSL; DXIL for Windows builds with an external dxc |

The Packager writes the Windows executable's resources itself, without
Windows' resource API, so a Windows build is the same from every host. It
rebuilds the executable's resource section, moves the relocation table behind
it and recomputes the PE checksum. Windows tools and Explorer read the result
exactly as before.

The macOS runtime's Player links only macOS libraries and `@rpath`, so its
`.app` needs no relinking; on a Mac `pack` still runs `install_name_tool` for
any bundled library, and elsewhere it reports a library that would need it.

Custom effects are compiled for every backend a platform's Player can use:
SPIR-V (Vulkan, Linux and Windows), DXIL (Direct3D 12, the Windows fallback)
and MSL (Metal). The Windows and x64 Linux Packagers have the DirectX Shader
Compiler built in. Microsoft publishes no build of it for macOS or arm64
Linux, so those Packagers compile DXIL for Windows builds with an external
`dxc`: `PRISMATIX_DXC` names it, else the Vulkan SDK's (`$VULKAN_SDK/bin/dxc`;
LunarG's macOS SDK includes it), else `dxc` on `PATH`. The Packager turns the
effect's SPIR-V into HLSL (shader model 6.0) and runs `dxc -T ps_6_0 -E main`,
the steps of the built-in compiler, and refuses DXIL that `dxc` could not
sign (it needs its validator library, `libdxil.dylib` or `libdxil.so`,
beside it). Without a `dxc` such a pack fails with PXPKG1511; pack the
Windows build on Windows or x64 Linux instead, or install `dxc`.
`prismatix doctor` reports the `dxc` it would use for projects with custom
effects. `PRISMATIX_DXC` also replaces the built-in compiler on Windows and
Linux. Projects without custom effects need none of this.

### Signing macOS apps from any computer

Apple silicon runs no unsigned code, and macOS reports an app whose files
changed after signing as damaged. The macOS Player is signed ad hoc by its
linker, and `pack` signs the whole `.app`:

- On a Mac, ad hoc with `codesign --sign -` (Xcode Command Line Tools).
- Elsewhere, ad hoc with [rcodesign](https://github.com/indygreg/apple-platform-rs)
  (apple-codesign), when it is installed. The CLI never downloads it. Install
  it with `cargo install apple-codesign`, or put a release binary from
  `https://github.com/indygreg/apple-platform-rs/releases` on `PATH`, or name
  it with `PRISMATIX_RCODESIGN=/path/to/rcodesign`. Without rcodesign the
  `.app` is packed unsigned as a bundle and `pack` warns (PXCLI1227).

With a Developer ID Application certificate, `pack` signs with it and the
hardened runtime on any computer (rcodesign, also on a Mac), and with an App
Store Connect API key it notarizes the app and staples the ticket:

| Variable | Value |
| --- | --- |
| `PRISMATIX_MACOS_P12` | the certificate and private key exported as `.p12` |
| `PRISMATIX_MACOS_P12_PASSWORD` | its password (passed to rcodesign in a private file, never on the command line) |
| `PRISMATIX_MACOS_NOTARY_KEY` | the API key as JSON, made once with `rcodesign encode-app-store-connect-api-key -o key.json <issuer-id> <key-id> AuthKey_<key-id>.p8` |

Notarizing waits for Apple's answer, usually a few minutes. Keep these files
outside the project and pass them as secrets in CI. `--json` reports each
macOS distribution's `signature` (`developer-id`, `adhoc` or `none`) and
`notarized`.

What players see when they open a downloaded `.app`:

- **Developer ID and notarized**: it opens.
- **Ad hoc signed** (or Developer ID without notarization): macOS refuses it
  as from an unidentified developer. On macOS 15 and later the player opens
  it once from System Settings > Privacy & Security > Open Anyway; on earlier
  versions with right-click (Control-click) > Open. `xattr -dr
  com.apple.quarantine <Game>.app` clears the download quarantine as well.
- **Not signed as a bundle**: the same, and some versions call it damaged;
  clearing the quarantine still lets it run, because the Player keeps its
  linker signature. Sign it before giving it to anyone.

`scripts/check-desktop-layout.mjs --cross <platform>=<runtime>` is how CI packs
the Starter sample for Windows and Apple silicon from Linux and for Linux from
Windows, and checks each archive with that platform's rules. CI then launches
those cross-packed games on their own systems
(`scripts/cross-pack-launch.mjs`): the Windows `.zip` packed on Linux is
unpacked and played on Windows, the Apple silicon `.app` packed on Linux on
macOS, and the Linux `.tar.gz` packed on Windows on Linux, each with the
target's QA Player standing in for its Player, until the title screen is
idle.

The arm64 platforms (`win32-arm64`, `linux-arm64`) take JavaScript
extensions that run on the same system's x64 platform, and native extensions
that ship a library for them: a manifest names `win32-arm64` or `linux-arm64`
in `native.libraries` ([native-extensions.md](native-extensions.md)); one with
only x64 libraries fails the arm64 pack with PXCLIEXT1103. The Linux runtimes
are built for glibc (Ubuntu 24.04); musl distributions such as Alpine have no
runtime yet.

## Signing your game

Unsigned games are blocked or warned about: Windows SmartScreen shows "Windows
protected your PC" for an unsigned `.exe`, and macOS Gatekeeper refuses an app
that is not signed with a Developer ID and notarized. The engine's own
binaries are signed by its release, but `pack` rewrites the Player's
resources for every game (its name, icon and version information), which
removes that signature from the executable: sign your game with your own
certificate. `pack` and `release` do it when `distribution.signing` says how:

```json
"distribution": {
  "signing": {
    "windows": {"timestampUrl": "http://timestamp.digicert.com"},
    "macos": {"identity": "Developer ID Application: Hikari Works (ABCDE12345)", "teamId": "ABCDE12345"}
  }
}
```

`distribution.signing` holds only tool names, identities and public settings.
Certificates, passwords and API keys come from environment variables (CI
secrets), never from `prismatix.json`: a key whose name looks like a secret
(`password`, `pfx`, `p12`, `token`...) is refused there. `--no-sign` packs an
unsigned build for testing, and `run --dev`, `pack --check` and the packages
the Android and web exports convert are never signed. `prismatix doctor`
checks the tools and variables a signed pack needs. A pack that is asked to
sign and cannot (no certificate, no tool) fails before building
(PXCLI1290, PXCLI1291) instead of shipping an unsigned game.

### Windows (Authenticode)

`pack` signs the game's executable and every `.dll` that has no signature of
its own (the engine's runtime libraries keep the signature of the engine
release) with SHA-256 and an RFC 3161 timestamp, so the signature stays valid
after the certificate expires. Any computer can sign a Windows build:

| Host | Tool | Certificate |
| --- | --- | --- |
| Windows | `signtool` (Windows SDK, found automatically, or `PRISMATIX_SIGNTOOL`) | a `.pfx`, or `certificateSha1` naming one in the Windows certificate store (hardware tokens, EV certificates) |
| Linux, macOS (and Windows without the SDK) | [osslsigncode](https://github.com/mtrojnar/osslsigncode) (`apt install osslsigncode`, `brew install osslsigncode`, or `PRISMATIX_OSSLSIGNCODE`) | a `.pfx` |
| Windows | Azure Trusted Signing (`"tool": "azure-trusted-signing"`) | none on disk: Microsoft signs with your certificate profile |

| Variable | Value |
| --- | --- |
| `PRISMATIX_WINDOWS_PFX` | the code signing certificate and private key as a `.pfx` file |
| `PRISMATIX_WINDOWS_PFX_BASE64` | the same file, base64-encoded (convenient as a CI secret); used when `PRISMATIX_WINDOWS_PFX` is not set |
| `PRISMATIX_WINDOWS_PFX_PASSWORD` | its password: passed to osslsigncode in a private file; signtool only takes it on its command line |
| `PRISMATIX_WINDOWS_CERT_SHA1` | instead of a PFX, the thumbprint of a certificate in the store (signtool) |
| `PRISMATIX_WINDOWS_TIMESTAMP_URL` | overrides `timestampUrl` |
| `PRISMATIX_AZURE_SIGNING_DLIB` | Azure Trusted Signing: `Azure.CodeSigning.Dlib.dll` from the `Microsoft.Trusted.Signing.Client` NuGet package |

`distribution.signing.windows` takes `tool` (`signtool`, `osslsigncode` or
`azure-trusted-signing`; by default signtool on Windows and osslsigncode
elsewhere), `timestampUrl` (default `http://timestamp.digicert.com`, or
`"none"` for an offline test build), `certificateSha1`, `description` (the
name Windows' consent prompt shows; default the product name),
`descriptionUrl`, and for Azure Trusted Signing `azure`:

```json
"windows": {"tool": "azure-trusted-signing",
  "azure": {"endpoint": "https://weu.codesigning.azure.net", "account": "hikari", "certificateProfile": "public-trust"}}
```

Azure signs in with `AZURE_TENANT_ID`, `AZURE_CLIENT_ID` and
`AZURE_CLIENT_SECRET`, a managed identity or `az login` (Microsoft's
`DefaultAzureCredential`). A certificate in the environment signs a Windows
build even without `distribution.signing.windows`, so a CI that signs every
project only sets the variables.

Native extension libraries (`Plugins/`) are not re-signed: the package
manifest pins their bytes, so sign them before building. Check a signed game
with `signtool verify /pa /v Hikari.exe` on Windows or `osslsigncode verify
-in Hikari.exe` elsewhere. SmartScreen reputation builds up per certificate;
a new standard certificate still shows a warning to the first players, an EV
certificate or Azure Trusted Signing much less.

### macOS (Developer ID and notarization)

On a Mac, `distribution.signing.macos.identity` (or
`PRISMATIX_MACOS_IDENTITY`) names a Developer ID Application identity in the
keychain. `pack` signs each library in `Contents/Frameworks`, then the `.app`,
with `codesign --options runtime --timestamp` (the hardened runtime, which
notarization requires), checks it with `codesign --verify --strict`, then
notarizes it with `xcrun notarytool submit --wait` and staples the ticket with
`xcrun stapler`. Notarization needs one of:

| Variable | Value |
| --- | --- |
| `PRISMATIX_NOTARY_KEYCHAIN_PROFILE` | a profile saved once with `xcrun notarytool store-credentials` |
| `PRISMATIX_NOTARY_API_KEY`, `PRISMATIX_NOTARY_API_KEY_ID`, `PRISMATIX_NOTARY_API_ISSUER` | an App Store Connect API key: the `AuthKey_<id>.p8` file, its key ID and the issuer ID |

Without them the app is signed but not notarized, and `pack` warns.
`"notarize": false` skips notarization. `entitlements` names a project
plist; the Player needs none (QuickJS and FFmpeg run without JIT), but a game
whose native extensions are signed by someone else needs
`com.apple.security.cs.disable-library-validation`. `codesign` and the
keychain exist only on a Mac: packing a macOS build elsewhere with an
`identity` fails (PXCLI1291). To sign from Linux or Windows, use rcodesign and
a `.p12` instead ([Signing macOS apps from any computer](#signing-macos-apps-from-any-computer));
`PRISMATIX_MACOS_P12` takes precedence over `identity` on every host.

In GitHub Actions, import the certificate into a temporary keychain on the
macOS runner before `pack`:

```yaml
- name: Import the Developer ID certificate
  env:
    P12_BASE64: ${{ secrets.MACOS_P12_BASE64 }}
    P12_PASSWORD: ${{ secrets.MACOS_P12_PASSWORD }}
  run: |
    keychain="$RUNNER_TEMP/signing.keychain-db"
    security create-keychain -p "" "$keychain"
    security set-keychain-settings -lut 3600 "$keychain"
    security unlock-keychain -p "" "$keychain"
    echo "$P12_BASE64" | base64 --decode > "$RUNNER_TEMP/id.p12"
    security import "$RUNNER_TEMP/id.p12" -k "$keychain" -P "$P12_PASSWORD" -T /usr/bin/codesign
    security set-key-partition-list -S apple-tool:,apple: -k "" "$keychain"
    security list-keychains -d user -s "$keychain" $(security list-keychains -d user | tr -d '"')
```

## Keeping players' saves

Every release of a game loads the saves of every earlier release. The Player
refuses a save only when it belongs to another game (`PXSAVE6115`) or was
written in a save format revision newer than the Player reads. Which build
wrote it, and its content or save version, do not matter.

A save records its position by the stable IDs of the Story line it was on (see
[keeping saves working while you edit](story-reference.md#keeping-saves-working-while-you-edit)),
not by an instruction number, so edits elsewhere in the Story do not move it.
`validate` and `dev` only warn (`PXSTORY1405`) about lines that have no ID
yet; `pack` and `release` stop until you run `prismatix ids --sync --write`.
A save made inside a subroutine (`[call]`) records each call by the stable
ID of its `[call]` line too, so lines added or removed above a call do not
stop it loading. When an update removed that line, the save continues where
it can without running again what already ran:

- **Inside a subroutine** whose saved line, or one of whose `[call]` lines,
  is gone: at the outermost `[call]`, which runs the subroutine again with
  fresh parameters and locals. A save never resumes in a subroutine's lines
  without its call.
- **Inside an option's lines** (see the
  [Story reference](story-reference.md#a-save-inside-an-options-lines)): at
  the nearest following line of those lines that is still there; else, when
  nothing before the saved line in them changed a variable, at the choice
  itself; else after the choice.
- **Anywhere else**, a little earlier:
  1. If the last thing the player read was a choice, at the label it led to.
  2. Otherwise at a label passed right after the last line the player read that
     still exists (the label just before the removed line).
  3. Otherwise at the nearest label before that line, or the start of its scene
     if that is nearer.
  4. If no line the save read still exists, at the start of the story.

The same happens when its scene was deleted. A save at a choice one of whose
options the update removed loads at that choice, without the option. A pending choice takes its options' targets from the current
Story, so renamed labels keep working. Images and sounds the update removed are
left out of the restored scene. Variables, read flags and the backlog come back
as saved (a removed line keeps the text the player read). The player sees a
short notice (`notice.text`; see the [UI reference](ui-reference.md)) and the
log records `PXSAVE6116`.

### Rolling back after a load

A save keeps the last rollback steps before it, so after loading the player
can roll back through them, choices made before the save included, as if the
game had never been closed. Each step comes back as it was read, in the
language the game is shown in now.

| Setting (project `settings`) | Values | Default |
| --- | --- | --- |
| `player.rollbackStepsInSaves` | 0 (none) to 64 (the whole rollback history) | 24 |

Each step adds a few KB to a save (the first one about the size of the save's
own state); 24 steps added 50 to 70 KB on the samples measured.

Limits:

- Loaded into an updated Story, each step is placed by its line's stable
  identity like the save itself. A step whose line the update removed is left
  out, since restoring it would run that line's effects again; rolling back
  then skips from the step after it to the step before it.
- A save that a [save migration](#save-migration-anchors) changes keeps no
  steps: they hold the game as it was before the migration.
- Rollback reaches only as far back as the steps the save kept, and never
  past the start of the backlog the save kept.

When the package declares a [save migration](#save-migration-anchors) from the
save's content/save version, it runs first: it is how you say that Story
variables changed meaning. A save with no migration from its version loads as
it is. A broken migration (a missing document, an unmappable anchor under
`policy: "map"`) refuses the save, since loading it unmigrated would contradict
what the migration says.

After each successful `pack`, `build` or `release`, the CLI records the
release's package fingerprint and content/save version in
`.prismatix-release/lineage.json`. The record decides nothing about saves; when
the next pack changes the content or save version and no `saveMigrations`
entry starts from the recorded one, it notes that with `PXCLI1223`.

Packing into the folder of the previous release reuses its unchanged PDX
archives (and their compressed entries), so an update that changed little
leaves most archive files byte for byte the same, which keeps store and
launcher downloads small.

For an update, keep copies of saves from the released game, then launch the new
packaged Player against those copies, especially at lines you deleted or
moved. Never experiment on real player saves.

### What save encryption protects

Saves, `config.dat` and `profile.dat` are encrypted with AES-256-GCM. The
key comes from the game ID (`persistence.dataId`, key id `game-data-v1`); a
package built before that contract uses its archive key or package
fingerprint. All of these are in the game's own `Package/manifest.json`, and
the Player has to open saves offline, so anyone who has the game can derive
its key. What this gives you:

- A damaged file, or one changed with a text or hex editor, fails to load
  (`PXPERSIST6007`) and is never overwritten; the Player keeps the original.
- One game's saves, settings and profile never open in another game: each
  game has its own key, and a save also records its game ID (`PXSAVE6115`).
- Upgrading keeps saves: every release of a game derives the same key from
  its game ID.

What it does not give you: secrecy from the player, or protection against a
player who reads this page or the engine source and writes a save by hand.
No key a game can use offline could; a publisher signing key is not involved,
since only its public half ships. Do not keep anything secret in Story
variables, and check scores or unlocks that matter on a server.

## Comparing distributions

Each packaged distribution includes `Package/content-index.json`, a
per-resource URI, SHA-256, source-size, and owning-archive inventory. To
compare two complete distributions, run:

<!-- doc-test: setup prismatix pack my-game --artifact my-game/.prismatix/artifact --output path/to/old-distribution -->
<!-- doc-test: setup prismatix pack my-game --artifact my-game/.prismatix/artifact --output path/to/new-distribution -->
```sh
prismatix plan-patch --base path/to/old-distribution --target path/to/new-distribution --json
```

This read-only plan reports added, modified, and removed resources, changed
raw bytes, and target archives containing additions or modifications. It
writes nothing and does not establish trust in a package. Use
`prismatix verify-package path/to/distribution` to read and SHA-256-check
every resource in its PDX archives against the index, or add
`--verify-contents` to `plan-patch` to check both distributions before
comparing them. Native Packager also accepts `--verify-package` with an
absolute distribution path. These checks detect missing, corrupt, and
misindexed resources but are not cryptographic signatures: someone who can
replace the archives and their metadata together can forge a passing local
verification. The base and target must be packages for the same game.

To ship an update to players, publish an
[update overlay](#updates-and-optional-packs).

## Updates and optional packs

A shipped game takes content updates and optional packs (DLC, voice packs) as
single PDX overlay files in its `Package/updates/` folder:
`<game>/Engine/Package/updates/` in the default Windows layout,
`<game>/Package/updates/` in the flat layout and on Linux, and
`Contents/Resources/Package/updates/` of a macOS `.app`. An overlay holds only
the resources that changed; it cannot replace the Player or its libraries.

### Load order

The Player mounts, from lowest to highest priority:

1. the released base distribution;
2. the game update, `Package/updates/update.pdx`;
3. each optional pack the player enabled, in ascending order of its ID
   (byte order: `dlc` before `voice-ja`).

A later layer wins: an optional pack's resource replaces the update's and the
base's, and of two packs that replace the same resource, the one later in that
order wins. Manifest settings follow the same rule: a pack's changed start
Runtime IR, source map, start route, title, resolution, graphics tier, routes,
custom effects, extensions and save migrations replace what lower layers set,
setting by setting. Two packs that each change the Story's Runtime IR cannot
both take effect; ship such content as one pack. The update's package
fingerprint stays the game's identity while packs are enabled, and packs cannot
change the content or save version.

### Publishing an update

Each update is **cumulative**: build it against the released base every time,
from the new artifact (or a complete new distribution). It carries every change
since the base and replaces the previous update.

<!-- doc-test: skip — path/to/... stand for a released distribution and a newer artifact; PrismatiX.CLI.NativeOverlay (packages/cli/test/overlay-command.test.ts) runs this flow with the native Packager -->
```sh
prismatix create-overlay --base path/to/v1 --artifact path/to/artifact-v3 --output path/to/update.pdx
prismatix verify-overlay --base path/to/v1 --patch path/to/update.pdx
```

Players install it as `Package/updates/update.pdx`, overwriting the previous
`update.pdx`; store and launcher depots do this when the file keeps its name.
The Player loads only that file as the game update: another non-optional
overlay in the folder is left out with a warning (`PXPLAYER5014`), and so is an
update built for another base. A damaged or unverifiable `update.pdx` is left
out and the base starts.

`--check` with `--artifact` verifies the inputs and the base and reports the
changed and removed resources and raw bytes without writing anything. The raw
bytes are not the download size: changed resources of at least 64 KiB (except
streaming video) are compressed. `--target path/to/v3` builds the same update
from a complete distribution; both give the same target documents, because no
package depends on an earlier release.

The artifact must be a CLI-published directory with intact ownership metadata:
build it with `prismatix build --artifact-only`, or publish changes with
`prismatix augment`. The base and the new version must have the same game ID,
engine version, publisher key and runtime. The runtime is the Player and
runtime libraries a distribution was packed with: `pack` records their SHA-256
in `Package/runtime-identity.json` before it brands the executable, moves the
runtime into the Windows engine folder or signs anything, and `create-overlay`
compares that record instead of the shipped binaries; a distribution without
it is refused (repack it).

### Publishing an optional pack

Build the pack from an artifact that holds the game plus the pack's content,
with `--optional-id <id>` (1-64 lowercase letters, digits or hyphens). Build it
against the update it belongs to with `--update`, or against the released base:

<!-- doc-test: skip — needs a released distribution, its update and a pack artifact; PrismatiX.CLI.NativeOverlay runs optional packs -->
```sh
prismatix create-overlay --base path/to/v1 --artifact path/to/artifact-v3-dlc --optional-id dlc --update path/to/update.pdx --output path/to/dlc.pdx
prismatix verify-overlay --base path/to/v1 --patch path/to/dlc.pdx --update path/to/update.pdx
prismatix create-overlay --base path/to/v1 --artifact path/to/artifact-v1-voice --optional-id voice-ja --output path/to/voice-ja.pdx
```

Install packs beside the update in `Package/updates/` under any name. A pack
stays off until the player enables it; from the installed distribution:

<!-- doc-test: skip — the installed game's Player, not the CLI; PlayerCatalogNativeAcceptance toggles packs -->
```sh
PrismatiXPlayer --optional-pack dlc on
PrismatiXPlayer --optional-pack voice-ja on
PrismatiXPlayer --optional-pack dlc off
```

then restart the game. Any number of packs can be enabled at once; the choice
is stored in that game's per-user data directory as `optional-pack.txt` (one ID
per line), so reinstalling the game does not reset it.

- **A pack built on the update** loads while that update is installed. A new
  update makes it stale: rebuild it against the new update.
- **A pack built on the base** (`--update` omitted) keeps loading after updates,
  unless an update changes a resource or manifest setting the pack also
  changes; then it is left out with a warning until you rebuild it against the
  update. Packs that only add their own files, such as voice packs, therefore
  survive updates.
- Two files with the same pack ID are both left out. A pack that fails
  verification is left out; the update and the other packs still load.

There is no in-game pack toggle yet; switching packs needs a restart.

### Signing

Signing is optional and off by default. A game packed without
`--publisher-key` loads unsigned updates and packs, and refuses a signed one
(it has no key to check it with). Anyone who can write the game folder can
replace its content either way.

A game packed with `--publisher-key` requires every update and pack to be
signed with the matching private key; the Player enforces this, and
`create-overlay` refuses to write an unsigned overlay for it:

<!-- doc-test: skip — the signed flow needs two releases; PrismatiX.CLI.NativeOverlay runs it -->
```sh
prismatix overlay-keygen --private path/to/private-key.txt --public path/to/public-key.txt
prismatix pack game --artifact path/to/artifact --publisher-key path/to/public-key.txt --output path/to/v1
prismatix create-overlay --base path/to/v1 --artifact path/to/artifact-v3 --output path/to/update.pdx --signing-key path/to/private-key.txt
```

The public key is a lowercase, uncompressed SEC1 P-256 point in
`Package/manifest.json`; it is part of the package fingerprint, so it cannot be
added to or removed from a released game by an update. Keep the private key
outside the project and distribution, restrict access to it, and back it up.
`overlay-keygen` refuses to overwrite either output. `verify-overlay` checks
what the Player checks; add `--require-signature` to refuse an unsigned
overlay even for a game that pins no key.

### Format and verification

An overlay is an unencrypted PDX5 file whose virtual resources are exactly:

- `__prismatix_overlay__/manifest.json` (at most 16 KiB)
- `__prismatix_overlay__/target-manifest.json` (at most 4 MiB)
- `__prismatix_overlay__/target-content-index.json` (at most 128 MiB)
- `__prismatix_overlay__/signature.bin` (exactly 64 bytes, present when the overlay is signed)
- every added or changed target resource, by its original virtual URI

The overlay manifest has `format: "PrismatiXPackageOverlay"`, a
`schemaRevision` of 1. An optional pack adds `kind: "optional"` and its
`optionalId`. Every overlay contains `gameId`, `basePackageFingerprint`,
`targetPackageFingerprint`, and SHA-256 fields named `baseManifestSha256`,
`baseContentIndexSha256`, `targetManifestSha256`, and
`targetContentIndexSha256`. The two target documents copy the
Packager-produced `Package/manifest.json` and `Package/content-index.json`. The
reserved overlay prefix cannot be an ordinary package resource.

A signed overlay signs the SHA-256 digest of the exact overlay manifest bytes,
prefixed with the ASCII bytes `PrismatiXPackageOverlaySignature` and a NUL byte.
`signature.bin` contains a raw P-256 ECDSA SHA-256 signature in `r || s` form.
The manifest hashes the exact base and target documents; the target index
hashes every changed payload. Verification rejects missing, extra, mismatched,
or damaged entries. Resources the target no longer has become tombstones that
hide the base's copy. Route, Runtime IR, source map, content version and save
migration settings come from the target manifest (merged with enabled packs as
described under [load order](#load-order)). The installed overlay files are
never modified by the Player. The Player retries without optional packs, and
then without the update, if the runtime cannot start with them.

Creating an overlay fully verifies its inputs, streams changed content into an
uncompressed PDX5, re-verifies the output and publishes it without replacing an
existing file. On Windows, publication moves the verified PDX within the output
volume, so it also works on volumes without hard-link support; other platforms
publish with a no-replace hard link. A local process that can rewrite
distribution files while the game starts can still race verification and
mounting; protect the base distribution and its Player with the normal
installation boundary.

## Save migration anchors

### Anchors

When a release changes `contentVersion` or `saveVersion`, declare each migration
step in `prismatix.json` and provide its `.pxsave-migration` document. A step
can also rename variables or routes and change the Runtime IR path. Test it
against copies of saves from the released Player before shipping.

The `anchor` field controls the saved execution position:

| Policy | Behavior |
| --- | --- |
| `preserve` | Keep the saved document, source, and operation IDs. |
| `map` | Require an exact mapping for the saved anchor; reject an unlisted anchor. |
| `map-or-preserve` | Map listed anchors and keep an unlisted anchor's IDs. |

Use `map-or-preserve` when a large Story keeps most identities but moves a few
operations. It avoids listing every unchanged anchor in a file limited to
100,000 mappings and 4 MiB by the native migration reader. For example:

```json
{
  "format": "PrismatiXSaveMigration",
  "schemaRevision": 1,
  "id": "chapter-1-to-2",
  "from": {"contentVersion": "chapter-1", "saveVersion": 1},
  "to": {"contentVersion": "chapter-2", "saveVersion": 2},
  "anchor": {
    "policy": "map-or-preserve",
    "mappings": [{
      "from": {"runtimeDocumentId": "old-document", "sourceId": "old-line", "operationId": "old-op"},
      "to": {"runtimeDocumentId": "new-document", "sourceId": "new-line", "operationId": "new-op"}
    }]
  },
  "operations": []
}
```

`prismatix ids --sync` helps review added and removed Story identities but
does not generate or verify a migration. The Authoring SDK can compare compiled
Runtime IR from two releases and require a replacement for each old anchor
that has disappeared:

```ts
import {planSaveAnchorPolicy} from "@prisx/prismatix-authoring-sdk";

const plan = planSaveAnchorPolicy(previousRuntimeIr, nextRuntimeIr, [
  {fromOperationId: "old-op", toOperationId: "new-op"},
]);
if (!plan.valid) throw new Error(JSON.stringify(plan.diagnostics));
const migrationAnchor = plan.value!.anchor;
```

Use `migrationAnchor` as the document's `anchor` field. The inputs are the
canonical Runtime IR documents; operation IDs identify commands within each
document. The helper retains exact old anchors, maps explicitly reviewed
replacements, and reports missing or duplicate identities. Compare every
supported locale's Runtime IR and test real old saves: the helper cannot tell
whether a surviving ID or replacement still means the same thing. When the
resulting source/operation pair no longer exists, the Player resumes the save
at the nearest earlier label (see [keeping players' saves](#keeping-players-saves)).
Existence alone cannot prove the operation has the same narrative meaning or
that variables, resources, and routes still make sense. Validate representative
old slots at each changed position in the packaged Player.

A content overlay cannot replace the Player executable.

## Augmenting a published artifact

Prefer declaring ordinary runtime files with `resourceIncludes` in the source
project. Use `prismatix augment` only when a post-build tool genuinely creates
or replaces files after the canonical artifact build. Never edit an artifact
or `.prismatix-output.json` directly.

Create a manifest outside the artifact, for example `artifact-augment.json`:

```json
{
  "format": "PrismatiXArtifactAugmentation",
  "schemaRevision": 1,
  "owner": "my-importer",
  "files": [
    {"source": "Generated/bonus.png", "target": "Assets/bonus.png", "mode": "add"}
  ]
}
```

`source` is relative to the author project; `target` is relative to the
published artifact. Both must be safe paths to regular files, without symlinks.
An `add` target must not exist. To replace an owned artifact file, use
`"mode":"replace"` and supply its current 64-character SHA-256 from
`.prismatix-output.json` as `expectedFingerprint`. A replacement fails if a
newer build changed that file. A different augmentation owner cannot replace
another owner's file. The CLI also rejects duplicate targets and its reserved
ownership files.

<!-- doc-test: skip "prismatix augment" — needs an artifact-augment.json manifest like the one above -->
```bash
prismatix build my-game --artifact-only --output my-game/.prismatix/artifact
prismatix augment my-game --artifact my-game/.prismatix/artifact --manifest my-game/artifact-augment.json
prismatix pack my-game --artifact my-game/.prismatix/artifact
```

The operation checks the old artifact's complete inventory, takes the same
publication lock as `build`, stages unchanged files using hard links when the
filesystem allows, and publishes a new complete ownership inventory atomically.
It writes `.prismatix-augmentations.json` into the artifact to track target
owners. Failure keeps the old artifact; no partially augmented output is
published. Rebuilding the same artifact path is allowed afterward, but a fresh
build replaces the overlay, so rerun `augment` if it is still needed. Because
ownership verification and fingerprinting read the complete artifact, this is
not a block-level incremental build or a way to avoid hashing large media.

`augment` validates publication safety, not whether a replacement UI scene or
project document is semantically correct. `pack --artifact` performs the
native package validation, including file hashes, canonical routes and
contracts. Test the resulting Player before shipping.

## Packaged Player user data

The packaged Player treats its installation directory as game content, not as
a writable save directory. It keeps `Save/config.dat`, `Save/profile.dat`,
`Save/save_<slot>.pxsav`, `Save/autosave.pxsav`, and `logs/PrismatiXPlayer.log`
under a per-user directory chosen by SDL's `SDL_GetPrefPath`. The organization
is `PrismatiXEngine`; the application directory is `Game ` followed by the
SHA-256 of the package's stable `gameId`. It does not change when content is
repacked or the installation is moved.

The game played from `prismatix run --dev` (an editor's Play) keeps its data
in `Game <SHA-256(gameId)> Dev` beside it, so saves, settings and progress
made while writing never appear in the shipped game, and the shipped game's
never appear in a playtest. `run --dev --pack-media` and a plain `run` play a
packed game and use the shipped game's directory.

To choose another parent directory, set `PRISMATIX_PLAYER_DATA_ROOT` to an
**absolute** path before starting Player. Player still creates a separate
`Game <SHA-256(gameId)>` (or `… Dev`) child within that parent. This is useful for isolated
tests or portable deployments; put it outside an artifact/distribution output
if you want the ownership-safe CLI to update that output in place. An invalid
or unwritable data location fails startup rather than silently falling back to
the package or launcher working directory. Developer launches without an
adjacent package keep their existing relative `Save/` and `logs/` behavior.

Persistence file path strings are interpreted as UTF-8, including Windows
paths with non-ASCII user names. A `Save` entry in the folder the Player
starts from is not read. `PrismatiXPlayer --inspect-save <path> --package
<Package/manifest.json>` accepts an explicit save path.

Each save slot, `autosave.pxsav`, `profile.dat` and `config.dat` may have a
`.prev` file beside it: the previous version. The Player loads it only when
the main file is damaged (empty, cut short, or it does not verify), after a
power cut for example, and logs the warning `PXPERSIST6010`; a file that
merely could not be read is never replaced by its `.prev`. The player sees a
short notice (`player.saveRestoredPrevious` or `player.profileRestoredPrevious`;
see the [UI reference](ui-reference.md)). A `.prev` moves, copies and is deleted
with its slot and is never loaded without its main file. Moving a save onto an
occupied slot swaps the two and drops both previous versions; a damaged save
cannot be swapped until something has been saved over it.

A file this build of the Player cannot read (from a newer release, for
example) is kept as `<file>.unreadable.bak` before it is replaced; further
ones are numbered `<file>.unreadable.1.bak` and so on. A save, settings or
profile write only counts as done once it is on disk. `inspect-save` (and
`--inspect-save`) may say that it is showing the previous version.

## Crash reports

When the Player crashes on Windows, macOS or Linux it leaves
`logs/crash-<UTC time>-<process id>.log` in the game's user-data folder (and
a `.dmp` of the same name beside it on Windows). The log names the engine
version, the operating system, what the Player was doing, the Story file being
played and the exception or signal; attach it to a bug report. The dump holds
no save data. The web, Android and iOS builds have no such file: use the
browser console, Android tombstones or the iOS crash logs instead.

### Players send you their logs

Players need not find that folder. The stock settings screen has
**Export logs** (`logs.export`; 匯出記錄檔, 导出日志, ログを書き出す): it saves
one text file, `prismatix-logs-<UTC time>.txt`, with the engine version,
the platform, the newest three crash reports and the recent logs (newest
first, about 2 MB at most), and shows where it went. The player's home
folder is written `~`, so the file does not carry their account name. It
goes to Downloads, else Documents (on Android, the game's own folder on
shared storage, `Android/data/<app>/files`, which a file manager or a
computer over USB opens); a computer also opens that folder. On the Web
the browser downloads it. Nothing is uploaded anywhere: the player sends
the file if they choose to.

After a crash, the next launch offers it once on the title screen
(`system.crashReport` is true; **Save report** runs `logs.export`, **Not
now** `logs.dismiss`). A screen of your own gets the same with
`actions.logs.export`, `actions.logs.dismiss`, `visibleWhen="system.crashReport"`,
and `logs.message` / `logs.exported` for what the last export said; the
Starter's title and settings show how. The words are stock text
(`stockText.logs.export`, `crash.message`, `crash.save`, `crash.dismiss`)
in English, Traditional and Simplified Chinese and Japanese, and a locale
string `ui.<key>` replaces them.

## Frame rate and power

A visual novel shows a still screen most of the time, so the Player does
not draw it over and over. After two frames that drew exactly the same
thing with no input, it sleeps until an event arrives (mouse, keyboard,
touch, gamepad, window) or something is due: the end of a voice line or of
a sound awaited by a script, a music intro handing over to its loop, the
pointer hiding. Typing text, timed waits, auto and skip mode, transitions,
videos, loading and pending script commands keep it drawing every frame.
Whatever the game did not report is noticed within 100 ms (250 ms once the
screen has been still for a second). On the Starter's title and on a line
waiting for a click this takes the Player from 5-11% of a core at the
display's refresh rate to under 1%.

The project setting `player.framePacing` adjusts it:

```json
"player.framePacing": {"vsync": true, "maxFps": 0, "unfocusedFps": 30,
                       "minimizedFps": 10, "idleSleep": true}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `vsync` | `true` | Wait for the display's refresh to present. |
| `maxFps` | `0` | Frames per second at most (0-1000). `0`: vsync paces the Player, or without vsync the display's refresh rate (60 when unknown). |
| `unfocusedFps` | `30` | Cap while the window has no keyboard focus; `0` keeps the foreground cap. |
| `minimizedFps` | `10` | Cap while the window is minimized, hidden or covered; `0` keeps the foreground cap. |
| `idleSleep` | `true` | Sleep while nothing on screen changes. |

`PRISMATIX_CONTINUOUS_RENDER=1` draws every frame for a run (the caps still
apply): if something only moves with it set, the game is not reporting
that it animates. The Web Player ignores all of this; the browser paces it
with `requestAnimationFrame` and throttles hidden tabs itself.

## Profiling the Player

`PRISMATIX_PERF=1` makes the Player log one line per second (frames,
average and worst frame time per phase, text cache size) and every frame
whose work takes 25 ms or more; a number instead of `1` sets that hitch
threshold in milliseconds. A hitch line lists notes such as `text-raster`,
`glyph-raster`, `sync-texture:<path>` or `save-slot` for what the frame did.

Text without an outline or effects is drawn from a glyph atlas (pages of
glyphs shared by every string; 32 MiB on desktop, 16 MiB on Android and
iOS). `PRISMATIX_TEXT_ATLAS=0` draws it from one texture per string again,
as the Web Players and SDL's software renderer do by default; `1` turns the
atlas on there.

For a timeline, write a trace and open it in [Perfetto](https://ui.perfetto.dev)
or `chrome://tracing`:

<!-- doc-test: skip — starts the game in a window -->
```sh
PrismatiXPlayer --profile-trace trace.json
PRISMATIX_PROFILE_TRACE=trace.json PrismatiXPlayer   # same, e.g. from prismatix run
```

The trace is Chrome trace-event JSON. Each frame is a `frame` slice with
its phases (`events`, `script`, `logic`, `stage`, `uiUpdate`, `uiRender`,
`present`) inside it and a `wait` slice before it for the time the loop
slept (frame cap or idle, see Frame rate and power), notes are instant
events, and counters (`textCacheKiB`, `textCacheEntries`, `textRasters`)
are tracks. The file is
written while the game runs and completed when it closes; a trace cut short
by a crash still opens. It grows by about 2 MB a minute while every frame
draws (much less on a still screen), so trace a session, not a whole
play-through.

## Testing with journeys

`prismatix test` plays a packaged game with scripts and fails when one
throws, so a build can be checked screen by screen without clicking through
it. Pack with the QA Player, which answers the test interface (the shipped
Player has none of it). Each GitHub Release of the engine has it for every
platform as `prismatix-qa-player-<version>-<platform>.tar.gz`; unpack it into
the runtime folder of the same version (it adds `bin/PrismatiXPlayerQA`
beside `bin/PrismatiXPlayer`):

<!-- doc-test: skip — <runtime> stands for the runtime folder, and prismatix test plays the journeys in the QA Player's window -->
```bash
prismatix pack . --output dist/qa --player <runtime>/PrismatiXPlayerQA.exe
prismatix test --package dist/qa
```

Journeys are `tests/journeys/*.ts` (or paths given on the command line).
Each gets a fresh Player with its own user data:

```ts
import type {PrismatixTestClient} from "@prisx/prismatix-cli/test";

// The default limit is 180 s; a long tour sets its own (--timeout overrides).
export const timeoutMs = 600_000;

export default async function tour(px: PrismatixTestClient) {
  await px.waitFor({appState: "title", idle: true});
  await px.jump("chapter2:after_school");
  // Click through lines until one matches, in one request.
  await px.advanceUntil({textContains: "放學後"});
  await px.screenshot("after-school.png");
  await px.advanceUntil({choices: true});
  await px.choose(0);
  await px.save(1);  // the thumbnail is the next Stage frame, without the HUD
}
```

- `px.advanceUntil(condition, {timeoutMs, maxLines})` takes the same
  conditions as `px.waitFor`. The Player clicks a few lines (and timed waits)
  per frame and checks the condition after each, so it never clicks past the
  line it looks for. It fails at a choice the condition does not ask for,
  when the story ends, and after `maxLines` (5000) lines; it returns the
  state with `advancedLines`.
- `px.save(slot)` keeps the state at the request and writes it once the next
  Stage frame is drawn, as the Save screen does, so the slot shows a real
  thumbnail. Inside `px.batch([...])`, which runs in one frame, `save` writes
  at once and without a thumbnail.
- `px.tap(x, y)` clicks at a point in game pixels; `px.tap(x, y, {button:
  "secondary"})` right-clicks. While the Player boots, `state.splash` names
  the startup screen on show (`{index, scene}`).
- Screenshots with relative paths go to `.prismatix/test-results/<journey>`.
  On failure the report shows the tail of the Player log and keeps the user
  data.


## Tool versions and engine checkouts

The global command delegates project commands to the exact local CLI pinned in the game's package.json. Commit that manifest and its lock. A missing or mismatched local CLI is diagnosed instead of silently using the global version. After preparation, dev/build use local packages and bundled runtime offline. Upgrade tool versions deliberately in a branch, reinstall the pinned dependencies, and test old saves and the packaged Player before distributing an update.

`PRISMATIX_NO_DELEGATE=1` turns the handoff off: the CLI that was started
runs every command itself, never reads or runs the project's
`node_modules/@prisx/prismatix-cli`, and never creates or follows the junction a
`link:`/`file:` dependency in the project's package.json would point at.
`create` still repairs the links it made itself to the CLI that is running.
Any value but empty, `0`, `false`, `no` or `off` turns it on, and it is read
once when the CLI starts. `prismatix doctor` says so, and
`locateProjectCli` in `@prisx/prismatix-cli/api` returns nothing. PrismatiX Studio
sets it so a project builds with the Studio's engine.

It is not a sandbox. A project's TSX screens still run when it is checked,
built or played (in a restricted child process), and its journey tests run
with your permissions, so only open projects you trust.
[security.md](security.md) says what runs, what the CLI limits and what it
does not.

If you intentionally link a local Engine checkout with `file:` dependencies
(`link:` in a pnpm project), run `pnpm run build` in that checkout after editing
CLI or Authoring SDK source. A missing or stale pinned CLI names the restore
command for the project's lock: `pnpm install --frozen-lockfile` or `npm ci`.
Local source packages carry a content-based build stamp; an out-of-date `dist`
now fails with `PXSDKBUILD1001` instead of silently running old compiler code.
Registry packages contain no source tree and do not perform this local check.

Engine contributors can pass a local build directory as `--runtime
out/build/x64-release/PrismatiXEngine`; a CLI linked from an engine checkout
finds that checkout's build by itself (`PRISMATIX_NO_CHECKOUT_RUNTIME=1` turns
this off), and `create` run from a checkout links the new project to it with
`file:` dependencies, so it works offline.

## Importing stories from other formats

### Artemis games

`prismatix import artemis <extracted-game> [project]` converts an extracted
Artemis game: scenes, save-ID sidecars and the story index, characters and
layered portraits, the gallery (`Content/game.pxgame`), the `characters` and
`storyAssets` fields of `prismatix.json`, and `docs/conversion-report.json`.
Defaults such as fade times, screen size and font sizes come from the game's
own `list_windows.tbl`. Anything that only this game does (act presets,
scrambled movie names, replay scenes, chapter rules, key bindings, asset roots)
goes in `artemis-import.json` beside `prismatix.json`, which the command
validates.

Re-running the import keeps the save IDs already in the sidecars, so saves made
with an earlier import still load. The output uses the short Story forms; pass
`--long-forms` to spell every argument by name. The importer does not copy the
original media into the project.

### KiriKiri (KAG3) games

<!-- doc-test: skip — needs a KAG game's extracted data folder -->
```bash
prismatix import kag ~/extracted/mygame/data my-game
```

`<data-folder>` is the game's data folder after you have extracted it
(`scenario/*.ks`, `bgimage/`, `fgimage/`, `bgm/`, ...); the importer reads no
`.xp3` archive. Scenarios may be Shift_JIS, UTF-8 or UTF-16 (detected per
file; `--encoding` or `"encoding"` forces one). Each `.ks` becomes a scene in
the chapter `kag` (`first.ks` is the entry), and the media the scripts name are
copied to `Assets/KAG` with the game's folder layout and short Story names.

- **Converts**: text with `[r]`, `[l]`, `[p]`, `[cm]`, `[er]`, `[ruby]`,
  `[font]` (size, colour, bold, italic), `[emb]` of a variable, `[nowait]`;
  labels (`*label|title` adds `[chapter title]`); `jump`/`call`/`return`;
  `link`...`endlink`, `button` and TyranoScript's `glink` followed by `[s]`
  as a `[choice]` (a link's `exp` is the option's body, run before the jump;
  its `cond`, and the `[if]`/`[elsif]`/`[else]` branch it sits in, hide the
  option; `[cm]`, `[er]` and `[ct]` erase the links collected so far);
  TyranoScript `#name` lines name the speaker until the next `#` line (`#`
  alone is narration); text right after `[l]` goes on in the line after a `[w]`;
  `if`/`elsif`/`else`/`endif`, `ignore` and `cond=` on any tag (on `[jump]`,
  `[call]`, `[return]` and `[s]` too; a `[s]` its `cond=` skips leaves its
  links for the next one); `eval`
  assignments (`f.` session, `sf.` profile, `tf.` session) with types taken
  from how each variable is used, declared with `[var]` (two names Story
  would read as one, such as `f.ＨＰ` and `f.HP`, stay two variables: the one
  not written as Story spells it gets a suffix, listed under `renamed`); `image`, `freeimage`,
  `layopt`, `move`, `backlay`/`trans`/`wt` (crossfade, universal with its rule,
  scroll as a slide or push); `quake`/`wq`; `playbgm`, `fadeinbgm`, `fadeoutbgm`,
  `stopbgm`, `playse` (buffer *n* is channel *n*+1), `fadeinse`, `stopse`,
  `wait`, `playvideo`. Macros are expanded at each call (`%attr|default` and
  `*` included). The back page is collapsed: back-page changes are staged with
  `transition=none` and revealed by the `[transition]` of their `[trans]`.
- **Speakers**: a `【name】` prefix (`namePattern`), a name tag such as
  `[nm t=name]` (`nameTags`) or a tag that always means one speaker
  (`speakerTags`) start a page's speaker, and every speaker becomes a character
  (`speakers` maps names to aliases). `sprites` rules turn layer images into
  character expressions (`[show]`); other layers become `[image layerN]`.
  `voiceBuffers`/`voiceTags` play voices with the next line. A message layer
  covering most of the screen (`[position]`) switches to NVL pages.
- **Approximated** (listed in the report with locations): text after an
  `[l]` and a command goes on in the message as an `[extend]` line, and text
  after an `[endif]` that only some branches left after an `[l]` starts a new
  message; a `[s]` whose links are all hidden by `cond=`, or all go to labels
  that do not exist, ends the story (KAG waits for good); labels a called
  label jumps on to run inside its call, as for Ren'Py below (a `[jump]` into
  a label that is also called calls it and returns); `void` and `null` are
  the empty value of the variable's type; a link's `[if]` branch is tested when the choice
  shows, so an `[eval]` between the link and its `[s]` is listed; a scroll transition is a wipe; a move along
  several points goes to the last one; left-centre and right-centre positions
  use the nearest slot; `xchgbgm` fades in; `tf.` variables are saved.
- **Left for you**: `[iscript]` blocks, conditions and assignments that are not
  simple TJS (`=== void` too), tags with `&expression` attributes and unknown
  tags stay as `; KAG` comments with file and line; after a `[jump]` the
  importer cannot follow (`target=&...`, a label that does not exist) the
  story stops with `[end]`. Media in formats the Player cannot read
  (`.tlg`, `.mid`, ...) are listed with their count: convert them under the
  same name and import again. Missing files are listed too.

### Ren'Py games

<!-- doc-test: skip — needs a Ren'Py game's source folder -->
```bash
prismatix import renpy ~/projects/mygame/game my-game
```

`<game-folder>` is a Ren'Py project's `game/` folder with its `.rpy` sources;
`.rpyc` and `.rpa` files are not read. Each `.rpy` file becomes a scene in the
chapter `renpy`, the scene with `label start` is the entry, and the images and
audio the scripts use are copied to `Assets/RenPy`.

- **Converts**: `label` (local labels too, names in any script), `jump`,
  `call` with arguments (by name or position), `return` (a returned value
  goes to `_return`; labels returning text, numbers and true/false keep
  them in `_return`, `_return_text`, `_return_number` and `_return_flag`,
  and a line after a call reads the one that label gives); a label with
  parameters is a subroutine whose parameters are its own, typed per label
  (renamed with `_` when a game variable has the name; one without a default
  starts empty, and a default that is not a literal is passed by each call
  that leaves it out); a label inside a called label's lines sees its
  parameters; labels whose names Story reads as one (`ｓｔａｒｔ２`,
  `start2`) or defined twice get names of their own, listed under `renamed`; `menu` with captions and `if` conditions, each option's block
  indented under it as its body (a closing `jump` becomes its `-> label`;
  `menu name:` is a label jumps may go to; a menu with no option goes on
  past it, as in Ren'Py);
  `while` as `[while]`; `if`/`elif`/`else`, with chained comparisons
  (`1 < x < 5` is `1 < x && x < 5`); `define`/`default` of `Character(...)` (name, `color`/
  `who_color` as the name colour, `what_prefix`/`what_suffix` written into the
  text, `kind=nvl`, `image=`) and of literal values; `$` assignments and
  `+=`/`-=`; `persistent.x` as profile variables; `scene`/`show`/`hide` with
  `at left|right|center` and `with` (dissolve and `Dissolve`, wipes and iris as
  rule transitions, `ImageDissolve` with its image, `vpunch`, `hpunch`,
  `flash`); `play`/`stop`/`queue` on music, sound, voice and audio with
  fades, `voice`, `pause <time>`, `window show|hide`, NVL characters and
  `nvl clear`; text tags (`{b}`, `{i}`, `{color}`, `{size}`, `{w=t}`, `{p=t}`,
  `{cps=*n}`, `{rb}`/`{rt}`, `【base｜reading】`) and `[name]` interpolation.
  Image statements and automatic images (`images/eileen happy.png`) give each
  character its expressions; a simple `layeredimage` (always, groups,
  attributes, defaults) gives `.pxportrait` expressions.
- **Translations**: `tl/<language>/` files become locales (`languages` maps
  language folders to locales). Each translated line is matched to its source
  line by the `# game/file.rpy:line` comment (or the original line quoted
  under it), `translate strings` translate menu options and character names,
  and lines without a usable translation keep the source text and are listed.
- **Approximated**: labels a called label goes on to by `jump` (or by
  running into them) run inside its call: when they come right after it in
  the file and are reached from nowhere else they are plain labels inside the
  subroutine, so a hub its menus jump away from and back to loops by
  `[jump]`; otherwise a `jump` into a label that is also called, out of a
  called label, or running into one, calls it and then returns (as Ren'Py's
  `return` does; more than 256 such jumps in a row without a return stop the
  story); a label reached that way which reads a parameter of the called
  label (Ren'Py keeps them while the call lasts) is listed; `None` is the
  empty value of the variable's type (`0`, `""`, `false`), which tests
  false as `None` does; a menu with no option to show
  shows its caption as a line; `{nw}` in the middle of a line goes on once the whole line has
  shown; `fade`, `pixellate`, moves and slides are crossfades or wipes;
  `queue` plays at once; say attributes of a character not on screen are left
  out; a menu option's block that holds a label keeps a label of its own.
  `{w}`, `{p}` and `{nw}` are `[w]`, `[w][br]` and `[nw]`, and `extend` is
  an `[extend]` line (translated from `tl/` like any line).
- **Left for you**: `python:` blocks, `init python`, screens, transforms and
  ATL, styles and Python that is not a simple assignment stay as
  `; RENPY UNTRANSLATED` comments with file and lines, and so does an
  assignment that would compile but mean something else (`x = a or b`, which
  picks a value in Python, or a value of another type than the variable's),
  a comparison with `None` (`if x is None:`, written as false), a `call`
  that leaves out a parameter whose default Story cannot work out, and a
  `jump` into the middle of a called label (to a `menu name:` inside it)
  from outside its call.
  `pause` without a time is `[wait]`.

Both importers write `docs/conversion-report.json`: converted lines by kind,
approximations and untranslated blocks with their locations (each block with
the `reason` it stays untranslated), unsupported
commands, missing media and media to convert. Their settings live in
`kag-import.json` or `renpy-import.json` beside `prismatix.json` (or
`--config <file>`). The imported project passes `prismatix validate`; a
re-import after the source changed keeps the save IDs of unchanged lines, as
the screenplay importer does.

### Writing your own importer

The Authoring SDK provides the output side of a story importer. A format
adapter decodes its own source files and translates their commands into
PrismatiX Story lines. The SDK checks those lines, assigns the adapter's
explicit execution IDs to an adjacent `.pxids.json` sidecar, and assembles a
multi-scene, multi-locale `story.pxindex`. It does not decode KAG, SCN, PSB, or
another game's proprietary format by itself.

```ts
import {assembleImportedStoryProject} from "@prisx/prismatix-authoring-sdk";

const imported = assembleImportedStoryProject({
  id: "example-story",
  entryScene: "intro",
  locales: ["en"],
  chapters: [{id: "main", title: "Main"}],
  scenes: [{
    id: "intro", chapter: "main", requiredLabels: ["start"],
    sources: {en: {
      path: "Story/en/intro.pxstory",
      lines: [
        {source: "*start", id: "original.intro.start"},
        {source: "Hello.", id: "original.intro.greeting"},
        {source: "[end]", id: "original.intro.end"},
      ],
    }},
  }],
});
if (!imported.valid) throw new Error(JSON.stringify(imported.diagnostics));
// Publish imported.value.files together, then compile the project.
```

An adapter can use `serializeStoryCommand` for named JSON arguments and
`createImportedResourceResolver` for unambiguous media lookup. It should
decode one source scene at a time rather than retain all raw source data. The
assembler takes the translated scenes and returns canonical index, Story,
and sidecar text without writing files. Write the returned files as one
reviewable set; a failed import returns no set to publish.

Every executable line must have a stable ID assigned from the original
source. Blank lines, comments, speaker declarations, and `choice.wait` do not
take IDs. The SDK rejects duplicate IDs within a shared identity namespace,
different ID or operation-kind sequences across locales, missing locales,
unsafe or colliding paths, and source or sidecar files above 16 MiB. A later
`compileStoryProject` or `compileProject` must still check command meaning,
resources, labels, and cross-scene jumps. The assembler does not infer how
two versions of a story should map old saves; use the [save migration
tools](#save-migration-anchors) for that review.

Assign an explicit ID to every executable line, labels included. When a
sidecar already exists, reconcile the new source against it with
`synchronizeAlignedStoryIdentityMap` or `synchronizeStoryIdentityMap` before
publishing: prior edits may have preserved IDs that a fresh import would
change.

A decoder for another engine's script format and the translation of its
commands stay in the importing project. Such an adapter can call
`buildImportedStorySource` per scene and keep its existing sidecar
reconciliation. The SDK provides a general index assembler and an
ambiguity-reporting media resolver; moving an older importer onto them is
project migration work, because its existing edited sidecars must remain
stable and its media fallback may choose among source assets with
game-specific rules. The SDK does not need those rules to support other
importers, and it is not a general KAG or PSB input decoder.

## Resolving assets while importing Story

An importer can enumerate media once and use the Authoring SDK to match names
from an external script format to project-relative resource paths. Pass only
paths that belong to the resource category being imported:

```ts
import {createImportedResourceResolver} from "@prisx/prismatix-authoring-sdk";

const indexed = createImportedResourceResolver([
  "Assets/Characters/hero.png",
  "Assets/UI/hero.png",
  "Assets/BG/school.png",
]);
if (!indexed.valid || !indexed.value)
  throw new Error(JSON.stringify(indexed.diagnostics));

const image = indexed.value.resolve("hero.png");
if (image.kind === "ambiguous")
  throw new Error(`Choose an exact path: ${image.candidates.join(", ")}`);
if (image.kind !== "found") throw new Error(`Missing or unsafe image: ${image.query}`);
// Write image.path into a Story resource argument.
```

Exact project-relative paths win. A bare name is case-insensitive and matches
the filename stem; if the name includes an extension, that extension must also
match. Multiple candidates produce `ambiguous` with deterministic, sorted
paths. The resolver never selects one by file size, directory order, or locale.
It rejects unsafe index paths, and a query with a directory never falls back to
another directory's basename. If two source paths differ only by case, even an
exact lookup is ambiguous: this avoids a project that works on one filesystem
and opens a different asset on another.

The input is an array of **already enumerated** project-relative paths. The
resolver does not walk folders, decode external formats, create asset UUIDs, or
register assets in the package. Continue to use Story static resource
references, `resourceIncludes`, or the project asset catalog for build-time
dependencies. Keep the source format decoder in its importer and report every
missing or ambiguous lookup before writing generated Story files.

To write a command after resolving its resources, use
`serializeStoryCommand(name, arguments)`. It quotes strings and encodes JSON
values so the Story parser can read them back:

```ts
import {serializeStoryCommand} from "@prisx/prismatix-authoring-sdk";

const line = serializeStoryCommand("show", {
  character: "hero", asset: "Assets/Characters/hero smile.png",
  transition: "auto",
});
if (!line.valid || !line.value)
  throw new Error(JSON.stringify(line.diagnostics));
// line.value can be appended to a .pxstory file.
```

This helper checks that the line is syntactically parseable; project
compilation still checks whether the command, resource, character, and flow
targets are valid. `[if ...]` uses an expression grammar and must be authored
separately. To keep save identities stable across reimports, follow the Story
sidecar workflow in the Authoring SDK README; neither helper writes files or
silently updates a published identity map.

## Android (experimental)

> **Status: builds, not yet run on a device.** The arm64 Player library,
> the Gradle project and `prismatix pack --target android` have produced
> debug and signed release APKs and an AAB from the `minimal` starter on a
> Windows host. Nothing has been installed on a phone or emulator yet, so
> runtime behaviour on Android (rendering, audio, lifecycle, touch,
> text-to-speech) is unverified. Please update this page after the first
> device run.

This page covers phases A0–A2 of the Android plan in the
2026-09-30 release review.

### What is verified

| Area | State | Where |
| --- | --- | --- |
| arm64-android vcpkg dependencies | All 27 target ports build from a Windows host (NDK r27d) | `vcpkg/triplets/arm64-android-prismatix.cmake` |
| `libmain.so` | Links; stripped 19.6 MB; needs only FFmpeg and system libraries; 16 KB pages | `android-arm64` preset |
| Gradle project | `assembleDebug`, `assembleRelease`, `bundleRelease` succeed | `packages/cli/templates/android` |
| `prismatix pack --target android` | Builds the APK (and AAB when signing is configured) | [below](#build-an-apk) |
| Reading the package from the APK | Tested on desktop through SDL only | `Engine/IO/FileSource.h` |
| Background, foreground, low memory, terminate | Rules unit-tested on Windows only | `Engine/Platform/AppLifecycle.h`, `Engine/Runtime.cpp` |
| Touch gestures and `platform.touch` | Unit-tested with synthetic finger events | `Engine/Platform/TouchGestures.h`, [Touch input](#touch-input) |
| Text-to-speech (self-voicing) | Compiles; JNI to `android.speech.tts.TextToSpeech` | `Engine/Accessibility/SpeechService.cpp`, `PrismatiXSpeech.java` |
| TalkBack (screen reader tree) | Not supported | `Engine/Accessibility` |
| Native extensions (`android-arm64`) | Loaded, verified and called on the Android 15 x86_64 emulator through ARM translation | [native-extensions.md](native-extensions.md#android) |
| Play Asset Delivery | Not started | phase A3 |

### Prerequisites (host)

- Android SDK with `platforms;android-35` and `build-tools;35.0.0`, and
  `ANDROID_HOME` pointing at it. The template turns off AGP's automatic
  SDK downloads, so a missing package fails the build by name.
- Android NDK r27 or newer; set `ANDROID_NDK_HOME`.
- JDK 17 or newer in `JAVA_HOME`, and Gradle 8.9 or newer (tested with
  JDK 21 and Gradle 8.11.1). The first Gradle run downloads the Android
  Gradle Plugin from Google's Maven repository into `GRADLE_USER_HOME`.
- vcpkg (`VCPKG_ROOT`; Visual Studio's bundled copy works) and the desktop
  build of this repository: the Android build runs the host `shadercross`
  to compile built-in shaders.

### Build `libmain.so`

<!-- doc-test: skip — builds the Android Player with the Android NDK -->
```sh
cmake --preset android-arm64
cmake --build --preset android-arm64
```

The preset chain-loads the NDK toolchain into vcpkg with the overlay
triplet `arm64-android-prismatix`: API 26, release-only, everything static
except FFmpeg, which is LGPL and ships as replaceable shared libraries.
The preset assumes a Windows host (`VCPKG_HOST_TRIPLET=x64-windows` and the
`shadercross.exe` path); on macOS or Linux, override both. To keep the
large Android trees off the system drive, add
`-B <dir> -DVCPKG_INSTALLED_DIR=<dir>/vcpkg_installed`.

Each Player directory is self-contained:

- `android/shipped/arm64-v8a/`: stripped `libmain.so`, the FFmpeg
  `lib*.so` files and `prismatix-player.json`. Pass this folder to the CLI.
- `android/shipped/symbols/arm64-v8a/libmain.so`: unstripped, for
  `ndk-stack`.
- `android/qa/...`: the QA Player with the QA IPC server. The CLI
  refuses to ship it.

Notes from the first build:

- NDK r27's libc++ 18 needs `-fexperimental-library` for `std::jthread`
  and `std::stop_token`, and has no floating-point `std::from_chars`
  (the engine uses `px::ParseFiniteDouble`).
- vcpkg's `harfbuzz.pc` asks for `-lc++` (the shared C++ runtime); the
  build drops it because `libc++` is linked statically.
- Configure fails if the template's SDL Java glue
  (`app/src/main/java/org/libsdl/app`, copied from the SDL source release)
  differs from the native SDL version. When vcpkg updates SDL, copy the
  matching release's `android-project/app/src/main/java/org/` over it.

### Build an APK

Add the Android settings to `prismatix.json`:

```json
"distribution": {
  "android": {
    "applicationId": "com.example.firstlight",
    "versionCode": 3,
    "versionName": "1.2.0",
    "label": "First Light",
    "icon": "Assets/Branding/icon-512.png",
    "keystore": {
      "path": "../keys/upload.jks",
      "alias": "upload",
      "storePasswordEnv": "FIRSTLIGHT_STORE_PASSWORD",
      "keyPasswordEnv": "FIRSTLIGHT_KEY_PASSWORD"
    }
  }
}
```

Only `applicationId` is required. `versionName` defaults to the project
`version`, `label` to the project name, and the orientation follows the
resolution (landscape unless taller than wide). `icon` is a square PNG
(48–4096 px). The keystore names environment variables; passwords never go
in the file, and a `*pass*` key in `keystore` is rejected.

<!-- doc-test: skip — Android packaging with the Android SDK and Gradle; the options in brackets are optional -->
```sh
prismatix pack my-game --target android \
  --android-player out/build/android-arm64/android/shipped/arm64-v8a \
  [--artifact <built artifact>] [--gradle <gradle or its install dir>] \
  [--android-sdk <dir>] [--output <dir>] [--debug]
```

- Without a keystore (or with `--debug`) the result is a debug-signed
  `dist/<id>-android/<id>-debug.apk` for testing.
- With a keystore it is a signed `<id>.apk` plus `<id>.aab` for Play.
- `<output>/build/package` holds the packed game (reused when unchanged) and
  `<output>/build/gradle` the Gradle project (Gradle's caches survive
  between runs). The game goes into `assets/` stored uncompressed, laid out
  as on desktop (`Package/…`, `Content*.pdx`, `Notices/`); the desktop
  Player and its libraries are left out.

To do the same by hand, copy the template, put the `.so` files in
`app/src/main/jniLibs/arm64-v8a/`, the packed game in
`app/src/main/assets/`, optionally write `prismatix.properties` (keys:
`applicationId`, `versionCode`, `versionName`, `screenOrientation`,
`keystore`, `keyAlias`, `storePasswordEnv`, `keyPasswordEnv`), and run
`gradle assembleDebug`.

Install and watch the log on a device:

<!-- doc-test: skip — needs adb and an Android device -->
```sh
adb install -r dist/<id>-android/<id>-debug.apk
adb logcat -s SDL SDL/APP PrismatiX
```

#### How the Player finds the game

`io::PackageFileSource()` is `SdlFileSource()` on Android. The Player opens
`Package/manifest.json`, every `*.pdx` shard and any VFS directory mount
through `SDL_IOFromFile`, which tries the app's internal storage first and
then the APK's `assets/`. Files that a later download places at the same
relative path in internal storage would be picked up first; nothing uses
this yet. Saves, settings, the profile and logs use `SDL_GetPrefPath`.
Signed single-file updates (`Package/updates`) are scanned with
`std::filesystem`, so they do not apply on Android yet. Keep APK assets
under about 1–2 GiB for side-loading; larger games need Play Asset
Delivery (phase A3).

#### Lifecycle

The Runtime registers an SDL event watch. These rules are unit-tested on
Windows; they have not run on a phone.

- **Leaving the foreground:** the Player saves first, then all media pauses.
  The save goes to the autosave slot if a game is in progress, followed by
  the settings and profile, and the Player waits for the writes. Nothing is
  rendered until the app returns.
- **Returning:** only the audio tracks and videos the lifecycle paused
  resume. The frame clock restarts, and text density is recomputed for the
  new surface size.
- **Low memory:** drops textures not drawn in the last frame, font files no
  open font uses, and unreferenced decoded audio.
- **Texture budget:** resident textures are trimmed, least recently drawn
  first, to 192 MiB on Android and iOS (512 MiB on desktop); a texture drawn
  in the last frame always stays. `"player.textureBudgetMiB": {"mobile": 256}`
  in the project settings changes it (32-16384, `desktop` likewise).
  `distribution.transcode` shrinks the APK's media but not this figure:
  textures are decoded to RGBA either way.
- **Terminating:** saves again only if the game ran since the last
  background save, then quits.
- `SDL_EVENT_RENDER_TARGETS_RESET` and `SDL_EVENT_RENDER_DEVICE_RESET`
  recreate the renderer's offscreen targets. A device reset also reloads
  file textures.

### Touch input

Fingers are turned into gestures. Each gesture fires the same command the
mouse, keyboard or gamepad already fires:

| Gesture | Same as | Default effect |
| --- | --- | --- |
| Tap | Left click | Advance the text, or activate the control under the finger |
| Long press (0.5 s) | `toggle-ui` (H) | Hide or show the message window |
| Two-finger tap | Right click | Close the open menu (back one screen); in the game, whatever right click does |
| Swipe up | `backlog` (B, wheel up) | Open the backlog |
| Drag | Held left button | Sliders and other draggable controls |

The Android Back button is a right click too.

A tap acts when the finger lifts, so a swipe or long press never advances
the text as well. SDL's synthetic mouse copies of touches are ignored.
Mouse, keyboard and gamepad input is unchanged.

`platform.touch` is Player UI data (boolean), so TSX can show
touch-friendly variants:

```tsx
<Group name="TouchToolbar" visibleWhen="platform.touch" ... />
<Group name="HoverDock" visibleWhen="!platform.touch" ... />
```

The project setting `player.touchProfile` controls both:

| Value | Gestures | `platform.touch` |
| --- | --- | --- |
| `"auto"` (default) | on | `true` while the last pointer input was a finger |
| `"on"` | on | always `true`: preview touch layouts on desktop |
| `"off"` | off; the first finger acts as a plain mouse pointer | always `false` |

### Detecting the platform

The device the game runs on is fixed Player UI data:

| Key | Value |
| --- | --- |
| `platform.os` | `"windows"`, `"macos"`, `"linux"`, `"android"` or `"ios"` |
| `platform.mobile` | `true` on Android and iOS |
| `platform.desktop` | `true` everywhere else |

On mobile the game is always fullscreen: the Player ignores
`set.fullscreen.off`, so dim or disable a window-mode choice there:

```tsx
<Group name="ScreenMode" enabledWhen="platform.desktop">...</Group>
```

Runtime scripts read the same thing as `ctx.platform` (`{os, mobile}`).

### Verification checklist for the first device run

1. The APK installs, the title screen appears, and logcat shows
   `Mounted archive 'Content.pdx' (… source=sdl)`.
2. A full branch of the `minimal` template plays to the end.
3. Pressing Home during dialogue saves to the autosave slot, audio stops,
   and returning resumes audio and the text.
4. Swiping the app away from recents, then relaunching, lets you load the
   autosave.
5. Video plays, pauses when backgrounded, and resumes.
6. Every gesture in the touch table works, and taps land on the control
   under the finger even when the game is letterboxed.
7. With self-voicing on, each dialogue line is spoken.

Record what broke and how you fixed it here.

## iOS (experimental)

`pack --target ios` turns a game into an iOS app on a Mac with Xcode. It is
experimental: CI builds the iOS Player for the simulator and plays the
Starter sample to its title screen there, but nothing has run on a device or
gone through App Store review.

<!-- doc-test: skip — builds the iOS Player with Xcode on macOS -->
```bash
cmake --preset ios-arm64 && cmake --build --preset ios-arm64     # once per engine version; ios-simulator-arm64 for the simulator
prismatix pack my-game --target ios --ios-player out/build/ios-arm64/ios/shipped
```

The presets build the Player and the QA Player as app bundles (iOS 15 or
later, arm64, Metal through SDL_GPU, every library linked statically) into
`out/build/<preset>/ios/shipped` and `.../ios/qa`, beside a
`prismatix-player.json` that `pack` checks. `pack` packs the game, copies it
into a copy of the Player's bundle (the Player finds `Package/` in its bundle
as it does beside a desktop executable), writes the game's `Info.plist`,
compiles a black launch screen (`ibtool`) and an app icon made from the
project's own PNG (`sips`, `actool`), and writes `dist/<id>-ios/<name>.app`;
a device build also gets `<name>.ipa`. `distribution.ios` sets it up:

```json
"distribution": {
  "ios": {"bundleIdentifier": "jp.hikari-works.hikari", "displayName": "Hikari", "orientation": "landscape",
          "minimumOsVersion": "16.0", "icon": "Assets/Branding/icon-1024.png", "multitasking": false},
  "signing": {"ios": {"identity": "Apple Distribution: Hikari Works (ABCDE12345)", "teamId": "ABCDE12345",
                      "provisioningProfile": "signing/Hikari_AppStore.mobileprovision"}}
}
```

- `bundleIdentifier` defaults to `distribution.macos.bundleIdentifier`, then
  `com.example.<id>`; `orientation` to landscape for a game wider than tall;
  `icon` to `distribution.icon` when that is a PNG (use 1024x1024, opaque).
- The app is full screen with the status bar hidden (`multitasking: true`
  allows iPad split view), declares no network exceptions to App Transport
  Security, and requires arm64 and Metal.
- Signing: a simulator build is signed ad hoc. A device build is signed with
  `identity` (or `PRISMATIX_IOS_IDENTITY`) and the provisioning profile
  (`provisioningProfile` or `PRISMATIX_IOS_PROVISIONING_PROFILE`), whose
  entitlements it claims unless `entitlements` names a plist; the identity's
  certificate must be in the keychain (see the keychain import under
  [Signing your game](#signing-your-game)). Without an identity the `.ipa` is
  unsigned, for a distribution tool to sign. `--no-sign` skips it.
- Native extensions cannot be packed for iOS (PXCLIEXT1101); JavaScript
  extensions run.

**Not for the App Store yet.** An iOS app links FFmpeg statically, which
the LGPL does not allow without letting users relink it, so do not submit an
iOS build to the App Store or TestFlight until FFmpeg ships as replaceable
frameworks; use it for testing on your own devices.

What is not verified yet: running on a device, App Store submission and
review (export compliance for the archive encryption, privacy manifests),
iPad layouts, touch-only play of every stock screen, background audio and
the lifecycle (save on backgrounding) on a real device, and the LGPL
obligations of linking FFmpeg statically into an App Store app (users must
be able to relink; consider dynamic FFmpeg frameworks before shipping).

## Verifying a runtime bundle release

Native build instructions are in the [contributor section](../README.md#building-the-engine). Release engineers run:

<!-- doc-test: skip — the clean-install journey: --mock runs as pnpm run phase1:acceptance:mock in the JavaScript CI job; the other needs an installed runtime -->
```bash
node scripts/phase1-clean-install.mjs --mock --keep
node scripts/phase1-clean-install.mjs --runtime /path/to/installed-runtime --keep
```

Here `--runtime` supplies binaries for the candidate npm package; it is never passed to the simulated author CLI. The harness serves candidate packages through a loopback registry, installs the CLI globally with pnpm (`--package-manager npm` tests the npm path instead) into a temporary prefix, creates the project with the same package manager, watches edit/error/repair, closes the registry, reopens offline, builds and launches Player. Failed workspaces are retained; `--keep` also retains success evidence. Mock proves orchestration only. Native acknowledgements and launch do not prove visual interaction, audio or glyph correctness.

Windows x64, Linux x64 and macOS x64/arm64 are intended desktop targets. Each exact platform/architecture needs its own candidate evidence. WASM Preview is separate from Web game distribution. Web export ([web-export.md](web-export.md)) is experimental; mobile and console shipping are outside this desktop release.
