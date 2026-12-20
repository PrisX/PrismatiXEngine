import {storyAssetRootsError, type StoryAssetRoots} from "./story-assets.js";
import {storyMacroFilesError} from "./story-macros.js";
import {storyPerformanceFilesError} from "./story-performances.js";
import {validateDocument} from "./contracts.js";
import {fnv1a64 as hash64} from "./fnv1a64.js";
import {isSafeResourcePath} from "./resources.js";
import type {ProjectDocument} from "./project.js";
import type {AuthoringDiagnostic, CharacterDocument, CharacterExpression,
  Result} from "./types.js";

type ObjectValue = Record<string, unknown>;

/** Project-source character expression. `assetPath` is lowered to the native
 * asset catalog; explicit ids remain available for save-compatible renames. */
export type CharacterSourceExpression = Omit<CharacterExpression, "id" | "assetId"> & {
  readonly id?: string;
  readonly thumbnailAssetId?: string | null;
  readonly portraitAssetId?: string;
  /** Message-window face image; lowered to `faceAssetId`. */
  readonly facePath?: string;
} & ({readonly assetPath: string; readonly assetId?: string} |
  {readonly assetId: string; readonly assetPath?: never});

/** Author-only character document shape consumed by `normalizeProject` and
 * `compileProject`. The published .pxcharacter retains the strict canonical
 * `CharacterDocument` format. */
export interface CharacterSourceDocument extends
  Omit<CharacterDocument, "id" | "displayName" | "aliases" | "expressions"> {
  readonly id?: string;
  readonly revision?: number;
  readonly displayName?: string;
  readonly aliases?: readonly string[];
  readonly expressions: readonly CharacterSourceExpression[];
}

export interface NormalizeProjectInput {
  /** A complete project, a small source manifest, JSON text, or nothing. */
  readonly project?: unknown;
  readonly documents?: Readonly<Record<string, unknown>>;
  readonly sourceFiles?: Readonly<Record<string, string>>;
  readonly locales?: Readonly<Record<string, unknown>>;
  readonly projectPath?: string;
  /** Conventional single-file Story entry. Defaults to Story/main.pxstory. */
  readonly storyPath?: string;
  /** Used only when the source manifest does not declare defaultLocale. */
  readonly defaultLocale?: string;
}

export interface NormalizedProjectInput {
  readonly project: ProjectDocument;
  readonly documents: Readonly<Record<string, unknown>>;
  readonly sourceFiles: Readonly<Record<string, string>>;
  readonly locales: Readonly<Record<string, unknown>>;
  readonly projectPath: string;
  readonly storyPath: string;
  /** Author-only file or directory roots; never serialized into project.pxproject. */
  readonly resourceIncludes: readonly string[];
  /** Author-only Story short-name roots; never serialized into project.pxproject. */
  readonly storyAssets?: StoryAssetRoots;
  /** Author-only macro files every Story may call; never serialized into project.pxproject. */
  readonly storyMacros?: readonly string[];
  /** `.pxperform` files whose performances every Story can [perform]. */
  readonly storyPerformances?: readonly string[];
  /** Packaging branding; never serialized into project.pxproject. */
  readonly distribution?: ProjectDistribution;
  /** Author-only warning codes the author turned off; never serialized into project.pxproject. */
  readonly ignoreWarnings?: readonly string[];
}

/** A diagnostic code such as PXBUILD1140 or PXSTORY1253. */
const diagnosticCode = /^PX[A-Z]+[0-9]{3,5}$/u;

/** Returns a reason when an author-supplied `ignoreWarnings` value is malformed. */
export function ignoreWarningsError(value: unknown): string | undefined {
  return Array.isArray(value) && value.length <= 256 &&
    value.every((code: unknown) => typeof code === "string" && diagnosticCode.test(code))
    ? undefined : "ignoreWarnings must list warning codes such as PXBUILD1140";
}

/**
 * The warning codes a manifest's author-only `ignoreWarnings` turns off.
 * Errors are never ignored. A malformed list ignores nothing; the build
 * reports it.
 */
export function ignoredWarningCodes(project: unknown): ReadonlySet<string> {
  let value = project;
  if (typeof value === "string") {
    try { value = JSON.parse(value) as unknown; } catch { return new Set(); }
  }
  const list = object(value)?.ignoreWarnings;
  return list === undefined || ignoreWarningsError(list) !== undefined ? new Set()
    : new Set(list as readonly string[]);
}

/**
 * How `prismatix pack` names and lays out the shipped game. `executableName`
 * replaces `PrismatiXPlayer` (the platform extension is kept). `icon` is a
 * project-relative `.ico` or square `.png` (256 px or larger recommended):
 * the Windows executable's icon, the macOS `.icns` and the Linux icon theme
 * sizes are made from it. `productName` (default: the project name),
 * `companyName`, `copyright` and `version` (default: the project version)
 * are the executable's version information (Explorer's Details tab) and the
 * macOS Info.plist. On Windows the default `layout`, "bundled", keeps only
 * the executable at the top of the distribution and moves the runtime and
 * game data into `engineFolder` (default "Engine"); "flat" keeps them beside
 * the executable.
 */
export interface ProjectDistribution {
  readonly executableName?: string;
  readonly icon?: string;
  readonly productName?: string;
  readonly companyName?: string;
  readonly copyright?: string;
  readonly version?: string;
  readonly layout?: "flat" | "bundled";
  readonly engineFolder?: string;
  readonly macos?: ProjectMacDistribution;
  readonly ios?: ProjectIosDistribution;
  readonly android?: ProjectAndroidDistribution;
  readonly transcode?: ProjectTranscode;
  readonly signing?: ProjectSigning;
}

/**
 * `prismatix pack --target ios` settings (experimental). `bundleIdentifier`
 * defaults to the macOS one, else com.example.<project id>. `orientation`
 * defaults to the project's aspect ratio (landscape when wider than tall).
 * `icon` is a project-relative square PNG (1024 px recommended), by default
 * `distribution.icon` when that is a PNG.
 */
export interface ProjectIosDistribution {
  readonly bundleIdentifier?: string;
  readonly displayName?: string;
  readonly orientation?: "landscape" | "portrait" | "all";
  /** Lowest iOS version, "15.0" or later (the Player's deployment target). */
  readonly minimumOsVersion?: string;
  readonly icon?: string;
  /** Allows iPad multitasking (split view); off keeps the game full screen. */
  readonly multitasking?: boolean;
}

/**
 * Code signing for `pack` and `release` (docs/shipping.md, Signing your
 * game). It names tools, identities and public settings only: certificates,
 * passwords and API keys always come from environment variables
 * (PRISMATIX_WINDOWS_PFX and the others), never from prismatix.json.
 */
export interface ProjectSigning {
  readonly windows?: ProjectWindowsSigning;
  readonly macos?: ProjectAppleSigning;
  readonly ios?: ProjectIosSigning;
}

/** Authenticode signing of the Windows executable and unsigned libraries. */
export interface ProjectWindowsSigning {
  /** signtool (Windows), osslsigncode (any host) or Azure Trusted Signing (signtool with Microsoft's dlib). */
  readonly tool?: "signtool" | "osslsigncode" | "azure-trusted-signing";
  /** RFC 3161 timestamp server; "none" only for offline test builds. */
  readonly timestampUrl?: string;
  /** signtool: the SHA-1 thumbprint of a certificate in the Windows certificate store instead of a PFX. */
  readonly certificateSha1?: string;
  /** Shown by Windows' consent prompt (signtool /d); default: the product name. */
  readonly description?: string;
  /** signtool /du, osslsigncode -i. */
  readonly descriptionUrl?: string;
  readonly azure?: {readonly endpoint: string; readonly account: string; readonly certificateProfile: string};
}

/** macOS Developer ID signing with codesign on a Mac, and notarization with notarytool. */
export interface ProjectAppleSigning {
  /** A codesign identity in the keychain, such as "Developer ID Application: Name (TEAMID)". */
  readonly identity?: string;
  readonly teamId?: string;
  /** Project-relative entitlements plist; default: none beyond the hardened runtime. */
  readonly entitlements?: string;
  /** Notarize and staple after signing (default true when notary credentials are set). */
  readonly notarize?: boolean;
}

/** iOS signing (experimental): needs a Mac with Xcode. */
export interface ProjectIosSigning {
  /** "Apple Distribution: Name (TEAMID)" or "Apple Development: ...". */
  readonly identity?: string;
  readonly teamId?: string;
  /** Project-relative .mobileprovision; PRISMATIX_IOS_PROVISIONING_PROFILE overrides it. */
  readonly provisioningProfile?: string;
  readonly entitlements?: string;
}

/** macOS `.app` settings. `bundleIdentifier` defaults to com.example.<project id>. */
export interface ProjectMacDistribution {
  readonly bundleIdentifier?: string;
}

/**
 * Smaller encodings for distribution builds (`prismatix build`/`pack`, not
 * `dev`). Files keep their logical paths: the Player recognises WebP and Ogg
 * Opus by content, so a ".png" may hold WebP and a ".ogg" may hold Opus.
 * `exclude` globs (`*`, `**`, `?`) match project-relative paths.
 */
export interface ProjectTranscode {
  readonly images?: {
    readonly format: "webp";
    /** 1-100 for lossy colour with exact alpha, or "lossless" (default 90). */
    readonly quality?: number | "lossless";
    /** 0 (fastest) to 6 (smallest), default 4. */
    readonly effort?: number;
  };
  readonly audio?:
    | {readonly format: "opus"; /** kbit/s, 6-256, default 96. */ readonly bitrate?: number}
    | {readonly format: "vorbis"; /** oggenc scale -1 to 10, default 4. */ readonly quality?: number};
  readonly exclude?: readonly string[];
}

/**
 * `prismatix pack --target android` settings. `icon` is a project-relative
 * square PNG. The keystore names environment variables that hold its
 * passwords; passwords themselves never belong in prismatix.json.
 */
export interface ProjectAndroidDistribution {
  readonly applicationId?: string;
  readonly versionCode?: number;
  readonly versionName?: string;
  readonly label?: string;
  readonly icon?: string;
  readonly keystore?: {
    readonly path: string;
    readonly alias: string;
    readonly storePasswordEnv: string;
    readonly keyPasswordEnv?: string;
  };
}

const reservedFileNames = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?$/i;

/** Validates the author-only `distribution` block of prismatix.json. */
export function projectDistributionError(value: unknown): string | undefined {
  if (value === null || typeof value !== "object" || Array.isArray(value))
    return "distribution must be an object";
  const {executableName, icon, output, compression, archiveShards, linkMedia, android, transcode,
    productName, companyName, copyright, version, layout, engineFolder, macos, ios, signing,
    ...rest} = value as Record<string, unknown>;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution does not support ${extra.join(", ")}`;
  if (executableName !== undefined && (typeof executableName !== "string" ||
      executableName.length === 0 || new TextEncoder().encode(executableName).length > 64 ||
      /[\u0000-\u001f\u007f<>:"/\\|?*]/.test(executableName) ||
      /^[ .]|[ .]$/.test(executableName) || reservedFileNames.test(executableName) ||
      /\.exe$/i.test(executableName)))
    return "distribution.executableName must be a portable file name of at most 64 bytes, without .exe";
  if (icon !== undefined && (typeof icon !== "string" || !isSafeResourcePath(icon) ||
      icon.includes(":") || !/\.(?:ico|png)$/i.test(icon)))
    return "distribution.icon must be a safe project-relative .ico or .png path";
  for (const [name, text] of Object.entries({productName, companyName, copyright, version}))
    if (text !== undefined && (typeof text !== "string" || text.length === 0 ||
        new TextEncoder().encode(text).length > 256 || /[\u0000-\u001f\u007f]/.test(text)))
      return `distribution.${name} must be a single-line string of 1 to 256 bytes`;
  if (layout !== undefined && layout !== "flat" && layout !== "bundled")
    return "distribution.layout must be flat or bundled";
  if (engineFolder !== undefined && (typeof engineFolder !== "string" ||
      !/^[A-Za-z0-9_][A-Za-z0-9._-]{0,63}$/.test(engineFolder) || engineFolder.endsWith(".") ||
      reservedFileNames.test(engineFolder) ||
      /^(?:(?:package|save|updates)(?:\..*)?|notices)$/i.test(engineFolder)))
    return "distribution.engineFolder must be 1 to 64 letters, digits, '.', '_' or '-' and not Package, Save, Updates or Notices";
  if (macos !== undefined) {
    if (!plainObject(macos)) return "distribution.macos must be an object";
    const {bundleIdentifier, ...macRest} = macos;
    const macExtra = Object.keys(macRest);
    if (macExtra.length > 0) return `distribution.macos does not support ${macExtra.join(", ")}`;
    if (bundleIdentifier !== undefined && (typeof bundleIdentifier !== "string" ||
        bundleIdentifier.length > 155 || !/^[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+$/.test(bundleIdentifier)))
      return "distribution.macos.bundleIdentifier must be reverse-DNS, like com.example.game";
  }
  // Defaults for build/pack/release when the command line does not say.
  if (output !== undefined && (typeof output !== "string" || output.length === 0 ||
      output.length > 1024 || /[\u0000-\u001f]/.test(output)))
    return "distribution.output must be a directory path";
  if (compression !== undefined && !["none", "fast", "balanced", "maximum"].includes(compression as string))
    return "distribution.compression must be none, fast, balanced, or maximum";
  if (archiveShards !== undefined && (!Number.isInteger(archiveShards) ||
      (archiveShards as number) < 1 || (archiveShards as number) > 64))
    return "distribution.archiveShards must be an integer from 1 to 64";
  if (linkMedia !== undefined && typeof linkMedia !== "boolean")
    return "distribution.linkMedia must be true or false";
  if (transcode !== undefined) {
    const error = transcodeError(transcode);
    if (error !== undefined) return error;
  }
  if (ios !== undefined) {
    const error = iosDistributionError(ios);
    if (error !== undefined) return error;
  }
  if (signing !== undefined) {
    const error = signingError(signing);
    if (error !== undefined) return error;
  }
  return android === undefined ? undefined : androidDistributionError(android);
}

const bundleIdentifierPattern = /^[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+$/;
const teamIdPattern = /^[A-Z0-9]{10}$/;
const projectPathWith = (value: unknown, extensions: RegExp): boolean =>
  typeof value === "string" && isSafeResourcePath(value) && !value.includes(":") && extensions.test(value);

function iosDistributionError(value: unknown): string | undefined {
  if (!plainObject(value)) return "distribution.ios must be an object";
  const {bundleIdentifier, displayName, orientation, minimumOsVersion, icon, multitasking, ...rest} = value;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution.ios does not support ${extra.join(", ")}`;
  if (bundleIdentifier !== undefined && (typeof bundleIdentifier !== "string" ||
      bundleIdentifier.length > 155 || !bundleIdentifierPattern.test(bundleIdentifier)))
    return "distribution.ios.bundleIdentifier must be reverse-DNS, like com.example.game";
  if (displayName !== undefined && !plainText(displayName, 64))
    return "distribution.ios.displayName must be a single line of at most 64 bytes";
  if (orientation !== undefined && !["landscape", "portrait", "all"].includes(orientation as string))
    return "distribution.ios.orientation must be landscape, portrait or all";
  if (minimumOsVersion !== undefined && (typeof minimumOsVersion !== "string" ||
      !/^(?:1[5-9]|[2-9][0-9])\.[0-9]{1,2}$/.test(minimumOsVersion)))
    return "distribution.ios.minimumOsVersion must be an iOS version of 15.0 or later, like \"16.0\"";
  if (icon !== undefined && !projectPathWith(icon, /\.png$/i))
    return "distribution.ios.icon must be a safe project-relative .png path";
  if (multitasking !== undefined && typeof multitasking !== "boolean")
    return "distribution.ios.multitasking must be true or false";
  return undefined;
}

// Names only a secret would have. distribution.signing reads certificates,
// passwords and keys from environment variables and refuses them here.
const secretKey = /pass|secret|token|private|pfx|p12|pkcs|api.?key|credential/i;
const secretsRefused = (where: string, keys: readonly string[]): string | undefined => {
  const secrets = keys.filter((key) => secretKey.test(key));
  return secrets.length === 0 ? undefined :
    `${where} must not contain ${secrets.join(", ")}: certificates, passwords and keys come from ` +
    "environment variables (docs/shipping.md, Signing your game), never from prismatix.json";
};
const httpUrl = (value: unknown, secureOnly = false): boolean => {
  if (typeof value !== "string" || value.length > 2048 || /[\u0000- ]/.test(value)) return false;
  try {
    const url = new URL(value);
    return url.protocol === "https:" || (!secureOnly && url.protocol === "http:");
  } catch { return false; }
};

function windowsSigningError(windows: unknown): string | undefined {
  if (!plainObject(windows)) return "distribution.signing.windows must be an object";
  const {tool, timestampUrl, certificateSha1, description, descriptionUrl, azure, ...rest} = windows;
  const refused = secretsRefused("distribution.signing.windows", Object.keys(rest));
  if (refused !== undefined) return refused;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution.signing.windows does not support ${extra.join(", ")}`;
  if (tool !== undefined && !["signtool", "osslsigncode", "azure-trusted-signing"].includes(tool as string))
    return "distribution.signing.windows.tool must be signtool, osslsigncode or azure-trusted-signing";
  if (timestampUrl !== undefined && timestampUrl !== "none" && !httpUrl(timestampUrl))
    return "distribution.signing.windows.timestampUrl must be the http(s) URL of an RFC 3161 timestamp server, or \"none\"";
  if (certificateSha1 !== undefined && (typeof certificateSha1 !== "string" || !/^[0-9A-Fa-f]{40}$/.test(certificateSha1)))
    return "distribution.signing.windows.certificateSha1 must be a certificate's 40-digit SHA-1 thumbprint";
  if (certificateSha1 !== undefined && tool !== undefined && tool !== "signtool")
    return "distribution.signing.windows.certificateSha1 names a certificate in the Windows certificate store, " +
      "which only signtool reads";
  if (description !== undefined && !plainText(description, 256))
    return "distribution.signing.windows.description must be a single line of at most 256 bytes";
  if (descriptionUrl !== undefined && !httpUrl(descriptionUrl))
    return "distribution.signing.windows.descriptionUrl must be an http(s) URL";
  if ((tool === "azure-trusted-signing") !== (azure !== undefined))
    return tool === "azure-trusted-signing"
      ? "distribution.signing.windows.azure (endpoint, account, certificateProfile) is required with azure-trusted-signing"
      : "distribution.signing.windows.azure applies only to the tool azure-trusted-signing";
  if (azure === undefined) return undefined;
  if (!plainObject(azure)) return "distribution.signing.windows.azure must be an object";
  const {endpoint, account, certificateProfile, ...azureRest} = azure;
  const azureRefused = secretsRefused("distribution.signing.windows.azure", Object.keys(azureRest));
  if (azureRefused !== undefined) return azureRefused;
  const azureExtra = Object.keys(azureRest);
  if (azureExtra.length > 0) return `distribution.signing.windows.azure does not support ${azureExtra.join(", ")}`;
  if (!httpUrl(endpoint, true))
    return "distribution.signing.windows.azure.endpoint must be the https endpoint of the Trusted Signing account's region";
  for (const [name, text] of Object.entries({account, certificateProfile}))
    if (typeof text !== "string" || !/^[A-Za-z0-9][A-Za-z0-9-]{1,63}$/.test(text))
      return `distribution.signing.windows.azure.${name} must be a Trusted Signing ` +
        `${name === "account" ? "account" : "certificate profile"} name`;
  return undefined;
}

function appleSigningError(platform: "macos" | "ios", block: unknown): string | undefined {
  const where = `distribution.signing.${platform}`;
  if (!plainObject(block)) return `${where} must be an object`;
  const {identity, teamId, entitlements, notarize, provisioningProfile, ...rest} = block;
  const refused = secretsRefused(where, Object.keys(rest));
  if (refused !== undefined) return refused;
  const extra = Object.keys(rest);
  if (platform === "macos" && provisioningProfile !== undefined) extra.push("provisioningProfile");
  if (platform === "ios" && notarize !== undefined) extra.push("notarize");
  if (extra.length > 0) return `${where} does not support ${extra.join(", ")}`;
  if (identity !== undefined && (!plainText(identity, 256) || identity === "-"))
    return `${where}.identity must name a codesign identity, like "${platform === "macos"
      ? "Developer ID Application" : "Apple Distribution"}: Your Name (TEAMID)"`;
  if (teamId !== undefined && (typeof teamId !== "string" || !teamIdPattern.test(teamId)))
    return `${where}.teamId must be a 10-character Apple team ID`;
  if (entitlements !== undefined && !projectPathWith(entitlements, /\.(?:plist|entitlements)$/i))
    return `${where}.entitlements must be a safe project-relative .plist or .entitlements path`;
  if (notarize !== undefined && typeof notarize !== "boolean") return `${where}.notarize must be true or false`;
  if (provisioningProfile !== undefined && !projectPathWith(provisioningProfile, /\.(?:mobileprovision)$/i))
    return `${where}.provisioningProfile must be a safe project-relative .mobileprovision path`;
  return undefined;
}

function signingError(value: unknown): string | undefined {
  if (!plainObject(value)) return "distribution.signing must be an object";
  const {windows, macos, ios, ...rest} = value;
  const refused = secretsRefused("distribution.signing", Object.keys(rest));
  if (refused !== undefined) return refused;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution.signing does not support ${extra.join(", ")}`;
  return (windows === undefined ? undefined : windowsSigningError(windows)) ??
    (macos === undefined ? undefined : appleSigningError("macos", macos)) ??
    (ios === undefined ? undefined : appleSigningError("ios", ios));
}

const plainObject = (value: unknown): value is Record<string, unknown> =>
  value !== null && typeof value === "object" && !Array.isArray(value);
const integerIn = (value: unknown, minimum: number, maximum: number): boolean =>
  Number.isInteger(value) && (value as number) >= minimum && (value as number) <= maximum;

function transcodeError(value: unknown): string | undefined {
  if (!plainObject(value)) return "distribution.transcode must be an object";
  const {images, audio, exclude, ...rest} = value;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution.transcode does not support ${extra.join(", ")}`;
  if (images === undefined && audio === undefined)
    return "distribution.transcode needs images, audio or both";
  if (images !== undefined) {
    if (!plainObject(images)) return "distribution.transcode.images must be an object";
    const {format, quality, effort, ...imageRest} = images;
    const imageExtra = Object.keys(imageRest);
    if (imageExtra.length > 0)
      return `distribution.transcode.images does not support ${imageExtra.join(", ")}`;
    if (format !== "webp") return "distribution.transcode.images.format must be webp";
    if (quality !== undefined && quality !== "lossless" && !integerIn(quality, 1, 100))
      return "distribution.transcode.images.quality must be an integer from 1 to 100 or \"lossless\"";
    if (effort !== undefined && !integerIn(effort, 0, 6))
      return "distribution.transcode.images.effort must be an integer from 0 to 6";
  }
  if (audio !== undefined) {
    if (!plainObject(audio)) return "distribution.transcode.audio must be an object";
    const {format, bitrate, quality, ...audioRest} = audio;
    const audioExtra = Object.keys(audioRest);
    if (audioExtra.length > 0)
      return `distribution.transcode.audio does not support ${audioExtra.join(", ")}`;
    if (format === "opus") {
      if (quality !== undefined)
        return "distribution.transcode.audio.quality applies to vorbis; opus takes bitrate";
      if (bitrate !== undefined && !integerIn(bitrate, 6, 256))
        return "distribution.transcode.audio.bitrate must be an integer from 6 to 256 (kbit/s)";
    } else if (format === "vorbis") {
      if (bitrate !== undefined)
        return "distribution.transcode.audio.bitrate applies to opus; vorbis takes quality";
      if (quality !== undefined && (typeof quality !== "number" || !Number.isFinite(quality) ||
          quality < -1 || quality > 10))
        return "distribution.transcode.audio.quality must be a number from -1 to 10";
    } else {
      return "distribution.transcode.audio.format must be opus or vorbis";
    }
  }
  if (exclude !== undefined && (!Array.isArray(exclude) || exclude.length > 256 ||
      !exclude.every((pattern) => typeof pattern === "string" && pattern.length > 0 &&
        pattern.length <= 512 && !pattern.includes("\\") && !pattern.startsWith("/") &&
        !pattern.includes(":") && !pattern.split("/").includes("..") &&
        !/[\u0000-\u001f]/.test(pattern))))
    return "distribution.transcode.exclude must be at most 256 project-relative glob patterns " +
      "using / separators";
  return undefined;
}

const plainText = (value: unknown, maxBytes: number): value is string =>
  typeof value === "string" && value.trim().length > 0 &&
  new TextEncoder().encode(value).length <= maxBytes && !/[\u0000-\u001f\u007f]/.test(value);
const environmentName = (value: unknown): boolean =>
  typeof value === "string" && /^[A-Za-z_][A-Za-z0-9_]{0,127}$/.test(value);

function androidDistributionError(value: unknown): string | undefined {
  if (value === null || typeof value !== "object" || Array.isArray(value))
    return "distribution.android must be an object";
  const {applicationId, versionCode, versionName, label, icon, keystore, ...rest} =
    value as Record<string, unknown>;
  const extra = Object.keys(rest);
  if (extra.length > 0) return `distribution.android does not support ${extra.join(", ")}`;
  if (applicationId !== undefined && (typeof applicationId !== "string" ||
      applicationId.length > 150 ||
      !/^[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+$/.test(applicationId)))
    return "distribution.android.applicationId must be a dotted Android package name such as com.example.game";
  if (versionCode !== undefined && (!Number.isInteger(versionCode) ||
      (versionCode as number) < 1 || (versionCode as number) > 2100000000))
    return "distribution.android.versionCode must be an integer from 1 to 2100000000";
  if (versionName !== undefined && !plainText(versionName, 100))
    return "distribution.android.versionName must be a single line of at most 100 bytes";
  if (label !== undefined && !plainText(label, 100))
    return "distribution.android.label must be a single line of at most 100 bytes";
  if (icon !== undefined && (typeof icon !== "string" || !isSafeResourcePath(icon) ||
      icon.includes(":") || !/\.png$/i.test(icon)))
    return "distribution.android.icon must be a safe project-relative .png path";
  if (keystore === undefined) return undefined;
  if (keystore === null || typeof keystore !== "object" || Array.isArray(keystore))
    return "distribution.android.keystore must be an object";
  const {path, alias, storePasswordEnv, keyPasswordEnv, ...keystoreRest} =
    keystore as Record<string, unknown>;
  const secrets = Object.keys(keystoreRest).filter((key) => /pass/i.test(key));
  if (secrets.length > 0)
    return `distribution.android.keystore must not contain ${secrets.join(", ")}: ` +
      "name environment variables in storePasswordEnv and keyPasswordEnv instead";
  const keystoreExtra = Object.keys(keystoreRest);
  if (keystoreExtra.length > 0)
    return `distribution.android.keystore does not support ${keystoreExtra.join(", ")}`;
  if (!plainText(path, 1024))
    return "distribution.android.keystore.path must be a keystore file path";
  if (!plainText(alias, 256))
    return "distribution.android.keystore.alias must name the signing key";
  if (!environmentName(storePasswordEnv))
    return "distribution.android.keystore.storePasswordEnv must be an environment variable name";
  if (keyPasswordEnv !== undefined && !environmentName(keyPasswordEnv))
    return "distribution.android.keystore.keyPasswordEnv must be an environment variable name";
  return undefined;
}

function issue(code: string, message: string, path: string, details?: string): AuthoringDiagnostic {
  return {
    severity: "error",
    code,
    message,
    path,
    ...(details === undefined ? {} : {details}),
  };
}

function object(value: unknown): ObjectValue | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as ObjectValue : undefined;
}

function sourceManifest(value: unknown, path: string): Result<ObjectValue> {
  if (value === undefined) return {value: {}, diagnostics: [], valid: true};
  if (typeof value === "string") {
    try {
      const parsed: unknown = JSON.parse(value);
      const record = object(parsed);
      return record === undefined
        ? {diagnostics: [issue("PXBUILD1040", "Project source manifest must be a JSON object", path)], valid: false}
        : {value: record, diagnostics: [], valid: true};
    } catch (error) {
      return {diagnostics: [issue("PXBUILD1040", "Project source manifest is not valid JSON", path, String(error))], valid: false};
    }
  }
  const record = object(value);
  return record === undefined
    ? {diagnostics: [issue("PXBUILD1040", "Project source manifest must be an object", path)], valid: false}
    : {value: record, diagnostics: [], valid: true};
}

function stableUuid(seed: string): string {
  const value = `${hash64(seed)}${hash64(`${seed}:tail`)}`.split("");
  value[12] = "5";
  value[16] = "8";
  const hex = value.join("");
  return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20, 32)}`;
}

function identifier(name: unknown): string {
  if (typeof name !== "string") return "game";
  const result = name.toLowerCase().replace(/[^a-z0-9._-]+/gu, "-")
    .replace(/^[^a-z0-9]+/u, "").replace(/[^a-z0-9]+$/u, "").slice(0, 256);
  return result.length === 0 ? "game" : result;
}

function conventionalStoryPath(input: NormalizeProjectInput): string {
  if (input.storyPath !== undefined) return input.storyPath;
  if (input.sourceFiles?.["Story/main.pxstory"] !== undefined) return "Story/main.pxstory";
  const candidates = Object.keys(input.sourceFiles ?? {})
    .filter((path) => path.endsWith(".pxstory")).sort();
  return candidates.length === 1 ? candidates[0]! : "Story/main.pxstory";
}

/** Author-only character shorthand. Canonical .pxcharacter and .pxproject
 * artifacts still carry the UUIDs required by the native CharacterResources
 * loader; none of the shorthand fields enter those artifacts. */
function normalizeCharacterAuthoring(runtimeSource: ObjectValue,
  documents: Record<string, unknown>, projectId: string): readonly AuthoringDiagnostic[] {
  const descriptors = runtimeSource.characters;
  if (!Array.isArray(descriptors)) return [];
  const diagnostics: AuthoringDiagnostic[] = [];
  const assets: unknown[] = Array.isArray(runtimeSource.assets) ? [...runtimeSource.assets] : [];
  const assetsById = new Map<string, ObjectValue>();
  const assetsBySource = new Map<string, ObjectValue[]>();
  const rememberAsset = (value: ObjectValue): void => {
    if (typeof value.id === "string") assetsById.set(value.id.toLowerCase(), value);
    if (typeof value.source === "string") {
      const matches = assetsBySource.get(value.source) ?? [];
      matches.push(value);
      assetsBySource.set(value.source, matches);
    }
  };
  for (const asset of assets) {
    const record = object(asset);
    if (record !== undefined) rememberAsset(record);
  }
  const addAsset = (value: ObjectValue): void => {
    assets.push(value);
    rememberAsset(value);
  };
  let generatedAsset = false;
  const normalizedDescriptors = descriptors.map((value, characterIndex) => {
    const descriptor = object(value);
    if (descriptor === undefined || typeof descriptor.source !== "string") return value;
    const source = descriptor.source;
    if (!isSafeResourcePath(source) || source.includes(":") || source.includes("\0") ||
        source.split("/").some((part) => part === "" || part === ".")) return value;
    let authored = object(documents[source]);
    if (authored === undefined && typeof documents[source] === "string") {
      try { authored = object(JSON.parse(documents[source] as string) as unknown); }
      catch { /* The normal document parser reports malformed JSON below. */ }
    }
    const characterId = typeof descriptor.id === "string" ? descriptor.id
      : typeof authored?.id === "string" ? authored.id
        : stableUuid(`${projectId}:character:${source}`);
    const displayName = descriptor.displayName ?? authored?.displayName;
    const nextDescriptor = {...descriptor, id: characterId,
      ...(displayName === undefined ? {} : {displayName})};
    if (authored === undefined) return nextDescriptor;

    const nextCharacter: ObjectValue = {...authored,
      ...(authored.id === undefined ? {id: characterId} : {}),
      ...(authored.displayName === undefined && displayName !== undefined ? {displayName} : {})};
    if (nextCharacter.aliases === undefined) {
      const stem = source.split("/").at(-1)?.replace(/\.pxcharacter$/iu, "") ?? "";
      nextCharacter.aliases = [typeof descriptor.alias === "string" ? descriptor.alias
        : /[A-Za-z0-9]/u.test(stem) ? identifier(stem) : `character-${characterIndex + 1}`];
    }
    // A repeated alias is written once. An alias may be the display name
    // itself (小春 called 小春), the common case in a script without capitals.
    if (Array.isArray(nextCharacter.aliases))
      nextCharacter.aliases = [...new Set(nextCharacter.aliases)];
    if (Array.isArray(authored.expressions)) {
      nextCharacter.expressions = authored.expressions.map((value, index) => {
        const expression = object(value);
        if (expression === undefined) return value;
        const nextExpression: ObjectValue = {...expression};
        const path = expression.assetPath;
        if (path !== undefined) {
          if (typeof path !== "string" || !isSafeResourcePath(path) ||
              path.includes(":") || path.includes("\0") ||
              path.split("/").some((part) => part === "" || part === ".")) {
            diagnostics.push(issue("PXBUILD1067",
              "Character expression assetPath must be a safe project-relative resource path",
              source, `expressions[${index}].assetPath`));
          } else if (expression.assetId !== undefined) {
            const pinnedId = expression.assetId;
            const existing = typeof pinnedId === "string"
              ? assetsById.get(pinnedId.toLowerCase()) : undefined;
            if (typeof pinnedId !== "string" ||
                existing !== undefined && (existing.source !== path ||
                  !["character", "cg", "uiImage"].includes(String(existing.kind)))) {
              diagnostics.push(issue("PXBUILD1068",
                "Character expression assetId conflicts with its assetPath or catalog entry",
                source, `expressions[${index}]`));
            } else if (existing === undefined) {
              addAsset({id: pinnedId, kind: "character", source: path});
              generatedAsset = true;
            }
          } else {
            const matching = (assetsBySource.get(path) ?? []).filter((asset) =>
              ["character", "cg", "uiImage"].includes(String(asset.kind)));
            if (matching.length > 1) {
              diagnostics.push(issue("PXBUILD1069",
                "Character expression assetPath matches multiple catalog assets; use an explicit assetId",
                source, `expressions[${index}].assetPath: ${path}`));
            } else if (matching.length === 1) {
              nextExpression.assetId = matching[0]!.id;
            } else {
              const assetId = stableUuid(`${projectId}:character-asset:${path}`);
              if (assetsById.has(assetId)) {
                diagnostics.push(issue("PXBUILD1070",
                  "Generated character assetId collides with an existing catalog entry; pin an explicit assetId",
                  source, `expressions[${index}].assetPath: ${path}`));
              } else {
                nextExpression.assetId = assetId;
                addAsset({id: assetId, kind: "character", source: path});
                generatedAsset = true;
              }
            }
          }
          delete nextExpression.assetPath;
        }
        // `facePath` lowers to `faceAssetId` the same way, reusing a cataloged image.
        const facePath = expression.facePath;
        if (facePath !== undefined) {
          if (typeof facePath !== "string" || !isSafeResourcePath(facePath) || facePath.includes(":")) {
            diagnostics.push(issue("PXBUILD1067",
              "Character expression facePath must be a safe project-relative resource path",
              source, `expressions[${index}].facePath`));
          } else if (expression.faceAssetId === undefined) {
            const matching = (assetsBySource.get(facePath) ?? []).filter((asset) =>
              ["character", "cg", "uiImage"].includes(String(asset.kind)));
            const faceAssetId = matching[0]?.id ??
              stableUuid(`${projectId}:character-face:${facePath}`);
            if (matching.length === 0) {
              addAsset({id: faceAssetId, kind: "character", source: facePath});
              generatedAsset = true;
            }
            nextExpression.faceAssetId = faceAssetId;
          }
          delete nextExpression.facePath;
        }
        if (nextExpression.id === undefined) {
          const seed = Array.isArray(expression.aliases) && typeof expression.aliases[0] === "string"
            ? expression.aliases[0] : typeof expression.name === "string" ? expression.name : String(index);
          nextExpression.id = stableUuid(`${projectId}:expression:${characterId}:${seed}`);
        }
        // An alias that repeats the expression's name or id (as importers and hand-written
        // files naturally do) adds nothing, and the Runtime refuses it (PXCHAR1030).
        if (Array.isArray(expression.aliases))
          nextExpression.aliases = [...new Set(expression.aliases)].filter((alias) =>
            alias !== nextExpression.name && alias !== nextExpression.id);
        return nextExpression;
      });
      const expressions = nextCharacter.expressions as unknown[];
      if (nextCharacter.defaultExpressionId === undefined && expressions.length > 0)
        nextCharacter.defaultExpressionId = object(expressions[0])?.id;
      else if (typeof nextCharacter.defaultExpressionId === "string" &&
          !/^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/iu.test(nextCharacter.defaultExpressionId)) {
        const alias = nextCharacter.defaultExpressionId;
        const matched = expressions.map(object).find((expression) =>
          expression?.name === alias || Array.isArray(expression?.aliases) &&
          expression.aliases.includes(alias));
        if (matched !== undefined) nextCharacter.defaultExpressionId = matched.id;
      }
    }
    documents[source] = nextCharacter;
    return nextDescriptor;
  });
  runtimeSource.characters = normalizedDescriptors;
  if (generatedAsset || runtimeSource.assets === undefined) runtimeSource.assets = assets;
  return diagnostics;
}

/** Canonical Gallery references carry their own stable asset identity and
 * source path. Promote them to project assets so native catalog validation and
 * runtime lookup see the same identity without duplicating author metadata. */
function normalizeGalleryAssets(runtimeSource: ObjectValue,
  documents: Record<string, unknown>, catalogPath: string): readonly AuthoringDiagnostic[] {
  let catalog = object(documents[catalogPath]);
  if (catalog === undefined && typeof documents[catalogPath] === "string") {
    try { catalog = object(JSON.parse(documents[catalogPath] as string) as unknown); }
    catch { /* The document validator reports invalid JSON below. */ }
  }
  if (!Array.isArray(catalog?.gallery)) return [];
  if (runtimeSource.assets !== undefined && !Array.isArray(runtimeSource.assets))
    return []; // Project schema validation reports the malformed asset list.
  const assets = Array.isArray(runtimeSource.assets) ? [...runtimeSource.assets] : [];
  const byId = new Map<string, ObjectValue>();
  const bySource = new Map<string, ObjectValue>();
  for (const value of assets) {
    const asset = object(value);
    if (asset === undefined) continue;
    if (typeof asset.id === "string") byId.set(asset.id.toLowerCase(), asset);
    if (typeof asset.source === "string") bySource.set(asset.source, asset);
  }
  const diagnostics: AuthoringDiagnostic[] = [];
  for (const [index, value] of catalog.gallery.entries()) {
    const item = object(value);
    if (item === undefined) continue;
    for (const property of ["image", "thumbnail"] as const) {
      const reference = object(item[property]);
      const id = reference?.id;
      const source = reference?.path;
      const kind = reference?.kind;
      if (typeof id !== "string" || typeof source !== "string" ||
          typeof kind !== "string") continue;
      const existingId = byId.get(id.toLowerCase());
      const existingSource = bySource.get(source);
      if (existingId !== undefined || existingSource !== undefined) {
        if (existingId?.source !== source ||
            existingSource !== undefined &&
            (typeof existingSource.id !== "string" ||
             existingSource.id.toLowerCase() !== id.toLowerCase())) {
          diagnostics.push(issue("PXBUILD1071",
            "Gallery asset identity conflicts with an existing project asset",
            catalogPath, `gallery[${index}].${property}: ${id} / ${source}`));
        }
        continue;
      }
      const descriptor = {id, source, kind};
      assets.push(descriptor);
      byId.set(id.toLowerCase(), descriptor);
      bySource.set(source, descriptor);
    }
  }
  if (diagnostics.length === 0) runtimeSource.assets = assets;
  return diagnostics;
}

function defaultUi(projectId: string, name: string, width: number, height: number): unknown {
  const sceneId = stableUuid(`${projectId}:default-ui:scene`);
  const rootId = stableUuid(`${projectId}:default-ui:root`);
  const titleId = stableUuid(`${projectId}:default-ui:title`);
  const startId = stableUuid(`${projectId}:default-ui:start`);
  const layout = (x: number, y: number, nodeWidth: number, nodeHeight: number) => ({
    mode: "free", x, y, width: nodeWidth, height: nodeHeight,
    anchorX: 0, anchorY: 0, anchorRight: 0, anchorBottom: 0,
    pivotX: 0, pivotY: 0, margin: 0, alignment: "start", sizeRule: "fixed",
  });
  return {
    format: "PrismatiXUIScene",
    schemaRevision: 1,
    id: sceneId,
    revision: 1,
    name,
    width,
    height,
    rootId,
    nodes: [{
      id: rootId,
      parentId: null,
      order: 0,
      kind: "control",
      runtimeType: "Control",
      name: "Root",
      visible: true,
      locked: false,
      layout: layout(0, 0, width, height),
      runtimeProperties: {},
      bindings: {},
    }, {
      id: titleId,
      parentId: rootId,
      order: 0,
      kind: "label",
      runtimeType: "Label",
      name: "GameTitle",
      visible: true,
      locked: false,
      layout: layout(Math.round(width * 0.1), Math.round(height * 0.16),
        Math.round(width * 0.8), 96),
      text: name,
      // A long game title shrinks, then ends in an ellipsis, on one line.
      runtimeProperties: {fontSize: 52, minFontSize: 28, textOverflow: "ellipsis", maxLines: 1},
      bindings: {},
    }, {
      id: startId,
      parentId: rootId,
      order: 1,
      kind: "button",
      runtimeType: "Button",
      name: "Start",
      visible: true,
      locked: false,
      layout: layout(Math.round((width - 300) / 2), Math.round(height * 0.55), 300, 64),
      text: "Start",
      onClick: {id: "game.start", arguments: {}},
      accessibilityLabel: "Start game",
      accessibilityRole: "button",
      runtimeProperties: {minFontSize: 14, textOverflow: "ellipsis", maxLines: 1},
      bindings: {},
    }],
    theme: [],
    behaviorGraph: {nodes: [], links: [], groups: []},
    behaviorTriggers: [],
    visualStateGroups: [],
  };
}

/**
 * Expands the beginner-facing single-locale project shape into the unchanged,
 * strict runtime contracts. Explicit advanced configuration always wins.
 * Generated documents are returned in-memory so callers may preview/build a
 * project containing only `Story/main.pxstory` and an optional small manifest.
 */
export function normalizeProject(input: NormalizeProjectInput = {}): Result<NormalizedProjectInput> {
  const projectPath = input.projectPath ?? "project.pxproject";
  const parsedSource = sourceManifest(input.project, projectPath);
  if (!parsedSource.valid || parsedSource.value === undefined)
    return {diagnostics: parsedSource.diagnostics, valid: false};

  const raw = parsedSource.value;
  const includeValue = raw.resourceIncludes;
  if (includeValue !== undefined && (!Array.isArray(includeValue) ||
      includeValue.length > 4096 || !includeValue.every((value: unknown) =>
        typeof value === "string" && isSafeResourcePath(value) &&
        !value.includes(":") && !value.includes("\0") &&
        ![".prismatix", ".git", "node_modules"].includes(value.split("/")[0]!.toLowerCase()) &&
        value.split("/").every((part) => part.length > 0 && part !== "."))))
    return {diagnostics: [issue("PXBUILD1051",
      "resourceIncludes must be an array of safe project-relative file or directory paths", projectPath)],
    valid: false};
  const resourceIncludes = includeValue as readonly string[] | undefined;
  const storyAssetsError = raw.storyAssets === undefined ? undefined
    : storyAssetRootsError(raw.storyAssets);
  if (storyAssetsError !== undefined)
    return {diagnostics: [issue("PXBUILD1056", storyAssetsError, projectPath)], valid: false};
  const storyAssets = raw.storyAssets as StoryAssetRoots | undefined;
  const storyMacrosError = raw.storyMacros === undefined ? undefined
    : storyMacroFilesError(raw.storyMacros);
  if (storyMacrosError !== undefined)
    return {diagnostics: [issue("PXBUILD1120", storyMacrosError, projectPath)], valid: false};
  const storyMacros = raw.storyMacros as readonly string[] | undefined;
  const storyPerformancesError = raw.storyPerformances === undefined ? undefined
    : storyPerformanceFilesError(raw.storyPerformances);
  if (storyPerformancesError !== undefined)
    return {diagnostics: [issue("PXBUILD1122", storyPerformancesError, projectPath)], valid: false};
  const storyPerformances = raw.storyPerformances as readonly string[] | undefined;
  const distributionError = raw.distribution === undefined ? undefined
    : projectDistributionError(raw.distribution);
  if (distributionError !== undefined)
    return {diagnostics: [issue("PXBUILD1065", distributionError, projectPath)], valid: false};
  const distribution = raw.distribution as ProjectDistribution | undefined;
  const ignoreError = raw.ignoreWarnings === undefined ? undefined
    : ignoreWarningsError(raw.ignoreWarnings);
  if (ignoreError !== undefined)
    return {diagnostics: [issue("PXBUILD1142", ignoreError, projectPath)], valid: false};
  const ignoreWarnings = raw.ignoreWarnings as readonly string[] | undefined;
  // player.titleBgm is a list of rules; one track is a list of one.
  const titleBgm = object(raw.settings)?.["player.titleBgm"];
  if (typeof titleBgm === "string")
    return {diagnostics: [{...issue("PXBUILD1112", "player.titleBgm is a list of rules, not a path", projectPath,
      "settings.player.titleBgm"), hint: `"player.titleBgm": [{"path": ${JSON.stringify(titleBgm)}}]`}], valid: false};
  const runtimeSource = {...raw};
  delete runtimeSource.resourceIncludes;
  delete runtimeSource.storyAssets;
  delete runtimeSource.storyMacros;
  delete runtimeSource.storyPerformances;
  delete runtimeSource.distribution;
  delete runtimeSource.ignoreWarnings;
  // Translation settings (character limits) are read by prismatix l10n, not the Player.
  delete runtimeSource.localization;
  const name = typeof raw.name === "string" ? raw.name : "PrismatiX Game";
  const projectId = typeof raw.id === "string" ? raw.id : identifier(name);
  const documents = Object.assign(Object.create(null) as Record<string, unknown>,
    input.documents);
  const characterDiagnostics = normalizeCharacterAuthoring(runtimeSource,
    documents, projectId);
  if (characterDiagnostics.length > 0)
    return {diagnostics: characterDiagnostics, valid: false};
  const locale = typeof raw.defaultLocale === "string" ? raw.defaultLocale
    : input.defaultLocale ?? "en-US";
  const supportedLocales = raw.supportedLocales ?? [locale];
  const resolution = object(raw.resolution) ?? {};
  const width = typeof resolution.width === "number" ? resolution.width : 1280;
  const height = typeof resolution.height === "number" ? resolution.height : 720;
  const storyIndexPath = typeof raw.storyIndex === "string"
    ? raw.storyIndex : "Story/story.pxindex";
  const gameCatalogPath = typeof raw.gameCatalog === "string"
    ? raw.gameCatalog : "Content/game.pxgame";
  const galleryDiagnostics = normalizeGalleryAssets(runtimeSource,
    documents, gameCatalogPath);
  if (galleryDiagnostics.length > 0)
    return {diagnostics: galleryDiagnostics, valid: false};
  const uiEntryPoints = object(raw.uiEntryPoints);
  const defaultUiPath = "Content/UI/Title.pxui";
  // Games start on their title screen. Only a project without a "title"
  // route falls back to another one (the alphabetical first, for stability).
  const defaultUiRoute = uiEntryPoints === undefined || Object.hasOwn(uiEntryPoints, "title")
    ? "title" : Object.keys(uiEntryPoints).sort()[0] ?? "title";
  const entry = object(raw.entry) ?? {};
  const explicitStoryIndex = object(input.documents?.[storyIndexPath]);
  const entryStory = typeof entry.story === "string" ? entry.story
    : typeof explicitStoryIndex?.entryScene === "string" ? explicitStoryIndex.entryScene : "main";
  const storyPath = conventionalStoryPath(input);

  const candidate: unknown = {
    format: "PrismatiXProject",
    schemaRevision: 1,
    id: projectId,
    name,
    version: "0.1.0",
    contentVersion: "1",
    saveVersion: 1,
    defaultLocale: locale,
    supportedLocales,
    storyIndex: storyIndexPath,
    gameCatalog: gameCatalogPath,
    extensions: [],
    assets: [],
    uiEntryPoints: uiEntryPoints ?? {[defaultUiRoute]: defaultUiPath},
    ...runtimeSource,
    resolution: {...{width, height}, ...resolution},
    entry: {
      story: entryStory,
      ui: typeof entry.ui === "string" ? entry.ui : defaultUiRoute,
    },
  };
  const validated = validateDocument<ProjectDocument>("project", candidate, projectPath);
  if (!validated.valid || validated.value === undefined)
    return {diagnostics: validated.diagnostics, valid: false};

  const project = validated.value;
  // Player's JSON-to-Variant adapter has a finite depth. Reject an authored
  // value here instead of publishing a package which fails only at boot.
  const convertibleUiData = (value: unknown, depth: number): boolean => {
    if (depth > 32) return false;
    if (Array.isArray(value)) return value.every((item) =>
      convertibleUiData(item, depth + 1));
    if (value !== null && typeof value === "object") return Object.values(value).every((item) =>
      convertibleUiData(item, depth + 1));
    if (typeof value === "number") return Number.isFinite(value) &&
      (!Number.isInteger(value) || Number.isSafeInteger(value));
    return value === null || typeof value === "string" || typeof value === "boolean";
  };
  const uiData = object(project.settings?.["player.uiData"]);
  if (uiData !== undefined && !Object.values(uiData).every((value) =>
    convertibleUiData(value, 0)))
    return {diagnostics: [issue("PXBUILD1059",
      "player.uiData contains a value too deep or numerically unsafe for Player",
      projectPath, "settings.player.uiData")], valid: false};
  const locales: Record<string, unknown> = {...input.locales};
  if (raw.storyIndex === undefined && documents[project.storyIndex] === undefined) {
    documents[project.storyIndex] = {
      format: "PrismatiXStoryIndex",
      schemaRevision: 1,
      id: "main",
      entryScene: project.entry.story,
      chapters: [{id: "main", title: name, scenes: [project.entry.story]}],
      // One Story plays in every language: its lines are translated by
      // line ID in each locale's strings (prismatix l10n).
      scenes: [{id: project.entry.story, sources: Object.fromEntries(
        [project.defaultLocale, ...(project.supportedLocales ?? [])].map((locale) => [locale, storyPath]))}],
    };
  }
  if (raw.gameCatalog === undefined && documents[project.gameCatalog] === undefined) {
    documents[project.gameCatalog] = {
      format: "PrismatiXGame", schemaRevision: 1,
      variables: [], gallery: [], unlockables: [],
    };
  }
  if (raw.uiEntryPoints === undefined && documents[defaultUiPath] === undefined) {
    documents[defaultUiPath] = defaultUi(project.id, name,
      project.resolution.width, project.resolution.height);
  }
  if (project.supportedLocales.length === 1 && locales[project.defaultLocale] === undefined) {
    locales[project.defaultLocale] = {
      format: "PrismatiXLocale", schemaRevision: 1,
      locale: project.defaultLocale, strings: {},
    };
  }

  return {
    value: {
      project,
      documents,
      sourceFiles: input.sourceFiles ?? {},
      locales,
      projectPath,
      storyPath,
      resourceIncludes: resourceIncludes ?? [],
      ...(storyAssets === undefined ? {} : {storyAssets}),
      ...(storyMacros === undefined ? {} : {storyMacros}),
      ...(storyPerformances === undefined ? {} : {storyPerformances}),
      ...(distribution === undefined ? {} : {distribution}),
      ...(ignoreWarnings === undefined ? {} : {ignoreWarnings}),
    },
    diagnostics: validated.diagnostics,
    valid: true,
  };
}
