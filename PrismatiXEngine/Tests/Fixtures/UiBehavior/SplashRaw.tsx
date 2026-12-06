// The Starter splash as it was before the typed animation API: the canonical block written by hand.
import {ColorRect, Group, Image, Scene} from "@prisx/prismatix-authoring-sdk";

export default (
  <Scene name="Splash"
    width={1920}
    height={1080}
    animations={{
      clips: [
        {
          id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b12",
          name: "enter",
          duration: 0.6,
          loop: false,
          tracks: [
            {
              id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b14",
              nodeId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b11",
              property: "opacity",
              keys: [
                {
                  id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b18",
                  time: 0,
                  value: 0,
                  easing: "easeOut",
                  interpolation: "linear",
                },
                {
                  id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b19",
                  time: 0.6,
                  value: 1,
                  easing: "linear",
                  interpolation: "linear",
                },
              ],
            },
          ],
        },
        {
          id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b13",
          name: "exit",
          duration: 0.7,
          loop: false,
          tracks: [
            {
              id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b15",
              nodeId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b11",
              property: "opacity",
              keys: [
                {
                  id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b1a",
                  time: 0,
                  value: 1,
                  easing: "easeIn",
                  interpolation: "linear",
                },
                {
                  id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b1b",
                  time: 0.7,
                  value: 0,
                  easing: "linear",
                  interpolation: "linear",
                },
              ],
            },
          ],
        },
      ],
      stateMachine: {
        entryStateId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b16",
        parameters: [],
        transitions: [],
        states: [
          {
            id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b16",
            name: "enter",
            clipId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b12",
            position: {x: 0, y: 0},
          },
          {
            id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b17",
            name: "exit",
            clipId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b13",
            position: {x: 240, y: 0},
          },
        ],
      },
    }}>
    <Group name="SplashRoot" fill>
      <ColorRect name="Backdrop" fill color="#000000FF" />
      <Group name="Logo" id="5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b11" fill>
        <Image name="LogoImage"
          position={[448, 380]} size={[1024, 320]}
          path="Content/UI/PrismatiX/PrismatiXEngine_Logo.png"
          scaleMode="Fit" />
      </Group>
    </Group>
  </Scene>
);
