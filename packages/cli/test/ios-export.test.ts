// pack --target ios (experimental): the Player manifest, the game's settings
// and Info.plist, which files go into the bundle, and the Xcode tool steps
// (run through a recording stand-in, so this runs on any host; CI's macOS
// job runs the real tools and boots the result in the simulator).

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdir, mkdtemp, readFile, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {
  exportIos, iosInfoPlist, iosSettings, iosSigning, isIosResource, plistXml, resolveIosPlayer, type IosPlayer,
} from "../src/ios-export.js";
import {platformFindings} from "../src/extension-native.js";
import type {ExtensionManifest} from "@prisx/prismatix-authoring-sdk";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));

async function write(path: string, value: string | Buffer): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

async function playerBuild(root: string, sdk: "iphoneos" | "iphonesimulator"): Promise<string> {
  const directory = join(root, "ios", "shipped");
  await write(join(directory, "PrismatiXPlayer.app", "PrismatiXPlayer"), "mach-o");
  await write(join(directory, "PrismatiXPlayer.app", "Info.plist"), "<plist/>");
  await write(join(directory, "prismatix-player.json"), JSON.stringify({format: "PrismatiXIOSPlayer", schemaRevision: 1,
    variant: "shipped", sdk, bundle: "PrismatiXPlayer.app", executable: "PrismatiXPlayer", minimumOsVersion: "15.0",
    engineVersion: "0.1.0", sdlVersion: "3.4.0"}));
  return directory;
}

test("the iOS Player manifest names the bundle, SDK and deployment target", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-ios-player-"));
  const directory = await playerBuild(root, "iphonesimulator");
  for (const argument of [directory, join(directory, "PrismatiXPlayer.app")]) {
    const player = await resolveIosPlayer(argument);
    assert.deepEqual([player.sdk, player.variant, player.executable, player.minimumOsVersion],
      ["iphonesimulator", "shipped", "PrismatiXPlayer", "15.0"]);
  }
  await assert.rejects(resolveIosPlayer(root), /No iOS Player manifest.*/u);
  await write(join(root, "bad", "prismatix-player.json"), JSON.stringify({format: "PrismatiXAndroidPlayer"}));
  await assert.rejects(resolveIosPlayer(join(root, "bad")), /is not an iOS Player manifest/u);
});

test("iOS settings come from distribution.ios, the macOS identifier and the project", () => {
  const facts = {id: "hikari", name: "Hikari's Day", width: 1920, height: 1080, version: "1.2.0-beta.3", root: "/game",
    icon: "Assets/icon.png"};
  const defaults = iosSettings(facts, undefined, {minimumOsVersion: "15.0"});
  assert.deepEqual(defaults, {bundleIdentifier: "com.example.hikari", name: "Hikari's Day", displayName: "Hikari's Day",
    shortVersion: "1.2.0", buildVersion: "1.2.0", orientation: "landscape", minimumOsVersion: "15.0", multitasking: false,
    icon: resolve("/game", "Assets/icon.png")});
  const custom = iosSettings({...facts, width: 1080, height: 1920, macBundleIdentifier: "jp.hikari.mac"},
    {displayName: "Hikari", minimumOsVersion: "14.0", multitasking: true}, {minimumOsVersion: "15.0"});
  assert.deepEqual([custom.bundleIdentifier, custom.displayName, custom.orientation, custom.minimumOsVersion, custom.multitasking],
    ["jp.hikari.mac", "Hikari", "portrait", "15.0", true], "never below the Player's own deployment target");
  assert.equal(iosSettings({...facts, icon: "icon.ico"}, undefined, {minimumOsVersion: "15.0"}).icon, undefined);
  assert.equal(iosSettings({...facts, version: "7"}, {bundleIdentifier: "jp.hikari.ios", minimumOsVersion: "17.2"},
    {minimumOsVersion: "15.0"}).shortVersion, "7.0.0");
});

test("the game's Info.plist is full screen, landscape and explicit about App Transport Security", () => {
  const settings = iosSettings({id: "hikari", name: "A very long game name", width: 16, height: 9, root: "/g"}, undefined,
    {minimumOsVersion: "15.0"});
  const plist = iosInfoPlist(settings, {executable: "PrismatiXPlayer", sdk: "iphoneos"}, {CFBundleIcons: {x: 1}});
  assert.equal(plist.CFBundleExecutable, "PrismatiXPlayer");
  assert.equal(plist.CFBundleName, "A very long gam", "CFBundleName keeps 15 characters");
  assert.deepEqual(plist.UISupportedInterfaceOrientations, ["UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight"]);
  assert.deepEqual([plist.UIRequiresFullScreen, plist.UIStatusBarHidden, plist.UILaunchStoryboardName], [true, true, "LaunchScreen"]);
  assert.deepEqual(plist.NSAppTransportSecurity, {NSAllowsArbitraryLoads: false});
  assert.deepEqual(plist.CFBundleSupportedPlatforms, ["iPhoneOS"]);
  assert.deepEqual(plist.CFBundleIcons, {x: 1});
  const xml = plistXml({Name: "A & <B>", On: true, Off: false, Count: 2, List: ["x"], Nested: {Key: "v"}});
  assert.match(xml, /<key>Name<\/key>\n\t<string>A &amp; &lt;B&gt;<\/string>/u);
  assert.match(xml, /<key>On<\/key>\n\t<true\/>\n\t<key>Off<\/key>\n\t<false\/>\n\t<key>Count<\/key>\n\t<integer>2<\/integer>/u);
  assert.match(xml, /<array>\n\t\t<string>x<\/string>\n\t<\/array>/u);
  assert.ok(xml.startsWith("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist"));
});

test("the app bundle carries game data and notices, never desktop binaries or native extensions", () => {
  assert.equal(isIosResource("Content.pdx", "PrismatiXPlayer"), true);
  assert.equal(isIosResource("Package/manifest.json", "PrismatiXPlayer"), true);
  assert.equal(isIosResource("Notices/LICENSE", "PrismatiXPlayer"), true);
  for (const path of ["PrismatiXPlayer", "SDL3.dll", "libavcodec.dylib", "libx.so.62", "Plugins/dice/dice.dylib",
    "Package/cli-package-provenance.json", ".prismatix-output.json"])
    assert.equal(isIosResource(path, "PrismatiXPlayer"), false, path);
  const extension = (manifest: Record<string, unknown>) => ({manifestPath: "Extensions/x/extension.json",
    manifest: {id: "x", ...manifest} as unknown as ExtensionManifest});
  assert.deepEqual(platformFindings([extension({platforms: ["web"]})], {kind: "ios"}), []);
  assert.deepEqual(platformFindings([extension({native: {abi: 1, services: [], libraries: {}}})], {kind: "ios"})
    .map((item) => item.code), ["PXCLIEXT1101"]);
});

async function exportFixture(sdk: "iphoneos" | "iphonesimulator", signing: {identity?: string; profile?: string} = {}) {
  const root = await mkdtemp(join(tmpdir(), "prismatix-ios-export-"));
  const player = await resolveIosPlayer(await playerBuild(root, sdk));
  const distribution = join(root, "package");
  await write(join(distribution, "PrismatiXPlayer"), "desktop player");
  await write(join(distribution, "libSDL3.dylib"), "desktop library");
  await write(join(distribution, "Content.pdx"), "content");
  await write(join(distribution, "Package", "manifest.json"), "{}");
  await write(join(distribution, "Notices", "LICENSE"), "MIT");
  await write(join(root, "icon.png"), "png");
  const calls: string[][] = [];
  const run = async (command: string, args: readonly string[]) => {
    calls.push([command, ...args]);
    if (command === "plutil") return {code: 0, stdout: JSON.stringify(args.at(-1)!.endsWith("profile.plist")
      ? {Entitlements: {"application-identifier": "ABCDE12345.jp.hikari"}} : {CFBundleIcons: {CFBundlePrimaryIcon: {}}}), stderr: ""};
    if (command === "security") return {code: 0, stdout: "<plist/>", stderr: ""};
    return {code: 0, stdout: "", stderr: ""};
  };
  const settings = iosSettings({id: "hikari", name: "Hikari", width: 16, height: 9, root, icon: "icon.png"}, undefined, player);
  const result = await exportIos({distribution, playerExecutable: "PrismatiXPlayer", player: player as IosPlayer, settings,
    signing, output: join(root, "dist"), appName: "Hikari"}, run);
  return {root, result, calls};
}

test("a simulator build is signed ad hoc and gets the launch screen, icon and Info.plist", async () => {
  const {root, result, calls} = await exportFixture("iphonesimulator");
  assert.deepEqual([result.sdk, result.signature, result.ipa, result.resources, result.icon], ["iphonesimulator", "adhoc", undefined, 3, true]);
  const app = join(root, "dist", "Hikari.app");
  assert.equal(await readFile(join(app, "Content.pdx"), "utf8"), "content");
  assert.equal(await readFile(join(app, "PrismatiXPlayer"), "utf8"), "mach-o", "the iOS Player, not the desktop one");
  await assert.rejects(stat(join(app, "libSDL3.dylib")));
  const plist = await readFile(join(app, "Info.plist"), "utf8");
  assert.match(plist, /<key>CFBundleIdentifier<\/key>\n\t<string>com\.example\.hikari<\/string>/u);
  assert.match(plist, /<key>CFBundleIcons<\/key>/u, "actool's icon keys are merged");
  assert.deepEqual(calls.map((call) => call.slice(0, 2).join(" ")), ["xcrun ibtool", "sips -s", "xcrun actool", "plutil -convert", "codesign --force"]);
  assert.ok(calls[2]!.includes("iphonesimulator"));
  assert.deepEqual(calls.at(-1)!.slice(0, 5), ["codesign", "--force", "--sign", "-", "--timestamp=none"]);
  assert.match(calls.at(-1)!.at(-1)!, /Hikari\.app$/u, "the staged bundle is signed before it is published");
});

test("a device build is unsigned in an .ipa, or signed with the identity and the profile's entitlements", async () => {
  const unsigned = await exportFixture("iphoneos");
  assert.deepEqual([unsigned.result.signature, unsigned.result.ipa], ["unsigned", join(unsigned.root, "dist", "Hikari.ipa")]);
  assert.match(unsigned.result.warnings.join("\n"), /device build is unsigned/u);
  assert.deepEqual(unsigned.calls.at(-1)!.slice(0, 5), ["ditto", "-c", "-k", "--sequesterRsrc", "--keepParent"]);
  const profileRoot = await mkdtemp(join(tmpdir(), "prismatix-ios-profile-"));
  const profile = join(profileRoot, "Hikari.mobileprovision");
  await write(profile, "profile");
  const signed = await exportFixture("iphoneos", {identity: "Apple Distribution: Hikari Works (ABCDE12345)", profile});
  assert.equal(signed.result.signature, "identity");
  assert.equal(await readFile(join(signed.root, "dist", "Hikari.app", "embedded.mobileprovision"), "utf8"), "profile");
  const codesign = signed.calls.find((call) => call[0] === "codesign" && call.includes("--entitlements"))!;
  assert.ok(codesign.includes("Apple Distribution: Hikari Works (ABCDE12345)"));
  await assert.rejects(exportFixture("iphoneos", {identity: "Apple Distribution: X (ABCDE12345)"}), /needs a provisioning profile/u);
  assert.deepEqual(iosSigning({identity: "A", provisioningProfile: "signing/p.mobileprovision"}, "/game",
    {PRISMATIX_IOS_IDENTITY: "B"}), {identity: "B", profile: resolve("/game", "signing/p.mobileprovision")});
});

test("pack --target ios needs a Mac, and --ios-player needs --target ios", async (t) => {
  const usage = spawnSync(process.execPath, [cli, "pack", "--ios-player", "x"], {encoding: "utf8"});
  assert.equal(usage.status, 2);
  assert.match(usage.stderr, /--ios-player requires --target ios/u);
  if (process.platform === "darwin") { t.skip("this host is a Mac"); return; }
  const root = await mkdtemp(join(tmpdir(), "prismatix-ios-host-"));
  await write(join(root, "prismatix.json"), JSON.stringify({name: "Game", id: "game"}));
  const result = spawnSync(process.execPath, [cli, "pack", root, "--target", "ios", "--ios-player", root], {encoding: "utf8"});
  assert.equal(result.status, 1);
  assert.match(result.stderr, /needs a Mac with Xcode/u);
});
