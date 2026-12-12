// `prismatix pack`: desktop platforms, Android (Gradle) and the web.
import {mkdtemp, rm} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, join} from "node:path";
import {type ProjectDistribution, projectDistributionError} from "@prisx/prismatix-authoring-sdk";
import {
  AndroidExportError, androidSettings, checkAndroidInputs, checkKeystoreEnvironment, claimAndroidOutput,
  collectAndroidOutputs, findAndroidSdk, findGradle, resolveAndroidPlayer, runGradle, stageGradleProject,
  templateSdlVersion,
} from "../android-export.js";
import {diagnostic, printDiagnostics, progress} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {hostPlatform, parsePlatformList} from "../platform-runtime.js";
import {object, readJson} from "../project/common.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {PackagerFailure, runProcess} from "../project/native.js";
import {
  archivePackedDistribution, checkExtensionTargets, checkNativeUserFiles, packPlatforms, packProject,
} from "../project/pack.js";
import {exportWeb, locateWebPlayer, resolveWebPlayer, WebPlayerMissing, type WebRenderer} from "../web-export.js";
import {exportIos, IosExportError, iosSettings, iosSigning, resolveIosPlayer} from "../ios-export.js";

// pack --target android: a desktop-format package under <output>/build/package,
// then the Gradle template turns it and the prebuilt Android Player into an
// APK (and an AAB when a release keystore is configured).
export async function androidPackCommand(options: Options): Promise<number> {
  try {
    const location = await resolveProjectPath(options.positional[0]);
    await checkExtensionTargets(location.root, {kind: "android"});
    await checkNativeUserFiles(location.root, ["android-arm64"]);
    const raw = location.manifestExists ? object(await readJson(location.projectPath)) : undefined;
    if (raw?.distribution !== undefined) {
      const error = projectDistributionError(raw.distribution);
      if (error !== undefined)
        throw new PackagerFailure([diagnostic("PXCLI1221", error, location.projectPath)]);
    }
    const androidConfig = (raw?.distribution as ProjectDistribution | undefined)?.android;
    const release = androidConfig?.keystore !== undefined && !options.flags.has("debug");
    const authoredVersion = typeof raw?.version === "string" ? raw.version : undefined;
    const facts = (id: string, name: string, width: number, height: number) => ({
      root: location.root, id, name, width, height,
      ...(authoredVersion === undefined ? {} : {version: authoredVersion})});
    // Check everything that does not need the packed game before packing it.
    const early = androidSettings(facts("", "", 16, 9), androidConfig, release);
    await checkAndroidInputs(early);
    checkKeystoreEnvironment(early);
    const playerOption = options.values.get("android-player");
    if (playerOption === undefined)
      throw new AndroidExportError("--target android needs --android-player <dir>",
        "Build the android-arm64 preset and pass its android/shipped/arm64-v8a folder");
    const player = await resolveAndroidPlayer(playerOption);
    const javaSdl = await templateSdlVersion();
    if (player.sdlVersion !== undefined && javaSdl !== undefined && player.sdlVersion !== javaSdl)
      throw new AndroidExportError(`The Android Player uses SDL ${player.sdlVersion}, but the ` +
        `template's Java glue is SDL ${javaSdl}`, "Use a CLI and Player from the same engine release");
    const gradle = await findGradle(options.values.get("gradle"));
    const androidSdk = await findAndroidSdk(options.values.get("android-sdk"));
    const earlyId = typeof raw?.id === "string" ? raw.id : basename(location.root);
    const output = resolve(options.values.get("output") ?? join(location.root, "dist", `${earlyId}-android`));
    await claimAndroidOutput(output, [location.root]);
    if (!release)
      progress({severity: "warning", code: "PXCLI1251", message: androidConfig?.keystore === undefined
        ? "Warning: no distribution.android.keystore; building a debug-signed APK for testing only"
        : "Building a debug-signed APK (--debug)"});

    const packageDirectory = join(output, "build", "package");
    const packOptions: Options = {values: new Map(options.values), flags: new Set(options.flags),
      positional: [...options.positional]};
    for (const name of ["target", "android-player", "gradle", "android-sdk"]) packOptions.values.delete(name);
    packOptions.flags.delete("debug");
    packOptions.values.set("output", packageDirectory);
    const packed = await packProject(packOptions, {intermediate: true, nativePlatform: "android-arm64"});
    const manifest = object(await readJson(join(packed.output, "Package", "manifest.json")));
    const resolution = object(manifest?.resolution);
    if (typeof manifest?.gameId !== "string" || typeof manifest.title !== "string" ||
        typeof resolution?.width !== "number" || typeof resolution.height !== "number")
      throw new AndroidExportError(`Unexpected package manifest in ${packed.output}`);
    const settings = androidSettings(facts(manifest.gameId, manifest.title,
      resolution.width, resolution.height), androidConfig, release);
    const project = join(output, "build", "gradle");
    progress({severity: "information", code: "PXCLI1252",
      message: `Staging the Android project in ${project}`});
    const staged = await stageGradleProject({project, settings, player,
      distribution: packed.output, playerExecutable: basename(packed.player), androidSdk});
    const tasks = release ? ["assembleRelease", "bundleRelease"] : ["assembleDebug"];
    progress({severity: "information", code: "PXCLI1253",
      message: `Running Gradle ${tasks.join(" ")} (${gradle})`});
    const built = await runGradle(gradle, project, tasks);
    if (built.code !== 0)
      throw new AndroidExportError(`Gradle exited with code ${built.code}`,
        built.tail.split(/\r?\n/u).filter((line) => line.trim().length > 0).slice(-12).join("\n"));
    const outputs = await collectAndroidOutputs(project, output, manifest.gameId, release);
    const summary = {packed: true, target: "android", buildType: release ? "release" : "debug",
      apk: outputs.apk, ...(outputs.aab === undefined ? {} : {aab: outputs.aab}),
      applicationId: settings.applicationId, versionCode: settings.versionCode,
      versionName: settings.versionName, libraries: player.libraries, assets: staged.assets};
    writeStdout(machineOutput() ? `${JSON.stringify(summary)}\n` : [
      `Android ${summary.buildType} build ready: ${outputs.apk}`,
      ...(outputs.aab === undefined ? [] : [`  App bundle: ${outputs.aab}`]),
      `  ${settings.applicationId} ${settings.versionName} (${settings.versionCode}), ` +
        `${player.libraries.length} native libraries, ${staged.assets} asset files`,
      ""].join("\n"));
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure
      ? error.diagnostics : error instanceof AndroidExportError
        ? [diagnostic("PXCLI1250", error.message, options.positional[0], error.hint)]
        : [diagnostic("PXCLI1250", "Android pack failed", options.positional[0], String(error))]);
    return 1;
  }
}

/** The human summary line of a Windows build's Authenticode signing. */
export function windowsSignatureLine(signature: {tool: string; files: number; timestamped: boolean} | undefined): string {
  return signature === undefined ? "" : `  Windows signature: ${signature.files} file(s) signed with ${signature.tool}` +
    `${signature.timestamped ? ", timestamped" : ", not timestamped"}\n`;
}

// pack --target ios (experimental): a desktop-format package under
// <output>/build/package, then the prebuilt iOS Player's bundle becomes the
// game's .app (and .ipa for devices) with Xcode's tools.
export async function iosPackCommand(options: Options): Promise<number> {
  try {
    const location = await resolveProjectPath(options.positional[0]);
    await checkExtensionTargets(location.root, {kind: "ios"});
    if (process.platform !== "darwin")
      throw new IosExportError("pack --target ios needs a Mac with Xcode (ibtool, actool, codesign)",
        "Run it on a Mac (macos-latest in CI); the iOS Player is built there too (the ios-arm64 preset)");
    const raw = location.manifestExists ? object(await readJson(location.projectPath)) : undefined;
    if (raw?.distribution !== undefined) {
      const error = projectDistributionError(raw.distribution);
      if (error !== undefined)
        throw new PackagerFailure([diagnostic("PXCLI1221", error, location.projectPath)]);
    }
    const distribution = raw?.distribution as ProjectDistribution | undefined;
    const playerOption = options.values.get("ios-player");
    if (playerOption === undefined)
      throw new IosExportError("--target ios needs --ios-player <dir>",
        "Build the ios-arm64 (devices) or ios-simulator-arm64 preset and pass its out/build/<preset>/ios/shipped folder");
    const player = await resolveIosPlayer(playerOption);
    const earlyId = typeof raw?.id === "string" ? raw.id : basename(location.root);
    const output = resolve(options.values.get("output") ?? join(location.root, "dist", `${earlyId}-ios`));
    const packOptions: Options = {values: new Map(options.values), flags: new Set(options.flags),
      positional: [...options.positional]};
    for (const name of ["target", "ios-player"]) packOptions.values.delete(name);
    packOptions.values.set("output", join(output, "build", "package"));
    const packed = await packProject(packOptions, {intermediate: true});
    const manifest = object(await readJson(join(packed.output, "Package", "manifest.json")));
    const resolution = object(manifest?.resolution);
    if (typeof manifest?.gameId !== "string" || typeof manifest.title !== "string" ||
        typeof resolution?.width !== "number" || typeof resolution.height !== "number")
      throw new IosExportError(`Unexpected package manifest in ${packed.output}`);
    const settings = iosSettings({id: manifest.gameId, name: distribution?.productName ?? manifest.title,
      width: resolution.width, height: resolution.height, root: location.root,
      ...(typeof (distribution?.version ?? raw?.version) === "string" ? {version: (distribution?.version ?? raw?.version) as string} : {}),
      ...(distribution?.macos?.bundleIdentifier === undefined ? {} : {macBundleIdentifier: distribution.macos.bundleIdentifier}),
      ...(distribution?.icon === undefined ? {} : {icon: distribution.icon})}, distribution?.ios, player);
    const signing = options.flags.has("no-sign") ? {} : iosSigning(distribution?.signing?.ios, location.root);
    const result = await exportIos({distribution: packed.output, playerExecutable: basename(packed.player), player, settings,
      signing, output, appName: (distribution?.executableName ?? manifest.gameId).replace(/[^A-Za-z0-9 ._-]/gu, "-"),
      onProgress: (message) => progress({severity: "information", code: "PXCLI1255", message})},
    (command, args) => runProcess(command, args));
    for (const warning of result.warnings)
      progress({severity: "warning", code: "PXCLI1256", message: `Warning: ${warning}`});
    writeStdout(machineOutput() ? `${JSON.stringify({packed: true, target: "ios", ...result})}\n` : [
      `iOS ${result.sdk === "iphonesimulator" ? "Simulator" : "device"} build ready (experimental): ${result.app}`,
      ...(result.ipa === undefined ? [] : [`  IPA: ${result.ipa}`]),
      `  ${result.bundleIdentifier}, ${settings.shortVersion}, ${result.resources} resource files, signature: ${result.signature}`,
      ""].join("\n"));
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure
      ? error.diagnostics : error instanceof IosExportError
        ? [diagnostic("PXCLI1254", error.message, options.positional[0], error.hint)]
        : [diagnostic("PXCLI1254", "iOS pack failed", options.positional[0], String(error))]);
    return 1;
  }
}

export async function packCommand(options: Options): Promise<number> {
  if (options.values.get("target") === "android") return androidPackCommand(options);
  if (options.values.get("target") === "ios") return iosPackCommand(options);
  if (options.values.get("target") === "web") return webPackCommand(options);
  try {
    const platformOption = options.values.get("platform");
    if (platformOption !== undefined) {
      const results = await packPlatforms(options, parsePlatformList([platformOption]));
      const checked = results.every(result => result.validatedOnly === true);
      writeStdout(machineOutput()
        ? `${JSON.stringify(checked ? {validated: true, packed: false, platforms: results}
          : {packed: true, platforms: results})}\n`
        : results.map(result => result.validatedOnly === true
          ? `Package preflight passed for ${result.platform}; no distribution was written.\n`
          : `Packaged playable game for ${result.platform}: ${result.output}\n` +
            (result.archive === undefined ? "" : `  archive: ${result.archive}\n`) +
            (result.signature === undefined ? "" : `  macOS signature: ${result.signature}` +
              `${result.notarized === true ? " (notarized)" : ""}\n`) +
            windowsSignatureLine(result.windowsSignature)).join(""));
      return 0;
    }
    const location = await resolveProjectPath(options.positional[0]).catch(() => undefined);
    if (location !== undefined) await checkNativeUserFiles(location.root, [hostPlatform]);
    const result = await packProject(options);
    let archive: string | undefined;
    if (result.validatedOnly !== true && options.flags.has("archive")) {
      const platforms = parsePlatformList(["host"]);
      archive = (await archivePackedDistribution(result.output, result.name, platforms[0]!)).path;
    }
    writeStdout(machineOutput()
    ? `${JSON.stringify(result.validatedOnly
      ? {validated: true, packed: false,
        deferredMediaCount: result.deferredMediaCount}
      : {packed: true, ...result, ...(archive === undefined ? {} : {archive})})}\n`
    : result.validatedOnly
      ? `Package preflight passed; no distribution was written ` +
        `(${result.deferredMediaCount} media hashes deferred).\n`
      : `Packaged playable game: ${result.output}\n${archive === undefined ? "" : `  archive: ${archive}\n`}` +
        windowsSignatureLine(result.windowsSignature));
    return 0;
  }
  catch (error) {
    printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure ? error.diagnostics :
      [diagnostic("PXCLI1201", "Pack failed", options.positional[0], String(error))]);
    return 1;
  }
}

/**
 * The web build of `pack --target web` and `publish web`: packs a temporary
 * desktop distribution (unless --web-package names one) and exports it with
 * the project's Web Player into --output (default dist/web).
 * `packagerRecordsOnStdout: false` (publish, whose --json stdout is one
 * result object) turns the Packager's records into progress records on stderr.
 */
export async function exportWebGame(options: Options, onProgress: (message: string) => void,
  settings: {readonly packagerRecordsOnStdout?: boolean} = {}) {
  let temporary: string | undefined;
  try {
    const location = await resolveProjectPath(options.positional[0] ?? options.values.get("project"));
    await checkExtensionTargets(location.root, {kind: "web"});
    // Both renderers are experimental; WebGL2 runs in more browsers.
    const renderer = (options.values.get("web-renderer") ?? "webgl2") as WebRenderer;
    const playerDirectory = (await resolveWebPlayer(options.values.get("web-player") ??
      (await locateWebPlayer(location.root)).directory, renderer)).root;
    const output = resolve(options.values.get("output") ?? join(location.root, "dist", "web"));
    let distribution = options.values.get("web-package");
    if (!distribution) {
      temporary = await mkdtemp(join(tmpdir(), "prismatix-web-"));
      const values = new Map(options.values);
      for (const name of ["target", "web-player", "web-renderer", "web-package", "ffmpeg", "project", "zip", "from",
        "port", "serve", "butler", "userversion", "platform"]) values.delete(name);
      values.set("output", join(temporary, "package"));
      const positional = options.positional[0] === undefined && options.values.has("project")
        ? [options.values.get("project")!] : [...options.positional];
      distribution = (await packProject({values, flags: new Set(options.flags), positional},
        {intermediate: true, ...settings})).output;
    }
    const result = await exportWeb({projectRoot: location.root, distribution,
      playerDirectory, renderer, output,
      ...(options.values.has("ffmpeg") ? {ffmpeg: options.values.get("ffmpeg")!} : {}), onProgress});
    return {...result, projectRoot: location.root};
  } finally { if (temporary) await rm(temporary, {recursive: true, force: true}); }
}

/** A web export's failure as the diagnostics a command prints. */
export function webExportDiagnostics(error: unknown, project: string | undefined) {
  return error instanceof PackagerFailure || error instanceof JsxAuthoringFailure ? error.diagnostics :
    error instanceof WebPlayerMissing ? [diagnostic("PXCLI1262", "The Web Player is not installed", project,
      error.message)] :
    [diagnostic("PXCLI1260", "Web export failed", project, String(error))];
}

export async function webPackCommand(options: Options): Promise<number> {
  try {
    const result = await exportWebGame(options,
      message => progress({severity: "information", code: "PXCLI1261", message}));
    const {projectRoot: _root, ...reported} = result;
    writeStdout(machineOutput() ? `${JSON.stringify({packed: true, ...reported})}\n`
      : `Web game exported (${result.renderer}, experimental): ${result.output}\n  ${result.files} resource files, ${result.videos} videos\n`);
    return 0;
  } catch (error) {
    printDiagnostics(webExportDiagnostics(error, options.positional[0]));
    return 1;
  }
}
