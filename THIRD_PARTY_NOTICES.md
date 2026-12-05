# PrismatiXEngine third-party notices

This inventory applies to the PrismatiXEngine 0.1 runtime and SDK source tree.
Each package (a runtime, a game, a Web export) carries this file and the
notices for what it ships: the licence of every library it contains (under
`licenses/` or `Notices/`), the notices of code bundled inside those
libraries, and for an LGPL library its complete source. Those copied licence
files are authoritative when their wording differs from this summary.

| Component | Purpose | License | Upstream |
|---|---|---|---|
| SDL 3 | window, input and graphics platform layer | Zlib | https://github.com/libsdl-org/SDL |
| SDL_image | image decoding | Zlib | https://github.com/libsdl-org/SDL_image |
| SDL_ttf | font loading and shaping integration | Zlib | https://github.com/libsdl-org/SDL_ttf |
| SDL_mixer | audio playback and decoding | Zlib | https://github.com/libsdl-org/SDL_mixer |
| SDL_shadercross | offline shader translation (Packager only; never in a game) | Zlib | https://github.com/libsdl-org/SDL_shadercross |
| FFmpeg | video/audio demuxing and decoding | LGPL-2.1-or-later (configured feature set) | https://ffmpeg.org/ |
| QuickJS-NG | sandboxed JavaScript runtime | MIT | https://github.com/quickjs-ng/quickjs |
| Mbed TLS | cryptography | Apache-2.0 OR GPL-2.0-or-later | https://github.com/Mbed-TLS/mbedtls |
| Zstandard | package compression | BSD-3-Clause OR GPL-2.0-only | https://github.com/facebook/zstd |
| nlohmann/json | JSON parsing | MIT | https://github.com/nlohmann/json |
| spdlog | logging | MIT | https://github.com/gabime/spdlog |
| fmt | formatting | MIT | https://github.com/fmtlib/fmt |
| FriBidi | bidirectional text | LGPL-2.1-or-later | https://github.com/fribidi/fribidi |
| utf8proc | Unicode processing | MIT | https://github.com/JuliaStrings/utf8proc |
| libunibreak | Unicode line breaking | Zlib | https://github.com/adah1972/libunibreak |
| HarfBuzz | text shaping (via SDL_ttf) | MIT | https://github.com/harfbuzz/harfbuzz |
| FreeType | font rasterization (via SDL_ttf) | FTL OR GPL-2.0-or-later | https://freetype.org/ |
| Noto fonts in `Resources/Fonts` | the Player's development fallback font and tests (never shipped in a game) | OFL-1.1 | https://github.com/notofonts |
| Noto Sans CJK in `packages/cli/templates/fonts` | stock fonts `create` and `add fonts` copy into a project (the project ships them with their OFL text) | OFL-1.1 | https://github.com/notofonts/noto-cjk |

Codec dependencies selected by the platform package manager (for example
libpng, libjpeg-turbo, WebP, Ogg, Vorbis, Opus and FLAC) retain their own
licenses. MP3 is decoded by dr_mp3 inside SDL_mixer; no mpg123 ships. No
`ThirdParty/` source is implicitly licensed by the PrismatiXEngine MIT license.

On Windows, Linux and macOS, `cmake/PrismatiXRuntimeNotices.cmake` finds
exactly the libraries the Player, Packager and Preview host load (imports and
delay-loads, through each other; dxil.dll with the DirectX Shader Compiler
that loads it) and writes the runtime's `share/PrismatiX/`: the `copyright` of
every vcpkg port those libraries, the Player and their statically linked
dependencies carry; `notice-map.json` saying which library carries which
ports; `NOTICE.txt` (the FreeType credit, the IJG sentence, the codec-patent
note); `LGPL-SOURCE.txt` and `lgpl-source/<port>/` (FFmpeg and FriBidi: the
upstream source archive vcpkg built, the port with every patch, the triplet,
the features and how to rebuild; the written offer; how to replace the
libraries). Third-party code compiled inside those libraries whose licence
asks for its own notice (SDL's yuv2rgb and hidapi, SDL_image's QOI and GIF
code, HarfBuzz's Microsoft USE data and fasthash, FreeType's BDF and PCF
drivers, Opus's Cisco and Google files, libvorbis's LPC code, Zstandard's
divsufsort, the parts of nlohmann/json by other authors, FFmpeg's BSD, MIT,
ISC and IJG files, the Unicode data tables in HarfBuzz, FriBidi, libunibreak
and QuickJS-NG) is listed in `cmake/bundled-notices/bundled-notices.json`;
each text goes into `licenses/<port>/` beside the port's own licence, and the
Web Player's notices (`scripts/collect-web-notices.mjs`) read the same list.
The FFmpeg and FriBidi holders are in `licenses/ffmpeg/ffmpeg-AUTHORS.txt` and
`licenses/fribidi/fribidi-AUTHORS.txt`. QuickJS-NG's actual `LICENSE*` files
are copied from the pinned fetched source into `licenses/quickjs-ng`.

The Packager copies into a game's `Notices/` only what that game ships: the
Packager's shader tools (SDL_shadercross, the DirectX Shader Compiler) and
their notices never reach a game. It refuses a release whose runtime has no
notice map (`PXPKG1332`) and checks the result against the library files the
game holds, trusting nothing the map says (`PXPKG1333`): every library file is
mapped, FFmpeg's and FriBidi's libraries (and the other known ones) to their
own ports, an LGPL library with its offer and its source, and the ports
compiled into every Player listed. `prismatix release` adds the game's own
licences (its fonts', its art's, its native extensions') under
`Notices/licenses/project/` and warns for a shipped font that has none.
This collection does not replace checking redistribution requirements against
the exact binaries, dependency features, and platform used for a release.

Video and audio codecs (for example H.264 and AAC) may be covered by patents in
some countries; licensing them for a game that uses them is the game author's
responsibility.

This file is an engineering inventory, not legal advice. Release owners are
responsible for checking the exact dependency feature set and all authored or
sample media before redistribution.
