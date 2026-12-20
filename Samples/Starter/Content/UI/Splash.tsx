import {ColorRect, Group, Image, Scene, tween} from "@prisx/prismatix-authoring-sdk";

// PrismatiX, drawn in time with its chime (it starts 0.5 s in): the X in
// two pen strokes on the chime's two strikes, the letters appearing nearest
// the X first and drifting out to their places, the star turning into
// place; then the logo, still, until the letters and the star fade, then
// the X. Pure black, and nothing but the logo's own parts.
//
// Every part is the logo image itself (a region of it), and once they have
// settled the whole image takes over, so the settled frame is the logo,
// pixel for pixel. player.splashes plays animate, holds, then plays exit;
// with reduced motion it shows the screen as written: the logo alone, still
// (what only animates is written unseen, opacity 0).
// See docs/ui-reference.md, "How the logo splash is made".
const logo = "Content/UI/PrismatiX/PrismatiXEngine_Logo.png";
const x = {region: [450, 48, 155, 222], position: [898, 428], size: [155, 222]} as const;

// The X in four quarters, split where its strokes cross. Each stroke is one
// pen stroke from its top end to its bottom end: on its strike a black cover
// slides down the X's full height, so the quarter above the crossing is
// uncovered first, then the one below; each quarter clips its own cover.
const quarters = [
  {name: "TopLeft", position: [898, 428], size: [77.5, 100], x: [0, 0], delay: 500},
  {name: "BottomRight", position: [975.5, 528], size: [77.5, 122], x: [-77.5, -100], delay: 500},
  {name: "TopRight", position: [975.5, 428], size: [77.5, 100], x: [-77.5, 0], delay: 620},
  {name: "BottomLeft", position: [898, 528], size: [77.5, 122], x: [0, -100], delay: 620},
] as const;
// Each letter: its region of the logo, where it is drawn, how far toward
// the X it starts, and when it appears (nearest the X first).
const letters = [
  {region: [22, 124, 49, 95], position: [470, 504], size: [49, 95], from: 33.67, appear: 1045},
  {region: [88, 124, 32, 95], position: [536, 504], size: [32, 95], from: 29.65, appear: 1013},
  {region: [138, 124, 12, 95], position: [586, 504], size: [12, 95], from: 26.85, appear: 991},
  {region: [168, 124, 41, 95], position: [616, 504], size: [41, 95], from: 23.73, appear: 966},
  {region: [227, 124, 72, 95], position: [675, 504], size: [72, 95], from: 18.52, appear: 925},
  {region: [316, 124, 55, 95], position: [764, 504], size: [55, 95], from: 12.88, appear: 881},
  {region: [388, 124, 35, 95], position: [836, 504], size: [35, 95], from: 8.54, appear: 847},
  {region: [436, 124, 13, 95], position: [884, 504], size: [13, 95], from: 5.95, appear: 827},
  {region: [606, 124, 40, 95], position: [1054, 504], size: [40, 95], from: -6.9, appear: 834},
  {region: [675, 124, 47, 95], position: [1123, 504], size: [47, 95], from: -11.97, appear: 874},
  {region: [750, 124, 54, 95], position: [1198, 504], size: [54, 95], from: -17.47, appear: 917},
  {region: [834, 124, 12, 95], position: [1282, 504], size: [12, 95], from: -21.88, appear: 952},
  {region: [876, 124, 47, 95], position: [1324, 504], size: [47, 95], from: -26.04, appear: 985},
  {region: [951, 131, 54, 88], position: [1399, 511], size: [54, 88], from: -31.54, appear: 1028},
] as const;

export default (
  <Scene name="Splash" width={1920} height={1080}>
    <Group name="SplashRoot" fill pivot={[0.5, 0.5]}>
      <ColorRect name="Backdrop" fill color="#000000FF" />

      {/* The logo in parts, each a region of the image: shown until the whole image takes over, and again for the ending. */}
      <Group name="Parts" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 2250, duration: 16, ease: "step"})}
        exit={tween({opacity: 1}, {opacity: 1}, {duration: 16})}>
        {/* The X drawn stroke by stroke, then whole. */}
        <Group name="Strokes" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 770, duration: 16, ease: "step"})}>
          {quarters.map((quarter) =>
            <Group name={`Quarter${quarter.name}`} position={quarter.position} size={quarter.size} clipContent>
              <Image name="XQuarter" path={logo} region={x.region} scaleMode="Stretch" opacity={0}
                position={quarter.x} size={x.size} animate={tween({opacity: 1}, {opacity: 1}, {duration: 16})} />
              <ColorRect name="Cover" position={quarter.x} size={x.size} color="#000000FF" style={{opacity: 0}}
                animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [0, x.size[1]]},
                  {delay: quarter.delay, duration: 150, ease: "easeOutCubic"})} />
            </Group>)}
        </Group>
        <Image name="X" path={logo} region={x.region} scaleMode="Stretch" opacity={0} position={x.position} size={x.size}
          animate={tween({opacity: 0}, {opacity: 1}, {delay: 770, duration: 16, ease: "step"})}
          exit={tween({opacity: 1}, {opacity: 0}, {delay: 140, duration: 460, ease: "easeIn"})} />
        {letters.map((letter, index) =>
          <Image name={`Letter${index + 1}`} path={logo} region={letter.region} scaleMode="Stretch" opacity={0}
            position={letter.position} size={letter.size}
            animate={[tween({offset: [letter.from, 0]}, {offset: [0, 0]}, {delay: 780, duration: 1100, ease: "easeOutExpo"}),
              tween({opacity: 0}, {opacity: 1}, {delay: letter.appear, duration: 520, ease: "easeOutCubic"})]}
            exit={tween({opacity: 1}, {opacity: 0}, {duration: 300, ease: "easeIn"})} />)}
        <Image name="Star" path={logo} region={[983, 84, 41, 46]} scaleMode="Stretch" opacity={0} pivot={[0.5, 0.5]}
          position={[1431, 464]} size={[41, 46]}
          animate={[tween({opacity: 0}, {opacity: 1}, {delay: 1800, duration: 160, ease: "linear"}),
            tween({rotation: -45, scale: 0.55}, {rotation: 0, scale: 1}, {delay: 1800, duration: 420, ease: "easeOutQuint"})]}
          exit={tween({opacity: 1}, {opacity: 0}, {duration: 300, ease: "easeIn"})} />
      </Group>

      {/* The logo image itself while it holds: the same pixels as the settled parts. */}
      <Image name="Logo" path={logo} scaleMode="Fit" pivot={[0.5, 0.5]}
        position={[448, 380]} size={[1024, 320]}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 2250, duration: 16, ease: "step"})}
        exit={tween({opacity: 0}, {opacity: 0}, {duration: 16})} />
    </Group>
  </Scene>
);
