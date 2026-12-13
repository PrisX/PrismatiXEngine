# UI behaviour and animation: design note

How a `.pxui` scene's animation state machine, Visual State Groups and
Behavior Graph work, what the typed authoring API in the SDK
(`packages/authoring-sdk/src/ui-animation.ts`) compiles to, and the JSON
contract PrismatiX Studio's visual editor can build on. Authors read
[UI animation and behaviour](ui-animation.md) instead.

## What `.pxui` stores

A scene (`Contracts/ui.schema.json`, `schemaRevision` 1) has four parts that
move it. All ids are UUIDs; `position` and `groups` are editor layout the
Player ignores.

- **`animations`**: `clips` and one `stateMachine`.
  - A clip has `name`, `duration` (seconds), `loop` and `tracks`. A track
    animates one property of one node (`opacity`, `rotation`, `scale`,
    `translation`, `pivot`, `modulate`, `visibility`, `enabled`, `offsets`,
    `minimumSize`) through `keys` (`time`, `value`, `easing`,
    `interpolation`). A segment plays the curve of the key it **ends** at, so
    the first key's `easing` never shows.
  - The state machine has `parameters` (`trigger`, `bool`, `number`, each with
    a default), `states` (a `name`, one clip, a `position`) and `transitions`
    (`fromStateId` or `null` for any state, `toStateId`, `conditions` on
    parameters, `hasExitTime` with `exitTime` as a fraction of the clip,
    `duration` as a cross-fade, `priority`). `entryStateId` plays when the
    scene is installed.
- **`visualStateGroups`**: named states that override node properties, with
  timed transitions (`step`, `linear`, `easeIn`, `easeOut`, `easeInOut`,
  `backOut`, optionally a clip). Nothing switches them but the
  `visualState.set` action.
- **`behaviorGraph`**: `nodes` of 15 kinds, `links` between named pins, and
  `groups`. Flow nodes run in order (`signalEntry`, `action`, `sequence`,
  `branch`, `delay`, `setVariable`, `setProperty`, `playAnimation`,
  `setAnimationParameter`, `travelAnimationState`); data nodes compute inputs
  (`constant`, `compare`, `boolean`, `getVariable`, `getProperty`). Flow may
  not loop.
- **`behaviorTriggers`**: one per node and signal, starting a Signal Entry with
  a reentry policy (`allow`, `ignoreWhileRunning`, `restart`).

## How the Player runs it

Each installed scene gets one `UIContext` (Player, Preview and the splash host
alike, through `UiApplication`). Installing it plays the entry state. Every
frame `UIContext::Update`:

1. advances the current clip, then takes the first transition whose exit time
   and conditions pass (any-state transitions first, higher priority first),
   consuming the triggers it used;
2. advances Visual State blends;
3. advances running actions and Behavior fibers. A fiber runs flow nodes at
   once until a `delay`, an awaited action or an awaited animation, and is
   saved with the game;
4. turns the state machine's events into signals on the scene's root Control
   (below), which start any triggers bound to them.

Hosts drive states by name: the splash host plays `enter`, holds for
`minimumDuration`, then plays `exit` (`player.splashes` can rename both);
buttons and graphs use `animation.trigger`, `animation.bool`,
`animation.number`, `animation.travel` and `visualState.set`.

## What the runtime gained

The authoring API needed two things the graph could not reach before:

- **State events.** `UIAnimationController` now records when a state is
  entered and when a one-shot clip reaches its end (once per entry; restoring
  a checkpoint does not count as entering). `UIContext` emits them as the
  root's `animationStateEntered` and `animationStateFinished` signals with a
  `state` argument, after the frame's fibers ran. Both are TypeRegistry
  signals of every Control and accepted by the parser. A trigger with
  `reentry: "restart"` on `animationStateEntered` cancels the previous
  state's pending steps whenever the state changes, which is what makes
  "after N ms in this state" exact.
- **`visualState.set` as a catalog action.** `UIContext` handled it but the
  built-in action catalog did not list it, so a Behavior `action` node could
  not call it.

Nothing in the file format changed: `schemaRevision` stays 1 and no field was
added. The new signals are new vocabulary inside existing fields, so an older
engine rejects a scene that uses them (`PXSDKUI1062`, `PXUISTUDIO2010`)
instead of silently ignoring a timer or a step.

## What the authoring API compiles to

| Authored | Runtime |
| --- | --- |
| Node `animate` / `exit` | Tracks in the clip of the state the scene opens in (`enter` without a machine) / of the `exit` state |
| `fade`, `slide`, `scale`, `pop`, `shake`, `pulse`, `tween` | Tracks of `opacity`, `translation`, `scale` (with a `pivot` key at the centre), `modulate`, `rotation`; a `delay` holds the first value; both keys of a segment carry its curve |
| `stateMachine` state | A state and its clip, both named after it; `editor.positions` become the state's `position` (otherwise 240px apart) |
| `next: "x"`, `{atEnd: true}` | Transition with `hasExitTime`, `exitTime: 1` |
| `{on: "t"}` | Trigger parameter `t` and a `triggered` condition |
| `{if: {p: v}}` | `equal`, or `greater`/`greaterEqual`/`less`/`lessEqual`/`notEqual` from `gt`/`gte`/`lt`/`lte`/`not` |
| `any: [...]` | Transitions with `fromStateId: null` |
| `blend`, `priority` | Transition `duration`, `priority` |
| `{after: "2s"}`, `onEnter` | A root trigger on `animationStateEntered` (`restart`): per state a `compare` of the signal's `state` and a `branch`, then the steps, then `delay` and `travelAnimationState` |
| `onEnd` | The same on `animationStateFinished` (`allow`) |
| Node `states`, `transition` | Visual State Group `<name>.states` (states `idle` and those given, every pair of transitions) and triggers on the node's pointer and focus signals running `visualState.set` |
| Node `on` | One trigger per signal (`restart`) and its steps chained from the Signal Entry; a list with `when` before its end runs under a `sequence` |
| Steps | `action`, `delay`, `travelAnimationState`, `playAnimation`, `setAnimationParameter`, `setVariable`, `getVariable` + `compare` + `branch` |

Ids are `stableUuid(documentId, seed)` with seeds made of names:
`animation/clip/<state>`, `animation/clip/<state>/track/<nodeId>/<property>/key/<n>`,
`animation/state/<state>`, `animation/transition/<from>/<n>`,
`animation/param/<name>`, `behavior/node/node/<nodeId>/<signal>/steps/<n>`,
`behavior/trigger/<nodeId>/<signal>`. Renaming a state changes its ids, so
a save made on that screen no longer restores its animation checkpoint.

A hand-written `animations` block is copied unchanged (the API cannot add to
it); hand-written graph nodes, triggers and Visual State Groups are kept and
the generated ones appended after them.

## Studio contract

The Studio edits the **authored form**, never the generated graph: the props
`animate`, `exit`, `states`, `transition` and `on` on nodes and a scene's
`animations`. Every value is JSON, so a Studio layout can hold it in node
props and print it back either as builder calls (`fadeIn(600)`) or as the
object literal; both compile to the same bytes. The TypeScript types in
`ui-animation.ts` are the schema:

```jsonc
// UiAnimationPreset (one, or a list played together)
{"preset": "fade", "from": 0, "to": 1, "duration": 600, "delay": 0, "ease": "easeOut", "loop": false}
{"preset": "slide", "mode": "in", "direction": "up", "distance": 48, "duration": 600, "ease": "easeOut"}
{"preset": "scale", "from": 0.92, "to": 1}   {"preset": "pop", "from": 0.6, "overshoot": 1.08}
{"preset": "shake", "distance": 8, "times": 3, "axis": "x"}   {"preset": "pulse", "scale": 1.05, "loop": true}
{"preset": "tween", "from": {"opacity": 0, "scale": 0.9}, "to": {"opacity": 1, "offset": [0, 0]}}

// UiStateMachine (a scene's `animations`)
{
  "format": "PrismatiXStateMachine", "version": 1,
  "initial": "in",
  "params": {"hovered": false, "volume": 0, "skip": "trigger"},
  "states": {
    "in":  {"play": {"Logo": {"preset": "fade", "from": 0, "to": 1, "duration": 600}},
            "next": {"to": "out", "after": 1500},
            "onEnter": [{"id": "demo.ping", "arguments": {}}]},
    "out": {"play": {"Logo": [{"preset": "fade", "from": 1, "to": 0}]},
            "next": ["in", {"to": "in", "on": "skip", "blend": 200, "priority": 1}],
            "onEnd": [{"wait": 300}, {"goTo": "in"}]}
  },
  "any": [{"to": "out", "on": "skip"}],
  "editor": {"positions": {"in": [0, 0], "out": [240, 0]}}
}

// Steps (UiStep): a UI action {id, arguments}, or one of
{"run": "title.open", "arguments": {}, "wait": true}  {"wait": 300}  {"goTo": "out", "blend": 200}
{"play": "flash", "wait": true}  {"fire": "skip"}  {"setParam": "hovered", "value": true}
{"setVar": "seen", "value": true}  {"if": {"var": "love", "op": ">=", "value": 3}, "then": [], "else": []}

// Node props
"states": {"hover": {"scale": 1.05}, "pressed": {"scale": [0.97, 0.97], "offset": [0, 2]}}
"transition": {"duration": 120, "ease": "easeOut"}
"on": {"clicked": [{"fire": "skip"}]}
```

Durations are milliseconds or `"400ms"`/`"1.5s"` strings. Layout belongs to
the Studio: state positions live in `editor.positions` (copied to the
runtime's ignored `position`); generated graph nodes are laid out in columns
by step and grouped by origin (`Start: pointerEntered`, `State entered`), so a
read-only graph view needs no positions of its own. The diagnostics above
carry a `details` path into the authored form (`nodes[3].animate`,
`animations.states.out.next[0].to`) that the Studio can point at.

The presets line up with the Studio's existing screen effects
(`src/lib/screens/screen-motion.ts` there): its `fade`, `slide` and `zoom`
are `fade`, `slide` and `scale` here, with the same direction meaning, the
same defaults (600ms easeOut in, 500ms easeIn out, 48px, 0.92) and the same
keys: `fadeIn()`, `[fadeIn(), scaleIn()]` and `[fadeIn(), slideIn("up")]` on one
node compile to exactly the clips its effect reader recognises.

The Starter's splash (`Samples/Starter/Content/UI/Splash.tsx`) and the one
`prismatix create` writes use `animate`/`exit` (tweens timed to the startup
chime, see [ui-reference.md](ui-reference.md#how-the-logo-splash-is-made))
instead of a Studio layout (`Splash.studio.json`); the first fade-only form
is kept as the test fixture `Tests/Fixtures/UiBehavior/Content/UI/Splash.tsx`.
The Studio's own splash preset still writes the layout form until it reads
and writes the authored form.
