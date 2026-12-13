// Packing a compiled artifact with the native Packager into a distribution,
// for this platform and the others.
import {createHash} from "node:crypto";
import {existsSync} from "node:fs";
import {lstat, mkdtemp, readdir, readFile, realpath, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, extname, isAbsolute, join, relative, sep} from "node:path";
import {
  type AuthoringDiagnostic, type ExtensionManifest, type NativeExtensionPlatform, nativeExtensionPlatforms,
  nativePlatformFiles, type ProjectDistribution, projectDistributionError, type ProjectDocument,
  type ProjectSigning, isNativeExtensionPlatform, validateDocument,
} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, progress, progressDue} from "../cli/diagnostics.js";
import {writeStderr, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {assessPackageDiskSpace, availableBytesForOutput, formatDiskBytes} from "../disk-space.js";
import {archiveDistribution, archiveExtension} from "../distribution-archive.js";
import {
  distributionDataRoot, finishMacAppBundle, machOCodeSignature, machOForeignDependencies, machOSlices,
} from "../distribution-layout.js";
import {type BuildTarget, platformFindings, resolveNativeUserFiles, stageNativePlugins} from "../extension-native.js";
import {fontLicenceWarnings, stageProjectLicences} from "../project-licenses.js";
import {projectExtensions} from "../extension-scaffold.js";
import {macSigningCredentials, macSigningIdentity, signMacAppBundle, signMacAppWithIdentity} from "../macos-signing.js";
import {
  resolveWindowsSigning, signWindowsFiles, type WindowsSigningPlan, WindowsSigningError, windowsFilesToSign,
  windowsSigningRequested, peSigned,
} from "../windows-signing.js";
import {outputOwnershipMarker, publishDirectory, type PublishedInput, publishedInputs} from "../output-safety.js";
import {
  packageContentKey, packageRetentionKey, refreshRuntimePackageIfMatching, retainPackageIfMatching,
  reusedArchiveInputs, runtimeOutputsMatch, runtimeReplacementFiles, writePackageProvenance,
} from "../package-retain.js";
import {debugPackagerHint} from "../package-tool-hint.js";
import {reuseRecordMatches, writeReuseRecord} from "../reuse-records.js";
import {
  addPlatformCommand, type DesktopPlatform, hostPlatform, isDesktopPlatform, locatePlatformRuntime,
  platformLabels, platformOs, PlatformRuntimeMissing,
} from "../platform-runtime.js";
import {
  distributionLineage, readReleaseLineage, recordReleaseLineage,
  releaseLineageFile, saveMigrationHint,
} from "../release-lineage.js";
import {discoverRuntimeBundle, discoverRuntimeTool, RuntimeDiscoveryFailure} from "../runtime-discovery.js";
import {buildProject, placeholderImagesMarker, provisionalIdsMarker, transcodeToolFor} from "./build.js";
import {object, pathWithin, projectFile, readJson} from "./common.js";
import {
  discoveryDiagnostic, failedPackageDiagnostics, packageEvents, packageOutputObserver, PackagerFailure,
  runProcess, runtimeOptions, verifyPackagedContents,
} from "./native.js";

export interface PackageBranding {
  readonly executableName?: string;
  readonly icon?: string;
  readonly iconSha256?: string;
  readonly productName?: string;
  readonly companyName?: string;
  readonly copyright?: string;
  readonly version?: string;
  readonly layout?: "flat" | "bundled";
  readonly engineFolder?: string;
  readonly bundleIdentifier?: string;
  /** distribution.signing: tools and identities only; secrets come from the environment. */
  readonly signing?: ProjectSigning;
  /** The project folder, which signing paths (entitlements) are relative to. */
  readonly projectRoot?: string;
}

// `distribution` in prismatix.json names the shipped executable, its icon,
// version information and layout. It is read from the author manifest even
// when packing a prebuilt artifact: branding is a distribution choice, not
// compiled content.
export async function packageBranding(projectArgument: string | undefined): Promise<PackageBranding> {
  const location = await resolveProjectPath(projectArgument);
  if (!location.manifestExists || basename(location.projectPath) !== "prismatix.json") return {};
  const raw = object(await readJson(location.projectPath));
  if (raw?.distribution === undefined) return {};
  const error = projectDistributionError(raw.distribution);
  if (error !== undefined)
    throw new PackagerFailure([diagnostic("PXCLI1221", error, location.projectPath)]);
  const distribution = raw.distribution as ProjectDistribution;
  const fields: PackageBranding = Object.fromEntries(Object.entries({
    executableName: distribution.executableName, productName: distribution.productName,
    companyName: distribution.companyName, copyright: distribution.copyright,
    version: distribution.version, layout: distribution.layout,
    engineFolder: distribution.layout === "flat" ? undefined : distribution.engineFolder,
    bundleIdentifier: distribution.macos?.bundleIdentifier,
    signing: distribution.signing, projectRoot: distribution.signing === undefined ? undefined : location.root,
  }).filter(([, value]) => value !== undefined));
  if (distribution.icon === undefined) return fields;
  const icon = projectFile(location.root, distribution.icon);
  const info = await lstat(icon).catch(() => undefined);
  if (info === undefined || !info.isFile() || info.size > 4 * 1024 * 1024)
    throw new PackagerFailure([diagnostic("PXCLI1221",
      "distribution.icon must name a regular .ico or .png file of at most 4 MiB", location.projectPath, distribution.icon)]);
  const bytes = await readFile(icon);
  const size = pngSize(bytes);
  if (size !== undefined && (size.width !== size.height || size.width < 256))
    progress({severity: "warning", code: "PXCLI1225",
      message: `Warning: distribution.icon is ${size.width}x${size.height}; ` +
        "a square PNG of at least 256x256 gives sharp icons at every size"});
  const iconSha256 = createHash("sha256").update(bytes).digest("hex");
  return {...fields, icon, iconSha256};
}

/** The pixel size from a PNG's IHDR chunk, or undefined for anything else. */
export function pngSize(bytes: Buffer): {width: number; height: number} | undefined {
  if (bytes.length < 24 || bytes.readUInt32BE(0) !== 0x89504e47 || bytes.toString("latin1", 12, 16) !== "IHDR")
    return undefined;
  return {width: bytes.readUInt32BE(16), height: bytes.readUInt32BE(20)};
}

// prismatix.json `distribution` may name the output folder, compression and
// shard count so every build of a project packs the same way.
export async function applyDistributionDefaults(options: Options): Promise<void> {
  const location = await resolveProjectPath(options.positional[0]);
  if (!location.manifestExists || basename(location.projectPath) !== "prismatix.json") return;
  const distribution = object(object(await readJson(location.projectPath))?.distribution);
  if (distribution === undefined) return;
  const defaults: Record<string, string | undefined> = {
    output: typeof distribution.output === "string"
      ? resolve(location.root, distribution.output) : undefined,
    compression: typeof distribution.compression === "string" ? distribution.compression : undefined,
    "archive-shards": typeof distribution.archiveShards === "number"
      ? String(distribution.archiveShards) : undefined,
  };
  for (const [name, value] of Object.entries(defaults))
    if (value !== undefined && !options.values.has(name)) options.values.set(name, value);
}

/**
 * The code signing a pack does for `targetOs`: none for development packs,
 * the packages Android and the web convert, `--check` and `--no-sign`. A
 * Windows plan is resolved here, so a missing certificate or tool fails
 * before anything is built; a codesign identity off a Mac fails here too.
 */
export async function signingSetup(options: Options, branding: PackageBranding, targetOs: string, settings: {
  readonly development?: boolean; readonly intermediate?: boolean;
} = {}): Promise<{windows?: WindowsSigningPlan; macIdentity?: string}> {
  if (options.flags.has("no-sign") || options.flags.has("check") || settings.development === true ||
      settings.intermediate === true) return {};
  const signing = branding.signing;
  const manifest = branding.projectRoot === undefined ? options.positional[0] : join(branding.projectRoot, "prismatix.json");
  if (targetOs === "win32" && windowsSigningRequested(signing?.windows)) {
    try {
      return {windows: await resolveWindowsSigning(signing?.windows,
        branding.productName === undefined ? {} : {description: branding.productName})};
    } catch (error) {
      if (error instanceof WindowsSigningError)
        throw new PackagerFailure([diagnostic("PXCLI1290", `Cannot sign the Windows build: ${error.message}`, manifest, error.hint)]);
      throw error;
    }
  }
  if (targetOs === "darwin") {
    const identity = macSigningIdentity(signing?.macos);
    if (identity === undefined || macSigningCredentials().p12 !== undefined) return {};
    if (process.platform !== "darwin")
      throw new PackagerFailure([diagnostic("PXCLI1291",
        "Cannot sign the macOS build: distribution.signing.macos.identity signs with codesign and your keychain, which only a Mac has",
        manifest, "Pack the macOS build on a Mac (macos-latest in CI), or sign it from any computer with rcodesign: " +
          "PRISMATIX_MACOS_P12 and PRISMATIX_MACOS_P12_PASSWORD (docs/shipping.md, Signing macOS apps from any computer). " +
          "`--no-sign` packs it ad hoc for testing.")]);
    return {macIdentity: identity};
  }
  return {};
}

/** A compiled artifact `pack --platform` builds once and packs for every platform. */
export interface PrebuiltArtifact {
  readonly root: string;
  readonly artifactRoot: string;
  readonly project: ProjectDocument;
  readonly startScript: string;
  readonly sourceMap: string;
  readonly protectedPaths: readonly string[];
}

/**
 * Whether a player can reach the Licenses screen: the stock title or
 * settings (both have the button) is in use, or one of the project's own
 * screens names the licenses.open action.
 */
export async function licensesReachable(artifactRoot: string,
  project: {readonly uiEntryPoints: Readonly<Record<string, string>>}): Promise<boolean> {
  if (project.uiEntryPoints.title === undefined || project.uiEntryPoints.settings === undefined) return true;
  for (const scene of Object.values(project.uiEntryPoints)) {
    const text = await readFile(projectFile(artifactRoot, scene), "utf8").catch(() => "");
    if (text.includes("\"licenses.open\"")) return true;
  }
  return false;
}

export async function packProject(options: Options, settings: {
  /** A local development pack (`run --dev`): never records release lineage in the project. */
  readonly development?: boolean;
  /** A package another target converts (Android, Web): always the plain flat layout. */
  readonly intermediate?: boolean;
  /** The desktop platform to pack for (`pack --platform`); the host's when absent. */
  readonly platform?: DesktopPlatform;
  /**
   * The native extension files an intermediate package carries in Plugins/
   * (Android: android-arm64); without it an intermediate package has none.
   */
  readonly nativePlatform?: NativeExtensionPlatform;
  /** Content already compiled for this pack; nothing is built. */
  readonly prebuilt?: PrebuiltArtifact;
  /** `run --dev`: media the Player reads from the project folder, not packed (Packager externalInputs). */
  readonly externalInputs?: readonly string[];
  /**
   * `run --dev`: no archives and no second validation of what the build just
   * compiled (Packager looseContent). The Player reads the artifact and the
   * project folder in place.
   */
  readonly looseContent?: boolean;
  /**
   * `run --dev` while its game runs from the output: the package must stay
   * as it is. When the loose package cannot be kept, nothing is written and
   * the result says `held` (the running Player has to go first).
   */
  readonly keepPackage?: boolean;
  /**
   * --json: whether the Packager's own records go on to stdout, as `build`
   * and `pack` pass them. false for a command whose stdout is one result
   * object (`publish`): the records become progress records on stderr.
   */
  readonly packagerRecordsOnStdout?: boolean;
} = {}): Promise<{output: string; player: string;
  validatedOnly?: boolean; deferredMediaCount?: number; retained?: boolean;
  /** keepPackage: the package needs rebuilding and was left alone. */
  held?: boolean;
  /** The distribution's name: its executable name, else the game id. */
  name: string; platform?: DesktopPlatform; signature?: "developer-id" | "adhoc" | "none"; notarized?: boolean;
  /** Windows: the files Authenticode-signed with distribution.signing.windows. */
  windowsSignature?: {tool: "signtool" | "osslsigncode"; files: number; timestamped: boolean}}> {
  await applyDistributionDefaults(options);
  // Branding and signing are distribution choices read before building, so
  // a broken distribution block or a missing certificate fails at once.
  const branding = await packageBranding(options.positional[0]);
  const signingTargetOs = settings.platform === undefined ? process.platform : platformOs(settings.platform);
  const signingPlan = await signingSetup(options, branding, signingTargetOs, settings);
  try {
    return await packProjectSigned(options, settings, branding, signingPlan);
  } finally {
    await signingPlan.windows?.dispose();
  }
}

/** An artifact with temporary Story save IDs or stand-in pictures never ships
 * (a development pack, run --dev, is not shipped and plays it). */
function refuseUnshippableArtifact(artifactRoot: string): void {
  if (existsSync(projectFile(artifactRoot, provisionalIdsMarker)))
    throw new PackagerFailure([diagnostic("PXCLI1150",
      "This artifact is a development build or was built with --provisional-ids: Story lines may have temporary save IDs",
      artifactRoot, "Run prismatix ids --sync --write, then prismatix build --artifact-only (without --provisional-ids)")]);
  if (existsSync(projectFile(artifactRoot, placeholderImagesMarker)))
    throw new PackagerFailure([diagnostic("PXCLI1151",
      "This artifact is a development build or was built with --placeholder-images: missing pictures may be stand-ins",
      artifactRoot, "Add any missing pictures, then prismatix build --artifact-only (without --placeholder-images)")]);
}

async function packProjectSigned(options: Options, settings: Parameters<typeof packProject>[1] & object,
  branding: PackageBranding, signingPlan: {windows?: WindowsSigningPlan; macIdentity?: string}):
  ReturnType<typeof packProject> {
  let packager: string;
  let player: string;
  const foreign = settings.platform !== undefined && settings.platform !== hostPlatform;
  // A supplied artifact that never ships is refused before the Runtime tools
  // are looked for: the fix is in the artifact, whatever is installed.
  const supplied = settings.prebuilt === undefined ? options.values.get("artifact") : undefined;
  if (supplied !== undefined && settings.development !== true) refuseUnshippableArtifact(resolve(supplied));
  try {
    if (foreign) {
      packager = (await discoverRuntimeTool("packager", runtimeOptions(options))).path;
      player = "";
    } else {
      const bundle = await discoverRuntimeBundle(["packager", "player"] as const, runtimeOptions(options));
      packager = bundle.packager.path;
      player = bundle.player.path;
      progress({severity: "information", code: "PXCLI1205",
        message: "Using Runtime tools", packagerSource: bundle.packager.source, playerSource: bundle.player.source});
    }
  } catch (error) {
    if (error instanceof RuntimeDiscoveryFailure) {
      throw new PackagerFailure([discoveryDiagnostic("PXCLI1204",
        `PrismatiX ${error.tool} could not be discovered`, error, options.positional[0])]);
    }
    throw error;
  }
  if (foreign) {
    // Another platform's Player: the host's Packager lays it out.
    const location = await resolveProjectPath(options.positional[0]);
    try {
      const runtime = await locatePlatformRuntime(location.root, settings.platform!);
      player = runtime.player;
      progress({severity: "information", code: "PXCLI1205", message: `Using the ${platformLabels[settings.platform!]} runtime`,
        platform: settings.platform, packagerSource: "host runtime", playerSource: runtime.source});
    } catch (error) {
      if (error instanceof PlatformRuntimeMissing)
        throw new PackagerFailure([diagnostic("PXCLI1270", error.message, options.positional[0],
          `Run \`${addPlatformCommand(settings.platform!)}\` once in this project. Checked: ${error.attempts.join("; ")}`)]);
      throw error;
    }
  }
  const targetOs: string = settings.platform === undefined ? process.platform : platformOs(settings.platform);
  const temp = await mkdtemp(join(tmpdir(), "prismatix-pack-"));
  try {
    const suppliedArtifact = settings.prebuilt === undefined ? options.values.get("artifact") : undefined;
    let root: string;
    let artifactRoot: string;
    let project: ProjectDocument;
    let protectedPaths: string[];
    let startScript = "Runtime/main.pxir";
    let sourceMap = "Runtime/main.pxmap";
    if (settings.prebuilt !== undefined) {
      ({root, artifactRoot, project, startScript, sourceMap} = settings.prebuilt);
      protectedPaths = [...settings.prebuilt.protectedPaths];
    } else if (suppliedArtifact === undefined) {
      const built = await buildProject(options.positional[0], join(temp, "artifact"),
        undefined, options.values.get("ui-registry"), options.values.get("runtime"),
        packager, undefined, undefined, transcodeToolFor(options, packager), settings.development, false,
        settings.development, settings.development, options.flags.has("pseudo-localize"));
      root = built.root;
      artifactRoot = built.output;
      project = built.artifact.project;
      startScript = built.artifact.runtimeIrPath;
      sourceMap = built.artifact.sourceMapPath;
      protectedPaths = [...built.protectedPaths, artifactRoot];
    } else {
      // A published artifact is already compiled. In particular, do not
      // re-parse a possibly edited author project when distributing it.
      const location = await resolveProjectPath(options.positional[0]);
      root = location.root;
      artifactRoot = resolve(suppliedArtifact);
      const validated = validateDocument<ProjectDocument>("project",
        await readJson(projectFile(artifactRoot, "project.pxproject")),
        "project.pxproject");
      if (!validated.valid || validated.value === undefined)
        throw new PackagerFailure(validated.diagnostics);
      project = validated.value;
      protectedPaths = [location.projectPath, artifactRoot,
        ...["Story", "Assets", "Content", "Scripts", "Extensions"].map((name) => join(root, name))];
    }
    const inputs = await publishedInputs(artifactRoot, (value) => {
      if (!progressDue("scan-artifact", value.files, undefined, value.done)) return;
      progress({
        event: "progress", severity: "information", code: "PXCLI1212",
        phase: "scan-artifact", current: value.files, bytes: value.bytes, done: value.done,
        ...(value.input === undefined ? {} : {input: value.input}),
        message: `Scanning artifact: ${value.files} files, ` +
          `${(value.bytes / 1024 ** 2).toFixed(1)} MiB indexed${value.done ? " (done)" : ""}`,
      });
    });
    for (const required of ["project.pxproject", startScript, sourceMap]) {
      if (!inputs.some((input) => input.uri === required))
        throw new Error(`Compiled artifact is missing ${required}: ${artifactRoot}`);
    }
    const output = resolve(options.values.get("output") ?? join(root, "dist", project.id));
    const compression = options.values.get("compression") ?? "balanced";
    const publisherKeyPath = options.values.get("publisher-key");
    let publisherPublicKey: string | undefined;
    if (publisherKeyPath !== undefined) {
      const path = resolve(publisherKeyPath);
      const info = await stat(path);
      if (!info.isFile() || info.size > 256)
        throw new Error(`Publisher key is not a bounded regular file: ${path}`);
      publisherPublicKey = (await readFile(path, "utf8")).trim();
      if (!/^04[0-9a-f]{128}$/u.test(publisherPublicKey))
        throw new Error(`Publisher key must contain a lowercase SEC1 P-256 point: ${path}`);
    }
    // The project records its last release (.prismatix-release/lineage.json).
    // Saves of every release load in later ones; the record only says which
    // version shipped last, so a changed version without a migration is noted.
    const releaseLineage = await readReleaseLineage(root, project.id) ??
      await distributionLineage(output, project.id);
    const migrationHint = saveMigrationHint(project, releaseLineage);
    if (migrationHint !== undefined)
      progress({severity: "information", code: "PXCLI1223", message: migrationHint});
    // Players find the licences the game ships (its Notices/ folder) on the
    // Licenses screen: from the stock title or settings, or a screen of the
    // project's own that opens it (actions.screen.licenses).
    if (settings.development !== true && !await licensesReachable(artifactRoot, project))
      progress({severity: "warning", code: "PXCLI1229",
        message: "Warning: no screen opens the Licenses screen (licenses.open): players cannot read the licences " +
          "the game ships. Add a button with action={actions.screen.licenses} to your title or settings screen"});
    const recordLineage = async () => {
      if (settings.development === true) return;
      const packed = await distributionLineage(output, project.id);
      if (packed !== undefined && await recordReleaseLineage(root, project.id, packed))
        progress({severity: "information", code: "PXCLI1224",
          message: `Recorded this release in ${join(root, releaseLineageFile)}.`});
    };
    const packagedPlayer = branding.executableName === undefined ? basename(player)
      : branding.executableName + extname(player);
    const distributionName = branding.executableName ?? project.id;
    const platformField = settings.platform === undefined ? {} : {platform: settings.platform};
    let signature: "developer-id" | "adhoc" | "none" | undefined;
    let notarized = false;
    let windowsSignature: {tool: "signtool" | "osslsigncode"; files: number; timestamped: boolean} | undefined;
    // Shipped distributions use the platform's layout (a macOS .app, Linux
    // lib/ + .desktop) and the author's Windows layout; run --dev and the
    // packages Android and Web convert stay flat.
    const plainLayout = settings.development === true || settings.intermediate === true;
    // Windows distributions keep only the executable at the top level unless
    // the author asks for "flat"; other platforms have their own layouts.
    const layout = plainLayout || targetOs !== "win32" ? "flat" : branding.layout ?? "bundled";
    const platformLayout = !plainLayout;
    // Version information defaults to the project's version.
    const version = branding.version ??
      (/^[^\u0000-\u001f\u007f]{1,256}$/u.test(project.version) ? project.version : undefined);
    const requestPlan = {
      format: "PrismatiXPackageRequest", schemaRevision: 1,
      gameId: project.id, playerExecutable: player, title: project.name,
      ...(branding.executableName === undefined ? {} : {executableName: branding.executableName}),
      ...(branding.icon === undefined ? {} : {icon: branding.icon}),
      // The Packager names the product after the title unless told otherwise.
      ...(branding.productName === undefined ? {} : {productName: branding.productName}),
      ...(version === undefined ? {} : {version}),
      ...(branding.companyName === undefined ? {} : {companyName: branding.companyName}),
      ...(branding.copyright === undefined ? {} : {copyright: branding.copyright}),
      ...(layout === "bundled" ? {layout, engineFolder: branding.engineFolder ?? "Engine"} : {}),
      ...(platformLayout ? {platformLayout} : {}),
      ...(branding.bundleIdentifier === undefined ? {} : {bundleIdentifier: branding.bundleIdentifier}),
      ...(settings.platform === undefined ? {} : {targetPlatform: settings.platform}),
      width: project.resolution.width, height: project.resolution.height,
      startScript, sourceMap,
      startRoute: project.entry.ui,
      routes: Object.entries(project.uiEntryPoints).map(([id, scene]) => ({id, scene})),
      contentVersion: project.contentVersion, saveVersion: project.saveVersion,
      graphicsTier: project.graphicsTier ?? "basic",
      saveMigrations: project.saveMigrations ?? [],
      extensions: project.extensions,
      encryption: options.flags.has("encrypt"),
      ...(publisherPublicKey === undefined ? {} : {publisherPublicKey}),
      compression,
      archiveShards: Number(options.values.get("archive-shards") ?? "1"),
      inputs,
      ...(settings.externalInputs === undefined || settings.externalInputs.length === 0 ? {}
        : {externalInputs: ((packed) => settings.externalInputs!.filter((uri) => !packed.has(uri)))(new Set(inputs.map((input) => input.uri)))}),
      ...(settings.looseContent === true ? {looseContent: true} : {}),
    };
    if (options.flags.has("check")) {
      const requestPath = join(temp, "validate-request.json");
      await writeFile(requestPath, `${JSON.stringify({...requestPlan,
        requestId: `cli-check-${process.pid}`,
        projectRoot: artifactRoot, outputDir: output,
        cancelFile: join(temp, ".cancel-validation")})}\n`, "utf8");
      const scriptTool = [".js", ".mjs", ".cjs"].includes(extname(packager).toLowerCase());
      const result = await runProcess(scriptTool ? process.execPath : packager,
        [...(scriptTool ? [packager] : []), "--validate-request", requestPath,
          ...(options.flags.has("verify-media") ? ["--verify-media"] : [])],
        undefined, root, false, packageOutputObserver("Packaging", settings.packagerRecordsOnStdout !== false));
      if (result.stderr.length > 0) writeStderr(result.stderr);
      const events = packageEvents(result.stdout);
      const failed = failedPackageDiagnostics(events);
      if (failed.length > 0) throw new PackagerFailure(failed);
      const validated = events.find(event => event.event === "validated");
      if (result.code !== 0 || validated === undefined ||
          !Number.isSafeInteger(validated.deferredMediaCount) ||
          Number(validated.deferredMediaCount) < 0 ||
          Number(validated.deferredMediaCount) > inputs.length ||
          (options.flags.has("verify-media") && validated.deferredMediaCount !== 0))
        throw new PackagerFailure([diagnostic("PXCLI1219",
          result.code === 0
            ? "Packager did not confirm native package validation"
            : `Packager validation exited with code ${result.code}`,
          options.positional[0])]);
      const deferredMediaCount = Number(validated.deferredMediaCount);
      progress({event: "progress", severity: "information", code: "PXCLI1220",
        phase: "validate-package", current: inputs.length, total: inputs.length,
        message: `Package preflight passed: ${inputs.length} inputs, ` +
          `${deferredMediaCount} media hashes deferred; no distribution written`});
      return {output, player: join(output, packagedPlayer), validatedOnly: true,
        deferredMediaCount, name: distributionName, ...platformField};
    }
    // The icon's bytes, not only its path, decide whether a package is reusable.
    const keyedPlan = branding.iconSha256 === undefined ? requestPlan
      : {...requestPlan, iconSha256: branding.iconSha256};
    // A development pack remembers the tools' fingerprints by file identity.
    const toolCache = settings.development === true && pathWithin(join(root, ".prismatix"), output)
      ? join(root, ".prismatix") : undefined;
    // A loose package is the Player and its manifest. Story, UI and media
    // edits do not change it: keep it while the request, the tools and the few
    // inputs its manifest reads (the project document, the route scenes and
    // effects) are the same.
    const looseKey = settings.looseContent !== true || suppliedArtifact === undefined ? undefined
      : await packageRetentionKey(packager, player, artifactRoot, {...keyedPlan, externalInputs: undefined,
        inputs: inputs.filter((input) => input.uri === "project.pxproject" ||
          requestPlan.routes.some((route) => route.scene === input.uri) ||
          /\.(?:pxeffect|hlsl|wgsl|spv|dxil|msl|metallib)$/iu.test(input.uri))}, toolCache);
    if (looseKey !== undefined) {
      // Kept only when this user's CLI published it with this key and its
      // inventory is unchanged (reuse-records.ts): a key file or a package
      // inside the project folder may come from someone else's machine.
      if (await reuseRecordMatches(output, "loose", looseKey) && existsSync(join(output, "Package", "manifest.json")) &&
          existsSync(join(output, outputOwnershipMarker))) {
        progress({event: "progress", severity: "information", code: "PXCLI1215",
          phase: "retain-package", current: inputs.length, total: inputs.length,
          message: `Kept the development package: only its content changed: ${output}`});
        return {output, player: join(output, packagedPlayer), retained: true, name: distributionName, ...platformField};
      }
      if (settings.keepPackage === true)
        return {output, player: join(output, packagedPlayer), held: true, name: distributionName, ...platformField};
    }
    if (settings.keepPackage === true)
      return {output, player: join(output, packagedPlayer), held: true, name: distributionName, ...platformField};
    const planKey = suppliedArtifact === undefined ? undefined :
      await packageRetentionKey(packager, player, artifactRoot, keyedPlan, toolCache);
    const contentKey = planKey === undefined ? undefined :
      await packageContentKey(packager, artifactRoot, keyedPlan, toolCache);
    // Refreshing the runtime in place copies the stock Player. The native
    // Packager renames and brands the Windows executable (version information
    // at least) and moves libraries for the platform layouts, so only a plain
    // non-Windows package can be refreshed that way.
    const branded = branding.executableName !== undefined || branding.icon !== undefined ||
      targetOs === "win32" || platformLayout;
    const runtimeSources = contentKey === undefined || branded ? undefined :
      await runtimeReplacementFiles(player);
    const publication = {output, projectRoot: root,
      protectedPaths: [...protectedPaths, packager, player],
      ...(planKey === undefined ? {} : {beforePromotion: async () => {
        if (await packageRetentionKey(packager, player, artifactRoot, keyedPlan) !== planKey)
          throw new Error("Runtime tools changed while packaging; distribution was not published");
      }}),
      onProgress: (value: {phase: string; files: number; bytes: number; done: boolean; input?: string}) => {
        if (!progressDue(value.phase, value.files, undefined, value.done)) return;
        progress({
          event: "progress", severity: "information", code: "PXCLI1211",
          phase: value.phase, current: value.files,
          bytes: value.bytes, done: value.done,
          ...(value.input === undefined ? {} : {input: value.input}),
          message: `Checking distribution ${value.phase}: ${value.files} files, ` +
            `${(value.bytes / 1024 ** 2).toFixed(1)} MiB${value.done ? " (done)" : ""}`});
      },
    };
    // Only a folder this user's CLI published is retained or refreshed in place.
    if (planKey !== undefined && await reuseRecordMatches(output, "package", planKey) &&
        await retainPackageIfMatching(
      publication, artifactRoot, inputs, planKey,
      () => packageRetentionKey(packager, player, artifactRoot, keyedPlan))) {
      progress({event: "progress", severity: "information", code: "PXCLI1215",
        phase: "retain-package", current: inputs.length, total: inputs.length,
        message: `Retained verified unchanged distribution: ${output}`});
      await recordLineage();
      return {output, player: join(output, packagedPlayer), retained: true, name: distributionName, ...platformField};
    }
    if (planKey !== undefined && contentKey !== undefined && runtimeSources !== undefined &&
        await reuseRecordMatches(output, "content", contentKey) && await refreshRuntimePackageIfMatching(
          publication, artifactRoot, inputs, planKey, contentKey,
          runtimeSources,
          () => packageRetentionKey(packager, player, artifactRoot, keyedPlan),
          () => packageContentKey(packager, artifactRoot, keyedPlan))) {
      progress({event: "progress", severity: "information", code: "PXCLI1217",
        phase: "refresh-runtime", current: runtimeSources.size, total: runtimeSources.size,
        message: `Updated Player runtime without rebuilding packaged content: ${output}`});
      await writeReuseRecord(output, {package: planKey, content: contentKey});
      await recordLineage();
      return {output, player: join(output, packagedPlayer), retained: true, name: distributionName, ...platformField};
    }
    const inputBytes = inputs.reduce((sum, input) => sum + BigInt(input.size), 0n);
    const performanceHint = debugPackagerHint(packager, inputBytes);
    if (performanceHint !== undefined)
      progress({severity: "warning", code: "PXCLI1216", phase: "package-performance",
        message: performanceHint});
    if (!options.flags.has("ignore-disk-space")) {
      const available = await availableBytesForOutput(output);
      if (available !== undefined) {
        const assessment = assessPackageDiskSpace(inputBytes, available, compression);
        if (assessment !== "sufficient") {
          const message = `Output volume for ${output} has ${formatDiskBytes(available)} free; ` +
            `artifact inputs total ${formatDiskBytes(inputBytes)} ` +
            `(compression: ${compression}).`;
          if (assessment === "insufficient") {
            throw new PackagerFailure([diagnostic("PXCLI1213", message, output,
              "Choose --output on a larger volume, or use --ignore-disk-space if you have verified the package will fit.")]);
          }
          progress({severity: "warning", code: "PXCLI1214",
            message: `Warning: ${message} The final archive may need more or less space; consider a larger output volume.`});
        }
      }
    }
    let previousOutputInputs: readonly PublishedInput[] = [];
    let packagedPlayerPath = packagedPlayer;
    const linkedOutputFiles = new Map<string, PublishedInput>();
    const packagePublication = {...publication,
      verifyExistingBeforeBuild: false, linkedOutputFiles};
    await publishDirectory(packagePublication, async (staging) => {
    // The publisher has checked path safety and acquired its output lock.
    // Reject extra files or invalid ownership before running native Packager.
    // Complete content verification still runs before promotion below.
    try {
      const existingOutput = await readdir(output);
      if (existingOutput.length > 0)
        previousOutputInputs = await publishedInputs(output);
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code !== "ENOENT") throw error;
    }
    const request = {
      ...requestPlan,
      requestId: `cli-${process.pid}`,
      projectRoot: artifactRoot, outputDir: staging,
      // The distribution this one replaces lends its unchanged archives.
      cacheSourceDir: output,
      retireCacheSourceAfterPromotion: true,
      cancelFile: join(temp, ".cancel-package"),
    };
    const requestPath = join(temp, "package-request.json");
    await writeFile(requestPath, `${JSON.stringify(request)}\n`, "utf8");
    // The native Packager intentionally accepts only an absolute request file
    // so its bounded parser, diagnostics and cancellation lifecycle have one
    // wire protocol across CLI, Studio and CI.
    const packageTool = packager;
    const scriptTool = [".js", ".mjs", ".cjs"].includes(extname(packageTool).toLowerCase());
    const result = await runProcess(
      scriptTool ? process.execPath : packageTool,
      [...(scriptTool ? [packageTool] : []), "--request", requestPath],
      undefined, root, false, packageOutputObserver("Packaging", settings.packagerRecordsOnStdout !== false),
    );
    if (result.stderr.length > 0) writeStderr(result.stderr);
    const events = packageEvents(result.stdout);
    const failed = failedPackageDiagnostics(events);
    if (result.code !== 0 || failed.length > 0) {
      if (failed.length > 0) throw new PackagerFailure(failed);
      throw new PackagerFailure([diagnostic("PXCLI1202",
        `Packager exited with code ${result.code} without a structured failure event`,
        options.positional[0])]);
    }
    if (!events.some((event) => event.event === "completed")) {
      throw new PackagerFailure([diagnostic("PXCLI1203",
        "Packager exited successfully without a completed event",
        options.positional[0])]);
    }
    // The Player's place in the laid-out distribution (inside a macOS .app,
    // for example), as the Packager reports it.
    const completed = events.find((event) => event.event === "completed");
    if (typeof completed?.playerExecutable === "string") {
      const laidOut = relative(staging, completed.playerExecutable);
      if (laidOut.length > 0 && !laidOut.startsWith("..") && !isAbsolute(laidOut))
        packagedPlayerPath = laidOut;
    }
    // Native extensions: the libraries for this platform go beside the game
    // data as loose files (the Player cannot load a library from the
    // package); the packaged manifest pins and signs each one. An Android
    // package carries them the same way, and the APK takes them as assets.
    const platform: string | undefined = settings.intermediate === true ? settings.nativePlatform
      : scriptTool ? undefined : settings.platform ?? hostPlatform;
    if (platform !== undefined) {
      const native = (await sealedArtifactExtensions(root, artifactRoot, project))
        .filter((item) => item.manifest.native !== undefined);
      if (native.length > 0) {
        if (!isDesktopPlatform(platform) && platform !== "android-arm64")
          throw new PackagerFailure([diagnostic("PXCLIEXT1104", `Native extensions cannot be packed on ${platform}`, root)]);
        const findings = platformFindings(native, platform === "android-arm64" ? {kind: "android"}
          : {kind: "desktop", platforms: [platform]});
        if (findings.length > 0) throw new PackagerFailure(findings);
        // Every desktop platform takes native libraries (the guard narrows the type).
        if (!isNativeExtensionPlatform(platform))
          throw new PackagerFailure([diagnostic("PXCLIEXT1104", `Native extensions cannot be packed for ${platform}`, root)]);
        const supplied = await resolveNativeUserFiles(root, native, [platform]);
        if (supplied.findings.length > 0) throw new PackagerFailure(supplied.findings);
        const copied = await stageNativePlugins(root, native, platform, await distributionDataRoot(staging), supplied.files);
        progress({severity: "information", code: "PXCLI1280",
          message: `Copied ${copied.length} native extension file(s) for ${platform}`});
      }
    }
    // The game's own licences (its fonts', its extensions') go where the
    // Licenses screen reads them; a font without one is a warning.
    {
      const extensions = await sealedArtifactExtensions(root, artifactRoot, project);
      const licences = await stageProjectLicences(root, project, await distributionDataRoot(staging), extensions);
      if (licences.copied.length > 0)
        progress({severity: "information", code: "PXCLI1235",
          message: `Copied ${licences.copied.length} licence file(s) of the project into Notices/licenses/project`});
      if (settings.development !== true)
        for (const message of [...await fontLicenceWarnings(root, project), ...licences.warnings])
          progress({severity: "warning", code: message.includes("native extension") ? "PXCLI1234" : "PXCLI1233", message});
    }
    // Script stand-ins for the Packager (tests) produce no real bundle for codesign.
    const app = targetOs === "darwin" && !(scriptTool && process.platform === "darwin")
      ? /^(.+?\.app)[\\/]Contents[\\/]MacOS[\\/]/u.exec(packagedPlayerPath)?.[1] : undefined;
    if (app !== undefined) {
      const run = (command: string, args: readonly string[]) => runProcess(command, args);
      if (process.platform === "darwin") {
        progress({severity: "information", code: "PXCLI1226",
          message: `Signing ${app} ad hoc (codesign --sign -)`});
        const warnings = await finishMacAppBundle(join(staging, app), join(staging, packagedPlayerPath), run);
        for (const warning of warnings)
          progress({severity: "warning", code: "PXCLI1227", message: `Warning: ${warning}`});
        signature = warnings.some(warning => warning.startsWith("codesign")) ? "none" : "adhoc";
      } else {
        // Without Apple's tools nothing can be relinked: the shipped runtime
        // links only macOS and @rpath libraries, which this checks.
        for (const file of [packagedPlayerPath, ...(await readdir(join(staging, app, "Contents", "Frameworks"))
          .catch(() => [] as string[])).map(name => join(app, "Contents", "Frameworks", name))]) {
          const slices = machOSlices(await readFile(join(staging, file)));
          const foreignLibraries = slices === undefined ? [] : machOForeignDependencies(slices);
          if (foreignLibraries.length > 0)
            progress({severity: "warning", code: "PXCLI1276", message: `Warning: ${file} loads libraries from ` +
              `outside macOS and the app (${foreignLibraries.join(", ")}); pack this platform on a Mac to relink them`});
        }
      }
      const playerSignature = machOCodeSignature(await readFile(join(staging, packagedPlayerPath)));
      const onProgress = (message: string) => progress({severity: "information", code: "PXCLI1226", message});
      const entitlements = branding.signing?.macos?.entitlements;
      const outcome = signingPlan.macIdentity !== undefined && process.platform === "darwin"
        ? await signMacAppWithIdentity(join(staging, app), run, {identity: signingPlan.macIdentity,
          ...(entitlements === undefined ? {} : {entitlements: projectFile(branding.projectRoot ?? root, entitlements)}),
          ...(branding.signing?.macos?.notarize === undefined ? {} : {notarize: branding.signing.macos.notarize}),
          label: join(output, app), onProgress})
        : await signMacAppBundle(join(staging, app), run, {macHost: process.platform === "darwin",
          label: join(output, app), playerSigned: playerSignature?.state === "valid", onProgress});
      if (outcome !== undefined) {
        signature = outcome.signature;
        notarized = outcome.notarized;
        for (const warning of outcome.warnings)
          progress({severity: "warning", code: "PXCLI1227", message: `Warning: ${warning}`});
        if (outcome.signature !== "none" &&
            machOCodeSignature(await readFile(join(staging, packagedPlayerPath)))?.state !== "valid")
          throw new Error(`${join(output, packagedPlayerPath)} has no valid signature after signing`);
      }
    }
    // Authenticode: the executable and every library that has no signature
    // of its own, after the Packager branded the executable.
    if (signingPlan.windows !== undefined) {
      const plan = signingPlan.windows;
      const {sign, skipped} = await windowsFilesToSign(staging);
      await signWindowsFiles(plan, sign, (command, args) => runProcess(command, args),
        (message) => progress({severity: "information", code: "PXCLI1292", message}));
      for (const file of sign)
        if (peSigned(await readFile(file)) !== true)
          throw new Error(`${join(output, relative(staging, file))} carries no signature after signing`);
      if (sign.length > 0) windowsSignature = {tool: plan.tool, files: sign.length, timestamped: plan.timestampUrl !== undefined};
      progress({severity: "information", code: "PXCLI1292", message: `Signed ${sign.length} file(s) with ${plan.tool}` +
        (skipped.length === 0 ? "" : `; ${skipped.length} librar${skipped.length === 1 ? "y keeps its" : "ies keep their"} own signature`) +
        (plan.timestampUrl === undefined ? "; not timestamped, so the signature ends with the certificate" : "")});
    }
    if (!scriptTool) {
      // Archives the Packager reused keep their identity only when the old
      // and new distributions keep game data in the same folder.
      const newData = relative(staging, await distributionDataRoot(staging)).split(sep).join("/");
      const oldData = relative(output, await distributionDataRoot(output)).split(sep).join("/");
      if (newData === oldData)
        for (const [uri, input] of reusedArchiveInputs(events, previousOutputInputs, newData))
          linkedOutputFiles.set(uri, input);
    }
    if (planKey !== undefined) {
      if (contentKey !== undefined && runtimeSources !== undefined &&
          await runtimeOutputsMatch(staging, runtimeSources))
        await writePackageProvenance(staging, planKey, contentKey,
          [...runtimeSources.keys()].sort());
      else await writePackageProvenance(staging, planKey);
    }
    });
    // This user's record of what was just published (reuse-records.ts).
    await writeReuseRecord(output, {...(looseKey === undefined ? {} : {loose: looseKey}),
      ...(planKey === undefined ? {} : {package: planKey}), ...(contentKey === undefined ? {} : {content: contentKey})});
    await recordLineage();
    return {output, player: join(output, packagedPlayerPath), name: distributionName, ...platformField,
      ...(signature === undefined ? {} : {signature}), ...(notarized ? {notarized} : {}),
      ...(windowsSignature === undefined ? {} : {windowsSignature})};
  } finally {
    await rm(temp, {recursive: true, force: true});
  }
}

/**
 * The extension manifests a compiled artifact ships (sealed: native files
 * pinned and signed), with the platforms whose native files are in the project.
 */
export async function sealedArtifactExtensions(root: string, artifactRoot: string, project: ProjectDocument):
  Promise<{manifestPath: string; manifest: ExtensionManifest; available: NativeExtensionPlatform[]}[]> {
  const result: {manifestPath: string; manifest: ExtensionManifest; available: NativeExtensionPlatform[]}[] = [];
  for (const manifestPath of project.extensions ?? []) {
    const manifest = await readJson(projectFile(artifactRoot, manifestPath)) as ExtensionManifest;
    const folder = manifestPath.includes("/") ? manifestPath.slice(0, manifestPath.lastIndexOf("/") + 1) : "";
    const available = nativeExtensionPlatforms.filter((platform) => manifest.native?.libraries[platform] !== undefined &&
      nativePlatformFiles(manifest, platform).every((file) => existsSync(projectFile(root, `${folder}${file.path}`))));
    result.push({manifestPath, manifest, available});
  }
  return result;
}

/** Fails before anything is built when a native extension's user-supplied file is missing. */
export async function checkNativeUserFiles(root: string, platforms: readonly string[]): Promise<void> {
  if (!existsSync(root)) return;
  const extensions = (await projectExtensions(root).catch(() => [])).filter((item) => item.manifest.native !== undefined);
  const {findings} = await resolveNativeUserFiles(root, extensions, platforms);
  if (findings.length > 0) throw new PackagerFailure(findings);
}

/**
 * Refuses a build for a target some registered extension cannot run on (a
 * native extension on the Web or Android, an extension whose `platforms`
 * leave the target out) before anything is built.
 */
export async function checkExtensionTargets(root: string, target: BuildTarget): Promise<void> {
  if (!existsSync(root)) return;
  const extensions = await projectExtensions(root).catch(() => []);
  const findings = platformFindings(extensions, target);
  if (findings.length > 0) throw new PackagerFailure(findings);
}

/**
 * Writes the archive a packed distribution ships in, beside its folder:
 * <name>-<platform>.zip (Windows, macOS) or .tar.gz (Linux).
 */
export async function archivePackedDistribution(output: string, name: string, platform: DesktopPlatform) {
  const archive = join(dirname(output), `${name}-${platform}${archiveExtension(platform)}`);
  progress({severity: "information", code: "PXCLI1272", platform, message: `Archiving ${output} as ${archive}`});
  return archiveDistribution(output, archive, platform, platformOs(platform) === "darwin" ? undefined : name);
}

/** A macOS or Linux distribution written on Windows has lost its executable bits in the folder; its archive has them. */
export function archiveRequired(platform: DesktopPlatform): boolean {
  return process.platform === "win32" && platformOs(platform) !== "win32";
}

/**
 * `pack --platform`: compiles the project once, then packs it for each
 * platform into <output>/<platform> (default dist/<platform>) with the
 * host's Packager and that platform's Player. Every platform's runtime is
 * checked before anything is built.
 */
export async function packPlatforms(options: Options, platforms: readonly DesktopPlatform[]) {
  // distribution.output names the one folder of a plain pack; platform
  // folders go into --output or dist/.
  const explicitOutput = options.values.get("output");
  await applyDistributionDefaults(options);
  const location = await resolveProjectPath(options.positional[0]);
  const base = resolve(explicitOutput ?? join(location.root, "dist"));
  if ((await lstat(join(base, outputOwnershipMarker)).catch(() => undefined)) !== undefined)
    throw new PackagerFailure([diagnostic("PXCLI1271", `${base} is itself a packed distribution`, base,
      "With --platform, --output names the folder that holds one folder per platform; choose a different folder")]);
  const missing: AuthoringDiagnostic[] = [];
  for (const platform of platforms) {
    if (platform === hostPlatform) continue;
    try { await locatePlatformRuntime(location.root, platform, {verify: false}); }
    catch (error) {
      if (!(error instanceof PlatformRuntimeMissing)) throw error;
      missing.push(diagnostic("PXCLI1270", error.message, location.root,
        `Run \`${addPlatformCommand(platform)}\` once in this project. Checked: ${error.attempts.join("; ")}`));
    }
  }
  if (missing.length > 0) throw new PackagerFailure(missing);
  await checkNativeUserFiles(location.root, platforms);
  // Every platform's signing setup is checked before the one build.
  const branding = await packageBranding(options.positional[0]);
  for (const os of new Set(platforms.map(platformOs)))
    await (await signingSetup(options, branding, os)).windows?.dispose();
  let temporary: string | undefined;
  try {
    let prebuilt: PrebuiltArtifact | undefined;
    if (!options.values.has("artifact")) {
      let packager: string;
      try { packager = (await discoverRuntimeTool("packager", runtimeOptions(options))).path; }
      catch (error) {
        if (error instanceof RuntimeDiscoveryFailure)
          throw new PackagerFailure([discoveryDiagnostic("PXCLI1204",
            `PrismatiX ${error.tool} could not be discovered`, error, options.positional[0])]);
        throw error;
      }
      temporary = await mkdtemp(join(tmpdir(), "prismatix-platforms-"));
      const built = await buildProject(options.positional[0], join(temporary, "artifact"), undefined,
        options.values.get("ui-registry"), options.values.get("runtime"), packager, undefined, undefined,
        transcodeToolFor(options, packager));
      prebuilt = {root: built.root, artifactRoot: built.output, project: built.artifact.project,
        startScript: built.artifact.runtimeIrPath, sourceMap: built.artifact.sourceMapPath,
        protectedPaths: [...built.protectedPaths, built.output]};
    }
    const results = [];
    for (const platform of platforms) {
      progress({severity: "information", code: "PXCLI1271", platform,
        message: `Packing for ${platformLabels[platform]} (${platform})`});
      const values = new Map(options.values);
      values.delete("platform");
      values.set("output", join(base, platform));
      const result = await packProject({values, flags: options.flags, positional: options.positional},
        {platform, ...(prebuilt === undefined ? {} : {prebuilt})});
      let archive: string | undefined;
      if (result.validatedOnly !== true && (options.flags.has("archive") || archiveRequired(platform))) {
        archive = (await archivePackedDistribution(result.output, result.name, platform)).path;
        if (!options.flags.has("archive"))
          progress({severity: "warning", code: "PXCLI1273", platform, message: `Warning: ${result.output} was ` +
            "written on Windows, whose file system does not keep the executable bit; ship " +
            `${archive}, which keeps it`});
      }
      results.push({...result, ...(archive === undefined ? {} : {archive})});
    }
    return results;
  } finally {
    if (temporary !== undefined) await rm(temporary, {recursive: true, force: true});
  }
}
