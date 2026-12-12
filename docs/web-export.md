# Web export (experimental)

`prismatix pack --target web` turns a game into a static website that runs the
C++ Player in the browser through WebAssembly. The Web Player shares Runtime IR,
TSX screens, QuickJS extensions, progression, encrypted PDX archives, save
migrations, galleries and replay with the native Player. Browser file, video,
rendering, persistence and accessibility adapters belong to the separate
`PRISMATIX_WEB_PLAYER` composition; Windows, Linux, macOS and Android keep
their own implementations and their own SDL (3.4.10). Studio's `wasm-preview`
is a separate target and cannot be selected as a shipping Player
([studio-preview.md](studio-preview.md)).

Web export is **experimental** in 0.1.0, with either renderer. Test the export
in the browsers you intend to support before you publish it.

## Export a game

The Web Player (both renderers) is its own npm package, `@prisx/prismatix-web-player`,
which `@prisx/prismatix-cli` does not install: only projects that export for the web
need its 21 MB. Add it to the project once, at exactly the version of the
project's `@prisx/prismatix-cli` (0.1.0 here), the same way the project pins its
other `@prisx` packages:

```bash
pnpm add -D @prisx/prismatix-web-player@0.1.0
# npm projects: npm install -D --save-exact @prisx/prismatix-web-player@0.1.0
# or let the CLI pick the project's package manager and version:
pnpm exec prismatix add web-player
```

`add web-player` takes the package from the first of these that has it:

1. `--from <tarball or folder>`, else a `prisx-prismatix-web-player-<version>.tgz`
   beside the tarballs the project's `package.json` already references
   (a project PrismatiX Studio created points at the ones it ships);
2. the npm registry the project's package manager installs it from
   (`PRISMATIX_NPM_REGISTRY`, else npm's `@prisx:registry` or `registry`
   setting from the environment, the project's `.npmrc` or your own);
3. the GitHub Release `v<version>` of PrisX/PrismatiXEngine: the tarball is
   checked against that release's `SHA256SUMS` before anything installs, and
   kept in the project's `vendor/prismatix/` so the project installs on another
   computer too. `PRISMATIX_RELEASE_BASE` replaces the download address (a URL
   or a folder laid out as `<base>/v<version>/<file>`), for a mirror.

When none has it, the message lists what each answered and how to finish by
hand. Commit `package.json` and the lockfile with it (and `vendor/prismatix/`
when the Web Player came from there). Then export:

```bash
pnpm exec prismatix pack --target web                        # WebGL2, into dist/web
pnpm exec prismatix pack --target web --web-renderer webgpu --output dist/web-webgpu
```

Without the package, `pack --target web` stops before packing anything and
prints the install command for that project (diagnostic `PXCLI1262`). A Web
Player of another version is reported, not used; upgrade it together with
`@prisx/prismatix-cli`. `prismatix add web-player --check` only reports what an
export would use. PrismatiX Studio's Web card offers the same install with one
click.

To put it online, `prismatix publish web` builds the same folder, checks it
for hosting (size, itch.io's limits, the notices it must carry) and zips it
for upload, and `publish itch` uploads it with butler: see
[Publishing your game](publishing.md). `prismatix publish web --from dist/web
--serve` serves the folder on `http://127.0.0.1:8080/` with the headers its
`_headers` file asks for, as Cloudflare Pages does (`--no-headers`: as GitHub
Pages and itch.io serve it). Press Play to enable audio.

| Option | Meaning |
| --- | --- |
| `--web-renderer webgl2` (default) | SDL's WebGL 2 renderer plus the WebGL 2 effects layer. Runs wherever WebGL 2 does. |
| `--web-renderer webgpu` | SDL's GPU renderer on WebGPU: the same drawing and effects path as the desktop Player. Needs a WebGPU browser; see [WebGPU status](#webgpu-status). |
| `--web-player <dir>` | Use another Web Player package (for example one you built) instead of the project's `@prisx/prismatix-web-player`. It must have the CLI's version. |
| `--web-package <distribution>` | Reuse an existing packaged game instead of packing first. |
| `--ffmpeg <executable>` | The encoder for movie renditions (default `ffmpeg` on `PATH`). |

An export contains only the chosen renderer. To offer both, export twice into
two folders and link the WebGL2 build for browsers without WebGPU; each
WebGPU export tells a browser without WebGPU to use another browser.

Without `--web-package`, the normal Packager first produces a temporary native
distribution; the Web exporter then uses that exact manifest and archive
format. Normal `--artifact`, encryption, sharding and compression options apply
to this first step. The distribution and original media are read-only. The
exporter creates an owned output directory and publishes it atomically; it
refuses to replace arbitrary directories or overlap protected inputs. Generated
game data belongs outside Git; keep project sources and release lineage in
version control.

Movies need FFmpeg with libx264/AAC on the exporting machine. Custom effects
(node, stage and transition shaders) are converted from their SPIR-V at export
time with SPIRV-Cross and Naga 27.0.0: put `spirv-cross` and `naga` on `PATH`,
or point `PRISMATIX_SPIRV_CROSS` and `PRISMATIX_NAGA` at them. The
`@prisx/prismatix-web-player` package does not carry these host tools (they are per-platform executables); a
Web Player you build yourself includes them in `tools/`. Games without custom
effects need neither.

## Renderers

Both renderers run the same Player, saves, input, audio, accessibility and
offline support. They differ only in how a frame reaches the canvas.

| | WebGL2 | WebGPU |
| --- | --- | --- |
| Status | Experimental | Experimental |
| SDL | 3.4.10, the engine's pin | SDL's own WebGPU backend ([libsdl-org/SDL#16020](https://github.com/libsdl-org/SDL/pull/16020), merged), from one commit of SDL main |
| Drawing | SDL's WebGL 2 renderer | SDL's GPU renderer on one WebGPU device, shared with the compositor |
| Built-in and custom effects | WebGL 2 versions of the same shaders (`effects.mjs`) | The desktop `Compositor2D` path on SDL_GPU, with WGSL shaders |
| Movies | Decoded by the browser, uploaded as a WebGL texture | Decoded by the browser, copied through the CPU (about half the frame rate) |
| Browsers | Any current browser with WebGL 2 | Only browsers with WebGPU; only Chrome and Edge were tested |
| Download (wasm, brotli) | about 3.7 MB | about 50 KB more |

Effects on the WebGL2 renderer always run on WebGL 2. An older default used
WebGPU for effects whenever the browser had it, which copied every effect pass
between the WebGL canvas and WebGPU; on an effect-heavy scene that cost about
42 ms per frame against 3.8 ms on WebGL 2. That path remains only for
diagnosis, with `?webgpu-effects` in the page address.

### WebGPU status

- **SDL's WebGPU backend is new and not yet in a release.** It was merged
  into SDL main on 2026-11-28 (libsdl-org/SDL#16020, then the fixes #16850,
  #16853, #16905, #16918, #16920 and #16925). The WebGPU renderer is built
  from SDL main at commit `e6c2806289a970d8a57dd5563dd7a630c981850b`
  (2026-12-08, the merge of #16925; SDL calls it 3.5.0), fetched with git
  like the WebGL2 renderer's SDL 3.4.10, with Dawn's emdawnwebgpu bindings
  `v20260423.175430` (the version Emscripten 6.0.5 pins; the build refuses
  another). SDL marks the backend experimental. It needs Asyncify, which
  both Web Players link. The two renderers move to one SDL pin once a
  release contains the backend (SDL_gpu.h names 3.6.0). Nothing outside the
  WebGPU Web Player uses this SDL.
- **Browsers.** A browser without WebGPU cannot run a WebGPU export; export
  the WebGL2 renderer for those. Only Chrome and Edge on Windows were tested
  (with a hardware GPU). Firefox, Safari and mobile browsers are untested.
- **Video** plays at roughly half to two thirds of the WebGL2 frame rate: the
  backend exposes no WebGPU texture to upload a decoded frame into, so each
  frame is copied through a 2D canvas and `SDL_UpdateTexture` (about 19 ms per
  1080p frame). A 1080p30 clip on a 75 Hz display ran at 44 to 53 fps, against
  75 fps on WebGL2.
- **Size.** The WebGPU runtime is about 256 KB larger as raw wasm (+1.5%) and
  about 50 KB larger with brotli.
- **Suspension.** Both renderers suspend the C++ stack with Asyncify (frame
  waits, remote reads; on WebGPU also adapter/device requests, fences and
  swapchain acquires). JSPI was measured in a prototype: it works with wasm
  exceptions and wasm setjmp/longjmp and makes the wasm 38% smaller, but it
  would require rebuilding every dependency that way and Safari has no JSPI,
  so 0.1.0 keeps Asyncify for both renderers.
- **Measured** (Chrome, RTX 4070 SUPER, 75 Hz): both renderers hold the
  display rate on an effect scene; WebGPU does the frame's work in about
  1 ms against 3.8 ms on WebGL2. With vsync off, WebGL2 has more headroom
  (Asyncify turns the backend's waits into `setTimeout`).
- **Not exercised:** device loss, high-DPI and fullscreen toggling on WebGPU,
  custom node and transition effects on WebGPU, low-end and mobile GPUs.
- **Next:** switch to SDL's official WebGPU backend once it is merged, add a
  zero-copy video upload when the backend exposes its textures, and evaluate
  JSPI for both renderers.

## Browser behavior

- PDX and media use SHA-256-addressed one-MiB chunks. Reads are on demand, with
  existing engine preloads and a bounded browser memory cache. Large games do
  not require loading a complete archive or movie into WASM memory.
- Every exported movie has an AVC/AAC MP4 rendition. The browser decodes video
  and the engine draws it in the same canvas. Volume, skip, pause and lifecycle
  controls use the Player's video API. Original assets and story references
  remain intact. Encodings are reused from `.prismatix/web-video-cache`.
- Saves retain native encryption and game-data identity. Successful atomic
  writes wait for IndexedDB. Save export, import and accepted updates request
  a native-frame persistence flush before reloading; live imports are applied
  before the next Player boot. Settings and progress flush when a tab becomes
  hidden. A browser's forced termination cannot await a final write.
- The complete-download button verifies and caches all game chunks. It reports
  success only after completion; unavailable storage, quota failures or failed
  downloads leave it incomplete. Browsers may evict storage, so exported save
  backups remain useful. The download includes original packaged videos as well
  as their MP4 renditions; size is the manifest's complete logical inventory.
- The canvas accepts keyboard, mouse and SDL touch input. Mobile detection
  selects the engine's mobile UI and texture budget. Web options expose
  fullscreen. ARIA controls mirror native semantic actions and editable text;
  speech uses the browser's available voices for the game's locale.

## Hosting and updates

Upload the entire export to one HTTPS origin (at its root or in any folder:
every path is relative). Localhost is allowed for testing; opening
`index.html` with `file:` is insufficient. Serve `.wasm` as
`application/wasm` and `.mjs` as JavaScript. The Player uses no
SharedArrayBuffer, so it needs no cross-origin isolation: hosts that send no
custom headers (GitHub Pages, itch.io) work. The generated `_headers` (read by
Netlify and Cloudflare Pages) adds COOP `same-origin`, COEP `require-corp`,
`no-cache` for the shell, manifest and service worker, and makes only `_data/`
immutable; apply its equivalent on your own server or CDN if you like. The
`.nojekyll` file keeps GitHub Pages from leaving out `_data/`. The host need
not implement byte ranges: the service worker assembles verified chunks into
seekable video responses, including offline responses. A working Service
Worker is required for movie playback; without one (a browser that refuses
it), a game without movies plays from the chunks directly and the page says
offline play is unavailable.

The page around the game (its title, icon from `distribution.icon`, and the
words of the welcome screen and Web options) is written at export time in
the game's language (English, Traditional or Simplified Chinese, Japanese;
others get English).

Publish updates as a complete, consistent export. Upload new immutable chunks
first, then promote the shell/manifest/service worker together; retain older
chunks while earlier versions are still in use. A running game keeps its
installed shell and content version. The update button flushes saves and
activates the waiting version when the player chooses to reload. Native save
identity and migration rules still apply to the newly packaged content.

`Notices/` contains original runtime dependency licenses, including SDL's and,
for WebGPU exports, Dawn's. `web-player.json` names the renderer, its SDL
source and the SHA-256 of every runtime file. The export includes
`RuntimeSource.tar.gz` and the exact `FriBidiSource.tar.gz` alongside them, with
links in Web options. Runtime source archives omit game assets and ignored
local files.

## Build the Web Player

Only needed to change the engine or to test a local build; `@prisx/prismatix-web-player`
is the released one. A CLI running from an engine checkout uses the
checkout's `out/package/wasm-player` when the project has no
`@prisx/prismatix-web-player`. `scripts/build-wasm-player.mjs` runs on Windows, Linux and macOS.
Install Node.js 24+, CMake, Ninja, the Emscripten SDK **6.0.5** (the CI pin;
the script refuses another version), Rust/Cargo, and a native vcpkg install
that provides shadercross and SPIRV-Cross (a native build of the engine, see
[shipping](shipping.md), or `vcpkg install sdl3-shadercross` with this
repository's `vcpkg-configuration.json`). Activate Emscripten first
(`source emsdk_env.sh`, or `. emsdk_env.ps1` in PowerShell):

```bash
pnpm install
pnpm run build
cargo install naga-cli --version 27.0.0 --locked --root out/tools/naga
node scripts/build-wasm-player.mjs
```

It builds both renderers (CMake presets `wasm-player` and
`wasm-player-webgpu`; `--renderer webgl2|webgpu` builds one) and writes the
package to `out/package/wasm-player`:

| Path | Contents |
| --- | --- |
| `web-player.json` | Schema revision 2: version (equal to the CLI's), each renderer's SDL source and suspension mode, and the SHA-256 of every file below |
| `webgl2/`, `webgpu/` | `prismatix-player.mjs`, `prismatix-player.wasm` and the renderer's own notices (SDL; Dawn for WebGPU) |
| `web-shaders.json`, `Notices/`, `RuntimeSource.tar.gz`, `FriBidiSource.tar.gz` | Shared by both renderers |
| `tools/`, `ToolNotices/` | Naga and SPIRV-Cross for custom effects; omitted with `--no-host-tools` (CI and the npm package) |

Export validates every hash and copies only the chosen renderer's files.
`--package-root`, `--build-dir-webgl2`, `--build-dir-webgpu`,
`--native-build-root`, `--vcpkg-installed`, `--triplet`, `--shadercross`,
`--spirv-cross` and `--naga` override locations; `--skip-build` packages
existing builds. On Windows keep build directories short (for example
`C:/b/wgl`): FetchContent's stamp paths exceed `MAX_PATH` otherwise.

The WebGPU renderer embeds its built-in compositor shader from
`PrismatiXEngine/Shaders/Builtin/webgpu/compositor.frag.wgsl`: the Naga WGSL of
the native SPIR-V, rebound for SDL_GPU's WebGPU backend (texture *i* at binding
2*i*, its sampler at 2*i*+1). The script regenerates it and fails if the
committed file differs; `--update-builtin-wgsl` rewrites it. Custom effects are rebound
the same way at export.

`emcmake cmake --preset wasm-player -DPRISMATIX_WEB_DIAGNOSTICS=ON` enables
assertions and function names for diagnosis. Turn the option off and rebuild
before packaging a production runtime. No Preview or native build flags are
changed by this option or by `PRISMATIX_WEB_RENDERER`.

## Verification

```bash
node scripts/test-web-files.mjs
node scripts/test-web-player-browser.mjs dist/web
```

The browser harness uses installed Chrome/Chromium or Edge, and stores logs,
screenshots and results next to the export in `<export>-qa`. It reads the
export's renderer and, for WebGPU, checks that the Player created SDL's GPU
renderer. Its optional journeys use environment variables set to `1`:

| Variable | Journey |
| --- | --- |
| `PRISMATIX_WEB_TEST_STORY` | Title screen, start, first Story line, quick save and quick load (labels default to the Starter sample's; `PRISMATIX_WEB_TEST_FIRST_LINE` checks the line) |
| `PRISMATIX_WEB_TEST_STARTER` | Quit from the title, then start, quick save, reload the page and continue: the save and settings survive in IndexedDB (labels default to the Traditional Chinese Starter's) |
| `PRISMATIX_WEB_TEST_SAVES` | Save export and import round trip |
| `PRISMATIX_WEB_TEST_EFFECTS` | Effect pixel checks (WebGL2 export; expects the effects fixture) |
| `PRISMATIX_WEB_TEST_VIDEO` | Engine movie playback (expects the video fixture) |
| `PRISMATIX_WEB_TEST_UPDATE`, `PRISMATIX_WEB_TEST_OFFLINE` | Update approval; complete download and offline reload |
| `PRISMATIX_WEB_TEST_PLATFORM` | Viewport layout, fullscreen and, with the video fixture, tab visibility and media suspension |
| `PRISMATIX_WEB_MOBILE` | Android metrics and touch emulation in Chromium (not a substitute for a phone) |
| `PRISMATIX_WEB_PLAIN_HOST` | Serve without `_headers`, as GitHub Pages and itch.io do (CI plays the published .zip, extracted, this way) |

`PRISMATIX_WEB_HARDWARE=1` uses the machine's GPU; otherwise Chrome draws with
SwiftShader. `PRISMATIX_WEB_REQUIRE_WEBGPU=1` requires the opt-in WebGPU effect
pixel checks to pass.

CI builds both renderers on Linux with the pinned Emscripten, exports
`Samples/Starter` with each and runs the Story and save journeys in headless
Chrome. GitHub's runners have no GPU, so the WebGPU run uses Dawn's SwiftShader
fallback adapter (Chrome offers it only with `--disable-gpu`) and is
best-effort: it is reported but does not fail the build. On Windows that
software path creates the GPU renderer and then loses its WebGPU instance
before the title screen; with a hardware GPU the same export passes. Firefox, Safari
and physical Android/iPhone validation still require those browsers and
devices.

Web export preserves the current author's content and screens. A game ported
from another engine remains a port in progress: this export does not establish
parity with every route or visual detail in the original game.
