// `prismatix publish web`: the web build, checked and zipped for upload as
// it is (itch.io, GitHub Pages, Netlify, Cloudflare Pages, any static host);
// --serve tries the exact folder locally. Nothing goes online: the author
// uploads the .zip or the folder (docs/publishing.md).

import {dirname, join} from "node:path";
import {diagnostic, printDiagnostics, progress, progressDue} from "../cli/diagnostics.js";
import {machineOutput, onStop, resolvePath as resolve, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {checkWebHosting, type WebHostingReport, zipWebBuild} from "../web-publish.js";
import {listenWithFallback, webBuildServer} from "../web-serve.js";
import {exportWebGame, webExportDiagnostics} from "./pack.js";

const mib = (bytes: number): string => `${(bytes / 1024 ** 2).toFixed(1)} MiB`;

export async function publishCommand(options: Options): Promise<number> {
  const what = options.positional[0];
  if (what === "web") return publishWebCommand(options);
  printDiagnostics([diagnostic("PXCLI0001", `Unknown publish target ${what ?? ""}`, undefined,
    "Use prismatix publish web")]);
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
 * is), else a new export. Reports what it weighs and its warnings (itch.io's
 * limits among them); fails when a licence or notice it must carry is missing.
 */
async function webBuild(options: Options): Promise<WebBuild> {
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
  for (const warning of [...report.warnings, ...report.hosts.itch.problems])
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

function failed(error: unknown, project: string | undefined): number {
  printDiagnostics(error instanceof PublishFailure ? error.diagnostics : webExportDiagnostics(error, project));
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
    build = await webBuild(options);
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
    return failed(error, options.values.get("project"));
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
  // Any free port when 8080 cannot be used (taken, or refused as in Windows'
  // excluded port ranges), unless the author chose the port.
  const chosen = options.values.has("port");
  const attempt = await listenWithFallback(() => webBuildServer(output, {headers}), requested, chosen);
  if (!attempt.ok) {
    printDiagnostics([diagnostic("PXCLI1828", `The web version could not be served: ${attempt.problem}`, undefined,
      chosen ? "Give another port with --port, 0 for any free one, or leave --port out to let PrismatiX pick one"
        : "Give a free port with --port")]);
    return 1;
  }
  const {server, url, fallbackFrom} = attempt;
  const moved = fallbackFrom === undefined ? ""
    : `${fallbackFrom.problem[0]!.toUpperCase()}${fallbackFrom.problem.slice(1)}, so a free one is used. `;
  progress({event: "progress", severity: "information", code: "PXCLI1823", phase: "serve", url, output, headers,
    ...(fallbackFrom === undefined ? {} : {requestedPort: fallbackFrom.port, portProblem: fallbackFrom.problem}),
    message: `${moved}Serving ${output} at ${url} (${headers ? "with its _headers, as Netlify and Cloudflare Pages"
      : "without custom headers, as GitHub Pages and itch.io"}); stop with Ctrl+C`});
  await new Promise<void>((accept) => {
    const release = onStop(() => { server.close(); });
    server.once("close", () => { release(); accept(); });
  });
  return 0;
}
