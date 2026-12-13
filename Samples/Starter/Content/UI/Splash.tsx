import {ColorRect, Group, Image, Scene, fade, tween} from "@prisx/prismatix-authoring-sdk";

// PrismatiX: a prism, light split into colour. A beam of white light enters
// and, on the chime's first strike (it starts 0.5 s in), splits at the crossing
// into the cyan beam that draws the first stroke of the X; the magenta beam
// draws the second on the second strike (620 ms). The letters resolve
// outward from the X, a light passes over them, the star ignites, and the
// logo holds, alive, until it disperses into its two colours.
//
// Every part is the logo image itself (a region of it), so the settled
// frame is the logo, pixel for pixel. player.splashes plays animate, holds,
// then plays exit; with reduced motion it shows the screen as written: the
// logo alone, still (what only animates is written unseen, opacity 0).
// See docs/ui-reference.md, "How the logo splash is made".
const logo = "Content/UI/PrismatiX/PrismatiXEngine_Logo.png";
const light = {glow: "Content/UI/PrismatiX/light-glow.png", beam: "Content/UI/PrismatiX/light-beam.png", mote: "Content/UI/PrismatiX/light-mote.png"};

// Each letter: its region of the logo, where it is drawn, how far it starts
// toward the X, when it appears (nearest the X first) and when the light reaches it.
const letters = [
  {region: [22, 124, 49, 95], position: [470, 504], size: [49, 95], from: 48.05, delay: 1354, lit: 1269},
  {region: [88, 124, 32, 95], position: [536, 504], size: [32, 95], from: 42.3, delay: 1278, lit: 1292},
  {region: [138, 124, 12, 95], position: [586, 504], size: [12, 95], from: 38.3, delay: 1240, lit: 1309},
  {region: [168, 124, 41, 95], position: [616, 504], size: [41, 95], from: 33.85, delay: 1164, lit: 1327},
  {region: [227, 124, 72, 95], position: [675, 504], size: [72, 95], from: 26.4, delay: 1088, lit: 1358},
  {region: [316, 124, 55, 95], position: [764, 504], size: [55, 95], from: 18.35, delay: 1012, lit: 1391},
  {region: [388, 124, 35, 95], position: [836, 504], size: [35, 95], from: 12.15, delay: 936, lit: 1416},
  {region: [436, 124, 13, 95], position: [884, 504], size: [13, 95], from: 8.45, delay: 860, lit: 1431},
  {region: [606, 124, 40, 95], position: [1054, 504], size: [40, 95], from: -9.9, delay: 898, lit: 1507},
  {region: [675, 124, 47, 95], position: [1123, 504], size: [47, 95], from: -17.15, delay: 974, lit: 1536},
  {region: [750, 124, 54, 95], position: [1198, 504], size: [54, 95], from: -25, delay: 1050, lit: 1568},
  {region: [834, 124, 12, 95], position: [1282, 504], size: [12, 95], from: -31.3, delay: 1126, lit: 1594},
  {region: [876, 124, 47, 95], position: [1324, 504], size: [47, 95], from: -37.25, delay: 1202, lit: 1619},
  {region: [951, 131, 54, 88], position: [1399, 511], size: [54, 88], from: -45.1, delay: 1316, lit: 1651},
] as const;
// Motes of dust in the light, each drifting once (nothing loops).
const motes = [
  {position: [523.92, 508.4], drift: [14, -22], opacity: 0.33, appear: 900},
  {position: [616.08, 569.2], drift: [-9, -30], opacity: 0.24, appear: 1037},
  {position: [687.76, 486], drift: [21, -16], opacity: 0.3, appear: 1174},
  {position: [759.44, 598], drift: [6, -34], opacity: 0.21, appear: 1311},
  {position: [841.36, 463.6], drift: [-15, -19], opacity: 0.36, appear: 948},
  {position: [923.28, 639.6], drift: [12, -27], opacity: 0.22, appear: 1085},
  {position: [1005.2, 444.4], drift: [-8, -24], opacity: 0.3, appear: 1222},
  {position: [1076.88, 585.2], drift: [18, -31], opacity: 0.27, appear: 1359},
  {position: [1148.56, 502], drift: [-20, -14], opacity: 0.33, appear: 996},
  {position: [1220.24, 623.6], drift: [9, -29], opacity: 0.2, appear: 1133},
  {position: [1291.92, 473.2], drift: [-12, -21], opacity: 0.3, appear: 1270},
  {position: [1363.6, 559.6], drift: [16, -25], opacity: 0.26, appear: 907},
  {position: [575.12, 649.2], drift: [-6, -18], opacity: 0.18, appear: 1044},
  {position: [1414.8, 431.6], drift: [-10, -28], opacity: 0.22, appear: 1181},
] as const;
// Sparks off the star: where each flies.
const sparks = [
  [-45.03, -26],
  [-9.84, -36.71],
  [30, -51.96],
  [41.35, -15.05],
  [50.75, 23.67],
  [12.31, 33.83],
  [-19.44, 41.69],
  [-31.95, 11.63],
] as const;

export default (
  <Scene name="Splash" width={1920} height={1080}>
    <Group name="SplashRoot" fill pivot={[0.5, 0.5]}>
      <ColorRect name="Backdrop" fill color="#000000FF" />

      {/* Bloom behind the X once it is drawn: it breathes up and down once and is gone before the logo settles. */}
      <Group name="Bloom" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 700, duration: 300, ease: "easeOut"})}>
        <Group name="BloomSettle" fill animate={tween({opacity: 1}, {opacity: 0.45}, {delay: 1000, duration: 500, ease: "easeOut"})}>
          <Group name="BloomBreathe" fill animate={tween({opacity: 0.7}, {opacity: 1}, {delay: 1200, duration: 1000, ease: "easeInOut"})}>
            <Group name="BloomFade" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 2200, duration: 750, ease: "easeIn"})}>
              <Image name="BloomLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
                position={[814.5, 367]} size={[320, 320]}
                animate={tween({scale: 0.8, tint: "#C9B8FF"}, {scale: 1.2, tint: "#C9B8FF"},
                  {delay: 500, duration: 2450, ease: "easeOut"})} />
            </Group>
          </Group>
        </Group>
      </Group>

      {/* The logo in parts, each a region of the image: shown until the whole image takes over. */}
      <Group name="Parts" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 2050, duration: 16, ease: "step"})}>
        <Group name="Cross" fill>
          {/* Shown from the start under the masks (written unseen, so reduced motion shows only the logo). */}
          <Image name="X" path={logo} region={[450, 48, 155, 222]} scaleMode="Stretch" opacity={0}
            position={[898, 428]} size={[155, 222]}
            animate={tween({opacity: 1}, {opacity: 1}, {duration: 16})} />
          {/* Dispersion at the crossing: the X in each colour, apart, closing in as the second stroke lands. */}
          <Group name="Dispersion" fill style={{opacity: 0}}
            animate={tween({opacity: 0}, {opacity: 1}, {delay: 604, duration: 16, ease: "step"})}>
          <Image name="XCyan" path={logo} region={[450, 48, 155, 222]} scaleMode="Stretch" opacity={0}
            position={[898, 428]} size={[155, 222]}
            animate={tween({opacity: 0.7, offset: [-5, 0], tint: "#42CAFF"}, {opacity: 0, offset: [0, 0], tint: "#42CAFF"},
              {delay: 620, duration: 420, ease: "easeOut"})} />
          <Image name="XMagenta" path={logo} region={[450, 48, 155, 222]} scaleMode="Stretch" opacity={0}
            position={[898, 428]} size={[155, 222]}
            animate={tween({opacity: 0.7, offset: [5, 0], tint: "#FF83D9"}, {opacity: 0, offset: [0, 0], tint: "#FF83D9"},
              {delay: 620, duration: 420, ease: "easeOut"})} />
          </Group>
        </Group>
        {/* The letters resolve outward from the X, dim, and brighten as the light passes. */}
        {letters.map((letter, index) =>
          <Image name={`Letter${index + 1}`} path={logo} region={letter.region} scaleMode="Stretch" opacity={0}
            position={letter.position} size={letter.size}
            animate={[tween({opacity: 0, offset: [letter.from, 0]}, {opacity: 1, offset: [0, 0]},
                {delay: letter.delay, duration: 460, ease: "easeOut"}),
              tween({tint: "#8C8C99"}, {tint: "#FFFFFF"}, {delay: letter.lit, duration: 200, ease: "easeInOut"})]} />)}
        {/* The star ignites last. */}
        <Image name="Star" path={logo} region={[983, 84, 41, 46]} scaleMode="Stretch" opacity={0} pivot={[0.5, 0.5]}
          position={[1431, 464]} size={[41, 46]}
          animate={tween({opacity: 0, scale: 0.2}, {opacity: 1, scale: 1}, {delay: 1780, duration: 260, ease: "easeOut"})} />
      </Group>

      {/* The logo image itself, from the moment the parts have settled. */}
      <Image name="Logo" path={logo} scaleMode="Fit" pivot={[0.5, 0.5]}
        position={[448, 380]} size={[1024, 320]}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 2050, duration: 16, ease: "step"})}
        exit={tween({opacity: 1, scale: 1}, {opacity: 0, scale: 1.015}, {duration: 600, ease: "easeIn"})} />

      {/* Masks: a black quarter over each arm of the X slides out along its diagonal, so each
          stroke is drawn from the crossing outward as its beam passes, not faded in. */}
      <Group name="Masks" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 1000, duration: 16, ease: "step"})}>
          <ColorRect name="MaskTopLeft" position={[898, 428]} size={[77.5, 100]} color="#000000FF"
            style={{opacity: 0}} animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [-82, -102]},
              {delay: 500, duration: 190, ease: "easeOut"})} />
          <ColorRect name="MaskBottomRight" position={[973.5, 526]} size={[79.5, 124]} color="#000000FF"
            style={{opacity: 0}} animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [82, 126]},
              {delay: 500, duration: 190, ease: "easeOut"})} />
          <ColorRect name="MaskTopRight" position={[973.5, 428]} size={[79.5, 100]} color="#000000FF"
            style={{opacity: 0}} animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [82, -102]},
              {delay: 620, duration: 190, ease: "easeOut"})} />
          <ColorRect name="MaskBottomLeft" position={[898, 526]} size={[77.5, 124]} color="#000000FF"
            style={{opacity: 0}} animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 1, offset: [-82, 126]},
              {delay: 620, duration: 190, ease: "easeOut"})} />
      </Group>

      {/* The flare on the first strike, over the masks so their edges never cut it. */}
      <Group name="Flare" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 500, duration: 70, ease: "easeOut"})}>
        <Group name="FlareFade" fill animate={tween({opacity: 0.85}, {opacity: 0}, {delay: 570, duration: 520, ease: "easeOut"})}>
          <Image name="FlareLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
            position={[854.5, 407]} size={[240, 240]}
            animate={tween({scale: 0.5, tint: "#FFFFFF"}, {scale: 1.3, tint: "#C9B8FF"},
              {delay: 500, duration: 590, ease: "easeOut"})} />
        </Group>
      </Group>

      {/* The white beam enters from the left and reaches the crossing on the first strike. */}
      <Group name="BeamIn" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 480, duration: 160, ease: "easeOut"})}>
        <Image name="BeamInLight" path={light.beam} scaleMode="Stretch" pivot={[0, 0.5]} opacity={0}
          position={[0, 514]} size={[1004.5, 26]}
          animate={tween({opacity: 1, scale: [0, 1]}, {opacity: 1, scale: [1, 1]},
            {delay: 120, duration: 380, ease: "easeIn"})} />
      </Group>
      {/* At the crossing it splits: cyan along the first stroke, magenta along the second. */}
      <Group name="Beams" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 760, duration: 320, ease: "easeIn"})}>
        <Image name="BeamCyan" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
          position={[839.5, 514]} size={[270, 26]}
          animate={tween({opacity: 1, scale: [0, 1], rotation: 55.2, tint: "#42CAFF"},
            {opacity: 1, scale: [1, 1], rotation: 55.2, tint: "#42CAFF"},
            {delay: 500, duration: 190, ease: "easeOut"})} />
        <Image name="BeamMagenta" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
          position={[839.5, 514]} size={[270, 26]}
          animate={tween({opacity: 1, scale: [0, 1], rotation: 124.8, tint: "#FF83D9"},
            {opacity: 1, scale: [1, 1], rotation: 124.8, tint: "#FF83D9"},
            {delay: 620, duration: 190, ease: "easeOut"})} />
      </Group>

      {/* The light passing over the letters, and again, fainter, while the logo holds. */}
      <Group name="Sweep" position={[448, 380]} size={[1024, 320]} clipContent style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 2134, duration: 16, ease: "step"})}>
        <Image name="SweepLight" path={light.glow} scaleMode="Stretch" pivot={[0.5, 0.5]}
          position={[-110, -96]} size={[110, 512]}
          animate={tween({opacity: 0.2, offset: [0, 0], rotation: 14, tint: "#C9B8FF"},
            {opacity: 0.2, offset: [1244, 0], rotation: 14, tint: "#C9B8FF"},
            {delay: 2150, duration: 760, ease: "easeInOut"})} />
      </Group>

      {/* The star's glint and sparks. */}
      <Group name="Glint" fill animate={tween({opacity: 1}, {opacity: 0}, {delay: 1890, duration: 380, ease: "easeOut"})}>
        {[0, 90].map((angle) =>
          <Image name={`Glint${angle}`} path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]} opacity={0}
            position={[1386.5, 478]} size={[130, 18]}
            animate={tween({opacity: 1, scale: [0, 1], rotation: angle}, {opacity: 1, scale: [angle === 0 ? 1 : 0.6, 1], rotation: angle},
              {delay: 1780, duration: 120, ease: "easeOut"})} />)}
      </Group>
      <Group name="Sparks" fill style={{opacity: 0}}
        animate={tween({opacity: 0}, {opacity: 1}, {delay: 1804, duration: 16, ease: "step"})}>
        {sparks.map(([x, y], index) =>
          <Image name={`Spark${index + 1}`} path={light.mote} scaleMode="Stretch"
            position={[1446.5, 482]} size={[10, 10]}
            animate={tween({opacity: 1, offset: [0, 0]}, {opacity: 0, offset: [x, y]},
              {delay: 1820, duration: 700, ease: "easeOut"})} />)}
      </Group>

      {/* Dust in the light: each mote fades in, drifts up once, and is gone before the logo settles. */}
      {motes.map((mote, index) =>
        <Group name={`Mote${index + 1}`} fill style={{opacity: 0}}
          animate={tween({opacity: 0}, {opacity: 1}, {delay: mote.appear, duration: 500, ease: "easeOut"})}>
          <Image name="MoteLight" path={light.mote} scaleMode="Stretch" position={mote.position} size={[12, 12]}
            animate={tween({opacity: mote.opacity, offset: [0, 0]}, {opacity: 0, offset: mote.drift},
              {delay: mote.appear, duration: 2940 - mote.appear, ease: "easeIn"})} />
        </Group>)}

      {/* The ending: the logo disperses into its two colours while the light collapses to the crossing. */}
      {([["Cyan", "#42CAFF", -20], ["Magenta", "#FF83D9", 20]] as const).map(([name, tint, x]) =>
        <Group name={`Disperse${name}`} fill style={{opacity: 0}}
          exit={tween({opacity: 0}, {opacity: 1}, {duration: 120, ease: "easeOut"})}>
          <Image name={`Logo${name}`} path={logo} scaleMode="Fit"
            position={[448, 380]} size={[1024, 320]}
            exit={tween({opacity: 0.6, offset: [0, 0], tint}, {opacity: 0, offset: [x, 0], tint},
              {duration: 600, ease: "easeIn"})} />
        </Group>)}
      <Group name="BeamOut" fill style={{opacity: 0}} exit={tween({opacity: 0}, {opacity: 1}, {duration: 90, ease: "easeOut"})}>
        <Image name="BeamOutLight" path={light.beam} scaleMode="Stretch" pivot={[0.5, 0.5]}
          position={[744.1, 514]} size={[460.8, 26]}
          exit={tween({opacity: 0.5, scale: [1, 1]}, {opacity: 0, scale: [0, 1]}, {duration: 450, ease: "easeOut"})} />
      </Group>
    </Group>
  </Scene>
);
