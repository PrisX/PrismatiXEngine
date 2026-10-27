// `prismatix pack --target ios` (experimental): turns a packed game and the
// prebuilt iOS Player (the ios-arm64 or ios-simulator-arm64 CMake preset,
// cmake/PrismatiXIOS.cmake) into <Name>.app, and for devices <Name>.ipa.
//
//   1. a copy of the Player's .app gets the game's content beside its
//      executable (SDL_GetBasePath() is the bundle on iOS, so the Player
//      finds Package/manifest.json there as it does on desktop);
//   2. Info.plist is written from distribution.ios (identifier, name,
//      version, orientation, full screen, App Transport Security);
//   3. the launch screen (a black LaunchScreen.storyboard) is compiled with
//      ibtool and the app icon, made from the project's own branding PNG with
//      sips, with actool;
//   4. it is signed: ad hoc for the simulator, with the identity and
//      provisioning profile of distribution.signing.ios for devices, or left
//      unsigned in an .ipa that a distribution tool signs later.
//
// Everything here needs Xcode's tools, so it runs only on a Mac.

import {copyFile, cp, lstat, mkdir, mkdtemp, readdir, readFile, rename, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join, relative, resolve, sep} from "node:path";

export type Run = (command: string, args: readonly string[]) => Promise<{code: number; stdout: string; stderr: string}>;

export class IosExportError extends Error {
  constructor(message: string, readonly hint?: string) {
    super(message);
    this.name = "IosExportError";
  }
}

export interface IosPlayer {
  /** The Player's .app bundle. */
  readonly app: string;
  readonly executable: string;
  readonly sdk: "iphoneos" | "iphonesimulator";
  readonly variant: "shipped" | "qa";
  readonly minimumOsVersion: string;
  readonly engineVersion?: string;
}

/** The iOS Player from `--ios-player`: its build folder (ios/<variant>) or the .app itself. */
export async function resolveIosPlayer(argument: string): Promise<IosPlayer> {
  const given = resolve(argument);
  const directory = given.toLowerCase().endsWith(".app") ? dirname(given) : given;
  const manifestPath = join(directory, "prismatix-player.json");
  let manifest: Record<string, unknown>;
  try { manifest = JSON.parse(await readFile(manifestPath, "utf8")) as Record<string, unknown>; }
  catch {
    throw new IosExportError(`No iOS Player manifest at ${manifestPath}`,
      "Build the ios-arm64 (devices) or ios-simulator-arm64 preset and pass its out/build/<preset>/ios/shipped folder");
  }
  if (manifest.format !== "PrismatiXIOSPlayer" || manifest.schemaRevision !== 1 ||
      (manifest.sdk !== "iphoneos" && manifest.sdk !== "iphonesimulator") ||
      (manifest.variant !== "shipped" && manifest.variant !== "qa") ||
      typeof manifest.bundle !== "string" || typeof manifest.executable !== "string" ||
      typeof manifest.minimumOsVersion !== "string" || /[\\/]/u.test(manifest.bundle) || /[\\/]/u.test(manifest.executable))
    throw new IosExportError(`${manifestPath} is not an iOS Player manifest`);
  const app = join(directory, manifest.bundle);
  if (!(await stat(join(app, manifest.executable)).catch(() => undefined))?.isFile())
    throw new IosExportError(`The iOS Player bundle ${app} has no ${manifest.executable}`);
  return {app, executable: manifest.executable, sdk: manifest.sdk, variant: manifest.variant,
    minimumOsVersion: manifest.minimumOsVersion,
    ...(typeof manifest.engineVersion === "string" ? {engineVersion: manifest.engineVersion} : {})};
}

/** distribution.ios as the authoring SDK validated it. */
export interface IosDistribution {
  readonly bundleIdentifier?: string;
  readonly displayName?: string;
  readonly orientation?: "landscape" | "portrait" | "all";
  readonly minimumOsVersion?: string;
  readonly icon?: string;
  readonly multitasking?: boolean;
}

export interface IosSettings {
  readonly bundleIdentifier: string;
  readonly name: string;
  readonly displayName: string;
  /** CFBundleShortVersionString: up to three numbers. */
  readonly shortVersion: string;
  /** CFBundleVersion. */
  readonly buildVersion: string;
  readonly orientation: "landscape" | "portrait" | "all";
  readonly minimumOsVersion: string;
  readonly multitasking: boolean;
  /** Absolute path of the square PNG the app icon is made from. */
  readonly icon?: string;
}

const versionParts = (text: string | undefined): number[] =>
  (/^(\d+)(?:\.(\d+))?(?:\.(\d+))?/u.exec(text ?? "") ?? []).slice(1).filter((part) => part !== undefined).map(Number);
const compareVersions = (left: string, right: string): number => {
  const a = versionParts(left); const b = versionParts(right);
  for (let index = 0; index < 3; index++) if ((a[index] ?? 0) !== (b[index] ?? 0)) return (a[index] ?? 0) - (b[index] ?? 0);
  return 0;
};

/** The game's iOS settings from distribution.ios, the macOS identifier and the project. */
export function iosSettings(facts: {readonly id: string; readonly name: string; readonly width: number; readonly height: number;
  readonly version?: string; readonly macBundleIdentifier?: string; readonly icon?: string; readonly root: string},
  config: IosDistribution | undefined, player: Pick<IosPlayer, "minimumOsVersion">): IosSettings {
  const numbers = versionParts(facts.version);
  const shortVersion = numbers.length === 0 ? "1.0.0" : [...numbers, 0, 0].slice(0, 3).join(".");
  const identifier = config?.bundleIdentifier ?? facts.macBundleIdentifier ??
    (facts.id.includes(".") ? facts.id : `com.example.${facts.id.replace(/[^A-Za-z0-9-]/gu, "-")}`);
  const minimum = config?.minimumOsVersion === undefined ? player.minimumOsVersion
    : compareVersions(config.minimumOsVersion, player.minimumOsVersion) < 0 ? player.minimumOsVersion : config.minimumOsVersion;
  const icon = config?.icon ?? (facts.icon !== undefined && facts.icon.toLowerCase().endsWith(".png") ? facts.icon : undefined);
  return {bundleIdentifier: identifier, name: facts.name, displayName: config?.displayName ?? facts.name,
    shortVersion, buildVersion: shortVersion,
    orientation: config?.orientation ?? (facts.width >= facts.height ? "landscape" : "portrait"),
    minimumOsVersion: minimum, multitasking: config?.multitasking ?? false,
    ...(icon === undefined ? {} : {icon: resolve(facts.root, icon)})};
}

const orientations: Readonly<Record<IosSettings["orientation"], readonly string[]>> = {
  landscape: ["UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight"],
  portrait: ["UIInterfaceOrientationPortrait"],
  all: ["UIInterfaceOrientationPortrait", "UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight",
    "UIInterfaceOrientationPortraitUpsideDown"],
};

/** The game's Info.plist; `extra` (actool's partial plist: icon keys) is merged in. */
export function iosInfoPlist(settings: IosSettings, player: Pick<IosPlayer, "executable" | "sdk">,
  extra: Readonly<Record<string, unknown>> = {}): Record<string, unknown> {
  return {
    CFBundleDevelopmentRegion: "en",
    CFBundleDisplayName: settings.displayName,
    CFBundleExecutable: player.executable,
    CFBundleIdentifier: settings.bundleIdentifier,
    CFBundleInfoDictionaryVersion: "6.0",
    CFBundleName: settings.name.slice(0, 15),
    CFBundlePackageType: "APPL",
    CFBundleShortVersionString: settings.shortVersion,
    CFBundleSupportedPlatforms: [player.sdk === "iphoneos" ? "iPhoneOS" : "iPhoneSimulator"],
    CFBundleVersion: settings.buildVersion,
    DTPlatformName: player.sdk,
    LSRequiresIPhoneOS: true,
    MinimumOSVersion: settings.minimumOsVersion,
    // The Player opens no network connections; keep App Transport Security's defaults explicit.
    NSAppTransportSecurity: {NSAllowsArbitraryLoads: false},
    UIDeviceFamily: [1, 2],
    UILaunchStoryboardName: "LaunchScreen",
    UIRequiredDeviceCapabilities: ["arm64", "metal"],
    UIRequiresFullScreen: !settings.multitasking,
    UIStatusBarHidden: true,
    UIViewControllerBasedStatusBarAppearance: false,
    UISupportedInterfaceOrientations: [...orientations[settings.orientation]],
    "UISupportedInterfaceOrientations~ipad": [...orientations[settings.multitasking ? "all" : settings.orientation]],
    ...extra,
  };
}

const xmlText = (text: string) => text.replace(/&/gu, "&amp;").replace(/</gu, "&lt;").replace(/>/gu, "&gt;");

/** An XML property list of strings, numbers, booleans, arrays and dictionaries. */
export function plistXml(value: unknown): string {
  const write = (item: unknown, indent: string): string => {
    if (typeof item === "string") return `${indent}<string>${xmlText(item)}</string>\n`;
    if (typeof item === "boolean") return `${indent}<${item ? "true" : "false"}/>\n`;
    if (typeof item === "number") return Number.isInteger(item) ? `${indent}<integer>${item}</integer>\n` : `${indent}<real>${item}</real>\n`;
    if (Array.isArray(item)) return `${indent}<array>\n${item.map((entry) => write(entry, `${indent}\t`)).join("")}${indent}</array>\n`;
    if (item !== null && typeof item === "object")
      return `${indent}<dict>\n${Object.entries(item).filter(([, entry]) => entry !== undefined)
        .map(([key, entry]) => `${indent}\t<key>${xmlText(key)}</key>\n${write(entry, `${indent}\t`)}`).join("")}${indent}</dict>\n`;
    throw new IosExportError(`Cannot write ${String(item)} into a property list`);
  };
  return `<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" ` +
    `"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n<plist version="1.0">\n${write(value, "")}</plist>\n`;
}

/** A launch screen with nothing but a black background, so the game's first frame follows without a flash. */
export const launchScreenStoryboard = `<?xml version="1.0" encoding="UTF-8"?>
<document type="com.apple.InterfaceBuilder3.CocoaTouch.Storyboard.XIB" version="3.0" toolsVersion="21701"
    targetRuntime="iOS.CocoaTouch" propertyAccessControl="none" useAutolayout="YES" launchScreen="YES"
    useTraitCollections="YES" useSafeAreas="YES" colorMatched="YES" initialViewController="launch">
    <dependencies>
        <plugIn identifier="com.apple.InterfaceBuilder.IBCocoaTouchPlugin" version="21679"/>
        <capability name="Safe area layout guides" minToolsVersion="9.0"/>
        <capability name="documents saved in the Xcode 8 format" minToolsVersion="8.0"/>
    </dependencies>
    <scenes>
        <scene sceneID="scene">
            <objects>
                <viewController id="launch" sceneMemberID="viewController">
                    <view key="view" contentMode="scaleToFill" id="view">
                        <rect key="frame" x="0.0" y="0.0" width="844" height="390"/>
                        <autoresizingMask key="autoresizingMask" widthSizable="YES" heightSizable="YES"/>
                        <viewLayoutGuide key="safeArea" id="safe"/>
                        <color key="backgroundColor" red="0.0" green="0.0" blue="0.0" alpha="1" colorSpace="custom" customColorSpace="sRGB"/>
                    </view>
                </viewController>
                <placeholder placeholderIdentifier="IBFirstResponder" id="responder" sceneMemberID="firstResponder"/>
            </objects>
        </scene>
    </scenes>
</document>
`;

/** An asset catalog app icon from one 1024 px image (Xcode 14+ makes every size from it). */
export const appIconContents = `${JSON.stringify({
  images: [{filename: "AppIcon-1024.png", idiom: "universal", platform: "ios", size: "1024x1024"}],
  info: {author: "prismatix", version: 1},
}, null, 2)}\n`;

/**
 * Files of a packed distribution that go into the app bundle: game data and
 * notices, never the desktop Player and its libraries, never native
 * extension libraries (iOS loads none) or the CLI's bookkeeping.
 */
export function isIosResource(path: string, playerExecutable: string): boolean {
  const parts = path.split("/");
  if (parts[0] === "Plugins" || path === "Package/cli-package-provenance.json" || path.startsWith(".")) return false;
  if (parts.length > 1) return true;
  const lower = path.toLowerCase();
  return path !== playerExecutable && !/\.(?:dll|dylib|exe)$/u.test(lower) && !/\.so(?:\.|$)/u.test(lower);
}

async function listFiles(root: string, directory = root): Promise<string[]> {
  const output: string[] = [];
  for (const entry of await readdir(directory, {withFileTypes: true})) {
    const path = join(directory, entry.name);
    if (entry.isSymbolicLink()) throw new IosExportError(`Refusing to package a symbolic link: ${path}`);
    if (entry.isDirectory()) output.push(...await listFiles(root, path));
    else if (entry.isFile()) output.push(relative(root, path).split(sep).join("/"));
  }
  return output.sort();
}

/** The signing an iOS export does: identity and profile from the environment, else distribution.signing.ios. */
export function iosSigning(config: {readonly identity?: string; readonly provisioningProfile?: string; readonly entitlements?: string} | undefined,
  root: string, environment: NodeJS.ProcessEnv = process.env): {identity?: string; profile?: string; entitlements?: string} {
  const value = (name: string) => environment[name] === undefined || environment[name] === "" ? undefined : environment[name];
  const identity = value("PRISMATIX_IOS_IDENTITY") ?? config?.identity;
  const profile = value("PRISMATIX_IOS_PROVISIONING_PROFILE") ??
    (config?.provisioningProfile === undefined ? undefined : resolve(root, config.provisioningProfile));
  return {...(identity === undefined ? {} : {identity}), ...(profile === undefined ? {} : {profile}),
    ...(config?.entitlements === undefined ? {} : {entitlements: resolve(root, config.entitlements)})};
}

export interface IosExportInput {
  readonly distribution: string;
  readonly playerExecutable: string;
  readonly player: IosPlayer;
  readonly settings: IosSettings;
  readonly signing: {readonly identity?: string; readonly profile?: string; readonly entitlements?: string};
  /** Where <Name>.app (and <Name>.ipa) go. */
  readonly output: string;
  readonly appName: string;
  readonly onProgress?: (message: string) => void;
}

export interface IosExportResult {
  readonly app: string;
  readonly ipa?: string;
  readonly sdk: IosPlayer["sdk"];
  readonly signature: "identity" | "adhoc" | "unsigned";
  readonly bundleIdentifier: string;
  readonly resources: number;
  readonly icon: boolean;
  readonly warnings: readonly string[];
}

async function must(run: Run, command: string, args: readonly string[], what: string): Promise<string> {
  const result = await run(command, args);
  if (result.code !== 0) throw new IosExportError(`${what} failed (${command} exited with ${result.code})`,
    (result.stderr || result.stdout).trim().split(/\r?\n/u).slice(-12).join("\n"));
  return result.stdout;
}

/** Builds the app bundle (and the .ipa for devices) with Xcode's tools through `run`. */
export async function exportIos(input: IosExportInput, run: Run): Promise<IosExportResult> {
  const progress = input.onProgress ?? (() => {});
  const warnings: string[] = [];
  const app = join(input.output, `${input.appName}.app`);
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-ios-"));
  try {
    await mkdir(input.output, {recursive: true});
    const staged = join(scratch, `${input.appName}.app`);
    progress(`Copying the iOS Player (${input.player.sdk}, ${input.player.variant})`);
    await cp(input.player.app, staged, {recursive: true, verbatimSymlinks: true});
    await rm(join(staged, "_CodeSignature"), {recursive: true, force: true});
    let resources = 0;
    for (const path of await listFiles(input.distribution)) {
      if (!isIosResource(path, input.playerExecutable)) continue;
      const target = join(staged, ...path.split("/"));
      if (relative(staged, target).split(sep)[0] === input.player.executable)
        throw new IosExportError(`The game has a file named like the Player executable: ${path}`);
      await mkdir(dirname(target), {recursive: true});
      await copyFile(join(input.distribution, ...path.split("/")), target);
      resources += 1;
    }
    if (!(await lstat(join(staged, "Package", "manifest.json")).catch(() => undefined))?.isFile())
      throw new IosExportError(`The packed distribution ${input.distribution} has no Package/manifest.json`);
    const platform = input.player.sdk;
    const minimum = input.settings.minimumOsVersion;
    progress("Compiling the launch screen (ibtool)");
    const storyboard = join(scratch, "LaunchScreen.storyboard");
    await writeFile(storyboard, launchScreenStoryboard, "utf8");
    await must(run, "xcrun", ["ibtool", "--errors", "--warnings", "--output-format", "human-readable-text",
      "--target-device", "iphone", "--target-device", "ipad", "--minimum-deployment-target", minimum,
      "--compile", join(staged, "LaunchScreen.storyboardc"), storyboard], "Compiling the launch screen");
    let extra: Record<string, unknown> = {};
    if (input.settings.icon !== undefined) {
      progress(`Making the app icon from ${input.settings.icon} (sips, actool)`);
      const catalog = join(scratch, "Assets.xcassets");
      const iconSet = join(catalog, "AppIcon.appiconset");
      await mkdir(iconSet, {recursive: true});
      await writeFile(join(catalog, "Contents.json"), `${JSON.stringify({info: {author: "prismatix", version: 1}})}\n`);
      await writeFile(join(iconSet, "Contents.json"), appIconContents);
      // App Store icons are opaque 1024 px squares; sips scales the branding PNG.
      await must(run, "sips", ["-s", "format", "png", "-z", "1024", "1024", input.settings.icon,
        "--out", join(iconSet, "AppIcon-1024.png")], "Scaling the app icon");
      const partial = join(scratch, "icon-info.plist");
      await must(run, "xcrun", ["actool", catalog, "--compile", staged, "--platform", platform,
        "--minimum-deployment-target", minimum, "--app-icon", "AppIcon", "--target-device", "iphone",
        "--target-device", "ipad", "--output-partial-info-plist", partial, "--output-format", "human-readable-text"],
      "Compiling the app icon");
      const json = await must(run, "plutil", ["-convert", "json", "-o", "-", partial], "Reading actool's icon keys");
      try { extra = JSON.parse(json) as Record<string, unknown>; }
      catch { throw new IosExportError("actool's partial Info.plist is not readable"); }
    } else {
      warnings.push("No app icon: set distribution.ios.icon (or distribution.icon) to a square PNG of 1024 px; " +
        "the App Store refuses apps without one");
    }
    await writeFile(join(staged, "Info.plist"), plistXml(iosInfoPlist(input.settings, input.player, extra)), "utf8");
    await writeFile(join(staged, "PkgInfo"), "APPL????", "latin1");
    let signature: IosExportResult["signature"] = "unsigned";
    if (platform === "iphonesimulator") {
      progress("Signing ad hoc for the simulator");
      await must(run, "codesign", ["--force", "--sign", "-", "--timestamp=none", staged], "Signing the app ad hoc");
      signature = "adhoc";
    } else if (input.signing.identity !== undefined) {
      if (input.signing.profile === undefined)
        throw new IosExportError("Signing for devices needs a provisioning profile",
          "Set distribution.signing.ios.provisioningProfile or PRISMATIX_IOS_PROVISIONING_PROFILE to its .mobileprovision file");
      await copyFile(input.signing.profile, join(staged, "embedded.mobileprovision"));
      let entitlements = input.signing.entitlements;
      if (entitlements === undefined) {
        // The profile's own entitlements (application identifier, team) are what the app may claim.
        const decoded = await must(run, "security", ["cms", "-D", "-i", input.signing.profile], "Reading the provisioning profile");
        await writeFile(join(scratch, "profile.plist"), decoded, "utf8");
        const json = JSON.parse(await must(run, "plutil", ["-convert", "json", "-o", "-", join(scratch, "profile.plist")],
          "Reading the provisioning profile")) as {Entitlements?: Record<string, unknown>};
        if (json.Entitlements === undefined) throw new IosExportError("The provisioning profile lists no entitlements");
        entitlements = join(scratch, "entitlements.plist");
        await writeFile(entitlements, plistXml(json.Entitlements), "utf8");
      }
      progress(`Signing as ${input.signing.identity}`);
      await must(run, "codesign", ["--force", "--sign", input.signing.identity, "--entitlements", entitlements,
        "--timestamp=none", "--generate-entitlement-der", staged], "Signing the app");
      await must(run, "codesign", ["--verify", "--strict", "--verbose=2", staged], "Checking the app's signature");
      signature = "identity";
    } else {
      warnings.push("The device build is unsigned: set distribution.signing.ios.identity (or PRISMATIX_IOS_IDENTITY) and a " +
        "provisioning profile to sign it, or sign the .ipa with your distribution tool");
    }
    await rm(app, {recursive: true, force: true});
    await rename(staged, app).catch(async () => { await cp(staged, app, {recursive: true, verbatimSymlinks: true}); });
    let ipa: string | undefined;
    if (platform === "iphoneos") {
      progress("Writing the .ipa");
      const payload = join(scratch, "Payload");
      await mkdir(payload);
      await cp(app, join(payload, basename(app)), {recursive: true, verbatimSymlinks: true});
      ipa = join(input.output, `${input.appName}.ipa`);
      await rm(ipa, {force: true});
      await must(run, "ditto", ["-c", "-k", "--sequesterRsrc", "--keepParent", payload, ipa], "Writing the .ipa");
    }
    return {app, ...(ipa === undefined ? {} : {ipa}), sdk: platform, signature,
      bundleIdentifier: input.settings.bundleIdentifier, resources, icon: input.settings.icon !== undefined, warnings};
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}
