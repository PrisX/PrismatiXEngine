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
each with a `sample/` (a scene, its files and journeys). Their screens are designed at 1920 × 1080
and scaled to the game's resolution when it is built.
`node scripts/official-extensions.mjs` packs every one, installs it into a
new Starter project with its sample and validates it (the repository's
tests do this); with `--player <PrismatiXPlayerQA> --packager <PrismatiXPackager>`
it also plays the sample's journeys and keeps their screenshots (CI does
this on Windows for every push). The maintainers publish the packed files
with `prismatix extension publish` (the registry token is theirs); the
output's `entries/` folder also suits a static index made with
`scripts/extension-index.mjs`.

## Moving them to a repository of their own

The packs use only what a game's author has: `@prisx/prismatix-runtime`
for their scripts and `@prisx/prismatix-authoring-sdk` for their screens,
by the entry points those packages export, and their own files.
`scripts/official-extensions.mjs` checks this first and fails on an import
of anything else, or on a path that leaves the pack; it then copies each
pack out of the tree before packing it. What still ties them to this
repository:

- The check itself runs here, on this checkout's CLI and its Starter
  (`packages/cli/dist/src/starter.js`, not a public entry point). Outside,
  it becomes `prismatix create --empty` and `prismatix extension pack`,
  `add`, `validate`, `build` and `test` from the published CLI, which needs
  the 0.1.0 packages on npm.
- `pnpm run official:check` (in `pnpm run test`), the Windows CI step that
  plays the journeys, and `release.yml`, which packs them for
  `scripts/assemble-release.mjs --official` (a release refuses to be
  assembled without them unless `--allow-partial`).
- The Studio's `scripts/bundle-engine.mjs --official` reads
  `extensions/official/<name>/` and `docs/official/<name>.md` from an
  engine checkout.
- The guides (`docs/official/`) and each `pxext.json`'s `homepage` and
  `repository` point into this repository.
- `psd-sprites` is not a pack but the CLI's `import psd`: its sample PSD is
  read by `packages/authoring-sdk/test/psd.test.ts` and
  `packages/cli/test/import-psd.test.ts` and stays with the engine.
- The engine keeps its own small examples: the six `extension create
  --template` kinds (command, screen, HUD slot, effect, text tag, native;
  each validated, packed and played in the QA Player by ctest
  `PrismatiX.Player.ExtensionTemplates`) and the test fixtures under
  `PrismatiXEngine/Tests/Fixtures`.

