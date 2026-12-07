import {spawn} from "node:child_process";
import {randomUUID} from "node:crypto";
import {copyFile, lstat, mkdir, mkdtemp, readFile, readdir, realpath, rename, rm, rmdir, stat, symlink, unlink, writeFile} from "node:fs/promises";
import {basename, dirname, extname, isAbsolute, join, relative, sep} from "node:path";
import {fileURLToPath} from "node:url";
import {externalizeStoryIds, serializeStoryIdentityMap} from "@prisx/prismatix-authoring-sdk";
import {packTarballName} from "./package-sources.js";
import {hostPlatform} from "./platform-runtime.js";
import {splashSource, splashTsx} from "./splash.js";
import {onStop, writeStderr, resolvePath as resolve} from "./cli/io.js";
import {delegationDisabled} from "./cli/delegate.js";
import {emptyStory} from "./empty-story.js";
import {ensureLocaleFonts} from "./locale-fonts.js";

export interface StarterOptions {
  readonly name?: string;
  readonly id?: string;
  readonly locale?: string;
  readonly width?: number;
  readonly height?: number;
  /**
   * Start without the sample story's art: no character, no backgrounds, a
   * plain title backdrop and a one-line Story to write over.
   */
  readonly empty?: boolean;
  /**
   * Start without the sample's art but with the built-in placeholder art
   * (scripts/generate-placeholder-art.mjs, CC0): three backgrounds (room,
   * street, sky) and two mannequins with four expressions each, to stage a
   * story before any art exists. Implies `empty`.
   */
  readonly placeholderArt?: boolean;
  readonly npmRegistry?: string;
  readonly npmCache?: string;
  /**
   * Where the project's pinned tools come from: this CLI's registry version,
   * or `file:` links to the engine checkout it runs from. Default: the
   * checkout when there is one.
   */
  readonly toolSource?: "registry" | "checkout";
  /**
   * Installs the pinned tools with npm (package-lock.json) or pnpm
   * (pnpm-lock.yaml). Default: whichever package manager ran this CLI.
   */
  readonly packageManager?: PackageManager;
  /**
   * Captures the package manager's output and shows it only in the error of a
   * failed install, for interactive create, which draws its own progress.
   */
  readonly quiet?: boolean;
  /** Called when the install starts, with the package manager that runs it. */
  readonly onInstall?: (manager: PackageManager) => void;
  /**
   * Each step of create as it happens, for `create --json`'s progress
   * records: the template copied into the staging folder, then the tools'
   * install started and finished (pnpm's relink included).
   */
  readonly onStep?: (step: CreateStep) => void;
  /** Dependency-injection seam for isolated tests, not a CLI skip-install option. */
  readonly install?: (directory: string) => Promise<void>;
}

export type PackageManager = "npm" | "pnpm";

/** A step of createStarter (StarterOptions.onStep). */
export type CreateStep =
  | {readonly step: "template-copied"}
  | {readonly step: "install-started" | "install-finished"; readonly packageManager: PackageManager};

/**
 * The package manager that launched this process (`pnpm dlx`, `npx`, a
 * package script...). A CLI started from its global shim has no launcher;
 * then pnpm, the documented tool, when it is installed, else npm.
 */
export function detectPackageManager(environment: NodeJS.ProcessEnv = process.env,
  pnpmAvailable = false): PackageManager {
  const agent = environment.npm_config_user_agent ?? "";
  if (agent.startsWith("pnpm/")) return "pnpm";
  if (agent.startsWith("npm/")) return "npm";
  return pnpmAvailable ? "pnpm" : "npm";
}

/** detectPackageManager, checking PATH for pnpm when no launcher says otherwise. */
export async function defaultPackageManager(environment: NodeJS.ProcessEnv = process.env): Promise<PackageManager> {
  const agent = environment.npm_config_user_agent ?? "";
  if (agent.startsWith("pnpm/") || agent.startsWith("npm/")) return detectPackageManager(environment);
  return detectPackageManager(environment, await pnpmInstalled());
}

const templateRoot = fileURLToPath(new URL("../../templates/minimal", import.meta.url));
const textExtensions = new Set([".json", ".pxstory", ".pxui", ".tsx", ".pxcharacter", ".md", ".txt"]);
const jsonText = (value: string): string => JSON.stringify(value).slice(1, -1);

async function emptyDestination(target: string): Promise<boolean> {
  let info;
  try { info = await lstat(target); }
  catch (error) { if ((error as NodeJS.ErrnoException).code === "ENOENT") return false; throw error; }
  if (info.isSymbolicLink() || !info.isDirectory() || (await readdir(target)).length !== 0)
    throw new Error(`Destination must be an empty directory, not a link or existing project: ${target}`);
  return true;
}

const isFile = (path: string): Promise<boolean> => lstat(path).then((info) => info.isFile(), () => false);
/** A PATH entry may be a link (Corepack and Homebrew install pnpm as one); follow it. */
const isFileOrLink = (path: string): Promise<boolean> => stat(path).then((info) => info.isFile(), () => false);

/**
 * Finds npm's JS entry beside Node.js, so Windows needs no shell command
 * composition. Returns the argv prefix that runs it.
 */
async function npmCommand(): Promise<string[]> {
  const nodeRoot = dirname(process.execPath);
  const candidates = [process.env.npm_execpath,
    join(nodeRoot, "node_modules", "npm", "bin", "npm-cli.js"),
    join(nodeRoot, "..", "lib", "node_modules", "npm", "bin", "npm-cli.js"),
    join(nodeRoot, "..", "node_modules", "npm", "bin", "npm-cli.js")];
  for (const candidate of candidates) {
    if (candidate === undefined || extname(candidate) !== ".js" || basename(candidate).startsWith("pnpm")) continue;
    if (await isFile(candidate)) return [process.execPath, candidate];
  }
  throw new Error("npm was not found beside Node.js. Install a supported Node.js distribution including npm, then retry create.");
}

/**
 * Finds pnpm without a shell: the pnpm that launched this process, else the
 * first pnpm on PATH, as a standalone executable, an npm-installed package
 * or a Corepack shim.
 */
export async function pnpmCommand(project?: string): Promise<string[]> {
  const launcher = process.env.npm_execpath;
  if (launcher !== undefined && /^pnpm(\.c?js)?$/u.test(basename(launcher)) && await isFile(launcher))
    return extname(launcher) === "" ? [launcher] : [process.execPath, launcher];
  const windows = process.platform === "win32";
  const projectReal = project === undefined ? undefined : await realpath(project).catch(() => resolve(project));
  for (const directory of (process.env.PATH ?? process.env.Path ?? "").split(windows ? ";" : ":")) {
    // Never a relative PATH entry (the working folder) or one inside the
    // project, such as node_modules/.bin that a package script puts on PATH.
    if (!directory || !isAbsolute(directory)) continue;
    if (projectReal !== undefined && insideFolder(projectReal, await realpath(directory).catch(() => resolve(directory)))) continue;
    if (windows && await isFile(join(directory, "pnpm.exe"))) return [join(directory, "pnpm.exe")];
    if (!windows && await isFileOrLink(join(directory, "pnpm"))) return [join(directory, "pnpm")];
    const shim = windows ? await isFile(join(directory, "pnpm.cmd")) : false;
    if (!windows || !shim) continue;
    for (const script of [join(directory, "node_modules", "pnpm", "bin", "pnpm.cjs"),
      join(directory, "node_modules", "corepack", "dist", "pnpm.js")])
      if (await isFile(script)) return [process.execPath, script];
  }
  throw new Error("pnpm was not found on PATH. Install pnpm (https://pnpm.io/installation) or enable it with `corepack enable pnpm`, then retry create, or pass --package-manager npm.");
}

/** Whether pnpm can be found, so interactive create offers it. */
export async function pnpmInstalled(): Promise<boolean> {
  return pnpmCommand().then(() => true, () => false);
}

/** Runs a package manager in `directory`; a failure leaves the destination unchanged. */
async function runPackageManager(command: string[], args: string[], directory: string,
  failure: string, quiet = false): Promise<string> {
  return new Promise<string>((accept, reject) => {
    const [executable, ...prefix] = command;
    const capture = quiet || args[0] === "--version";
    const child = spawn(executable!, [...prefix, ...args], {cwd: directory, shell: false, windowsHide: true,
      stdio: ["ignore", capture ? "pipe" : "inherit", quiet ? "pipe" : "inherit"]});
    let output = "";
    let log = "";
    const keep = (chunk: string): void => { log = (log + chunk).slice(-4000); };
    child.stdout?.setEncoding("utf8").on("data", (chunk: string) => { output += chunk; keep(chunk); });
    child.stderr?.setEncoding("utf8").on("data", keep);
    let cancelled = false;
    const cancel = () => { cancelled = true; child.kill(); };
    const timer = setTimeout(cancel, 180_000);
    const releaseStop = onStop(cancel);
    const cleanup = () => {
      clearTimeout(timer);
      releaseStop();
    };
    child.once("error", (error) => { cleanup(); reject(error); });
    child.once("close", (code, signal) => {
      cleanup();
      if (code === 0 && !cancelled) accept(output.trim());
      else reject(new Error(`${failure} (${code ?? signal}).${quiet && log.trim() ? `\n${log.trim()}` : ""}`));
    });
  });
}

/**
 * Adds a dependency to an existing project with the package manager its
 * lockfile names (`prismatix add web-player`). `args` are the manager's own,
 * such as ["add", "-D", "pkg@1.2.3"]; `quiet` captures its output for --json.
 */
export async function addProjectDependency(directory: string, manager: PackageManager, args: readonly string[],
  quiet: boolean): Promise<void> {
  const hazards = await packageManagerHazards(directory, manager);
  if (hazards.length > 0)
    throw new Error(`${directory} has its own package manager settings (${hazards.join(", ")}), which ${manager} would ` +
      "follow: they can point it at another registry or run code from the project. Review them, then add the package " +
      `yourself with \`${manager} ${args.join(" ")}\` in the project folder.`);
  const command = manager === "pnpm" ? await pnpmCommand(directory) : await npmCommand();
  await runPackageManager(command, [...args, ...safePackageManagerFlags(manager)], directory,
    `${manager} could not add ${args.at(-1) ?? "the package"} to the project; check registry/proxy access and retry`, quiet);
}

/**
 * The flags every install the CLI runs passes, so nothing in a project runs:
 * no lifecycle scripts (`--ignore-scripts`), for pnpm no `.pnpmfile.cjs`
 * hooks (`--ignore-pnpmfile`) and no switching to the pnpm version a
 * package.json names (`manage-package-manager-versions=false`, which would
 * download and start that version). npm has no hook file; its project
 * `.npmrc` is refused before an install in an existing project
 * (packageManagerHazards). The CLI never runs yarn.
 */
export function safePackageManagerFlags(manager: PackageManager): string[] {
  return manager === "npm" ? ["--ignore-scripts", "--no-audit", "--no-fund"]
    : ["--ignore-scripts", "--ignore-pnpmfile", "--config.manage-package-manager-versions=false",
      "--config.confirmModulesPurge=false"];
}

/**
 * Files in an existing project that would make its package manager use
 * another registry or run the project's code, which no command-line flag
 * fully overrides: a project `.npmrc` (registry, `pnpmfile`, proxies), a
 * `.pnpmfile.cjs`/`.pnpmfile.mjs`, and a `pnpm-workspace.yaml` that names
 * `configDependencies` (pnpm installs and loads those before anything else)
 * or a `pnpmfile`.
 */
export async function packageManagerHazards(directory: string, manager: PackageManager): Promise<string[]> {
  const found: string[] = [];
  const exists = (name: string) => lstat(join(directory, name)).then(() => true, () => false);
  if (await exists(".npmrc")) found.push(".npmrc");
  if (manager === "pnpm") {
    for (const name of [".pnpmfile.cjs", ".pnpmfile.mjs"]) if (await exists(name)) found.push(name);
    const workspace = await readFile(join(directory, "pnpm-workspace.yaml"), "utf8").catch(() => undefined);
    if (workspace !== undefined && /^\s*["']?(?:configDependencies|pnpmfile)["']?\s*:/mu.test(workspace))
      found.push("pnpm-workspace.yaml (configDependencies or pnpmfile)");
  }
  return found;
}

/** Whether `path` is `folder` or inside it (both already resolved). */
function insideFolder(folder: string, path: string): boolean {
  const rel = relative(folder, path);
  return rel === "" || (!isAbsolute(rel) && rel !== ".." && !rel.startsWith(`..${sep}`));
}

const preparationFailure = (manager: PackageManager): string =>
  `${manager} dependency preparation failed. Check registry/proxy access and retry create; the destination was not changed`;

async function installDependencies(directory: string, options: StarterOptions,
  manager: PackageManager, command: string[]): Promise<void> {
  if (options.onInstall) options.onInstall(manager);
  else writeStderr(`Preparing the project's pinned PrismatiX tools with ${manager}…\n`);
  const args = manager === "npm"
    ? ["install", ...safePackageManagerFlags("npm")]
    // A project created inside a pnpm workspace is still its own project.
    : ["install", "--ignore-workspace", ...safePackageManagerFlags("pnpm")];
  if (options.npmRegistry !== undefined) args.push("--registry", options.npmRegistry);
  if (options.npmCache !== undefined) args.push(...manager === "npm"
    ? ["--cache", options.npmCache]
    : ["--store-dir", join(options.npmCache, "pnpm-store"), "--cache-dir", join(options.npmCache, "pnpm-cache")]);
  await runPackageManager(command, args, directory, preparationFailure(manager), options.quiet);
}

/**
 * pnpm links node_modules with absolute junctions on Windows, which the move
 * from the staging directory breaks; relinking from the store needs no network.
 */
async function relinkDependencies(directory: string, options: StarterOptions, command: string[]): Promise<void> {
  const args = ["install", "--offline", "--frozen-lockfile", "--ignore-workspace", ...safePackageManagerFlags("pnpm")];
  if (options.npmCache !== undefined)
    args.push("--store-dir", join(options.npmCache, "pnpm-store"), "--cache-dir", join(options.npmCache, "pnpm-cache"));
  await runPackageManager(command, args, directory,
    "pnpm could not relink the created project's node_modules from its store; run pnpm install in the project",
    options.quiet);
}

/**
 * Points each `link:` dependency with an absolute path back at that path.
 * pnpm installs from its lockfile by joining the project folder with the
 * link (`path.join`), so a project on another drive than the engine
 * checkout gets `D:/game/C:/engine/...` junctions and no pinned CLI. A fresh
 * install links them right; every later one breaks them again. Returns the
 * packages it relinked. Only replaces links, never a real folder.
 *
 * `reason` says whose links these are. "pinned": an existing project's
 * package.json names them on the way to its pinned CLI, which
 * PRISMATIX_NO_DELEGATE skips entirely. "create": `create` just wrote that
 * package.json itself, linking the engine checkout this CLI runs from, so
 * the links are repaired whether the variable is set or not.
 */
export async function repairLocalLinks(root: string, reason: "pinned" | "create"): Promise<string[]> {
  if (reason === "pinned" && delegationDisabled()) return [];
  let manifest: Record<string, unknown>;
  try { manifest = JSON.parse(await readFile(join(root, "package.json"), "utf8")) as Record<string, unknown>; } catch { return []; }
  const specs = {...manifest.dependencies as Record<string, unknown> | undefined,
    ...manifest.devDependencies as Record<string, unknown> | undefined};
  const repaired: string[] = [];
  for (const [name, spec] of Object.entries(specs)) {
    if (typeof spec !== "string" || !spec.startsWith("link:")) continue;
    const target = spec.slice("link:".length);
    if (!isAbsolute(target) || !await stat(join(target, "package.json")).then((info) => info.isFile(), () => false)) continue;
    const link = join(root, "node_modules", ...name.split("/"));
    const wanted = await realpath(target);
    if (await realpath(link).then((actual) => actual === wanted, () => false)) continue;
    const current = await lstat(link).catch(() => undefined);
    if (current !== undefined && !current.isSymbolicLink()) continue;
    if (current !== undefined) await unlink(link);
    await mkdir(dirname(link), {recursive: true});
    await symlink(wanted, link, process.platform === "win32" ? "junction" : "dir");
    repaired.push(name);
  }
  return repaired;
}

/**
 * Pins the project's tools to this CLI's own version. A CLI running from an
 * engine source checkout links the checkout's packages instead (`file:` for
 * npm, `link:` for pnpm, whose `file:` would copy them), so `create` works
 * offline and the project follows the engine you build. A pnpm project also
 * records the pnpm version that created it.
 */
/**
 * The tools as `file:` tarballs from PRISMATIX_PACKAGES, a folder of this
 * version's npm tarballs (`prisx-prismatix-cli-<version>.tgz`...) that an
 * application such as the Studio ships, for a version the registry does not
 * have; undefined without it. The CLI's optional native dependency is met by
 * this platform's tarball, so the other platforms' are not needed.
 */
async function ownVersion(): Promise<string> {
  return (JSON.parse(await readFile(new URL("../../package.json", import.meta.url), "utf8")) as {version: string}).version;
}

export async function shippedTools(version: string): Promise<Record<string, string> | undefined> {
  const directory = process.env.PRISMATIX_PACKAGES;
  if (!directory) return undefined;
  const tarball = (name: string) => join(directory, packTarballName(`@prisx/prismatix-${name}`, version));
  if (!await isFile(tarball("cli"))) return undefined;
  const file = (path: string) => `file:${resolve(path).split("\\").join("/")}`;
  const tools: Record<string, string> = {};
  for (const name of ["cli", "authoring-sdk", "runtime", `native-${hostPlatform}`])
    if (await isFile(tarball(name))) tools[`@prisx/prismatix-${name}`] = file(tarball(name));
  return tools;
}

async function pinTools(packagePath: string, id: string, source: "registry" | "checkout" | undefined,
  manager: PackageManager, managerVersion: string | undefined): Promise<void> {
  const cliRoot = fileURLToPath(new URL("../../", import.meta.url));
  const sdkRoot = join(cliRoot, "..", "authoring-sdk");
  // TypeScript extensions import @prisx/prismatix-runtime; editors resolve it here.
  const runtimeRoot = join(cliRoot, "..", "..", "runtime-sdk");
  const own = JSON.parse(await readFile(join(cliRoot, "package.json"), "utf8")) as {version: string};
  const isCheckout = source === "checkout" || (source === undefined &&
    await lstat(join(cliRoot, "src")).then(() => true, () => false) &&
    await lstat(join(sdkRoot, "package.json")).then(() => true, () => false));
  const link = (path: string) => `${manager === "pnpm" ? "link" : "file"}:${resolve(path).split("\\").join("/")}`;
  const project = JSON.parse(await readFile(packagePath, "utf8")) as Record<string, unknown>;
  project.name = id.toLowerCase().replace(/[^a-z0-9._-]+/gu, "-");
  project.devDependencies = isCheckout
    ? {"@prisx/prismatix-cli": link(cliRoot), "@prisx/prismatix-authoring-sdk": link(sdkRoot),
      ...(await lstat(join(runtimeRoot, "package.json")).then(() => true, () => false)
        ? {"@prisx/prismatix-runtime": link(runtimeRoot)} : {})}
    : source !== "registry" && await shippedTools(own.version) || {"@prisx/prismatix-cli": own.version,
      "@prisx/prismatix-authoring-sdk": own.version, "@prisx/prismatix-runtime": own.version};
  if (manager === "pnpm" && managerVersion !== undefined && /^\d+\.\d+\.\d+$/u.test(managerVersion))
    project.packageManager = `pnpm@${managerVersion}`;
  await writeFile(packagePath, `${JSON.stringify(project, null, 2)}\n`, "utf8");
}

/** The template title menu's words (Content/UI/Title.tsx) in the locale's language, as the stock title says them. */
function titleMenuText(locale: string): Record<string, string> {
  const tag = locale.toLowerCase();
  const words = tag.startsWith("zh")
    ? /-(?:tw|hk|mo|hant)\b/u.test(tag)
      ? ["開始遊戲", "繼續遊戲", "讀取進度", "設定", "結束遊戲", "授權資訊"]
      : ["开始游戏", "继续游戏", "读取进度", "设置", "退出游戏", "授权信息"]
    : tag.startsWith("ja") ? ["はじめから", "つづきから", "ロード", "コンフィグ", "終了", "ライセンス"]
      : ["New Game", "Continue", "Load", "Settings", "Quit", "Licenses"];
  const keys = ["START", "CONTINUE", "LOAD", "SETTINGS", "QUIT", "LICENSES"];
  return Object.fromEntries(keys.map((key, index) => [`{{TITLE_${key}}}`, words[index]!]));
}

/** Removes the sample art and story from a copied template (`create --empty`). */
async function emptyStarter(root: string, locale: string): Promise<void> {
  for (const entry of await readdir(join(root, "Assets")))
    await rm(join(root, "Assets", entry), {recursive: true, force: true});
  await rm(join(root, "Characters"), {recursive: true, force: true});
  // The font and the startup screen's logo stay, and so does what the
  // provenance says about them; the pictures' sections go with the pictures.
  const provenancePath = join(root, "ASSET_PROVENANCE.md");
  const sections = (await readFile(provenancePath, "utf8")).split(/\r?\n(?=## )/u);
  const kept = sections.filter((section) => /^## (Font|PrismatiX logo)\r?\n/u.test(section));
  if (kept.length !== 2) throw new Error("Starter template provenance lost its Font or PrismatiX logo section");
  const text = kept.map((section) => section.replace(/\r\n/gu, "\n").trimEnd()).join("\n\n");
  await writeFile(provenancePath, `# Starter asset provenance\n\n${text}\n`, "utf8");
  const manifestPath = join(root, "prismatix.json");
  const manifest = (await readFile(manifestPath, "utf8"))
    .replace(/^[ \t]*"characters": \[[^\]]*\],?\r?\n/mu, "").split("\n")
    .filter((line) => !/"kind":"background"/u.test(line)).join("\n")
    .replace(/,(\s*\n\s*[\]}])/gu, "$1");
  JSON.parse(manifest);
  await writeFile(manifestPath, manifest, "utf8");
  const titlePath = join(root, "Content", "UI", "Title.tsx");
  const title = (await readFile(titlePath, "utf8"))
    .replace("import {Button, ColorRect, Group, Image, Scene, Text, actions}", "import {Button, ColorRect, Group, Scene, Text, actions}")
    .replace(/<Image name="Backdrop"[^>]*\/>/u, "<ColorRect name=\"Backdrop\" fill color=\"#101014\" />");
  await writeFile(titlePath, title, "utf8");
  const language = locale.toLowerCase().split("-")[0]!;
  await writeFile(join(root, "Story", "main.pxstory"), emptyStory[language] ?? emptyStory.en!, "utf8");
  const readmePath = join(root, "README.md");
  await writeFile(readmePath, (await readFile(readmePath, "utf8")).replace(
    "This short Traditional Chinese story puts two characters, 白音 and 小春, on a street: they step on stage, move and leave, the view zooms in, a choice splits the walk into two routes, and a variable picks the closing line.",
    "The project starts empty: a title screen and a one-line story to write over.").replace(
    "The street and the two characters are original images by the project owner (Owen Liu), made with AI image generation and released under CC0-1.0: use, change and ship them in any game; `ASSET_PROVENANCE.md` lists them.",
    "`ASSET_PROVENANCE.md` records where the font and the startup screen's logo come from; add a section for each picture or sound you add."), "utf8");
}

const placeholderRoot = fileURLToPath(new URL("../../templates/placeholder", import.meta.url));

const placeholderNames: Record<string, readonly [string, string]> = {
  zh: ["人偶甲", "人偶乙"], ja: ["マネキンA", "マネキンB"], en: ["Mannequin A", "Mannequin B"],
};
const placeholderStory: Record<string, string> = {
  zh: "; 還沒有圖也能先排戲：這些是內建的佔位圖，換成自己的圖時，只要改名字就好。\n*開始\n[bg room]\n" +
    "[show 人偶甲 neutral]\n@人偶甲 早安。\n[show 人偶乙 happy]\n@人偶乙 今天也一起加油吧！\n[bg street duration=1s]\n" +
    "@人偶甲[sad] 外面好像要下雨了……\n[bg sky transition=fade duration=1.5s]\n@人偶乙 雲散開了，看得到天空。\n[end]\n",
  ja: "; 絵がまだなくても演出を組めます。これは内蔵の仮素材です。自分の絵に替えるときは名前を変えるだけ。\n*はじまり\n[bg room]\n" +
    "[show マネキンA neutral]\n@マネキンA おはよう。\n[show マネキンB happy]\n@マネキンB 今日もがんばろう！\n[bg street duration=1s]\n" +
    "@マネキンA[sad] 外は雨になりそう……\n[bg sky transition=fade duration=1.5s]\n@マネキンB 雲が切れて、空が見えてきた。\n[end]\n",
  en: "; Stage the story before the art exists: these are built-in placeholders. Swap in your own pictures by name.\n*start\n" +
    "[bg room]\n[show mannequin_a neutral]\n@mannequin_a Good morning.\n[show mannequin_b happy]\n" +
    "@mannequin_b Let's do our best today!\n[bg street duration=1s]\n@mannequin_a[sad] Looks like rain…\n[bg sky transition=fade duration=1.5s]\n" +
    "@mannequin_b The clouds are opening up.\n[end]\n",
};

/** Adds the built-in placeholder art and a Story that stages it (`create --placeholder-art`). */
async function placeholderStarter(root: string, locale: string, height: number): Promise<void> {
  const language = locale.toLowerCase().split("-")[0]!;
  const names = placeholderNames[language] ?? placeholderNames.en!;
  const copyTree = async (source: string, destination: string): Promise<void> => {
    await mkdir(destination, {recursive: true});
    for (const entry of await readdir(source, {withFileTypes: true})) {
      if (entry.isDirectory()) await copyTree(join(source, entry.name), join(destination, entry.name));
      else await copyFile(join(source, entry.name), join(destination, entry.name));
    }
  };
  await copyTree(join(placeholderRoot, "Assets"), join(root, "Assets"));
  await mkdir(join(root, "Characters"), {recursive: true});
  const characters = [];
  for (const [index, alias] of (["mannequin_a", "mannequin_b"] as const).entries()) {
    const expressions = ["neutral", "happy", "sad", "angry"].map((name) => ({name,
      aliases: name === "neutral" ? ["default"] : [], assetPath: `Assets/Placeholders/Characters/${alias}/${name}.png`,
      thumbnailAssetId: null}));
    await writeFile(join(root, "Characters", `${alias}.pxcharacter`), `${JSON.stringify({format: "PrismatiXCharacter",
      schemaRevision: 1, revision: 1, displayName: names[index], aliases: [alias],
      nameColor: index === 0 ? "#AFC2D6" : "#D6B9AF",
      // The figures are 1400 pixels high and stand at nine tenths of the screen.
      stage: {scale: Math.max(0.01, Math.round(height * 0.9 / 1400 * 100) / 100)},
      defaultExpressionId: "neutral", expressions}, null, 2)}\n`, "utf8");
    characters.push({alias, displayName: names[index], source: `Characters/${alias}.pxcharacter`});
  }
  const manifestPath = join(root, "prismatix.json");
  const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>;
  manifest.characters = characters;
  manifest.storyAssets = {bg: ["Assets/Placeholders/Backgrounds", "Assets"]};
  await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`, "utf8");
  await writeFile(join(root, "Story", "main.pxstory"), placeholderStory[language] ?? placeholderStory.en!, "utf8");
  const provenancePath = join(root, "ASSET_PROVENANCE.md");
  await writeFile(provenancePath, `${(await readFile(provenancePath, "utf8")).trimEnd()}\n\n## Placeholder art\n\n` +
    "`Assets/Placeholders/` holds three backgrounds (`room`, `street`, `sky`) and two mannequins " +
    "(`mannequin_a`, `mannequin_b`) with the expressions `neutral`, `happy`, `sad` and `angry`. " +
    "PrismatiX draws them from shapes and gradients (scripts/generate-placeholder-art.mjs in the engine " +
    "repository): original work, dedicated to the public domain under CC0 1.0. They are stand-ins: " +
    "replace them with your own art, keeping the names, before you release the game.\n", "utf8");
}

/** Prepare everything in a sibling directory and publish only after the install succeeds. */
export async function createStarter(targetArgument: string, options: StarterOptions = {}): Promise<{root: string; project: string}> {
  const target = resolve(targetArgument);
  await emptyDestination(target);
  const name = options.name ?? "My PrismatiX Game";
  const id = options.id ?? (basename(target).toLowerCase().replace(/[^a-z0-9._-]+/gu, "-").replace(/^[^a-z0-9]+/u, "").slice(0, 256) || "my-game");
  const locale = options.locale ?? "zh-TW";
  const width = options.width ?? 1280;
  const height = options.height ?? 720;
  if (!name.trim() || name.length > 512) throw new Error("Project name must contain 1–512 characters");
  if (!/^[A-Za-z0-9][A-Za-z0-9._-]{0,255}$/u.test(id)) throw new Error("Project id must use letters, digits, '.', '_' or '-'");
  if (!/^[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})*$/u.test(locale)) throw new Error("Locale must be a BCP 47 language tag");
  if (![width, height].every((value) => Number.isSafeInteger(value) && value >= 1 && value <= 16384)) throw new Error("Width and height must be integers from 1 to 16384");
  const replacements: Record<string, string> = {
    "{{PROJECT_ID}}": jsonText(id), "{{PROJECT_NAME}}": jsonText(name),
    "{{LOCALE}}": jsonText(locale), "{{WIDTH}}": String(width), "{{HEIGHT}}": String(height),
    // The starter characters' portraits are 1472 pixels high; like the
    // Studio's, they stand on the bottom edge at about 95% of the screen height.
    "{{CHARACTER_SCALE}}": String(Math.max(0.01, Math.round(height * 0.95 / 1472 * 100) / 100)),
    // Written by ensureLocaleFonts once the language's font is in place.
    "{{FONT_PROVENANCE}}": "",
    // The title menu in the project's language.
    ...titleMenuText(locale),
  };
  for (const token of ["SCENE_ID", "ROOT_ID", "TITLE_ID", "START_ID", "LOAD_ID"])
    replacements[`{{${token}}}`] = randomUUID();
  await mkdir(dirname(target), {recursive: true});
  const lock = join(dirname(target), `.${basename(target)}.prismatix-create.lock`);
  try { await mkdir(lock); }
  catch (error) {
    if ((error as NodeJS.ErrnoException).code === "EEXIST")
      throw new Error(`Another create owns ${target}. Wait for it to finish. If it was interrupted, inspect and remove the empty lock directory ${lock} before retrying.`);
    throw error;
  }
  let staging: string;
  try { staging = await mkdtemp(join(dirname(target), `.${basename(target)}.prismatix-create-`)); }
  catch (error) { await rmdir(lock); throw error; }
  let removedEmptyTarget = false;
  try {
    const copy = async (source: string, destination: string): Promise<void> => {
      await mkdir(destination, {recursive: true});
      for (const entry of await readdir(source, {withFileTypes: true})) {
        const from = join(source, entry.name);
        const filename = entry.name === "locale.json" ? `${locale}.json`
          : entry.name === "gitignore.txt" ? ".gitignore" : entry.name;
        const to = join(destination, filename);
        if (entry.isSymbolicLink()) throw new Error(`Starter template contains a symbolic link: ${from}`);
        if (entry.isDirectory()) { await copy(from, to); continue; }
        if (textExtensions.has(extname(entry.name)) || entry.name === ".gitignore") {
          let content = await readFile(from, "utf8");
          for (const [token, value] of Object.entries(replacements)) content = content.replaceAll(token, value);
          await writeFile(to, content, "utf8");
        } else await copyFile(from, to);
      }
    };
    await copy(templateRoot, staging);
    if (options.empty === true || options.placeholderArt === true) await emptyStarter(staging, locale);
    if (options.placeholderArt === true) await placeholderStarter(staging, locale, height);
    // The sample story in the project's language: Chinese (the template's),
    // Japanese, else English; text in another script would show as empty
    // boxes in that language's font, and a release would refuse it.
    if (options.empty !== true && options.placeholderArt !== true) {
      const language = locale.toLowerCase().split("-")[0]!;
      if (language !== "zh")
        await copyFile(join(templateRoot, "..", "stories", `main.${language === "ja" ? "ja" : "en"}.pxstory`),
          join(staging, "Story", "main.pxstory"));
    }
    // The language's own font: Noto Sans TC, SC, JP or KR (locale-fonts.ts).
    await ensureLocaleFonts(staging, [locale]);
    // The "Made with PrismatiX" startup screen, laid out for this resolution
    // (player.splashes shows it).
    await writeFile(join(staging, splashSource), splashTsx(width, height), "utf8");
    options.onStep?.({step: "template-copied"});
    // The test seam installs nothing, so it does not probe PATH for pnpm.
    // Shipped tarballs install with npm: it meets the CLI's own
    // @prisx dependencies with them, where pnpm asks the registry.
    const manager = options.packageManager ??
      (options.install === undefined
        ? await shippedTools(await ownVersion()) !== undefined ? "npm" : await defaultPackageManager()
        : detectPackageManager());
    const command = options.install === undefined
      ? manager === "pnpm" ? await pnpmCommand() : await npmCommand() : [];
    const managerVersion = manager === "pnpm" && options.install === undefined
      ? await runPackageManager(command, ["--version"], staging, "pnpm --version failed") : undefined;
    await pinTools(join(staging, "package.json"), id, options.toolSource, manager, managerVersion);
    const storyPath = join(staging, "Story", "main.pxstory");
    const story = await readFile(storyPath, "utf8");
    const identities = externalizeStoryIds(story, {path: "Story/main.pxstory"});
    if (!identities.valid || identities.source === undefined || identities.map === undefined)
      throw new Error(`Starter Story identity preparation failed: ${identities.diagnostics
        .map((item) => `${item.code}: ${item.message}`).join("; ")}`);
    await writeFile(storyPath, identities.source, "utf8");
    await writeFile(`${storyPath}.pxids.json`, serializeStoryIdentityMap(identities.map), "utf8");
    options.onStep?.({step: "install-started", packageManager: manager});
    await (options.install ?? ((directory) => installDependencies(directory, options, manager, command)))(staging);
    if (await emptyDestination(target)) { await rmdir(target); removedEmptyTarget = true; }
    await rename(staging, target);
    // The project is complete once moved; a failed relink only needs `pnpm install`.
    if (manager === "pnpm" && options.install === undefined)
      await relinkDependencies(target, options, command).catch((error: unknown) => {
        writeStderr(`Warning: ${error instanceof Error ? error.message : String(error)}
`);
      });
    if (manager === "pnpm") await repairLocalLinks(target, "create");
    options.onStep?.({step: "install-finished", packageManager: manager});
    return {root: target, project: join(target, "prismatix.json")};
  } catch (error) {
    if (removedEmptyTarget) await mkdir(target).catch(() => {});
    throw error;
  } finally {
    try {
      // Windows may report ENOTEMPTY while another process briefly holds a
      // freshly written template entry. Retry cleanup before releasing ownership.
      await rm(staging, {recursive: true, force: true,
        maxRetries: 5, retryDelay: 50});
    } finally {
      await rmdir(lock);
    }
  }
}
