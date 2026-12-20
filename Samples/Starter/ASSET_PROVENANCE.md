# Starter asset provenance

## Font

`Content/Fonts/NotoSansTC-Bold.ttf` is Noto Sans Traditional Chinese Bold from the repository's `Resources/Fonts` inventory, under SIL Open Font License 1.1. Its SHA-256 is `ed4ae6ed781e34d0beee896e9be5d835a938ac7adabbcc1b6b6904290006f372`. Keep `Content/Fonts/OFL-1.1.txt` with distributions. Upstream: https://github.com/notofonts

## PrismatiX logo

`Content/UI/PrismatiX/PrismatiXEngine_Logo.png`, shown on black by the
startup screen `Content/UI/Splash.tsx`, is the PrismatiX Engine logo from the
repository's `Resources/Branding` (SHA-256
`4502d5660798694cc99e6306ed2625aa0f4ceca651a38f163a091236dbde0214`).
`Content/UI/PrismatiX/NOTICE.md` (kept by `create --empty`) says how it may be
used.
`Content/UI/PrismatiX/x-stroke-1.png` and `x-stroke-2.png` are the logo's X
cut into its two strokes for the startup screen, generated from the logo by
the engine's `scripts/generate-splash-strokes.mjs`.

`Content/UI/PrismatiX/logo.wav`, the chime the startup screen plays with the
logo, is the repository's `Resources/Branding/logo.wav` (SHA-256
`a62f408c5913249f0bcf1be2cbfbe3f054bc928b873067f0ca4ee491035ba05d`), an
original sound synthesized by `scripts/generate-logo-chime.mjs` and released
under CC0-1.0: use, change and ship it in any game.

## Starter background provenance

`street.jpg` (in a new project: `Assets/Backgrounds/street.jpg`, written in a
Story as `[bg street]`) is the background PrismatiX Studio puts in every new
project: a sunny city street with a large tree, a 1920x1080 JPEG without
metadata (SHA-256
`4c134ca7dda9cd5b2e386cf3e0574f9ba648aa21dece660cd78c65688ce90116`).

An original image by the project owner (Owen Liu), made with AI image
generation and released under CC0-1.0: use, change and ship it in any game.

## Starter character provenance

The two characters PrismatiX Studio puts in every new project, each a
full-body portrait (832x1472 RGBA PNG, transparent background, no metadata):

- `shirone.png`: in a new project `Assets/Characters/shirone/normal.png`, the
  `normal` expression of the character `shirone` (白音 / Shirone). SHA-256
  `7fdf790ad270134cc32bf6be23cf06117f01f2076636d06c0eb79e42f27b77d7`.
- `koharu.png`: in a new project `Assets/Characters/koharu/normal.png`, the
  `normal` expression of the character `koharu` (小春 / Koharu). SHA-256
  `3b8c6b014f3304fcf40220eb3ab78af965f66608d5414f91956912be07644655`.

Each is an original image by the project owner (Owen Liu), made with AI image
generation and released under CC0-1.0: use, change and ship it in any game.
