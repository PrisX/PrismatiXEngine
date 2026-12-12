// `prismatix run` (`play`): builds the game and starts the real Player.
import {spawn} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdtemp, readFile, rename, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {delimiter, join} from "node:path";
import {isStoryDebugRequest, type BuildArtifact, type StoryDebugRequest} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, extensionRecord, printDiagnostics, progress} from "../cli/diagnostics.js";
import {invocation, machineOutput, onStop, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {unchangedDevelopmentInputs} from "../dev-inputs.js";
import {projectExtensionRemapper} from "../extension-build.js";
import {outputOwnershipMarker} from "../output-safety.js";
import {PlayerOutput} from "../player-output.js";
import {buildProject, developmentBuildIdentity, developmentInputsPath, looseMediaPaths} from "../project/build.js";
import {pathWithin} from "../project/common.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {PackagerFailure} from "../project/native.js";
import {packProject} from "../project/pack.js";
import {PlaySessionClient, playSessionToken, processAlive, removePlaySession, waitForExit,
  writePlaySession} from "../play-session.js";
import {readStoryArtifact, type StoryStartOutcome, storyStartPlan, type StoryStartPlan} from "../run-at.js";

/** `run --reuse-only` found no game it could reload, and started none. */
export const reuseUnavailableExitCode = 3;

/**
 * `prismatix run`: build, pack and start the real game.
 *
 * --dev (an editor's Play button; also implied by --at or an --output under
 * <project>/.prismatix) compiles into <project>/.prismatix/run-artifact,
 * packs without transcoding or compression into <project>/.prismatix/run,
 * and keeps the previous pack when nothing changed. --at opens the game at a
 * Story position: the Player skips its splashes and title and replays the
 * story there at once (run-at.ts). The game closes when this process goes away.
 *
 * A --dev game keeps a development session open (play-session.ts): --reuse
 * reloads the game a previous dev run left open, in its own process, with
 * what this run built, instead of starting another Player; --reuse-only does
 * only that and exits with 3 when it cannot. --keep-open: closing the window
 * hides the game, ready for the next --reuse.
 */
export async function runCommand(options: Options): Promise<number> {
  invocation().taggedRecords = machineOutput();
  const lifecycle = (record: Readonly<Record<string, unknown>>): void => {
    if (machineOutput()) progress({severity: "information", ...record});
  };
  let child: ReturnType<typeof spawn> | undefined;
  let scratch: string | undefined;
  let releaseSession = (): void => {};
  let sessionRecorded = false;
  let sessionRoot = "";
  const stopPlayer = (): void => { child?.kill(); };
  const releaseStop = onStop(stopPlayer);
  try {
    const location = await resolveProjectPath(options.positional[0]);
    const devRoot = join(location.root, ".prismatix");
    sessionRoot = devRoot;
    const at = options.values.get("at");
    const requestedOutput = options.values.get("output");
    const development = options.flags.has("dev") || at !== undefined ||
      (requestedOutput !== undefined && pathWithin(devRoot, resolve(requestedOutput)));
    // A development run packs what it compiled and leaves media in the project
    // folder for the Player to read in place; --pack-media packs it all.
    const looseMedia = development && !options.flags.has("pack-media") && options.values.get("artifact") === undefined;
    const prepare = options.flags.has("prepare");
    if (prepare && (!development || at !== undefined))
      throw new Error("--prepare brings run --dev up to date; it does not take --at or a distribution");
    const reuseOnly = options.flags.has("reuse-only");
    const reuse = reuseOnly || options.flags.has("reuse");
    const keepOpen = options.flags.has("keep-open");
    if ((reuse || keepOpen) && !development)
      throw new Error("--reuse, --reuse-only and --keep-open need --dev (or --at)");
    if (prepare && (reuse || keepOpen))
      throw new Error("--prepare does not start or reload the game; drop --reuse and --keep-open");
    // --debug: Story debug requests the game applies before its first line.
    const debugRequests = options.values.has("debug")
      ? await readDebugRequests(resolve(options.values.get("debug")!)) : undefined;
    if (debugRequests !== undefined && (!development || prepare))
      throw new Error("--debug needs a game to start or reload: use it with --dev (or --at), without --prepare");
    // The game a previous dev run left open: a prepare must leave its
    // package alone, and --reuse reloads it.
    let session: PlaySessionClient | undefined;
    let sessionUnavailable: string | undefined;
    if (development && (reuse || prepare)) {
      const opened = await PlaySessionClient.open(devRoot);
      if ("client" in opened) session = opened.client;
      else sessionUnavailable = opened.reason;
    }
    releaseSession = () => session?.close();
    const unavailable = (reason: string): number => {
      lifecycle({event: "run.reuse", phase: "unavailable", code: "PXCLI1318", reason,
        message: `No open game to reload: ${reason}`});
      if (!machineOutput()) progress({severity: "information", code: "PXCLI1318",
        message: `No open game to reload: ${reason}`});
      return reuseUnavailableExitCode;
    };
    if (reuseOnly && session === undefined) return unavailable(sessionUnavailable ?? "no game is open");
    let result: Awaited<ReturnType<typeof packProject>>;
    let artifact: BuildArtifact | undefined;
    // The compiled artifact a loose run's Player reads in place.
    let looseArtifact: string | undefined;
    const buildStarted = Date.now();
    lifecycle({event: "run.build", phase: "start", code: "PXCLI1311", development, at: at !== undefined,
      message: "Building the game"});
    if (!development) {
      result = await packProject(options);
    } else {
      const output = resolve(requestedOutput ?? join(devRoot, "run"));
      let artifactRoot = options.values.get("artifact");
      // The media the Player reads in place when the build is skipped.
      let keptExternalInputs: readonly string[] | undefined;
      if (artifactRoot === undefined) {
        const artifactOutput = join(devRoot, "run-artifact");
        // Nothing the last Play's build read has changed: start from its
        // artifact without loading or compiling the project again.
        keptExternalInputs = existsSync(join(artifactOutput, outputOwnershipMarker))
          ? await unchangedDevelopmentInputs(developmentInputsPath(artifactOutput),
            developmentBuildIdentity(options.values.get("ui-registry"), options.values.get("runtime"),
              undefined, looseMedia))
          : undefined;
        if (keptExternalInputs !== undefined) {
          progress({event: "progress", severity: "information", code: "PXCLI1317", phase: "unchanged",
            message: "Nothing changed since the last Play; starting the game as it was built"});
          artifactRoot = artifactOutput;
          if (looseMedia) looseArtifact = artifactOutput;
        } else {
          // A stable artifact folder lets the compiler and the package keep
          // whatever did not change since the last Play.
          const built = await buildProject(options.positional[0], artifactOutput,
            undefined, options.values.get("ui-registry"), options.values.get("runtime"),
            undefined, undefined, undefined, undefined, true, looseMedia);
          artifact = built.artifact;
          artifactRoot = built.output;
          if (looseMedia) looseArtifact = built.output;
        }
      }
      const values = new Map(options.values);
      values.delete("at");
      values.set("artifact", artifactRoot);
      values.set("output", output);
      if (!values.has("compression")) values.set("compression", "none");
      const packOptions = {values, flags: new Set(options.flags), positional: [...options.positional]};
      const settings = {development: true, ...(looseMedia && (artifact !== undefined || keptExternalInputs !== undefined)
        ? {externalInputs: artifact !== undefined ? [...looseMediaPaths(artifact)] : [...keptExternalInputs!],
          looseContent: true} : {})};
      // An open game runs from the package: keep it, or find out it must go.
      result = await packProject(packOptions, {...settings, keepPackage: session !== undefined});
      if (result.held === true) {
        if (prepare) {
          progress({event: "progress", severity: "information", code: "PXCLI1319", phase: "held",
            message: "The game is open: its package is rebuilt when Play starts it again"});
          lifecycle({event: "run.build", phase: "done", code: "PXCLI1312", output: result.output, held: true,
            durationMs: Date.now() - buildStarted, message: `Game built in ${Date.now() - buildStarted} ms; package held`});
          return 0;
        }
        if (reuseOnly) return unavailable("the change needs a new Player");
        // --reuse: close the open game, then pack and start a new one.
        await closeSession(session!);
        session = undefined;
        result = await packProject(packOptions, settings);
      }
    }
    lifecycle({event: "run.build", phase: "done", code: "PXCLI1312", output: result.output,
      retained: result.retained === true, durationMs: Date.now() - buildStarted,
      message: `Game built in ${Date.now() - buildStarted} ms: ${result.output}`});
    // --prepare: an editor brings Play up to date after a save; the next
    // run starts at once.
    if (prepare) return 0;

    // A Story position is resolved from the artifact the build used or kept.
    const planStart = (): StoryStartPlan => storyStartPlan(artifact ?? readStoryArtifact(looseArtifact ??
      options.values.get("artifact") ?? join(devRoot, "run-artifact")), at!);
    if (session !== undefined) {
      // --reuse: the open game reads its package again and opens at the
      // position, in its own process (DevSession.h).
      let startPlan: StoryStartPlan | undefined;
      try {
        startPlan = at === undefined ? undefined : planStart();
      } catch (error) {
        printDiagnostics([diagnostic("PXCLI1315", `--at ${at} names no Story position`,
          options.positional[0], error instanceof Error ? error.message : String(error))]);
        return 1;
      }
      const reloadStarted = Date.now();
      const reloaded = await session.request("reload", {show: true,
        ...(startPlan === undefined ? {} : {start: {operation: startPlan.operation, attempts: startPlan.attempts}}),
        ...(debugRequests === undefined ? {} : {debug: debugRequests})},
      120_000);
      if (reloaded.ok) {
        const outcome = reloaded.result as unknown as StoryStartOutcome;
        lifecycle({event: "run.reuse", phase: "done", code: "PXCLI1321", pid: session.record.playerPid,
          durationMs: Date.now() - reloadStarted,
          ...(outcome.timeline !== undefined ? {timeline: outcome.timeline} : {}),
          message: `Reloaded the open game (pid ${session.record.playerPid}) in ${Date.now() - reloadStarted} ms`});
        if (!machineOutput()) progress({severity: "information", code: "PXCLI1321",
          message: `Reloaded the open game in ${Date.now() - reloadStarted} ms`});
        if (startPlan !== undefined) reportStoryStart(startPlan, outcome, reloadStarted);
        return 0;
      }
      // PXPLAYER5043: the change needs a new Player (resolution, graphics
      // tier, effects, native extensions); PXPLAYER5044: the reload failed and
      // the Player exits.
      if (reuseOnly) {
        if (reloaded.error.code !== "PXPLAYER5043")
          printDiagnostics([{severity: "warning", code: "PXCLI1320",
            message: `The open game could not reload: ${reloaded.error.message}`}]);
        return unavailable(reloaded.error.message);
      }
      await closeSession(session);
      session = undefined;
    }

    const environment: NodeJS.ProcessEnv = {...process.env,
      // The game closes when this CLI goes away (an editor's Stop, a crash).
      PRISMATIX_EXIT_WITH_PROCESS: String(process.pid),
      // A loose run packs no archives: the Player reads the compiled
      // artifact, then the media left in the project folder.
      ...(looseArtifact !== undefined
        ? {PRISMATIX_CONTENT_FALLBACK: [looseArtifact, location.root].join(delimiter)} : {})};
    // --random-seed: the same random() draws every run (PRISMATIX_RANDOM_SEED).
    const randomSeed = options.values.get("random-seed");
    if (randomSeed !== undefined) {
      if (!/^\d{1,19}$/u.test(randomSeed) || BigInt(randomSeed) > 18446744073709551615n)
        throw new Error("--random-seed must be a whole number from 0 to 18446744073709551615");
      environment.PRISMATIX_RANDOM_SEED = randomSeed;
    }
    // --at: the Player waits for the request file before leaving its boot.
    let startRequestPath: string | undefined;
    if (at !== undefined || development) scratch = await mkdtemp(join(tmpdir(), "prismatix-run-"));
    if (debugRequests !== undefined) {
      // The Player reads them once, as it starts (DevSession.h).
      const debugPath = join(scratch!, "debug.json");
      await writeFile(debugPath, JSON.stringify(debugRequests));
      environment.PRISMATIX_DEV_DEBUG = debugPath;
    }
    if (at !== undefined) {
      startRequestPath = join(scratch!, "start-at.json");
      environment.PRISMATIX_START_AT = startRequestPath;
    }
    // A dev game keeps a development session open for later --reuse runs:
    // the Player writes its port here, and every request carries the token.
    const sessionPortFile = development ? join(scratch!, "dev-session.json") : undefined;
    const sessionToken = development ? playSessionToken() : undefined;
    if (sessionPortFile !== undefined && sessionToken !== undefined) {
      environment.PRISMATIX_DEV_SESSION = sessionPortFile;
      environment.PRISMATIX_DEV_SESSION_TOKEN = sessionToken;
      if (keepOpen) environment.PRISMATIX_DEV_SESSION_KEEP = "1";
    }
    // --at: the position is worked out before any game starts (it takes
    // milliseconds), so one that does not exist is an error on its own and
    // no window opens and closes again.
    let startPlan: StoryStartPlan | undefined;
    if (at !== undefined) {
      try {
        startPlan = planStart();
      } catch (error) {
        printDiagnostics([diagnostic("PXCLI1315", `--at ${at} names no Story position`,
          options.positional[0], error instanceof Error ? error.message : String(error))]);
        return 1;
      }
    }
    const started = Date.now();
    // The Player's output goes through the CLI so extension positions name
    // the authored TypeScript lines; --json turns extension log lines into
    // records an editor shows at their source.
    const remap = await projectExtensionRemapper(location.root);
    const player = spawn(result.player, [], {cwd: result.output, env: environment, windowsHide: false,
      stdio: ["ignore", "pipe", "pipe"]});
    child = player;
    const forwardOutput = (stream: NodeJS.ReadableStream, terminal: NodeJS.WriteStream): Promise<void> => {
      const output = new PlayerOutput(remap,
        (line) => {
          // --keep-open: the close button hid the game, or a reload showed it.
          const visibility = /Development session: window (hidden|shown)$/u.exec(line);
          if (visibility !== null)
            lifecycle({event: "run.player", phase: visibility[1], code: visibility[1] === "hidden" ? "PXCLI1322" : "PXCLI1323",
              pid: player.pid, message: visibility[1] === "hidden"
                ? "Game closed; kept open for the next Play" : "Game shown again"});
          if (!machineOutput()) terminal.write(`${line}\n`);
        },
        (record) => { if (machineOutput()) extensionRecord(record); });
      let idle: NodeJS.Timeout | undefined;
      stream.setEncoding("utf8");
      stream.on("data", (chunk: string) => {
        output.push(chunk);
        clearTimeout(idle);
        // A message and its stack arrive together; a pause ends it.
        idle = setTimeout(() => output.flush(), 60);
      });
      return new Promise((accept) => stream.once("close", () => {
        clearTimeout(idle);
        output.end();
        accept();
      }));
    };
    const forwarded = Promise.all([forwardOutput(player.stdout, process.stdout),
      forwardOutput(player.stderr, process.stderr)]);
    let exitCode: number | null | undefined;
    const exited = new Promise<number>((accept) => {
      player.once("exit", (code, signal) => {
        exitCode = code;
        lifecycle({event: "run.player", phase: "exit", code: "PXCLI1316", pid: player.pid,
          exitCode: code, signal, message: `Game exited (${code ?? signal ?? "unknown"})`});
        accept(code ?? 1);
      });
      player.once("error", (error) => {
        exitCode = null;
        printDiagnostics([diagnostic("PXCLI1301", "Run failed", options.positional[0], String(error))]);
        accept(1);
      });
    });
    lifecycle({event: "run.player", phase: "start", code: "PXCLI1313", pid: player.pid,
      at: at !== undefined, executable: result.player,
      message: `Game started (pid ${player.pid ?? "unknown"})`});
    // Once the Player listens, later --reuse runs find it here.
    if (sessionPortFile !== undefined && sessionToken !== undefined && player.pid !== undefined)
      void recordSession(sessionPortFile, sessionToken, player.pid, () => exitCode !== undefined,
        devRoot, keepOpen, result.output).then((recorded) => { sessionRecorded = recorded; });
    if (startPlan !== undefined && startRequestPath !== undefined) {
      const startOutcomePath = join(scratch!, "start-at.outcome.json");
      await writeFile(`${startRequestPath}.partial`, JSON.stringify({operation: startPlan.operation,
        attempts: startPlan.attempts, result: startOutcomePath}));
      await rename(`${startRequestPath}.partial`, startRequestPath);
      const outcome = await waitForStoryStart(startOutcomePath, () => exitCode !== undefined);
      if (outcome !== undefined) reportStoryStart(startPlan, outcome, started);
    }
    const code = await exited;
    // Lines the Player wrote just before it exited.
    await Promise.race([forwarded, new Promise((accept) => setTimeout(accept, 2_000))]);
    return code;
  } catch (error) {
    child?.kill();
    printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure ? error.diagnostics :
      [diagnostic("PXCLI1301", "Run failed", options.positional[0], String(error))]);
    return 1;
  } finally {
    releaseStop();
    releaseSession();
    if (sessionRecorded) await removePlaySession(sessionRoot, process.pid).catch(() => {});
    if (scratch !== undefined) await rm(scratch, {recursive: true, force: true}).catch(() => {});
  }
}

/**
 * The --debug file: a JSON array of at most 64 Story debug requests, the
 * kinds that make sense before the story runs (initialize, setBreakpoints,
 * setWatches).
 */
async function readDebugRequests(path: string): Promise<readonly StoryDebugRequest[]> {
  let value: unknown;
  try { value = JSON.parse(await readFile(path, "utf8")); } catch (error) {
    throw new Error(`--debug ${path} is not a JSON file: ${error instanceof Error ? error.message : String(error)}`);
  }
  const before = new Set(["initialize", "setBreakpoints", "setWatches"]);
  if (!Array.isArray(value) || value.length > 64 || !value.every((item) => isStoryDebugRequest(item) &&
      before.has(item.command)))
    throw new Error(`--debug ${path} must be an array of up to 64 Story debug requests (initialize, setBreakpoints, ` +
      "setWatches), such as [{\"command\": \"setBreakpoints\", \"breakpoints\": [{\"file\": \"Story/main.pxstory\", \"line\": 3}]}]");
  return value as StoryDebugRequest[];
}

/** Reports where the game opened (`run.at`), or why it could not reach the line. */
function reportStoryStart(startPlan: StoryStartPlan, outcome: StoryStartOutcome, started: number): void {
  const position = `${startPlan.sourceUri}:${startPlan.line}`;
  if (outcome.reached) {
    const choices = outcome.choices !== undefined && outcome.choices.length > 0
      ? ` (choices ${outcome.choices.map((choice) => choice + 1).join(" > ")})` : "";
    const fromScene = outcome.from === startPlan.attempts[startPlan.attempts.length - 1]!.from &&
      outcome.from !== startPlan.attempts[0]!.from ? " from the start of its scene" : "";
    progress({event: "run.at", severity: "information", code: "PXCLI1310",
      message: `Game is at ${position}${fromScene}${choices} after ${Date.now() - started} ms`,
      reached: true, sourceUri: startPlan.sourceUri, line: startPlan.line, fromScene: fromScene !== "",
      branchPath: outcome.choices ?? [], durationMs: Date.now() - started,
      ...(outcome.timeline !== undefined ? {timeline: outcome.timeline} : {})});
  } else {
    printDiagnostics([{severity: "warning", code: "PXCLI1315",
      message: `The game could not reach ${position}${outcome.reason ? `: ${outcome.reason}` : ""}; ` +
        "it plays from the first line of its scene",
      path: startPlan.sourceUri, hint: "Variables set before the scene keep their defaults"}]);
  }
}

/** Asks an open game to quit and waits for it, so its package can be rebuilt. */
async function closeSession(session: PlaySessionClient): Promise<void> {
  await session.request("quit", {}, 5_000);
  session.close();
  await waitForExit(session.record.playerPid, 10_000);
}

/**
 * Waits for the Player's development session port, then records the session
 * for later --reuse runs; false when the Player exited or never listened.
 */
async function recordSession(portFile: string, token: string, playerPid: number, exited: () => boolean,
  devRoot: string, keepOpen: boolean, output: string): Promise<boolean> {
  const deadline = Date.now() + 120_000;
  for (;;) {
    let port: unknown;
    try { port = (JSON.parse(await readFile(portFile, "utf8")) as {port?: unknown}).port; } catch { /* not yet */ }
    if (typeof port === "number" && Number.isSafeInteger(port) && port > 0) {
      if (exited() || !processAlive(playerPid)) return false;
      await writePlaySession(devRoot, {format: "PrismatiXPlaySession", schemaRevision: 1, ownerPid: process.pid,
        playerPid, port, token, keepOpen, output});
      return true;
    }
    if (exited() || Date.now() > deadline) return false;
    await new Promise((accept) => setTimeout(accept, 50));
  }
}

/** The Player's report of its start at a Story position; undefined when it exited first. */
export async function waitForStoryStart(path: string, exited: () => boolean): Promise<StoryStartOutcome | undefined> {
  const deadline = Date.now() + 180_000;
  for (;;) {
    try { return JSON.parse(await readFile(path, "utf8")) as StoryStartOutcome; } catch { /* not yet */ }
    if (exited() || Date.now() > deadline) return undefined;
    await new Promise((accept) => setTimeout(accept, 50));
  }
}
