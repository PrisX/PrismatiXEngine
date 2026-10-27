# PrismatiX, next release (unreleased)

Notes for the release after 0.1.0, collected as the work lands; they become
`docs/releases/X.Y.Z.md` when the version is tagged. The full list is in
[CHANGELOG.md](../../CHANGELOG.md) under Unreleased.

## Platforms

| Target | Status |
| --- | --- |
| Windows x64, Linux x64, macOS x64 and arm64 | As in 0.1.0. Release binaries are code-signed and macOS binaries notarized when the release has its signing credentials. |
| Windows on Arm (`win32-arm64`) | **Built and tested by the release workflow** natively on `windows-11-arm` (MSVC ARM64, vcpkg `arm64-windows`), with the clean-install acceptance; `@prismatix/native-win32-arm64`. Not yet exercised on an Arm PC. |
| Linux arm64 (`linux-arm64`, glibc) | **Built and tested by the release workflow** natively on `ubuntu-24.04-arm` (Clang, vcpkg `arm64-linux`), with the clean-install acceptance; `@prismatix/native-linux-arm64`. Built against Ubuntu 24.04's glibc. Not yet exercised on a desktop machine. |
| iOS | **Experimental.** `pack --target ios` on a Mac with Xcode. CI builds the simulator Player and plays the Starter sample to its title screen in the iOS Simulator (non-blocking until it has passed). Never run on a device. |
| musl Linux (Alpine) | Not supported yet (see below). |
| Web, Android | Experimental, as in 0.1.0. |
| Consoles | Not supported. |

## Code signing

- `distribution.signing` makes `pack` and `release` sign games: Windows
  Authenticode with signtool, Azure Trusted Signing or osslsigncode (so Linux
  and macOS CI can sign Windows builds), macOS Developer ID with codesign and
  notarytool on a Mac. Secrets come only from environment variables. See
  [Signing your game](../shipping.md#signing-your-game).
- The engine's release signs its runtime binaries when the repository has
  the secrets listed in [RELEASING.md](../../RELEASING.md#code-signing). A
  game's executable never keeps the engine's signature (packing rewrites
  its resources); its maker signs it.

## Packing across systems

- CI launches cross-packed games on their own systems: Windows and Apple
  silicon packed on Linux, Linux packed on Windows, each played to the title
  screen.
- A Mac or an arm64 Linux machine packs Windows builds of projects with
  custom effects when `dxc` is installed (`PRISMATIX_DXC`, the Vulkan SDK's,
  or `PATH`).

## Known limitations

- Native extensions have no libraries for `win32-arm64`, `linux-arm64` or
  iOS yet; such builds refuse them (PXCLIEXT1104, PXCLIEXT1101).
- musl Linux is deferred: the CLI picks its native package by
  `${process.platform}-${process.arch}` and would need libc detection and a
  separate `linux-x64-musl` package and Packager target, and the runtime
  would need an Alpine build (vcpkg with system tools, Mesa and the X11 and
  Wayland libraries from apk) and its own acceptance job.
- The arm64 Windows Packager cannot be cross-built on an x64 machine: it
  links SDL_shadercross for its own architecture, and the vcpkg dependency is
  a host package. Windows on Arm builds natively.
- iOS: device runs, App Store submission and review (export compliance for
  the encrypted archives, privacy manifests), iPad layouts, touch-only play
  of the stock screens, lifecycle saves on a device and the LGPL terms of
  linking FFmpeg statically are unverified.
- The Azure Trusted Signing path of the release workflow and the macOS
  notarization of the runtime have not run yet: they need the owner's
  accounts and secrets.
