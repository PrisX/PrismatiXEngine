// Authenticode signing of a packed Windows game (distribution.signing.windows,
// docs/shipping.md, Signing your game). The Packager rewrites the Player's
// resources for every game (name, icon, version information), which drops any
// signature the engine release gave it, so a game is unsigned until its maker
// signs it with their own certificate:
//
//   signtool       on Windows (Windows SDK), with a PFX or a certificate in
//                  the Windows certificate store
//   osslsigncode   on any host (Linux and macOS CI included), with a PFX
//   Azure Trusted Signing
//                  signtool with Microsoft's Azure.CodeSigning.Dlib.dll
//
// The project file names the tool and public settings only. The certificate
// and its password come from the environment (PRISMATIX_WINDOWS_PFX or
// PRISMATIX_WINDOWS_PFX_BASE64, PRISMATIX_WINDOWS_PFX_PASSWORD); osslsigncode
// reads the password from a private temporary file. Nothing is downloaded.

import {createHash, X509Certificate} from "node:crypto";
import {access, chmod, constants, mkdtemp, readdir, readFile, rename, rm, stat, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {existsSync} from "node:fs";
import {join, relative, sep} from "node:path";
import {currentDirectory} from "./cli/io.js";
import {findProgram} from "./program-path.js";

export type Run = (command: string, args: readonly string[]) => Promise<{code: number; stdout: string; stderr: string}>;

export type WindowsSigningTool = "signtool" | "osslsigncode" | "azure-trusted-signing";

/** distribution.signing.windows as the authoring SDK validated it. */
export interface WindowsSigningSettings {
  readonly tool?: WindowsSigningTool;
  readonly timestampUrl?: string;
  readonly certificateSha1?: string;
  readonly description?: string;
  readonly descriptionUrl?: string;
  readonly azure?: {readonly endpoint: string; readonly account: string; readonly certificateProfile: string};
}

/** How one pack signs: the tool found, the credential and the public settings. */
export interface WindowsSigningPlan {
  readonly tool: "signtool" | "osslsigncode";
  readonly executable: string;
  readonly credential:
    | {readonly kind: "pfx"; readonly file: string; readonly password?: string}
    | {readonly kind: "store"; readonly sha1: string}
    | {readonly kind: "azure"; readonly dlib: string; readonly metadata: string};
  /** Undefined when timestamping is off ("none"). */
  readonly timestampUrl?: string;
  readonly description?: string;
  readonly descriptionUrl?: string;
  /** Temporary files (a decoded PFX, Azure metadata) removed by `dispose`. */
  readonly dispose: () => Promise<void>;
}

export class WindowsSigningError extends Error {
  constructor(message: string, readonly hint?: string) {
    super(message);
    this.name = "WindowsSigningError";
  }
}

export const defaultTimestampUrl = "http://timestamp.digicert.com";
export const azureTimestampUrl = "http://timestamp.acs.microsoft.com";

const value = (environment: NodeJS.ProcessEnv, name: string) =>
  environment[name] === undefined || environment[name] === "" ? undefined : environment[name];

/**
 * Whether a pack signs its Windows build: distribution.signing.windows is
 * set, or a certificate is in the environment (CI that signs every project).
 */
export function windowsSigningRequested(settings: WindowsSigningSettings | undefined,
  environment: NodeJS.ProcessEnv = process.env): boolean {
  return settings !== undefined || value(environment, "PRISMATIX_WINDOWS_PFX") !== undefined ||
    value(environment, "PRISMATIX_WINDOWS_PFX_BASE64") !== undefined;
}

async function executable(path: string, platform: NodeJS.Platform): Promise<boolean> {
  try {
    if (!(await stat(path)).isFile()) return false;
    await access(path, platform === "win32" ? constants.F_OK : constants.X_OK);
    return true;
  } catch { return false; }
}

// Only absolute PATH entries outside the project the CLI works in, and only
// programs started without a shell (program-path.ts): a signing tool dropped
// into a shared project never runs.
async function onPath(name: string, environment: NodeJS.ProcessEnv, platform: NodeJS.Platform): Promise<string | undefined> {
  const here = currentDirectory();
  const found = await findProgram(name, [existsSync(join(here, "prismatix.json")) ? here : undefined],
    environment, platform);
  return found !== undefined && await executable(found, platform) ? found : undefined;
}

/** Windows SDK version folders, newest first ("10.0.26100.0" before "10.0.17134.0"). */
export function newestSdkVersions(names: readonly string[]): string[] {
  const parse = (name: string) => name.split(".").map(Number);
  return names.filter((name) => /^\d+(?:\.\d+){3}$/u.test(name)).sort((a, b) => {
    const left = parse(a); const right = parse(b);
    for (let index = 0; index < 4; index++) if (left[index] !== right[index]) return right[index]! - left[index]!;
    return 0;
  });
}

/** signtool: PRISMATIX_SIGNTOOL, PATH, then the newest Windows SDK's (for this machine's architecture). */
export async function findSigntool(environment: NodeJS.ProcessEnv = process.env,
  platform: NodeJS.Platform = process.platform, arch: string = process.arch): Promise<string | undefined> {
  const explicit = value(environment, "PRISMATIX_SIGNTOOL");
  if (explicit !== undefined) {
    if (await executable(explicit, platform)) return explicit;
    throw new WindowsSigningError(`PRISMATIX_SIGNTOOL names ${explicit}, which is not an executable file`);
  }
  const found = await onPath("signtool", environment, platform);
  if (found !== undefined || platform !== "win32") return found;
  const kits = join(environment["ProgramFiles(x86)"] ?? "C:\\Program Files (x86)", "Windows Kits", "10", "bin");
  const versions = newestSdkVersions(await readdir(kits).catch(() => [] as string[]));
  for (const version of versions)
    for (const architecture of arch === "arm64" ? ["arm64", "x64"] : ["x64", "x86"]) {
      const candidate = join(kits, version, architecture, "signtool.exe");
      if (await executable(candidate, platform)) return candidate;
    }
  return undefined;
}

/** osslsigncode: PRISMATIX_OSSLSIGNCODE, then PATH. */
export async function findOsslsigncode(environment: NodeJS.ProcessEnv = process.env,
  platform: NodeJS.Platform = process.platform): Promise<string | undefined> {
  const explicit = value(environment, "PRISMATIX_OSSLSIGNCODE");
  if (explicit !== undefined) {
    if (await executable(explicit, platform)) return explicit;
    throw new WindowsSigningError(`PRISMATIX_OSSLSIGNCODE names ${explicit}, which is not an executable file`);
  }
  return onPath("osslsigncode", environment, platform);
}

export const signtoolInstallHint = "install the Windows SDK's Signing Tools (Visual Studio Installer, or " +
  "https://developer.microsoft.com/windows/downloads/windows-sdk/) or name signtool.exe in PRISMATIX_SIGNTOOL";
export const osslsigncodeInstallHint = "install osslsigncode (apt install osslsigncode, brew install osslsigncode, " +
  "or https://github.com/mtrojnar/osslsigncode/releases) or name it in PRISMATIX_OSSLSIGNCODE";

export interface ResolveOptions {
  readonly environment?: NodeJS.ProcessEnv;
  readonly platform?: NodeJS.Platform;
  /** Default description (signtool /d): the product name. */
  readonly description?: string;
  readonly findSigntool?: () => Promise<string | undefined>;
  readonly findOsslsigncode?: () => Promise<string | undefined>;
}

/**
 * Turns distribution.signing.windows and the environment into a plan, or
 * explains what is missing. Called before anything is packed, so a missing
 * certificate fails at once.
 */
export async function resolveWindowsSigning(settings: WindowsSigningSettings | undefined,
  options: ResolveOptions = {}): Promise<WindowsSigningPlan> {
  const environment = options.environment ?? process.env;
  const platform = options.platform ?? process.platform;
  const requested = settings?.tool;
  const timestampSetting = value(environment, "PRISMATIX_WINDOWS_TIMESTAMP_URL") ?? settings?.timestampUrl;
  const descriptive = {
    ...(settings?.description ?? options.description) === undefined ? {} : {description: settings?.description ?? options.description},
    ...(settings?.descriptionUrl === undefined ? {} : {descriptionUrl: settings.descriptionUrl}),
  };
  const temporary: string[] = [];
  const dispose = async () => { for (const path of temporary) await rm(path, {recursive: true, force: true}); };
  const secrets = async () => {
    const directory = await mkdtemp(join(tmpdir(), "prismatix-authenticode-"));
    temporary.push(directory);
    return directory;
  };
  try {
    if (requested === "azure-trusted-signing") {
      if (platform !== "win32")
        throw new WindowsSigningError("Azure Trusted Signing signs through signtool and Microsoft's dlib, which run on Windows",
          "Pack the Windows build on Windows (windows-latest in CI), or sign with a PFX and osslsigncode here");
      const signtool = await (options.findSigntool ?? (() => findSigntool(environment, platform)))();
      if (signtool === undefined) throw new WindowsSigningError("signtool was not found", signtoolInstallHint);
      const dlib = value(environment, "PRISMATIX_AZURE_SIGNING_DLIB");
      if (dlib === undefined || !(await stat(dlib).then((info) => info.isFile(), () => false)))
        throw new WindowsSigningError("Azure Trusted Signing needs PRISMATIX_AZURE_SIGNING_DLIB, the path of " +
          "Azure.CodeSigning.Dlib.dll", "It comes in the Microsoft.Trusted.Signing.Client NuGet package (bin/x64). " +
          "Sign in with AZURE_TENANT_ID, AZURE_CLIENT_ID and AZURE_CLIENT_SECRET, a managed identity or `az login`.");
      const azure = settings!.azure!;
      const metadata = join(await secrets(), "metadata.json");
      await writeFile(metadata, `${JSON.stringify({Endpoint: azure.endpoint, CodeSigningAccountName: azure.account,
        CertificateProfileName: azure.certificateProfile})}\n`, {mode: 0o600});
      return {tool: "signtool", executable: signtool, credential: {kind: "azure", dlib, metadata},
        ...(timestampSetting === "none" ? {} : {timestampUrl: timestampSetting ?? azureTimestampUrl}), ...descriptive, dispose};
    }
    const sha1 = value(environment, "PRISMATIX_WINDOWS_CERT_SHA1") ?? settings?.certificateSha1;
    let pfx = value(environment, "PRISMATIX_WINDOWS_PFX");
    const pfxBase64 = value(environment, "PRISMATIX_WINDOWS_PFX_BASE64");
    if (pfx === undefined && pfxBase64 !== undefined) {
      const bytes = Buffer.from(pfxBase64.replace(/\s+/gu, ""), "base64");
      if (bytes.length < 64) throw new WindowsSigningError("PRISMATIX_WINDOWS_PFX_BASE64 does not hold a PFX certificate");
      pfx = join(await secrets(), "certificate.pfx");
      await writeFile(pfx, bytes, {mode: 0o600, flag: "wx"});
      await chmod(pfx, 0o600);
    } else if (pfx !== undefined && !(await stat(pfx).then((info) => info.isFile(), () => false))) {
      throw new WindowsSigningError(`PRISMATIX_WINDOWS_PFX names ${pfx}, which is not a file`);
    }
    const password = value(environment, "PRISMATIX_WINDOWS_PFX_PASSWORD");
    if (pfx === undefined && sha1 === undefined)
      throw new WindowsSigningError("distribution.signing.windows is set, but no certificate is: set PRISMATIX_WINDOWS_PFX " +
        "(the .pfx path) or PRISMATIX_WINDOWS_PFX_BASE64, and PRISMATIX_WINDOWS_PFX_PASSWORD",
        "Keep the certificate outside the project; in CI pass both as secrets. `--no-sign` packs an unsigned test build.");
    const tool = requested ?? (platform === "win32" ? "signtool" : "osslsigncode");
    const credential = pfx !== undefined
      ? {kind: "pfx" as const, file: pfx, ...(password === undefined ? {} : {password})}
      : {kind: "store" as const, sha1: sha1!.toUpperCase()};
    if (tool === "osslsigncode" && credential.kind === "store")
      throw new WindowsSigningError("certificateSha1 names a certificate in the Windows certificate store, which only signtool reads",
        "Export the certificate with its private key as a .pfx and set PRISMATIX_WINDOWS_PFX");
    let found: string | undefined;
    if (tool === "signtool") {
      if (platform !== "win32" && requested === "signtool")
        throw new WindowsSigningError("signtool runs only on Windows", "Leave distribution.signing.windows.tool unset to sign with osslsigncode here");
      found = await (options.findSigntool ?? (() => findSigntool(environment, platform)))();
      if (found === undefined && requested === undefined && credential.kind === "pfx") {
        // A Windows computer without the SDK can still sign with osslsigncode.
        const fallback = await (options.findOsslsigncode ?? (() => findOsslsigncode(environment, platform)))();
        if (fallback !== undefined)
          return {tool: "osslsigncode", executable: fallback, credential,
            ...(timestampSetting === "none" ? {} : {timestampUrl: timestampSetting ?? defaultTimestampUrl}), ...descriptive, dispose};
      }
      if (found === undefined) throw new WindowsSigningError("signtool was not found", signtoolInstallHint);
    } else {
      found = await (options.findOsslsigncode ?? (() => findOsslsigncode(environment, platform)))();
      if (found === undefined) throw new WindowsSigningError("osslsigncode was not found", osslsigncodeInstallHint);
    }
    return {tool: tool as "signtool" | "osslsigncode", executable: found, credential,
      ...(timestampSetting === "none" ? {} : {timestampUrl: timestampSetting ?? defaultTimestampUrl}), ...descriptive, dispose};
  } catch (error) {
    await dispose();
    throw error;
  }
}

/** `signtool sign` arguments for `files` (one invocation signs them all). */
export function signtoolArguments(plan: WindowsSigningPlan, files: readonly string[]): string[] {
  const args = ["sign", "/fd", "SHA256"];
  const credential = plan.credential;
  if (credential.kind === "pfx") {
    args.push("/f", credential.file);
    if (credential.password !== undefined) args.push("/p", credential.password);
  } else if (credential.kind === "store") {
    args.push("/sha1", credential.sha1);
  } else {
    args.push("/dlib", credential.dlib, "/dmdf", credential.metadata);
  }
  if (plan.timestampUrl !== undefined) args.push("/tr", plan.timestampUrl, "/td", "SHA256");
  if (plan.description !== undefined) args.push("/d", plan.description);
  if (plan.descriptionUrl !== undefined) args.push("/du", plan.descriptionUrl);
  return [...args, ...files];
}

/** `osslsigncode sign` arguments for one file, written to `output`. */
export function osslsigncodeArguments(plan: WindowsSigningPlan, input: string, output: string,
  passwordFile?: string): string[] {
  if (plan.credential.kind !== "pfx") throw new WindowsSigningError("osslsigncode signs with a PFX certificate");
  const args = ["sign", "-pkcs12", plan.credential.file];
  if (passwordFile !== undefined) args.push("-readpass", passwordFile);
  args.push("-h", "sha256");
  if (plan.timestampUrl !== undefined) args.push("-ts", plan.timestampUrl);
  if (plan.description !== undefined) args.push("-n", plan.description);
  if (plan.descriptionUrl !== undefined) args.push("-i", plan.descriptionUrl);
  return [...args, "-in", input, "-out", output];
}

/** Hides the PFX password in a command line shown in an error. */
function redact(args: readonly string[]): string {
  return args.map((arg, index) => index > 0 && args[index - 1] === "/p" ? "********" : arg)
    .map((arg) => /\s/u.test(arg) ? JSON.stringify(arg) : arg).join(" ");
}

/** Signs each file in place. */
export async function signWindowsFiles(plan: WindowsSigningPlan, files: readonly string[], run: Run,
  onProgress?: (message: string) => void): Promise<void> {
  if (files.length === 0) return;
  if (plan.tool === "signtool") {
    // A few files per call keeps the command line short.
    for (let index = 0; index < files.length; index += 16) {
      const batch = files.slice(index, index + 16);
      onProgress?.(`Signing ${batch.length} file(s) with signtool${plan.timestampUrl === undefined ? "" : " (timestamped)"}`);
      const args = signtoolArguments(plan, batch);
      const result = await run(plan.executable, args);
      if (result.code !== 0)
        throw new WindowsSigningError(`signtool failed (${result.code}): ${(result.stderr || result.stdout).trim()}`,
          `Command: signtool ${redact(args)}`);
    }
    return;
  }
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-osslsigncode-"));
  try {
    let passwordFile: string | undefined;
    if (plan.credential.kind === "pfx" && plan.credential.password !== undefined) {
      passwordFile = join(scratch, "password");
      await writeFile(passwordFile, plan.credential.password, {mode: 0o600, flag: "wx"});
      await chmod(passwordFile, 0o600);
    }
    for (const file of files) {
      onProgress?.(`Signing ${file} with osslsigncode${plan.timestampUrl === undefined ? "" : " (timestamped)"}`);
      const output = `${file}.signed`;
      await rm(output, {force: true});
      const args = osslsigncodeArguments(plan, file, output, passwordFile);
      const result = await run(plan.executable, args);
      if (result.code !== 0) {
        await rm(output, {force: true});
        throw new WindowsSigningError(`osslsigncode failed (${result.code}) for ${file}: ${(result.stderr || result.stdout).trim()}`,
          `Command: osslsigncode ${redact(args)}`);
      }
      await rename(output, file);
    }
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
}

interface PeLayout {
  readonly checksum: number;
  readonly securityEntry: number;
  readonly certificateOffset: number;
  readonly certificateSize: number;
}

function peLayout(bytes: Buffer): PeLayout | undefined {
  if (bytes.length < 0x40 || bytes[0] !== 0x4d || bytes[1] !== 0x5a) return undefined;
  const pe = bytes.readUInt32LE(0x3c);
  if (pe + 24 > bytes.length || bytes.readUInt32BE(pe) !== 0x50450000) return undefined;
  const optional = pe + 24;
  const magic = bytes.readUInt16LE(optional);
  const directories = optional + (magic === 0x20b ? 112 : magic === 0x10b ? 96 : -1);
  if (directories < optional || directories + 5 * 8 > bytes.length) return undefined;
  const securityEntry = directories + 4 * 8;
  return {checksum: optional + 64, securityEntry,
    certificateOffset: bytes.readUInt32LE(securityEntry), certificateSize: bytes.readUInt32LE(securityEntry + 4)};
}

/** Whether a PE file carries an embedded signature (a certificate table); undefined for anything else. */
export function peSigned(bytes: Buffer): boolean | undefined {
  const layout = peLayout(bytes);
  return layout === undefined ? undefined : layout.certificateOffset !== 0 && layout.certificateSize !== 0;
}

/**
 * The Authenticode SHA-256 digest of a PE file: everything except the
 * checksum, the certificate table entry and the certificate table itself.
 */
export function authenticodeDigest(bytes: Buffer): Buffer | undefined {
  const layout = peLayout(bytes);
  if (layout === undefined) return undefined;
  const end = layout.certificateOffset !== 0 && layout.certificateSize !== 0 ? layout.certificateOffset : bytes.length;
  if (end > bytes.length) return undefined;
  return createHash("sha256")
    .update(bytes.subarray(0, layout.checksum))
    .update(bytes.subarray(layout.checksum + 4, layout.securityEntry))
    .update(bytes.subarray(layout.securityEntry + 8, end))
    .digest();
}

/**
 * Checks a signed PE file without Windows' trust store: it carries a
 * certificate table, the PKCS#7 signature in it covers this file's
 * Authenticode digest, and (with `certificate`) it was made with that
 * certificate. It does not check the certificate chain or the signature's
 * cryptography; signtool verify /pa and osslsigncode verify do.
 */
export function inspectAuthenticode(bytes: Buffer, certificate?: Buffer):
  {signed: boolean; digestMatches: boolean; certificateMatches?: boolean} {
  const layout = peLayout(bytes);
  if (layout === undefined || layout.certificateOffset === 0 || layout.certificateSize === 0)
    return {signed: false, digestMatches: false};
  const table = bytes.subarray(layout.certificateOffset, layout.certificateOffset + layout.certificateSize);
  const digest = authenticodeDigest(bytes);
  return {signed: true, digestMatches: digest !== undefined && table.includes(digest),
    ...(certificate === undefined ? {} : {certificateMatches: table.includes(certificate)})};
}

/** A certificate's DER bytes from PEM or DER. */
export function certificateDer(certificate: Buffer | string): Buffer {
  return new X509Certificate(certificate).raw;
}

/**
 * The files of a laid-out Windows distribution to sign: every .exe, and each
 * .dll that has no signature of its own (the engine's runtime libraries keep
 * theirs). Native extension libraries (Plugins/) are pinned by hash in the
 * package manifest and must be signed before the build, so they are skipped.
 */
export async function windowsFilesToSign(distribution: string): Promise<{sign: string[]; skipped: string[]}> {
  const sign: string[] = [];
  const skipped: string[] = [];
  const visit = async (directory: string, depth: number): Promise<void> => {
    if (depth > 8) return;
    for (const entry of (await readdir(directory, {withFileTypes: true})).sort((a, b) => a.name.localeCompare(b.name))) {
      const path = join(directory, entry.name);
      const rel = relative(distribution, path).split(sep);
      if (entry.isDirectory()) {
        if (!rel.some((part) => part.toLowerCase() === "plugins")) await visit(path, depth + 1);
        continue;
      }
      if (!entry.isFile()) continue;
      const extension = entry.name.toLowerCase().slice(entry.name.lastIndexOf("."));
      if (extension !== ".exe" && extension !== ".dll") continue;
      const bytes = await readFile(path);
      const signed = peSigned(bytes);
      if (signed === undefined) continue;
      if (extension === ".exe" || !signed) sign.push(path); else skipped.push(path);
    }
  };
  await visit(distribution, 0);
  return {sign, skipped};
}
