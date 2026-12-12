// `prismatix publish`: takes a project to something a player can open.
//
//   publish web   the web build, checked and zipped for upload as it is
//                 (itch.io, GitHub Pages, Netlify, Cloudflare Pages, any
//                 static host); --serve tries the exact folder locally.
//   publish itch  uploads the web build or a desktop build to an itch.io
//                 channel with butler, itch.io's own tool.
//
// Nothing goes online without `publish itch` (and never with --dry-run),
// and then only through butler, with butler's own login.

import {mkdtemp, readFile, rm, stat} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, join} from "node:path";
import {archiveTree} from "../archive.js";
import {diagnostic, printDiagnostics, progress, progressDue} from "../cli/diagnostics.js";
import {machineOutput, onStop, resolvePath as resolve, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {archiveDistribution} from "../distribution-archive.js";
import {
  butlerInstallHint, butlerPushArguments, findButler, type ItchChannelKind, ItchTargetError, parseItchTarget,
  runButlerPush,
} from "../itch.js";
import {outputOwnershipMarker} from "../output-safety.js";
import {desktopPlatforms, type DesktopPlatform, hostPlatform, platformOs} from "../platform-runtime.js";
import {checkWebHosting, type WebHostingReport, zipWebBuild} from "../web-publish.js";
import {listen, webBuildServer} from "../web-serve.js";
import {exportWebGame, webExportDiagnostics} from "./pack.js";

const mib = (bytes: number): string => `${(bytes / 1024 ** 2).toFixed(1)} MiB`;

export async function publishCommand(options: Options): Promise<number> {
  const what = options.positional[0];
  if (what === "web") return publishWebCommand(options);
  if (what === "itch") return publishItchCommand(options);
  printDiagnostics([diagnostic("PXCLI0001", `Unknown publish target ${what ?? ""}`, undefined,
    "Use prismatix publish web or prismatix publish itch --target user/game:channel")]);
  return 1;
}

/** Options for the project's commands: the project from --project, not the subcommand. */
function projectOptions(options: Options): Options {
  const project = options.values.get("project");
  return {...options, positional: project === undefined ? [] : [project]};
}

interface WebBuild {
  readonly output: string;
  readonly built: boolean;
  readonly report: WebHostingReport;
}

/**
 * The web build a publish works with: --from (an existing one, used as it
 * is), else a new export. Reports what it weighs and its warnings; fails
 * when a licence or notice it must carry is missing.
 */
async function webBuild(options: Options, itchProblemsAreWarnings: boolean): Promise<WebBuild> {
  const from = options.values.get("from");
  let output: string;
  if (from !== undefined) output = resolve(from);
  else {
    progress({event: "progress", severity: "information", code: "PXCLI1820", phase: "web-build", done: false,
      message: "Building the web version"});
    const result = await exportWebGame(projectOptions(options), (message) =>
      progress({event: "progress", severity: "information", code: "PXCLI1261", message}),
    // --json: stdout is the one result object (docs/cli.md).
    {packagerRecordsOnStdout: false});
    output = result.output;
    progress({event: "progress", severity: "information", code: "PXCLI1820", phase: "web-build", done: true,
      output, renderer: result.renderer, message: `Web version built (${result.renderer}): ${output}`});
  }
  const report = await checkWebHosting(output);
  progress({event: "progress", severity: "information", code: "PXCLI1821", phase: "web-check", output,
    files: report.files, bytes: report.bytes, runtimeBytes: report.runtimeBytes, content: report.content,
    itch: report.hosts.itch.ok, notices: report.notices.ok,
    message: `The web version is ${mib(report.bytes)} in ${report.files} files (Player ${mib(report.runtimeBytes)}; ` +
      `content: fonts ${mib(report.content.fonts.bytes)}, images ${mib(report.content.images.bytes)}, audio ` +
      `${mib(report.content.audio.bytes)}, movies ${mib(report.content.video.bytes + report.videoRenditionBytes)})`});
  for (const warning of [...report.warnings, ...itchProblemsAreWarnings ? report.hosts.itch.problems : []])
    progress({event: "progress", severity: "warning", code: warning.code, message: `Warning: ${warning.message}`,
      hint: warning.hint});
  if (!report.notices.ok)
    throw new PublishFailure([diagnostic("PXCLI1827", "The web version lacks licences or notices it must carry: " +
      report.notices.missing.join(", "), output,
      "Export it again from a released @prisx/prismatix-web-player (prismatix add web-player); do not delete " +
      "Notices/, RuntimeSource.tar.gz or FriBidiSource.tar.gz from the folder")]);
  return {output, built: from === undefined, report};
}

class PublishFailure extends Error {
  constructor(readonly diagnostics: ReturnType<typeof diagnostic>[]) { super(diagnostics[0]?.message); }
}

function failed(error: unknown, project: string | undefined, building: boolean): number {
  printDiagnostics(error instanceof PublishFailure ? error.diagnostics
    : building ? webExportDiagnostics(error, project)
    : [diagnostic("PXCLI1840", "Publishing failed", project, String(error))]);
  return 1;
}

/**
 * `publish web`: the web build (or --from), checked, zipped (unless --no-zip)
 * and reported; --serve then serves the exact folder on 127.0.0.1.
 */
async function publishWebCommand(options: Options): Promise<number> {
  let build: WebBuild;
  let zip: {path: string; bytes: number; files: number} | undefined;
  try {
    build = await webBuild(options, true);
    if (!options.flags.has("no-zip")) {
      const name = build.report.gameId === "" ? "web" : `${build.report.gameId}-web`;
      const path = resolve(options.values.get("zip") ?? join(dirname(build.output), `${name}.zip`));
      zip = await zipWebBuild(build.output, path, (current, total) => {
        if (!progressDue("web-zip", current, total, current === total)) return;
        progress({event: "progress", severity: "information", code: "PXCLI1822", phase: "web-zip", current, total,
          bytes: current, done: current === total, message: `Zipping the web version: ${mib(current)} of ${mib(total)}`});
      });
    }
  } catch (error) {
    return failed(error, options.values.get("project"), true);
  }
  const {report} = build;
  const result = {published: false, target: "web", output: build.output, built: build.built,
    ...(zip === undefined ? {} : {zip: zip.path, zipBytes: zip.bytes}),
    title: report.title, gameId: report.gameId, renderer: report.renderer, files: report.files, bytes: report.bytes,
    runtimeBytes: report.runtimeBytes, videoRenditionBytes: report.videoRenditionBytes, content: report.content,
    largestContent: report.largestContent, largestFiles: report.largestFiles, notices: report.notices,
    hosts: report.hosts, warnings: report.warnings};
  writeStdout(machineOutput() ? `${JSON.stringify(result)}\n` : [
    `Web version of ${report.title || report.gameId}: ${build.output}`,
    ...(zip === undefined ? [] : [`  upload as one file: ${zip.path} (${mib(zip.bytes)})`]),
    `  ${mib(report.bytes)} in ${report.files} files; itch.io: ${report.hosts.itch.ok ? "fits"
      : report.hosts.itch.problems.map((problem) => problem.message).join("; ")}`,
    "  Hosts: itch.io (upload the .zip, \"This file will be played in the browser\"), GitHub Pages, Netlify,",
    "  Cloudflare Pages or any static host (upload the folder). docs/publishing.md says what to set.", ""].join("\n"));
  if (!options.flags.has("serve")) return 0;
  return serve(build.output, options);
}

/** Serves `output` until the command is stopped (Ctrl+C, an editor's Stop). */
async function serve(output: string, options: Options): Promise<number> {
  const headers = !options.flags.has("no-headers");
  const requested = Number(options.values.get("port") ?? "8080");
  if (!Number.isInteger(requested) || requested < 0 || requested > 65535) {
    printDiagnostics([diagnostic("PXCLI1828", `--port ${options.values.get("port")} is not a port`, undefined,
      "Give a port from 1 to 65535, or 0 for any free one")]);
    return 1;
  }
  let server = webBuildServer(output, {headers});
  let url: string;
  try { url = await listen(server, requested); }
  catch (error) {
    // The port is taken: any free one, unless the author asked for this one.
    if (options.values.has("port") || (error as NodeJS.ErrnoException).code !== "EADDRINUSE") {
      printDiagnostics([diagnostic("PXCLI1828", `The web version could not be served on port ${requested}`, undefined,
        String(error))]);
      return 1;
    }
    server = webBuildServer(output, {headers});
    url = await listen(server, 0);
  }
  progress({event: "progress", severity: "information", code: "PXCLI1823", phase: "serve", url, output, headers,
    message: `Serving ${output} at ${url} (${headers ? "with its _headers, as Netlify and Cloudflare Pages"
      : "without custom headers, as GitHub Pages and itch.io"}); stop with Ctrl+C`});
  await new Promise<void>((accept) => {
    const release = onStop(() => { server.close(); });
    server.once("close", () => { release(); accept(); });
  });
  return 0;
}

/** The project's version, for butler's --userversion. */
async function projectVersion(root: string): Promise<string | undefined> {
  for (const name of ["prismatix.json", "project.pxproject"]) {
    try {
      const value = (JSON.parse(await readFile(join(root, name), "utf8")) as {version?: unknown}).version;
      if (typeof value === "string" && /^[0-9A-Za-z][0-9A-Za-z.+_-]{0,63}$/u.test(value)) return value;
    } catch { /* the next */ }
  }
  return undefined;
}

const channelPlatforms: Readonly<Record<Exclude<ItchChannelKind, "html5">, readonly DesktopPlatform[]>> = {
  windows: desktopPlatforms.filter((platform) => platformOs(platform) === "win32"),
  mac: desktopPlatforms.filter((platform) => platformOs(platform) === "darwin"),
  linux: desktopPlatforms.filter((platform) => platformOs(platform) === "linux"),
};

/**
 * The desktop build a channel uploads: --from, else the folders `pack`
 * writes (dist/<platform> from pack --platform; dist/<project id> for this
 * computer's platform), narrowed by --platform.
 */
async function desktopBuild(root: string, kind: Exclude<ItchChannelKind, "html5">, options: Options):
  Promise<{path: string; platform?: DesktopPlatform}> {
  const wanted = options.values.get("platform") as DesktopPlatform | undefined;
  const from = options.values.get("from");
  if (from !== undefined) return {path: resolve(from), ...(wanted === undefined ? {} : {platform: wanted})};
  const owned = async (path: string) => stat(join(path, outputOwnershipMarker)).then(() => true, () => false);
  const candidates: {path: string; platform: DesktopPlatform}[] = [];
  for (const platform of channelPlatforms[kind]) {
    if (wanted !== undefined && wanted !== platform) continue;
    const folder = join(root, "dist", platform);
    if (await owned(folder)) candidates.push({path: folder, platform});
  }
  if (channelPlatforms[kind].includes(hostPlatform as DesktopPlatform) && (wanted === undefined || wanted === hostPlatform)) {
    try {
      const id = (JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as {id?: unknown}).id;
      if (typeof id === "string" && id !== "" && await owned(join(root, "dist", id)))
        candidates.push({path: join(root, "dist", id), platform: hostPlatform as DesktopPlatform});
    } catch { /* no plain build */ }
  }
  if (candidates.length === 0)
    throw new PublishFailure([diagnostic("PXCLI1843", `There is no ${kind} build of this game to upload`, root,
      `Build it first with prismatix pack --platform ${wanted ?? channelPlatforms[kind][0]} (or --platform all), ` +
      "or name the folder with --from")]);
  if (candidates.length > 1)
    throw new PublishFailure([diagnostic("PXCLI1843", `There are ${candidates.length} ${kind} builds: ` +
      candidates.map((candidate) => candidate.path).join(", "), root,
      `Say which with --platform (${candidates.map((candidate) => candidate.platform).join(" or ")}), ` +
      "and push the other to a channel of its own")]);
  return candidates[0]!;
}

/**
 * `publish itch --target user/game:channel`: the web build (html5) or a
 * desktop build to an itch.io channel with butler. --dry-run does everything
 * but the upload and says what would be run.
 */
async function publishItchCommand(options: Options): Promise<number> {
  const dryRun = options.flags.has("dry-run");
  let temporary: string | undefined;
  let building = false;
  const project = options.values.get("project");
  try {
    let target;
    try { target = parseItchTarget(options.values.get("target") ?? ""); }
    catch (error) {
      if (error instanceof ItchTargetError)
        throw new PublishFailure([diagnostic("PXCLI1842", error.message, undefined, error.hint)]);
      throw error;
    }
    const location = await resolveProjectPath(project);
    const butler = await findButler(options.values.get("butler") ?? process.env.PRISMATIX_BUTLER, location.root);
    // What goes up: the web build, or a desktop build (as a .zip keeping its
    // executables' permissions when this computer's file system lost them).
    let source: string;
    let platform: DesktopPlatform | undefined;
    let report: WebHostingReport | undefined;
    if (target.kind === "html5") {
      building = true;
      const build = await webBuild(options, false);
      building = false;
      report = build.report;
      if (!report.hosts.itch.ok)
        throw new PublishFailure(report.hosts.itch.problems.map((problem) =>
          diagnostic("PXCLI1846", problem.message, build.output, problem.hint)));
      source = build.output;
    } else {
      const found = await desktopBuild(location.root, target.kind, options);
      source = found.path;
      platform = found.platform;
      const folder = await stat(source).then((info) => info.isDirectory(), () => false);
      if (folder && process.platform === "win32" && target.kind !== "windows" && platform !== undefined) {
        temporary = await mkdtemp(join(tmpdir(), "prismatix-itch-"));
        const archived = await archiveDistribution(source, join(temporary, `${basename(source)}.zip`), platform,
          undefined, ".zip");
        progress({event: "progress", severity: "information", code: "PXCLI1830", phase: "itch-archive",
          archive: archived.path, executables: archived.executables.length,
          message: `Zipped ${source} so its ${archived.executables.length} executable files stay executable`});
        source = archived.path;
      }
    }
    const tree = await stat(source).then(async (info) => info.isDirectory()
      ? (await archiveTree(source)).filter((entry) => entry.type === "file") : [{size: info.size}]);
    const total = tree.reduce((sum, entry) => sum + entry.size, 0);
    const userVersion = options.values.get("userversion") ?? await projectVersion(location.root);
    const args = butlerPushArguments(source, target, userVersion);
    const plan = {target: "itch", itch: target.spec, channel: target.channel, kind: target.kind, source,
      ...(platform === undefined ? {} : {platform}), files: tree.length, bytes: total,
      ...(userVersion === undefined ? {} : {userVersion}),
      butler: butler.path === undefined ? {found: false, checked: butler.checked, install: butlerInstallHint}
        : {found: true, path: butler.path},
      command: [butler.path ?? "butler", ...args]};
    progress({event: "progress", severity: "information", code: "PXCLI1830", phase: "itch-plan", ...plan, dryRun,
      message: `${dryRun ? "Would upload" : "Uploading"} ${source} (${mib(total)}) to ${target.spec}`});
    if (dryRun) {
      if (butler.path === undefined)
        progress({event: "progress", severity: "warning", code: "PXCLI1841", message: "Warning: butler was not found",
          hint: butlerInstallHint});
      writeStdout(machineOutput() ? `${JSON.stringify({published: false, dryRun: true, ...plan,
        ...(report === undefined ? {} : {web: {bytes: report.bytes, files: report.files, warnings: report.warnings}})})}\n`
        : `Dry run: ${[butler.path ?? "butler", ...args].join(" ")}\n${butler.path === undefined ? `  ${butlerInstallHint}\n` : ""}`);
      return 0;
    }
    if (butler.path === undefined) {
      if (machineOutput()) writeStdout(`${JSON.stringify({published: false, ...plan})}\n`);
      throw new PublishFailure([diagnostic("PXCLI1841", "butler, itch.io's upload tool, was not found", undefined,
        butlerInstallHint)]);
    }
    progress({event: "progress", severity: "information", code: "PXCLI1831", phase: "itch-upload", current: 0, total,
      bytes: 0, done: false, message: `Uploading to ${target.spec}`});
    const outcome = await runButlerPush(butler.path, args, (update) => {
      const current = Math.round(update.progress * total);
      if (!progressDue("itch-upload", current, total, false)) return;
      progress({event: "progress", severity: "information", code: "PXCLI1831", phase: "itch-upload", current, total,
        bytes: current, done: false, progress: update.progress,
        ...(update.bytesPerSecond === undefined ? {} : {bytesPerSecond: update.bytesPerSecond}),
        ...(update.etaSeconds === undefined ? {} : {etaSeconds: update.etaSeconds}),
        message: `Uploading to ${target.spec}: ${Math.round(update.progress * 100)}%`});
    }, (level, message) => progress({event: "progress", severity: level === "error" ? "warning" : "information",
      code: "PXCLI1832", phase: "itch-butler", level, message: `butler: ${message}`,
      ...(level === "error" ? {hint: "butler's own message; see https://itch.io/docs/butler/"} : {})}));
    if (outcome.exitCode !== 0) {
      if (machineOutput()) writeStdout(`${JSON.stringify({published: false, ...plan, exitCode: outcome.exitCode,
        butlerMessages: outcome.messages})}\n`);
      throw new PublishFailure([outcome.notLoggedIn
        ? diagnostic("PXCLI1845", "butler is not logged in to itch.io", undefined,
          "Run `butler login` once in a terminal (it opens the browser to sign in), then publish again")
        : diagnostic("PXCLI1844", `butler stopped with exit code ${String(outcome.exitCode)}: ` +
          (outcome.messages.at(-1) ?? "no message"), undefined,
          "Check the target (the game must exist on itch.io under that account) and butler's messages above")]);
    }
    progress({event: "progress", severity: "information", code: "PXCLI1831", phase: "itch-upload", current: total, total,
      bytes: total, done: true, message: `Uploaded to ${target.spec}`});
    const result = {published: true, ...plan, ...(outcome.build === undefined ? {} : {build: outcome.build}),
      page: `https://${target.user}.itch.io/${target.game}`};
    writeStdout(machineOutput() ? `${JSON.stringify(result)}\n`
      : `Uploaded to ${target.spec}; itch.io processes the build for a minute before it shows on ${result.page}\n`);
    return 0;
  } catch (error) {
    return failed(error, project, building);
  } finally {
    if (temporary !== undefined) await rm(temporary, {recursive: true, force: true});
  }
}
