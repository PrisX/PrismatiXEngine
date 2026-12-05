# PrismatiXEngine third-party notices

This inventory applies to the PrismatiXEngine 0.1 runtime and SDK source tree.
Binary distributions must include this file and the dependency copyright files
installed under `share/PrismatiX/licenses/`. Those copied copyright files are
authoritative when their wording differs from this summary.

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
| Noto fonts in `Resources/Fonts` | test and authored-content typography | OFL-1.1 | https://github.com/notofonts |

Codec dependencies selected by the platform package manager (for example
libpng, libjpeg-turbo, WebP, Ogg, Vorbis, Opus and FLAC) retain their own
licenses. MP3 is decoded by dr_mp3 inside SDL_mixer; no mpg123 ships. No
`ThirdParty/` source is implicitly licensed by the PrismatiXEngine MIT license.

On Windows, `cmake/PrismatiXRuntimeNotices.cmake` installs exactly the DLLs the
Player, Packager and Preview host load (imports and delay-loads, through each
other; dxil.dll with the DirectX Shader Compiler that loads it) and the
`copyright` of every vcpkg port those DLLs, the Player and their statically
linked dependencies carry, with `notice-map.json` saying which DLL carries
which ports, `NOTICE.txt` (the FreeType credit, the IJG sentence, the
codec-patent note) and `LGPL-SOURCE.txt` (FFmpeg and FriBidi: written offer,
vcpkg port at the registry baseline, how to replace the DLLs). The Packager
copies into a game's `Notices/` only what that game's Player loads: the
Packager's shader tools (SDL_shadercross, the DirectX Shader Compiler) and
their notices never reach a game. Linux and macOS still collect every
`share/*/copyright` of the installed triplet. QuickJS-NG's actual `LICENSE*`
files are copied from the pinned fetched source into `licenses/quickjs-ng`.
This collection does not replace checking redistribution requirements against
the exact binaries, dependency features, and platform used for a release.

Video and audio codecs (for example H.264 and AAC) may be covered by patents in
some countries; licensing them for a game that uses them is the game author's
responsibility.

This file is an engineering inventory, not legal advice. Release owners are
responsible for checking the exact dependency feature set and all authored or
sample media before redistribution.
