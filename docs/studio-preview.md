# Studio Preview (WASM)

PrismatiX Studio shows what the engine draws, not a re-implementation: its Story
stage, its Live preview panel and its Screens editor run the engine's own
RuntimeCore compiled to WebAssembly, the **WASM Preview** (`PrismatiXPreviewWasm`:
its exports in `Applications/PreviewWasmMain.cpp`, the preview session in
`Applications/PreviewWasm/`). It is a Studio-only target: it cannot be
packed as a shipping Player (that is the Web Player, see [web-export.md](web-export.md)),
and it leaves out what a browser cannot do the native way (video, platform speech,
native extensions, saves; the protocol reports them as unsupported).

## Build it

You need the Emscripten SDK (active in the shell, `emsdk_env`), CMake 3.21+ and Ninja.

```bash
pnpm run build:wasm-preview
```

This configures `out/build/wasm-preview` once with the `wasm-preview` preset,
builds the target and checks the module in Node (`scripts/test-wasm-preview.mjs`:
the protocol, Unicode parity and the memory surface). The output, in
`out/build/wasm-preview/PrismatiXEngine/`, is

| File | What it is |
| --- | --- |
| `prismatix-preview.mjs` | ES module factory `createPrismatiXPreview` |
| `prismatix-preview.wasm` | RuntimeCore, QuickJS, SDL 3 and the default font |
| `prismatix-preview.wasm.map` | source map of the Release build |
| `preview-contract.json` | protocol and schema revision, engine version and commit, surfaces |

`-- --package <folder>` also copies those files to a folder, for example for
`scripts/bundle-engine.mjs --preview <folder>` in the Studio, which ships them
inside an installer next to the CLI of the same version.

CI builds and checks the same files on every push and pull request (the
`emscripten-preview` job) and uploads them, laid out as `--package` lays them
out, as the artifact `PrismatiX-WASM-Preview-<commit sha>` (kept 14 days), so
the Studio can test against any commit's Preview without Emscripten:

```bash
gh run download <run id> -R PrisX/PrismatiXEngine -n PrismatiX-WASM-Preview-<sha> -D <folder>
```

By hand, the same build is:

```bash
emcmake cmake --preset wasm-preview
cmake --build out/build/wasm-preview --target PrismatiXPreviewWasm
node scripts/test-wasm-preview.mjs out/build/wasm-preview/PrismatiXEngine/prismatix-preview.mjs
```

Configure with `-DBUILD_TESTING=ON` to have CTest run that check too
(`ctest --test-dir out/build/wasm-preview -L wasm`). The protocol and session rules
are also covered natively, without Emscripten, in a desktop build:

```bash
ctest --test-dir out/build/x64-release -L preview
```

(`PrismatiX.Preview.WasmProtocol`, `PrismatiX.SDK.PreviewSessionContract`,
`PrismatiX.Preview.WasmEntrypointNativeCompile` and the performance,
localization and progression contracts).

On Windows, Emscripten builds its system libraries from its own source folder
into its cache with relative paths, so the cache (`EM_CACHE`) must be on the
same drive as the Emscripten SDK.

## How the Studio uses it

The Studio finds the module of the project's engine: `PRISMATIX_PREVIEW_DIR`,
then the engine checkout its CLI comes from (the build output above, then
`out/package/wasm-preview`), then the engine bundled with the Studio. It uses one
only if `preview-contract.json` passes `checkPreviewContract()` from
`@prisx/prismatix-authoring-sdk`: the protocol and schema it speaks, the `memory`
surface, and the [version rule](#version-rule) against the project's
`@prisx/prismatix-cli`; otherwise it says which and keeps its own sketch.

### Version rule

| Preview | Project | Result |
| --- | --- | --- |
| same version | | drawn |
| `0.1.0` | `0.1.0-rc.2`, `0.1.3` | drawn; `PXPREVIEW-VERSION-002` (info) names the older side |
| `0.1.x` | `0.2.0` | refused: `PXPREVIEW-VERSION-001`, older side and what to update |
| any | unreadable | drawn; `PXPREVIEW-VERSION-003` (warning) |

The same major.minor line draws; protocol and schema revisions must match
exactly. `previewCompatibility(previewVersion, projectVersion)` returns
`{compatible, code, severity, older, message, fix}`; an apply carrying
`projectEngineVersion` is checked the same way by the module, and a refused
one is not applied. Both sides are tested against
`Contracts/fixtures/preview-compatibility.json`. `preview-contract.json` says
`compatibility.rule: "sameMajorMinor"` and its `engineLine`.

A UI screen made for a newer engine may bind stock words this engine lacks
(`stockText.<key>`) or a locale string the project lacks (`strings.<key>`):
the control keeps its own text and `PXUI2124` (warning) names the key,
instead of the screen failing.

It compiles the game with `prismatix build --artifact-only`, writes the compiled
files under `/project` in the module's file system, and drives it through the
Preview protocol (`Engine/Preview/PreviewProtocol.h`):

1. `px_preview_create({"surface": "memory", width, height, logicalWidth, logicalHeight})`.
   The **memory surface** uses SDL's dummy video and audio drivers and its
   software renderer, so the module touches no DOM and runs in a Web Worker.
   Each `px_preview_tick` then leaves the frame in memory: `px_preview_frame`
   returns `{serial, width, height, RGBA pixels address}` as four 32-bit words.
   The default `"canvas"` surface draws into a page canvas with WebGL instead.
2. `px_preview_apply` with an `apply` envelope whose `runtimeIr` is the compiled
   Runtime IR (its `committedRevision` must be 1 or more and match the envelope).
   Like the native Preview and the Player, the apply also reads the compiled
   project's resolution, its authored UI routes (`uiEntryPoints`) and its default
   locale's strings and font chain. With `uiScene`, it shows that screen instead.
3. `px_preview_control` with `seekStory` (`operation`, `branchPath`), `play`,
   `continue`, `advance`, `selectChoice`, `input` (`pointerClick` in logical
   coordinates; the pointer hovers for one frame before it presses, as a mouse
   does) and the rest of the commands in `PreviewWasm/WasmPreviewControl.cpp`.
   A `branchPath` lists the option chosen at each choice; `-1` stands for a
   timed choice (`[choice duration=...]`) that ran out, which checkpoints
   record the same way. `selectChoice` refuses a greyed-out option
   (`PXPREVIEW1005`).
4. `px_preview_drain_events` after each call: `state`, `runtimeFocus`,
   `diagnostics`, `output`, `debug`, `crashed`.

Pass large envelopes (a big game's Runtime IR) through the heap (`_malloc`, then
the pointer): `cwrap`'s `"string"` copies its argument onto the 1 MiB wasm stack.
Better, write the Runtime IR file's bytes straight into the module with
`px_preview_stage_runtime_ir(handle, byteLength)` (it returns where) and leave
`runtimeIr` out of the next apply or patch envelope's payload: the module then
holds one copy instead of three (the envelope, the JSON parser's buffer and
the request), and wasm memory, which never shrinks, stays smaller. Stage the
compiled `Runtime/main.pxir` as it is: its binary form (format revision 2,
[shipping.md](shipping.md#runtime-ir-format)) is several times smaller than
JSON and parses faster; JSON text (revision 1) is still accepted. The
envelope's own `runtimeIr` field stays JSON text.

## One screen (Screens editor)

An apply may show one UI screen with sample data instead of the story. Payload
fields, all optional:

| Field | Value |
| --- | --- |
| `uiScreen` | `title`, `hud`, `dialogue`, `choice`, `nvl`, a [HUD state](#hud-states) (`input`, `confirm`, `auto`, `skip`, `hidden`), `save`, `load`, `backlog`, `gallery`, `settings`, `licenses`, or a route in `uiEntryPoints` |
| `uiScene` | the edited screen document; it replaces that screen (`dialogue`, `choice`, `nvl` and the HUD states are the `hud`). Without `uiScreen` it is the title, as before |
| `uiSampleData` | sample data, below |
| `uiLocale` | `"ja"` or `{"locale": "ja", "strings": {...}, "fonts": [...]}` |
| `projectEngineVersion` | the project's CLI version, for the [version rule](#version-rule) |

With `uiScreen` the story holds still behind the screen (on the sample's
`background`, else the project's first background). The `state` event says
`uiScreen`, `uiLocale`, `sampleDataVersion` and `previewEngineVersion`.
Malformed fields are refused: `PXWASM-PROTOCOL-011` (uiScreen), `-012`
(uiSampleData), `-013` (uiLocale), `-014` (projectEngineVersion).

**UI language.** `uiLocale` needs no Story localization document: the
project's `Content/Localization/<locale>.json` strings when it has them (as
`strings.<key>` UI data, the Story's text and `ui.<key>` replacing stock
words), the engine's stock words in that language, and the locale's font
chain. `strings` and `fonts` given in the field win. Without project strings
for the tag, `PXWASM-LOCALE-002` (info) says so. The project's default locale
is applied the same way when no `uiLocale` is sent.

**Sample data** (`Engine/Preview/UiSampleData.h`). Every section or field left
out is a built-in sample in the UI language (English, Traditional or
Simplified Chinese, Japanese), with the project's pictures:

```json
{"format": "PrismatiXUiSampleData", "version": 1, "locale": "ja",
 "background": "Assets/Backgrounds/street.png",
 "saves": {"page": 1, "pages": 5, "slots": [
   {"slot": 0, "chapter": "第一章", "date": "2026-04-03T21:14", "comment": "…", "image": "Assets/…png"},
   {"slot": 1, "empty": true}, {"auto": true, "date": "2026-04-03T21:20"}]},
 "backlog": [{"speaker": "白音", "text": "…", "voice": true}, {"text": "…", "choice": true}],
 "choices": {"options": ["駅まで走る", {"text": "…", "disabled": true, "reason": "…"}],
             "timed": true, "timeLeft": 0.65, "seconds": 7},
 "dialogue": {"speaker": "白音", "text": "…", "nvl": false, "nvlLines": [], "face": "…"},
 "input": {"prompt": "名前を入力してください", "value": "湊"},
 "confirm": {"operation": "exit"},
 "settings": {"master": 100, "bgm": 80, "se": 90, "voice": 100, "textSpeed": 30, "textScale": 1,
              "skipReadOnly": true, "fullscreen": false, "highContrast": false, "reducedMotion": false,
              "selfVoicing": false, "timedChoices": true, "language": "ja", "languages": ["ja", "en"]},
 "gallery": [{"title": "…", "image": "…", "locked": false}]}
```

`date` is shown as the Player shows a save (`04/03 21:14`; `subtitle`
replaces it); volumes are percent. Pictures must be in the build. Without a
Studio `gallery` the project's gallery is shown, its later half locked.
Problems never stop the screen: `PXPREVIEW-SAMPLE-001` (not sample data,
error), `-002` (a newer `version`: known fields read), `-003` (a field of
the wrong type, named in `source.property`), `-004` (a picture not in the
project); the built-in sample is shown there.

<a id="hud-states"></a>**HUD states.** Each is the HUD with the sample line, as the
Player shows it in that state:

| `uiScreen` | What shows |
| --- | --- |
| `input` | the `[input]` panel: `input.prompt` from `input.prompt`, the `TextInput` field holding `input.value` (selected, focused) |
| `confirm` | what the Player asks before `confirm.operation` (default `exit`; any `player.confirmations` key): the project's `ConfirmDialog` with `dialog.kind.<kind>` when the project lists the operation, else the screen's `SystemConfirm` (`exit`, `resetSettings`) or `TitleConfirm` (`returnToTitle`) |
| `auto`, `skip` | the line with `hud.auto` / `hud.skip` on |
| `hidden` | the Stage alone, as after `hud.hide` |

The preview defines `dialog.visible`, `dialog.skipNext` and
`dialog.kind.<kind>` for the project's `player.confirmations`, as the Player
does, so a HUD with a `ConfirmDialog` binds in every preview. A HUD that would
show nothing says so (info): `PXPREVIEW-HUD-001` (no `TextInput`: `[input]`
stores its default without asking), `PXPREVIEW-HUD-002` (nothing asks before
the operation: the Player does it at once).

**Reduced motion** follows the Player's `reducedMotion` setting: the
`reducedMotion` create option, the control command
`{"command": "setReducedMotion", "value": true}` (native Preview: request
`setReducedMotion`), or the settings screen's own toggle. It stills
automatic direction, dialogue effects and HUD slides, and scripts read it.
