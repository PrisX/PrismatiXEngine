# PrismatiX Authoring SDK

`@prismatix/authoring-sdk` is the frontend-neutral TypeScript tooling layer for PrismatiX projects. It is used at authoring and build time; the shipped Player does not require Node.js.

Projects created with `prismatix create` already depend on it, pinned to the
same exact version as `@prismatix/cli`. To use it from your own tooling:

```bash
pnpm add -D @prismatix/authoring-sdk
```

The public entrypoint provides:

- strict, bounded validation and deterministic serialization for the canonical PrismatiX JSON formats;
- `.pxstory` parsing with source spans, diagnostics, and recovery;
- project-aware Story compilation to versioned Runtime IR and source maps;
- character alias, expression, variable, resource, label, and extension-command validation;
- project-aware character/resource graph validation matching the native CharacterResources loader;
- structural Story localization validation;
- UI Visual State and shared property-capability validation;
- a React-free JSX runtime and typed UI components that lower to the same canonical UI contracts;
- generated contract hashes.

Named keyboard actions, contexts, and default bindings can be authored in
`Content/game.pxgame` through the typed `GameInputAction` contract; see the
[input action guide](../../docs/ui-reference.md#input-actions-and-key-bindings).

Embedding applications can declare typed Action signatures in
`settings["authoring.actionContract"]` and check their native handlers before
mounting UI; see the [host Action guide](../../docs/ui-reference.md#host-actions).

## Dynamic resource families

Static Story/UI references and catalog assets are collected automatically. If
the Player selects a file dynamically (for example, a PIMG-derived UI family
or one of several system voices), add project-relative files or directories to
the author manifest:

```json
{"resourceIncludes": ["Assets/UI/Original", "Assets/Audio/Voice/confirm.ogg"]}
```

The CLI expands directories recursively, rejects missing/empty roots and
symbolic links, and copies the files into the owned artifact as normal
dependencies. `resourceIncludes` is build-time metadata and is removed from
the canonical `project.pxproject` shipped to the Player. Direct
`compileProject` callers must provide `resolveResourceInclude(root)` returning
the file paths under each declared root; without a resolver compilation fails
instead of silently omitting media. This is for runtime assets, not TSX source
or generated UI documents. Use the asset catalog when a resource needs a
stable UUID across renames.

```ts
import {compileStory, parseStory} from "@prismatix/authoring-sdk";

const story = parseStory(source, "Story/zh-TW/chapter01.pxstory");
const result = compileStory(story, {
  documentId: "chapter01.scene01",
  characters,
  game,
  extensions,
});
```

`compileStory` compiles one document and resolves only its local labels. For
`[jump scene=...]`, `[call scene=...]`, or `[choice scene=...]`, use
`compileStoryProject` with a Story index and all referenced scene sources;
single-document compilation reports `PXSTORY1215` for these commands.

For large Story indexes, `compileStoryProject({..., onProgress})` reports each
completed scene in its `parse` and `compile` phases with locale, scene ID,
source path and per-locale `current`/`total`. `compileProject({...,
onStoryProgress})` forwards those events and adds `globalCurrent`/`globalTotal`
across locales. Callbacks are synchronous; a missing or invalid scene still
advances the count, while diagnostics remain in the compile result. The CLI
uses this API for `validate`, `dev` and builds: human output is throttled, and
`--json` streams every scene as a `PXCLI1103` progress record on stderr.
In `dev`, `StoryProjectCompilationCache` reuses the compiled operations and
source mappings for unchanged scenes after a Story edit. It also reuses their
verified label sets, so a prose edit in one scene does not reparse every other
scene. Changes to cross-scene labels or shared compile inputs reparse and
recompile affected scenes. `parse` and `compile` progress events have
`cached: true` when those phases were reused. The cache retains no parsed ASTs,
and the CLI persists verified scene results across runs. Source files are still
read on each run; changed inputs invalidate the corresponding cached result.

Story commands reject a repeated named argument with `PXSTORY1016`; the
compiler never silently chooses the last value. Diagnostics for command
arguments point to their values, including commands padded after `[`. Built-in
commands also reject misspelled named parameters with `PXSTORY1017`; `[set
affection=10]`, `[if ...]`, and extension commands keep their own parameter
rules.

## Readable Story with durable save identities

End a prose line with `\` to continue the same advance on the next source
line. Imported text can instead use
`[say speaker="湊" text="一行目\\n二行目"]` for one dialogue
operation with an in-box line break, or `[narrate text="一行目\\n二行目"]`
for narration. The quoted `text` is a JSON string, so `\\n` becomes a newline
in the Runtime operation. `say` may also include `character=alias` when the
speaker should carry a registered actor identity. This is useful when
importing scripts whose line breaks belong to a single advance step.

`[add name=score amount=1]` increments a declared integer variable in its
catalog scope. Negative integer amounts are supported. The Runtime stores the
updated value in the same session or profile scope used by `[set]`.

An ordinary `.pxstory` needs no manually authored id. New projects from
`prismatix create` start with an external identity map already prepared.
When save/seen identity
must survive text edits, `prismatix ids my-game --write` creates a
recoverable source backup, removes existing `[id ...]` directives, and writes
an author-only `<source>.pxids.json` sidecar. The Story keeps one short
`; @prismatix-ids` marker so a missing sidecar fails the build instead of
silently changing save anchors. The CLI loads adjacent maps automatically;
direct `compileStoryProject` callers must include each sidecar's text in
`sourceFiles` under its exact `<source>.pxids.json` path. Sidecars do not ship
in the Runtime artifact.

Node callers of the lower-level `compileProject` API can use
`await loadStorySourceFiles(projectRoot, storyIndex)` to read all indexed
`.pxstory` sources and any adjacent `.pxids.json` maps into its `sourceFiles`
input. Missing required Story files, oversized files, and paths escaping the
project root fail at load time. Reads have a hard 16 MiB byte cap and reject
malformed UTF-8 before Story compilation. Other Node importers can use
`readBoundedUtf8File(path, maximumBytes)` for the same byte and encoding checks.
Browser/Editor callers can continue supplying
their own `sourceFiles` map without Node filesystem access.

Importers matching external asset names to media can use
`createImportedResourceResolver(paths)`. It accepts enumerated project-relative
paths and reports ambiguous basenames instead of silently picking one; see
[imported resource resolution](../../docs/shipping.md#resolving-assets-while-importing-story).
`serializeStoryCommand(name, arguments)` safely encodes a named-argument Story
line from JSON values for these importers. The Story project compiler remains
the authority for command semantics and save identity.
`buildImportedStorySource(path, lines)` creates a Story source and external ID
sidecar from adapter-assigned stable IDs; `assembleImportedStoryProject(input)`
combines scenes and locales into an index and checked output files. See
[importing stories](../../docs/shipping.md#importing-stories-from-other-formats). Neither API decodes a
proprietary source format.

For a versioned release, `planSaveAnchorPolicy(previousRuntimeIr,
nextRuntimeIr, replacements)` compares compiled execution identities. It
returns `preserve` when all old anchors survive, or a sparse
`map-or-preserve` policy after each missing anchor receives an explicit
replacement. The result can be used as a `.pxsave-migration` document's
`anchor` field; see [save migration anchors](../../docs/shipping.md#save-migration-anchors).
Test real old saves because identical IDs do not prove identical story meaning.

The map preserves both authored ids and the exact pre-migration fallback
`sourceId` of operations that had no `[id]`. In-place prose edits, comments,
and blank lines retain those identities. For added or removed executable
operations, run `prismatix ids my-game --sync` to preview the proposed map,
then `prismatix ids my-game --sync --write` to back up and update only the
sidecars. If old operation anchors would be removed, writing is refused until
you review save compatibility and explicitly add `--accept-removals`. This flag
acknowledges the removal; it does not migrate existing saves. `--sync --check`
exits nonzero when an update is pending. Existing operation ids survive
unambiguous edits; deleted identities are listed for migration review. The
synchronizer refuses reordered,
duplicated, or otherwise ambiguous edits rather than guessing a save anchor.
Changing an operation's kind/command also needs manual review. Validate the
project and test old saves before distributing an update; stable ids alone do
not prove save compatibility. `--external` remains an explicit spelling of the
default.

Importers that retain the previous Story source can call
`synchronizeAlignedStoryIdentityMap(previousSource, nextSource, previousMap,
{isAllowedEdit})` when they can prove every executable operation remains in
the same position. The callback must accept only the importer's known textual
rewrite (for example, adding one `show transition=false` argument); the SDK
rejects added/removed operations, shape changes, unrelated edits, and stale
maps. This avoids hand-merging IDs while preserving save anchors across
repeated Story commands. It is not a general reorder override.

## Story syntax for editors

`@prismatix/authoring-sdk/story-syntax` reads a `.pxstory` the way an editor
shows it and writes it back byte for byte. It is browser-safe (no Node.js
imports), so it can run in a webview; the same names are exported from the
package root. `parseStory` reads its nodes from these blocks, so an editor and
the compiler cannot disagree about what a line is.

```ts
import {parseStoryCst, printStoryCst, readStoryParam, reparseStoryCst, storySpeakerScopes,
  withStoryBlockChanges, writeStoryParam} from "@prismatix/authoring-sdk/story-syntax";

const document = parseStoryCst(source);
printStoryCst(document) === source; // always: BOM, each line's ending, spacing, quoting
const show = document.blocks.find((block) => block.kind === "command" && block.name === "show");
const layout = {name: "show", params: [{name: "character", positional: 0},
  {name: "expression", positional: 1}, {name: "position", positional: 2}]};
const moved = withStoryBlockChanges(show, {args: writeStoryParam(show, "position", "right", layout)});
const text = printStoryCst({...document, blocks: document.blocks.map((block) => (block === show ? moved : block))});
const next = reparseStoryCst({text: source, document}, text); // re-parses only the lines around the edit
```

Blocks are `blank`, `comment`, `label`, `speaker` (`@alias` and the prose
under it), `dialogue` (`@alias[options] text`), `narration`, `command` (also
`[if]`/`[elseif]`, whose argument is the expression as written), `choice` (each item an option with its `body`, the blocks
after it up to the next option or `[endchoice]` whatever their indentation, nested choices included, and its `line` in
the block), and `macro`/`credits` with their raw body. Each keeps its source lines, so a
re-rendered block changes no other line; `readStoryParam` and
`writeStoryParam` change one argument and keep the others' spelling and order.
`storySpeakerScopes` says whose line each prose block is: after `@alias` the
speaker goes on to the next blank line, past `[id]` lines, commands, comments
and labels. Invalid lines stay editable: a `@` line that names no speaker is
narration text, a command that does not parse is a `command` block, and a
`[macro]` or `[credits]` header that does not parse opens no block, exactly as
`parseStory` recovers. `reparseStoryCst` always returns what a full parse
would. `storySyntaxSdkVersion` and `storySyntaxRevision` (4: choice bodies
are delimited by option lines and `[endchoice]`, never by indentation) let an
editor that bundles this module compare it with a project's SDK.

Indentation means nothing to Story. `formatStory(source)` returns the
canonical layout (an option's lines two spaces under it per nesting level,
everything else at its choice's depth; only leading whitespace changes, so
identities, sidecars and the compiled program stay as they are; idempotent,
and an unclosed `[choice]` leaves the lines after it as written).
`isStoryFormatted(source)` checks it, and `storyIndentationAfter(source,
line)` is the indentation an editor gives a new line typed after `line`
(0-based) on Enter. `isStoryOptionLine` and `escapeStoryOptionText` tell an
option line from text, and write text starting with `- ` as `-- `.

## Player presentation crossfades

Set Player presentation effects in the project `settings` (seconds, from 0 to
10; `0` settles immediately):

```json
{
  "player.presentationTransitions": {
    "routePreset": "crossfade",
    "routeDuration": 0.3,
    "splashPreset": "crossfade",
    "splashDuration": 0.3,
    "titlePreset": "crossfade",
    "titleDuration": 0.5,
    "loadPreset": "fade",
    "loadDuration": 1.2,
    "routeOverrides": [
      {"from": "title", "to": "settings", "preset": "slide-left", "duration": 0.4}
    ]
  },
  "player.splashes": [
    {"scene": "Content/UI/Publisher.pxui"},
    {"scene": "Content/UI/Studio.pxui", "transitionPreset": "crossfade",
      "transitionDuration": 0.5}
  ]
}
```

`routePreset`/`routeDuration` apply to Player menu routes;
`loadPreset`/`loadDuration` apply when a save is loaded and default to the route
pair; `splashPreset`/`splashDuration` apply between splash screens;
`titlePreset`/`titleDuration` apply from the final splash to the title. A splash
entry can override the effect or duration used when entering that screen.
`routeOverrides` selects an exact outgoing/incoming Player route pair; unknown
routes and duplicate pairs fail validation. Available built-in presets are
`none`, `fade`, `crossfade`, `slide-left`, and `slide-right`. `fade` passes
through the clear colour, while `crossfade` overlays the incoming frame on
the outgoing frame. Omitted settings preserve previous Player defaults
(including the 0.5-second transition into the second splash). Without any
settings every menu screen crossfades in 0.3 s, the title appears with a 0.5 s
crossfade, and Start fades through black (0.8 s out, 0.8 s in).

These presentation effects ease in and out. Story transitions (`[bg ...
duration=...]`, rule images) stay linear, as in Artemis and KiriKiri. Effect
time starts on the first frame that shows the effect, not the frame that
built the incoming screen, and a frame longer than 1/30 s advances it by only
1/30 s, so a slow frame pauses a fade instead of skipping part of it. Custom shader
transitions and a fully declarative route graph remain separate authoring gaps.

## JSX UI authoring

JSX and TSX are build-time syntax only. `Scene`, `VBox`, `HBox`, `Text`, `Image`,
`Button`, and the other typed authoring components produce an in-memory tree;
`compileJsxUi()` lowers that tree to `PrismatiXUIScene` JSON and immediately runs
the existing contract and semantic validator. Functional components are ordinary
functions and do not require React.

```tsx
import {Button, Scene, Text, VBox} from "@prismatix/authoring-sdk";

export default (
  <Scene name="Title" width={1280} height={720}>
    <VBox name="Root" fill style={{token: "menu", background: "#16182a"}}>
      <Text name="Heading" bind={{text: "locale.ui.title"}}>Title</Text>
      <Button name="Start" size={[240, 64]} action="game.start">Start</Button>
    </VBox>
  </Scene>
);
```

An explicit container is optional: a leaf such as `<Image>` or `<Motion>`, or
several top-level children, automatically receive a transparent full-scene
structural root. Existing scenes with an explicit structural root keep their
canonical node identities.

For a confirmation overlay, [`<Modal>`](../../docs/ui-reference.md#modal-dialogs) authors
the backdrop and panel while native input traps focus and backdrop clicks.

Use `jsx: "react-jsx"` and
`jsxImportSource: "@prismatix/authoring-sdk"` in `tsconfig.json`. A project may
point `uiEntryPoints` at `Content/UI/Title.tsx`; `prismatix validate/build/pack`
evaluate it during authoring, normalize the packaged route to
`Content/UI/Title.pxui`, and publish only canonical JSON. Existing `.pxui` and
`.pxuicomponent` JSON sources remain supported without changes. Explicit UUIDs
are an advanced escape hatch; normally the source path plus scene name and each
node's `name`, `stableId`, or JSX `key` provide stable, deterministic UUID seeds.
Duplicate sibling names are deterministically disambiguated. Direct layout props
such as `position`, `size`, `anchor`, `align`, and `fill`, plus CSS-like `style`,
`bind`, and `action` aliases, lower to the unchanged canonical fields.
In free layout, supplying both width and height (including `size={[w, h]}`)
makes an exact rectangle. Set `layout={{sizeRule: "content"}}` explicitly when
the control should grow beyond those dimensions to fit its content.

`TextureButton` accepts `normalPath`, `hoverPath`, `pressedPath`,
`disabledPath`, and `scaleMode` directly. `RichTextLabel` accepts ruby/markup
through `markup` (or text children), plus `vertical` and `verticalRows`. Both
can use the common `focusMode`, `hoverSoundPath`, and `activateSoundPath`
props inherited by UI nodes. `Image` accepts `path`, `scaleMode`,
`lockAspectRatio`, and `opacity` directly; `Text` and `RichTextLabel` accept
`fontSize`, wrapping, outline size/color, and text alignment. `Button` and
`TextureButton` accept caption font size and alignment. An outline color string
such as `"#2D171DFF"` is lowered to the native Color value. These typed props
override an identically named entry in
`runtimeProperties`, which remains available for less common native properties.

Common UI shorthands:

```tsx
<TextureButton name="Save" skin="Assets/UI/save/bt_save" position={[780, 776]}
  size={[96, 47]} action="save.open" />
<TextureButton name="Auto" skin={{base: "Assets/UI/mw/bt_auto",
  states: ["hover", "pressed", "disabled"]}} position={[1172, 777]}
  size={[96, 46]} action="mode.auto" bind={{enabled: "!mode.locked"}} />
<Slider name="Master" position={[919, 213]} size={[400, 18]}
  railPath="Assets/UI/rail.png" knobPath="Assets/UI/knob.png"
  railHeight={18} knobSize={20} accessibilityLabel="Master volume" />
```

- `skin="stem"` sets `stem-normal.png` and `stem-hover.png` (also used for
  pressed). The object form lists which of `hover`, `pressed` and `disabled`
  have their own image and may change the extension. Explicit `*Path` props
  still win.
- A binding string starting with `!` is the `Not` formatter:
  `bind={{enabled: "!saveLoad.page1"}}`.
- `Slider` is the typed form of `<Control runtimeType="Slider">`: `minimum`,
  `maximum`, `step`, `value`, rail/knob textures with hover and pressed
  variants, `railHeight` and `knobSize`. Its accessibility role defaults to
  `slider`.
- Button sounds rarely need per-control props: the Player plays the project's
  `player.uiActivateSound` for every button, and `player.uiCancelSound` for
  buttons whose action is `overlay.close`, `route.back`, or ends in `.cancel`.
  `activateSoundPath` on a control overrides both.

`compileProject` also checks route UI against the stock Player's host
contract. Bindings under Player-owned roots (`saveLoad.*`, `settings.*`,
`dialogue.*`, `title.*`, `system.*`, ...) must name data the Player
publishes (`PXBUILD1100`, with a suggestion for near misses), fields bound as
`item.*` inside `saveLoad.slots` or `gallery.items` templates must exist
(`PXBUILD1102`), and a node on the `hud`, `save`, `load`, `settings`,
`gallery` or `backlog` route that reuses a name the Player looks up (`Slots`,
`Master`, `Speaker`, ...) with a different control type is reported as a
warning (`PXBUILD1101`) because the Player will ignore it. Paths declared in
`player.uiData` belong to the project and are not checked here, and a
project that declares `authoring.uiContract` for its own host skips this check.

Bindings can address array items and object fields, for example
`bind={{text: "saveLoad.slots[0].title"}}`. The native ViewModel must define
`saveLoad.slots` as an array containing an object with a string `title` before
the UI is installed. Indexes are zero-based and cannot have leading zeroes.
Fixed indexed bindings refresh on replacement, but reject a replacement that
removes an actively bound item or changes its bound value type.

For a collection whose length or order can change, author one item subtree:

```tsx
import {Button, Control, ItemsGrid} from "@prismatix/authoring-sdk";

<ItemsGrid name="Slots" items={{path: "saveLoad.slots", key: "key"}}
  columns={4} itemExtent={[252, 228]} gap={[32, 18]}>
  <Control name="SlotTemplate" width={252} height={228}>
    <Button name="SlotButton" bind={{text: "item.title"}}
      action={{id: "save.slot", arguments: {slot: "$index"}}} />
  </Control>
</ItemsGrid>
```

`ItemsList` uses the same contract for a vertical list. The ViewModel path must
hold an array of objects with a unique, nonempty string or integer `key` field.
Template bindings use `item.<field>`; Actions inside a template can use
`$index` (zero-based integer) or `$key` (the item's original string/integer
key). Visible controls and their descendant Runtime IDs follow the stable key
when items reorder. Empty, duplicate, or invalid keys retain the previous
visible snapshot and emit a diagnostic. Nested item templates and template-local
Behavior/Animation targets are not yet supported. The template is a Runtime
data source, not a static first child of the GridView/ListView.

After a save, the Player hides that slot's `item.occupied` for a moment. Put
the slot's thumbnail and text in a control bound to it with a `showTransition`
and the new save fades in, including when it overwrites an older one:

```tsx
<Group name="SlotContent" bind={{visible: "item.occupied"}} showTransition={{seconds: 0.5}}>...</Group>
```

When a native UI TypeRegistry manifest is available, use
`validateUiDocument(ui, registry)` to check writable/bindable properties and
their declared `valueType` before packaging. For example, a Color property
must receive `{type: "color", value: "#2D171DFF"}`, not the plain string
`"#2D171DFF"`. `validateDocument("ui", ui)` checks the canonical document
but has no native property metadata, so it cannot catch that type mismatch.
`compileProject({..., uiTypeRegistry: registry})` applies the same check to all
authored UI routes and reusable components.

Local `.jsx`/`.tsx` modules may be imported normally, so authoring components can
live in separate files. `prismatix validate` and `build` construct a real strict
TypeScript program for each authoring module graph and report syntactic and
semantic diagnostics before build-time evaluation. The emitted temporary modules
are deleted afterward and never enter Runtime artifacts.

## Character placement

Story character placement has three readable anchors (`left`, `center`, and `right`) plus
pixel offsets and scale. Offsets are relative to the selected anchor, so a pair can share
the center anchor while sitting close together, while another scene can keep one actor in
the center and one at the side.

```pxstory
[show character=guide position=center x=-150 y=180 scale=0.82]
[show character=friend position=center x=150 y=180 scale=0.82]

; Move an existing actor to the right anchor and adjust the close-up smoothly.
[move character=friend position=right x=-80 y=140 scale=0.9 duration=450ms ease=easeInOut wait=true]
```

`x`, `y`, and `scale` remain fully author-controlled. Positive `y` moves a bottom-anchored
sprite downward, which is useful for conventional upper-body visual-novel framing.

For a multilingual Story, keep one stable character alias and optionally give
its `.pxcharacter` document localized speaker names:

```json
{"displayName":"小光","displayNames":{"ja-JP":"ヒカリ","en-US":"Hikari"},"aliases":["hikari"]}
```

The other required character fields are omitted from this excerpt. `@hikari`
then emits the locale's `speaker` text while retaining the same `character` ID
and save/seen operation IDs. Missing locales use `displayName`. The project
compiler allows translated speaker text but still rejects changes to actor
identity or control flow across locales. This affects authored Story dialogue;
it does not localize arbitrary native/JavaScript calls that bypass Story.

For a displayed speaker with no character resource, quote the name after `@`,
or write any non-identifier name directly:

```pxstory
@"小光"
早安，今天也一起加油吧。

@小光「早安，今天也一起加油吧。」
```

`@name text` speaks one line and returns to narration. `@alias[smile left
voice=v001] text` changes the expression or position and plays a voice for
that line only. See the [cookbook](../../docs/story-reference.md#short-forms-and-asset-names)
for these forms and the `storyAssets` short-name roots used by
`compileProject` and `createStoryAssetIndex`.

This emits a `dialogue` operation with separate `speaker` and `text` fields and
an empty character identity. Each locale may translate the quoted speaker.
Unlike `@hikari`, it does not select a portrait, voice directory, or other
character-catalog resource. Existing narration cannot be converted to dialogue
in a shipped game without reviewing save/seen identity migration.

## Project-aware character resources

Layered expression sprites have a typed, validated `.pxportrait` authoring
contract. See [layered portrait authoring](../../docs/story-reference.md#layered-portraits)
for the helper, coordinate semantics, and dependency rules.

For reusable image-layer animations, `defineMotion` and `serializeMotion`
create a validated `.pxmotion` with parented layers and keyed position, scale,
rotation, opacity, or step visibility tracks. It also supports atlas
frame rectangles and discrete `frame` keys. The default
canvas mode is `fit`. The native `MotionSampler` can seek deterministically
without per-frame allocations, and `DrawMotionPose` draws its result through
the ordinary image renderer. `Motion` is a TSX UI component backed by the
native `MotionRect`; Player, splash scenes and both previews can load its
descriptor, and project compilation collects the clip's image dependencies.
Splash pages now prefetch static UI image dependencies and wait before fading
out the current page; the configured start route is also prefetched during
boot. Story commands, a general route/transition preload
handshake, masks, blur, and audio markers are not implemented.
The image-layer renderer and atlas selection have framebuffer integration tests.
See [the motion guide](../../docs/story-reference.md#camera-and-layered-motion).

```ts
import {serializeMotion} from "@prismatix/authoring-sdk";

const logo = serializeMotion({
  id: "logo-reveal", canvas: {width: 1920, height: 1080}, duration: 1.5,
  layers: [{id: "logo", image: "Assets/Motion/logo.png",
    width: 480, height: 160, x: 960, y: 540, anchorX: 0.5, anchorY: 0.5}],
  tracks: [{layer: "logo", property: "opacity", keys: [
    {time: 0, value: 0}, {time: 0.5, value: 1, curve: "easeOut"},
  ]}],
});
if (!logo.valid) throw new Error(JSON.stringify(logo.diagnostics));
// Write logo.value to Assets/Motion/logo.pxmotion and declare/reference it.
```

Use `<Motion path="Assets/Motion/logo.pxmotion" playhead={0} />` inside a
TSX UI scene. `position={[x, y]}` remains the normal layout coordinate;
`playhead` is playback time in seconds.

Standalone schema validation cannot prove that a `.pxproject` character descriptor and its `.pxcharacter` document agree, or that expression asset UUIDs exist with a Runtime-compatible kind. Use `validateProjectCharacterResources()` once the project provider has loaded those documents.

```ts
import {validateProjectCharacterResources} from "@prismatix/authoring-sdk";

const validation = validateProjectCharacterResources(
  project,
  {
    "Characters/11111111-1111-4111-8111-111111111111.pxcharacter": yuki,
  },
  {assetExists: (path) => vfs.exists(path)},
);
```

The validator keeps IO outside the SDK and checks descriptor/document identity, global expression identities, runtime lookup ambiguity, expression asset kind/identity, optional asset existence, and the same character alias limits enforced by the native Runtime.

## Resource identity policy

PrismatiX authoring is **path-first**. Authors may use ordinary project-relative paths such as `Assets/BG/classroom.webp`; the asset catalog is not a virtual filesystem and ordinary assets do not need a UUID merely to be referenced.

Stable asset identities remain available for resources that benefit from rename/move stability or are referenced by identity-bearing authored objects such as character expressions. Those references compile to the canonical `asset:<uuid>` Runtime token and are resolved against `project.pxproject` before VM execution. The Runtime keeps both the stable UUID and the resolved last-known path.

```ts
import {assetToken} from "@prismatix/authoring-sdk";

const stableSprite = assetToken("33333333-3333-4333-8333-333333333333");
// asset:33333333-3333-4333-8333-333333333333
```

This deliberately keeps the authoring surface friendly without removing the existing stable-identity layer used by character resources, runtime asset resolution, packaging, and rename-safe references.

Run `pnpm run check` at the repository root to verify schemas, generated contract freshness, the TypeScript build, package exports, and contract tests.
