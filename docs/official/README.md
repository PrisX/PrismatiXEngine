# Official extension packs

Packs the PrismatiX project makes and keeps, published as `prisx/<name>` on
the official registry (`https://illyasviel.dev`). Install one with
`prismatix extension add prisx/<name>`, or in PrismatiX Studio from
Extensions > Explore; both use the same registry, lock and consent as any
shared extension ([Sharing extensions](../extensions-sharing.md)).

| Pack | What it adds |
|---|---|
| [Map select](map-select.md) (`prisx/map-select`) | a choice shown as places on a picture map |
| [TIPS and character profiles](tips.md) (`prisx/tips`) | a glossary and profile pages the Story unlocks for the player |
| [Phone messages](phone.md) (`prisx/phone`) | a chat app on the player's phone, written as ordinary Story lines |
| [PSD sprite import](psd-sprites.md) (`prismatix import psd`, a tool, not a pack) | a layered character PSD as the character's outfits and faces |

Their sources are in `extensions/official/<name>/` of the engine repository,
each with a `sample/` (a scene, its files, the `prismatix.json` settings its
guide asks for, and journeys). Their screens are designed at 1920 × 1080
and scaled to the game's resolution when it is built.
`node scripts/official-extensions.mjs` packs every one, installs it into a
new Starter project with its sample and validates it (the repository's
tests do this); with `--player <PrismatiXPlayerQA> --packager <PrismatiXPackager>`
it also plays the sample's journeys and keeps their screenshots. The maintainers publish the packed files
with `prismatix extension publish` (the registry token is theirs); the
output's `entries/` folder also suits a static index made with
`scripts/extension-index.mjs`.
