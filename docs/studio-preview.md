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

Each engine release carries the same files, built at the release commit, as
the asset `prismatix-wasm-preview-<version>.tgz` (flat, listed in
`SHA256SUMS`); its `preview-contract.json` names that version and commit,
which the release workflow checks. An installer takes the Preview from there:

```bash
gh release download v<version> -R PrisX/PrismatiXEngine -p 'prismatix-wasm-preview-*.tgz' -p SHA256SUMS
```

The `preview-player-parity` job then draws a line with the stock HUD, and
with a look whose message window slides in, in that Preview (sought to the
line and drawn once, as the Studio does) and in the QA Player, and compares
the message window (`scripts/test-preview-player-parity.mjs`). After a seek
the Preview shows the line at rest: the HUD's show transitions have ended and
the wait mark follows the last character; controls without a font of their
own use the project's UI font (`player.uiFont`, else its language's first
font), as in the Player. Locally:

```bash
node scripts/test-preview-player-parity.mjs --cli packages/cli/dist/src/cli.js \
  --packager <PrismatiXPackager> --player-qa <PrismatiXPlayerQA> \
  --preview out/build/wasm-preview/PrismatiXEngine/prismatix-preview.mjs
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
| a `preview-contract.json` with no `format` (an older or unknown build) | | drawn with `PXPREVIEW-VERSION-004` (warning) when it speaks the Studio's protocol and surface; otherwise refused with `PXPREVIEW-VERSION-004` and `problem: "unknownBuild"` |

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

The Preview loads the extensions `project.pxproject` lists, in its order,
as the native Preview Host and the Player do: the project's own and the
installed packages (`Content/Extensions/<owner>/<name>/`) alike. The
apply's `runtimeFiles` need not name them; a manifest it names that the
project does not list is refused (`PXWASM-SCRIPT-009`), and a changed list
or manifest needs a new Preview session (`PXWASM-SCRIPT-002`). Native
libraries are never loaded here: their services are missing and a request
says the Preview does not load them.

An extension's screens play as in the Player, in this Preview and in the
native Preview Host: their buttons run the extension's Actions (TIPS, the
map), and under a story overlay (`ctx.ui.defineOverlay`, the phone) the Story
keeps running and a click that no control takes advances it. The native
Preview Host takes a click as the request `pointerClick` (`x`, `y` in logical
coordinates; answered `pointerClickQueued`, the click lands over the next three
frames).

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
for the tag, `PXWASM-LOCALE-002` (info) says so. A UI string the language
lacks or leaves empty shows in the project's source language
(`defaultLocale`), as in the Player, never as an empty label;
`PXWASM-LOCALE-003` (info) counts them. The project's default locale is
applied the same way when no `uiLocale` is sent.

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
 "gallery": [{"title": "…", "image": "…", "locked": false}],
 "variables": {"日期": "4月1日", "體力": 72, "背包": ["key", "potion"]},
 "data": {"ext.tips.unread": 3}}
```

**Values on screens.** A screen shows Story variables (`vars.<name>`,
`.text`, `.percent`, `.items`, ...) and extension data (`ext.*`) as the game
would, never a `{…}` placeholder: the Story's current values once the
Preview has run it to a line (its backlog has one, for example after a seek
or a patch of a running Story); before that the sample's `variables` (by the
name the Story declares, a value of the same kind), and each declared
default for the rest. Extension data the loaded extensions published shows
as they set it; `data` (paths under `ext.`) fills the paths none has. The
native Preview Host does the same for `applyUiScene`: an optional
`sampleData` field (this format) and, in the `uiApplied` response,
`sampleDiagnostics` for samples it could not use. There the sample's
variables also stand over the Story's once it has run, for the names the
sample gives; the rest are the line's values. Conditions on numbers compare
those values. The `uiRuntime` debug event lists the previewed screen's
controls as they show (`uiControls`: name, type, visible, enabled, text; the
first 64, `uiControlsTruncated` when there are more), as the runtime state
does for the HUD. An edit that only changes properties (a patch) leaves a
bound property showing its binding's value.

`date` is shown as the Player shows a save (`04/03 21:14`; `subtitle`
replaces it); volumes are percent. Pictures must be in the build. Without a
Studio `gallery` the project's gallery is shown, its later half locked.
Problems never stop the screen: `PXPREVIEW-SAMPLE-001` (not sample data,
error), `-002` (a newer `version`: known fields read), `-003` (a field of
the wrong type, named in `source.property`; also a variable's sample of
another kind and a `data` path outside `ext.`), `-004` (a picture not in the
project), `-005` (a sample for a variable the game does not declare); the
built-in sample, or the declared default, is shown there.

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

## Story debugger

The Story debugger stops a running story at a line, steps through it line by
line, into and out of [your own commands](story-reference.md#typed-parameters-your-own-commands)
and [subroutines](story-reference.md#subroutines-call-with-values-and-a-result),
shows the call stack and every variable with its type and scope, sets a
variable while the story is paused, and evaluates watch expressions at every
stop. One protocol (`Engine/Session/StoryDebugger.h`, revision 1), carried by
every host the Studio talks to:

| Host | Send | Answer | Later |
| --- | --- | --- | --- |
| WASM Preview | `px_preview_control` command `debug`, payload `{"request": {...}}` | `debug` event `{"kind": "storyDebug", "response": {...}}` | `debug` events `{"kind": "storyDebug", "event": {...}}` |
| native Preview Host (`prismatix dev`) | request `{"type": "storyDebug", "request": {...}}` | response type `storyDebugResult`, `result` | `debug` events `{"scope": "storyDebug", "event": {...}}` |
| development Player (`prismatix run --dev`, DevSession) | op `debug`, body `{"request": {...}}` | reply `{"response": {...}, "events": [...]}` | op `debugEvents` (below), or the next `debug` reply's `events` |

A shipped game has none of these channels (the development session only
exists in a development Play package), so it cannot be debugged. A WASM
Preview that has the debugger says so in `preview-contract.json`
(`"controls"` lists `debug`, and `"storyDebugProtocol": 1`).

The WASM Preview reads the story's source map from `Runtime/main.pxmap` in
its file system (the build the Studio writes under `/project`), again after
each apply; `initialize` may send one instead.

**Breakpoints belong to the debugger, not to one story.** Sent before the
story is loaded (before the first apply, while the development Player shows
its splash or title) they are kept and answered `pending: true`; each time
the running story changes (an apply, a development Player's reload, a new
project in the Preview Host) the engine binds every breakpoint again from
what was sent, keeping its id, so the editor never sends them again. When
binding changes what a breakpoint is bound to (pending to verified, another
line), a `breakpoints` event lists them all. An editor that connects later
(or missed that event) reads the same list from `state`. A breakpoint on the
story's first line stops before that line shows.

**Breakpoints from the start of Play.** `prismatix run --dev --debug
<file>` takes a JSON array of `initialize`, `setBreakpoints` and
`setWatches` requests (at most 64), checked before the game starts and
applied by the Player before its story's first line runs; with `--reuse`
they go with the reload (whose answer carries their responses as `debug`).
DevSession's `reload` op takes the same array as `"debug"`. With `--at`, a
breakpoint on the line the game opens at stops it there, also on a line that
does not wait (`[bg]`, `[show]`, `[set]`: it has run, and the story stands
before the next line).

**Waiting for events in the development Player.** Its loopback channel
answers requests; the op `debugEvents` (`{"timeoutMs": 25000}` by default,
at most 60000) is answered as soon as the debugger has events
(`{"events": [...]}`) or when the time is up (`{"events": [], "timedOut":
true}`), so an editor keeps one waiting instead of asking every few hundred
milliseconds:

```js
for (;;) {
  const answer = await session.request("debugEvents", {timeoutMs: 25_000}, 30_000);
  if (!answer.ok) break;              // the game closed
  for (const event of answer.result.events) show(event);
}
```

Requests sent meanwhile are answered first, so match answers by `id` (the
CLI's `PlaySessionClient` does); a newer `debugEvents` answers the waiting
one with no events (`replaced: true`). Each event is delivered once, in the
first answer that goes out after it (a `debug` reply or `debugEvents`). The
channel serves one client at a time.

### Requests

Each is `{"command": ..., ...}`; `"protocol": 1` is optional and another
revision is refused (`PXDEBUG1003`). The answer is `{"ok": true, "command":
..., ...}` or `{"ok": false, "command": ..., "error": {"code", "message",
"fix"}}`.

| Command | Fields | Answer |
| --- | --- | --- |
| `initialize` | `sourceMap?` (a source map document or text), `sourceMapPath?` | `protocol`, `sourceMap` (whether lines are known), `loaded` (whether a story is), `capabilities` (`pendingBreakpoints` among them) |
| `setBreakpoints` | `breakpoints`: `{file, line, condition?}` or `{sourceId, condition?}`; replaces all | `breakpoints`: `{id, verified, pending?, file, line, requestedLine?, sourceId?, condition?, message?}` |
| `pause` | | `running` (false: stopped at once, on the line on screen) |
| `continue`, `next`, `stepIn`, `stepOut` | | `running` (false when it stopped again at once) |
| `stackTrace` | | `frames`, `paused` |
| `variables` | | `variables`: `{name, scope, level?, type, value}` |
| `setVariable` | `name`, `value`, `scope?` (`local` for a call's), `level?` | `name`, `value`, `type`, `scope` |
| `setWatches` | `watches`: expressions; replaces all | `watches`: `{expression, value, type}` or `{expression, error}` |
| `evaluate` | an expression | `value`, `type` |
| `state` | | `paused`, `vmState` (`notLoaded` before a story), `breakpoints` (every breakpoint as `setBreakpoints` answers it: bound, or `pending` or unverified with its `message`), `watches` (how many), `stop?` (the last stopped event) |

**Breakpoints** are by the Story file and line the author sees, in a scene
or in a command's lines (in the Story or a `storyMacros` file). On a line
with no command (a comment, a blank line) a breakpoint moves to the next
line that has one (`requestedLine` keeps the line asked for); so does one on
a `*label` line, which is where lines start rather than a line. A breakpoint
by `sourceId` (a line's save identity in `.pxids.json`) follows the line
however the file is edited. A breakpoint stops once per arrival at its line:
a command called there, or a line that runs several operations, does not
stop again on each.

**Stepping.** `next` runs to the next line of the frame the author is in,
running a command or a call on the line whole; `stepIn` goes into the command
or the call on the line, stopping on a subroutine's first line, never on its
`*label` (when the line is a command's call, `stepIn` shows
its first line at once, without running anything; `hiddenFrames` in the
stopped event says how many such frames there are); `stepOut` runs to the
next line of the frame that called this one. A line that waits for the
player (dialogue, a choice) waits as usual: the step finishes when the
player has clicked and the story reaches the next line.

**Expressions** (watches, conditions, `evaluate`) are a variable's bare name
or the compiled form the Story compiler writes, `{"expression": "gold * 2",
"encoded": {...}}`, which `storyDebugExpression(text, variables?)` from the
Authoring SDK makes, so the engine reads them exactly as it reads `[if]` and
`[set]`. `random()` and `chance()` fail in a watch: watching never changes
what the story draws.

**Variables**: `scope` is `game`, `profile`, `temporary` or `local` (a
subroutine's parameters and `[local]`s, with the `level` of its call, 1 the
outermost); `type` is `boolean`, `integer`, `number`, `text`, `list`,
`table` or `null`. `setVariable` keeps the variable's type, as `[set]` does
(`PXDEBUG1201` otherwise, with the value it holds now), and works while
paused only (`PXDEBUG1101`).

### Events

```json
{"event": "stopped", "reason": "breakpoint", "breakpoint": 1, "hiddenFrames": 1,
 "frames": [{"index": 0, "kind": "scene", "name": "start", "file": "Story/main.pxstory", "line": 21, "level": 0}],
 "watches": [{"expression": "gold", "type": "integer", "value": 5}]}
{"event": "breakpoints", "breakpoints": [{"id": 1, "verified": true, "file": "Story/main.pxstory", "line": 19, "requestedLine": 18}]}
{"event": "ended"}
```

`reason` is `breakpoint`, `step` or `pause`. `frames` are innermost first;
`kind` is `scene`, `subroutine` or `command` (your own command, with its
name and the line of its body). A scene or subroutine frame's `name` is the
label the author wrote (`*價格` gives `價格`, also in a project build, which
renames labels internally), or the scene's file name before its first
label. `setVariable` sends `stopped` again, so the
watches show the new value.

Errors: `PXDEBUG1001` unknown command, `1002` malformed request, `1003`
another protocol revision, `1101` not paused, `1102` the story is not
running, `1103` no story is loaded yet (breakpoints and watches can be set), `1201` wrong type, `1202` no such variable, `1203` no call at that
level, `1301`/`1302` an expression that cannot be read or worked out.

`@prisx/prismatix-authoring-sdk` has the editor's side
(`story-debug-protocol.ts`): the request and message types,
`isStoryDebugRequest`, `parseStoryDebugMessage` (refuses what this revision
does not define) and `storyDebugExpression`. Both sides are tested against
`Contracts/fixtures/story-debug-protocol.json`, a recorded session on
`story-debug.pxstory` (`PrismatiX.Runtime.StoryDebugger` and the SDK's
`story-debug-protocol` tests). Each channel is also exercised end to end:
`scripts/test-story-debugger.mjs` drives the Preview Host's `storyDebug`
(`PrismatiX.Preview.StoryDebugger`) and a development Player started by
`prismatix run --dev --debug` (`PrismatiX.Player.StoryDebugger`: a stop where
the game opens, `debugEvents`, the same breakpoint after `--reuse`), and
`scripts/test-wasm-preview.mjs` the WASM Preview's `debug` control in CI.
