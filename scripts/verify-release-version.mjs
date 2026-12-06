#!/usr/bin/env node
// Checks that every place stating the release version agrees, and with
// --tag vX.Y.Z that the tag names that version. The CLI, Authoring SDK and
// runtime SDK are one release: they carry the same version and pin each other
// exactly, and the native runtime (CMake) reports it too.
//
//   node scripts/verify-release-version.mjs [--tag v0.1.0 | --tag v0.1.0-rc.1]

import {readFile, stat} from "node:fs/promises";
import {join} from "node:path";
import {cliOptionalDependencies, nativePackageManifest, publicPackages, readJson, releasePackageNames, releasePlatforms,
  releaseVersion, repositoryRoot, webPlayerPackageManifest} from "./release-packages.mjs";

const problems = [];
const expect = (condition, message) => { if (!condition) problems.push(message); };
const text = (path) => readFile(join(repositoryRoot, path), "utf8");
const exists = (path) => stat(join(repositoryRoot, path)).then(() => true, () => false);

const args = process.argv.slice(2);
const tagIndex = args.indexOf("--tag");
const tag = tagIndex >= 0 ? args[tagIndex + 1] : args.find((value) => value.startsWith("--tag="))?.slice(6);

const version = await releaseVersion();
// A pre-release (0.1.0-rc.1) is a GitHub-only release candidate (RELEASING.md, Pre-releases).
expect(/^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/u.test(version),
  `release version ${version} is not MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH-PRERELEASE`);
if (tag !== undefined) expect(tag === `v${version}`, `tag ${tag} does not match the package version v${version}`);

// The npm packages of our own code declare an SPDX expression of AND-joined
// licence ids that includes MIT (the CLI also ships CC0 starter art, OFL
// fonts and the logo under their own terms); packages carrying the LGPL
// runtime libraries say "SEE LICENSE IN <file>" and ship that file.
const spdxTerm = /^(?:[A-Za-z0-9][A-Za-z0-9.+-]*|LicenseRef-[A-Za-z0-9.-]+)$/u;
function licenseProblem(name, license) {
  if (typeof license !== "string" || license.length === 0) return `${name} has no license field`;
  const terms = license.replace(/^\((.*)\)$/u, "$1").split(" AND ");
  if (!terms.every((term) => spdxTerm.test(term)))
    return `${name} license "${license}" is not an SPDX expression of AND-joined licence ids`;
  if (!terms.includes("MIT")) return `${name} license "${license}" does not include MIT`;
  if (new Set(terms).size !== terms.length) return `${name} license "${license}" repeats a licence`;
  return undefined;
}
function bundledLicenseProblem(name, manifest) {
  const file = /^SEE LICENSE IN (\S+)$/u.exec(manifest.license ?? "")?.[1];
  if (file === undefined) return `${name} license "${manifest.license}" is not "SEE LICENSE IN <file>"`;
  if (!(manifest.files ?? []).includes(file)) return `${name} says SEE LICENSE IN ${file} but does not ship ${file}`;
  return undefined;
}

for (const {name, root} of publicPackages) {
  const manifest = await readJson(join(root, "package.json"));
  expect(manifest.version === version, `${name} is ${manifest.version}, expected ${version}`);
  const problem = licenseProblem(name, manifest.license);
  expect(problem === undefined, problem);
  expect(manifest.publishConfig?.access === "public", `${name} is not publishConfig.access public`);
  for (const [dependency, range] of Object.entries(manifest.dependencies ?? {}))
    if (dependency.startsWith("@prisx/"))
      expect(range === version, `${name} depends on ${dependency}@${range}, expected exactly ${version}`);
}

const cli = await readJson(join(repositoryRoot, "packages", "cli", "package.json"));
expect(!(cli.files ?? []).includes("runtime"), "packages/cli/package.json still lists runtime in files (the native packages carry it)");
expect(cli.optionalDependencies === undefined,
  "packages/cli/package.json lists optionalDependencies; release-packages.mjs adds the native packages when it packs");
for (const [dependency, range] of Object.entries(cliOptionalDependencies(version)))
  expect(range === version && nativePackageManifest(dependency.slice("@prisx/prismatix-native-".length), version, []).version === version,
    `${dependency} is not pinned to exactly ${version}`);
expect(webPlayerPackageManifest(version, []).version === version, "the Web Player package does not carry the release version");
for (const manifest of [webPlayerPackageManifest(version, []),
  ...releasePlatforms.map((platform) => nativePackageManifest(platform.id, version, []))]) {
  const problem = bundledLicenseProblem(manifest.name, manifest);
  expect(problem === undefined, problem);
}
const names = releasePackageNames();
expect(new Set(names).size === names.length && names.length === releasePlatforms.length + 1 + publicPackages.length,
  `release package names collide: ${names.join(", ")}`);

const template = await readJson(join(repositoryRoot, "packages", "cli", "templates", "minimal", "package.json"));
for (const [dependency, range] of Object.entries(template.devDependencies ?? {}))
  if (dependency.startsWith("@prisx/"))
    expect(range === version, `starter template pins ${dependency}@${range}, expected ${version}`);
const sample = await readJson(join(repositoryRoot, "Samples", "Starter", "package.json"));
for (const [dependency, range] of Object.entries(sample.devDependencies ?? {}))
  if (dependency.startsWith("@prisx/"))
    expect(range === version, `Samples/Starter pins ${dependency}@${range}, expected ${version}`);

const vscode = await readJson(join(repositoryRoot, "packages", "vscode-pxstory", "package.json"));
expect(vscode.version === version, `vscode-pxstory is ${vscode.version}, expected ${version}`);
expect(vscode.devDependencies?.["@prisx/prismatix-authoring-sdk"] === version, "vscode-pxstory does not pin the release Authoring SDK");

const cmake = (await text("cmake/PrismatiXContractVersions.cmake")).match(/set\(PRISMATIX_ENGINE_VERSION ([^)\s]+)\)/u)?.[1];
expect(cmake === version, `CMake PRISMATIX_ENGINE_VERSION is ${cmake}, expected ${version}`);
const vcpkg = await readJson(join(repositoryRoot, "vcpkg.json"));
expect(vcpkg.version === version, `vcpkg.json is ${vcpkg.version}, expected ${version}`);
const provenance = await readJson(join(repositoryRoot, "ASSET_PROVENANCE.json"));
expect(provenance.release === version, `ASSET_PROVENANCE.json release is ${provenance.release}, expected ${version}`);

expect(await exists(join("docs", "releases", `${version}.md`)), `docs/releases/${version}.md (the release notes) is missing`);
const changelog = await text("CHANGELOG.md").catch(() => "");
// Before the release the section is "## [Unreleased]"; a tagged release names its version.
const versionSection = new RegExp(`^## \\[${version.replaceAll(".", "\\.")}\\]`, "mu").test(changelog);
expect(versionSection || (tag === undefined && /^## \[Unreleased\]/mu.test(changelog)),
  `CHANGELOG.md has no [${tag === undefined ? "Unreleased" : version}] section`);
expect((await text("docs/releases/delivery-contract.md")).includes(`exact \`${version}\``),
  `docs/releases/delivery-contract.md does not state the exact ${version} pin`);

if (problems.length > 0) {
  process.stderr.write(`Release version check failed for ${version}:\n${problems.map((problem) => `  - ${problem}`).join("\n")}\n`);
  process.exit(1);
}
process.stdout.write(`release version ${version} is consistent${tag !== undefined ? ` with tag ${tag}` : ""}\n`);
