# PSD sprite import (`prismatix import psd`)

An artist's layered Photoshop file becomes the character's portraits
without slicing it by hand:

```sh
prismatix import psd Art/yuki.psd --character yuki --name 由紀
```

It writes each picture the portraits need to
`Assets/Characters/yuki/layers/` (PNG, cropped to what it shows), one
`.pxportrait` per combination of the PSD's outfits and faces
(`Assets/Characters/yuki/school_smile.pxportrait`), and
`Characters/yuki.pxcharacter` with those as its expressions, registered in
`prismatix.json`. The PSD's own state (the options whose eyes are on) is the
default expression. Run it again after the artist changes the PSD: it
rewrites the pictures and portraits and keeps the rest of the character
file (its name colour, voice, other expressions). `--folder` puts the
pictures elsewhere; `--json` prints the summary as JSON.

How the PSD is read (the conventions many Japanese sprite PSDs follow):

| In the PSD | Becomes |
|---|---|
| a group named `*name` | a set: one of its children shows at a time; each child (a layer or a group) is an option with the child's name |
| the set `*face` (or `*expression`, `*表情`, `*顔`, `*表情差分`, `*脸`, `*臉`) | the faces: `expression` layers, so `[face yuki smile]` changes only the face |
| any other set (`*outfit`, `*pose`, `*arms`) | part of the body; every option of every set is combined with every face |
| a layer or group outside sets | always part of the body when its eye is on (hidden ones are left out); `!name` is kept even when hidden |
| `#name` | left out (notes, sketches, guides) |
| groups `blink` (`目パチ`, `まばたき`, `眨眼`) and `mouth` (`口パク`, `嘴型`) inside a face | that face's blink frames (half-closed to closed, bottom up) and lip-sync frames (ajar to open) |

Inside an option, the visible layers are drawn into one picture with their
opacity and clipping masks. A blend mode other than normal is drawn as
normal and named in a warning. The document must be a layered RGB PSD with
8 or 16 bits per channel (not PSB, CMYK or 32-bit); an outfit × face
combination count above 512 is refused.

For a PSD with
`hair back`, `body`, `*outfit` (`school`, `casual`), `*face` (`normal` with
`blink` and `mouth` groups, `smile`, `surprised`) and `hair front`, the
character gets the six expressions `school_normal` … `casual_surprised`:

```pxstory
[show yuki school_normal center scale=0.82]
@由紀 早安。
[face yuki smile]
@由紀 放學後要不要一起去哪裡走走？
[show yuki casual_smile]
```

## Worked example

The official sample (`extensions/official/psd-sprites/sample/`) is
`Art/yuki.psd`, laid out like this (bottom to top):

```
hair back
body
*outfit        school (shown), casual
*face          normal (shown: eyes, mouth, cheeks, blink: half/closed, mouth: ajar/open),
               smile, surprised
hair front
#sketch        (hidden, left out)
```

```sh
prismatix import psd Art/yuki.psd --character yuki --name 由紀
```

```
Imported yuki: 6 portraits from 12 pictures in Assets/Characters/yuki.
  outfit: casual, school
  faces: surprised, smile, normal
Default: school_normal. Show one with [show yuki school_normal], change only the face with [face yuki <face>].
```

Its scene and journey (the right portrait at each line, after rollback
and after loading a save) are in the sample folder; the repository's tests
import the PSD into a new project and validate it.

## For tools

The reader is the engine's own, with no third-party code:
`readPsd(bytes)` returns the layer tree (names, visibility, opacity,
clipping, bounds, RGBA) and `psdToPortraits(psd, {folder})` the pictures
and portraits, both in `@prisx/prismatix-authoring-sdk`; `encodePng` writes
a picture.
