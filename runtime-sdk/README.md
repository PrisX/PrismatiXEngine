# @prisx/prismatix-runtime

TypeScript declarations and a thin ergonomic facade for PrismatiX JavaScript extensions.

The shipped game still runs the native C++ Runtime with its embedded JavaScript engine. This package is authoring/build-time tooling only; it does not add Node.js or a browser runtime to the Player.

Projects created with `prismatix create` already depend on it, pinned to the
same exact version as `@prisx/prismatix-cli` (`pnpm add -D @prisx/prismatix-runtime` adds it
to an older project).

```ts
import {createPrismatiXContext, defineCommand} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

defineCommand("game.raiseAffection", async ({amount}) => {
  const current = Number(ctx.variables.get("affection") ?? 0);
  ctx.variables.set("affection", current + amount);
  await ctx.time.wait(0.1);
});
```

For code that prefers the host API directly, importing the package's types also declares the existing `Engine`, `px`, and `DisplayMode` globals; `"types": ["@prisx/prismatix-runtime/sandbox"]` in a tsconfig adds the sandbox `console`.

## TypeScript extensions

Start one with the CLI (PrismatiX Studio's New Extension dialog runs the same command):

```sh
prismatix extension create my-fx --command greet --action open
```

It writes `Content/Extensions/my-fx/`: the manifest `my-fx.pxextension` (`"entry": "main.ts"`), `main.ts` with a handler stub per command and Action, a `tsconfig.json`, and `prismatix-extension.d.ts`, and registers the manifest in `prismatix.json`. `--lang js` writes a plain `main.js` that uses the `Engine` global instead.

Every command that builds the game (`validate`, `build`, `pack`, `run --dev` and so Studio's Play button, `test`, the web and Android exports) bundles a `.ts` entry with esbuild into one ES module beside it (`main.ts` -> `main.js`) and publishes that, with the manifest's `entry` pointing at it. The Player never sees TypeScript. The bundle contains:

- `@prisx/prismatix-runtime` (this facade; a few KB);
- relative imports (`./lib/util` or `./lib/util.ts`) inside the project;
- pure-JavaScript npm packages from the project's `node_modules`, inlined. A Node.js built-in (`fs`, `node:path`, ...) or `@prisx/prismatix-authoring-sdk` is a build error (`PXCLIEXT1001`), as is a syntax error or an unresolved import. A package that calls `Date`, timers, `fetch` or `Math.random` bundles but fails in the sandbox, so prefer small, pure ones.

Output is deterministic (no machine paths) and cached in `.prismatix/cache/extensions` by the content hash of every input. Each build also type-checks the extension against this package, the sandbox globals (ES2023, no DOM or Node.js) and its manifest. Type errors are warnings (`PXCLIEXT2001`, with the `.ts` file and line), so a quick experiment still plays; using `Date`, `eval`, `Function` or `Math.random` is warning `PXCLIEXT2002`. `prismatix test` and `prismatix run` (so Studio's 試玩) map Player log positions in a bundle back to the `.ts` line through the cached source map.

### Typed handlers from the manifest

`prismatix-extension.d.ts` augments this package with the manifest's declarations, so the id and arguments of `defineCommand`/`defineAction` are checked without hand-written generics:

```ts
// my-fx.pxextension declares myFx.greet {name: string (required), times: integer = 1}
defineCommand("myFx.greet", ({name, times}) => {   // name: string, times: number
  ctx.log.info(name.repeat(times));
});
defineCommand("myFx.typo", () => {});               // type error: not declared
```

Parameter types map to `boolean`, `number` (integer/number), `string` (a string enum becomes a union of its values), `Vec2Value` `{x, y}`, `Rect` `{x, y, w, h}`, `Color` `{r, g, b, a}` (0-255), `ResourceValue` `{id, path}`, `string` (uuid/token), `RuntimeValue[]` and objects. A parameter that is `required` or has a `default` is always present. Run `prismatix extension types` after editing the manifest by hand (`add-command`/`add-action` refresh it themselves); builds check against fresh declarations and warn (`PXCLIEXT2003`) when the file on disk is stale. Code without the generated file can still pass explicit argument types: `defineCommand<{amount: number}>(...)`.

### Handlers, waits and cancellation

- A command whose manifest says `"await": true` holds the Story until its handler finishes; `false` lets the Story go on at once. An Action's `reentry` decides what another press does while it runs: `allow`, `ignoreWhileRunning` or `restart` (the running one is cancelled, see below, before the new one starts).
- Await only Engine waits: `ctx.time.wait`, animation, screen-effect, video and audio handles, `ctx.session.say`. Each is a saved suspension point that survives save, load and rollback by replaying the handler to the same point (keep side effects in `ctx.state`). Awaiting any other Promise is rejected by the Player.
- A handler may also be a generator that yields the matching tokens (`yield ctx.time.token(0.5)`, `yield ctx.audio.play(path).token()`).
- Every handler gets a cancellation signal as `context.abortSignal` (an Action's second argument; a command's second argument is `{abortSignal}`). See [Cancellation](#cancellation).
- The entry runs once when the game loads; register handlers, events and state there, never inside a handler (the Player rejects registration from a running handler).
- `ctx.events.on(name, handler)` returns a function that removes the listener from the Player (it is not called again, not even later in the event being delivered); `once` delivers one event and then removes itself, and so do `ctx.frame.onUpdate`, `ctx.animation.onMarker` and the `observe*` functions. `ctx.events.listenerCount(name?)` counts this extension's live listeners. A listener added while an event is delivered first hears the next one. Listeners are not saved: a load or rollback keeps the listeners that exist; the Player releases all of an extension's listeners when it reloads the extension or shuts down. On the raw host, `Engine.on` returns the listener id that `Engine.off(id)` removes. Built-in events are typed: `engine.ready`, `engine.shutdown`, `frame.update` (`delta` seconds as a string; `ctx.frame.onUpdate` gives a number), `scenario.started`, `save.loaded`, `save.written`, `state.restored`, `timeline.marker`, `text.link` and `dialogue.line`.
- `ctx.state.define(id, {initial, version, migrate})` returns a saved, rollback-aware value (`get`, `set`, `update`, `reset`) built on the state providers below. It needs the `persistence` capability. A new game starts it from what the entry left (not from the last game's value).
- `ctx.state.defineGlobal(id, {initial, version, migrate})` returns the same kind of value kept for the player instead of the save, like gallery unlocks: it lives in the player's profile under the extension's id (no other extension sees it), every save and new game shares it, and loads and rollback never change it. Each `set` is written through and the Player writes the profile soon after. A host without a profile (Preview) keeps it in memory only. Needs `persistence`.
- `ctx.events.on("state.restored", ({reason}) => ...)` follows every replacement of the saved state: `load` (after `save.loaded`), `rollback` and `start` (a new game). Screen data is not saved, so publish it again here.
- On a load or rollback, in this order: the running handlers are cancelled (their `finally` blocks run); the saved `ctx.state` values come back; the handlers the save holds are replayed to where they waited, reading those saved values (not the ones being left); the saved values are put back again, so nothing the replay wrote stays; `save.loaded` (a load only); `state.restored`.
- A command, Action or listener that throws is logged (`PXJS7001`) and skipped, and the game goes on. `prismatix test` fails a journey during which one threw (a journey that expects it exports `allowScriptErrors = true`), and while the game runs from `prismatix run --dev` (Studio's Play) the Player also shows the error on screen.
- `ctx.log.info/warn/error` write to the Player log, like the sandbox `console`.
- The Player refuses a call whose capability the manifest's `capabilities` do not list: `ui` for `defineAction` and `ctx.ui` routes, `audio`, `video`, `animation`, `persistence` for `ctx.saves` and `ctx.state`, `render` for retained `ctx.renderer.upsert/remove/clear`, `input` for `ctx.input.actionPressed/actionDown/waitFor`, `raw.mesh`/`raw.texture`/`raw.target` for `@prisx/prismatix-runtime/raw`, `native` for `@prisx/prismatix-runtime/native`, `net` for `ctx.net.fetch` (with the manifest's `net.origins`; see [the network](../docs/extensions.md#the-network)), and `runtime` for the rest. Builds warn about a call the manifest does not cover (`PXCLIEXT2004`).

### Prompts, Story flow and input waits (experimental)

A command or Action can wait for the player's answer on a screen, give the
Story a value back, move the Story, or wait for one press, all saved like
the other engine waits:

```ts
// inv.pxextension: {"id": "inv.present", "await": true, "rollback": "boundary", "result": "string", ...}
defineCommand("inv.present", async () => {
  const item = await ctx.ui.prompt<string>("inventory");   // shows the screen, waits
  if (item === "letter") ctx.session.jump("letter_read"); // the Story goes there afterwards
  return item ?? "";                                       // [inv.present -> presented]
});
defineAction("inv.choose", ({id}) => { ctx.ui.resolve(id); }); // a button on the screen
```

- `ctx.ui.prompt(route, transition?)` shows `route` as a modal (unless it is
  open) and resolves with what `ctx.ui.resolve(value, route?)` gives it
  (`route` defaults to the top modal; resolving also closes the screen), or
  with `null` when the screen closes some other way. The generator form is
  `const value = yield ctx.ui.promptToken(route)`. A save made while the
  prompt is open loads back onto the open screen and the same wait; a value
  already given is replayed from the handler's journal, never asked again.
  Skip stops at a prompt, as at a choice. `ctx.ui.isOpen(route)` and
  `ctx.ui.closeModal(route, transition?)` (any open modal, not only the top
  one) go with it. Needs `ui`.
- What a command handler returns (its Promise's value, a generator's
  `return`) is the command's result: the Story writes
  `[inv.present -> presented]` when the manifest declares `"result"`
  (`boolean`, `integer`, `number`, `string`, `list`, `table`), and stores it
  checked against the variable's type. The generated declarations type the
  handler's return from it.
- `ctx.session.jump(label)` / `ctx.session.call(label)` from a Story
  command whose manifest says `"rollback": "boundary"`: when the command
  ends, the Story jumps to the label (as `[jump]`), or calls it and comes back
  after the command at `[return]`. Once per run; an unknown label throws
  `RangeError` at the call, another command throws `TypeError`. A load or
  rollback replays the request; a command skip passes still takes a jump it
  already asked for. A label parameter (`"editorHint": "target"`) is checked
  against the Story's labels when it is built.
- `ctx.input.waitFor(actions)` resolves with the next of `actions` pressed
  (logical actions such as `"advance"`, `"accept"`, or named ones; `"advance"`
  also counts a left click). The Player checks it every frame, so a press of
  one frame is never missed; only presses after the wait begins count, and
  the press keeps its usual effect. `ctx.input.waitToken` is the generator
  form. Needs `input`.
- `ctx.session.onLine(handler)` (the `dialogue.line` event) is called once for
  every line the backlog gains, in order, with its `sequence`, even when
  skip passes several lines in one frame (`observeDialogue` sees only the
  last one of a frame). A load, rollback or new game starts from the
  restored backlog without repeating its lines.
- `ctx.session.filterLines((line) => text)` rewrites every Story line before
  the message shows it and the backlog keeps it (`@experimental`; see
  [docs/extensions.md](../docs/extensions.md#rewriting-lines)). Needs
  `runtime`.

### Random numbers, binary resources and text

`Math.random` and `Date` are disabled in the sandbox. `ctx.random` (`next`, `int`, `range`, `chance`, `pick`, `shuffle`) draws from a generator that belongs to the extension, is seeded by the engine for each new session and is saved with the game, so after a load or rollback the same numbers follow; draws inside a command or Action are journaled like other engine operations. `ctx.assets.readBytes(path)` returns a packaged file's bytes as a `Uint8Array` (at most 64 MiB). `@prisx/prismatix-runtime/text` has the helpers the sandbox lacks: `encodeUtf8`/`decodeUtf8`, `toBase64`/`fromBase64` (standard or URL-safe) and `toHex`/`fromHex`; they need no capability.

### Lower layers: `@prisx/prismatix-runtime/raw` and `@prisx/prismatix-runtime/native`

Two separate entries sit beside the facade ([docs/native-extensions.md](../docs/native-extensions.md)):

- `@prisx/prismatix-runtime/raw` (experimental, every platform): `createPrismatiXRaw()` builds meshes from `Float32Array` vertices and `Uint16Array`/`Uint32Array` indices with blend modes and masks (one mesh or a united list, optionally inverted), writes pixels into textures and draws into render targets. `mesh.geometry(vertices, indices)` and `raw.upload([...])` send vertices and indices together, a whole batch of meshes as one upload. A screen mesh's `effect: {id, parameters, progress, seed}` draws it through a packaged node `.pxeffect` on the GPU (a render target shown through an outline or dissolve, say), with the same named values as `ctx.stage.nodeEffect`; without the GPU-effects tier it draws plain and counts in `stats().skippedEffects`. It is presentation only (never saved or rolled back) and has per-frame vertex and upload budgets.
- `@prisx/prismatix-runtime/native` (desktop): `createPrismatiXNative()` calls the named services of the extension's signed C library with bytes in and bytes out (`request`, `requestText`, `requestJson`, `onMessage`). The Web Player loads no libraries, so there `has()` is false.
- Player log lines and errors that name a bundle position (`main.js:12:5`) are shown at the TypeScript line by `prismatix test` and while `prismatix run` plays the game. With `--json`, `run` writes each extension log line (an error with its stack, a warning, `ctx.log`/`console` output) as a `run.extension` record whose `span` is the `.ts` file, line and column of the first authored frame; Studio's 試玩 console and its problems list show them there.

### Cancellation

A command or Action that is waiting is cancelled when:

| `kind` | Handler | When |
| --- | --- | --- |
| `restart` | Action | it is started again and its `reentry` is `restart` (the old run ends before the new one starts) |
| `closed` | Action | the UI scene (route) that started it is replaced or closed, including when the game starts from the title |
| `cancelled` | Action | the engine cancels it without a narrower reason (a Behavior graph or host code) |
| `skip` | command | Skip (the skip mode or held Ctrl) reaches a command that holds the Story; the Story then moves on (to where `ctx.session.jump` asked, if it did). A command waiting on `ctx.ui.prompt` is not skipped |
| `rollback` / `load` | both | rollback or loading a save (also a Preview checkpoint) replaces the running handlers |
| `reset` | both | the host restarts them (Preview restart) |
| `reload` | both | the extension is loaded again |
| `shutdown` | both | the game closes while they run |

Cancelling one handler runs, in order and synchronously: the signal's `onabort` and its `abort` listeners (in the order they were added, each called once; `signal.aborted` is `true` and `signal.reason` is the `AbortError`), then the handler itself: the engine wait it awaits rejects with that `AbortError` (a generator gets it thrown at its `yield`, then `return()` if it yields again), so its `catch` and `finally` blocks run before the Player continues. Any engine wait started while it unwinds (`ctx.time.wait` inside `finally`) throws the same error at once. A handler that lets the `AbortError` escape ends quietly; any other error is reported as usual. A handler that finishes on its own never sees its signal abort.

```ts
import {createPrismatiXContext, defineAction, isAbortError} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

defineAction("myFx.charge", async (_args, {abortSignal}) => {
  const hum = ctx.audio.play("Assets/SE/charge.ogg", {loop: true});
  abortSignal.onAbort((reason) => ctx.log.info(`charge stopped: ${reason.kind}`));
  try {
    await ctx.time.wait(3);
    ctx.ui.showModal("charged");
  } catch (error) {
    if (!isAbortError(error)) throw error;   // only the cancellation is expected here
  } finally {
    hum.stop(200);                            // runs on restart, on leaving the screen, ...
  }
});
```

The `AbortError` has `name: "AbortError"`, `code: "PXJS7301"` and `kind` from the table; `isAbortError(value)` tests for it and `signal.throwIfAborted()` rethrows it. Cancellation is deterministic: it happens at a fixed point (the press, the route change, the skip, the start of a load or rollback), and when the cancellation is requested while JavaScript of the same extension is running (an Action that changes the route it was started from), it runs as soon as that host call returns. For `load` and `rollback` the old handlers end before the saved ones are replayed, so whatever their `finally` writes (variables, `ctx.state`) is overwritten by the restored state; the replayed handlers get a fresh, unaborted signal.

The facade deliberately wraps the existing host instead of defining a second scripting runtime. Native Player and WASM Preview therefore keep identical ScriptHost semantics.

### Manifest fields of a command

| Field | Meaning |
| --- | --- |
| `await` | `true` holds the Story until the handler finishes; `false` lets it go on at once. |
| `rollback` | What the command does to the game, for tools and for the rules below: `reversible` (its effects are saved state, `ctx.state` or variables, which rollback puts back), `transient` (presentation only, such as opening a screen: nothing to undo), `boundary` (a step not to be undone halfway; only such a command may move the Story with `ctx.session.jump`/`call`). Whatever it says, a load or rollback restores `ctx.state` and the variables and replays a waiting handler from its journal. The default is `boundary`. |
| `allowAdditionalParameters` | `true` accepts arguments the manifest does not declare: `validate` does not flag them and the handler receives them as written (strings, numbers, booleans). |
| `result` | The type of what the handler returns, for `[command ... -> name]`. |
| `safety` | `previewSafe`, `deterministic`, `seekSafe`, `rollbackSafe`: what the Preview and Studio may assume when they run, seek past or roll back over it ([studio-preview.md](../docs/studio-preview.md)). |
| `preview` | What the Preview does at the command: `"run"` (safe to run there), `"skip"`, or `{"mode": "skip", "effect": "Unlocks the TIPS entry", "result": true}` (passes it, says what it does not show, and gives `-> name` a stand-in). Without it the Preview runs the command when `safety` allows and otherwise passes it with a warning (`PXPREVIEW1706`) instead of stopping; a namespaced command no loaded extension declares is passed the same way. The Player always runs it. |

A parameter with `"editorHint": "target"` names a Story label (checked when the Story is built).

`ctx.audio.playBytes(bytes, {bus: "sound-effect" | "voice"})` plays a WAV, Ogg, Opus or MP3 file held as bytes (made by the extension, or read with `ctx.assets.readBytes`); like a sound effect it is never saved, and a replayed handler does not play it twice. `ctx.audio.voiceLevel()` is the playing voice line's loudness, 0..1, for lip sync: read it in `ctx.frame.onUpdate`.

An extension's own files go in an `assets/` folder beside its manifest: the game ships it whole and a `.pxext` carries it, and `ctx.assets.path("assets/click.ogg")` names the file wherever the game installed the extension (`ctx.audio.play(ctx.assets.path("assets/click.ogg"))`). Render effects go in `effects/` and are listed in the manifest's `effects`.

A project file the extension reads with `ctx.assets` is declared in the manifest's `data`, so editors can show, edit and create it: `{"path": "Content/Phone/phone.json", "include": "Content/Phone", "displayName": "...", "schema": {JSON Schema}, "default": {a minimal valid document}}`. `validate` warns when it is missing (`PXBUILD1145`); `prismatix extension data --init` writes each missing file from its `default` and adds `include` to `resourceIncludes`, never overwriting a file. A field naming a picture elsewhere in the project has `"resourceFilter": "image/*"` on its schema node, so the build ships the files it names; a path-shaped value in a field without it, naming a file nothing else ships, is a warning (`PXBUILD1148`).

### What is saved, journaled and replayed

- A command's or Action's engine calls (`ctx.variables.set`, `ctx.audio.play`, `ctx.random`, ...) are journaled while its handler runs: a load or rollback replays the handler to where it waited and the journal answers its calls, so nothing happens twice. A value a wait resolved with (`ctx.ui.prompt`, `ctx.input.waitFor`) is journaled too.
- An event listener's calls (`ctx.events.on`, `frame.update`, `ctx.session.onLine`) are not journaled: listeners run live and are never replayed. A listener that changes game state should change `ctx.state` (saved) rather than plain JavaScript variables, which are never saved; screen data (`ctx.ui.setData`) is never saved either, so publish it again on `state.restored`.
- `ctx.ui.setData` takes JavaScript numbers as Numbers: a path first written `100` can later hold `66.5` (a `ProgressBar` takes either), unless the screen declared it an Integer.

### Packs that work together

`ctx.extensions.has("inv")` tells whether another extension is loaded, and `ctx.extensions.list()` names them all. Declare the events a pack emits for others and the ones it hears in the manifest, so `validate` can check them across the project (`PXBUILD1144`: a consumed event nobody provides):

```json
"events": {
  "provides": [{"name": "inventory.give", "payload": {"type": "object", "properties": {"item": {"type": "string"}}}}],
  "consumes": [{"name": "achievement.unlocked", "optional": true}]
}
```

The payload schema documents the event for other authors and editors; the Player does not check it.

### Layout and motion helpers

`insetRect`, `placeRect`, `layoutRow`, `layoutColumn` and `layoutGrid` compute rectangles for render nodes and screen data (`layoutGrid(area, items.length, {columns: 3, gap: 12})`), and `tweenValue(ctx, {from, to, seconds, ease, onUpdate})` moves a number over frames for presentation (never saved; it returns a function that stops it). `easing` has the curves the UI animation API names.

### Testing an extension without the Player, and debugging it

The facade only calls the `Engine` object it is given, so a unit test can hand `createPrismatiXContext(engine)` and `defineCommand(id, handler, engine)` a fake with the few methods the code uses, call the registered handler and check what it called (this package's own `test/extension-helpers.test.ts` does so). `prismatix test` journeys run the real Player. `ctx.debug.point(source, line, locals)` (awaited in an async handler) pauses there while the Preview's script debugger has a breakpoint on that line and shows `locals`; otherwise it returns at once.

When `ctx.session.say` cannot show its line it says which condition failed: called outside a Story command's handler, not awaited, a command without stable ids (not from a compiled Story), the Story seeking or not waiting on the command (`PXVM7602`).

## Screen data

An extension that brings a screen (`"ui": {"routes": {...}}` in its
manifest, see [Sharing extensions](../docs/extensions-sharing.md)) fills it
with UI data: `ctx.ui.setData(path, value)` (the `ui` capability) writes a
value the screen binds to (`bind={{text: "ext.map.title"}}`,
`ItemsPlaced items={{path: "ext.map.spots", key: "key", placement: "rect"}}`).
Paths start with `ext.` (the Player's own data stays the Player's; others
throw a `RangeError`); the first write defines a path, later ones update
every bound control; `ctx.ui.getData(path)` reads it back (null when
unset). Screen data is presentation: it is never saved and never journaled,
so publish it again from saved state (`ctx.state`) when a save is loaded.
`setData` returns false in a host that shows no screens.

`ctx.ui.notify(text, {seconds})` shows a short notice where the HUD shows
chapter titles ("TIPS 解鎖：蒼月"), for 3 seconds unless told otherwise (at
most 60). It is presentation: not saved and not shown again by a replay;
false where no HUD shows it.

`ctx.ui.defineOverlay(route)`, called while the entry runs, makes one of
the extension's screens a story overlay: shown with `ctx.ui.showModal`, it
takes the HUD's place while the Story goes on beneath it. Lines keep
coming; a click, Enter or a gamepad's A that no control of the overlay
takes advances them; auto, skip, rollback, the backlog and the menus work
as on the HUD; a right click hides it as it hides the HUD; a save keeps it
open. Keep every control that is not a button at `mouseFilter="Ignore"`.
Any other modal screen pauses the Story. The Player and the Preview support
overlays; other hosts answer false (the phone of `prisx/phone` is one).

`ctx.ui.text(key)` is the extension's own UI text in the player's language:
declare it in the manifest's `strings` (`"ext.phone.typing": {"en":
"typing…", "ja": "入力中…"}`), and a game translates it further with
`prismatix l10n` like its own strings
([Translation and voice](../docs/localization.md#extensions-own-text)).
Read it again when the language changes (`ctx.settings.observe`).

A screen an extension brings is designed at its Scene's size; a game whose
resolution differs gets it scaled when it is built, as the Player scales its
stock screens (positions and sizes by axis, fonts, spacing, radii and
borders by the smaller factor). Rectangles the extension publishes for
`ItemsPlaced` are in the game's pixels, so scale them by
`ctx.renderer.logicalSize()` against the design size.

Each choice model (`ctx.session.choices()`) also says where the option
goes as the Story wrote it: `label` (`school` for `- 學校 -> school`; the
`target` is the compiled label).

## Production runtime services

Long-running media and persistent state are exposed as typed engine services. Video
handles are thenable and also expose explicit lifecycle control; awaiting one uses
the native scheduler rather than blocking the update thread.

```ts
ctx.audio.playVoice("Content/Voice/chapter-01/001.ogg");
ctx.audio.stopVoice();

const opening = ctx.video.play("Content/Video/opening.mp4", {
  volume: 0.8,
  skippable: true,
});
opening.pause();
opening.resume();
await opening; // stop(), skip(), status(), error(), and token() are also available

ctx.saves.save(3);
ctx.saves.autosave();
const slot = ctx.saves.query(3);
const occupied = ctx.saves.list().filter((entry) => entry.exists);
ctx.saves.load(slot.slot);
```

Authored screens can render the same live VN data as the compatibility HUD,
backlog, choice list, and settings controls. Snapshot reads are synchronous;
observers receive one immediate value and then changed snapshots on the shared
`frame.update` clock. Calling the returned function stops delivery.

```ts
const stop = ctx.session.observeDialogue((dialogue) => {
  // Bind speaker/displayText/effect to any authored presentation.
  console.log(dialogue.speaker, dialogue.displayText);
});

const choices = ctx.session.choices();
const open = choices.find((choice) => !choice.disabled);
if (open !== undefined) ctx.session.selectChoice(open.index);

const entry = ctx.backlog.entries().at(-1);
if (entry?.voice) ctx.backlog.replayVoice(entry.sequence);

ctx.settings.set("textScale", 1.25);
stop();
```

A choice the Story greys out (`else disabled`) is listed with `disabled:
true` and its `reason`; `selectChoice` refuses it. A timed choice
(`[choice duration=5s]`) gives every option `timed: true`, `timeLeftMs` and
`timeTotalMs`; the countdown stops while menus are open and while the game
is in the background.

Backlog actions use stable `sequence` identities rather than physical array
indices, so bounded-log eviction does not retarget replay or rollback actions.

An asynchronous Story command can author one dialogue line with
`ctx.session.say()`. The line uses that Story operation's `documentId`,
`sourceId`, and `operationId` for seen state, backlog, rollback, and save
migration. Give each line its own Story command and stable sidecar ID. The
promise resolves after Advance reveals the full line and Advance is pressed
again. A saved wait resumes from the same line without replaying its voice or
adding a second backlog entry.

```ts
defineCommand<{text: string; speaker: string}>("game.narrate", async ({text, speaker}) => {
  await ctx.session.say(text, {speaker});
});
```

The command manifest must declare `await: true` and a rollback boundary.
Call `say` from an anchored Story command callback; Action handlers and
unanchored scripts cannot author dialogue.

Native playback keeps FFmpeg demux/decode on its worker and feeds bounded audio
and video frame queues. Production PDX5 packages store video as independently
authenticated 256 KiB records, so AVIO seek/read decrypts only the requested
record; encrypted MP4/H.264/AAC playback does not materialize the whole file.
WASM Preview reports native-video capability as
unavailable instead of silently substituting a different decoder.

Keyboard, controller, and pointer bindings converge on logical actions, so
extensions do not need device-specific branches:

```ts
if (ctx.input.actionPressed("advance")) {
  // advance dialogue
}
if (ctx.input.actionDown("toggle-skip")) {
  // held logical action
}
```

For a keyboard settings screen, inspect the current scancodes and use a
readable SDL key name to replace one action's keyboard shortcut atomically:

```ts
const current = ctx.input.keyBindings("quick-save").map(ctx.input.keyName);
// Start this from a settings-screen action, then poll in its update callback.
ctx.input.beginKeyCapture();
const captured = ctx.input.takeCapturedKey();
if (captured !== null) {
  // Escape is returned as an ordinary key; this UI treats it as cancel.
  if (ctx.input.keyName(captured) !== "Escape") {
    const result = ctx.input.rebindKey("quick-save", captured);
    if (result.status === "conflict") {
      // Show result.conflicts and let the player choose another key or allow sharing.
    }
  }
}
```

Capture is one-shot. The physical key is withheld from normal actions and text
input, and remains available across frame boundaries until `takeCapturedKey()`
or `cancelKeyCapture()`; `keyCaptureActive()` reports whether it is still
waiting. A settings screen should cancel capture when it closes.

An authored game-catalog binding such as
`{"key":"G","command":"screen.open","argument":"gallery"}` becomes the
named action `screen.open.gallery`. The native Player activates it only in
the gameplay input context, and a saved override replaces its default key:

```ts
ctx.input.rebindKey("screen.open.gallery", "F8");
ctx.input.registerAction("photo.inspect");
ctx.input.assignContext("photo.inspect", "photo-overlay");
ctx.input.pushContext("photo-overlay");
// Pop the overlay when its screen closes.
ctx.input.popContext();
```

`rebindKey` leaves gamepad bindings untouched. Unknown actions and invalid key
names are reported without altering the old binding. Passing `true` as its
third argument explicitly permits a shared key. The native Player persists
keyboard overrides in its existing settings file, including actions that a
script registers later. Other hosts must persist the native Input binding map
themselves. The Player selects `game` or `ui` as its base context; extensions
can assign custom actions to a context and push/pop temporary overlays.
There is not yet a project-wide declarative action-context map or a ready-made
remapping widget; authors still provide the settings-screen action, label, and
conflict-resolution UI.

Extension-owned state participates in save, seek, and rollback through a
versioned, deterministic JSON provider. Capture, restore, and migration are
synchronous and may not call back into engine operations.

```ts
let state = {affection: 0};
ctx.state.registerProvider("game.relationships", 2, {
  capture: () => state,
  restore: (saved) => { state = {...saved}; },
  migrate: (saved, fromVersion) => fromVersion === 1
    ? {affection: Number((saved as {score?: number}).score ?? 0)}
    : saved as typeof state,
});
```

The embedded sandbox remains intentionally capability-limited: these services do
not expose Node.js, host filesystem, network, process, wall-clock, dynamic code
evaluation, or unrestricted randomness.

## Stage capability parity

The stable facade exposes the presentation properties that are serializable by the native Stage; the options opt into the richer transform and compositor paths.
`backgroundWipe` is the Story's `[bg path transition=wipe rule=r]`: the
background changes at once and a whole-screen rule wipe reveals it (duration in
seconds, default 0.5; `softness` 0..1, default 0.25; `reverse`). It returns the
transition's screen effect handle, 0 when skipping lands on the end state.

```ts
const ctx = createPrismatiXContext();

ctx.stage.backgroundWipe(
  "Content/Backgrounds/night.png",
  "Content/Rules/soft-wipe.png",
  {durationSeconds: 0.7, softness: 0.2},
);
ctx.stage.layer("petals", "Content/Images/petals.png", {
  x: 80, y: 32, scaleX: 1.15, scaleY: 0.8, rotation: -8,
  alpha: 220, z: 2,
});
ctx.stage.camera({x: -24, y: 10, zoom: 1.08});
ctx.stage.screenEffect("vignette", 0.4);

// A packaged native shader/post effect. Names and ranges come from .pxeffect.
ctx.stage.customEffect("dream-tone", 0.65, {
  amount: 0.8,
  tint: [1, 0.8, 0.65, 1],
});
ctx.stage.nodeEffect("petals", "petal-glow", 0.75, {strength: 0.4});

ctx.stage.group("weather");
ctx.stage.particles("snow", "snow", {
  parent: "weather", seed: 42, rate: 90, maxParticles: 600,
  texture: "Content/Particles/snow-atlas.png",
  atlas: {columns: 4, rows: 2, frameCount: 8},
  spawnShape: "box",
  position: {x: [0, 1], y: [-0.1, 0]},
  velocity: {x: [-8, 8], y: [35, 75]},
  acceleration: {y: 4},
  lifetime: [5, 9], rotation: [0, 360], angularVelocity: [-30, 30],
  scale: [0.5, 1.2], initialOpacity: [0.7, 1],
  scaleOverLifetime: [{time: 0, value: 0.5}, {time: 1, value: 1}],
  opacityOverLifetime: [{time: 0, value: 0}, {time: 0.1, value: 1}, {time: 1, value: 0}],
  gravity: 3, wind: 2, variation: 0.25,
  burst: 40, loop: true, duration: 8,
});
```

Named values are checked by the native runtime against the packaged `number`,
`vec2`, or `color` declaration before a GPU uniform is updated. The older
positional `vec4[]` form remains accepted for existing extensions.

`flash` and `fade` are available on every graphics tier. `blur`, `vignette`, `color-grade`, and packaged shader effects require the GPU-effects tier, matching the native Stage behavior. Stage nodes (`Group`, compatibility image layers, and characters) inherit transform, visibility, opacity, and the nearest group effect from their parent. Particle presets (`rain`, `snow`, `sakura`, and `dust`/`light`) remain available; advanced emitters use the same native fixed-step, engine-seeded simulation and one geometry batch per texture/emitter. Hierarchy, node effects, complete emitter specifications and clocks, camera, transforms, background-rule progress, and post-effect values all use the existing save/checkpoint path.

## Screen and route transitions

Built-in screen effects are `none`, `fade`, `crossfade`, `slide-left`, and `slide-right`. A route call may select one directly, or a game may register a default for an outgoing/incoming route pair:

```ts
ctx.ui.setTransition("title", "hud", {
  preset: "crossfade",
  durationSeconds: 0.45,
});

ctx.ui.showModal("gallery", {
  preset: "slide-left",
  durationSeconds: 0.35,
});
```

The transition runtime captures the last complete screen as `outgoing`, renders the new screen as `incoming`, and keeps both native render textures alive for the duration. Route transitions and directly played effects use the same registry, compositor, and lifecycle.

Custom transitions are declarative. The factory runs once and receives opaque symbolic references for the two textures, normalized progress, and the logical viewport. JavaScript describes the plan; Renderer2D performs the per-frame work:

```ts
import {
  createPrismatiXContext,
  defineScreenTransition,
} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

defineScreenTransition("game.tile-flip", ({
  outgoing, incoming, progress, viewport,
}) => ({
  operator: "tiles",
  columns: 10,
  rows: 6,
  stagger: 0.42,
  order: "row-major",
  outgoing,
  incoming,
  progress,
  viewport,
}));

ctx.ui.setTransition("title", "hud", {
  preset: "game.tile-flip",
  durationSeconds: 0.9,
});
```

The symbolic texture references are intentionally opaque: extension code cannot access or retain unsafe renderer pointers. The current native operators perform blend, slide, and tile composition without issuing a JavaScript draw call per frame or per tile.

Direct playback exposes the complete effect lifecycle:

```ts
const handle = ctx.effects.play("game.tile-flip", 0.9);
if (ctx.effects.isPlaying(handle)) {
  await ctx.effects.wait(handle);
}

// Alternative terminal paths:
ctx.effects.stop(handle);   // settle and report "stopped"
ctx.effects.cancel(handle); // abort and report "cancelled"
ctx.effects.status(handle);
```

Packaged `.pxeffect` transitions use the same lifecycle and
may take validated named parameters:

```ts
const handle = ctx.effects.play("ink-wipe", 0.9, {softness: 0.12});
await ctx.effects.wait(handle);
```

An awaited screen effect is a normal engine-owned suspension point, so JavaScript commands and Actions remain cooperative with the runtime. Full-screen playback is transient across route/state restoration; the restored screen and ordinary Stage/Timeline/save data remain authoritative.
