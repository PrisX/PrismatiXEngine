#!/usr/bin/env node
// Signs an installed PrismatiXRuntime bundle for a release (RELEASING.md,
// Code signing). The release workflow runs it after stripping and before the
// clean-install journey, so the journey runs the signed binaries.
//
//   node scripts/sign-runtime.mjs --runtime <installed PrismatiXRuntime prefix> [--dry-run]
//
// Windows: every .exe and every .dll without a signature in bin/ gets a
// SHA-256 Authenticode signature with an RFC 3161 timestamp, through the
// CLI's own signing code (packages/cli/src/windows-signing.ts), then
// `signtool verify /pa`. Credentials, from the environment:
//   PX_WINDOWS_PFX_BASE64, PX_WINDOWS_PFX_PASSWORD     a code signing PFX, or
//   PX_AZURE_SIGNING_ENDPOINT, PX_AZURE_SIGNING_ACCOUNT, PX_AZURE_SIGNING_PROFILE,
//   PX_AZURE_SIGNING_DLIB (+ AZURE_TENANT_ID, AZURE_CLIENT_ID, AZURE_CLIENT_SECRET)
//                                                      Azure Trusted Signing
//
// macOS: every Mach-O file in bin/ and lib/ is signed with the Developer ID
// identity, the hardened runtime and a secure timestamp (the Player and
// Preview Host with scripts/signing/macos-runtime.entitlements, which lets
// them load an author's own native extensions), checked with codesign
// --verify --strict, then submitted to Apple's notary service with
// notarytool. Bare binaries cannot be stapled; Gatekeeper fetches their
// ticket online. Credentials:
//   PX_MACOS_P12_BASE64, PX_MACOS_P12_PASSWORD, PX_MACOS_IDENTITY
//                                       imported into a temporary keychain
//   PX_NOTARY_KEY_P8_BASE64, PX_NOTARY_KEY_ID, PX_NOTARY_ISSUER_ID
//                                       an App Store Connect API key
//
// Linux binaries are not code-signed; SHA256SUMS and npm provenance cover
// them. Without credentials it prints a GitHub Actions notice and leaves the
// bundle unsigned (exit 0): forks and dry runs still build.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {chmod, mkdtemp, open, readdir, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const repository = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const argument = (name) => {
  const index = process.argv.indexOf(`--${name}`);
  return index > 0 ? process.argv[index + 1] : undefined;
};
const dryRun = process.argv.includes("--dry-run");
const value = (name) => process.env[name] === undefined || process.env[name] === "" ? undefined : process.env[name];
const notice = (title, message) => process.stdout.write(
  process.env.GITHUB_ACTIONS === "true" ? `::notice title=${title}::${message}\n` : `${title}: ${message}\n`);

/** What would be signed and how, without secrets (exported for tests). */
export function signingMode(environment = process.env, platform = process.platform) {
  const get = (name) => environment[name] === undefined || environment[name] === "" ? undefined : environment[name];
  if (platform === "win32") {
    if (get("PX_WINDOWS_PFX_BASE64") !== undefined) return "windows-pfx";
    if (get("PX_AZURE_SIGNING_ENDPOINT") !== undefined) return "windows-azure";
    return undefined;
  }
  if (platform === "darwin") return get("PX_MACOS_P12_BASE64") !== undefined && get("PX_MACOS_IDENTITY") !== undefined
    ? "macos-developer-id" : undefined;
  return undefined;
}

function run(command, args, options = {}) {
  const result = spawnSync(command, args, {encoding: "utf8", ...options});
  if (result.status !== 0)
    throw new Error(`${command} ${args.filter((arg) => !options.secret?.includes(arg)).join(" ")} failed ` +
      `(${result.status ?? result.error}):\n${result.stdout}\n${result.stderr}`);
  return result.stdout;
}

async function files(directory) {
  return (await readdir(directory, {withFileTypes: true}).catch(() => []))
    .filter((entry) => entry.isFile()).map((entry) => join(directory, entry.name)).sort();
}

async function isMachO(path) {
  const handle = await open(path, "r");
  try {
    const head = Buffer.alloc(4);
    await handle.read(head, 0, 4, 0);
    return [0xfeedfacf, 0xcffaedfe, 0xcafebabe, 0xbebafeca].includes(head.readUInt32BE(0));
  } finally { await handle.close(); }
}

async function signWindows(runtime, mode) {
  const signing = await import(pathToFileURL(join(repository, "packages", "cli", "dist", "src", "windows-signing.js")).href);
  const environment = mode === "windows-pfx"
    ? {...process.env, PRISMATIX_WINDOWS_PFX_BASE64: value("PX_WINDOWS_PFX_BASE64"),
      PRISMATIX_WINDOWS_PFX_PASSWORD: value("PX_WINDOWS_PFX_PASSWORD") ?? ""}
    : {...process.env, PRISMATIX_AZURE_SIGNING_DLIB: value("PX_AZURE_SIGNING_DLIB")};
  const settings = mode === "windows-pfx" ? {description: "PrismatiX"} : {tool: "azure-trusted-signing", description: "PrismatiX",
    azure: {endpoint: value("PX_AZURE_SIGNING_ENDPOINT"), account: value("PX_AZURE_SIGNING_ACCOUNT"),
      certificateProfile: value("PX_AZURE_SIGNING_PROFILE")}};
  const {sign, skipped} = await signing.windowsFilesToSign(join(runtime, "bin"));
  process.stdout.write(`Signing ${sign.length} file(s); ${skipped.length} already signed\n`);
  if (dryRun) { for (const file of sign) process.stdout.write(`  would sign ${file}\n`); return; }
  const plan = await signing.resolveWindowsSigning(settings, {environment, platform: "win32"});
  try {
    await signing.signWindowsFiles(plan, sign, async (command, args) => {
      const result = spawnSync(command, [...args], {encoding: "utf8"});
      return {code: result.status ?? 1, stdout: result.stdout, stderr: result.stderr};
    }, (message) => process.stdout.write(`${message}\n`));
    for (const file of sign) run(plan.executable, ["verify", "/pa", "/q", file]);
  } finally {
    await plan.dispose();
  }
  notice("Signed runtime", `Authenticode-signed ${sign.length} file(s) in ${join(runtime, "bin")}`);
}

async function signMacOS(runtime) {
  const identity = value("PX_MACOS_IDENTITY");
  const entitlements = join(repository, "scripts", "signing", "macos-runtime.entitlements");
  const targets = [];
  for (const directory of [join(runtime, "bin"), join(runtime, "lib")])
    for (const file of await files(directory)) if (await isMachO(file)) targets.push(file);
  // Libraries before the executables that load them.
  const bin = join(runtime, "bin");
  targets.sort((a, b) => Number(a.startsWith(bin)) - Number(b.startsWith(bin)));
  process.stdout.write(`Signing ${targets.length} Mach-O file(s) as ${identity}\n`);
  if (dryRun) { for (const file of targets) process.stdout.write(`  would sign ${file}\n`); return; }
  const scratch = await mkdtemp(join(tmpdir(), "prismatix-sign-runtime-"));
  const keychain = join(scratch, "signing.keychain-db");
  const keychainPassword = `px-${process.pid}-${Date.now()}`;
  const previous = run("security", ["list-keychains", "-d", "user"]).split(/\r?\n/u).map((line) => line.trim().replace(/^"|"$/gu, ""))
    .filter(Boolean);
  try {
    const p12 = join(scratch, "identity.p12");
    await writeFile(p12, Buffer.from(value("PX_MACOS_P12_BASE64"), "base64"), {mode: 0o600});
    run("security", ["create-keychain", "-p", keychainPassword, keychain], {secret: [keychainPassword]});
    run("security", ["set-keychain-settings", "-lut", "3600", keychain]);
    run("security", ["unlock-keychain", "-p", keychainPassword, keychain], {secret: [keychainPassword]});
    run("security", ["import", p12, "-k", keychain, "-P", value("PX_MACOS_P12_PASSWORD") ?? "", "-T", "/usr/bin/codesign"],
      {secret: [value("PX_MACOS_P12_PASSWORD") ?? ""]});
    run("security", ["set-key-partition-list", "-S", "apple-tool:,apple:", "-s", "-k", keychainPassword, keychain],
      {secret: [keychainPassword]});
    run("security", ["list-keychains", "-d", "user", "-s", keychain, ...previous]);
    for (const file of targets) {
      const loadsExtensions = /PrismatiX(Player|PlayerQA|PreviewHost)$/u.test(file);
      run("codesign", ["--force", "--timestamp", "--options", "runtime", "--keychain", keychain,
        ...(loadsExtensions ? ["--entitlements", entitlements] : []), "--sign", identity, file]);
      run("codesign", ["--verify", "--strict", "--verbose=2", file]);
    }
    const key = value("PX_NOTARY_KEY_P8_BASE64");
    if (key === undefined) {
      notice("Runtime signed, not notarized", "Set PX_NOTARY_KEY_P8_BASE64, PX_NOTARY_KEY_ID and PX_NOTARY_ISSUER_ID to notarize");
      return;
    }
    const p8 = join(scratch, "AuthKey.p8");
    await writeFile(p8, Buffer.from(key, "base64"), {mode: 0o600});
    await chmod(p8, 0o600);
    const archive = join(scratch, "runtime.zip");
    run("ditto", ["-c", "-k", "--keepParent", join(runtime, "bin"), archive]);
    const submitted = run("xcrun", ["notarytool", "submit", archive, "--key", p8, "--key-id", value("PX_NOTARY_KEY_ID"),
      "--issuer", value("PX_NOTARY_ISSUER_ID"), "--wait", "--output-format", "json"]);
    const verdict = JSON.parse(submitted.trim().split(/\r?\n/u).reverse().find((line) => line.startsWith("{")) ?? "{}");
    assert.equal(verdict.status, "Accepted", `Apple's notary service answered ${verdict.status}: ${submitted}`);
    notice("Signed runtime", `Developer ID signed and notarized ${targets.length} file(s)`);
  } finally {
    spawnSync("security", ["list-keychains", "-d", "user", "-s", ...previous]);
    spawnSync("security", ["delete-keychain", keychain]);
    await rm(scratch, {recursive: true, force: true});
  }
}

if (process.argv[1] !== undefined && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const runtime = argument("runtime");
  if (runtime === undefined) {
    process.stderr.write("usage: node scripts/sign-runtime.mjs --runtime <installed prefix> [--dry-run]\n");
    process.exit(2);
  }
  const mode = signingMode();
  if (mode === undefined) {
    notice("Unsigned runtime", process.platform === "linux"
      ? "Linux binaries are not code-signed; SHA256SUMS and npm provenance identify them"
      : `No signing secrets for ${process.platform}; this runtime is unsigned (see RELEASING.md, Code signing)`);
  } else if (mode === "macos-developer-id") {
    await signMacOS(resolve(runtime));
  } else {
    await signWindows(resolve(runtime), mode);
  }
}
