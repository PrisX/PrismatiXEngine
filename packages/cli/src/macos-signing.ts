// Signing a packed macOS .app. Apple silicon runs nothing unsigned, and a
// bundle whose files changed after its executable was signed reads as
// "damaged", so every packed .app is at least signed ad hoc:
//
//   on a Mac          codesign --sign - (Xcode Command Line Tools)
//   anywhere else     rcodesign sign (apple-codesign), when installed
//
// With a Developer ID Application certificate (PRISMATIX_MACOS_P12 and
// PRISMATIX_MACOS_P12_PASSWORD) rcodesign signs with the hardened runtime on
// any host, and with an App Store Connect API key (PRISMATIX_MACOS_NOTARY_KEY)
// it also notarizes and staples the ticket. rcodesign is never downloaded:
// PRISMATIX_RCODESIGN names it, else it is looked up on PATH.

import {access, chmod, constants, mkdtemp, readdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {delimiter, join} from "node:path";

export type Run = (command: string, args: readonly string[]) => Promise<{code: number; stdout: string; stderr: string}>;

export interface MacSigningCredentials {
  readonly p12?: string;
  readonly p12Password?: string;
  readonly notaryKey?: string;
}

export function macSigningCredentials(environment: NodeJS.ProcessEnv = process.env): MacSigningCredentials {
  const value = (name: string) => environment[name] === undefined || environment[name] === "" ? undefined : environment[name];
  const p12 = value("PRISMATIX_MACOS_P12");
  const p12Password = value("PRISMATIX_MACOS_P12_PASSWORD");
  const notaryKey = value("PRISMATIX_MACOS_NOTARY_KEY");
  return {...(p12 === undefined ? {} : {p12}), ...(p12Password === undefined ? {} : {p12Password}),
    ...(notaryKey === undefined ? {} : {notaryKey})};
}

/** rcodesign from PRISMATIX_RCODESIGN or PATH; undefined when neither has it. */
export async function findRcodesign(environment: NodeJS.ProcessEnv = process.env,
  platform: NodeJS.Platform = process.platform): Promise<string | undefined> {
  const executable = async (path: string) => {
    try { await access(path, platform === "win32" ? constants.F_OK : constants.X_OK); return true; }
    catch { return false; }
  };
  const explicit = environment.PRISMATIX_RCODESIGN;
  if (explicit) {
    if (await executable(explicit)) return explicit;
    throw new Error(`PRISMATIX_RCODESIGN names ${explicit}, which is not an executable file`);
  }
  const names = platform === "win32"
    ? (environment.PATHEXT ?? ".EXE;.CMD;.BAT").split(";").filter(Boolean).map(extension => `rcodesign${extension.toLowerCase()}`)
    : ["rcodesign"];
  for (const directory of (environment.PATH ?? environment.Path ?? "").split(platform === "win32" ? ";" : delimiter)) {
    if (!directory) continue;
    for (const name of names) if (await executable(join(directory, name))) return join(directory, name);
  }
  return undefined;
}

export interface MacSigningOutcome {
  /** "developer-id" (hardened runtime), "adhoc", or "none" when no signing tool was available. */
  readonly signature: "developer-id" | "adhoc" | "none";
  readonly notarized: boolean;
  readonly tool?: "codesign" | "rcodesign";
  readonly warnings: readonly string[];
}

export const rcodesignInstallHint =
  "install rcodesign (apple-codesign: `cargo install apple-codesign`, or a release binary from " +
  "https://github.com/indygreg/apple-platform-rs/releases) and put it on PATH or in PRISMATIX_RCODESIGN";

/**
 * Signs `app` with rcodesign: with the Developer ID certificate when the
 * credentials name one (then notarizing when they name an API key), else ad
 * hoc. `macHost` keeps ad hoc signing on a Mac for `codesign`, which the
 * caller runs. The certificate password goes through a private temporary
 * file, never the command line.
 */
export async function signMacAppBundle(app: string, run: Run, options: {
  readonly environment?: NodeJS.ProcessEnv;
  readonly macHost?: boolean;
  readonly onProgress?: (message: string) => void;
  /** How messages name the app (its published place rather than a staging folder). */
  readonly label?: string;
  /** Whether the Player inside already carries a valid ad hoc signature (the linker's). */
  readonly playerSigned?: boolean;
} = {}): Promise<MacSigningOutcome | undefined> {
  const environment = options.environment ?? process.env;
  const label = options.label ?? app;
  const credentials = macSigningCredentials(environment);
  if (credentials.p12 === undefined) {
    if (credentials.notaryKey !== undefined)
      throw new Error("PRISMATIX_MACOS_NOTARY_KEY needs a Developer ID certificate in PRISMATIX_MACOS_P12; " +
        "Apple notarizes only Developer ID signed apps");
    if (options.macHost === true) return undefined;
    const rcodesign = await findRcodesign(environment);
    if (rcodesign === undefined)
      return {signature: "none", notarized: false, warnings: [
        `${label} is not signed as a bundle` +
        (options.playerSigned === true ? " (its Player keeps the linker's ad hoc signature, so it can run)" : "") +
        ": players who download it see it refused as damaged or from an unidentified developer until they " +
        `clear the quarantine. To sign it ad hoc from this computer, ${rcodesignInstallHint}; or sign it on a Mac ` +
        "(codesign --force --deep --sign - <app>). docs/shipping.md, Packing for other platforms, explains both."]};
    options.onProgress?.(`Signing ${label} ad hoc with rcodesign`);
    const signed = await run(rcodesign, ["sign", app]);
    if (signed.code !== 0) throw new Error(`rcodesign sign ${label} failed: ${(signed.stderr || signed.stdout).trim()}`);
    return {signature: "adhoc", notarized: false, tool: "rcodesign", warnings: []};
  }
  if (credentials.p12Password === undefined)
    throw new Error("PRISMATIX_MACOS_P12 is set but PRISMATIX_MACOS_P12_PASSWORD is not");
  const rcodesign = await findRcodesign(environment);
  if (rcodesign === undefined) throw new Error(`Developer ID signing uses rcodesign: ${rcodesignInstallHint}`);
  const secrets = await mkdtemp(join(tmpdir(), "prismatix-sign-"));
  try {
    const password = join(secrets, "p12-password");
    await writeFile(password, credentials.p12Password, {mode: 0o600, flag: "wx"});
    await chmod(password, 0o600);
    options.onProgress?.(`Signing ${label} with the Developer ID certificate (hardened runtime)`);
    const signed = await run(rcodesign, ["sign", "--p12-file", credentials.p12, "--p12-password-file", password,
      "--code-signature-flags", "runtime", app]);
    if (signed.code !== 0) throw new Error(`rcodesign sign ${label} failed: ${(signed.stderr || signed.stdout).trim()}`);
  } finally {
    await rm(secrets, {recursive: true, force: true});
  }
  if (credentials.notaryKey === undefined)
    return {signature: "developer-id", notarized: false, tool: "rcodesign", warnings: [
      `${label} is signed with your Developer ID but not notarized; set PRISMATIX_MACOS_NOTARY_KEY to notarize it, ` +
      "or players see a warning the first time they open it."]};
  options.onProgress?.(`Notarizing ${label} with Apple (this waits for Apple's answer, usually a few minutes)`);
  const notarized = await run(rcodesign, ["notary-submit", "--api-key-file", credentials.notaryKey, "--staple", app]);
  if (notarized.code !== 0)
    throw new Error(`rcodesign notary-submit ${label} failed: ${(notarized.stderr || notarized.stdout).trim()}`);
  return {signature: "developer-id", notarized: true, tool: "rcodesign", warnings: []};
}

// Signing on a Mac with a codesign identity from the keychain
// (distribution.signing.macos.identity, or PRISMATIX_MACOS_IDENTITY), and
// notarizing with notarytool. Credentials for notarytool come from the
// environment: a keychain profile (`xcrun notarytool store-credentials`) in
// PRISMATIX_NOTARY_KEYCHAIN_PROFILE, or an App Store Connect API key in
// PRISMATIX_NOTARY_API_KEY (the AuthKey_<id>.p8 path),
// PRISMATIX_NOTARY_API_KEY_ID and PRISMATIX_NOTARY_API_ISSUER.

/** distribution.signing.macos as the authoring SDK validated it. */
export interface AppleSigningSettings {
  readonly identity?: string;
  readonly teamId?: string;
  readonly entitlements?: string;
  readonly notarize?: boolean;
}

/** The codesign identity a macOS pack uses: PRISMATIX_MACOS_IDENTITY, else distribution.signing.macos.identity. */
export function macSigningIdentity(settings: AppleSigningSettings | undefined,
  environment: NodeJS.ProcessEnv = process.env): string | undefined {
  const fromEnvironment = environment.PRISMATIX_MACOS_IDENTITY;
  return fromEnvironment !== undefined && fromEnvironment !== "" ? fromEnvironment : settings?.identity;
}

/** notarytool's credential arguments from the environment, or undefined when none are set. */
export function notarytoolCredentials(environment: NodeJS.ProcessEnv = process.env): string[] | undefined {
  const value = (name: string) => environment[name] === undefined || environment[name] === "" ? undefined : environment[name];
  const profile = value("PRISMATIX_NOTARY_KEYCHAIN_PROFILE");
  if (profile !== undefined) return ["--keychain-profile", profile];
  const key = value("PRISMATIX_NOTARY_API_KEY");
  const keyId = value("PRISMATIX_NOTARY_API_KEY_ID");
  const issuer = value("PRISMATIX_NOTARY_API_ISSUER");
  if (key === undefined && keyId === undefined && issuer === undefined) return undefined;
  if (key === undefined || keyId === undefined || issuer === undefined)
    throw new Error("Notarizing with an App Store Connect API key needs PRISMATIX_NOTARY_API_KEY (the .p8 file), " +
      "PRISMATIX_NOTARY_API_KEY_ID and PRISMATIX_NOTARY_API_ISSUER together");
  return ["--key", key, "--key-id", keyId, "--issuer", issuer];
}

/** The codesign invocations that sign a bundle's libraries, then the bundle, with the hardened runtime. */
export function codesignCommands(app: string, libraries: readonly string[], identity: string,
  entitlements?: string): string[][] {
  const base = ["--force", "--timestamp", "--options", "runtime", "--sign", identity];
  return [
    ...libraries.map((library) => ["codesign", ...base, library]),
    ["codesign", ...base, ...(entitlements === undefined ? [] : ["--entitlements", entitlements]), app],
    ["codesign", "--verify", "--strict", "--verbose=2", app],
  ];
}

/** notarytool's verdict from `submit --output-format json`. */
export function notarytoolVerdict(output: string): {id?: string; status?: string} {
  const line = output.split(/\r?\n/u).reverse().find((text) => text.trim().startsWith("{"));
  try {
    const parsed = JSON.parse(line ?? "{}") as {id?: unknown; status?: unknown};
    return {...(typeof parsed.id === "string" ? {id: parsed.id} : {}),
      ...(typeof parsed.status === "string" ? {status: parsed.status} : {})};
  } catch { return {}; }
}

/**
 * Signs `app` on a Mac with `identity` and the hardened runtime (each
 * Contents/Frameworks library first), then notarizes it with notarytool and
 * staples the ticket when credentials are set and `notarize` is not false.
 * Native extension libraries in Contents/Resources/Plugins keep the
 * signature they were built with: the package manifest pins their bytes.
 */
export async function signMacAppWithIdentity(app: string, run: Run, options: {
  readonly identity: string;
  readonly entitlements?: string;
  readonly notarize?: boolean;
  readonly environment?: NodeJS.ProcessEnv;
  readonly label?: string;
  readonly onProgress?: (message: string) => void;
}): Promise<MacSigningOutcome> {
  const label = options.label ?? app;
  const environment = options.environment ?? process.env;
  const frameworks = join(app, "Contents", "Frameworks");
  const libraries = (await readdir(frameworks).catch(() => [] as string[]))
    .filter((name) => name.toLowerCase().endsWith(".dylib")).sort().map((name) => join(frameworks, name));
  options.onProgress?.(`Signing ${label} as ${options.identity} (hardened runtime)`);
  for (const [command, ...args] of codesignCommands(app, libraries, options.identity, options.entitlements)) {
    const result = await run(command!, args);
    if (result.code !== 0)
      throw new Error(`codesign ${args.includes("--verify") ? "--verify" : ""} ${args.at(-1)} failed: ` +
        `${(result.stderr || result.stdout).trim()}`.replace(/ {2}/gu, " "));
  }
  const warnings: string[] = [];
  const plugins = await readdir(join(app, "Contents", "Resources", "Plugins")).catch(() => [] as string[]);
  if (plugins.length > 0 && options.entitlements === undefined)
    warnings.push(`${label} carries native extensions, which the hardened runtime loads only when they are signed by your ` +
      "team: sign their libraries with your identity before building, or allow other signers with an entitlements file " +
      "(distribution.signing.macos.entitlements) that sets com.apple.security.cs.disable-library-validation");
  if (options.notarize === false) return {signature: "developer-id", notarized: false, tool: "codesign", warnings};
  const credentials = notarytoolCredentials(environment);
  if (credentials === undefined)
    return {signature: "developer-id", notarized: false, tool: "codesign", warnings: [...warnings,
      `${label} is signed but not notarized: set PRISMATIX_NOTARY_KEYCHAIN_PROFILE (xcrun notarytool store-credentials) ` +
      "or PRISMATIX_NOTARY_API_KEY, PRISMATIX_NOTARY_API_KEY_ID and PRISMATIX_NOTARY_API_ISSUER, or players see a warning " +
      "the first time they open it"]};
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-notary-"));
  try {
    const archive = join(scratch, "submission.zip");
    const zipped = await run("ditto", ["-c", "-k", "--keepParent", app, archive]);
    if (zipped.code !== 0) throw new Error(`ditto could not archive ${label}: ${zipped.stderr.trim()}`);
    options.onProgress?.(`Notarizing ${label} with Apple (this waits for Apple's answer, usually a few minutes)`);
    const submitted = await run("xcrun", ["notarytool", "submit", archive, ...credentials, "--wait", "--output-format", "json"]);
    const verdict = notarytoolVerdict(submitted.stdout);
    if (submitted.code !== 0 || verdict.status !== "Accepted") {
      const log = verdict.id === undefined ? undefined
        : await run("xcrun", ["notarytool", "log", verdict.id, ...credentials]).catch(() => undefined);
      throw new Error(`Apple did not notarize ${label} (${verdict.status ?? `notarytool exited with ${submitted.code}`}): ` +
        `${(submitted.stderr || submitted.stdout).trim()}${log === undefined ? "" : `\n${log.stdout.trim()}`}`);
    }
    const stapled = await run("xcrun", ["stapler", "staple", app]);
    if (stapled.code !== 0) throw new Error(`stapler could not staple ${label}: ${(stapled.stderr || stapled.stdout).trim()}`);
  } finally {
    await rm(scratch, {recursive: true, force: true});
  }
  return {signature: "developer-id", notarized: true, tool: "codesign", warnings};
}
