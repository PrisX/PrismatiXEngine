<p align="center">
  <img src="https://cdn.owen0924.com/images/PrismatiXEngine_Logo.png" alt="PrismatiXEngine Logo">
</p>

<h1 align="center">PrismatiXEngine</h1>

<p align="center">
  <strong>A visual novel engine: a native C++ Player, a TypeScript authoring toolchain, and sandboxed JavaScript extensions.</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue.svg?style=flat-square&logo=c%2B%2B" alt="C++20">
  <img src="https://img.shields.io/badge/JavaScript-QuickJS--NG-f7df1e.svg?style=flat-square&logo=javascript" alt="QuickJS-NG">
  <img src="https://img.shields.io/badge/Render-SDL3-green.svg?style=flat-square&logo=sdl" alt="SDL3">
  <img src="https://img.shields.io/badge/License-MIT-lightgrey.svg?style=flat-square" alt="MIT License">
</p>

You write the story in `.pxstory` scripts and the screens in TSX. The CLI checks
the whole project, compiles it to Runtime IR, and packs it with the native Player
into a game you can ship. Saves stay loadable across releases because every
executable line has a stable ID.

## From a new project to a release

```bash
pnpm add -g @prisx/prismatix-cli                    # needs Node.js 22.15+ and pnpm (corepack enable pnpm)
prismatix create                              # asks for title, folder, template, resolution...
prismatix create my-game --template adv       # or non-interactive: editable HUD, save/load, settings and backlog
prismatix dev my-game                         # live Preview; --at chapter2:120 starts at a line or label
prismatix add character hero --from art/hero --project my-game
prismatix add scene chapter2 --project my-game
prismatix validate my-game
prismatix release my-game                     # validate, build, pack and verify in one step
```

Each command explains itself with `prismatix <command> --help` (or `prismatix help <command>`);
`prismatix --help` lists them by task, and the [command line reference](docs/cli.md) has every
option. Which one makes what:

| Command | Produces |
| --- | --- |
| `dev` | A Preview window that reloads on save; nothing to ship |
| `run --dev` (or `play --dev`) | The real Player from `.prismatix/run`, fast, for this computer only |
| `build` | A game folder in `dist/<id>` (`--artifact-only`: just the compiled game) |
| `pack` | Packages for other desktop platforms, Android or the web |
| `release` | validate + build + pack + verify, recording the release: what you ship |

Others you will use:

| Command | What it does |
| --- | --- |
| `doctor [project]` | Checks Node, the native runtime, disk space, path lengths and the project; `--json` for bug reports |
| `completion <bash|zsh|fish|powershell>` | Prints a shell completion script |
| `eject ui <route>` | Copies a built-in screen (title, hud, save, settings...) into the project as TSX |
| `import artemis <extracted> [project]` | Converts an Artemis game; game-specific tables go in `artemis-import.json` |
| `pack --target android` | Builds an APK and AAB with the Android Player (experimental, see the shipping guide) |
| `pack --target ios` | Builds an iOS app and `.ipa` with the iOS Player on a Mac (experimental) |
| `pack --target web [--web-renderer webgl2\|webgpu]` | Exports the full WASM Player (experimental), chunked content, MP4 movies and browser persistence |
| `ids --sync` | Reviews save identities after adding or removing Story lines |
| `create-overlay` | Single-file updates and optional packs for a shipped game |
| `test` | Runs `tests/journeys/*.ts` against a QA pack (see below) |

Where games run:

| Platform | Status |
| --- | --- |
| Windows x64, Linux x64 (glibc), macOS Intel and Apple silicon | Supported; built, tested and clean-install accepted for every release |
| Windows on Arm (arm64), Linux arm64 (glibc) | Built, tested and accepted natively on GitHub's Arm64 runners (after 0.1.0) |
| Web (WebGL2, WebGPU) | Experimental ([Web export](docs/web-export.md)) |
| Android | Experimental |
| iOS | Experimental: built and booted in the iOS Simulator by CI; not run on devices |
| musl Linux, consoles | Not supported |

`pack` signs games with your certificates when `distribution.signing` says how
(Windows Authenticode from any computer, macOS Developer ID and notarization
on a Mac); see [Signing your game](docs/shipping.md#signing-your-game).

`pnpm dlx @prisx/prismatix-cli create my-game` works without a global install. npm
also works (`npm install -g @prisx/prismatix-cli`, `prismatix create --package-manager npm`).
The [draft notes for the first release](docs/releases/0.1.0.md) list the verified platforms and
known limitations, and the [delivery contract](docs/releases/delivery-contract.md)
the supported targets.

## Story at a glance

```pxstory
*top
[var player=Alex type=string]
[bg room_day]
[show hero smile left]
@hero Good morning.
[input var=player prompt="Your name?"]
@hero Nice to meet you, {player}.

[choice]
- Go outside -> outside
- Stay in -> stay
[endchoice]
```

Shared macros, `[if]`/`[elseif]`, conditional and block choices, inline
`[w]`/`[speed]`, `[face]`, `[credits]` and the rest are in the
[Story reference](docs/story-reference.md). The VS Code extension in
`packages/vscode-pxstory` gives live errors, completion and go-to-definition.

## Screens at a glance

```tsx
<TextureButton name="Save" skin="ui/save" action={actions.screen.save} />
<Slider name="TextSpeed" option="mspeed" />
<Toggle name="Fullscreen" on="ui/fs-on" off="ui/fs-off" checked="settings.fullscreen"
  action={actions.setting.toggleFullscreen} />
<ItemsPlaced name="ChoiceList" items={{path: "dialogue.choices", key: "key", placement: "rect"}}
  choiceLayout={{area: [0, 497, 1920, 86], pitch: 60}} />
```

The `actions.*` builders are typed against the Player's action table, so a
misspelled action or a wrong argument fails `validate`. Screen states that depend
on what the player has cleared are rules in `prismatix.json`
(`player.profileUiData`), not code. `distribution.transcode` stores PNG as WebP
and Ogg as Opus in builds, which can make a game's media several times smaller.

## Guides

- [Getting started](docs/getting-started.md): install, create a project, edit
  it while it plays, build a game to share.
- [Story reference](docs/story-reference.md): Story scripts, text, characters,
  sound, variables, scenes, importing drafts, layered portraits and motion.
- [Translation and voice](docs/localization.md): translate by line ID through
  CSV or XLIFF with checks on import, translation status, voice scripts and
  recording checks, pseudo-localisation.
- [UI reference](docs/ui-reference.md): TSX screens, Player actions and data,
  settings, save management, input, custom effects.
- [UI animation and behaviour](docs/ui-animation.md): animate screens opening
  and leaving, hover and press states, steps on clicks, state machines.
- [Shipping reference](docs/shipping.md): distributions and releases, saves
  across versions, patches and overlays, user data, play tests, importers,
  Android.
- [Extensions](docs/extensions.md): start here to add commands, screens,
  text effects or native services: what each layer can do, by intent.
- [Sharing extensions](docs/extensions-sharing.md): pack an extension as a
  `.pxext`, publish it to a registry or a static index, install, update and
  verify shared extensions; the registry HTTP API and the security model.
- [Studio extensions](docs/studio-extensions.md): give an extension a
  Studio side (asset types, inspectors, parameter choices) that PrismatiX
  Studio loads in a sandbox and games never include.
- [Publishing your game](docs/publishing.md): the web version for itch.io,
  GitHub Pages or any static host, and how to upload it.
- [Web export](docs/web-export.md): export a game with the WebGL2 or WebGPU
  renderer (both experimental), preview it locally, deploy offline-capable
  browser versions and build the WASM Player.

## Building the engine

Only needed to change the engine itself. You need a C++20 compiler (MSVC, Clang
or GCC), CMake 3.21+, Ninja, Node.js 24, and vcpkg (Windows) or Homebrew (macOS)
for SDL3, FFmpeg and the other libraries in `vcpkg.json`. The JavaScript
workspace uses pnpm at the version `package.json` pins; `corepack enable pnpm`
provides it.

```bash
pnpm install
cmake --preset x64-release             # macos-debug on macOS, android-arm64 for Android
cmake --build --preset x64-release
ctest --test-dir out/build/x64-release -C Release
pnpm test
```

Every test without a `gpu`, `graphics` or `video` label runs headless: SDL's
dummy video and audio drivers, the software renderer and no SDL_GPU device,
for the test and every PreviewHost or Player it starts, so no window opens.
`ctest -LE "gpu|graphics|video"` is the set that needs no GPU; configure with
`-DPRISMATIX_TEST_HEADLESS=OFF` to run everything on the real video driver.

On Windows, build from a Visual Studio developer shell with `VCPKG_ROOT` set.
With a non-English MSVC, set `VSLANG=1033` so Ninja records header dependencies;
`ninja -C out/build/<preset> -t deps` shows what was recorded.

### Faster local builds

The CMake build is set up to stay fast; each of these options can be turned off
and none of them changes what the code does.

| Option | Default | What it does |
| --- | --- | --- |
| `PRISMATIX_PRECOMPILED_HEADERS` | `AUTO` | Precompiles the standard library, nlohmann/json, spdlog and SDL3 headers (`cmake/pch/PrismatiXPch.h`) once for the libraries and once for the tests. `AUTO` is on, except with a compiler launcher (`CMAKE_CXX_COMPILER_LAUNCHER=ccache` or `sccache`, as CI uses: they cannot cache compiles that use a precompiled header, so CI keeps the cache and skips the header), and on Emscripten, Android and iOS. `ON` forces it. |
| `PRISMATIX_FAST_LINK` | `ON` | Links with `lld-link` on Windows (CMake 3.29+, found next to Visual Studio's LLVM tools, in `Program Files\LLVM\bin` or on `PATH`; or set `PRISMATIX_LLD_LINK`), with mold or lld on Linux (a trial link must succeed), and otherwise with `/DEBUG:FASTLINK` in Debug and RelWithDebInfo builds. Shipping builds pass `OFF`, so their binaries and PDBs come from the toolchain's own linker. |
| `PRISMATIX_UNITY_BUILD` | `AUTO` | Compiles the Runtime, SDK and Player libraries in unity batches of `PRISMATIX_UNITY_BATCH_SIZE` (8) source files, so each batch parses the headers its files share once. `AUTO` is on with MSVC (local and CI builds) and off with the other compilers; `ON` turns it on anywhere. A clean Windows build takes about a third less compile time; an edit to one source recompiles its batch, a few seconds. Release builds pass `OFF`. |

A source that cannot share a batch (it defines macros another file uses, as
`Engine/Native/NativePluginHost.cpp` does with the native extension ABI) is
marked `SKIP_UNITY_BUILD_INCLUSION` in `PrismatiXEngine/CMakeLists.txt`.

The roughly 40 test programs link into a few executables
(`PrismatiXUnitTests`, `PrismatiXContractTests`, `PrismatiXSdkContractTests`,
`PrismatiXPreviewContractTests`, `PrismatiXIntegrationTests`,
`PrismatiXPackagerTests`) instead of one each. Every CTest entry keeps its name,
labels and timeout and still runs one test in its own process:
`PrismatiXIntegrationTests SaveLoad` runs the `PrismatiX.Integration.Runtime.SaveLoad`
test, and `PrismatiXIntegrationTests --list` prints a suite's tests. To add a
test, add the source with `prismatix_suite_add_test` in
`PrismatiXEngine/CMakeLists.txt`; it keeps its own `main`. A test that needs its
own executable (a tool with its own command line, a crash test) uses
`prismatix_add_simple_test`.

The build makes two Players. Games ship `PrismatiXPlayer`; `PrismatiXPlayerQA`
adds a local IPC server for automated QA and must never be released (a test
checks that the shipped Player contains none of it). Pack a QA build with
`--player <build>/PrismatiXPlayerQA.exe` and drive it with journey scripts:

```ts
// tests/journeys/choice.ts, run with `prismatix test`
export default async (px) => {
  await px.click("Start");
  await px.jump("chapter1:crossroads");
  await px.choose(0);
  await px.screenshot("after-choice.png");
};
```

### C++ source layout

New and edited C++ follows `.clang-format` (120 columns); format the lines you
change (`git clang-format`) rather than whole files. `node
scripts/check-source-layout.mjs` (also the `PrismatiX.Architecture.SourceLayout`
test and a CI step) fails on a line over 160 characters, not counting the text
of raw string literals, and on a file over 1,500 lines unless
`scripts/source-layout-allowlist.json` lists it; an entry there may only
shrink. `.clang-tidy` is a small bugprone and performance profile for the files
you touch (it needs a compile database: configure a build directory with
`-DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DPRISMATIX_UNITY_BUILD=OFF
-DPRISMATIX_PRECOMPILED_HEADERS=OFF`).

```text
PrismatiXEngine/
├── PrismatiXEngine/   Player, Preview and Packager (Applications/), engine (Engine/), tests (Tests/)
├── Contracts/         JSON Schemas for every document the toolchain writes
├── packages/          authoring-sdk, cli, vscode-pxstory
├── runtime-sdk/       TypeScript types for runtime extensions
├── Samples/Starter/   The project PrismatiX Studio creates by default
└── docs/              Guides, examples and the release contract
```

## License

PrismatiXEngine is licensed under the [MIT License](LICENSE). Release packages
carry the [third-party notices](THIRD_PARTY_NOTICES.md) and
[asset provenance](ASSET_PROVENANCE.json).
The PrismatiX names and logo are outside these licences; see
[TRADEMARKS.md](TRADEMARKS.md) for what you may do with them (games may show
the unmodified logo or "Made with PrismatiX", commercial ones included).
