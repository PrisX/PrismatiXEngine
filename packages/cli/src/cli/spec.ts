// The one declaration of the command line: every command, subcommand, option
// and constraint. Parsing and validation (parse.ts), help (help.ts), shell
// completions (completion.ts) and docs/cli.md are generated from it. This
// module is data only and imports nothing heavy: `prismatix --help` and
// `--version` load it without the authoring SDK.

export type OptionKind =
  /** Takes no value. */
  | "flag"
  /** A free value. */
  | "string"
  /** A whole number; `range` bounds it. */
  | "integer"
  /** A file or folder; completed as a path and resolved against the working directory. */
  | "path"
  /** A folder; completed as a directory. */
  | "dir";

export interface OptionSpec {
  readonly name: string;
  readonly kind: OptionKind;
  /** One-letter alias (`-o`). */
  readonly short?: string;
  /** What the value is, for help (`<dir>`). */
  readonly placeholder?: string;
  readonly description: string;
  readonly default?: string;
  /** Values to offer in help and completion; enforced only together with `invalid`. */
  readonly choices?: readonly string[];
  /**
   * The error when the value is not one of `choices` or not an integer in
   * `range`. Without it the command checks the value itself.
   */
  readonly invalid?: string;
  /** Inclusive bounds of an integer option. */
  readonly range?: readonly [number, number];
  /** May be given more than once; the values join with commas. */
  readonly repeatable?: boolean;
  /** An environment variable that supplies the same setting. */
  readonly env?: string;
  /** A developer diagnostic, listed apart from the options authors use. */
  readonly developer?: boolean;
}

/** A condition on the parsed command line. A string is "this option was given". */
export type Condition =
  | string
  | {readonly option: string; readonly equals: string | readonly string[]}
  | {readonly subcommand: readonly string[]}
  | {readonly not: Condition}
  | {readonly any: readonly Condition[]};

/**
 * A combination the command refuses, with the message that explains it.
 * `conflicts`: the two options cannot be given together. `requires`: the
 * option only applies when the condition holds (also "applies when").
 * `check`: a test the table cannot express; it returns the message or undefined.
 */
export type Rule =
  | {readonly kind: "conflicts"; readonly options: readonly [string, string]; readonly when?: Condition; readonly message: string}
  | {readonly kind: "requires"; readonly option: string; readonly requires: Condition; readonly message: string}
  | {readonly kind: "check"; readonly test: (line: ParsedLine) => string | undefined};

export interface ParsedLine {
  readonly values: ReadonlyMap<string, string>;
  readonly flags: ReadonlySet<string>;
  readonly positional: readonly string[];
}

export interface ArgSpec {
  readonly name: string;
  readonly kind: "path" | "dir" | "string";
  readonly optional?: boolean;
  /** Takes the rest of the positional arguments. */
  readonly variadic?: boolean;
  readonly choices?: readonly string[];
}

export interface SubcommandSpec {
  readonly name: string;
  readonly summary: string;
  readonly args: readonly ArgSpec[];
  /** Positional counts accepted, including the subcommand itself; default from `args`. */
  readonly counts?: readonly number[];
}

export type CommandGroup = "start" | "check" | "ship" | "extensions" | "advanced" | "help";

/** How the global CLI finds the project whose pinned CLI should run a command. */
export type ProjectLocation =
  | "positional" | "import" | "ui" | "option" | "extension" | "none";

export interface CommandSpec {
  readonly name: string;
  readonly group: CommandGroup;
  /** One line for the command list. */
  readonly summary: string;
  readonly usage: readonly string[];
  /** Paragraphs of `<command> --help`, one string per line. */
  readonly description?: readonly string[];
  // The optional third element is the example's annotation for
  // packages/cli/test/docs-examples.test.ts, which runs the examples of
  // docs/cli.md: "skip: <why it cannot run there>" or "exit <n>: <why>".
  readonly examples?: readonly (readonly [command: string, note: string, docTest?: string])[];
  readonly args?: readonly ArgSpec[];
  readonly subcommands?: readonly SubcommandSpec[];
  /** The error for a wrong subcommand or argument count. */
  readonly usageError?: string;
  /** Paths are given as options (--base, --target), never as a positional project. */
  readonly namedPathsOnly?: boolean;
  readonly options: readonly OptionSpec[];
  readonly rules?: readonly Rule[];
  readonly project: ProjectLocation;
  /** One line under the summary of `<command> --help`: when to pick this
   * command over its siblings ("Use it when ..."). */
  readonly whenToUse?: string;
  /** Commands (or "help workflows") the page points to last. */
  readonly seeAlso?: readonly string[];
}

export const groupTitles: Readonly<Record<CommandGroup, string>> = {
  start: "Start", check: "Develop", ship: "Ship", extensions: "Extensions",
  advanced: "Advanced", help: "Help & setup",
};

export const desktopPlatformNames = ["win32-x64", "win32-arm64", "linux-x64", "linux-arm64", "darwin-x64", "darwin-arm64"] as const;
export const importFormatNames = ["artemis", "screenplay", "kag", "renpy", "psd"] as const;
export const webRendererNames = ["webgl2", "webgpu"] as const;
export const builtinRouteNames = ["title", "hud", "backlog", "save", "load", "gallery", "settings", "video"] as const;
export const completionShells = ["bash", "zsh", "fish", "powershell"] as const;

/**
 * The checks of platform-runtime's parsePlatformList, with its messages,
 * without loading that module: the error, or how many platforms are named.
 */
export function checkPlatformList(values: readonly string[]): {readonly error?: string; readonly count: number} {
  const host = `${process.platform}-${process.arch}`;
  const named = new Set<string>();
  for (const value of values.flatMap((item) => item.split(","))) {
    const name = value.trim();
    if (name === "") continue;
    for (const platform of name === "all" ? desktopPlatformNames : name === "host" ? [host] : [name]) {
      if (!(desktopPlatformNames as readonly string[]).includes(platform))
        return {count: 0, error: name === "host"
          ? `This computer (${host}) is not a platform PrismatiX packs for`
          : `Unknown platform ${JSON.stringify(name)}; use ${desktopPlatformNames.join(", ")} or all`};
      named.add(platform);
    }
  }
  return named.size === 0 ? {count: 0, error: `--platform needs a platform: ${desktopPlatformNames.join(", ")} or all`}
    : {count: named.size};
}

// ---------------------------------------------------------------------------
// Options shared by several commands.

const project = (description = "The project folder (default: the current folder)"): OptionSpec =>
  ({name: "project", kind: "dir", short: "p", placeholder: "<dir>", description});

const runtime: OptionSpec = {name: "runtime", kind: "dir", placeholder: "<dir>", developer: true, env: "PRISMATIX_RUNTIME_DIR",
  description: "Engine build or install folder to take the Player, Packager and PreviewHost from"};
const packager: OptionSpec = {name: "packager", kind: "path", placeholder: "<file>", developer: true, env: "PRISMATIX_PACKAGER",
  description: "PrismatiXPackager executable to use"};
const player: OptionSpec = {name: "player", kind: "path", placeholder: "<file>", env: "PRISMATIX_PLAYER",
  description: "Player executable to pack (PrismatiXPlayerQA for `prismatix test`)"};
const previewHost: OptionSpec = {name: "preview-host", kind: "path", placeholder: "<file>", developer: true,
  env: "PRISMATIX_PREVIEW_HOST", description: "PrismatiXPreviewHost executable to use"};
const uiRegistry: OptionSpec = {name: "ui-registry", kind: "path", placeholder: "<file>", developer: true,
  description: "PrismatiXUiTypeRegistry.json to check screens against"};

const output = (description: string, placeholder = "<dir>"): OptionSpec =>
  ({name: "output", kind: "path", short: "o", placeholder, description});

/** What build, pack, run and release share: where to write and how to pack. */
const distributionOptions: readonly OptionSpec[] = [
  output("Where to write the game", "<dir>"),
  {name: "artifact", kind: "dir", placeholder: "<dir>",
    description: "Pack this compiled artifact (from build --artifact-only) instead of compiling"},
  {name: "compression", kind: "string", placeholder: "<level>", choices: ["none", "fast", "balanced", "maximum"],
    default: "balanced", invalid: "--compression must be none, fast, balanced, or maximum",
    description: "Archive compression (default from prismatix.json distribution)"},
  {name: "archive-shards", kind: "integer", placeholder: "<n>", range: [1, 64],
    invalid: "--archive-shards must be an integer from 1 to 64",
    description: "Split the game into this many PDX archives"},
  {name: "encrypt", kind: "flag", description: "Encrypt the PDX archives"},
  {name: "publisher-key", kind: "path", placeholder: "<file>",
    description: "Public overlay key (overlay-keygen) that later signed overlays must match"},
  {name: "ignore-disk-space", kind: "flag", description: "Pack even when the output drive looks too full"},
  {name: "no-transcode", kind: "flag", description: "Pack the original media, ignoring distribution.transcode"},
  {name: "no-sign", kind: "flag",
    description: "Skip distribution.signing and signing certificates in the environment (an unsigned test build)"},
  uiRegistry, runtime, packager, player,
];

/** build's checks, in the order the CLI has always reported them. */
const artifactOnlyRules: readonly Rule[] = [
  {kind: "conflicts", options: ["artifact-only", "artifact"], message: "--artifact-only and --artifact cannot be combined"},
  {kind: "conflicts", options: ["artifact-only", "archive-shards"], message: "--archive-shards requires a distribution build"},
  {kind: "conflicts", options: ["artifact-only", "publisher-key"], message: "--publisher-key requires a distribution build"},
];
/** pack --check's checks. */
const packCheckRules: readonly Rule[] = [
  {kind: "requires", option: "verify-media", requires: "check", message: "--verify-media requires pack --check"},
];
const artifactRule: Rule = {kind: "conflicts", options: ["artifact", "ui-registry"],
  message: "--ui-registry requires a fresh build; it cannot be combined with --artifact"};

const targetOption: OptionSpec = {name: "target", kind: "string", short: "t", placeholder: "<target>",
  choices: ["desktop", "android", "ios", "web"], default: "desktop", invalid: "--target must be desktop, android, ios or web",
  description: "What to build for"};

const web: Condition = {option: "target", equals: "web"};
const android: Condition = {option: "target", equals: "android"};
const ios: Condition = {option: "target", equals: "ios"};

// ---------------------------------------------------------------------------
// Extension subcommands (positional counts include the subcommand).

export const sharingArity: Readonly<Record<string, readonly number[]>> = {
  pack: [1, 2], add: [2], remove: [2], update: [1, 2], outdated: [1], verify: [1], inspect: [2], search: [1, 2],
  info: [2], publish: [1, 2], yank: [2], registry: [1, 2], keygen: [2],
};
export const sharingSubcommands = new Set(Object.keys(sharingArity));
/** Extension subcommands that also work outside a project. */
export const projectlessSubcommands = new Set(["search", "info", "publish", "yank", "inspect", "keygen"]);

export const extensionHelp = [
  "Create and maintain runtime extensions: Story commands and UI Actions written in TypeScript or JavaScript.",
  "prismatix extension create <id> [--lang ts|js] [--side game|studio|both] [--command <id,...>] [--action <id,...>]",
  "    [--template command|screen|hud|effect|text-tag|native] [--native] [--dir <folder>] [--project <dir>] [--no-register]",
  "prismatix extension add-command <extension> <id> [--await] [--project <dir>]",
  "prismatix extension add-action <extension> <id> [--project <dir>]",
  "prismatix extension types [extension] [--project <dir>]",
  "prismatix extension build [extension] [--project <dir>]",
  "prismatix extension list [--project <dir>]",
  "prismatix extension data [extension] [--init] [--project <dir>]",
  "",
  "create writes <dir>/<id>.pxextension and its entry script (default dir Content/Extensions/<id>) and",
  "registers the manifest in the project's `extensions`; it never overwrites a file. TypeScript (the",
  "default) also writes tsconfig.json and prismatix-extension.d.ts, which types each handler's arguments",
  "from the manifest. Builds bundle main.ts with its imports (\"@prisx/prismatix-runtime\", relative files,",
  "pure-JavaScript npm packages) into main.js and report TypeScript errors as PXCLIEXT2001 warnings.",
  "A command or Action id without a dot gets the extension's namespace (`--command greet` in `my-fx`",
  "declares myFx.greet). <extension> is an extension id or its manifest path. add-command/add-action",
  "declare one more id and append a handler stub to the entry; types rewrites prismatix-extension.d.ts",
  "after a hand edit of the manifest. --json prints {created, updated, manifest, entry, extension}.",
  "--side studio creates a Studio-only extension and --side both adds a Studio side (a module PrismatiX Studio",
  "loads in a sandboxed frame; docs/studio-extensions.md). build bundles each Studio side's TypeScript source",
  "into its studio.entry; games never include it.",
  "--template starts from a TypeScript extension made for one purpose, which plays as created: command (a Story",
  "command whose value the Story stores), screen (a screen of its own that asks the player), hud (an always-on HUD",
  "element in the hud.corner slot), effect (a Stage effect: .pxeffect and HLSL), text-tag (a tag that moves each",
  "glyph) or native (a C library behind a named service, with PxPluginAbi.h and a CMakeLists.txt that builds it",
  "into native/<platform>/; --native is short for it). Its labels and words come in zh-TW, zh-CN, ja and en.",
];

export const sharingHelp = [
  "",
  "Sharing (docs/extensions-sharing.md):",
  "prismatix extension pack [extension] [--owner <owner>] [--output <dir>] [--include-source] [--signing-key <key.pem>]",
  "prismatix extension add <owner/name[@range] | ./file.pxext | https://.../file.pxext | npm:<package>[@range]>",
  "    [--yes] [--sha256 <hex>] [--registry <url>] [--allow-native] [--platform <list|all|host>]",
  "prismatix extension remove <owner/name>",
  "prismatix extension update [owner/name] [--to <range> | --reinstall] [--yes] [--platform <list>] [--allow-native]",
  "prismatix extension outdated | verify",
  "prismatix extension inspect <source> [--platform <list>]",
  "prismatix extension search [query] [--capability <name>] [--platform <platform>] [--page <n>]",
  "prismatix extension keygen <key.pem>              (a P-256 key that signs native libraries)",
  "prismatix extension info <owner/name>",
  "prismatix extension publish [file.pxext | extension] [--owner <owner>]   (token: PRISMATIX_REGISTRY_TOKEN)",
  "prismatix extension yank <owner/name@version> [--undo] [--reason <text>]",
  "prismatix extension registry [<url> | default | none]",
  "",
  "pack writes dist/extensions/<owner>-<name>-<version>.pxext from the extension's folder and its pxext.json",
  "(--owner creates pxext.json). add checks the package's SHA-256, form and engine range, shows what it may",
  "do and installs it into Extensions/<owner>/<name>/, registered and recorded in prismatix-extensions.lock;",
  "nothing in a package runs at install time. The registry is --registry, PRISMATIX_EXTENSION_REGISTRY or",
  "the project's settings[\"extensions.registry\"], else https://illyasviel.dev (\"none\" turns registries off).",
  "An extension with native libraries (docs/native-extensions.md) installs only with --allow-native, which",
  "accepts code that runs outside the sandbox; --platform picks the native packs to fetch (this computer's",
  "by default; or win32-x64, win32-arm64, linux-x64, linux-arm64, darwin-x64, darwin-arm64, android-arm64",
  "(an Android build), all). pack signs its libraries with --signing-key or PRISMATIX_EXTENSION_SIGNING_KEY.",
];

export const testHelp = [
  "Run journey scripts against a packaged QA Player through its QA IPC test interface.",
  "prismatix test [journey...] [--project <dir>] [--package <distribution> | --player <exe>]",
  "    [--output <dir>] [--timeout <ms>] [--data-root <dir>] [--working-directory <dir>] [--keep-data]",
  "",
  "Journeys are tests/journeys/*.ts|.js|.mjs of the project (all of them when none is named), or",
  "paths. Each exports `default async function (px, context)` (a module there without a default",
  "export is a helper the journeys import and is not run); px is the PrismatixTestClient that",
  "`import type {PrismatixTestClient} from \"@prisx/prismatix-cli/test\"` describes:",
  "  await px.click(\"Start\"); await px.waitFor({route: \"hud\", idle: true});",
  "  await px.jump(\"01_scene:label\"); await px.choose(0); await px.screenshot(\"choice.png\");",
  "The Player must be PrismatiXPlayerQA: pack with --player <build>/PrismatiXPlayerQA.exe. By default",
  "the package is dist/<project id>. Every journey starts a fresh Player with its own user data",
  "(kept on failure or with --keep-data). Screenshots with relative paths go to",
  "<output>/<journey> (default .prismatix/test-results). A journey fails when it throws, exceeds its",
  "time limit or the Player exits uncleanly, and when an extension's command, Action or listener",
  "threw (PXJS7001 in the Player log; `export const allowScriptErrors = true` accepts it); the",
  "report then shows the tail of the Player log. The",
  "limit is --timeout when given, else the journey's own `export const timeoutMs = 600_000`, else",
  "180000 ms. The exit code is 1 when any journey failed. A game that cannot start fails with the",
  "Player's own report (PXPLAYER5031, also `bootFailure` in --json), extension lines at their .ts source.",
  "Protocol: newline-delimited JSON {id, op, ...} -> {id, ok, result|error} on 127.0.0.1; operations",
  "state, controls, click, action, key, tap, input, bindings, uiData, variable, jump, advance,",
  "advanceUntil, choose, waitFor, screenshot, save, load, setting, route, resource, log, batch, quit, frames.",
];

// ---------------------------------------------------------------------------
// The commands, in the order of the command list.

const transcodeNote = [
  "With distribution.transcode in prismatix.json, PNG is stored as WebP and Ogg/WAV as Opus or",
  "Vorbis under the same paths; only new or changed media is encoded (cache: .prismatix/transcode-cache).",
  "  \"transcode\": {\"images\": {\"format\": \"webp\", \"quality\": 90}, \"audio\": {\"format\": \"opus\", \"bitrate\": 96},",
  "                \"exclude\": [\"Assets/UI/**\"]}   quality 1-100 or \"lossless\"; --no-transcode packs originals",
];

export const commands: readonly CommandSpec[] = [
  {
    name: "create", group: "start", project: "none",
    summary: "Create a new project with a starter story, title screen and pinned tools",
    usage: ["prismatix create [folder] [options]"],
    description: [
      "In a terminal, without a folder, create asks for the title, folder, template, resolution, language",
      "and package manager. Options you pass are not asked again; scripts, CI and --json never prompt.",
      "The project's tools install with the package manager that ran the CLI, else pnpm when it is",
      "installed, else npm, or the one --package-manager names.",
    ],
    examples: [
      ["prismatix create", "asks for everything"],
      ["prismatix create my-game --template adv", "also editable HUD, Save, Load, Settings and Backlog TSX"],
      ["prismatix create my-game --name \"My Game\" --locale zh-TW --width 1920 --height 1080", ""],
      ["prismatix create my-game --empty", "no sample character, backgrounds or story"],
    ],
    args: [{name: "folder", kind: "dir", optional: true}],
    options: [
      {name: "name", kind: "string", placeholder: "<title>", description: "The game's title"},
      {name: "id", kind: "string", placeholder: "<id>", description: "Project id (default: from the folder name)"},
      {name: "locale", kind: "string", placeholder: "<tag>", default: "zh-TW", description: "Story locale tag; it does not translate the template"},
      {name: "width", kind: "integer", placeholder: "<px>", default: "1280", range: [1, 16384],
        invalid: "--width must be an integer from 1 to 16384", description: "Screen width"},
      {name: "height", kind: "integer", placeholder: "<px>", default: "720", range: [1, 16384],
        invalid: "--height must be an integer from 1 to 16384", description: "Screen height"},
      {name: "template", kind: "string", placeholder: "<name>", choices: ["minimal", "adv"], default: "minimal",
        invalid: "--template must be minimal or adv", description: "adv also copies the stock screens as editable TSX"},
      {name: "empty", kind: "flag", description: "Start without the sample story, character and backgrounds"},
      {name: "placeholder-art", kind: "flag",
        description: "No art yet: built-in placeholder backgrounds (room, street, sky) and two mannequins with four expressions"},
      {name: "package-manager", kind: "string", placeholder: "<pm>", choices: ["pnpm", "npm"],
        invalid: "--package-manager must be npm or pnpm", description: "Install the project's tools with pnpm or npm"},
      runtime,
    ],
    seeAlso: ["dev", "add"],
  },
  {
    name: "dev", group: "check", project: "positional",
    summary: "Live Preview that rebuilds and replays the story after every save",
    whenToUse: "you are writing: each save shows up in the Preview window at once",
    usage: ["prismatix dev [project] [options]"],
    description: [
      "Watches the project and replays it in the Preview window after every successful edit. A syntax error",
      "keeps the last good version playing and shows the error. Nothing is packaged; Save and Load slots last",
      "until the next rebuild. Press Ctrl+C to stop.",
      "--json: stderr carries NDJSON records (event diagnostic, progress, dev.rebuild start/done,",
      "dev.preview start/exit, dev.watching); stdout carries the PreviewHost protocol.",
    ],
    examples: [
      ["prismatix dev", "the project in this folder"],
      ["prismatix dev my-game --at chapter2:120", "start at a line; also a label or Story/zh-TW/chapter2.pxstory:120",
        "exit 1: a project made by create has no chapter2 scene"],
      ["prismatix dev --route settings", "show a screen of the project instead of the title (eject ui settings first for a built-in one)",
        "exit 1: a project made by create has not ejected settings, and dev says to run eject ui settings"],
    ],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "at", kind: "string", placeholder: "<scene:line>", description: "Start at a scene, line or label and stay there across edits"},
      {name: "route", kind: "string", placeholder: "<route>", description: "Show this uiEntryPoints screen instead of the title (eject ui <route> makes one of a built-in screen)"},
      {name: "debounce", kind: "integer", placeholder: "<ms>", default: "150", range: [50, 10_000],
        invalid: "--debounce must be an integer from 50 to 10000", description: "Wait this long after a save before rebuilding"},
      {name: "once", kind: "flag", description: "Build, show once and exit (checks apply/play and shutdown)"},
      uiRegistry, runtime, previewHost,
    ],
    seeAlso: ["run", "validate", "help workflows"],
  },
  {
    name: "add", group: "start", project: "option",
    summary: "Add a character, a scene, the languages' fonts, another platform's runtime or the Web Player",
    usage: [
      "prismatix add character <alias> [--from <folder>] [--name <display name>]",
      "prismatix add scene <id> [--chapter <chapter-id>] [--title <title>]",
      "prismatix add fonts",
      "prismatix add platform <platform...|all> [--from <tarball|dir>]",
      "prismatix add platform --check",
      "prismatix add web-player [--from <tarball|dir>] [--check]",
    ],
    description: [
      "character: normal.png (or default/neutral) becomes the default expression; without --from the",
      "character has no sprite. scene: writes the scene for every locale and lists it in the story index",
      "(a project with a single Story file gets Story/story.pxindex, with that story as its first scene).",
      "fonts: gives every supported language its own font (Noto Sans TC, SC, JP or KR) in Content/Fonts and",
      "first in its fontChain; run it after adding a language.",
      "platform: installs other platforms' runtimes (@prisx/prismatix-native-<platform> at exactly this CLI's",
      "version) into .prismatix/platforms/ for pack --platform; --check lists what the project can pack for.",
      "web-player: adds @prisx/prismatix-web-player at exactly this CLI's version with the project's package",
      "manager, for pack --target web; --check only reports whether it is there.",
      "Both take the package from, in order: --from (its npm pack tarball, or a folder holding it; for",
      "platform also a runtime folder or .tar.gz), else a tarball beside those the project's package.json",
      "already references (file:); the npm registry, checked against its integrity; the GitHub Release",
      "v<version> of PrisX/PrismatiXEngine, checked against its SHA256SUMS (a Web Player from there is kept",
      "in vendor/prismatix/). PRISMATIX_NPM_REGISTRY and PRISMATIX_RELEASE_BASE replace the two addresses.",
    ],
    examples: [
      ["prismatix add character hero --from art/hero", ""],
      ["prismatix add scene chapter2 --chapter chapter-1 --title \"After school\"", ""],
      ["prismatix add platform linux-x64", "then pack --platform linux-x64",
        "skip: downloads that platform's runtime package from the npm registry"],
    ],
    subcommands: [
      {name: "character", summary: "Register a character from a folder of expression images", args: [{name: "alias", kind: "string"}]},
      {name: "scene", summary: "Add a scene to every locale and the story index", args: [{name: "id", kind: "string"}]},
      {name: "fonts", summary: "Give every language of the project its own font", args: []},
      {name: "platform", summary: "Install another desktop platform's runtime for pack --platform",
        args: [{name: "platform", kind: "string", variadic: true, optional: true, choices: [...desktopPlatformNames, "all"]}]},
      {name: "web-player", summary: "Add @prisx/prismatix-web-player for pack --target web", args: []},
    ],
    usageError: "Use prismatix add character <alias> [--from <folder>], prismatix add scene <id>, prismatix add fonts, " +
      "prismatix add web-player [--check] or prismatix add platform <platform>",
    options: [
      project(),
      {name: "from", kind: "path", placeholder: "<path>", description: "character: folder of expression images; platform, web-player: package tarball or its folder (platform: or a runtime)"},
      {name: "name", kind: "string", placeholder: "<name>", description: "character: display name (default: the alias capitalized)"},
      {name: "chapter", kind: "string", placeholder: "<chapter-id>", description: "scene: chapter of the story index to list it in"},
      {name: "title", kind: "string", placeholder: "<title>", description: "scene: its title"},
      {name: "check", kind: "flag", description: "platform, web-player: only report what is installed"},
    ],
    rules: [
      {kind: "check", test: ({positional, flags}) => positional[0] === "platform" && positional.length === 1 && !flags.has("check")
        ? `Use prismatix add platform <${desktopPlatformNames.join("|")}|all> [--from <tarball|dir>], ` +
          "or prismatix add platform --check to list what is installed" : undefined},
      {kind: "check", test: ({positional}) => positional[0] === "platform" && positional.length > 1
        ? checkPlatformList(positional.slice(1)).error : undefined},
      {kind: "check", test: ({positional, values}) => positional[0] === "platform" && values.has("from") && positional.length !== 2
        ? "--from installs exactly one platform" : undefined},
      {kind: "requires", option: "check", requires: {subcommand: ["web-player", "platform"]},
        message: "--check only applies to add web-player and add platform"},
    ],
    seeAlso: ["eject", "import"],
  },
  {
    name: "eject", group: "start", project: "option",
    summary: "Copy a built-in Player screen into the project as editable TSX",
    usage: ["prismatix eject ui <title|hud|backlog|save|load|gallery|settings|video|all> [--force]"],
    description: [
      "Writes Content/UI/<Route>.tsx, scaled to the project's resolution, and registers it in uiEntryPoints.",
      "It lowers to exactly the built-in screen, so you restyle from a working screen.",
    ],
    examples: [["prismatix eject ui hud", ""], ["prismatix eject ui all --force", "overwrite earlier copies"]],
    subcommands: [{name: "ui", summary: "Copy a stock screen as TSX",
      args: [{name: "route", kind: "string", choices: [...builtinRouteNames, "all"]}]}],
    usageError: "Use prismatix eject ui <route|all>",
    options: [project(), {name: "force", kind: "flag", short: "f", description: "Overwrite a screen ejected before"}, runtime],
  },
  {
    name: "import", group: "start", project: "import",
    summary: "Convert another engine's game or a writers' Markdown draft into Story",
    usage: [
      "prismatix import artemis <extracted-game> [project] [--config <file>] [--long-forms]",
      "prismatix import screenplay <draft.md | https://...> [project] [--config <file>]",
      "prismatix import kag <data-folder> [project] [--config <file>] [--encoding <name>]",
      "prismatix import renpy <game-folder> [project] [--config <file>]",
      "prismatix import psd <file.psd> [project] --character <alias> [--name <display name>] [--folder <dir>]",
    ],
    description: [
      "artemis: <extracted-game> holds script/*.ast and system/table/list_windows.tbl. The project's",
      "assets.original folder (default Assets/Original) must already mirror the game's image/, sound/ and",
      "movie files. Game-specific tables come from <project>/artemis-import.json; stock tags need none.",
      "Writes Story/<locale>/*.pxstory with .pxids.json sidecars, the story index, Characters/, layered",
      "portraits, the game catalog, prismatix.json characters/storyAssets and a conversion report.",
      "Re-running keeps earlier save IDs when only command spellings changed; --long-forms spells every",
      "argument by name, as the first importers did.",
      "",
      "screenplay: a heading per scene, a speaker tag before what someone says, ~~cut passages~~ dropped.",
      "Names map to character aliases and staging is inserted before the line whose text it names; both",
      "come from <project>/screenplay-import.json. Each scene ends with [jump scene=next]. Re-import after",
      "the writers edit the draft: a save on an unchanged line keeps resuming.",
      "",
      "kag: <data-folder> is a KiriKiri game's extracted data folder (scenario/*.ks, bgimage/, fgimage/,",
      "bgm/, ...). Scripts may be Shift_JIS, UTF-8 or UTF-16; --encoding overrides the guess. Macros are",
      "expanded, the media the scripts name are copied to Assets/KAG, speakers become characters.",
      "renpy: <game-folder> is a Ren'Py project's game/ folder with its .rpy sources (no .rpyc or .rpa).",
      "Labels, menus, characters, images, audio and tl/<language> translations become scenes and locales.",
      "Both keep TJS/Python they cannot translate as marked comments and list it, with approximations and",
      "missing or unreadable media, in the conversion report. Settings: <project>/<format>-import.json.",
      "",
      "psd: a layered character PSD becomes layered portraits: groups named *name are sets (one option",
      "shows at a time), the *face set holds the expressions, every outfit x face combination is a",
      ".pxportrait in Assets/Characters/<alias> (or --folder) with its layers as PNG, and the character",
      "file lists them (the PSD's visible options are the default). #name layers are left out. Running",
      "it again after the PSD changes rewrites what it wrote. See docs/psd-sprites.md.",
    ],
    subcommands: [
      {name: "artemis", summary: "Convert an extracted Artemis game",
        args: [{name: "extracted-game", kind: "dir"}, {name: "project", kind: "dir", optional: true}]},
      {name: "screenplay", summary: "Turn a writers' Markdown draft into scenes",
        args: [{name: "draft", kind: "path"}, {name: "project", kind: "dir", optional: true}]},
      {name: "kag", summary: "Convert a KiriKiri KAG3 game's scenarios and media",
        args: [{name: "data-folder", kind: "dir"}, {name: "project", kind: "dir", optional: true}]},
      {name: "renpy", summary: "Convert a Ren'Py game's .rpy scripts, images and translations",
        args: [{name: "game-folder", kind: "dir"}, {name: "project", kind: "dir", optional: true}]},
      {name: "psd", summary: "Make a character's layered portraits from a layered PSD",
        args: [{name: "file.psd", kind: "path"}, {name: "project", kind: "dir", optional: true}]},
    ],
    usageError: "Use prismatix import <format> <source> [project]; quote paths containing spaces",
    options: [
      {name: "config", kind: "path", placeholder: "<file>", description: "Import settings (default <project>/<format>-import.json)"},
      {name: "long-forms", kind: "flag", description: "artemis: spell every command argument by name"},
      {name: "encoding", kind: "string", placeholder: "<name>", description: "kag: script encoding (shift_jis, utf-8, utf-16le; default: detected)"},
      {name: "character", kind: "string", placeholder: "<alias>", description: "psd: the character's Story alias"},
      {name: "name", kind: "string", placeholder: "<display name>", description: "psd: a new character's display name (default: the alias)"},
      {name: "folder", kind: "path", placeholder: "<dir>", description: "psd: where pictures and portraits go (default Assets/Characters/<alias>)"},
    ],
  },
  {
    name: "validate", group: "check", project: "positional",
    summary: "Check Story, UI, catalog and resources",
    usage: ["prismatix validate [project] [options]"],
    description: [
      "Prints {valid, engineVersion, project, resourceFiles, ...} on stdout when the project is valid;",
      "diagnostics go to stderr. --target also checks the extensions against a build target, as pack does.",
      "New Story lines without a save ID are a warning here (and in dev); pack and release need them:",
      "run prismatix ids --sync --write first. --strict-ids makes them an error, as pack does (for CI).",
      "A missing background or character picture is an error, as in pack; --placeholder-images makes it",
      "a warning (dev and run --dev always warn and draw a labelled stand-in).",
      "It writes only its Story cache under .prismatix/cache.",
    ],
    examples: [["prismatix validate", ""], ["prismatix validate my-game --target android", ""],
      ["prismatix validate my-game --strict-ids", ""]],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      targetOption,
      {name: "platform", kind: "string", placeholder: "<list>", repeatable: true,
        description: "With --target desktop: the desktop platforms to check native extensions for"},
      {name: "strict-ids", kind: "flag",
        description: "Story lines without a saved ID are errors, as in pack and release"},
      {name: "placeholder-images", kind: "flag",
        description: "Missing pictures are warnings, as in dev (an editor's check, not for a release)"},
      uiRegistry, runtime,
    ],
    rules: [{kind: "requires", option: "platform", requires: {option: "target", equals: "desktop"},
      message: "validate --platform requires --target desktop"}],
    seeAlso: ["dev", "build"],
  },
  {
    name: "build", group: "check", project: "positional",
    summary: "Build a playable game folder for this computer (or only the compiled artifact)",
    whenToUse: "you want a game folder to play or hand over on this kind of computer",
    usage: ["prismatix build [project] [options]", "prismatix build [project] --artifact-only [--output <dir>]"],
    description: [
      "Writes a desktop distribution (Player, game content and its libraries) in dist/<project id>; players",
      "need neither Node.js nor the SDK. --artifact-only writes just the compiled game (default",
      ".prismatix/build) for a later pack --artifact. With --provisional-ids, Story lines without a",
      "saved ID get temporary ones (a warning) for a Preview; pack refuses that artifact. With",
      "--placeholder-images, a missing picture is a labelled stand-in (a warning) for a Preview; pack,",
      "release and create-overlay refuse that artifact too.",
      "--pseudo-localize shows every Story line, option and UI string accented and about 40% longer in",
      "every language, so text that overflows its box shows before anything is translated.",
      "",
      ...transcodeNote,
    ],
    examples: [
      ["prismatix build", ""],
      ["prismatix build my-game --output \"release/First Light\"", ""],
      ["prismatix build --artifact-only -o .prismatix/artifact", ""],
    ],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "artifact-only", kind: "flag", description: "Write only the compiled game, not a distribution"},
      {name: "provisional-ids", kind: "flag",
        description: "With --artifact-only: temporary save IDs for unsynced Story lines (development only)"},
      {name: "placeholder-images", kind: "flag",
        description: "With --artifact-only: labelled stand-ins for missing pictures (development only)"},
      {name: "pseudo-localize", kind: "flag",
        description: "Every language shows accented, 40% longer text, to find lines that overflow (testing only)"},
      ...distributionOptions,
    ],
    rules: [...artifactOnlyRules, artifactRule,
      {kind: "requires", option: "provisional-ids", requires: "artifact-only",
        message: "--provisional-ids requires --artifact-only: a distribution needs every save ID"},
      {kind: "requires", option: "placeholder-images", requires: "artifact-only",
        message: "--placeholder-images requires --artifact-only: a distribution needs every picture"}],
    seeAlso: ["run", "pack", "release", "help workflows"],
  },
  {
    name: "run", group: "check", project: "positional",
    summary: "Build the game and start the real Player (--dev: fast, for this computer)",
    whenToUse: "you want the real Player: --dev to play here, --at to open a line, alone to play the full build",
    usage: [
      "prismatix run [project] [options]",
      "prismatix run [project] --dev [--json]                 an editor's Play button",
      "prismatix run [project] --at <scene|scene:line|scene:label|Story/file.pxstory:line> [--json]",
      "prismatix run [project] --dev --reuse [--at <position>]   reload the game a dev run left open",
    ],
    description: [
      "Without --dev, run builds a full distribution in dist/<project id> (as build does) and starts it.",
      "",
      "--dev compiles into <project>/.prismatix/run-artifact and starts the Player from <project>/.prismatix/run",
      "without packing: that folder holds only the Player and its manifest (Packager looseContent), and the",
      "Player reads the compiled game from the artifact and every image, sound and font from the project",
      "folder (PRISMATIX_CONTENT_FALLBACK). The Packager does not validate again what the build just compiled.",
      "When nothing changed since the last run the previous one is kept and the game starts at once. An --output",
      "inside <project>/.prismatix implies --dev. Dev packages are for this machine only: they never record",
      "release lineage and do not run on their own. A dev game keeps saves, settings and progress of its own,",
      "apart from the shipped game's. --pack-media packs everything into archives instead, as a distribution",
      "does (without compression unless --compression says so), and then uses the shipped game's saves.",
      "When no file the last --dev build read has changed (sizes and times, and the folders it looked into),",
      "the build is skipped and the game starts from the existing artifact. --prepare builds without starting",
      "the game, so an editor can bring Play up to date after a save and the next run starts at once.",
      "--at opens the real game at a Story position (implies --dev): the Player skips its splashes and title",
      "and replays the story there at once, choosing the options that lead there, so background, characters,",
      "music and variables are what playing there shows. A scene reached only from a screen (a chapter menu)",
      "is replayed from its own first line; when nothing reaches the line, PXCLI1315 says why and the scene",
      "plays from its first line.",
      "The game closes when this command exits or is killed (PRISMATIX_EXIT_WITH_PROCESS), so an editor's",
      "Stop needs only to end this process.",
      "A --dev game stays reachable for this project's next dev run (a loopback development session that",
      "only a development package opens, guarded by a secret in .prismatix/play-session.json). --reuse",
      "reloads that game in its own process with what this run built and opens it at --at, which skips",
      "starting a Player; it starts a new one when no game is open or the change needs one (another",
      "resolution, graphics tier, effects or native extensions, or a new Player build). --reuse-only never",
      "starts one: it exits with 3 instead. --keep-open: closing the window hides the game until the next",
      "--reuse. --prepare leaves an open game's package alone.",
      "--debug <file>: a JSON array of Story debug requests (setBreakpoints, setWatches; docs/studio-preview.md,",
      "Story debugger) the game applies before its story's first line runs, so a breakpoint on that line stops;",
      "with --reuse they are sent with the reload. The debugger then answers on the development session (ops",
      "debug and debugEvents) and keeps its breakpoints through later reloads.",
      "--json: stderr is NDJSON: event diagnostic, progress, run.build start/done (output, retained,",
      "    durationMs), run.player start (pid, qa)/exit (pid, exitCode)/hidden/shown, run.reuse",
      "    done (durationMs, timeline)/unavailable (reason) and run.at (reached, line, branchPath, timeline:",
      "    the Player's steps in ms up to the first frame at the line).",
    ],
    examples: [
      ["prismatix run --dev", "build quickly and play on this computer", "skip: starts the game in a window"],
      ["prismatix run --at chapter2:after_school", "open the real game at a label", "skip: starts the game in a window"],
      ["prismatix run", "build the full distribution and play it", "skip: starts the game in a window"],
    ],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "dev", kind: "flag", description: "Fast build for this computer in .prismatix/run; media stays in the project"},
      {name: "at", kind: "string", placeholder: "<scene:line>", description: "Open the game at a Story position (implies --dev)"},
      {name: "random-seed", kind: "string", placeholder: "<n>",
        description: "Start random() and chance() (and extensions' ctx.random) from this seed, for a reproducible run"},
      {name: "pack-media", kind: "flag", description: "With --dev: pack media into archives as a distribution does"},
      {name: "prepare", kind: "flag", description: "With --dev: build without starting the game"},
      {name: "reuse", kind: "flag", description: "With --dev: reload the game a dev run left open instead of starting one"},
      {name: "reuse-only", kind: "flag", description: "Like --reuse, but never start a game: exit 3 when none can reload"},
      {name: "keep-open", kind: "flag", description: "With --dev: closing the window hides the game for the next --reuse"},
      {name: "debug", kind: "path", placeholder: "<file>",
        description: "With --dev: Story debug requests (breakpoints, watches) applied before the first line runs"},
      ...distributionOptions,
    ],
    rules: [artifactRule],
    seeAlso: ["dev", "build", "help workflows"],
  },
  {
    name: "test", group: "check", project: "none",
    summary: "Run journey scripts against a packaged QA Player",
    usage: ["prismatix test [journey...] [options]"],
    description: testHelp.slice(3),
    examples: [
      ["prismatix test", "every tests/journeys/* script", "skip: plays the journeys in the QA Player's window"],
      ["prismatix test tests/journeys/choice.ts --keep-data", "", "skip: plays the journeys in the QA Player's window"],
    ],
    args: [{name: "journey", kind: "path", optional: true, variadic: true}],
    options: [
      project(),
      {name: "package", kind: "dir", placeholder: "<dir>", description: "The QA distribution (default dist/<project id>)"},
      {...player, description: "PrismatiXPlayerQA executable to run instead of a package"},
      output("Where screenshots go (default .prismatix/test-results)"),
      {name: "timeout", kind: "integer", placeholder: "<ms>", description: "Time limit per journey (default 180000)"},
      {name: "data-root", kind: "dir", placeholder: "<dir>", description: "Share one user-data folder between journeys"},
      {name: "working-directory", kind: "dir", placeholder: "<dir>", description: "The Player's working folder"},
      {name: "keep-data", kind: "flag", description: "Keep each journey's user data"},
    ],
  },
  {
    name: "ids", group: "check", project: "positional",
    summary: "Write or check the stable save identities of Story lines",
    usage: ["prismatix ids [project] [--check | --write [--replace-ids] [--accept-removals]]",
      "prismatix ids [project] --sync [--write] [--accept-removals]"],
    description: [
      "Every executable Story line has a stable ID so saves keep loading across releases. --write moves",
      "[id] lines into the .pxids.json file beside the Story (made if missing). --sync reviews the files",
      "after adding or removing lines (a dry run unless --write). Lines rewritten while others were added or",
      "removed (a Story replaced as a whole) cannot keep their old IDs: --sync --write --accept-removals gives",
      "them new ones. validate and dev only warn about lines without IDs; pack and release fail until",
      "--sync --write has run.",
    ],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "check", kind: "flag", description: "Fail when identities are missing or stale"},
      {name: "write", kind: "flag", description: "Write the identities"},
      {name: "sync", kind: "flag", description: "Update external identity maps after editing lines"},
      {name: "accept-removals", kind: "flag", description: "With --write: accept removed lines (and new IDs for lines too rewritten to pair up)"},
      {name: "replace-ids", kind: "flag", description: "With --write: an [id] wins over the ID the file already gives its line"},
      {name: "document-id", kind: "string", placeholder: "<id>", description: "Document id the identities belong to"},
      {name: "backup", kind: "path", placeholder: "<dir>", description: "Where to keep the replaced files"},
    ],
  },
  {
    name: "l10n", group: "check", project: "option",
    summary: "Translate by line ID: export for translators, import, status",
    whenToUse: "the game gets another language: translators work on a CSV or XLIFF file, never on the Story",
    usage: ["prismatix l10n add <locale>",
      "prismatix l10n export [--locale <locale>] [--format csv|xliff|xliff2] [--output <file>] [--no-record]",
      "prismatix l10n import <file> [--locale <locale>] [--check] [--clear-empty]",
      "prismatix l10n status [--locale <locale>] [--json]", "prismatix l10n units [--locale <locale>] [--only <which>]"],
    description: [
      "Every Story line, choice option, caption, notice, greyed-out option's reason (<line ID>.reason),",
      "character name (character.<alias>) and UI string is one unit, keyed by its line ID (prismatix ids). export",
      "writes them with the speaker, the lines around each, its choice menu, the screen's character limit and",
      "its state: translated, stale (the source changed since; the old translation and source are given) or",
      "missing, and whether it changed since the last export. Tags and placeholders ({name}, [b], [if ...]) are",
      "protected codes in XLIFF; a CSV shows them as written. --format xliff is XLIFF 1.2 (OmegaT, Trados, memoQ,",
      "Crowdin, Weblate), xliff2 is XLIFF 2.0. import checks each line (its ID, every placeholder and condition",
      "kept, no new tag, tags closed in order, the character limit) and stores the good ones in",
      "Content/Localization/<locale>.json; a line whose ID changed is found by its text. The game shows a line",
      "without a translation in the source language. An empty translation leaves a line as it is; with",
      "--clear-empty it removes the line's translation. units prints every unit with its source, translation",
      "and state as JSON and writes nothing; export --no-record writes the file without marking it as the",
      "last export (for editors).",
    ],
    examples: [["prismatix l10n add ja", ""], ["prismatix l10n export --locale ja", ""],
      ["prismatix l10n import translations/ja.csv", ""], ["prismatix l10n status --json", ""]],
    subcommands: [
      {name: "add", summary: "Add a language to translate into", args: [{name: "locale", kind: "string"}], counts: [2]},
      {name: "export", summary: "Write the lines for translators", args: [], counts: [1]},
      {name: "import", summary: "Check and store a translated file", args: [{name: "file", kind: "path"}], counts: [2]},
      {name: "status", summary: "Count translated, stale and missing lines", args: [], counts: [1]},
      {name: "units", summary: "Print every unit with its translation and state as JSON; writes nothing", args: [], counts: [1]},
    ],
    usageError: "Use prismatix l10n add <locale> | export | import <file> | status | units; see prismatix l10n --help",
    options: [
      project(),
      {name: "locale", kind: "string", placeholder: "<locale>", description: "The language (default: the only one besides the source)"},
      {name: "format", kind: "string", placeholder: "<format>", choices: ["csv", "xliff", "xliff2"],
        description: "export: csv, xliff (1.2) or xliff2 (default from --output, else csv)"},
      output("export: the file to write (default translations/<locale>.csv)", "<file>"),
      {name: "only", kind: "string", placeholder: "<which>", choices: ["all", "missing", "changed"],
        description: "export, units: every line (default), the untranslated and stale ones, or those and the changed ones"},
      {name: "check", kind: "flag", description: "import: check the file and write nothing"},
      {name: "clear-empty", kind: "flag", description: "import: an empty translation removes the line's translation"},
      {name: "no-record", kind: "flag", description: "export: do not mark this as the last export (changed-since marks stay)"},
      {name: "fail-under", kind: "string", placeholder: "<percent>", description: "status: exit 1 when a language is less translated"},
    ],
    seeAlso: ["ids", "voice"],
  },
  {
    name: "voice", group: "check", project: "option",
    summary: "Voice scripts per character and a check of the recordings",
    whenToUse: "lines are being recorded: what each actor reads, which file each line expects, what is missing",
    usage: ["prismatix voice script [--locale <locale>] [--character <id>] [--format csv|html] [--output <file>]",
      "prismatix voice check [--locale <locale>] [--all] [--json]"],
    description: [
      "A line plays the file named by its line ID: Content/Audio/Voice/<line ID>.ogg (.opus, .wav or .mp3), or a",
      "language's own set in Content/Audio/Voice/<locale>/, which falls back to the first set line by line. script",
      "lists each character's lines with the line before, `; voice:` notes written above a line, and the file to",
      "record (html: a page to print). check reports lines of voiced characters without a recording, files that",
      "belong to no line, a line with two files, and recordings that are silent, clip, start or end with long",
      "silence or differ in sample rate (WAV in full; Ogg and Opus by their header).",
    ],
    examples: [["prismatix voice script --format html", ""], ["prismatix voice check --json", ""]],
    subcommands: [
      {name: "script", summary: "Write the voice script", args: [], counts: [1]},
      {name: "check", summary: "Check the recordings against the lines", args: [], counts: [1]},
    ],
    usageError: "Use prismatix voice script | check; see prismatix voice --help",
    options: [
      project(),
      {name: "locale", kind: "string", placeholder: "<locale>", description: "The language's voice set (default: the source language's)"},
      {name: "character", kind: "string", placeholder: "<id>", description: "script: one character's lines"},
      {name: "format", kind: "string", placeholder: "<format>", choices: ["csv", "html"], description: "script: csv (default) or html"},
      output("script: the file to write (default translations/voice-script.csv)", "<file>"),
      {name: "narration", kind: "flag", description: "script: narration too"},
      {name: "all", kind: "flag", description: "check: expect every speaking line recorded, and exit 1 when one is not"},
    ],
    seeAlso: ["l10n"],
  },
  {
    name: "format", group: "check", project: "none",
    summary: "Lay out Story files: indent each choice option's lines under it",
    usage: ["prismatix format [file-or-folder...] [--check]"],
    description: [
      "Indentation means nothing to Story; format writes it so the structure shows: the lines of an option's",
      "body two spaces deeper than the option, everything else at its choice's depth. Only leading whitespace",
      "changes: text, comments, blank lines and line endings stay, save identities and the compiled game do",
      "not change, and the .pxids.json sidecars are not touched. Without files: every .pxstory of the project",
      "in this folder (or --project). --check changes nothing and exits 1 when a file is not formatted.",
    ],
    examples: [["prismatix format", ""], ["prismatix format Story/main.pxstory --check", ""]],
    args: [{name: "file", kind: "path", optional: true, variadic: true}],
    options: [
      project(),
      {name: "check", kind: "flag", description: "Change nothing; exit 1 when a file is not formatted"},
    ],
    seeAlso: ["validate"],
  },
  {
    name: "ui", group: "check", project: "ui",
    summary: "Compile one TSX screen or component the way build does, for editors",
    usage: ["prismatix ui compile <file.tsx> --json [--project <dir>] [--kind scene|component] [--no-typecheck | --typecheck-only]"],
    description: [
      "Prints {valid, path, kind, typescript, typeChecked, evaluated, document, documentIdentity, nodes: [{index, id,",
      "name, span, identity}], diagnostics, dependencies}: the canonical UI document; how its id was derived",
      "(documentIdentity {id, basis: uuid|id|stableId|key|name, authored {id, stableId, key}}: basis uuid is",
      "an authored id kept, the others derive it); each node's JSX element span and how its id was derived;",
      "the TypeScript version that checked it. --typecheck-only checks without running the screen;",
      "--no-typecheck runs it without TypeScript's check (a build always does both).",
    ],
    subcommands: [{name: "compile", summary: "Compile a TSX file", args: [{name: "file", kind: "path"}]}],
    usageError: "Use prismatix ui compile <file.tsx> [--project <dir>]; quote paths containing spaces",
    options: [project("The project (default: the nearest folder above the file with prismatix.json)"),
      {name: "kind", kind: "string", placeholder: "<kind>", choices: ["scene", "component"], description: "What the file defines"},
      {name: "no-typecheck", kind: "flag", description: "Run the screen without TypeScript's type check"},
      {name: "typecheck-only", kind: "flag", description: "Type-check the screen without running it"}],
    rules: [{kind: "conflicts", options: ["no-typecheck", "typecheck-only"],
      message: "--no-typecheck and --typecheck-only cannot be combined"}],
  },
  {
    name: "release", group: "ship", project: "positional",
    summary: "Validate, build, pack and verify a release in one step",
    whenToUse: "you ship a version: after packing it checks every archive and resource it wrote",
    usage: ["prismatix release [project] [options]"],
    description: [
      "What you ship: a verified distribution in dist/<project id>, with the release recorded in",
      ".prismatix-release/lineage.json. Saves of every earlier release of the game load in it.",
      "Defaults for --output, --compression and --archive-shards come from prismatix.json distribution.",
      "distribution.signing signs it (Windows Authenticode, macOS Developer ID and notarization); --no-sign skips that.",
    ],
    examples: [["prismatix release", ""], ["prismatix release my-game -o \"release/First Light\"", ""]],
    args: [{name: "project", kind: "dir", optional: true}],
    options: distributionOptions.filter((option) => option.name !== "artifact"),
    rules: [],
    seeAlso: ["pack", "build", "create-overlay", "help workflows"],
  },
  {
    name: "licenses", group: "ship", project: "option",
    summary: "List what the game ships under a licence and whether its Licenses screen shows it",
    whenToUse: "before you sell or share a game: fonts, extensions, art, codecs and the Licenses screen at a glance",
    usage: ["prismatix licenses [--project <dir>] [--json]"],
    description: [
      "The engine's notices, starter art, the PrismatiX logo, fonts, extensions, licence assets, and every",
      "movie and sound with its codecs, by the rules release applies. Coverage: shown (on the Licenses",
      "screen), missing (release warns PXCLI1233/PXCLI1234), author (a codec such as H.264 or AAC may need",
      "a patent licence: the game author's responsibility) or free. --json prints one",
      "PrismatiXLicenceInventory object (docs/shipping.md, Licences and media formats).",
    ],
    examples: [["prismatix licenses --project my-game", ""],
      ["prismatix licenses --project my-game --json", "the same as one JSON object, for tools"]],
    options: [project()],
    seeAlso: ["release"],
  },
  {
    name: "pack", group: "ship", project: "positional",
    summary: "Package a game for desktop platforms, Android or the web",
    whenToUse: "you need other platforms, a .zip to upload, Android, iOS or the web",
    usage: [
      "prismatix pack [project] [--artifact <dir>] [--output <dir>]",
      "prismatix pack [project] --artifact <dir> --check [--verify-media]",
      "prismatix pack [project] --platform <platform|all>[,...] [--archive]",
      "prismatix pack [project] --target android --android-player <arm64-v8a dir> [--debug]",
      "prismatix pack [project] --target ios --ios-player <ios/shipped dir>",
      "prismatix pack [project] --target web [--web-renderer webgl2|webgpu]",
    ],
    description: [
      "Without --artifact, pack builds first. --platform packs for other desktop platforms too: it compiles",
      "once, then writes <output>/<platform> (default dist/<platform>) for each; --platform may repeat.",
      "Another platform's runtime comes from `prismatix add platform <platform>`. --archive also writes",
      "<name>-<platform>.zip (.tar.gz for Linux) beside each folder; a macOS or Linux pack made on Windows",
      "always gets one, since only the archive keeps the executable bit. macOS .apps are signed ad hoc",
      "(codesign on a Mac, rcodesign elsewhere) or with PRISMATIX_MACOS_P12 by Developer ID.",
      "distribution.signing signs your game: Windows with signtool or osslsigncode (any host) and the",
      "certificate in PRISMATIX_WINDOWS_PFX, macOS with your codesign identity and notarytool on a Mac.",
      "Secrets only ever come from the environment; --no-sign skips signing for a test build.",
      "--target android writes an APK, plus an AAB when distribution.android.keystore is set; it needs",
      "JAVA_HOME (JDK 17+), Gradle 8.9+ and an Android SDK with platform 35 (ANDROID_HOME). Experimental.",
      "--target ios (experimental, on a Mac with Xcode) makes <name>.app from the prebuilt iOS Player",
      "(--ios-player), and <name>.ipa for devices, signed with distribution.signing.ios when set.",
      "--target web exports the WASM Player (webgl2 by default, or webgpu) with the project's",
      "@prisx/prismatix-web-player (prismatix add web-player) unless --web-player names another. Experimental.",
      "",
      ...transcodeNote,
    ],
    examples: [
      ["prismatix pack --platform all --archive", "every desktop platform, zipped",
        "skip: needs every other platform's runtime (prismatix add platform, from the npm registry)"],
      ["prismatix pack --artifact .prismatix/artifact --check", "validate without writing a distribution"],
      ["prismatix pack -t web", "browser version (docs/web-export.md)",
        "skip: needs the Web Player, which prismatix add web-player downloads"],
    ],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      targetOption,
      {name: "platform", kind: "string", placeholder: "<list>", repeatable: true,
        description: `Desktop platforms to pack for (${desktopPlatformNames.join(", ")}, all)`},
      {name: "archive", kind: "flag", description: "Also write a .zip (.tar.gz for Linux) of each platform folder"},
      {name: "check", kind: "flag", description: "Validate the artifact as packing would, without writing"},
      {name: "verify-media", kind: "flag", description: "With --check: also decode every image and sound"},
      ...distributionOptions,
      {name: "android-player", kind: "dir", placeholder: "<dir>", description: "Android: the prebuilt arm64-v8a Player"},
      {name: "gradle", kind: "path", placeholder: "<file>", description: "Android: the Gradle executable"},
      {name: "android-sdk", kind: "dir", placeholder: "<dir>", env: "ANDROID_HOME", description: "Android: the Android SDK"},
      {name: "debug", kind: "flag", description: "Android: a debug APK even when a release keystore is set"},
      {name: "ios-player", kind: "dir", placeholder: "<dir>", description: "iOS: the prebuilt Player (out/build/<preset>/ios/shipped)"},
      {name: "web-player", kind: "dir", placeholder: "<dir>", description: "Web: a WASM Player folder to use"},
      {name: "web-renderer", kind: "string", placeholder: "<renderer>", choices: webRendererNames, default: "webgl2",
        invalid: "--web-renderer must be webgl2 or webgpu", description: "Web: the renderer"},
      {name: "web-package", kind: "dir", placeholder: "<dir>", description: "Web: export this desktop distribution instead of packing one"},
      {name: "ffmpeg", kind: "path", placeholder: "<file>", description: "Web: ffmpeg for movie conversion"},
    ],
    rules: [
      ...packCheckRules,
      ...["web-player", "web-renderer", "web-package", "ffmpeg"].map((option): Rule =>
        ({kind: "requires", option, requires: web, message: `--${option} requires --target web`})),
      {kind: "conflicts", options: ["check", "target"], when: web, message: "--check cannot be combined with --target web"},
      ...["android-player", "gradle", "android-sdk", "debug"].map((option): Rule =>
        ({kind: "requires", option, requires: android, message: `--${option} requires --target android`})),
      {kind: "conflicts", options: ["check", "target"], when: android, message: "--check cannot be combined with --target android"},
      {kind: "requires", option: "ios-player", requires: ios, message: "--ios-player requires --target ios"},
      {kind: "conflicts", options: ["check", "target"], when: ios, message: "--check cannot be combined with --target ios"},
      ...["platform", "archive"].map((option): Rule => ({kind: "requires", option,
        requires: {not: {option: "target", equals: ["web", "android", "ios"]}},
        message: "--platform and --archive apply to desktop packs (--target desktop)"})),
      artifactRule,
    ],
    seeAlso: ["build", "release", "add", "help workflows"],
  },
  {
    name: "publish", group: "ship", project: "option",
    summary: "Build the web version to upload: checked and zipped for itch.io or any static host",
    whenToUse: "the game is ready for players and you will host it on the web (itch.io, GitHub Pages, any static host)",
    usage: [
      "prismatix publish web [--project <dir>] [--output <dir>] [--zip <file>] [--serve [--port <n>]] [--json]",
      "prismatix publish web --from <web build> --serve [--no-headers]   try the exact folder you will upload",
    ],
    description: [
      "web: builds the web version (as pack --target web, into dist/web), checks it for hosting and writes",
      "dist/<game id>-web.zip with index.html at its root. It reports the size, what makes it heavy (fonts,",
      "movies) with what to do, whether itch.io takes it as an HTML5 game (at most 1,000 files, 500 MB, no file",
      "over 200 MB; PXCLI1825 names what is too big) and checks the licences and notices a web build must carry",
      "(PXCLI1827 otherwise). The folder works as it is on itch.io (upload the .zip), GitHub Pages (it has",
      ".nojekyll), Netlify and Cloudflare Pages (they read its _headers) or any static host: paths are",
      "relative and the game needs no SharedArrayBuffer or special headers. --from checks and zips an existing",
      "web build instead of building. --serve then serves the folder on http://127.0.0.1:<port>/ (8080, else a",
      "free port when 8080 cannot be used; a --port that cannot be used fails, PXCLI1828) until stopped;",
      "--no-headers serves it as GitHub Pages and itch.io do, without _headers.",
      "Nothing goes online: you upload the .zip or the folder yourself; docs/publishing.md walks through",
      "itch.io's settings and the other hosts.",
      "--json: stdout is one result object; stderr has progress records: web-build (PXCLI1820), web-check",
      "(PXCLI1821, sizes), web-zip (PXCLI1822, current/total bytes) and serve (PXCLI1823, url; requestedPort",
      "and portProblem when another port was used).",
    ],
    examples: [
      ["prismatix publish web", "the web version and its .zip, checked for itch.io",
        "skip: needs the Web Player, which prismatix add web-player downloads"],
      ["prismatix publish web --from dist/web --serve", "play the exact folder you will upload",
        "skip: serves until stopped"],
    ],
    subcommands: [
      {name: "web", summary: "Build, check and zip the web version (--serve to try it)", args: []},
    ],
    usageError: "Use prismatix publish web",
    options: [
      project(),
      ...distributionOptions,
      {name: "zip", kind: "path", placeholder: "<file>", description: "web: where to write the .zip (default dist/<game id>-web.zip)"},
      {name: "no-zip", kind: "flag", description: "web: do not write the .zip"},
      {name: "from", kind: "path", placeholder: "<dir>", description: "An existing web build to check and zip instead of building one"},
      {name: "serve", kind: "flag", description: "web: serve the folder on 127.0.0.1 afterwards"},
      {name: "port", kind: "integer", placeholder: "<n>", range: [0, 65535], invalid: "--port must be from 0 to 65535",
        description: "web --serve: the port (default 8080, else a free one; 0 any free one)"},
      {name: "no-headers", kind: "flag", description: "web --serve: answer without _headers, as GitHub Pages and itch.io do"},
      {name: "web-player", kind: "dir", placeholder: "<dir>", description: "A WASM Player folder to use"},
      {name: "web-renderer", kind: "string", placeholder: "<renderer>", choices: webRendererNames, default: "webgl2",
        invalid: "--web-renderer must be webgl2 or webgpu", description: "The web renderer"},
      {name: "web-package", kind: "dir", placeholder: "<dir>", description: "Export this desktop distribution instead of packing one"},
      {name: "ffmpeg", kind: "path", placeholder: "<file>", description: "ffmpeg for movie conversion"},
    ],
    rules: [
      ...["zip", "no-zip", "serve", "port", "no-headers"].map((option): Rule =>
        ({kind: "requires", option, requires: {subcommand: ["web"]}, message: `--${option} only applies to publish web`})),
      {kind: "requires", option: "port", requires: "serve", message: "--port goes with --serve"},
      {kind: "requires", option: "no-headers", requires: "serve", message: "--no-headers goes with --serve"},
      {kind: "conflicts", options: ["zip", "no-zip"], message: "--zip and --no-zip cannot be combined"},
    ],
    seeAlso: ["pack", "add", "help workflows"],
  },
  {
    name: "verify-package", group: "ship", project: "none",
    summary: "Verify every archive and resource hash of a distribution",
    usage: ["prismatix verify-package <distribution>"],
    args: [{name: "distribution", kind: "dir"}],
    options: [runtime, packager],
  },
  {
    name: "plan-patch", group: "ship", project: "none", namedPathsOnly: true,
    summary: "Compare two distributions and report what a patch would carry",
    usage: ["prismatix plan-patch --base <old> --target <new> [--verify-contents]"],
    options: [
      {name: "base", kind: "dir", placeholder: "<dir>", description: "The shipped distribution"},
      {name: "target", kind: "dir", placeholder: "<dir>", description: "The new distribution"},
      {name: "verify-contents", kind: "flag", description: "Verify both distributions' archives first"},
      runtime, packager,
    ],
  },
  {
    name: "create-overlay", group: "ship", project: "none", namedPathsOnly: true,
    summary: "Create an update.pdx or an optional pack for an installed distribution",
    usage: [
      "prismatix create-overlay --base <released distribution> --artifact <artifact> --output <update.pdx> [--signing-key <key>]",
      "prismatix create-overlay --base <released distribution> --target <distribution> --output <update.pdx>",
      "prismatix create-overlay --base <released distribution> --artifact <artifact> --check",
      "prismatix create-overlay --base <released distribution> --artifact <artifact> --optional-id <id> [--update <update.pdx>] --output <id>.pdx",
    ],
    description: [
      "An update is cumulative: build it against the released base every time; players install it as",
      "Package/updates/update.pdx, replacing the previous one. An optional pack (--optional-id) is built",
      "against the base, or against an update with --update. A game packed with --publisher-key needs",
      "--signing-key; otherwise signing is optional. --check verifies and counts the changes without writing a PDX.",
    ],
    options: [
      {name: "base", kind: "dir", placeholder: "<dir>", description: "The released distribution players installed"},
      {name: "target", kind: "dir", placeholder: "<dir>", description: "A newer distribution to diff against"},
      {name: "artifact", kind: "dir", placeholder: "<dir>", description: "A newer compiled artifact (no target distribution needed)"},
      {name: "update", kind: "path", placeholder: "<update.pdx>", description: "With --optional-id: the update the pack sits on"},
      output("Where to write the overlay", "<update.pdx>"),
      {name: "signing-key", kind: "path", placeholder: "<file>", description: "Private overlay key (overlay-keygen)"},
      {name: "optional-id", kind: "string", placeholder: "<id>", description: "Make this an optional pack with this id"},
      {name: "check", kind: "flag", description: "With --artifact: count the changes without writing"},
      runtime, packager, player,
    ],
  },
  {
    name: "verify-overlay", group: "ship", project: "none", namedPathsOnly: true,
    summary: "Verify an overlay against its base distribution",
    usage: ["prismatix verify-overlay --base <distribution> --patch <overlay.pdx> [--update <update.pdx>] [--require-signature]"],
    description: [
      "Checks what the Player checks: the exact base, every changed resource, and a signature when the game",
      "pins a publisher key. --update verifies an optional pack built on that update.",
    ],
    options: [
      {name: "base", kind: "dir", placeholder: "<dir>", description: "The installed distribution"},
      {name: "patch", kind: "path", placeholder: "<overlay.pdx>", description: "The overlay"},
      {name: "update", kind: "path", placeholder: "<update.pdx>", description: "The update an optional pack sits on"},
      {name: "require-signature", kind: "flag", description: "Fail on an unsigned overlay even when the game pins no key"},
      runtime, packager,
    ],
  },
  {
    name: "overlay-keygen", group: "ship", project: "none", namedPathsOnly: true,
    summary: "Create an overlay signing key pair",
    usage: ["prismatix overlay-keygen --private <file> --public <file>"],
    options: [
      {name: "private", kind: "path", placeholder: "<file>", description: "Where to write the private key (keep it secret)"},
      {name: "public", kind: "path", placeholder: "<file>", description: "Where to write the public key (for --publisher-key)"},
      runtime, packager,
    ],
  },
  {
    name: "extension", group: "extensions", project: "extension",
    summary: "Create, build, pack, share and install runtime extensions",
    usage: extensionHelp.slice(1, 8).filter((line) => line.startsWith("prismatix")),
    description: [...extensionHelp.slice(9), ...sharingHelp.filter((line) => !line.startsWith("prismatix") && !line.startsWith("    ["))],
    examples: [
      ["prismatix extension create my-fx --command greet", ""],
      ["prismatix extension create my-hud --template hud", "a HUD element in the hud.corner slot"],
      ["prismatix extension add owner/name", "install a shared extension", "skip: owner/name stands for a published package"],
      ["prismatix extension pack my-fx --owner me", ""],
    ],
    subcommands: [
      {name: "create", summary: "Create an extension", args: [{name: "id", kind: "string"}], counts: [2]},
      {name: "add-command", summary: "Declare one more Story command", args: [{name: "extension", kind: "string"}, {name: "id", kind: "string"}], counts: [3]},
      {name: "add-action", summary: "Declare one more UI Action", args: [{name: "extension", kind: "string"}, {name: "id", kind: "string"}], counts: [3]},
      {name: "types", summary: "Rewrite prismatix-extension.d.ts", args: [{name: "extension", kind: "string", optional: true}], counts: [1, 2]},
      {name: "build", summary: "Bundle Studio sides", args: [{name: "extension", kind: "string", optional: true}], counts: [1, 2]},
      {name: "list", summary: "List the project's extensions", args: [], counts: [1]},
      {name: "data", summary: "List the data files extensions read; --init writes missing ones", args: [{name: "extension", kind: "string", optional: true}], counts: [1, 2]},
      {name: "pack", summary: "Pack an extension as a .pxext", args: [{name: "extension", kind: "string", optional: true}], counts: sharingArity.pack!},
      {name: "add", summary: "Install a shared extension", args: [{name: "source", kind: "path"}], counts: sharingArity.add!},
      {name: "remove", summary: "Remove an installed extension", args: [{name: "id", kind: "string"}], counts: sharingArity.remove!},
      {name: "update", summary: "Update installed extensions", args: [{name: "id", kind: "string", optional: true}], counts: sharingArity.update!},
      {name: "outdated", summary: "List extensions with newer versions", args: [], counts: sharingArity.outdated!},
      {name: "verify", summary: "Verify installed extensions against the lock", args: [], counts: sharingArity.verify!},
      {name: "inspect", summary: "Show what a package contains and may do", args: [{name: "source", kind: "path"}], counts: sharingArity.inspect!},
      {name: "search", summary: "Search the registry", args: [{name: "query", kind: "string", optional: true}], counts: sharingArity.search!},
      {name: "info", summary: "Show a registry package", args: [{name: "id", kind: "string"}], counts: sharingArity.info!},
      {name: "publish", summary: "Publish a package to the registry", args: [{name: "file", kind: "path", optional: true}], counts: sharingArity.publish!},
      {name: "yank", summary: "Yank a published version", args: [{name: "id@version", kind: "string"}], counts: sharingArity.yank!},
      {name: "registry", summary: "Show or set the project's registry", args: [{name: "url", kind: "string", optional: true}], counts: sharingArity.registry!},
      {name: "keygen", summary: "Create a key that signs native libraries", args: [{name: "key.pem", kind: "path"}], counts: sharingArity.keygen!},
    ],
    usageError: "Use prismatix extension create <id> | add-command <extension> <id> | " +
      "add-action <extension> <id> | types [extension] | build [extension] | list | pack [extension] | add <source> | remove <id> | " +
      "update [id] | outdated | verify | inspect <source> | search [query] | info <id> | publish [file] | " +
      "yank <id@version> | registry [url]; see prismatix extension --help",
    options: [
      project(),
      {name: "lang", kind: "string", placeholder: "<ts|js>", choices: ["ts", "js"], description: "create: TypeScript (default) or JavaScript"},
      {name: "side", kind: "string", placeholder: "<side>", choices: ["game", "studio", "both"], description: "create: game, studio or both"},
      {name: "command", kind: "string", placeholder: "<id,...>", description: "create: Story commands to declare"},
      {name: "action", kind: "string", placeholder: "<id,...>", description: "create: UI Actions to declare"},
      {name: "template", kind: "string", placeholder: "<purpose>", choices: ["command", "screen", "hud", "effect", "text-tag", "native"],
        description: "create: start from a template made for one purpose"},
      {name: "native", kind: "flag", description: "create: same as --template native (a C library, layer 2)"},
      {name: "dir", kind: "path", placeholder: "<folder>", description: "create: folder (default Content/Extensions/<id>)"},
      {name: "no-register", kind: "flag", description: "create: do not add it to the project's extensions"},
      {name: "await", kind: "flag", description: "add-command: the command waits for its handler"},
      {name: "init", kind: "flag", description: "data: write each missing data file from its declared default"},
      {name: "owner", kind: "string", placeholder: "<owner>", description: "pack, publish: the package owner"},
      output("pack: where to write the .pxext"),
      {name: "include-source", kind: "flag", description: "pack: include TypeScript sources"},
      {name: "signing-key", kind: "path", placeholder: "<key.pem>", env: "PRISMATIX_EXTENSION_SIGNING_KEY",
        description: "pack: key that signs native libraries"},
      {name: "registry", kind: "string", placeholder: "<url>", env: "PRISMATIX_EXTENSION_REGISTRY", description: "The extension registry"},
      {name: "sha256", kind: "string", placeholder: "<hex>", description: "add: the expected package hash"},
      {name: "yes", kind: "flag", short: "y", description: "add, update: install without asking"},
      {name: "allow-native", kind: "flag", description: "add, update: accept native libraries (run outside the sandbox)"},
      {name: "platform", kind: "string", placeholder: "<list>", description: "add, update, inspect, search: native platforms"},
      {name: "to", kind: "string", placeholder: "<range>", description: "update: the version range to move to"},
      {name: "reinstall", kind: "flag", description: "update: reinstall the locked version"},
      {name: "capability", kind: "string", placeholder: "<name>", description: "search: only packages with this capability"},
      {name: "page", kind: "string", placeholder: "<n>", description: "search: result page"},
      {name: "undo", kind: "flag", description: "yank: restore the version"},
      {name: "reason", kind: "string", placeholder: "<text>", description: "yank: why"},
    ],
    seeAlso: ["validate"],
  },
  {
    name: "augment", group: "advanced", project: "positional",
    summary: "Add declared files to a built artifact without editing ownership by hand",
    usage: ["prismatix augment [project] --artifact <dir> --manifest <augmentation.json>"],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "artifact", kind: "dir", placeholder: "<dir>", description: "The compiled artifact to add to"},
      {name: "manifest", kind: "path", placeholder: "<file>", description: "The augmentation manifest"},
    ],
  },
  {
    name: "inspect-save", group: "advanced", project: "none",
    summary: "Decode a player's save file for support",
    usage: [
      "prismatix inspect-save <save> [--package <distribution folder | its Package folder | Package/manifest.json>]",
    ],
    args: [{name: "save", kind: "path"}],
    options: [
      {name: "package", kind: "path", placeholder: "<dir>", description: "The distribution the save belongs to"},
      runtime, player,
    ],
  },
  {
    name: "inspect-audio", group: "advanced", project: "none",
    summary: "Show the loop points the Player uses for a music or ambience file",
    usage: ["prismatix inspect-audio <file> [--loop-start <time>] [--loop-end <time>] [--json]"],
    description: [
      "Reads LOOPSTART with LOOPEND or LOOPLENGTH comments (Ogg Vorbis, Opus, FLAC) and a WAV's",
      "first forward smpl loop as the Player does; --loop-start and --loop-end are a Story line's",
      "loop-start= and loop-end=. --json: format, sampleRate, frames, tags, smpl, start, end (null:",
      "the end of the file), from and carriesLoopPoints.",
    ],
    examples: [["prismatix inspect-audio Assets/Music/theme.ogg", "", "skip: needs a music file"]],
    args: [{name: "file", kind: "path"}],
    options: [
      {name: "loop-start", kind: "string", placeholder: "<time>", description: "A Story line's loop-start= (12.5s, 800ms or samples)"},
      {name: "loop-end", kind: "string", placeholder: "<time>", description: "A Story line's loop-end="},
    ],
  },
  {
    name: "doctor", group: "help", project: "none",
    summary: "Check Node, the native runtime, disk, paths and the project; for bug reports",
    usage: ["prismatix doctor [project] [--json] [--offline]"],
    description: [
      "Each check reports ok, warn or fail with a fix. --json prints one JSON object to attach to a bug",
      "report. The exit code is 1 when a check fails.",
    ],
    examples: [["prismatix doctor", ""], ["prismatix doctor my-game --json > doctor.json", "for a bug report"]],
    args: [{name: "project", kind: "dir", optional: true}],
    options: [
      {name: "offline", kind: "flag", description: "Skip the network checks"},
      {name: "no-validate", kind: "flag", description: "Skip the project validation"},
      runtime, packager, player, previewHost,
    ],
  },
  {
    name: "completion", group: "help", project: "none",
    summary: "Print a shell completion script",
    usage: ["prismatix completion <bash|zsh|fish|powershell>"],
    description: [
      "bash:        prismatix completion bash > ~/.local/share/bash-completion/completions/prismatix",
      "zsh:         prismatix completion zsh > \"${fpath[1]}/_prismatix\"",
      "fish:        prismatix completion fish > ~/.config/fish/completions/prismatix.fish",
      "PowerShell:  prismatix completion powershell | Out-String | Invoke-Expression   (add it to $PROFILE)",
    ],
    subcommands: completionShells.map((shell) => ({name: shell, summary: `${shell} completion script`, args: []})),
    usageError: "Use prismatix completion <bash|zsh|fish|powershell>",
    options: [],
  },
  {
    name: "version", group: "help", project: "none",
    summary: "Show the CLI version and the engine and runtime versions it finds",
    usage: ["prismatix version [--json]", "prismatix --version", "prismatix -v"],
    options: [],
  },
  {
    name: "help", group: "help", project: "none",
    summary: "Show help for a command, or which command to use when",
    usage: ["prismatix help [command]", "prismatix help workflows"],
    args: [{name: "command", kind: "string", optional: true}],
    options: [],
  },
];

/** The options every command accepts. */
export const globalOptions: readonly OptionSpec[] = [
  {name: "help", kind: "flag", short: "h", description: "Show this help"},
  {name: "json", kind: "flag", description: "Machine-readable output: results on stdout, NDJSON records on stderr"},
];

/** The commands `prismatix --help` lists first. */
export const mostUsed: readonly (readonly [string, string])[] = [
  ["create my-game", "Create a project (asks for the rest in a terminal)"],
  ["dev", "Live Preview; edits show up as you save"],
  ["validate", "Check the whole project"],
  ["run --dev", "Play the real game on this computer"],
  ["release", "Build, pack and verify what you ship"],
];

/** `prismatix help workflows`: what you want to do, and the command for it. */
export const workflows: readonly (readonly [task: string, command: string])[] = [
  ["Try the game while you write", "dev"],
  ["Play the real game on this computer", "run --dev"],
  ["Open the real game at a line", "run --at <scene:line>"],
  ["Make a playable build for this computer", "build"],
  ["Package for other platforms, Android or the web", "pack"],
  ["Ship a version, with every archive verified", "release"],
  ["Update a version players already have", "create-overlay"],
];

/** The few lines under the workflows table. */
export const workflowNotes: readonly string[] = [
  "dev plays in the Preview window and writes nothing to ship.",
  "run --dev and run --at start the real Player, for this computer only.",
  "build, pack and release write what players get, under dist/ by default.",
];

/** Help pages that are not commands: `prismatix help <topic>`. */
export const helpTopics: Readonly<Record<string, string>> = {
  workflows: "Which command to use when",
};

/** Exit codes, for help and docs. */
export const exitCodes: readonly (readonly [number, string])[] = [
  [0, "Success"],
  [1, "The command failed (diagnostics, a failed build or check)"],
  [2, "Invalid command line (unknown command or option, missing or bad value)"],
  [3, "Nothing to reload (run --reuse-only started no game)"],
  [130, "Cancelled or interrupted (Ctrl+C)"],
];

const byName = new Map(commands.map((command) => [command.name, command]));

/** The command a name refers to. */
export function findCommand(name: string): CommandSpec | undefined {
  return byName.get(name);
}

/** Every option a command accepts, its own first, then the global ones. */
export function commandOptions(command: CommandSpec): readonly OptionSpec[] {
  return [...command.options, ...globalOptions];
}
