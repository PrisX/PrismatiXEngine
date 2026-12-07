// `prismatix add character | scene | fonts | platform | web-player`.
import {readFile} from "node:fs/promises";
import {join} from "node:path";
import {diagnostic, printDiagnostics, progress, progressDue} from "../cli/diagnostics.js";
import {machineOutput, writeStderr, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {cliVersion} from "../interactive.js";
import {ensureLocaleFonts} from "../locale-fonts.js";
import {
  addPlatformRuntime, hostPlatform, nativePackageNameOf, parsePlatformList, platformLabels, platformRuntimeStatus,
} from "../platform-runtime.js";
import {discoverRuntimeTool} from "../runtime-discovery.js";
import {addCharacter, addScene} from "../scaffold.js";
import type {PackageSourceEvent} from "../package-sources.js";
import {addProjectDependency, packageManagerHazards} from "../starter.js";
import {locateWebPlayer, webPlayerInstall, WebPlayerMissing, webPlayerPackageName, webPlayerSource} from "../web-export.js";

const sourceLabels: Readonly<Record<PackageSourceEvent["source"], string>> = {
  local: "the tarball", registry: "the npm registry", release: "the GitHub Release",
};
const mebibytes = (bytes: number): string => `${(bytes / 1024 ** 2).toFixed(1)} MiB`;

/**
 * The structured --json records of `add web-player` and `add platform`
 * (docs/cli.md, Progress records): `add-source` once a source is chosen, with
 * the tarball's size in `totalBytes` when it is known, then `add-download`
 * with `current`/`total` in bytes while the CLI downloads the tarball itself
 * (the GitHub Release, and the npm registry for `add platform`). The
 * readable output does not change: these records go out with --json only.
 */
export function packageSourceReporter(code: string, packageName: string, extra: Readonly<Record<string, unknown>> = {}):
  (event: PackageSourceEvent) => void {
  return (event) => {
    if (!machineOutput()) return;
    const common = {event: "progress", severity: "information", code, ...extra, package: packageName, version: cliVersion,
      source: event.source, location: event.location};
    if (event.kind === "source") {
      progress({...common, phase: "add-source", ...(event.totalBytes === undefined ? {} : {totalBytes: event.totalBytes}),
        message: `Taking ${packageName}@${cliVersion} from ${sourceLabels[event.source]} (${event.location})` +
          `${event.totalBytes === undefined ? "" : `, ${mebibytes(event.totalBytes)}`}`});
      return;
    }
    if (!progressDue(`add-download ${packageName}`, event.receivedBytes, event.totalBytes, event.done)) return;
    progress({...common, phase: "add-download", current: event.receivedBytes,
      ...(event.totalBytes === undefined ? {} : {total: event.totalBytes}), bytes: event.receivedBytes, done: event.done,
      message: `Downloading ${packageName}@${cliVersion}: ${mebibytes(event.receivedBytes)}` +
        `${event.totalBytes === undefined ? "" : ` of ${mebibytes(event.totalBytes)}`}${event.done ? " (done)" : ""}`});
  };
}

/**
 * `add web-player`: adds @prisx/prismatix-web-player at exactly this CLI's version
 * to the project with its package manager, unless a matching one is already
 * found: from a tarball (--from, or beside the project's own), the npm
 * registry or the engine's GitHub Release (webPlayerSource); with --check it
 * only reports what `pack --target web` would use.
 */
export async function addWebPlayerCommand(root: string, check: boolean, from?: string): Promise<number> {
  const find = () => locateWebPlayer(root).catch((error: unknown) => {
    if (error instanceof WebPlayerMissing) return undefined;
    throw error;
  });
  const install = await webPlayerInstall(root);
  let found = await find();
  const adding = found === undefined && !check;
  if (adding) {
    // A project whose package manager settings would redirect or run code is
    // refused before anything is looked up or downloaded for it
    // (addProjectDependency throws, naming the settings and what to do).
    if ((await packageManagerHazards(root, install.manager)).length > 0)
      await addProjectDependency(root, install.manager, install.args, machineOutput());
    const chosen = await webPlayerSource(root, from, {
      onProgress: (message) => progress({severity: "information", code: "PXCLI1241", message}),
      onEvent: packageSourceReporter("PXCLI1241", webPlayerPackageName)});
    const installing = await webPlayerInstall(root, chosen.spec);
    if (!machineOutput()) writeStderr(`Adding ${webPlayerPackageName}@${cliVersion} from ${chosen.source} with ${installing.manager}…\n`);
    await addProjectDependency(root, installing.manager, installing.args, machineOutput());
    found = await find();
    if (found === undefined) throw new Error(`${installing.command} finished but ${webPlayerPackageName}@${cliVersion} is still not found`);
  }
  const report = {installed: found !== undefined, required: cliVersion, install: install.command,
    ...(found === undefined ? {} : {version: found.version, source: found.source, directory: found.directory})};
  writeStdout(machineOutput() ? `${JSON.stringify({added: adding ? "web-player" : null, webPlayer: report})}\n`
    : found === undefined ? `The Web Player is not installed; add it with \`${install.command}\` or \`prismatix add web-player\`.\n`
    : `${adding ? "Added" : "Found"} the Web Player ${found.version} (${found.source}): ${found.directory}\n`);
  return 0;
}

/**
 * `add platform <platform...>`: installs other platforms' runtimes into the
 * project for `pack --platform`; with --check (or for the host) it only
 * reports which platforms the project can pack for.
 */
export async function addPlatformsCommand(root: string, options: Options): Promise<number> {
  const requested = options.positional.length > 1 ? parsePlatformList(options.positional.slice(1)) : [];
  const added = [];
  if (!options.flags.has("check")) {
    for (const platform of requested) {
      if (platform === hostPlatform) continue;
      if (!machineOutput()) writeStderr(`Adding the ${platformLabels[platform]} runtime (${platform})…\n`);
      const from = options.values.get("from");
      added.push(await addPlatformRuntime(root, platform, {...(from === undefined ? {} : {from}),
        onProgress: (message) => progress({severity: "information", code: "PXCLI1274", platform, message}),
        onEvent: packageSourceReporter("PXCLI1274", nativePackageNameOf(platform), {platform})}));
    }
  }
  const status = await platformRuntimeStatus(root, async () => {
    const found = await discoverRuntimeTool("player");
    return {source: found.source, path: found.path};
  });
  const shown = requested.length === 0 ? status : status.filter(item => requested.includes(item.platform));
  writeStdout(machineOutput() ? `${JSON.stringify({added: added.map(item => item.platform), platforms: status})}\n`
    : shown.map(item => `${item.installed ? "installed" : "missing  "}  ${item.platform.padEnd(13)}${item.label}` +
      `${item.host ? " (this computer)" : ""}${item.installed ? `  ${item.source ?? ""}` : `  add it: ${item.install}`}` +
      `${item.problem === undefined ? "" : `\n             ${item.problem}`}\n`).join(""));
  return requested.length > 0 && shown.some(item => !item.installed) && !options.flags.has("check") ? 1 : 0;
}

export async function addCommand(options: Options): Promise<number> {
  try {
    const location = await resolveProjectPath(options.values.get("project"));
    if (options.positional[0] === "platform") return await addPlatformsCommand(location.root, options);
    if (options.positional[0] === "web-player") return await addWebPlayerCommand(location.root, options.flags.has("check"),
      options.values.get("from"));
    if (options.positional[0] === "fonts") {
      // Every supported language's own font, first in its fontChain (locale-fonts.ts).
      const manifest = JSON.parse((await readFile(join(location.root, "prismatix.json"), "utf8")).replace(/^﻿/u, "")) as
        {defaultLocale?: unknown; supportedLocales?: unknown};
      const locales = Array.isArray(manifest.supportedLocales) ? manifest.supportedLocales.filter((item): item is string => typeof item === "string")
        : typeof manifest.defaultLocale === "string" ? [manifest.defaultLocale] : [];
      const result = await ensureLocaleFonts(location.root, locales);
      writeStdout(machineOutput() ? `${JSON.stringify({added: "fonts", files: result.added, locales: result.chained})}\n`
        : [...result.added.map((path) => `Added ${path}`), ...result.chained.map((locale) => `${locale} now draws with its own font`),
          ...(result.added.length + result.chained.length === 0 ? ["Every language already has its font."] : []), ""].join("\n"));
      return 0;
    }
    const [kind, name] = options.positional as [string, string];
    const result = kind === "character"
      ? await addCharacter(location.root, name, {
        ...(options.values.has("from") ? {from: options.values.get("from")!} : {}),
        ...(options.values.has("name") ? {name: options.values.get("name")!} : {})})
      : await addScene(location.root, name, {
        ...(options.values.has("chapter") ? {chapter: options.values.get("chapter")!} : {}),
        ...(options.values.has("title") ? {title: options.values.get("title")!} : {})});
    writeStdout(machineOutput() ? `${JSON.stringify({added: kind, name, ...result})}\n`
      : [...result.created.map((path) => `Created ${path}`),
        ...result.updated.map((path) => `Updated ${path}`), ""].join("\n"));
    return 0;
  } catch (error) {
    const what = options.positional[0] === "platform" ? "The platform runtime could not be added"
      : options.positional[0] === "web-player" ? "The Web Player could not be added" : "add failed";
    printDiagnostics([diagnostic(options.positional[0] === "platform" ? "PXCLI1275" : "PXCLI1240", what,
      options.values.get("project"), String(error))]);
    return 1;
  }
}
