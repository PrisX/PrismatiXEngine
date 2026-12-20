# UI animation and behaviour

Screens move in three ways, all written in the screen's TSX:

- [Animate a screen opening and leaving](#animate-a-screen-opening-and-leaving):
  `animate={fadeIn(400)}`, `exit={fadeOut(300)}`.
- [React to the pointer](#react-to-the-pointer): `states={{hover: {scale: 1.05}}}`.
- [Do things when something happens](#do-things-when-something-happens):
  `on={{clicked: [wait(200), actions.screen.title]}}`.
- [Screens with steps](#screens-with-steps): `stateMachine({...})` for a screen
  that moves through named states, with timers and triggers.

Everything here is imported from `@prisx/prismatix-authoring-sdk`, is checked by
TypeScript as you type, and compiles to the same `.pxui` data the Player has
always run. Recompiling an unchanged file gives identical bytes: ids come from
names, never from you. [Mistakes](#mistakes-the-compiler-catches) come back
with a code and a hint. [docs/examples/ui-animation.tsx](examples/ui-animation.tsx)
compiles every example on this page.

## Animate a screen opening and leaving

```tsx
import {Group, Image, Scene, Text, fadeIn, fadeOut, slideIn} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="Title" width={1920} height={1080}>
    <Image name="Backdrop" fill path="Assets/UI/title.png" animate={fadeIn(800)} />
    <Text name="Logo" text="First Light" position={[660, 300]} size={[600, 120]}
      animate={[fadeIn({delay: 300}), slideIn("up")]} exit={fadeOut(300)} />
  </Scene>
);
```

`animate` plays as the screen opens; several presets in a list play together.
`exit` plays when the screen's `exit` state is played: a
[startup screen](ui-reference.md#startup-screens) plays it before it leaves,
and a `goTo("exit")` step plays it anywhere else.

| Preset | What it does | Defaults |
| --- | --- | --- |
| `fadeIn(duration?)`, `fadeOut(duration?)` | Opacity 0 to 1, 1 to 0 | 600ms easeOut in, 500ms easeIn out |
| `fade({from, to})` | Any opacity change | |
| `slideIn(direction?)`, `slideOut(direction?)` | Moves into or out of place, travelling `"up"`, `"down"`, `"left"` or `"right"` | 48px, in rises `"up"`, out sinks `"down"` |
| `scaleIn({from})`, `scaleOut({to})` | Grows to or shrinks from its own size, about its centre | 0.92 |
| `pop({from, overshoot})` | Grows past its size, then settles | 0.6 to 1.08, 400ms |
| `shake({distance, times, axis})` | Shakes and calms down | 8px, 3 swings, 400ms |
| `pulse({scale})` | Breathes, looping | 1.05, 1200ms |
| `tween(from, to)` | Any change of look: `tween({opacity: 0, scale: 0.9}, {opacity: 1, scale: 1})` | 300ms |

Every preset takes `duration` and `delay` (milliseconds, or a string with a
unit: `"400ms"`, `"1.5s"`), `ease` (`"linear"`, `"easeIn"`, `"easeOut"`,
`"easeInOut"`, all quadratic; `"easeOutCubic"`, `"easeOutQuint"`,
`"easeOutExpo"`, each faster off the mark and longer to settle than the one
before; `"step"`) and `loop`. A *look* (used by `tween` and `states`)
sets `opacity` (0 to 1), `scale` (a number or `[x, y]`), `offset` (`[x, y]`
pixels), `rotation` (degrees) and `tint` (`#RRGGBB` or `#RRGGBBAA`).

The presets are plain data: `fadeIn(400)` is
`{preset: "fade", from: 0, to: 1, duration: 400, ease: "easeOut"}`, and writing
that object instead compiles the same.

## React to the pointer

```tsx
<Button name="Start" text="Start" action={actions.game.start}
  states={{hover: {scale: 1.05}, pressed: {scale: 0.97, offset: [0, 2]}}}
  transition={{duration: 120, ease: "easeOut"}} />
```

`states` gives a node a look for `hover`, `pressed` and `focus`; `idle` is the
node as you wrote it (give `idle` a look to change that). The node switches on
its own signals: the pointer entering (`hover`) and leaving (`idle`), pressing
(`pressed`) and releasing (`hover` again), keyboard focus (`focus`). Looks blend
over `transition` (120ms easeOut by default; `ease` takes `"linear"`,
`"easeIn"`, `"easeOut"`, `"easeInOut"`, `"step"` and `"backOut"`, which
overshoots a little).

## Do things when something happens

```tsx
<Button name="Gallery" text="Gallery" on={{clicked: [play("flash", {wait: true}), actions.screen.gallery]}} />
```

`on` runs steps, in order, when one of the node's signals fires: `clicked`,
`pointerEntered`, `pointerExited`, `pointerDown`, `pointerUp`, `focusEntered`,
`focusExited`, `scrolled`, and `activated` on buttons. The signal firing again
starts the steps over.

| Step | Does |
| --- | --- |
| `wait(300)` | Waits before the next step |
| `goTo("out", {blend: 200})` | Switches the screen's state machine to a state |
| `play("flash", {wait: true})` | Plays a state's animation; with `wait`, the next step waits for its end |
| `fire("skip")` | Fires a trigger of the state machine |
| `setParam("hovered", true)` | Sets a bool or number parameter of the state machine |
| `setVar("seenIntro", true)` | Sets a game variable |
| `actions.screen.title`, `run("title.open", {wait: true})` | Runs a [Player action](ui-reference.md#player-actions) |
| `when({var: "love", op: ">=", value: 3}, [...], [...])` | Runs one list or the other; `{var, is: value}` tests equality |

## Screens with steps

A screen that moves through named states, such as an intro that fades in,
waits, and leaves on its own or when skipped, is a state machine:

```tsx
import {Group, Scene, actions, fadeIn, fadeOut, fire, pulse, stateMachine} from "@prisx/prismatix-authoring-sdk";

const intro = stateMachine({
  initial: "in",
  states: {
    in: {play: {Logo: fadeIn(600)}, next: {after: "1.5s", to: "idle"}},
    idle: {play: {Logo: pulse()}, next: {on: "leave", to: "out"}},
    out: {play: {Logo: fadeOut(400)}, onEnd: actions.screen.title},
  },
  any: [{on: "skip", to: "out"}],
});

export default (
  <Scene name="Intro" width={1920} height={1080} animations={intro}>
    <Group name="Logo" fill on={{clicked: fire("skip")}} />
  </Scene>
);
```

Each state's `play` names the nodes it animates. `next` says where to go; give
each way out one reason:

| `next` | Leaves the state |
| --- | --- |
| `"out"` (a bare name), `{to: "out", atEnd: true}` | When its animation ends |
| `{to: "out", after: "2s"}` | After that long in the state (counted after its `onEnter` steps) |
| `{to: "out", on: "skip"}` | When the trigger fires (`fire("skip")`); triggers are declared on first use |
| `{to: "out", if: {hovered: true}}`, `if: {volume: {gt: 0.5}}` | While parameters match; declare them in `params: {hovered: false, volume: 0}` |

`on` and `if` can join `atEnd`. `blend: 200` cross-fades into the next state,
and `priority` decides when several ways out match at once. `any` lists ways
out of every state. `onEnter` and `onEnd` take steps, run each time the state is
entered and when its animation ends. Nodes' `animate` presets join the state
the screen opens in, and `exit` presets a state called `exit`, which `next`
may name.

## Mistakes the compiler catches

TypeScript already rejects a `to` that names no state, an unknown curve or an
unknown interaction state. The compiler checks the rest (and JSON written by
hand or by a tool):

| Code | Mistake |
| --- | --- |
| PXSDKUIANIM1001 | A duration or delay that is negative or not a duration |
| PXSDKUIANIM1002 | An unknown curve |
| PXSDKUIANIM1003, 1004 | Not a preset; a preset value out of range |
| PXSDKUIANIM1005, 1006 | `play` names no node, or several nodes with that name |
| PXSDKUIANIM1007 | Two animations change the same property of a node in one state |
| PXSDKUIANIM1008 | A state mixes looping and one-shot animations |
| PXSDKUIANIM1010, 1011 | `initial` or a `to` names no state |
| PXSDKUIANIM1012 | (warning) A state nothing leads to |
| PXSDKUIANIM1014 | A way out with no reason, or `after` mixed with another |
| PXSDKUIANIM1015, 1016 | A condition or parameter that does not match its declaration |
| PXSDKUIANIM1017 | Waiting for the end of a looping animation |
| PXSDKUIANIM1018 | `animate`/`exit` beside a hand-written `animations` block |
| PXSDKUIANIM1019 | Two `after` timers in one state |
| PXSDKUIANIM1020, 1021 | An unknown interaction state; `transition` without `states` (warning) |
| PXSDKUIANIM1030–1035 | A step that is not a step, an unknown signal, state, trigger, parameter or variable |
| PXSDKUIANIM1040, 1041 | A hand-written trigger or Visual State Group already uses that signal or name |
| PXSDKUIANIM1050 | Animations on a component (they belong to the scene that uses it) |

## Hand-written blocks

A scene's `animations={{clips, stateMachine}}`, `behaviorGraph`,
`behaviorTriggers` and `visualStateGroups` written as canonical JSON keep
compiling exactly as before. What `states` and `on` generate is added to a
hand-written graph; `animate`/`exit` cannot join a hand-written `animations`
block (PXSDKUIANIM1018), so write it with `stateMachine` instead.

## Editor support

The SDK's declarations (`@prisx/prismatix-authoring-sdk`, `dist/src/index.d.ts`)
type every preset, curve, look, signal, step and state machine, so any editor
with TypeScript completes them in a project's TSX through its `tsconfig.json`
(`jsxImportSource: "@prisx/prismatix-authoring-sdk"`, which `prismatix create`
writes). The PrismatiX Story extension for VS Code covers `.pxstory` files only.
How the runtime runs all this, and the JSON shapes tools read and write, are in
the [design note](ui-behavior-design.md).
