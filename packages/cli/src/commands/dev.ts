// `prismatix dev`: watches the project and replays it in the PreviewHost after every edit.
import {type ChildProcessWithoutNullStreams, spawn} from "node:child_process";
import {randomUUID} from "node:crypto";
import {watch} from "node:fs";
import {extname, join} from "node:path";
import {builtinRoutes} from "../eject.js";
import {diagnostic, printDiagnostics, progress} from "../cli/diagnostics.js";
import {invocation, machineOutput, onStop, writeStderr, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {isProjectEdit, sourceChangedDuringBuild} from "../dev-watch.js";
import {retirePublishedDirectory} from "../output-safety.js";
import {mediaStamps, sameMedia, sameStoryStructure} from "../preview-patch.js";
import {resolvePreviewTarget, seekStoryTarget} from "../preview-target.js";
import {buildProject, type BuildResult} from "../project/build.js";
import {maxDocumentBytes, object, projectFile, readJson, waitFor} from "../project/common.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {runtimeOptions} from "../project/native.js";
import {discoverRuntimeTool, RuntimeDiscoveryFailure, runtimeDiscoveryHint} from "../runtime-discovery.js";
import {loadStoryCompilationCache} from "../story-disk-cache.js";
import {integerOption} from "../project/common.js";

export type PreviewMessage = Record<string, unknown>;

export type PreviewExitHandler = (exit: {readonly pid: number | undefined; readonly code: number | null;
  readonly signal: NodeJS.Signals | null; readonly requested: boolean}) => void;

export class PreviewClient {
  readonly sessionId = `cli-dev-${randomUUID()}`;
  private readonly waiters = new Map<string, {
    readonly accept: (message: PreviewMessage) => void;
    readonly reject: (error: Error) => void;
    readonly timer: NodeJS.Timeout;
    readonly documentId: string;
    readonly revision: number;
    /** The response is the caller's to report; it is not echoed to stderr. */
    readonly quiet: boolean;
  }>();
  private outputBuffer = "";
  private exited = false;
  private closing = false;
  private readonly closed: Promise<void>;

  private constructor(private readonly child: ChildProcessWithoutNullStreams,
    onExit?: PreviewExitHandler) {
    this.closed = new Promise((accept) => child.once("close", () => accept()));
    child.stdout.setEncoding("utf8");
    child.stderr.setEncoding("utf8");
    child.stdout.on("data", (chunk: string) => {
      this.outputBuffer += chunk;
      if (Buffer.byteLength(this.outputBuffer, "utf8") > maxDocumentBytes) {
        this.outputBuffer = "";
        this.fail(new Error("PreviewHost protocol line exceeds 16 MiB"));
        child.kill();
        return;
      }
      let newline = this.outputBuffer.indexOf("\n");
      while (newline >= 0) {
        const line = this.outputBuffer.slice(0, newline).trim();
        this.outputBuffer = this.outputBuffer.slice(newline + 1);
        if (line.length > 0) {
          try {
            const message = object(JSON.parse(line) as unknown);
            const requestId = message?.requestId;
            let quiet = false;
            if (message !== undefined && typeof requestId === "string") {
              const waiter = this.waiters.get(requestId);
              if (waiter !== undefined && message.event === undefined &&
                  message.protocol === "PrismatiXPreviewProtocol" && message.schemaRevision === 1 &&
                  message.protocolVersion === 1 && message.sessionId === this.sessionId &&
                  message.documentId === waiter.documentId && message.revision === waiter.revision) {
                quiet = waiter.quiet;
                clearTimeout(waiter.timer); this.waiters.delete(requestId); waiter.accept(message);
              }
            }
            if (machineOutput() && !writeStdout(`${line}\n`)) {
              child.stdout.pause(); process.stdout.once("drain", () => child.stdout.resume());
            } else if (!machineOutput() && !quiet && typeof message?.message === "string" && message.code !== undefined) {
              if (!writeStderr(`${String(message.code)}: ${message.message}\n`)) {
                child.stdout.pause(); process.stderr.once("drain", () => child.stdout.resume());
              }
            }
          } catch { /* Non-protocol stdout must not contaminate machine output. */ }
        }
        newline = this.outputBuffer.indexOf("\n");
      }
    });
    child.stderr.on("data", (chunk: string) => {
      if (!writeStderr(chunk)) { child.stderr.pause(); process.stderr.once("drain", () => child.stderr.resume()); }
    });
    child.stdin.on("error", (error) => this.fail(error));
    child.on("error", (error) => this.fail(error));
    child.on("exit", (code, signal) => {
      this.exited = true;
      const error = new Error(`PreviewHost exited (${code ?? signal ?? "unknown"})`);
      this.fail(error);
      onExit?.({pid: child.pid, code, signal, requested: this.closing});
    });
  }

  get pid(): number | undefined { return this.child.pid; }

  private fail(error: Error): void {
    for (const [id, waiter] of this.waiters) {
      clearTimeout(waiter.timer); waiter.reject(error); this.waiters.delete(id);
    }
  }

  static async start(executable: string, cwd: string,
    onExit?: PreviewExitHandler): Promise<PreviewClient> {
    const script = [".js", ".mjs", ".cjs"].includes(extname(executable).toLowerCase());
    const child = spawn(script ? process.execPath : executable, script ? [executable] : [],
      {cwd, stdio: ["pipe", "pipe", "pipe"], windowsHide: true});
    await new Promise<void>((accept, reject) => {
      child.once("spawn", accept); child.once("error", reject);
    });
    const client = new PreviewClient(child, onExit);
    try {
      const ready = await client.request("hello", "", 0, {});
      if (ready.type !== "ready" || ready.runtimeIrSchemaRevision !== 2 || ready.uiSchemaRevision !== 1)
        throw new Error(`PreviewHost handshake has incompatible IR/UI contracts: ${JSON.stringify(ready)}`);
    } catch (error) {
      await client.close();
      throw error;
    }
    return client;
  }

  get alive(): boolean { return !this.exited && this.child.exitCode === null; }

  request(type: string, documentId: string, revision: number,
    fields: Readonly<Record<string, unknown>>, timeoutMs = 20_000, quiet = false): Promise<PreviewMessage> {
    if (!this.alive) return Promise.reject(new Error("PreviewHost is not running"));
    const requestId = `cli-${randomUUID()}`;
    const request = {protocol: "PrismatiXPreviewProtocol", schemaRevision: 1,
      protocolVersion: 1, type, sessionId: this.sessionId, requestId,
      documentId, revision, ...fields};
    return new Promise((accept, reject) => {
      const timer = setTimeout(() => {
        this.waiters.delete(requestId);
        reject(new Error(`PreviewHost timed out waiting for ${type}`));
      }, timeoutMs);
      this.waiters.set(requestId, {accept, reject, timer, documentId, revision, quiet});
      this.child.stdin.write(`${JSON.stringify(request)}\n`, (error) => {
        if (error === null || error === undefined) return;
        const waiter = this.waiters.get(requestId);
        if (waiter !== undefined) {
          clearTimeout(waiter.timer); this.waiters.delete(requestId); reject(error);
        }
      });
    });
  }

  async close(): Promise<void> {
    this.closing = true;
    if (this.alive) {
      try { await this.request("shutdown", "", 0, {}, 2_000); } catch { /* Force termination below. */ }
      let grace: NodeJS.Timeout | undefined;
      await Promise.race([this.closed, new Promise<void>((accept) => { grace = setTimeout(accept, 2_000); })]);
      if (grace !== undefined) clearTimeout(grace);
      if (this.alive) this.child.kill();
    }
    let timer: NodeJS.Timeout | undefined;
    try {
      await Promise.race([this.closed, new Promise<never>((_accept, reject) => {
        timer = setTimeout(() => reject(new Error("PreviewHost did not exit; its revision is retained")), 5_000);
      })]);
    } finally { if (timer !== undefined) clearTimeout(timer); }
  }
}

export function previewResponseError(action: string, response: PreviewMessage): Error {
  const code = typeof response.code === "string" ? response.code : String(response.type ?? "unknown");
  const message = typeof response.message === "string" ? response.message : JSON.stringify(response);
  return new Error(`${action} was rejected (${code}): ${message}`);
}

/** Shows a registered UI route's screen in Preview (preview-safe: actions are reported, not run). */
export async function previewRoute(client: PreviewClient, build: BuildResult, route: string): Promise<void> {
  const project = object(await readJson(join(build.output, "project.pxproject")));
  const entries = object(project?.uiEntryPoints) ?? {};
  const uiPath = entries[route];
  if (typeof uiPath !== "string") {
    const registered = Object.keys(entries).join(", ") || "none";
    // A built-in screen is drawn by the Player itself; Preview shows a
    // project's own screens, which eject ui makes of a built-in one.
    if ((builtinRoutes as readonly string[]).includes(route))
      throw new Error(`--route ${route} is the Player's built-in ${route} screen, which this project ` +
        `has not ejected; run prismatix eject ui ${route} to preview (and edit) it. ` +
        `This project's screens: ${registered}`);
    throw new Error(`--route ${route} names no uiEntryPoints route; this project registers ${registered}`);
  }
  const document = object(await readJson(projectFile(build.output, uiPath)));
  if (typeof document?.id !== "string" || typeof document.revision !== "number")
    throw new Error(`${uiPath} is not a compiled UI scene`);
  const response = await client.request("applyUiScene", build.artifact.runtimeIr.documentId,
    document.revision, {projectRoot: build.output, sceneId: document.id, uiPath});
  if (response.type !== "uiApplied") throw previewResponseError(`UI route ${route}`, response);
  progress({event: "dev.route", severity: "information", code: "PXCLI1615", route, uiPath,
    message: `Preview shows the ${route} screen (${uiPath})`});
}

/**
 * Patches the running Preview with a build whose Story changed only in text:
 * true when it took the new program in place, keeping its position and
 * progress. False (nothing to report) when it could not: a revision gap, or
 * a program that does not line up after all (the host then restarted it).
 */
export async function patchPreviewBuild(client: PreviewClient, built: BuildResult): Promise<boolean> {
  const documentId = built.artifact.runtimeIr.documentId;
  const revision = built.artifact.runtimeIr.committedRevision;
  try {
    const response = await client.request("patchRuntimeIr", documentId, revision,
      {projectRoot: built.output, documentId, committedRevision: revision, irPath: built.artifact.runtimeIrPath},
      Math.min(300_000, 20_000 + built.artifact.runtimeIr.operations.length), true);
    return response.type === "runtimeIrApplied" && response.appliedRevision === revision &&
      response.applyMode === "inPlaceRuntimeIrPatch";
  } catch {
    return false;
  }
}

export async function applyPreviewBuild(client: PreviewClient, built: BuildResult,
  incremental: boolean): Promise<void> {
  const documentId = built.artifact.runtimeIr.documentId;
  const revision = built.artifact.runtimeIr.committedRevision;
  // Native apply includes schema parsing, command lowering and session setup.
  // A fixed 20-second budget rejects valid commercial-scale projects near the
  // one-million-operation contract limit, so grant one additional millisecond
  // per operation while retaining a hard upper bound.
  const applyTimeoutMs = Math.min(300_000,
    20_000 + built.artifact.runtimeIr.operations.length);
  const fields = {projectRoot: built.output, documentId,
    committedRevision: revision, irPath: built.artifact.runtimeIrPath};
  let response = await client.request(incremental ? "patchRuntimeIr" : "applyRuntimeIr",
    documentId, revision, fields, applyTimeoutMs);
  if (incremental && response.type === "resyncRequired") {
    progress({severity: "information", code: "PXCLI1604",
      message: "Preview requested a full resync after a revision gap", reason: response.reason});
    response = await client.request("applyRuntimeIr", documentId, revision, fields, applyTimeoutMs);
  }
  if (response.type !== "runtimeIrApplied" || response.appliedRevision !== revision)
    throw previewResponseError(incremental ? "Runtime patch" : "Runtime apply", response);
  if (response.type === "runtimeIrApplied") {
    progress({severity: "information", code: "PXCLI1603",
      message: incremental ? "Preview updated" : "Preview started",
      applyMode: response.applyMode, revision});
  }
}

/**
 * `dev --at`: seeks Preview to a Story line, choosing the [choice] options
 * that lead there, and plays on from it. Rejections while searching for the
 * choice path are not echoed; only the outcome is reported.
 */
export async function previewAt(client: PreviewClient, build: BuildResult, at: string): Promise<void> {
  const target = resolvePreviewTarget(build.artifact, at);
  const {documentId, committedRevision} = build.artifact.runtimeIr;
  const outcome = await seekStoryTarget(build.artifact, target.operationIndex, (branchPath) =>
    client.request("seekStory", documentId, committedRevision,
      {operationIndex: target.operationIndex, branchPath}, 20_000, true));
  if (!outcome.accepted) {
    const diagnostics = Array.isArray(outcome.response.diagnostics) ? outcome.response.diagnostics : [];
    const first = object(diagnostics[0]);
    const reason = typeof first?.message === "string" ? `${String(first.code)}: ${first.message}`
      : typeof outcome.response.message === "string" ? outcome.response.message
      : JSON.stringify(outcome.response);
    printDiagnostics([{severity: "warning", code: "PXCLI1609",
      message: `Preview could not reach ${target.sourceUri}:${target.line} (${reason}); it plays from the start of the story instead`,
      path: target.sourceUri, hint: `Tried ${outcome.attempts} choice path(s)`}]);
    return;
  }
  // A seek stops right after the target operation, paused when that
  // operation does not wait (a [bg] or a character change). Play on from
  // there so the line's text appears as it does in the game.
  if (outcome.response.state === "paused") {
    const resumed = await client.request("continue", documentId, committedRevision, {});
    if (resumed.type !== "continueAccepted") throw previewResponseError("Continue after --at", resumed);
  }
  const choices = outcome.branchPath !== undefined && outcome.branchPath.length > 0
    ? ` (choices ${outcome.branchPath.map((choice) => choice + 1).join(" > ")})` : "";
  progress({event: "dev.at", severity: "information", code: "PXCLI1610",
    message: `Preview starts at ${target.sourceUri}:${target.line}${choices}`,
    sourceUri: target.sourceUri, line: target.line, operationIndex: target.operationIndex,
    branchPath: outcome.branchPath});
}

/** The ids of the extensions in a build that bring a native library (layer 2). */
export function nativeExtensions(artifact: BuildResult["artifact"]): string[] {
  const found: string[] = [];
  for (const [path, text] of Object.entries(artifact.files)) {
    if (!path.endsWith(".pxextension")) continue;
    try {
      const manifest = JSON.parse(text) as {id?: unknown; native?: unknown};
      if (manifest.native !== undefined && typeof manifest.id === "string") found.push(manifest.id);
    } catch { /* validate reports a broken manifest */ }
  }
  return found.sort();
}

export async function devCommand(options: Options): Promise<number> {
  let client: PreviewClient | undefined;
  let watcher: ReturnType<typeof watch> | undefined;
  let stopped = false;
  const stop = (): void => { stopped = true; };
  const releaseStop = onStop(stop);
  // With --json, stderr is one NDJSON stream: diagnostics carry
  // event "diagnostic", and rebuilds and Preview hosts report their
  // lifecycle (dev.rebuild start/done, dev.preview start/exit). The human
  // output stays as it was.
  invocation().taggedRecords = machineOutput();
  const lifecycle = (record: Readonly<Record<string, unknown>>): void => {
    if (machineOutput()) progress({severity: "information", ...record});
  };
  try {
    const previewHost = await discoverRuntimeTool("previewHost", runtimeOptions(options));
    const debounce = integerOption(options, "debounce", 150, 50, 10_000);
    const projectArgument = options.positional[0];
    const location = await resolveProjectPath(projectArgument);
    // Subscribe before the first build, including files not yet in a successful
    // dependency graph. Failed imports/assets and atomic saves remain observable.
    let changes = 1;
    const subscribe = (): void => {
      const current = watch(location.root, {recursive: true}, (_event, filename) => {
        if (isProjectEdit(filename)) changes += 1;
      });
      watcher = current;
      current.on("error", (error) => {
        // Node's recursive watcher on Linux indexes new directories itself and
        // fails with ENOENT when one vanishes first, which this loop causes by
        // retiring superseded preview revisions under .prismatix. That is a
        // race, not a broken project: subscribe again and count it as a change
        // so an edit made during the gap is still built.
        if ((error as NodeJS.ErrnoException).code === "ENOENT" && !stopped && watcher === current) {
          current.close();
          subscribe();
          changes += 1;
          return;
        }
        printDiagnostics([diagnostic("PXCLI1607", "Project watcher failed", location.root, String(error))]);
        stopped = true;
      });
    };
    subscribe();
    const revisionRoot = join(location.root, ".prismatix", "dev", randomUUID());
    const storyCompilationCache = await loadStoryCompilationCache(location.root);
    let revision = 0;
    let nativeNoted = "";
    let attempted = 0;
    let built: BuildResult | undefined;
    // The build the running Preview was started from (patches leave it be),
    // and its media as they were then.
    let hostBuild: BuildResult | undefined;
    let hostMedia: ReadonlyMap<string, string> = new Map();
    const once = options.flags.has("once");
    const retire = async (obsolete: BuildResult): Promise<void> => {
      try {
        await retirePublishedDirectory({output: obsolete.output, projectRoot: location.root,
          protectedPaths: [...obsolete.dependencies]});
      } catch (error) {
        printDiagnostics([{severity: "warning", code: "PXCLI1608", message: "Unused preview revision retained",
          path: obsolete.output, hint: String(error)}]);
      }
    };
    while (!stopped) {
      if (changes === attempted && client?.alive) { await waitFor(debounce); continue; }
      if (changes === attempted && built === undefined) { await waitFor(debounce); continue; }
      // One atomic editor save can emit several watcher events. Let the burst
      // settle before reserving a revision; otherwise a late duplicate event
      // during packaging starts a second build from identical source bytes.
      if (built !== undefined && changes !== attempted) {
        const pending = changes;
        await waitFor(debounce);
        if (changes !== pending) continue;
      }
      const observed = changes;
      let candidate: PreviewClient | undefined;
      let updated: BuildResult | undefined;
      const rebuild = !(changes === attempted && built !== undefined);
      const buildStarted = Date.now();
      if (rebuild) {
        revision += 1;
        lifecycle({event: "dev.rebuild", phase: "start", code: "PXCLI1611", revision,
          message: `Rebuilding revision ${revision}`});
      }
      try {
        // The program's committed revision is the one after the Preview's:
        // a failed build leaves no gap, so the next edit can still patch it.
        updated = !rebuild ? built! : await buildProject(projectArgument, join(revisionRoot, String(revision)),
          (built?.artifact.runtimeIr.committedRevision ?? 0) + 1, options.values.get("ui-registry"), options.values.get("runtime"),
          undefined, storyCompilationCache, built, undefined, true);
        if (rebuild) lifecycle({event: "dev.rebuild", phase: "done", code: "PXCLI1612", revision,
          valid: true, durationMs: Date.now() - buildStarted, output: updated.output,
          message: `Revision ${revision} built`});
        // Once per set of native extensions: the Preview runs their scripts
        // but loads no library (layer 2), so their services are missing here.
        const native = nativeExtensions(updated.artifact).join(", ");
        if (native !== nativeNoted) {
          nativeNoted = native;
          if (native !== "") printDiagnostics([{severity: "warning", code: "PXCLI1617",
            message: `The Preview does not load native libraries: ${native} run without their native services here`,
            path: location.root, hint: "prismatix run (or Studio's Play) plays the game with them"}]);
        }
        // Only Story text changed: the running Preview takes it where the
        // story stands, keeping what was played (not for --route's screen).
        const patchable = rebuild && client?.alive === true && built !== undefined &&
          options.values.get("route") === undefined && sameStoryStructure(built.artifact, updated.artifact) &&
          sameMedia(hostMedia, mediaStamps(location.root, updated.artifact));
        if (patchable && await patchPreviewBuild(client!, updated)) {
          const previous = built!;
          built = updated;
          // The host still reads the media of the build it started from.
          if (previous !== hostBuild && previous.output !== built.output) await retire(previous);
          lifecycle({event: "dev.preview", phase: "patched", code: "PXCLI1616", revision,
            message: `Preview kept its place: only Story text changed (revision ${revision})`});
          progress({event: "dev.watching", severity: "information", code: "PXCLI1602",
            message: "Watching project; Story text edits update the Preview in place, other edits restart the scene",
            revision, output: built.output, previewHost: previewHost.path, discoveredFrom: previewHost.source});
          if (once) return 0;
          attempted = observed;
          await waitFor(debounce);
          continue;
        }
        const previewRevision = revision;
        candidate = await PreviewClient.start(previewHost.path, updated.root, (exit) =>
          lifecycle({event: "dev.preview", phase: "exit", code: "PXCLI1614",
            severity: exit.requested || exit.code === 0 ? "information" : "warning",
            revision: previewRevision, pid: exit.pid, exitCode: exit.code, signal: exit.signal,
            requested: exit.requested,
            message: `Preview for revision ${previewRevision} exited (${exit.code ?? exit.signal ?? "unknown"})`}));
        lifecycle({event: "dev.preview", phase: "start", code: "PXCLI1613", revision,
          pid: candidate.pid, message: `Preview started for revision ${revision}`});
        await applyPreviewBuild(candidate, updated, false);
        const at = options.values.get("at");
        const route = options.values.get("route");
        if (route !== undefined && at !== undefined) throw new Error("--route and --at are mutually exclusive");
        const played = await candidate.request("play", updated.artifact.runtimeIr.documentId,
          updated.artifact.runtimeIr.committedRevision,
          {showTitle: built === undefined && at === undefined && route === undefined});
        if (played.type !== "playAccepted") throw previewResponseError("Play", played);
        // --route shows one registered screen instead of the title, after every rebuild.
        if (route !== undefined) await previewRoute(candidate, updated, route);
        // --at replays every revision up to the same Story position, so an
        // edit deep in a scene is seen without playing up to it again.
        if (at !== undefined) await previewAt(candidate, updated, at);
        const previous = client;
        const previousBuild = built;
        const previousHostBuild = hostBuild;
        client = candidate;
        candidate = undefined;
        built = updated;
        hostBuild = updated;
        hostMedia = mediaStamps(location.root, updated.artifact);
        if (previous !== undefined) {
          try {
            await previous.close();
            if (previousBuild !== undefined && previousBuild.output !== built.output) await retire(previousBuild);
            // The build the old host started from, when patches came after it.
            if (previousHostBuild !== undefined && previousHostBuild !== previousBuild &&
                previousHostBuild.output !== built.output) await retire(previousHostBuild);
          } catch (error) {
            printDiagnostics([{severity: "warning", code: "PXCLI1608",
              message: "New preview committed; previous host has not closed and its revision is retained",
              path: previousBuild?.output ?? location.root, hint: String(error)}]);
          }
        }
        progress({event: "dev.watching", severity: "information", code: "PXCLI1602",
          message: "Watching project; Story text edits update the Preview in place, other edits restart the scene",
          revision, output: built.output, previewHost: previewHost.path, discoveredFrom: previewHost.source});
        if (once) return 0;
      } catch (error) {
        // A failed start can also mean its host could not be closed. Retain that
        // revision unless this scope owns a client and confirms its full close.
        if (candidate !== undefined) {
          try {
            await candidate.close();
            if (updated !== undefined && updated.output !== built?.output) await retire(updated);
          } catch (closeError) {
            printDiagnostics([{severity: "warning", code: "PXCLI1608",
              message: "Rejected preview host has not closed; its revision is retained",
              path: updated?.output ?? location.root, hint: String(closeError)}]);
          }
        }
        if (rebuild && updated === undefined && sourceChangedDuringBuild(error)) {
          // Not an error: the files moved on while they were read. Count it as
          // an edit so the next pass builds them, whether or not the watcher
          // reports the save.
          changes += 1;
          lifecycle({event: "dev.rebuild", phase: "done", code: "PXCLI1612", revision, valid: false,
            superseded: true, durationMs: Date.now() - buildStarted,
            message: `Revision ${revision} was set aside: the project changed while it was built; building again`});
          attempted = observed;
          await waitFor(debounce);
          continue;
        }
        printDiagnostics(error instanceof JsxAuthoringFailure ? error.diagnostics :
          [diagnostic("PXCLI1606", "Development build or preview failed; previous preview retained",
            projectArgument, String(error))]);
        if (rebuild && updated === undefined)
          lifecycle({event: "dev.rebuild", phase: "done", code: "PXCLI1612", severity: "error",
            revision, valid: false, durationMs: Date.now() - buildStarted,
            message: `Revision ${revision} failed; the previous preview is kept`});
        if (once) return 1;
        // An exited host is retried on a source change, avoiding a crash loop.
        if (client !== undefined && !client.alive) { client = undefined; built = undefined; hostBuild = undefined; }
      }
      attempted = observed;
      await waitFor(debounce);
    }
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1600", "Development preview failed", options.positional[0],
      error instanceof RuntimeDiscoveryFailure ? runtimeDiscoveryHint(error) : String(error))]);
    return 1;
  } finally {
    watcher?.close();
    if (client !== undefined) await client.close();
    releaseStop();
    // Keep the last acknowledged revision after shutdown for diagnostics.
    // Superseded revisions are retired only after their host has fully closed.
  }
}
