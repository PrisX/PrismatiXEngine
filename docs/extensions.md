# Extensions

An extension adds to a game what PrismatiX does not do out of the box: a
Story command, a screen, a HUD element, a text effect, a bridge to a
service. It is a folder with a manifest (`<id>.pxextension`) and a script in
TypeScript or JavaScript that runs in a sandbox inside the Player, on every
platform the game ships to, the Web included.

```sh
prismatix extension create my-fx --command greet --action open
prismatix extension create my-hud --template hud      # or start from one made for a purpose
```

## Start from a template

`--template` writes a TypeScript extension made for one job, which plays
as soon as it is created (the native one once its library is built). Its
command labels and on-screen words come in zh-TW, zh-CN, ja and en; create
prints a Story line to try it with.

| `--template` | What it is | Try it in a Story |
| --- | --- | --- |
| `command` | a Story command that gives the Story a value back (`result`) | `[var rolled=0]` `[myFx.roll sides=6 -> rolled]` |
| `screen` | a screen of its own (`ui/Ask.tsx`) that asks the Story's next choice: its buttons pick the options (`choice.select`), so saves, loads and rollback keep it; stable API only | `[myFx.ask]` then `[choice]` |
| `hud` | an always-on HUD element in the `hud.corner` slot, fed by UI data it declares (`uiData`) and keeps in saves (`ctx.state`) | `[myFx.add amount=1]` |
| `effect` | a Stage effect: `effects/<name>.pxeffect` and its HLSL shader (needs `"graphicsTier": "gpu-effects"`; not on the Web) | `[effect my-fx-sepia 1s amount=0.8]` |
| `text-tag` | a text tag whose glyphs hop in turn, declared in the manifest (no code) | `[my-fx-hop]hop![/my-fx-hop]` |
| `native` (or `--native`) | a C library (layer 2) behind a named service: `src/<name>.c`, `PxPluginAbi.h` and a `CMakeLists.txt` that builds it into `native/<platform>/` | `[var greeting=""]` `[myFx.hello name="Aoi" -> greeting]` |

The native template builds with CMake on Windows (MSVC), Linux (GCC or
Clang) and macOS (Apple Clang), for the computer it runs on:

```sh
cmake -S Content/Extensions/my-fx -B Content/Extensions/my-fx/.build -DCMAKE_BUILD_TYPE=Release
cmake --build Content/Extensions/my-fx/.build --config Release
```

The Preview (`prismatix dev`, Studio's preview) runs a native extension's
script but loads no native library: its services are missing there
(`native.has()` is false, a request throws `PXJS7901` saying so) and
`prismatix dev` warns `PXCLI1617`. `prismatix run` and a built game load it.
ctest `PrismatiX.Player.ExtensionTemplates` creates all six in one game,
validates and packs each and plays them in the QA Player. A finished
example is `extensions/samples/note/` of this repository: a command, a
screen and a word in four languages, which `pnpm run extensions:samples`
packs, installs into a new game, validates and (with `--player`) plays. The
official packs (map select, TIPS, phone messages, Live2D) are ordinary
extensions too, built against the released packages in
[PrisX/prismatix-extensions](https://github.com/PrisX/prismatix-extensions).

The aim is that a built-in Story command takes no path an extension
cannot take. It is not there yet: of the 72 built-in commands that do
something (the other 16 are the Story's own control flow and
declarations, which JavaScript has itself), 28 have a full equivalent on
the public API (`@prisx/prismatix-runtime`), 28 a partial one and 16 none.
[What an extension cannot do yet](#what-an-extension-cannot-do-yet) has the
table, command by command.

## I want to...

| I want to | Use | Example |
| --- | --- | --- |
| Add a Story command | `defineCommand` and the manifest's `commands` | `[myFx.greet name="Aoi"]` ([story reference](story-reference.md#extension-commands)) |
| Show a Story choice on a screen of my own | `ctx.ui.showModal(route)` over `dialogue.choices`, buttons with `choice.select` (the `screen` template) | `[myFx.ask]` then `[choice]` |
| Ask the player on a screen and put the answer in a Story variable | `ctx.ui.prompt(route)`, `ctx.ui.resolve(value)`, `"result"` (experimental) | `[inv.present -> presented]` ([runtime README](../runtime-sdk/README.md#prompts-story-flow-and-input-waits-experimental)) |
| Send the Story to a label from a command | `ctx.session.jump(label)` / `call` | a calendar event that plays its scene |
| Wait for one key press or click | `ctx.input.waitFor("advance")` | a "press to continue" minigame |
| Hear every line as it is shown | `ctx.session.onLine` | a voice or translation bridge |
| Rewrite every line before it is shown and kept in the backlog | `ctx.session.filterLines` ([below](#rewriting-lines)) | a fan translation, a glossary, a censor |
| Bring a screen of my own | the manifest's `ui.routes`, `ctx.ui.showModal`, `ctx.ui.setData` | a map of places to visit ([UI reference](ui-reference.md)) |
| Add a button to the quick menu, the title menu, the settings or a corner of the HUD | the manifest's `slots` | a phone button beside the quick menu ([UI slots](ui-reference.md#ui-slots)) |
| Let screens bind my data, checked by `validate` | the manifest's `uiData` ([below](#data-for-screens)) | `ext.phone.unread` on the HUD |
| Show something over the game at all times | `ctx.renderer.upsert` (retained render nodes), `ctx.ui.defineOverlay` | a stats panel on the HUD |
| Draw inside the Stage, moved by `[camera]` and `[shake]` | `phase: "stage-back"` (over the background) or `"stage-front"` (over the characters) on a render node or raw mesh | falling petals between the background and the characters |
| Lay out boxes without computing rectangles | `layoutRow`, `layoutColumn`, `layoutGrid`, `placeRect` | a grid of item icons |
| Keep data in saves, rolled back with the game | `ctx.state.define` | places visited this route |
| Read a data file the author fills in, and let tools create it | `ctx.assets.readText` and the manifest's `data` (schema and default) | the phone's contacts |
| Keep data for the player across saves | `ctx.state.defineGlobal` | achievements |
| Make text wave, shake or hop | the manifest's `textTags` | `[bounce]hop![/bounce]` ([story reference](story-reference.md#inline-text-styles)) |
| Bring a transition or Stage effect | the manifest's `effects` (`.pxeffect` and HLSL in `effects/`) | `[transition 1s effect=ink-wipe]` ([custom render effects](ui-reference.md#custom-render-effects)) |
| Ship pictures and sounds with the pack | an `assets/` folder beside the manifest, `ctx.assets.path("assets/…")` | a click sound |
| Play sounds and music | `ctx.audio.play`, `ctx.audio.playSE` | a click sound |
| Play a sound the extension made or holds as bytes | `ctx.audio.playBytes(bytes, {bus: "voice"})` | generated speech |
| Move a portrait's mouth with the voice | `ctx.audio.voiceLevel()` each frame | lip sync for a Live2D-style model |
| Move characters, the camera, effects | `ctx.stage.*`, `ctx.effects.*`, `ctx.animation.*` | a custom entrance |
| Translate the extension's own words | the manifest's `strings`, `ctx.ui.text` | button labels ([localization](localization.md)) |
| Work with another pack | `ctx.extensions.has(id)`, `ctx.events`, the manifest's `events` | a TIPS entry unlocked by a map pack |
| Draw meshes and render targets | `@prisx/prismatix-runtime/raw` (layer 1) | a Live2D-style model ([native extensions](native-extensions.md#layer-1-raw-drawing)) |
| Ask a web service (a leaderboard, a translation API) | the `net` capability, the manifest's `net.origins`, `ctx.net.fetch` | [the network](#the-network) |
| Call native code | `@prisx/prismatix-runtime/native` and a signed C library (layer 2) | Steam achievements ([native extensions](native-extensions.md#layer-2-native-services)) |
| Test it | `prismatix test` journeys; a fake `Engine` in unit tests | [runtime README](../runtime-sdk/README.md#testing-an-extension-without-the-player-and-debugging-it) |
| Share it | `prismatix extension pack`, `add`, `publish` | [sharing extensions](extensions-sharing.md) |
| Add to PrismatiX Studio | the manifest's `studio` side | [Studio extensions](studio-extensions.md) |

## Which layer do I need?

Start with the first row; go down only for what it cannot do.

| Layer | Entry | Runs on | Signing | Stability |
| --- | --- | --- | --- | --- |
| Facade | `createPrismatiXContext()` from `@prisx/prismatix-runtime` | every Player: desktop, Android, iOS, Web, the Preview | none | stable, except members marked experimental |
| 1. Raw drawing | `@prisx/prismatix-runtime/raw` | every Player | none | experimental |
| 2. Native services | `@prisx/prismatix-runtime/native` and a C library per platform | desktop (Windows, Linux, macOS) and Android; not the Web | each library signed; players install it with `--allow-native` | the C ABI is versioned (`PX_PLUGIN_ABI_VERSION`) |

The facade and layer 1 run in the sandbox: no files, no clock of their
own, no network except the places a manifest declares (below), and saves,
loads and rollback replay them deterministically.
Layer 2 runs in the game process with the player's permissions; that is why
it is signed and asks before it installs ([security](security.md)).

## Stability

- A facade member without `@experimental` in its documentation is stable:
  within a release line (0.1.x) it keeps its name, arguments and behaviour.
  While the major version is 0, a new line (0.2.0) may change it, and the
  [CHANGELOG](../CHANGELOG.md) says how to move.
- An experimental member (marked `@experimental`, and the whole of
  `@prisx/prismatix-runtime/raw`) may change in any release line; it becomes
  stable once games have used it through a release without change.
- A deprecated member (`@deprecated`) keeps working for at least one release
  line after the one that deprecates it, and its documentation names what
  replaces it.
- The manifest keeps `schemaRevision` 1 within a line; `requiredEngineVersion`
  (`">=0.1.0 <0.2.0"`) refuses an engine the extension was not made for.
- Every export of `@prisx/prismatix-runtime` (and `/raw`, `/native`,
  `/text`) says `@since` the API line it arrived in (`0.1`); a member
  without its own `@since` arrived with its interface. A test fails the
  build when an export has none.
- `apiVersion` in the manifest (`"0.1"`, written by `extension create`) is
  the line the extension is written for. A Player of an earlier line
  refuses it, so does any Player for a line before `0.1`, and `validate`
  reports both (`PXBUILD1015`).
- `validate` and `pack` warn where a TypeScript extension uses an
  experimental member, once per member and file, and once for an import of
  `/raw` (`PXCLIEXT2005`), so an author knows what may move before shipping.
  `pack` records them in the package.
- `extension inspect --json` reports both: `api` is `{status, apiVersion,
  oldest, newest, engineVersion}`, where `status` is `accepted`, `tooNew`,
  `tooOld`, `invalid` or `unspecified` and `oldest`/`newest` are the lines
  this engine runs; `experimental` lists `{member, path, line}` for each
  experimental use, and is absent when the package does not say (a
  JavaScript extension, or one packed before this). `displayNames` and
  `descriptions` come from the package too.

## Rewriting lines

`ctx.session.filterLines(filter)` (`@experimental`, needs `runtime`) puts
every Story line through `filter` before the message shows it and the
backlog keeps it, and every choice option, greyed-out option's reason,
caption and `[notice]` before it is shown (`line.kind` says which:
`line`, `choice`, `reason`, `caption`, `notice`):

```ts
const ctx = createPrismatiXContext();
ctx.session.filterLines((line) =>
  line.locale === "en-US" ? line.text.replaceAll("Aoi", "Aoi Kirishima") : undefined);
```

- `line.text` is the line as it would be shown: translated, `{…}` filled in,
  inline markup and text tags kept. `line.character` is the speaker's id
  (empty for narration), `line.textId` its stable ID and `line.locale` the
  language. Return the text to show, or `undefined` to leave it.
- Keep the line's tags: the message animates `[wave]` and an extension's
  `textTags`, and the backlog keeps the markup and shows it still, styles
  included.
- The filter runs at once and cannot call the engine (it throws). It may
  read its own `ctx.state`. It must give the same text for the same line
  and state: saves and rollback keep what it gave, and a language switch
  puts the new language's line through it again.
- Extensions' filters run in load order, each on what the one before gave.
  One that throws, answers with something other than a string, takes over
  250 ms or gives more than 16 KiB leaves lines as they were and is
  reported once (`PXJS7120`). The returned function removes the filter; the
  raw form is `Engine.FilterLines(filter | null)`.

## Data for screens

What an extension publishes with `ctx.ui.setData` is bound by screens like
the Player's own data (`{ext.phone.unread}`). Declare it in the manifest and
`validate` checks every screen's bindings under that name:

```json
"uiData": {
  "ext.phone.unread": {"type": "integer", "description": "Unread messages",
    "descriptions": {"zh-TW": "未讀訊息", "zh-CN": "未读消息", "ja": "未読メッセージ", "en": "Unread messages"}},
  "ext.phone.owner": {"type": "object"},
  "ext.phone.messages": {"type": "list", "fields": ["id", "sender", "body"]}
}
```

- `type` is `string`, `number`, `integer`, `boolean`, `object` (anything
  under it may be bound) or `list` (a collection for `ItemsGrid` and the
  like, with `.count` and `.empty`; `fields` are its items' `item.<field>`).
- Once an extension declares a path under `ext.<name>`, a binding there that
  it does not declare is an error (`PXBUILD1100`, with the closest path), as
  is an item field a list does not list (`PXBUILD1102`). Names nobody
  declares are not checked.
- `prismatix extension inspect` shows the paths (`uiData` in `--json`), so
  the Studio can offer them in its binding pickers. `descriptions` gives a
  path's description in each editor language (`zh-TW`, `zh-CN`, `ja`, `en`),
  like `displayNames`.
- `fields` on a path that is not a list, or a path declared inside an
  object or list path, is `PXSDKSEM1145`. Experimental.
- Until the extension publishes a declared path, the Player and the
  Previews hold its type's empty value there (`""`, `0`, `false`, an empty
  list or object), so a screen bound to it shows that rather than failing
  (`PXUI2116`).

## Data files

A JSON file the author fills in (the phone's contacts) is declared in the
manifest's `data`: its `path`, a JSON Schema (`schema`) and the `default`
that `prismatix extension data --init` writes. The build ships it with the
game, and with it the folder `include` names (pictures beside it), with
no `resourceIncludes` entry. A field whose value is the
key of a record, in this file or another declared one, says where the
records are with `optionsFrom`, and an editor offers them as a list:

```json
"members": {"type": "array", "items": {"type": "string",
  "optionsFrom": {"data": "Content/Phone/phone.json", "pointer": "/contacts", "key": "id", "label": "name"}}}
```

- `pointer` (RFC 6901) finds the records: a list of objects, or an object
  of objects. `key` is the record property stored (for an object of
  records it may be left out: the record's own name is stored); `label` is
  the one shown, text or text per language (else the key). `data` is a
  `data` path of the same extension; left out, this file.
- It goes on a string or number field, or on an array's `items` for
  several choices. `validate` reports a pointer that finds nothing in the
  file's schema or default, an undeclared `data`, a list without `key`,
  and a `key` or `label` the records' schema does not have (`PXSDKSEM1148`).
- `dataFieldOptions(optionsFrom, document)` from the authoring SDK gives
  the choices (`{value, label}`) a file offers. The Player never checks the
  values. Experimental.
- What an editor shows for a field is on its node in `schema`: JSON
  Schema's `title` and `description`, and `labels` and `descriptions` with
  the same words in each editor language (`zh-TW`, `zh-CN`, `ja`, `en`);
  `validate` checks them (`PXSDKSEM1149`). The file's own `displayName` and
  `description` take `labels` and `descriptions` the same way.
  `extension inspect --json` lists each file as `data: [{path, displayName,
  labels, description, descriptions, fields}]`, a field as `{pointer,
  title, labels, description, descriptions}` (the pointer is to its node
  below `schema`); `dataFieldTexts(file)` in the authoring SDK gives the
  same fields.
- A field naming a project file elsewhere (a picture under `Assets/`) has
  `"resourceFilter": "image/*"` on its node in `schema` (media kinds or
  file-name globs, as a resource parameter's; `PXSDKSEM1138` otherwise):
  the build ships each file such a field names, followed through
  `properties`, `items` and `additionalProperties`. A string shaped like a
  project path (`folder/name.png`) in a field without it, naming a file
  that nothing else ships, is a warning (`PXBUILD1148`): mark the field,
  or put the file in the `include` folder. `dataFileResources(schema,
  document)` in the authoring SDK lists both. Experimental.
- A declared file the game does not have (`PXBUILD1145` when building) reads
  as its `default` at run time: `ctx.assets.exists` is true and
  `ctx.assets.readText` returns the default, and the Player reports it once
  as a warning (`PXJS7002`) and carries on.

## The network

Off unless the manifest asks for it, by capability and by place:

```json
"capabilities": ["runtime", "net"],
"net": {"origins": ["https://api.example.com"]}
```

`prismatix extension add` and `extension inspect` (`netOrigins` in `--json`)
show the list before anything installs, and an update that adds a place
asks again. Each entry is a whole origin, `https://host` or
`https://host:port`, at most 16; `http://` only for `localhost` and
`127.0.0.1`, to test against a local server. Both or neither:
the capability without origins, or origins without the capability, is
PXSDKSEM1144 in `validate` and refused by the Player.

```ts
const answer = await ctx.net.fetch("https://api.example.com/scores?top=10");
if (answer.ok) ctx.ui.setData("ext.scores.top", answer.json() as RuntimeValue);
else ctx.log.warn(answer.error || `HTTP ${answer.status}`);
```

- Inside an async Story command or Action handler, like the other waits.
  Options: `method` (GET, POST, PUT, PATCH, DELETE, HEAD), `headers` (at
  most 32; not Cookie, Host, Content-Length, Connection or Proxy-*), `body`
  (a string of at most 1 MiB).
- The answer is `{status, ok, text, contentType, error}` and `json()`.
  A server that cannot be reached is an answer too (`ok` false, `status` 0,
  `error` says why: no network, refused, 30 s without an answer, over
  4 MiB); the promise rejects only for a request the engine will not send
  (another origin, a bad option).
- No cookies, no Windows or browser credentials. On the Web Player the
  server must allow the game's origin (CORS).
- **Rollback, load and replay.** The answer is kept in the command's
  journal, with the save. A load or rollback into the middle of the command
  resumes with the same answer and asks nothing again; a request still
  unanswered when the game was saved is sent again after the load. Give
  such a command `"seekSafe": false` so a seek (the Preview jumping to a
  line) does not run it.
- Where: Windows (WinHTTP), macOS and iOS (`NSURLSession`), Linux (the
  system's libcurl, `libcurl.so.4`, loaded when the first request starts)
  and the Web Player (the browser's `fetch`). On Android, on a Linux
  computer without libcurl, and in previews, `error` says it is not
  available. `extension inspect` says so (`netPlatforms` in `--json`), and
  `validate`'s note on `ctx.net.fetch` too.

## What an extension cannot do yet

Each built-in Story command and what an extension uses to do the same:
**facade** (those calls do it), **partial** (they do part; the last column
is what they do not) or **gap** (nothing on the public API does it yet).
Commands that are the Story's own control flow and declarations (`[if]`,
`[while]`, `[for]`, `[macro]`, `[var]`, `[local]`, `[id]`, ...) are left
out: JavaScript has its own. A test keeps the table true
(`packages/authoring-sdk/test/builtin-parity.test.ts`): it fails when a
built-in command or parameter appears that the table does not list, or the
table names a call the API does not have. `[bg]` and `[bgm]` are also
played both ways and compared, screen and state, saved, loaded and rolled
back (ctest `PrismatiX.Player.FacadeBuiltinsJourney`).

| Built-in | Extension | Uses | What it cannot do yet |
| --- | --- | --- | --- |
| `[say]` | facade | `ctx.session.say` |  |
| `[narrate]` | facade | `ctx.session.say` |  |
| `[nvl]` | gap | — | switching the message window to NVL |
| `[nvl.clear]` | gap | — | clearing the NVL page |
| `[adv]` | gap | — | switching the message window back to ADV |
| `[credits]` | partial | `ctx.ui.showModal`, `ctx.time.wait` | the stock staff roll: an extension brings its own screen |
| `[endcredits]` | partial | `ctx.ui.closeModal` | the stock staff roll |
| `[bg]` | partial | `ctx.stage.background`, `ctx.stage.backgroundWipe` | transitions other than a fade or a rule wipe (color, hold, reverse) and the background's framing (x, y, zoom, rotate, anchor, from-*) |
| `[image]` | partial | `ctx.stage.layer`, `ctx.stage.animate` | the timed fade in (duration) and from-* starting values |
| `[image.hide]` | partial | `ctx.stage.clearLayer` | the timed fade out (duration) |
| `[show]` | partial | `ctx.stage.character`, `ctx.stage.transform` | an expression or position by name (the extension passes the image path and a slot), flip, and transitions other than a fade |
| `[hide]` | partial | `ctx.stage.clearCharacter` | transitions other than a fade |
| `[arrange]` | partial | `ctx.stage.moveCharacter` | arranging every character on stage at once |
| `[direction]` | gap | — | the stage direction modes (focus, camera follow) |
| `[move]` | partial | `ctx.stage.moveCharacter`, `ctx.stage.animate` | a position by name and waiting for the move |
| `[face]` | partial | `ctx.stage.character` | changing a character's expression by name, with a transition |
| `[act]` | partial | `ctx.stage.animate` | the act presets (preset) |
| `[camera]` | partial | `ctx.stage.cameraTo`, `ctx.stage.cameraMove`, `ctx.time.wait` | a camera preset by name (value) |
| `[depth]` | facade | `ctx.stage.depth`, `ctx.time.wait` |  |
| `[perform]` | partial | `ctx.stage.cameraMove`, `ctx.stage.cameraTo`, `ctx.stage.shake`, `ctx.stage.screenEffect`, `ctx.time.wait` | the steps' own gaps (a looping flash, the stock mask kinds and letterbox bars by name) |
| `[bgm]` | partial | `ctx.audio.playBGM`, `ctx.audio.play` | loop points (loop-start, loop-end) and a volume per track |
| `[bgm.queue]` | gap | — | the music queue |
| `[bgm.queue.clear]` | gap | — | the music queue |
| `[bgm.next]` | gap | — | the music queue |
| `[bgm.pause]` | partial | `ctx.audio.play`, `ctx.audio.from` | pausing music the Story's [bgm] started (only a track it played itself, by its handle) |
| `[bgm.resume]` | partial | `ctx.audio.play`, `ctx.audio.from` | resuming music the Story's [bgm] started (only a track it played itself, by its handle) |
| `[bgm.stop]` | facade | `ctx.audio.stopBGM` |  |
| `[se]` | partial | `ctx.audio.playSE`, `ctx.audio.play` | a channel to stop by name (channel) |
| `[se.stop]` | partial | `ctx.audio.from` | stopping sounds the Story's [se] started (only one it played itself, by its handle) |
| `[voice]` | facade | `ctx.audio.playVoice` |  |
| `[voice.stop]` | facade | `ctx.audio.stopVoice` |  |
| `[ambience]` | partial | `ctx.audio.playAmbience` | loop points (loop-start, loop-end) and a volume per track |
| `[ambience.stop]` | facade | `ctx.audio.stopAmbience` |  |
| `[choice]` | partial | `ctx.ui.prompt`, `ctx.session.choices`, `ctx.session.selectChoice` | adding options to the Story's own choice menu (an extension asks on its own screen) |
| `[choice.wait]` | partial | `ctx.session.observeChoices` | waiting on the Story's choice menu |
| `[jump]` | facade | `ctx.session.jump` |  |
| `[call]` | facade | `ctx.session.call` |  |
| `[return]` | gap | — | returning from a call |
| `[end]` | gap | — | ending the game |
| `[list.add]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[list.remove]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[list.clear]` | facade | `ctx.variables.set` |  |
| `[table.set]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[table.add]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[table.remove]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[table.clear]` | facade | `ctx.variables.set` |  |
| `[chapter]` | gap | — | setting the chapter title |
| `[wait]` | facade | `ctx.time.wait` |  |
| `[transition]` | partial | `ctx.effects.play`, `ctx.stage.backgroundWipe` | a whole-screen transition between two Stage states |
| `[transition.default]` | gap | — | the default transition |
| `[shake]` | partial | `ctx.stage.shake` | a target, direction and count |
| `[flash]` | partial | `ctx.stage.screenEffect` | a looping flash (loop) |
| `[tone]` | facade | `ctx.stage.screenEffect`, `ctx.stage.clearScreenEffect` |  |
| `[particles]` | facade | `ctx.stage.particles`, `ctx.stage.clearParticles` |  |
| `[mask]` | partial | `ctx.stage.customEffect`, `ctx.stage.nodeEffect` | the stock mask kinds by name |
| `[letterbox]` | partial | `ctx.renderer.upsert` | the stock bars: an extension draws its own |
| `[curtain]` | partial | `ctx.renderer.upsert` | the stock curtain: an extension draws its own |
| `[caption]` | partial | `ctx.ui.notify` | the stock caption's position and style (at, style) |
| `[effect]` | facade | `ctx.effects.play` |  |
| `[motion]` | facade | `ctx.animation.load`, `ctx.animation.play` |  |
| `[motion.stop]` | facade | `ctx.animation.cancel` |  |
| `[timeline]` | facade | `ctx.animation.load`, `ctx.animation.play` |  |
| `[video]` | facade | `ctx.video.play` |  |
| `[set]` | facade | `ctx.variables.set` |  |
| `[add]` | facade | `ctx.variables.get`, `ctx.variables.set` |  |
| `[input]` | facade | `ctx.ui.prompt` |  |
| `[notice]` | facade | `ctx.ui.notify` |  |
| `[hud]` | gap | — | hiding and showing the HUD |
| `[ui]` | facade | `ctx.ui.push`, `ctx.ui.replace`, `ctx.ui.back`, `ctx.ui.showModal`, `ctx.ui.closeModal` |  |
| `[auto]` | gap | — | turning auto mode on or off, or locking it |
| `[skip.stop]` | gap | — | stopping skip |
| `[skip.disable]` | gap | — | disabling skip |
| `[skip.enable]` | gap | — | enabling skip |
| `[unlock]` | partial | `ctx.progress.unlockCG`, `ctx.progress.unlockScene` | unlocking a music room track |

Beyond the commands:

- The network on Android: [`ctx.net.fetch`](#the-network) answers with an
  error there. It is also only for an async Story command or Action
  handler (not a line listener or a line filter), and its answer is text:
  a binary response (a synthesized voice) has to come as base64.
- A command handler replayed after a load or rollback runs again from its
  start up to its wait, reading the saved state, and must make the same
  engine calls, with the same arguments, in the same order, as when it
  first ran: the journal answers them one by one, and a different call ends
  the replay. The error (`PXJS7001`, then `PXJS7515`) names the handler, the
  call number and both calls ("the replay called stage.background(...)
  where the handler first called ..."). Branch on what the calls return, not
  on state that changed after the handler started.
