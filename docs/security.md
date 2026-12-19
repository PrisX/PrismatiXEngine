# Security: what runs when you open a project

**Only open, check, build, play or test projects you trust.** A PrismatiX
project is partly code, and that code runs with your permissions when the
project is used. This page says what runs, what the CLI limits, and what it
does not.

## What runs from a project

| What | When | Limits |
|---|---|---|
| TSX/JSX screens and components (`uiEntryPoints`, `uiComponents`) and the modules they import | `validate`, `build`, `dev`, `run`, `pack`, `doctor`, `ui compile` | A child Node process under Node's permission model (below) |
| Journey tests (`tests/journeys/*`) | `prismatix test` | None: running them is what the command is for |
| The project's pinned CLI (`@prisx/prismatix-cli` in package.json) | Any project command from a global `prismatix` | None; `PRISMATIX_NO_DELEGATE` skips it |
| Runtime extensions (JavaScript/TypeScript) | In the game | The Player's QuickJS sandbox (below) |
| Native extension libraries | In the game | None: they run in the game process |

## How screens run

A screen's code runs in a separate Node process started with
`--permission`. It may:

- read only the compiled screen and the CLI's own authoring SDK;
- write only the file it returns its result in.

It may not start programs or workers, load native addons, or use WASI or the
inspector. A screen may import only `@prisx/prismatix-authoring-sdk` (and its
`/jsx-runtime`), resolved from the CLI, and its own project's modules: no
`node:` modules, other packages or URLs. `fetch` and its HTTP client
(`Request`, `Response`, `Headers`, `FormData`), `WebSocket`, `process.stdin`
(a pipe from the CLI), `process.getBuiltinModule` and `process.execve` are
removed.

- **Network:** on Node.js 25 and later the permission model refuses it. On
  Node.js 22 and 24 it does not cover the network, so the CLI only removes
  the ways a screen could reach it. Treat that as a hurdle, not a guarantee.
- **Not limited:** processor time (a screen can run for 120 seconds before it
  is stopped) and memory.
- **The result:** a screen decides its own UI document, as it always has.
  Its `console` output is shown when it finishes, on the same streams as
  before.

`PRISMATIX_UI_INPROCESS=1` evaluates screens inside the CLI process with full
Node access, as earlier builds did. Use it only for a project you
trust, for example to debug a screen. It saves about 0.13 s on a check that
has to evaluate screens; a check whose screens are unchanged evaluates none.

## Where project code may live

Screens, every module they import, and an extension's `entry`, `modules` and
native library files must be in the project's own folders. Each path is
checked by its real path, after links, junctions and short names are
resolved. A path is refused when it:

- leads outside the project, even through a link to a folder that does not
  exist yet;
- is under `node_modules`, `.git`, `.svn`, `.hg` or `.prismatix`.

## Programs the CLI starts

- **Package managers** (`create`, `add web-player`): every install passes
  `--ignore-scripts`. pnpm also gets `--ignore-pnpmfile` and
  `manage-package-manager-versions=false`. `add web-player` refuses a
  project with its own `.npmrc`, `.pnpmfile.cjs` or `pnpm-workspace.yaml`
  config dependencies and names the command to run yourself.
- **Shader converters and ffmpeg** (`pack --target web`): taken from
  `PRISMATIX_SPIRV_CROSS`/`PRISMATIX_NAGA`, the CLI's own Web Player, or PATH.
  A PATH entry inside the project is skipped. A project's own
  `@prisx/prismatix-web-player` supplies data files only.
- **`doctor`** starts `pnpm`, `npm`, `java` and similar from Node's folder, so
  a program of the same name in the project folder is never picked.
- **Signing and packaging tools** (`codesign`, `xcrun`, `ditto`, `signtool`,
  `osslsigncode`, `gradle`, `cmd.exe`): a tool named without a folder is
  resolved to an absolute path from absolute PATH entries outside the project
  (a relative entry, the working folder and `node_modules/.bin` are skipped)
  and started from a neutral folder.
- **Extension builds**: esbuild reads every file an extension bundles by its
  real path, inside the project's own folders or its `node_modules`. An
  import that leads outside through a symlink or junction is an error.
- **Game folders a project carries**: `dist/<id>` and `.prismatix/run` are
  reused, refreshed or started (`run`, `run --dev`, `test`) only when a
  record in your own state folder (`%LOCALAPPDATA%\PrismatiX\cli` on Windows,
  `~/Library/Application Support/PrismatiX/cli` on macOS,
  `$XDG_STATE_HOME/prismatix/cli` elsewhere) says your CLI published them as
  they are. A Player that came with a shared project is never started: the
  folder is built again.

## `PRISMATIX_NO_DELEGATE`

Set it (any value but empty, `0`, `false`, `no` or `off`) and the CLI you
started runs every command itself:

- It never reads or runs the project's `node_modules/@prisx/prismatix-cli`.
- It never makes the link a `link:`/`file:` dependency names.

It is read once at start. It is **not a sandbox**: screens still run (as
above) and journey tests run with your permissions. PrismatiX Studio sets it
so a project you trust builds with the Studio's engine.

## In the game

- **Runtime extensions** run in the Player's QuickJS sandbox. There is no
  file system or process, and only the capabilities their manifest
  declares.
- **The network** is off for an extension unless its manifest declares the
  `net` capability and lists the origins it may reach (`net.origins`, at
  most 16, `https://` only but for `localhost` and `127.0.0.1`). Installing
  shows the list, and an update that adds one asks again. `ctx.net.fetch`
  refuses every other origin before anything is sent, sends no cookies or
  system credentials, and cannot set Cookie, Host or Proxy-* headers;
  answers are capped at 4 MiB and 30 s. What an extension sends there (a
  score, a player name it was given) is up to the extension and its server;
  the list tells the player where it goes
  ([extensions.md](extensions.md#the-network)).
- **Native libraries** run in the game process with the player's full
  permissions. Installing an extension that has them needs `--allow-native`.
  Each library is pinned by SHA-256 and signed, and the Player refuses one
  that does not match ([native-extensions.md](native-extensions.md)).
