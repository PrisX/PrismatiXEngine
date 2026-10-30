// Code signing for game makers (distribution.signing): Windows Authenticode
// with signtool, osslsigncode or Azure Trusted Signing, macOS Developer ID
// with codesign and notarytool on a Mac, the setup checks `pack` runs before
// building, and `doctor`. On Windows one test signs a real executable with a
// throwaway certificate made by openssl and checks the signature.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {createHash, X509Certificate} from "node:crypto";
import {chmod, copyFile, mkdir, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";

import {dxcCheck, signingChecks} from "../src/commands/doctor.js";
import {codesignCommands, notarytoolCredentials, notarytoolVerdict, signMacAppWithIdentity} from "../src/macos-signing.js";
import {PackagerFailure} from "../src/project/native.js";
import {signingSetup} from "../src/project/pack.js";
import {
  authenticodeDigest, certificateDer, findSigntool, inspectAuthenticode, newestSdkVersions, osslsigncodeArguments,
  peSigned, resolveWindowsSigning, signtoolArguments, signWindowsFiles, windowsFilesToSign, WindowsSigningError,
  windowsSigningRequested,
} from "../src/windows-signing.js";

async function write(path: string, value: string | Buffer): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

/** The headers of a PE32+ image (no sections), optionally with a certificate table appended. */
function peImage(certificate?: Buffer, body = Buffer.from("game code")): Buffer {
  const headers = Buffer.alloc(0x40 + 4 + 20 + 240);
  headers.write("MZ", 0, "latin1");
  headers.writeUInt32LE(0x40, 0x3c);
  headers.write("PE\0\0", 0x40, "latin1");
  headers.writeUInt16LE(0x8664, 0x44);
  headers.writeUInt16LE(240, 0x44 + 16);
  const optional = 0x40 + 24;
  headers.writeUInt16LE(0x20b, optional);
  headers.writeUInt32LE(0x12345678, optional + 64);
  const image = Buffer.concat([headers, body]);
  if (certificate === undefined) return image;
  const signed = Buffer.concat([image, certificate]);
  signed.writeUInt32LE(image.length, optional + 112 + 32);
  signed.writeUInt32LE(certificate.length, optional + 112 + 36);
  return signed;
}

async function fakeTool(root: string, name: string): Promise<string> {
  const path = join(root, process.platform === "win32" ? `${name}.exe` : name);
  await write(path, "");
  await chmod(path, 0o755);
  return path;
}

test("Windows signing is requested by distribution.signing.windows or a certificate in the environment", () => {
  assert.equal(windowsSigningRequested(undefined, {}), false);
  assert.equal(windowsSigningRequested({}, {}), true);
  assert.equal(windowsSigningRequested(undefined, {PRISMATIX_WINDOWS_PFX: "c.pfx"}), true);
  assert.equal(windowsSigningRequested(undefined, {PRISMATIX_WINDOWS_PFX_BASE64: "AAAA"}), true);
  assert.equal(windowsSigningRequested(undefined, {PRISMATIX_WINDOWS_PFX: ""}), false);
});

test("Windows signing plans: PFX, certificate store, base64 PFX and Azure Trusted Signing", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-authenticode-plan-"));
  const pfx = join(root, "cert.pfx");
  await write(pfx, Buffer.alloc(128, 1));
  const signtool = await fakeTool(root, "signtool");
  const osslsigncode = await fakeTool(root, "osslsigncode");
  const tools = {findSigntool: async () => signtool, findOsslsigncode: async () => osslsigncode};

  const windows = await resolveWindowsSigning({description: "Hikari"}, {...tools, platform: "win32",
    environment: {PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "hunter2"}});
  assert.equal(windows.tool, "signtool");
  assert.deepEqual(signtoolArguments(windows, ["Game.exe", "Engine/SDL3.dll"]), ["sign", "/fd", "SHA256",
    "/f", pfx, "/p", "hunter2", "/tr", "http://timestamp.digicert.com", "/td", "SHA256", "/d", "Hikari",
    "Game.exe", "Engine/SDL3.dll"]);
  await windows.dispose();

  // Off Windows the default tool is osslsigncode, reading the password from a file.
  const linux = await resolveWindowsSigning({timestampUrl: "http://ts.example", descriptionUrl: "https://hikari.example"},
    {...tools, platform: "linux", description: "Fallback name",
      environment: {PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "hunter2"}});
  assert.equal(linux.tool, "osslsigncode");
  assert.deepEqual(osslsigncodeArguments(linux, "Game.exe", "Game.exe.signed", "/tmp/pass"), ["sign", "-pkcs12", pfx,
    "-readpass", "/tmp/pass", "-h", "sha256", "-ts", "http://ts.example", "-n", "Fallback name",
    "-i", "https://hikari.example", "-in", "Game.exe", "-out", "Game.exe.signed"]);
  await linux.dispose();

  const store = await resolveWindowsSigning({certificateSha1: "ab".repeat(20), timestampUrl: "none"},
    {...tools, platform: "win32", environment: {}});
  assert.deepEqual(signtoolArguments(store, ["Game.exe"]), ["sign", "/fd", "SHA256", "/sha1", "AB".repeat(20), "Game.exe"]);

  const encoded = await resolveWindowsSigning(undefined, {...tools, platform: "linux",
    environment: {PRISMATIX_WINDOWS_PFX_BASE64: Buffer.alloc(200, 7).toString("base64")}});
  assert.equal(encoded.credential.kind, "pfx");
  const decoded = encoded.credential.kind === "pfx" ? encoded.credential.file : "";
  assert.deepEqual(await readFile(decoded), Buffer.alloc(200, 7));
  await encoded.dispose();
  await assert.rejects(readFile(decoded), {code: "ENOENT"}, "dispose removes the decoded certificate");

  const dlib = join(root, "Azure.CodeSigning.Dlib.dll");
  await write(dlib, "");
  const azure = await resolveWindowsSigning({tool: "azure-trusted-signing", azure: {endpoint: "https://weu.codesigning.azure.net",
    account: "hikari", certificateProfile: "public"}}, {...tools, platform: "win32",
    environment: {PRISMATIX_AZURE_SIGNING_DLIB: dlib}});
  const args = signtoolArguments(azure, ["Game.exe"]);
  assert.deepEqual(args.slice(0, 5), ["sign", "/fd", "SHA256", "/dlib", dlib]);
  assert.deepEqual(args.slice(7, 11), ["/tr", "http://timestamp.acs.microsoft.com", "/td", "SHA256"]);
  const metadata = azure.credential.kind === "azure" ? azure.credential.metadata : "";
  assert.deepEqual(JSON.parse(await readFile(metadata, "utf8")), {Endpoint: "https://weu.codesigning.azure.net",
    CodeSigningAccountName: "hikari", CertificateProfileName: "public"});
  await azure.dispose();

  // A Windows computer without the SDK falls back to osslsigncode.
  const fallback = await resolveWindowsSigning(undefined, {findSigntool: async () => undefined,
    findOsslsigncode: async () => osslsigncode, platform: "win32", environment: {PRISMATIX_WINDOWS_PFX: pfx}});
  assert.equal(fallback.tool, "osslsigncode");
});

test("Windows signing explains what is missing", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-authenticode-missing-"));
  const pfx = join(root, "cert.pfx");
  await write(pfx, Buffer.alloc(128));
  const none = {findSigntool: async () => undefined, findOsslsigncode: async () => undefined};
  const reject = (promise: Promise<unknown>, pattern: RegExp) => assert.rejects(promise,
    (error: unknown) => error instanceof WindowsSigningError && pattern.test(`${error.message} ${error.hint ?? ""}`));
  await reject(resolveWindowsSigning({}, {...none, platform: "win32", environment: {}}),
    /no certificate is: set PRISMATIX_WINDOWS_PFX.*--no-sign/su);
  await reject(resolveWindowsSigning({}, {...none, platform: "linux", environment: {PRISMATIX_WINDOWS_PFX: pfx}}),
    /osslsigncode was not found.*apt install osslsigncode/su);
  await reject(resolveWindowsSigning({}, {...none, platform: "win32", environment: {PRISMATIX_WINDOWS_PFX: pfx}}),
    /signtool was not found.*Windows SDK/su);
  await reject(resolveWindowsSigning({tool: "signtool"}, {...none, platform: "darwin", environment: {PRISMATIX_WINDOWS_PFX: pfx}}),
    /signtool runs only on Windows/u);
  await reject(resolveWindowsSigning({}, {...none, platform: "win32", environment: {PRISMATIX_WINDOWS_PFX: join(root, "missing.pfx")}}),
    /missing\.pfx, which is not a file/u);
  await reject(resolveWindowsSigning({certificateSha1: "a".repeat(40)}, {...none, findOsslsigncode: async () => "x",
    platform: "linux", environment: {}}), /only signtool reads/u);
  await reject(resolveWindowsSigning({tool: "azure-trusted-signing", azure: {endpoint: "https://x", account: "a", certificateProfile: "b"}},
    {...none, platform: "linux", environment: {}}), /run on Windows/u);
  await reject(resolveWindowsSigning({tool: "azure-trusted-signing", azure: {endpoint: "https://x", account: "a", certificateProfile: "b"}},
    {findSigntool: async () => "signtool.exe", platform: "win32", environment: {}}), /PRISMATIX_AZURE_SIGNING_DLIB/u);
  await reject(findSigntool({PRISMATIX_SIGNTOOL: join(root, "nope.exe")}, "win32"), /not an executable file/u);
  assert.deepEqual(newestSdkVersions(["10.0.17134.0", "arm64", "10.0.26100.0", "10.0.9200.0"]),
    ["10.0.26100.0", "10.0.17134.0", "10.0.9200.0"]);
});

test("Windows signing runs the tool and never shows the password", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-authenticode-run-"));
  const pfx = join(root, "cert.pfx");
  await write(pfx, Buffer.alloc(128));
  const files = [join(root, "Game.exe"), join(root, "Engine", "SDL3.dll")];
  for (const file of files) await write(file, peImage());
  const calls: string[][] = [];
  const passwords: string[] = [];
  const run = async (command: string, args: readonly string[]) => {
    calls.push([command, ...args]);
    const passFile = args.indexOf("-readpass");
    if (passFile >= 0) passwords.push(await readFile(args[passFile + 1]!, "utf8"));
    const output = args.indexOf("-out");
    if (output >= 0) await writeFile(args[output + 1]!, peImage(Buffer.alloc(16, 9)));
    return {code: 0, stdout: "", stderr: ""};
  };
  const plan = await resolveWindowsSigning({timestampUrl: "none"}, {findOsslsigncode: async () => "osslsigncode",
    platform: "linux", environment: {PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "hunter2"}});
  await signWindowsFiles(plan, files, run);
  assert.equal(calls.length, 2);
  assert.ok(calls.every((call) => !call.includes("hunter2")), "osslsigncode reads the password from a file");
  assert.deepEqual(passwords, ["hunter2", "hunter2"]);
  for (const file of files) assert.equal(peSigned(await readFile(file)), true, `${file} was replaced by the signed copy`);

  const failing = async () => ({code: 1, stdout: "", stderr: "bad password"});
  const signtool = await resolveWindowsSigning({}, {findSigntool: async () => "signtool.exe", platform: "win32",
    environment: {PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "hunter2"}});
  await assert.rejects(signWindowsFiles(signtool, files, failing), (error: unknown) =>
    error instanceof WindowsSigningError && /signtool failed \(1\): bad password/u.test(error.message) &&
    error.hint !== undefined && error.hint.includes("/p ********") && !error.hint.includes("hunter2"));
});

test("a Windows distribution signs its executables and unsigned libraries, never native extensions", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-authenticode-files-"));
  await write(join(root, "Hikari.exe"), peImage(Buffer.alloc(8, 1)));
  await write(join(root, "Engine", "SDL3.dll"), peImage());
  await write(join(root, "Engine", "avcodec-62.dll"), peImage(Buffer.alloc(8, 2)));
  await write(join(root, "Engine", "Plugins", "dice", "dice.dll"), peImage());
  await write(join(root, "Engine", "notes.dll"), "not a PE file");
  await write(join(root, "Engine", "Content.pdx"), "data");
  const {sign, skipped} = await windowsFilesToSign(root);
  assert.deepEqual(sign, [join(root, "Engine", "SDL3.dll"), join(root, "Hikari.exe")]);
  assert.deepEqual(skipped, [join(root, "Engine", "avcodec-62.dll")]);
});

test("Authenticode digests leave out the checksum, the certificate entry and the certificate table", () => {
  const unsigned = peImage();
  const digest = authenticodeDigest(unsigned)!;
  const changedChecksum = Buffer.from(unsigned);
  changedChecksum.writeUInt32LE(1, 0x40 + 24 + 64);
  assert.deepEqual(authenticodeDigest(changedChecksum), digest);
  const table = Buffer.concat([Buffer.alloc(8), digest, Buffer.from("certificate bytes")]);
  const signed = peImage(table);
  assert.deepEqual(authenticodeDigest(signed), digest, "appending the table does not change the digest");
  assert.deepEqual(inspectAuthenticode(signed, Buffer.from("certificate bytes")),
    {signed: true, digestMatches: true, certificateMatches: true});
  const tampered = peImage(table, Buffer.from("game c0de"));
  assert.equal(inspectAuthenticode(tampered).digestMatches, false);
  assert.deepEqual(inspectAuthenticode(unsigned), {signed: false, digestMatches: false});
  assert.equal(peSigned(Buffer.from("plain text, not a PE image, long enough to read the header fields")), undefined);
});

test("macOS Developer ID signing with codesign signs libraries first, then notarizes and staples", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-codesign-"));
  const app = join(root, "Hikari.app");
  await write(join(app, "Contents", "Frameworks", "libSDL3.dylib"), "");
  await write(join(app, "Contents", "Frameworks", "libavcodec.dylib"), "");
  await write(join(app, "Contents", "MacOS", "Hikari"), "");
  const identity = "Developer ID Application: Hikari Works (ABCDE12345)";
  assert.deepEqual(codesignCommands("A.app", ["A.app/Contents/Frameworks/x.dylib"], identity, "game.entitlements"), [
    ["codesign", "--force", "--timestamp", "--options", "runtime", "--sign", identity, "A.app/Contents/Frameworks/x.dylib"],
    ["codesign", "--force", "--timestamp", "--options", "runtime", "--sign", identity, "--entitlements", "game.entitlements", "A.app"],
    ["codesign", "--verify", "--strict", "--verbose=2", "A.app"]]);

  const calls: string[][] = [];
  let status = "Accepted";
  const run = async (command: string, args: readonly string[]) => {
    calls.push([command, ...args]);
    if (args[0] === "notarytool" && args[1] === "submit")
      return {code: status === "Accepted" ? 0 : 1, stdout: `Conducting pre-submission checks...\n{"id":"1234","status":"${status}"}\n`, stderr: ""};
    if (args[0] === "notarytool" && args[1] === "log") return {code: 0, stdout: "{\"issues\":[\"unsigned binary\"]}", stderr: ""};
    return {code: 0, stdout: "", stderr: ""};
  };
  const unnotarized = await signMacAppWithIdentity(app, run, {identity, environment: {}, label: "dist/Hikari.app"});
  assert.deepEqual([unnotarized.signature, unnotarized.notarized, unnotarized.tool], ["developer-id", false, "codesign"]);
  assert.match(unnotarized.warnings.join("\n"), /signed but not notarized.*PRISMATIX_NOTARY_KEYCHAIN_PROFILE/su);
  assert.deepEqual(calls.map((call) => call.at(-1)), [join(app, "Contents", "Frameworks", "libSDL3.dylib"),
    join(app, "Contents", "Frameworks", "libavcodec.dylib"), app, app]);

  calls.length = 0;
  const notarized = await signMacAppWithIdentity(app, run, {identity, environment: {PRISMATIX_NOTARY_KEYCHAIN_PROFILE: "hikari"}});
  assert.equal(notarized.notarized, true);
  assert.deepEqual(calls.slice(4).map((call) => call.slice(0, 3)), [["ditto", "-c", "-k"],
    ["xcrun", "notarytool", "submit"], ["xcrun", "stapler", "staple"]]);
  assert.ok(calls[5]!.includes("--keychain-profile") && calls[5]!.includes("hikari"));

  status = "Invalid";
  await assert.rejects(signMacAppWithIdentity(app, run, {identity, environment: {PRISMATIX_NOTARY_KEYCHAIN_PROFILE: "hikari"}}),
    /did not notarize .*Invalid.*unsigned binary/su);
  calls.length = 0;
  const skipped = await signMacAppWithIdentity(app, run, {identity, notarize: false,
    environment: {PRISMATIX_NOTARY_KEYCHAIN_PROFILE: "hikari"}});
  assert.equal(skipped.notarized, false);
  assert.ok(!calls.some((call) => call[0] === "xcrun"), "notarize: false never contacts Apple");

  await write(join(app, "Contents", "Resources", "Plugins", "dice", "dice.dylib"), "");
  const plugins = await signMacAppWithIdentity(app, run, {identity, notarize: false});
  assert.match(plugins.warnings.join("\n"), /native extensions.*disable-library-validation/su);
});

test("notarytool credentials come from a keychain profile or a complete API key", () => {
  assert.equal(notarytoolCredentials({}), undefined);
  assert.deepEqual(notarytoolCredentials({PRISMATIX_NOTARY_KEYCHAIN_PROFILE: "p"}), ["--keychain-profile", "p"]);
  assert.deepEqual(notarytoolCredentials({PRISMATIX_NOTARY_API_KEY: "AuthKey_X.p8", PRISMATIX_NOTARY_API_KEY_ID: "X",
    PRISMATIX_NOTARY_API_ISSUER: "uuid"}), ["--key", "AuthKey_X.p8", "--key-id", "X", "--issuer", "uuid"]);
  assert.throws(() => notarytoolCredentials({PRISMATIX_NOTARY_API_KEY: "AuthKey_X.p8"}), /together/u);
  assert.deepEqual(notarytoolVerdict("progress\n{\"id\":\"a\",\"status\":\"Accepted\"}"), {id: "a", status: "Accepted"});
  assert.deepEqual(notarytoolVerdict("not json"), {});
});

test("pack checks the signing setup before building, and only for shipped builds", async () => {
  const options = (flags: string[] = []) => ({values: new Map<string, string>(), flags: new Set(flags), positional: []});
  const branding = {signing: {windows: {timestampUrl: "none"}}, projectRoot: tmpdir()};
  const saved = {...process.env};
  try {
    delete process.env.PRISMATIX_WINDOWS_PFX;
    delete process.env.PRISMATIX_WINDOWS_PFX_BASE64;
    delete process.env.PRISMATIX_WINDOWS_CERT_SHA1;
    await assert.rejects(signingSetup(options(), branding, "win32"), (error: unknown) =>
      error instanceof PackagerFailure && error.diagnostics[0]!.code === "PXCLI1290" &&
      /Cannot sign the Windows build: .*PRISMATIX_WINDOWS_PFX/su.test(error.diagnostics[0]!.message));
    for (const skipped of [signingSetup(options(["no-sign"]), branding, "win32"),
      signingSetup(options(["check"]), branding, "win32"),
      signingSetup(options(), branding, "win32", {development: true}),
      signingSetup(options(), branding, "win32", {intermediate: true}),
      signingSetup(options(), branding, "linux")])
      assert.deepEqual(await skipped, {});
    const mac = {signing: {macos: {identity: "Developer ID Application: Hikari Works (ABCDE12345)"}}, projectRoot: tmpdir()};
    delete process.env.PRISMATIX_MACOS_P12;
    delete process.env.PRISMATIX_MACOS_IDENTITY;
    if (process.platform === "darwin") {
      assert.deepEqual(await signingSetup(options(), mac, "darwin"), {macIdentity: mac.signing.macos.identity});
    } else {
      await assert.rejects(signingSetup(options(), mac, "darwin"), (error: unknown) =>
        error instanceof PackagerFailure && error.diagnostics[0]!.code === "PXCLI1291" &&
        /only a Mac has/u.test(error.diagnostics[0]!.message) && /PRISMATIX_MACOS_P12/u.test(error.diagnostics[0]!.hint ?? ""));
    }
    process.env.PRISMATIX_MACOS_P12 = "id.p12";
    assert.deepEqual(await signingSetup(options(), mac, "darwin"), {}, "rcodesign signs with PRISMATIX_MACOS_P12 on any host");
  } finally {
    for (const key of Object.keys(process.env)) if (!(key in saved)) delete process.env[key];
    Object.assign(process.env, saved);
  }
});

test("doctor checks the signing tools and secrets a pack would use", async () => {
  assert.deepEqual(await signingChecks(undefined, {}), [], "nothing configured, nothing checked");
  const project = {distribution: {signing: {windows: {tool: "osslsigncode"}, macos: {identity: "Developer ID Application: X (ABCDE12345)"},
    ios: {}}}};
  const checks = await signingChecks(project, {PATH: ""}, "linux");
  const byId = Object.fromEntries(checks.map((item) => [item.id, item]));
  assert.equal(byId["signing.windows"]!.status, "fail");
  assert.match(byId["signing.windows"]!.summary, /osslsigncode not found.*no certificate/su);
  assert.equal(byId["signing.macos"]!.status, "warn");
  assert.match(byId["signing.macos"]!.summary, /needs a Mac/u);
  assert.equal(byId["signing.ios"]!.status, "warn");
  const root = await mkdtemp(join(tmpdir(), "prismatix-doctor-signing-"));
  const tool = await fakeTool(root, "osslsigncode");
  const pfx = join(root, "c.pfx");
  await write(pfx, Buffer.alloc(64));
  const ready = await signingChecks({distribution: {signing: {windows: {}}}},
    {PRISMATIX_OSSLSIGNCODE: tool, PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "x"}, "linux");
  assert.deepEqual(ready.map((item) => [item.id, item.status]), [["signing.windows", "ok"]]);
});

test("doctor looks for dxc only where the Packager has none linked and the project has effects", async () => {
  const project = {effects: [{id: "glow", source: "Effects/glow.pxeffect"}]};
  assert.equal(await dxcCheck(project, {}, "win32-x64"), undefined);
  assert.equal(await dxcCheck({}, {}, "darwin-arm64"), undefined);
  assert.equal((await dxcCheck(project, {PATH: ""}, "darwin-arm64"))?.status, "warn");
  const root = await mkdtemp(join(tmpdir(), "prismatix-doctor-dxc-"));
  await write(join(root, "dxc"), "");
  assert.equal((await dxcCheck(project, {PRISMATIX_DXC: join(root, "dxc")}, "linux-arm64"))?.status, "ok");
});

/** openssl on PATH (Git for Windows and most CI images have it), or undefined. */
function openssl(): string | undefined {
  for (const candidate of ["openssl", "C:\\Program Files\\Git\\usr\\bin\\openssl.exe", "C:\\Program Files\\Git\\mingw64\\bin\\openssl.exe"]) {
    const result = spawnSync(candidate, ["version"], {encoding: "utf8"});
    if (result.status === 0) return candidate;
  }
  return undefined;
}

test("signtool signs a real executable with a throwaway certificate (Windows)", async (t) => {
  if (process.platform !== "win32") { t.skip("signtool runs only on Windows; CI's Windows job runs this test"); return; }
  const signtool = await findSigntool();
  if (signtool === undefined) { t.skip("the Windows SDK's signtool is not installed"); return; }
  const tool = openssl();
  if (tool === undefined) { t.skip("openssl is not installed to make a throwaway certificate"); return; }
  const root = await mkdtemp(join(tmpdir(), "prismatix-authenticode-real-"));
  try {
    const key = join(root, "key.pem");
    const certificate = join(root, "cert.pem");
    const pfx = join(root, "test.pfx");
    const made = spawnSync(tool, ["req", "-x509", "-newkey", "rsa:2048", "-keyout", key, "-out", certificate, "-days", "2",
      "-nodes", "-subj", "/CN=PrismatiX Signing Test", "-addext", "extendedKeyUsage=codeSigning",
      "-addext", "keyUsage=critical,digitalSignature"], {encoding: "utf8"});
    assert.equal(made.status, 0, made.stderr);
    // 3DES and SHA-1 keep the PFX readable by every Windows version's signtool.
    const exported = spawnSync(tool, ["pkcs12", "-export", "-out", pfx, "-inkey", key, "-in", certificate,
      "-passout", "pass:prismatix-test", "-keypbe", "PBE-SHA1-3DES", "-certpbe", "PBE-SHA1-3DES", "-macalg", "sha1"],
    {encoding: "utf8"});
    assert.equal(exported.status, 0, exported.stderr);
    const executable = join(root, "Game.exe");
    await copyFile(join(process.env.SystemRoot ?? "C:\\Windows", "System32", "whoami.exe"), executable);
    // System files are catalog-signed, and Windows reports the catalog's
    // signature for any file with the same Authenticode hash: change a byte
    // of the DOS stub's message so only the embedded signature applies.
    const original = await readFile(executable);
    const stub = original.indexOf("DOS mode");
    assert.ok(stub > 0 && stub < 0x100, "whoami.exe has the usual DOS stub");
    original[stub] = 0x64;
    await writeFile(executable, original);

    const plan = await resolveWindowsSigning({timestampUrl: "none", description: "PrismatiX signing test"}, {
      environment: {PRISMATIX_WINDOWS_PFX: pfx, PRISMATIX_WINDOWS_PFX_PASSWORD: "prismatix-test", PRISMATIX_SIGNTOOL: signtool}});
    const run = async (command: string, args: readonly string[]) => {
      const result = spawnSync(command, [...args], {encoding: "utf8"});
      return {code: result.status ?? 1, stdout: result.stdout, stderr: result.stderr};
    };
    await signWindowsFiles(plan, [executable], run);
    await plan.dispose();

    const der = certificateDer(await readFile(certificate));
    assert.deepEqual(inspectAuthenticode(await readFile(executable), der),
      {signed: true, digestMatches: true, certificateMatches: true});
    // Windows' own check: the hash matches; only the throwaway root is untrusted.
    const thumbprint = new X509Certificate(await readFile(certificate)).fingerprint.replaceAll(":", "");
    // PowerShell can print nothing when a busy machine (the full parallel
    // suite) starves its start-up; ask again before concluding anything.
    // Run from PowerShell 7, Windows PowerShell inherits its module path and
    // cannot load its own Security module; let it find its own.
    const env = Object.fromEntries(Object.entries(process.env).filter(([name]) => name.toLowerCase() !== "psmodulepath"));
    const query = (path: string) => {
      let last = "";
      for (let attempt = 0; attempt < 4; attempt++) {
        const result = spawnSync("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command",
          `$s = Get-AuthenticodeSignature -LiteralPath '${path.replaceAll("'", "''")}'; "$($s.Status)|$($s.SignerCertificate.Thumbprint)"`],
        {encoding: "utf8", timeout: 60_000, env});
        last = `${result.stdout ?? ""}`.trim();
        if (/^[A-Za-z]+\|/u.test(last)) return last;
        last = `${last} ${result.stderr ?? ""} ${result.error ?? ""}`.trim();
      }
      throw new Error(`Get-AuthenticodeSignature gave no answer: ${last}`);
    };
    const [status, signer] = query(executable).split("|");
    assert.ok(!["NotSigned", "HashMismatch", "Incompatible"].includes(status!), `Get-AuthenticodeSignature: ${status}`);
    assert.equal(signer, thumbprint);

    const bytes = await readFile(executable);
    bytes[0x400] = bytes[0x400]! ^ 0xff;
    await writeFile(executable, bytes);
    assert.equal(inspectAuthenticode(bytes, der).digestMatches, false);
    assert.equal(query(executable).split("|")[0], "HashMismatch");
    assert.equal(createHash("sha256").update(der).digest().length, 32);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
