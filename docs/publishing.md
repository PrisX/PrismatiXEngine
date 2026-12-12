# Publishing your game

`prismatix publish web` takes a finished project to a web version you can
put on itch.io or any website. PrismatiX Studio's Publish button runs the
same command.

```bash
pnpm exec prismatix publish web                               # dist/web and dist/<game id>-web.zip
pnpm exec prismatix publish web --from dist/web --serve       # try the exact folder you will upload
```

Nothing goes online: you upload the `.zip` or the folder yourself, as below.

## The web version

`publish web` builds the web version the way `pack --target web` does (it
needs the Web Player once: `prismatix add web-player`, see
[Web export](web-export.md)), then gets it ready to upload:

- **One folder, one file.** `dist/web` is the site; `dist/<game id>-web.zip`
  is the same folder as one file with `index.html` at its root. Upload either
  as it is: every path in it is relative, so it works at the root of a site
  or in any folder of one.
- **The page is your game's.** Its title is the game's title, its icon is
  `distribution.icon` from `prismatix.json` (the same `.png` or `.ico` as the
  desktop build), and the words around the game (the Play button, the
  loading line, Web options) are in the game's language: English,
  Traditional or Simplified Chinese, or Japanese.
- **Saves stay.** Saves, settings and progress are kept in the browser
  (IndexedDB) and survive reloads and browser restarts. They belong to the
  site's address: a game moved to another address starts without them, so
  players can carry them over with Web options > Export saves / Import saves.
- **Any static host.** The game needs no special server settings: no
  SharedArrayBuffer, so no cross-origin isolation headers. Where a host
  reads `_headers` (Netlify, Cloudflare Pages) the folder's own file adds
  caching rules; where it does not (GitHub Pages, itch.io) nothing is lost.
  The folder has a `.nojekyll` file, so GitHub Pages serves `_data/`.
- **Offline and movies.** A Service Worker lets players download the whole
  game for offline play and serves movies. In a browser that refuses one
  (some private windows), a game without movies still plays and the page
  says offline play is unavailable; a game with movies says it needs one.

`publish web` reports the size and what makes it heavy, and warns when
fonts or movies dominate:

```text
The web version is 84.3 MiB in 112 files (Player 4.1 MiB; content: fonts 18.2 MiB, images 40.0 MiB, audio 12.4 MiB, movies 9.1 MiB)
Warning: Fonts are 18.2 MiB, 31% of the game (Content/Fonts/NotoSansTC-Regular.ttf 9.1 MiB, ...)
```

- **Fonts**: players download them before the first line. Keep one weight
  per language and subset CJK fonts to the characters your game uses (for
  example `pyftsubset` from fonttools with `--text-file` of your Story's
  text). A subset Traditional Chinese font is usually under 2 MiB.
- **Movies**: the web version carries each movie as packed and again as the
  H.264 copy browsers play. Encode movies at the size the game shows them
  (720p is often enough) at 2-4 Mbit/s before packing.

It also checks that the licences and notices a web build must carry are in
the folder (`Notices/`, `RuntimeSource.tar.gz`, `FriBidiSource.tar.gz`, as
the Web Player lists them, unchanged) and stops with `PXCLI1827` when one is
missing. The page links them under Web options; keep them when you upload.

### Try it first

`publish web --serve` (or `--from dist/web --serve` for a folder you already
built) serves the exact folder on `http://127.0.0.1:8080/` (another free port
when 8080 is taken or refused, as in the port ranges Windows reserves for
Hyper-V, WSL and Docker) until you stop it. A port you choose with `--port`
is used or the command fails with `PXCLI1828`. Open the address and play: that is
what players get. `--no-headers` serves it as GitHub Pages and itch.io do,
without `_headers`. Opening `index.html` from the disk does not work:
browsers do not run a game from `file:`.

## itch.io

### Web version (HTML5)

1. `prismatix publish web`, then on itch.io: **Dashboard > Create new
   project**, **Kind of project: HTML**.
2. **Uploads > Upload files**: choose `dist/<game id>-web.zip`, then tick
   **This file will be played in the browser**.
3. **Embed options**:
   - **Viewport dimensions**: your game's resolution or a smaller size of the
     same shape (1280 x 720, or 960 x 540 to fit beside itch.io's page).
   - **Fullscreen button**: on; players get a full screen view. The game's
     own Web options also has Full screen.
   - **Mobile friendly**: on if the game is playable by touch, with
     **Orientation: Landscape**.
   - **Automatically start on page load**: off. Browsers only play sound
     after a click, and the game starts with the Play button anyway.
   - **Enable scrollbars**: off.
4. **SharedArrayBuffer support** (under Embed options): leave it **off**.
   The game does not use SharedArrayBuffer; turning it on makes itch.io send
   cross-origin isolation headers, which the game also works with but which
   can stop other embedded content from loading.
5. Save, then **View page** and play it there once.

itch.io takes an HTML5 game of at most 1,000 files, 500 MB once extracted
and no file over 200 MB. `publish web` checks this (`hosts.itch` in its
`--json` result) and `PXCLI1825` names what is too big. A game too large for
itch.io's player can be hosted elsewhere (below) and linked from its page, or
offered there as a desktop download only.

### Desktop builds

For a downloadable game choose **Kind of project: Downloadable**, then
**Uploads > Upload files** for each build and tick its platform. Upload the
archive `pack --archive` writes beside each platform folder (`.zip`, or
`.tar.gz` for Linux): it keeps the game's programs executable, even for a
Mac or Linux build packed on Windows.

## Other hosts

The folder `dist/web` works as it is on:

- **GitHub Pages**: put the folder's contents in the branch or folder Pages
  publishes (the `.nojekyll` file must go with them), or upload it with the
  `actions/upload-pages-artifact` action.
- **Netlify**: drag the folder onto the Deploys page, or `netlify deploy
  --dir dist/web`; it reads `_headers`.
- **Cloudflare Pages**: upload the folder (Direct Upload), or `wrangler
  pages deploy dist/web`; it reads `_headers`.
- **Any web server** that serves files over HTTPS. Serve `.wasm` as
  `application/wasm` and `.mjs` as JavaScript (most do).

To update, upload the whole new folder; players get the new version when
they reload, after the game offers it (Web options > Update).

## For editors: the JSON

With `--json`, stdout is one result object and stderr carries progress
records (`event: "progress"`, with `code`, `phase`, `message`):

| Phase | Code | Fields |
| --- | --- | --- |
| `web-build` | PXCLI1820 | `done`, then `output`, `renderer` |
| `web-check` | PXCLI1821 | `output`, `files`, `bytes`, `runtimeBytes`, `content` (`fonts`, `video`, `audio`, `images`, `other`: `bytes`, `share`), `itch`, `notices` |
| `web-zip` | PXCLI1822 | `current`, `total`, `bytes` (bytes zipped), `done` |
| `serve` | PXCLI1823 | `url`, `output`, `headers` |

Warnings (`severity: "warning"`, with `hint`): `PXCLI1824` fonts or movies
dominate, `PXCLI1825` too big for itch.io's HTML5 player, `PXCLI1826` the
engine's licence is missing from the notices.

The result of `publish web`: `output`, `zip`, `zipBytes`, `built`, `title`,
`gameId`, `renderer`, `files`, `bytes`, `runtimeBytes`,
`videoRenditionBytes`, `content`, `largestContent`, `largestFiles`,
`notices` (`ok`, `files`, `missing`), `hosts` (`itch`: `ok`, `problems`;
`staticHost`: `notes`) and `warnings`.

Failures (exit code 1, a diagnostic on stderr): `PXCLI1260` the web build
failed, `PXCLI1262` the Web Player is not installed, `PXCLI1827` a notice is
missing, `PXCLI1828` the port cannot be used.
