// A scene that uses every runtime path of the typed animation API: a timed
// state, a looping state left by a trigger, an onEnd step, hover/pressed
// states on a button and a click handler. UiBehaviorAuthoringTests runs the
// compiled Machine.pxui headless.
import {Button, Group, Scene, fadeIn, fadeOut, fire, goTo, pulse, stateMachine} from "@prisx/prismatix-authoring-sdk";

const machine = stateMachine({
  initial: "intro",
  states: {
    intro: {play: {Logo: fadeIn(200)}, next: {after: 500, to: "idle"}},
    idle: {play: {Logo: pulse({duration: 400})}, next: {on: "leave", to: "outro"}},
    outro: {play: {Logo: fadeOut(200)}, onEnd: goTo("done")},
    done: {},
  },
});

export default (
  <Scene name="Machine" width={1280} height={720} animations={machine}>
    <Group name="Logo" fill />
    <Button name="Start" text="Start" position={[100, 100]} size={[200, 60]}
      states={{hover: {scale: 1.05}, pressed: {scale: 0.97}}} transition={{duration: 100}}
      on={{clicked: fire("leave")}} />
  </Scene>
);
