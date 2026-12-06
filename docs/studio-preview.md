# Studio Preview (WASM)

PrismatiX Studio shows what the engine draws, not a re-implementation: its Story
stage, its Live preview panel and its Screens editor run the engine's own
RuntimeCore compiled to WebAssembly, the **WASM Preview** (`PrismatiXPreviewWasm`:
its exports in `Applications/PreviewWasmMain.cpp`, the preview session in
`Applications/PreviewWasm/`). It is a Studio-only target: it cannot be
packed as a shipping Player (that is the Web Player, see [web-export.md](web-export.md)),
and it leaves out what a browser cannot do the native way (video, platform speech,
native extensions, saves; the protocol reports them as unsupported).

## Build it

You need the Emscripten SDK (active in the shell, `emsdk_env`), CMake 3.21+ and Ninja.

```bash
pnpm run build:wasm-preview
```

This configures `out/build/wasm-preview` once with the `wasm-preview` preset,
builds the target and checks the module in Node (`scripts/test-wasm-preview.mjs`:
the protocol, Unicode parity and the memory surface). The output, in
`out/build/wasm-preview/PrismatiXEngine/`, is

| File | What it is |
| --- | --- |
| `prismatix-preview.mjs` | ES module factory `createPrismatiXPreview` |
| `prismatix-preview.wasm` | RuntimeCore, QuickJS, SDL 3 and the default font |
| `prismatix-preview.wasm.map` | source map of the Release build |
| `preview-contract.json` | protocol and schema revision, engine version and commit, surfaces |

`-- --package <folder>` also copies those files to a folder, for example for
`scripts/bundle-engine.mjs --preview <folder>` in the Studio, which ships them
inside an installer next to the CLI of the same version.

By hand, the same build is:

```bash
emcmake cmake --preset wasm-preview
cmake --build out/build/wasm-preview --target PrismatiXPreviewWasm
node scripts/test-wasm-preview.mjs out/build/wasm-preview/PrismatiXEngine/prismatix-preview.mjs
```

Configure with `-DBUILD_TESTING=ON` to have CTest run that check too
(`ctest --test-dir out/build/wasm-preview -L wasm`). The protocol and session rules
are also covered natively, without Emscripten, in a desktop build:

```bash
ctest --test-dir out/build/x64-release -L preview
```

(`PrismatiX.Preview.WasmProtocol`, `PrismatiX.SDK.PreviewSessionContract`,
`PrismatiX.Preview.WasmEntrypointNativeCompile` and the performance,
localization and progression contracts).

On Windows, Emscripten builds its system libraries from its own source folder
into its cache with relative paths, so the cache (`EM_CACHE`) must be on the
same drive as the Emscripten SDK.

## How the Studio uses it

The Studio finds the module of the project's engine: `PRISMATIX_PREVIEW_DIR`,
then the engine checkout its CLI comes from (the build output above, then
`out/package/wasm-preview`), then the engine bundled with the Studio. It uses one
only if `preview-contract.json` has the protocol it speaks, the `memory` surface
and the same `engineVersion` as the project's `@prisx/prismatix-cli`; otherwise it says
which and keeps its own sketch.

It compiles the game with `prismatix build --artifact-only`, writes the compiled
files under `/project` in the module's file system, and drives it through the
Preview protocol (`Engine/Preview/PreviewProtocol.h`):

1. `px_preview_create({"surface": "memory", width, height, logicalWidth, logicalHeight})`.
   The **memory surface** uses SDL's dummy video and audio drivers and its
   software renderer, so the module touches no DOM and runs in a Web Worker.
   Each `px_preview_tick` then leaves the frame in memory: `px_preview_frame`
   returns `{serial, width, height, RGBA pixels address}` as four 32-bit words.
   The default `"canvas"` surface draws into a page canvas with WebGL instead.
2. `px_preview_apply` with an `apply` envelope whose `runtimeIr` is the compiled
   Runtime IR (its `committedRevision` must be 1 or more and match the envelope).
   Like the native Preview and the Player, the apply also reads the compiled
   project's resolution, its authored UI routes (`uiEntryPoints`) and its default
   locale's strings and font chain. With `uiScene`, it shows that screen instead.
3. `px_preview_control` with `seekStory` (`operation`, `branchPath`), `play`,
   `continue`, `advance`, `selectChoice`, `input` (`pointerClick` in logical
   coordinates; the pointer hovers for one frame before it presses, as a mouse
   does) and the rest of the commands in `PreviewWasm/WasmPreviewControl.cpp`.
   A `branchPath` lists the option chosen at each choice; `-1` stands for a
   timed choice (`[choice duration=...]`) that ran out, which checkpoints
   record the same way. `selectChoice` refuses a greyed-out option
   (`PXPREVIEW1005`).
4. `px_preview_drain_events` after each call: `state`, `runtimeFocus`,
   `diagnostics`, `output`, `debug`, `crashed`.

Pass large envelopes (a big game's Runtime IR) through the heap (`_malloc`, then
the pointer): `cwrap`'s `"string"` copies its argument onto the 1 MiB wasm stack.
Better, write the Runtime IR file's bytes straight into the module with
`px_preview_stage_runtime_ir(handle, byteLength)` (it returns where) and leave
`runtimeIr` out of the next apply or patch envelope's payload: the module then
holds one copy instead of three (the envelope, the JSON parser's buffer and
the request), and wasm memory, which never shrinks, stays smaller. Stage the
compiled `Runtime/main.pxir` as it is: its binary form (format revision 2,
[shipping.md](shipping.md#runtime-ir-format)) is several times smaller than
JSON and parses faster; JSON text (revision 1) is still accepted. The
envelope's own `runtimeIr` field stays JSON text.
