# Releasing PrismatiX

A release is one version shared by `@prisx/prismatix-cli`, `@prisx/prismatix-authoring-sdk`,
`@prisx/prismatix-runtime`, the native runtime packages
`@prisx/prismatix-native-win32-x64`, `@prisx/prismatix-native-win32-arm64`,
`@prisx/prismatix-native-linux-x64`, `@prisx/prismatix-native-linux-arm64`,
`@prisx/prismatix-native-darwin-x64` and `@prisx/prismatix-native-darwin-arm64`, the Web
Player package `@prisx/prismatix-web-player`, and a GitHub Release. Authors install
only `@prisx/prismatix-cli`: it lists the native packages as exact-version
`optionalDependencies` (added by `scripts/release-packages.mjs` when it packs
the CLI, so `packages/cli/package.json` does not list them), and pnpm and npm
install the one matching the machine. `@prisx/prismatix-web-player` is not a
dependency; a project adds it to export for the web. The native and Web Player
`package.json` files are generated from the CLI's version when they are packed.
Pushing a tag `vX.Y.Z` runs [.github/workflows/release.yml](.github/workflows/release.yml),
which does all of it. Nothing is published from a developer machine.

## What the release workflow does

1. **version**: the tag must equal every package version
   (`node scripts/verify-release-version.mjs --tag vX.Y.Z` also checks the
   exact cross-pins, CMake, vcpkg.json, the starter template, the Starter
   sample, the VS Code extension, `CHANGELOG.md` and
   `docs/releases/X.Y.Z.md`), and the tagged commit must be on `master`.
   `node scripts/check-sample-provenance.mjs --release` must pass: every file
   under `Samples/` listed in its `SAMPLE_PROVENANCE.json` with a settled
   licence. A licence recorded as pending (`"license": "TBD"`) blocks the tag;
   the project owner's sample pictures are original work he released as
   `"CC0-1.0"`, recognized by their exact bytes.
2. **javascript**: `pnpm run check` (contracts, every TypeScript package test,
   the mock clean-install journey, docs examples).
3. **native**, on Windows x64 and arm64 (`windows-11-arm`), Linux x64 and
   arm64 (`ubuntu-24.04-arm`), macOS x64 and macOS arm64: the same
   build, CTest suite and runtime-bundle steps as the quality gate
   (`.github/actions/*`) in a Release build; on Linux and macOS the installed
   binaries are stripped (`assemble-release.mjs strip-runtime`; the symbols go
   to a `-debug-symbols.tar.gz` archive), then the clean-install author
   journey with pnpm and with npm, then the runtime archive. Between the
   strip and the journey the binaries are code-signed when the repository
   has signing credentials ([Code signing](#code-signing)). The release build
   is compiled cold and linked by the toolchain's own linker: the build action
   passes `-DPRISMATIX_FAST_LINK=OFF` whenever it writes no compiler cache, so
   the faster linkers developers use (lld-link, mold) never touch a shipped
   binary. Precompiled headers are on in a release build (they change how
   fast a translation unit compiles, not what it compiles to) and off in the
   cached CI builds (`PRISMATIX_PRECOMPILED_HEADERS=AUTO`; see README,
   Building the engine).
   **web-player**, on Linux: both Web Player renderers (WebGL2, WebGPU) with
   the pinned Emscripten (`.github/actions/web-player-build`,
   `scripts/build-wasm-player.mjs --no-host-tools`).
   **wasm-preview**, on Linux: the WASM Preview (`PrismatiXPreviewWasm`, the
   Preview the Studio draws a project in) with the pinned Emscripten, checked
   in Node and in Chrome as the quality gate checks it.
4. **assemble**: `node scripts/assemble-release.mjs assemble` packs the npm
   packages in publish order (the four native packages, `@prisx/prismatix-web-player`,
   authoring-sdk, runtime, cli; `out/release/release.json` records it),
   checks each tarball's contents (LICENSE, README, notices, each native
   package's manifest, tools and `os`/`cpu`, the CLI's optional dependencies
   and that it carries no runtime, the Web Player's version and hashes), prints
   each tarball's packed and unpacked size and writes `SHA256SUMS`. Each
   platform's native job also archives its QA Player
   (`assemble-release.mjs archive-qa-player`:
   `prismatix-qa-player-<version>-<platform>.tar.gz`, `bin/PrismatiXPlayerQA`
   to unpack beside the runtime's Player), which goes to `out/release/runtime/`
   and `SHA256SUMS` with the runtime archives, so extension and game authors
   can play journeys (`prismatix test`) against a release. The WASM Preview
   is packed flat as `preview/prismatix-wasm-preview-<version>.tgz`
   (`prismatix-preview.mjs`, `.wasm`, `.wasm.map`, `preview-contract.json`)
   and listed in `SHA256SUMS`; assemble refuses one whose contract does not
   name this version and the release commit. The Studio's installer takes
   its Preview from it. The official
   extension packs are not part of an engine release: they are built and
   tested against it in
   [PrisX/prismatix-extensions](https://github.com/PrisX/prismatix-extensions),
   whose packed output (each `.pxext` with an `index.json`) is what
   installers such as the Studio bundle.
5. **acceptance**, on all six platforms: a clean global install of the CLI
   from those exact tarballs (pnpm, then npm), which must bring this
   platform's native package and no other, create, dev, build and a packaged
   Player launch; `pack --target web` must fail with the install command, then
   `prismatix add web-player` installs `@prisx/prismatix-web-player` and the web
   export succeeds.
6. **github-release**: a draft GitHub Release with `docs/releases/X.Y.Z.md` as
   its notes, the npm tarballs, the runtime archives, the Linux and macOS
   debug-symbol archives, the QA Player archives, the WASM Preview archive
   and `SHA256SUMS`. Before it uploads, it checks again that the WASM
   Preview's contract names the version and the tag's commit
   (`assemble-release.mjs check-wasm-preview`) and that its checksum matches.
7. **npm-publish**, in the `release` environment (waits for approval): checks
   `SHA256SUMS`, publishes every package in the order of `release.json`
   with npm provenance, the CLI last so it never names a package that is not
   on npm yet (a version already on npm is skipped, so a failed run can be
   re-run), then makes the GitHub Release public.

`workflow_dispatch` (Actions, Release, Run workflow) is a dry run: steps 1 to 5
and `npm publish --dry-run` of every package (its log shows each package's
packed and unpacked size), without a GitHub Release or a publish: only a tag
push sets `publish=true`, which the github-release and npm-publish jobs require.

Without the `NPM_TOKEN` secret, npm-publish relies on trusted publishing, which
can only publish a package that is already on npm: if any package of the
release is not, the job stops before publishing anything, with one error
line, and the GitHub Release stays a draft.

## Pre-releases

A version with a SemVer pre-release suffix, such as `0.1.0-rc.1`, is a
release candidate on GitHub only, for testing PrismatiX Studio's installers
(which take the engine from a GitHub Release). Its tag `v0.1.0-rc.1` runs
steps 1 to 6 exactly as for a release (every platform, every check, every
asset), then publishes the GitHub Release as a **pre-release**, never
"latest", with `docs/releases/0.1.0-rc.1.md` as its notes. The npm-publish
job does not run, so nothing reaches npm whether or not `NPM_TOKEN` exists,
and the `release` environment is not needed. The version is set and checked
like any other (Each release, below): the files name `0.1.0-rc.1`,
`CHANGELOG.md` gets a short `## [0.1.0-rc.1] - YYYY-MM-DD` section that
points at `[Unreleased]` (which keeps its content for the real release), and
`docs/releases/0.1.0-rc.1.md` says what the candidate is for. CMake keeps the
numeric `0.1.0` for extension `requiredEngineVersion` checks and Apple bundle
versions. Before the real release, set the version back to `0.1.0`
everywhere.

## One-time setup

Do these once, before the first tag.

1. **Make the repository public** (Settings, General, Danger Zone, Change
   visibility). Public repositories get GitHub-hosted runners, including
   macOS, without a billing limit, and npm provenance links back to the
   public source. Read the public-repository audit notes first.
2. **npm scope**: sign in to npmjs.com and make sure you own the `prisx`
   scope: create the free organization `prisx` (Add Organization) if it
   does not exist. The packages publish publicly under it.
3. **First publish credentials**: npm can only attach a trusted publisher to
   a package that already exists, so the first release publishes with a
   token. Create a granular access token (Access Tokens, Generate New Token,
   Granular): packages and scopes read and write, limited to the `@prisx`
   scope (or all packages for a not-yet-existing scope), with a short expiry.
   Add it as the secret `NPM_TOKEN` of the `release` environment (next step).
4. **The `release` environment**: Settings, Environments, New environment,
   name it `release`. Add yourself under Required reviewers, and under
   Deployment branches and tags allow only tags matching `v*`. Add the
   `NPM_TOKEN` secret here.
5. **After the first release**, for each of the eight packages on npmjs.com
   (`@prisx/prismatix-native-win32-x64`, `@prisx/prismatix-native-linux-x64`,
   `@prisx/prismatix-native-darwin-x64`, `@prisx/prismatix-native-darwin-arm64`,
   `@prisx/prismatix-web-player`, `@prisx/prismatix-authoring-sdk`, `@prisx/prismatix-runtime`
   and `@prisx/prismatix-cli`): Settings, Trusted Publisher, GitHub Actions, with organization or user `PrisX`,
   repository `PrismatiXEngine`, workflow filename `release.yml` and
   environment `release`. Then delete the `NPM_TOKEN` secret and revoke the
   token; set each package's publishing access to "Require two-factor
   authentication and disallow tokens". Later releases publish through OIDC
   with no stored secret. A package added to the release later (a new
   platform, say) has no trusted publisher yet either: its first publish needs
   `NPM_TOKEN` again, then the same Trusted Publisher setup. The arm64
   packages `@prisx/prismatix-native-win32-arm64` and `@prisx/prismatix-native-linux-arm64`
   are such packages for the first release that carries them.

## Code signing

The release signs the native runtime binaries when the repository has the
credentials below; without them every step still runs, a notice says the
runtime is unsigned, and it ships unsigned (as 0.1.0 did). The
`runtime-bundle` action runs `scripts/sign-runtime.mjs` after stripping and
before the clean-install journey, so the journey and the archive use the
signed binaries. A packed game's executable never keeps the engine's
signature (the Packager rewrites its resources); game makers sign their games
with `distribution.signing` (docs/shipping.md, Signing your game). Libraries
keep the engine's signature.

**Windows** (Authenticode: SHA-256, RFC 3161 timestamp from DigiCert or
Microsoft; `signtool verify /pa` checks every file). Either a certificate:

| Name | Kind | Value |
| --- | --- | --- |
| `WINDOWS_SIGNING_PFX_BASE64` | secret | the OV/EV code signing certificate with its private key, `.pfx`, base64 (`base64 -w0 cert.pfx`) |
| `WINDOWS_SIGNING_PFX_PASSWORD` | secret | its password |

or Azure Trusted Signing (an account with a certificate profile, and an app
registration with the "Trusted Signing Certificate Profile Signer" role):

| Name | Kind | Value |
| --- | --- | --- |
| `AZURE_SIGNING_ENDPOINT` | variable | the account's regional endpoint, such as `https://weu.codesigning.azure.net` |
| `AZURE_SIGNING_ACCOUNT` | variable | the Trusted Signing account name |
| `AZURE_SIGNING_PROFILE` | variable | the certificate profile name |
| `AZURE_SIGNING_CLIENT_VERSION` | variable | optional: the `Microsoft.Trusted.Signing.Client` NuGet version (default 1.0.86) |
| `AZURE_TENANT_ID`, `AZURE_CLIENT_ID`, `AZURE_CLIENT_SECRET` | secrets | the app registration |

**macOS** (Developer ID, hardened runtime, secure timestamp, notarized; the
Player, QA Player and Preview Host get
`scripts/signing/macos-runtime.entitlements`, which allows an author's own
native extensions to load while developing):

| Name | Kind | Value |
| --- | --- | --- |
| `MACOS_SIGNING_P12_BASE64` | secret | the "Developer ID Application" certificate and key exported as `.p12`, base64 |
| `MACOS_SIGNING_P12_PASSWORD` | secret | its password |
| `MACOS_SIGNING_IDENTITY` | variable | `Developer ID Application: <Name> (<TEAMID>)` |
| `APPLE_NOTARY_KEY_P8_BASE64` | secret | an App Store Connect API key (`AuthKey_<id>.p8`, Developer role), base64 |
| `APPLE_NOTARY_KEY_ID`, `APPLE_NOTARY_ISSUER_ID` | variables | that key's ID and the issuer ID |

Bare binaries cannot be stapled; Gatekeeper looks their notarization ticket
up online. Linux binaries are not code-signed; `SHA256SUMS` and npm provenance
identify them. Keep the secrets in an environment limited to `v*` tags if
other workflows should not read them.

## Licences and notices

Every runtime build writes `share/PrismatiX/` on Windows, Linux and macOS
(`cmake/PrismatiXRuntimeNotices.cmake`; the Linux and macOS paths are not yet
proven by a run: the quality gate's `check-desktop-layout.mjs` step packs the
Starter there and `scripts/check-package-notices.mjs` fails it without a
notice map or with one that does not match the shipped libraries). It holds:

- `notice-map.json`, `licenses/<port>/` and `NOTICE.txt`: the licences of
  exactly what the executables load, plus the texts in
  `cmake/bundled-notices/` for code bundled inside those libraries.
- `LGPL-SOURCE.txt` and `lgpl-source/<port>/`: the complete corresponding
  source of FFmpeg and FriBidi, which every game then ships (about 19 MB:
  FFmpeg's upstream archive 16.9 MB, FriBidi's 2.1 MB, the vcpkg ports, the
  triplet, `BUILD.txt`). The upstream archive comes from vcpkg's download
  cache (`VCPKG_DOWNLOADS` or `<vcpkg root>/downloads`), else from GitHub,
  checked against the SHA-512 in the port's `vcpkg.spdx.json`; the port's
  files from vcpkg's registry cache (checked against the SBOM's SHA-256). A
  build restored entirely from a binary cache needs network access once, or
  stops with a message.
- `release-inventory.json`, written at build time: `engineCommit` is the
  commit the binaries were built from and `engineTreeClean` says whether
  tracked files were changed; `LGPL-SOURCE.txt` repeats both. A release
  runtime must say `true` (CI builds from a clean checkout).

**When a dependency is upgraded** (vcpkg baseline, an overlay port, the
pinned Web sources): repeat the bundled-code audit. In each shipped library's
source tree, search for `Copyright`, `Permission is hereby granted`,
`Redistribution and use` and `SPDX-License-Identifier` outside the project's
own holder, keep what the build compiles (the port's `build.ninja` or config
log) and what the port's own `copyright` file does not already reproduce, and
update `cmake/bundled-notices/` (the JSON names, per text, the native port
and the Web component it belongs to; a name the build does not have stops it).

**Build-machine paths.** GCC, Clang and Emscripten builds of the engine and of
the dependencies it fetches map the checkout and build folders away
(`-ffile-prefix-map`, top-level `CMakeLists.txt`); MSVC Release builds of the
engine's own executables embed none. The vcpkg-built libraries still carry
the build machine's vcpkg path (FFmpeg's DLLs about 200 times: `__FILE__` in
its asserts and the PDB path). To remove it, CI must build the ports with a
triplet that sets `VCPKG_C_FLAGS`/`VCPKG_CXX_FLAGS` to
`-ffile-prefix-map=<vcpkg root>/=vcpkg/` (Linux, macOS) or
`/d1trimfile:<vcpkg root>\` with `VCPKG_LINKER_FLAGS` `/PDBALTPATH:%_PDB%`
(Windows), which rebuilds every port; release runners use a neutral path such
as `D:\a\vcpkg` either way.

## Each release

1. Update the version everywhere it is stated (the CLI's `package.json` is the
   source): the three `package.json` files and their exact `@prisx/prismatix-*`
   pins (the native and Web Player packages take the CLI's version when they
   are packed), `packages/vscode-pxstory/package.json` (and the language server's
   `serverInfo`), `packages/cli/templates/minimal/package.json`,
   `Samples/Starter/package.json`,
   `cmake/PrismatiXContractVersions.cmake`, `vcpkg.json`,
   `ASSET_PROVENANCE.json` (`release`) and the exact pin in
   `docs/releases/delivery-contract.md`. Run `pnpm install` to refresh
   `pnpm-lock.yaml`.
2. Rename the `## [Unreleased]` section of `CHANGELOG.md` to the version
   and its date, `## [X.Y.Z] - YYYY-MM-DD` (`--tag` below requires it). Write
   `docs/releases/X.Y.Z.md`, or finish its draft and delete the draft line
   at its top, since the release workflow publishes the file as it is.
3. `node scripts/verify-release-version.mjs` and
   `node scripts/check-sample-provenance.mjs --release` must pass, and
   `pnpm test` and `ctest` must pass locally. When PrismatiX Studio's default
   new project changed, regenerate the sample first with
   `node scripts/refresh-starter-sample.mjs --studio <Studio checkout>`.
4. Commit, then push and tag:

   ```bash
   git push origin master
   git tag -s vX.Y.Z -m "PrismatiX X.Y.Z"   # or: git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

5. Watch the Release workflow; approve the `npm-publish` job when it asks.

If a platform fails after the tag was pushed, fix it on `master`, delete the
draft release and the tag (`git push --delete origin vX.Y.Z`), and tag again.
Once a version is on npm it can never be published again; release a new patch
version instead.

## Assembling locally

To inspect the packages without publishing, build the engine, install the
runtime component and pack with only your platform (or take the `runtime-<platform>`
and `web-player` artifacts of a Release workflow run with `gh run download`):

```bash
pnpm install && pnpm run build
cmake --install out/build/x64-release --prefix out/release/runtime --component PrismatiXRuntime
node scripts/assemble-release.mjs strip-runtime --runtime out/release/runtime --symbols out/release/archives   # Linux, macOS
node scripts/assemble-release.mjs archive-runtime --runtime out/release/runtime --out out/release/archives
node scripts/build-wasm-player.mjs --no-host-tools --package-root out/release/web-player   # optional; see docs/web-export.md
pnpm run build:wasm-preview -- --package out/release/wasm-preview   # optional; see docs/studio-preview.md
node scripts/assemble-release.mjs assemble --runtimes out/release/archives --web-player out/release/web-player --wasm-preview out/release/wasm-preview --out out/release/dist --allow-partial
node scripts/phase1-clean-install.mjs --candidates out/release/dist/npm   # clean global install of those tarballs
```
