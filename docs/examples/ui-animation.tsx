// The examples of docs/ui-animation.md, compiled. `pnpm run docs:test` runs it.
import {
  Button, Group, Scene, Text, actions, compileJsxUi, fadeIn, fadeOut, fire, goTo, pulse, slideIn, stateMachine, wait,
} from "@prisx/prismatix-authoring-sdk";

const intro = stateMachine({
  initial: "in",
  states: {
    in: {play: {Logo: fadeIn(600)}, next: {after: "1.5s", to: "idle"}},
    idle: {play: {Logo: pulse()}, next: {on: "leave", to: "out"}},
    out: {play: {Logo: fadeOut(400)}, onEnd: actions.screen.title},
  },
  any: [{on: "skip", to: "out"}],
});

const scene = (
  <Scene name="Intro" width={1280} height={720} animations={intro}>
    <Group name="Logo" fill />
    <Text name="Title" text="First Light" position={[440, 200]} size={[400, 80]}
      animate={[fadeIn({delay: 200}), slideIn("up")]} exit={fadeOut(300)} />
    <Button name="Start" text="Start" position={[540, 520]} size={[200, 60]}
      states={{hover: {scale: 1.05}, pressed: {scale: 0.97}}}
      transition={{duration: 120, ease: "easeOut"}}
      on={{clicked: [fire("leave"), wait(400), goTo("out")]}} />
  </Scene>
);

const compiled = compileJsxUi(scene, {path: "Content/UI/Intro.tsx", kind: "scene"});
if (!compiled.valid || compiled.diagnostics.length > 0)
  throw new Error(JSON.stringify(compiled.diagnostics, null, 2));
const again = compileJsxUi(scene, {path: "Content/UI/Intro.tsx", kind: "scene"});
if (JSON.stringify(again.value) !== JSON.stringify(compiled.value))
  throw new Error("Recompiling the same scene must give the same bytes");

const mistake = compileJsxUi(
  <Scene name="Broken" width={1280} height={720}>
    <Group name="Logo" animate={fadeIn(-100)} />
  </Scene>, {path: "Content/UI/Broken.tsx", kind: "scene"});
if (mistake.valid || mistake.diagnostics[0]?.code !== "PXSDKUIANIM1001")
  throw new Error("A negative duration must be PXSDKUIANIM1001");
