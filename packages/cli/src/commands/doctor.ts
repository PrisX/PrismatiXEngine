// `prismatix doctor`: checks what a PrismatiX project needs on this computer
// (Node, a package manager, the CLI the project pins, the native runtime for
// each platform, disk space, path lengths, the project itself, the extension
// registry) and says how to fix what is wrong. `--json` is for bug reports.
import {execFile} from "node:child_process";
import {readdir, readFile, stat} from "node:fs/promises";
import {dirname, join, relative} from "node:path";

import {writeStdout, machineOutput, invocation, currentDirectory} from "../cli/io.js";
import {style} from "../cli/help.js";
import type {Options} from "../cli/parse.js";
import {delegationDisabled, pinnedCli} from "../cli/delegate.js";
import {regularFile, resolveProjectPath} from "../cli/project-path.js";
import {cliPackageRoot, cliVersion, sdkPackageRoot} from "../cli/version.js";

export type CheckStatus = "ok" | "warn" | "fail" | "skip";

export interface DoctorCheck {
  readonly id: string;
  readonly title: string;
  readonly status: CheckStatus;
  readonly summary: string;
  readonly fix?: string;
  readonly data?: Readonly<Record<string, unknown>>;
}

/**
 * The working folder of every program doctor starts: Node's own folder, never
 * the project. Windows (cmd.exe and CreateProcess alike) looks for a program
 * named without a path in the working folder before PATH, and pnpm switches to
 * the version a package.json there names, so a project folder could supply
 * the `pnpm`, `reg` or `java` that doctor runs.
 */
const neutralFolder = dirname(process.execPath);

/** A package manager's version; on Windows they are .cmd shims, which only cmd.exe runs. */
function packageManagerVersion(name: "pnpm" | "npm"): Promise<string | undefined> {
  return process.platform === "win32"
    ? probe(process.env.ComSpec ?? "cmd.exe", ["/d", "/s", "/c", `${name} --version`])
    : probe(name, ["--version"]);
}

/** Node's engines field for this CLI. */
const minimumNode = [22, 15, 0] as const;
/** Windows MAX_PATH: the longest path without LongPathsEnabled, and always for starting a program. */
const maxPath = 260;
/**
 * How far below the project folder Play and Preview start programs: the
 * Player and its libraries in .prismatix/run, PreviewHost in a
 * .prismatix/dev/<revision> folder. Windows starts no program, and gives
 * none a working folder, past MAX_PATH even with long paths on.
 */
const startDepth = 60;

function check(id: string, title: string, status: CheckStatus, summary: string,
  extra: {fix?: string | undefined; data?: Record<string, unknown> | undefined} = {}): DoctorCheck {
  return {id, title, status, summary, ...(extra.fix === undefined ? {} : {fix: extra.fix}),
    ...(extra.data === undefined ? {} : {data: extra.data})};
}

function message(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

/** Runs a short command for its first output line; undefined when it is missing or fails. */
function probe(command: string, args: readonly string[], timeout = 8000): Promise<string | undefined> {
  return new Promise((accept) => {
    execFile(command, [...args], {timeout, windowsHide: true, encoding: "utf8", cwd: neutralFolder},
      (error, stdout, stderr) => {
        const text = `${stdout}${stderr}`.trim().split(/\r?\n/u)[0];
        accept(error === null && text !== undefined && text.length > 0 ? text : undefined);
      });
  });
}

function nodeCheck(): DoctorCheck {
  const version = process.versions.node.split(".").map(Number);
  let supported = true;
  for (let index = 0; index < 3; index += 1) {
    if (version[index]! > minimumNode[index]!) break;
    if (version[index]! < minimumNode[index]!) { supported = false; break; }
  }
  return check("node", "Node.js", supported ? "ok" : "fail", `${process.version} (${process.execPath})`, {
    data: {version: process.version, path: process.execPath},
    ...(supported ? {} : {fix: `Install Node.js ${minimumNode.join(".")} or later (24 is what releases are tested with)`}),
  });
}

async function packageManagerCheck(root: string | undefined): Promise<DoctorCheck> {
  const [pnpm, npm] = await Promise.all([packageManagerVersion("pnpm"), packageManagerVersion("npm")]);
  const lock = root === undefined ? undefined
    : await regularFile(join(root, "pnpm-lock.yaml")) ? "pnpm" : await regularFile(join(root, "package-lock.json")) ? "npm" : undefined;
  const found = [pnpm === undefined ? undefined : `pnpm ${pnpm}`, npm === undefined ? undefined : `npm ${npm}`].filter(Boolean);
  const needed = lock === "pnpm" ? pnpm : lock === "npm" ? npm : pnpm ?? npm;
  return check("package-manager", "Package manager", needed === undefined ? (lock === undefined ? "warn" : "fail") : "ok",
    `${found.length === 0 ? "none found" : found.join(", ")}${lock === undefined ? "" : `; the project uses ${lock}`}`, {
      data: {pnpm: pnpm ?? null, npm: npm ?? null, project: lock ?? null},
      ...(needed === undefined ? {fix: lock === "npm" ? "Install npm (it comes with Node.js)"
        : "corepack enable pnpm, or see https://pnpm.io/installation"} : {}),
    });
}

async function cliCheck(root: string | undefined): Promise<DoctorCheck> {
  const location = cliPackageRoot.replace(/[\\/]$/u, "");
  const data: Record<string, unknown> = {version: cliVersion, path: location, sdk: sdkPackageRoot() ?? null};
  if (root === undefined) return check("cli", "PrismatiX CLI", "ok", `${cliVersion} (${location})`, {data});
  if (delegationDisabled()) {
    data.delegation = "disabled";
    return check("cli", "PrismatiX CLI", "ok",
      `${cliVersion} (${location}); PRISMATIX_NO_DELEGATE is set, so the project's pinned CLI is not used`, {data});
  }
  try {
    const pinned = await pinnedCli(root);
    if (pinned === undefined)
      return check("cli", "PrismatiX CLI", "warn", `${cliVersion} (${location}); the project pins no CLI`, {data,
        fix: `Pin it so everyone builds with the same tools: pnpm add -D @prisx/prismatix-cli@${cliVersion}`});
    data.pinned = pinned.pinned;
    data.pinnedEntry = pinned.entry;
    data.loadedFrom = pinned.isSelf ? "project" : "global";
    return check("cli", "PrismatiX CLI", "ok", pinned.isSelf
      ? `${cliVersion}, the project's pinned CLI (${location})`
      : `${cliVersion} global (${location}); project commands run the pinned ${pinned.pinned}`, {data});
  } catch (error) {
    return check("cli", "PrismatiX CLI", "fail", message(error), {data,
      fix: "Restore the project's dependencies (pnpm install), then run doctor again"});
  }
}

async function runtimeChecks(root: string, options: Options): Promise<DoctorCheck[]> {
  const {discoverRuntimeTool, runtimeDiscoveryHint, RuntimeDiscoveryFailure} = await import("../runtime-discovery.js");
  const {runtimeOptions} = await import("../project/native.js");
  const {platformRuntimeStatus} = await import("../platform-runtime.js");
  const discovery = runtimeOptions(options);
  const tools = [["player", "Player"], ["packager", "Packager"], ["previewHost", "PreviewHost"]] as const;
  const checks: DoctorCheck[] = [];
  for (const [tool, label] of tools) {
    try {
      const found = await discoverRuntimeTool(tool, discovery);
      checks.push(check(`runtime.${tool}`, label, "ok", `${found.version ?? "unversioned"} ${found.path}`,
        {data: {path: found.path, source: found.source, version: found.version ?? null}}));
    } catch (error) {
      checks.push(check(`runtime.${tool}`, label, "fail", message(error), {
        fix: error instanceof RuntimeDiscoveryFailure ? runtimeDiscoveryHint(error) : undefined}));
    }
  }
  const platforms = await platformRuntimeStatus(root, async () => {
    const found = await discoverRuntimeTool("player", discovery);
    return {source: found.source, path: found.path};
  });
  const missing = platforms.filter((item) => !item.installed && !item.host);
  checks.push(check("runtime.platforms", "Other platforms", "ok",
    platforms.map((item) => `${item.platform} ${item.installed ? "installed" : "missing"}`).join(", "), {
      data: {platforms},
      ...(missing.length > 0 ? {fix: `To pack for them: ${missing.map((item) => item.install).join("; ")}`} : {}),
    }));
  return checks;
}

async function webPlayerCheck(root: string): Promise<DoctorCheck> {
  const {locateWebPlayer, WebPlayerMissing, webPlayerInstall} = await import("../web-export.js");
  try {
    const found = await locateWebPlayer(root);
    return check("web-player", "Web Player", "ok", `${found.version} (${found.source}) ${found.directory}`, {data: {...found}});
  } catch (error) {
    if (!(error instanceof WebPlayerMissing)) return check("web-player", "Web Player", "warn", message(error));
    const install = await webPlayerInstall(root).catch(() => undefined);
    return check("web-player", "Web Player", "skip", "not installed (needed only for pack --target web)",
      {fix: `prismatix add web-player${install === undefined ? "" : ` (${install.command})`}`});
  }
}

async function androidCheck(project: Record<string, unknown> | undefined): Promise<DoctorCheck> {
  const distribution = project?.distribution as Record<string, unknown> | undefined;
  const relevant = distribution?.android !== undefined || Boolean(process.env.ANDROID_HOME ?? process.env.ANDROID_SDK_ROOT);
  if (!relevant) return check("android", "Android", "skip", "not configured (needed only for pack --target android)");
  const {findAndroidSdk, findGradle} = await import("../android-export.js");
  const problems: string[] = [];
  const data: Record<string, unknown> = {};
  await findAndroidSdk(undefined).then((path) => { data.sdk = path; }, (error: unknown) => { problems.push(message(error)); });
  await findGradle(undefined).then((path) => { data.gradle = path; }, (error: unknown) => { problems.push(message(error)); });
  const javaHome = process.env.JAVA_HOME;
  const java = javaHome === undefined ? undefined : join(javaHome, "bin", process.platform === "win32" ? "java.exe" : "java");
  if (java === undefined || !await regularFile(java)) problems.push("JAVA_HOME does not name a JDK");
  else data.java = await probe(java, ["-version"]) ?? java;
  return check("android", "Android", problems.length === 0 ? "ok" : "warn",
    problems.length === 0 ? `SDK ${String(data.sdk)}, Gradle ${String(data.gradle)}, ${String(data.java)}` : problems.join("; "), {
      data, ...(problems.length === 0 ? {} : {fix: "Set ANDROID_HOME (platform 35), JAVA_HOME (JDK 17+) and install Gradle 8.9+"}),
    });
}

/**
 * Code signing (distribution.signing, or certificates in the environment):
 * the tools a pack would run and the secrets it would read, without
 * touching the certificates themselves. Skipped when nothing asks for it.
 */
export async function signingChecks(project: Record<string, unknown> | undefined,
  environment: NodeJS.ProcessEnv = process.env, platform: NodeJS.Platform = process.platform): Promise<DoctorCheck[]> {
  const signing = (project?.distribution as Record<string, unknown> | undefined)?.signing as Record<string, unknown> | undefined;
  const set = (name: string) => environment[name] !== undefined && environment[name] !== "";
  const checks: DoctorCheck[] = [];
  const {findOsslsigncode, findSigntool, osslsigncodeInstallHint, signtoolInstallHint, windowsSigningRequested} =
    await import("../windows-signing.js");
  const windows = signing?.windows as {tool?: string; certificateSha1?: string} | undefined;
  if (windowsSigningRequested(windows as never, environment)) {
    const problems: string[] = [];
    const data: Record<string, unknown> = {};
    const tool = windows?.tool ?? (platform === "win32" ? "signtool" : "osslsigncode");
    try {
      const found = tool === "osslsigncode" ? await findOsslsigncode(environment, platform)
        : platform === "win32" ? await findSigntool(environment, platform) : undefined;
      if (found === undefined) problems.push(tool === "osslsigncode" ? `osslsigncode not found: ${osslsigncodeInstallHint}`
        : platform === "win32" ? `signtool not found: ${signtoolInstallHint}` : `${tool} runs only on Windows`);
      else data.tool = found;
    } catch (error) { problems.push(message(error)); }
    if (tool === "azure-trusted-signing") {
      if (!set("PRISMATIX_AZURE_SIGNING_DLIB")) problems.push("PRISMATIX_AZURE_SIGNING_DLIB (Azure.CodeSigning.Dlib.dll) is not set");
    } else if (set("PRISMATIX_WINDOWS_PFX")) {
      if (!await regularFile(environment.PRISMATIX_WINDOWS_PFX!)) problems.push(`PRISMATIX_WINDOWS_PFX names ${environment.PRISMATIX_WINDOWS_PFX}, which is not a file`);
      if (!set("PRISMATIX_WINDOWS_PFX_PASSWORD")) problems.push("PRISMATIX_WINDOWS_PFX_PASSWORD is not set (only a password-less PFX works without it)");
    } else if (!set("PRISMATIX_WINDOWS_PFX_BASE64") && windows?.certificateSha1 === undefined && !set("PRISMATIX_WINDOWS_CERT_SHA1")) {
      problems.push("no certificate: set PRISMATIX_WINDOWS_PFX (or PRISMATIX_WINDOWS_PFX_BASE64) and PRISMATIX_WINDOWS_PFX_PASSWORD");
    }
    checks.push(check("signing.windows", "Windows signing", problems.length === 0 ? "ok" : "fail",
      problems.length === 0 ? `${tool}${data.tool === undefined ? "" : ` (${String(data.tool)})`}` : problems.join("; "), {
        data, ...(problems.length === 0 ? {} : {fix: "docs/shipping.md, Signing your game; `pack --no-sign` builds without signing"}),
      }));
  }
  const macos = signing?.macos as {identity?: string; notarize?: boolean} | undefined;
  const identity = set("PRISMATIX_MACOS_IDENTITY") ? environment.PRISMATIX_MACOS_IDENTITY : macos?.identity;
  if (identity !== undefined && !set("PRISMATIX_MACOS_P12")) {
    if (platform !== "darwin") {
      checks.push(check("signing.macos", "macOS signing", "warn",
        "codesign identity signing needs a Mac; macOS builds packed here fail until it runs on one", {
          fix: "Pack macOS builds on a Mac, or sign from any computer with rcodesign (PRISMATIX_MACOS_P12 and PRISMATIX_MACOS_P12_PASSWORD)"}));
    } else {
      const identities = await probeAll("security", ["find-identity", "-v", "-p", "codesigning"]);
      const notarytool = await probe("xcrun", ["--find", "notarytool"]);
      const problems: string[] = [];
      if (identities === undefined || !identities.includes(identity)) problems.push(`identity "${identity}" is not in the keychain`);
      if (macos?.notarize !== false) {
        if (notarytool === undefined) problems.push("xcrun notarytool not found (install Xcode or its Command Line Tools)");
        if (!set("PRISMATIX_NOTARY_KEYCHAIN_PROFILE") && !set("PRISMATIX_NOTARY_API_KEY"))
          problems.push("no notary credentials (PRISMATIX_NOTARY_KEYCHAIN_PROFILE, or PRISMATIX_NOTARY_API_KEY with _ID and _ISSUER)");
      }
      checks.push(check("signing.macos", "macOS signing", problems.length === 0 ? "ok" : "warn",
        problems.length === 0 ? `${identity}${macos?.notarize === false ? "" : ", notarytool"}` : problems.join("; "), {
          ...(problems.length === 0 ? {} : {fix: "docs/shipping.md, Signing your game"})}));
    }
  } else if (set("PRISMATIX_MACOS_P12")) {
    const {findRcodesign} = await import("../macos-signing.js");
    const rcodesign = await findRcodesign(environment, platform).catch(() => undefined);
    checks.push(check("signing.macos", "macOS signing", rcodesign === undefined ? "fail" : "ok",
      rcodesign === undefined ? "PRISMATIX_MACOS_P12 is set but rcodesign was not found" : `Developer ID with rcodesign (${rcodesign})`,
      rcodesign === undefined ? {fix: "cargo install apple-codesign, or put rcodesign on PATH or in PRISMATIX_RCODESIGN"} : {}));
  }
  const ios = signing?.ios as {identity?: string} | undefined;
  if (ios !== undefined)
    checks.push(platform !== "darwin"
      ? check("signing.ios", "iOS signing", "warn", "iOS builds are signed on a Mac with Xcode; none is here")
      : check("signing.ios", "iOS signing", await probe("xcrun", ["--find", "codesign"]) === undefined ? "warn" : "ok",
        ios.identity ?? "identity from PRISMATIX_IOS_IDENTITY"));
  return checks;
}

/**
 * The DirectX Shader Compiler a Packager without a linked one (macOS, arm64
 * Linux) runs to compile custom effects for Windows: PRISMATIX_DXC, the
 * Vulkan SDK's, or PATH. Only checked for projects with custom effects.
 */
export async function dxcCheck(project: Record<string, unknown> | undefined,
  environment: NodeJS.ProcessEnv = process.env, host = `${process.platform}-${process.arch}`): Promise<DoctorCheck | undefined> {
  const effects = project?.effects;
  if (!Array.isArray(effects) || effects.length === 0 || !["darwin-x64", "darwin-arm64", "linux-arm64"].includes(host))
    return undefined;
  const name = "dxc";
  const candidates = [environment.PRISMATIX_DXC,
    environment.VULKAN_SDK === undefined ? undefined : join(environment.VULKAN_SDK, "bin", name),
    ...(environment.PATH ?? "").split(":").filter(Boolean).map((directory) => join(directory, name))]
    .filter((path): path is string => path !== undefined && path !== "");
  for (const candidate of candidates)
    if (await regularFile(candidate))
      return check("dxc", "DXIL compiler", "ok", `${candidate} (custom effects for Windows builds)`, {data: {path: candidate}});
  return check("dxc", "DXIL compiler", "warn", "no dxc: packing this project for Windows here fails (PXPKG1511)", {
    fix: "Install dxc (the Vulkan SDK includes it) and set PRISMATIX_DXC, or pack Windows builds on Windows or x64 Linux"});
}

/** Runs a short command for its whole output; undefined when it is missing or fails. */
function probeAll(command: string, args: readonly string[], timeout = 8000): Promise<string | undefined> {
  return new Promise((accept) => {
    execFile(command, [...args], {timeout, windowsHide: true, encoding: "utf8", cwd: neutralFolder},
      (error, stdout) => accept(error === null ? stdout : undefined));
  });
}

async function diskCheck(output: string): Promise<DoctorCheck> {
  const {availableBytesForOutput, formatDiskBytes} = await import("../disk-space.js");
  const available = await availableBytesForOutput(output);
  if (available === undefined) return check("disk", "Disk space", "warn", `could not read free space for ${output}`);
  const gib = 1024n ** 3n;
  const status: CheckStatus = available < 256n * 1024n * 1024n ? "fail" : available < 2n * gib ? "warn" : "ok";
  return check("disk", "Disk space", status, `${formatDiskBytes(available)} free for ${output}`, {
    data: {output, availableBytes: Number(available)},
    ...(status === "ok" ? {} : {fix: "Free space on that drive, or build to another one with --output"}),
  });
}

/** Whether Windows lets long-path-aware programs (Node, the Player, PreviewHost, Packager) pass 260 characters. */
async function longPathsEnabled(): Promise<boolean | undefined> {
  const text = await new Promise<string | undefined>((accept) => {
    execFile("reg", ["query", "HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem", "/v", "LongPathsEnabled"],
      {timeout: 5000, windowsHide: true, encoding: "utf8", cwd: neutralFolder}, (error, stdout) => accept(error === null ? stdout : undefined));
  });
  const match = text === undefined ? null : /LongPathsEnabled\s+REG_DWORD\s+0x([0-9a-f]+)/iu.exec(text);
  return match === null ? undefined : Number.parseInt(match[1]!, 16) !== 0;
}

/** The longest file path under `root` (skipping tool folders), up to `limit` files. */
async function longestPath(root: string, limit = 50_000): Promise<{path: string; length: number} | undefined> {
  let longest: {path: string; length: number} | undefined;
  let seen = 0;
  const visit = async (directory: string): Promise<void> => {
    let entries;
    try { entries = await readdir(directory, {withFileTypes: true}); } catch { return; }
    for (const entry of entries) {
      if (seen >= limit) return;
      const path = join(directory, entry.name);
      if (entry.isDirectory()) {
        if (!["node_modules", ".git", ".prismatix", ".prismatix-studio", "dist"].includes(entry.name)) await visit(path);
      } else if (entry.isFile()) {
        seen += 1;
        if (longest === undefined || path.length > longest.length) longest = {path, length: path.length};
      }
    }
  };
  await visit(root);
  return longest;
}

async function pathChecks(root: string | undefined): Promise<DoctorCheck[]> {
  if (process.platform !== "win32") return [];
  const checks: DoctorCheck[] = [];
  const enabled = await longPathsEnabled();
  checks.push(check("windows.long-paths", "Windows long paths", enabled ? "ok" : "warn",
    enabled === undefined ? "LongPathsEnabled could not be read" : `LongPathsEnabled is ${enabled ? "on" : "off"}`, {
      data: {longPathsEnabled: enabled ?? null},
      ...(enabled ? {} : {fix: "Turn on LongPathsEnabled (Group Policy or HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem) " +
        `so the Player, Preview, pnpm and git open files more than ${maxPath} characters deep`}),
    }));
  if (root !== undefined) {
    const longest = await longestPath(root);
    const length = longest?.length ?? root.length;
    // With long paths on, files may lie at any depth; Play and Preview still
    // start programs inside the project, which must stay below MAX_PATH.
    const limited = enabled ? root.length + startDepth : length;
    const status: CheckStatus = limited >= maxPath ? "fail" : limited >= maxPath - 30 ? "warn" : "ok";
    const shorter = `Move the project to a shorter folder (such as C:\\games\\${root.split(/[\\/]/u).at(-1)})`;
    checks.push(check("windows.path-length", "Project path length", status,
      longest === undefined ? `${root.length} characters` : `longest ${length} characters: ${relative(root, longest.path)}`, {
        data: {root, rootLength: root.length, longest: longest?.path ?? null, longestLength: length, limit: maxPath,
          longPathsEnabled: enabled ?? null},
        ...(status === "ok" ? {} : {fix: enabled
          ? `${shorter}: Play and Preview start programs up to ${startDepth} characters inside it, and Windows ` +
            `starts none from ${maxPath} characters deep`
          : `${shorter}, or turn on LongPathsEnabled: without it no file whose full path reaches ${maxPath} ` +
            "characters can be opened"}),
      }));
  }
  return checks;
}

/** The Packager a pack would use; the native UI and key registries sit beside it. */
async function nativePackager(options: Options): Promise<string | undefined> {
  try {
    const {discoverRuntimeTool} = await import("../runtime-discovery.js");
    const {runtimeOptions} = await import("../project/native.js");
    return (await discoverRuntimeTool("packager", runtimeOptions(options))).path;
  } catch { return undefined; }
}

async function validationCheck(root: string, options: Options): Promise<DoctorCheck> {
  try {
    const {loadProject, compileLoaded} = await import("../project/load.js");
    invocation().nativeSigningMode = "check";
    const loaded = await loadProject(root);
    // Check screens and keys against the native registries, as pack does: beside --runtime or the Packager.
    const runtime = options.values.get("runtime");
    const packager = runtime !== undefined ? undefined : await nativePackager(options);
    const result = await compileLoaded(loaded, undefined, undefined, runtime, packager);
    const errors = result.diagnostics.filter((item) => item.severity === "error");
    const warnings = result.diagnostics.filter((item) => item.severity === "warning");
    const first = errors[0] ?? warnings[0];
    return check("project.validate", "Project", errors.length > 0 || !result.valid ? "fail" : warnings.length > 0 ? "warn" : "ok",
      `${errors.length} error(s), ${warnings.length} warning(s)${first === undefined ? "" : `; first: ${first.code} ${first.message}`}`, {
        data: {valid: result.valid, errors: errors.length, warnings: warnings.length,
          first: first === undefined ? null : {code: first.code, message: first.message, path: first.span?.path ?? first.path ?? null}},
        ...(errors.length > 0 ? {fix: "prismatix validate shows every diagnostic with its position"} : {}),
      });
  } catch (error) {
    const diagnostics = (error as {diagnostics?: readonly {code: string; message: string}[]}).diagnostics;
    return check("project.validate", "Project", "fail", diagnostics?.[0] === undefined ? message(error)
      : `${diagnostics[0].code} ${diagnostics[0].message}`, {fix: "prismatix validate shows every diagnostic with its position"});
  }
}

async function registryCheck(root: string | undefined, offline: boolean): Promise<DoctorCheck> {
  if (offline) return check("registry", "Extension registry", "skip", "skipped (--offline)");
  const {locateRegistry} = await import("../extension-registry.js");
  let location;
  try { location = await locateRegistry(root); }
  catch (error) { return check("registry", "Extension registry", "warn", message(error)); }
  if (location === undefined) return check("registry", "Extension registry", "skip", "turned off for this project");
  const started = Date.now();
  try {
    const response = await fetch(location.url, {method: "GET", redirect: "manual", signal: AbortSignal.timeout(4000)});
    await response.body?.cancel();
    return check("registry", "Extension registry", "ok", `${location.url} answered ${response.status} in ${Date.now() - started} ms`,
      {data: {url: location.url, source: location.source, status: response.status}});
  } catch (error) {
    return check("registry", "Extension registry", "warn", `${location.url} is unreachable: ${message(error)}`, {
      data: {url: location.url, source: location.source},
      fix: "Check the network or proxy (.npmrc, HTTPS_PROXY); extension add/search need it, building does not"});
  }
}

const gpuCheck = (): DoctorCheck => check("gpu", "GPU tier", "skip",
  "the Player has no quick GPU probe yet; it reports its tier in its log when a game starts");

export async function doctorChecks(options: Options): Promise<{root: string | undefined; checks: DoctorCheck[]}> {
  let root: string | undefined;
  let project: Record<string, unknown> | undefined;
  const projectProblem: DoctorCheck[] = [];
  try {
    const location = await resolveProjectPath(options.positional[0]);
    if (location.manifestExists || options.positional[0] !== undefined) root = location.root;
    if (location.manifestExists && location.projectPath.endsWith("prismatix.json"))
      project = JSON.parse((await readFile(location.projectPath, "utf8")).replace(/^\uFEFF/u, "")) as Record<string, unknown>;
  } catch (error) {
    if (options.positional[0] !== undefined)
      projectProblem.push(check("project", "Project", "fail", message(error)));
  }
  if (root !== undefined && !(await stat(root).then((info) => info.isDirectory(), () => false))) root = undefined;
  const id = typeof project?.id === "string" ? project.id : "<project id>";
  const output = root === undefined ? join(currentDirectory(), "dist") : join(root, "dist", id);
  const checks: DoctorCheck[] = [nodeCheck(), await packageManagerCheck(root), await cliCheck(root)];
  checks.push(...await runtimeChecks(root ?? currentDirectory(), options));
  if (root !== undefined) checks.push(await webPlayerCheck(root));
  checks.push(await androidCheck(project), ...await signingChecks(project));
  const dxc = await dxcCheck(project);
  if (dxc !== undefined) checks.push(dxc);
  checks.push(gpuCheck(), await diskCheck(output));
  checks.push(...await pathChecks(root));
  checks.push(...projectProblem);
  if (root !== undefined)
    checks.push(options.flags.has("no-validate") ? check("project.validate", "Project", "skip", "skipped (--no-validate)")
      : await validationCheck(root, options));
  checks.push(await registryCheck(root, options.flags.has("offline") || process.env.PRISMATIX_OFFLINE === "1"));
  return {root, checks};
}

export async function doctorCommand(options: Options): Promise<number> {
  const {root, checks} = await doctorChecks(options);
  const summary = {ok: 0, warn: 0, fail: 0, skip: 0};
  for (const item of checks) summary[item.status] += 1;
  if (machineOutput()) {
    writeStdout(`${JSON.stringify({doctor: {cli: {version: cliVersion, path: cliPackageRoot}, node: process.version,
      platform: `${process.platform}-${process.arch}`, project: root ?? null, checks, summary}})}\n`);
  } else {
    const paint = style(invocation().colors("stdout"));
    const marks: Record<CheckStatus, string> = {ok: "\x1b[32m✓\x1b[39m", warn: "\x1b[33m!\x1b[39m", fail: "\x1b[31m✗\x1b[39m", skip: "-"};
    const plainMarks: Record<CheckStatus, string> = {ok: "✓", warn: "!", fail: "✗", skip: "-"};
    const colors = invocation().colors("stdout");
    const width = Math.max(...checks.map((item) => item.title.length));
    const lines = [`${paint.bold("PrismatiX doctor")}  prismatix ${cliVersion}${root === undefined ? "" : `, project ${root}`}`, ""];
    for (const item of checks) {
      lines.push(`  ${(colors ? marks : plainMarks)[item.status]} ${item.title.padEnd(width)}  ${item.summary}`);
      if (item.fix !== undefined && item.status !== "ok") lines.push(`    ${" ".repeat(width)}  ${paint.dim(`fix: ${item.fix}`)}`);
    }
    lines.push("", `${summary.ok} ok, ${summary.warn} warning(s), ${summary.fail} failed, ${summary.skip} skipped` +
      `${summary.fail + summary.warn > 0 ? ". Attach `prismatix doctor --json` to a bug report." : ""}`, "");
    writeStdout(lines.join("\n"));
  }
  return summary.fail > 0 ? 1 : 0;
}
