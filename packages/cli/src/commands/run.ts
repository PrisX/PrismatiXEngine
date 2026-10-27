// `prismatix run` (`play`): builds the game and starts the real Player.
import {spawn} from "node:child_process";
import {existsSync} from "node:fs";
import {mkdtemp, readFile, rename, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {delimiter, join} from "node:path";
import type {BuildArtifact} from "@prismatix/authoring-sdk";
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
import {readStoryArtifact, type StoryStartOutcome, storyStartPlan, type StoryStartPlan} from "../run-at.js";

/**
 * `prismatix run`: build, pack and start the real game.
 *
 * --dev (an editor's Play button; also implied by --at or an --output under
 * <project>/.prismatix) compiles into <project>/.prismatix/run-artifact,
 * packs without transcoding or compression into <project>/.prismatix/run,
 * and keeps the previous pack when nothing changed. --at opens the game at a
 * Story position: the Player skips its splashes and title and replays the
 * story there at once (run-at.ts). The game closes when this process goes away.
 */
export async function runCommand(options: Options): Promise<number> {
  invocation().taggedRecords = machineOutput();
  const lifecycle = (record: Readonly<Record<string, unknown>>): void => {
    if (machineOutput()) progress({severity: "information", ...record});
  };
  let child: ReturnType<typeof spawn> | undefined;
  let scratch: string | undefined;
  const stopPlayer = (): void => { child?.kill(); };
  const releaseStop = onStop(stopPlayer);
  try {
    const location = await resolveProjectPath(options.positional[0]);
    const devRoot = join(location.root, ".prismatix");
    const at = options.values.get("at");
    const requestedOutput = options.values.get("output");
    const development = options.flags.has("dev") || at !== undefined ||
      (requestedOutput !== undefined && pathWithin(devRoot, resolve(requestedOutput)));
    // A development run packs what it compiled and leaves media in the project
    // folder for the Player to read in place; --pack-media packs it all.
    const looseMedia = development && !options.flags.has("pack-media") && options.values.get("artifact") === undefined;
    if (options.flags.has("prepare") && (!development || at !== undefined))
      throw new Error("--prepare brings run --dev up to date; it does not take --at or a distribution");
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
      result = await packProject({values, flags: new Set(options.flags), positional: [...options.positional]},
        {development: true, ...(looseMedia && (artifact !== undefined || keptExternalInputs !== undefined)
          ? {externalInputs: artifact !== undefined ? [...looseMediaPaths(artifact)] : [...keptExternalInputs!],
            looseContent: true} : {})});
    }
    lifecycle({event: "run.build", phase: "done", code: "PXCLI1312", output: result.output,
      retained: result.retained === true, durationMs: Date.now() - buildStarted,
      message: `Game built in ${Date.now() - buildStarted} ms: ${result.output}`});
    // --prepare: an editor brings Play up to date after a save; the next
    // run starts at once.
    if (options.flags.has("prepare")) return 0;

    const environment: NodeJS.ProcessEnv = {...process.env,
      // The game closes when this CLI goes away (an editor's Stop, a crash).
      PRISMATIX_EXIT_WITH_PROCESS: String(process.pid),
      // A loose run packs no archives: the Player reads the compiled
      // artifact, then the media left in the project folder.
      ...(looseArtifact !== undefined
        ? {PRISMATIX_CONTENT_FALLBACK: [looseArtifact, location.root].join(delimiter)} : {})};
    // --at: the Player boots while the position is worked out; it waits for
    // the request file before leaving its boot.
    let startRequestPath: string | undefined;
    if (at !== undefined) {
      scratch = await mkdtemp(join(tmpdir(), "prismatix-run-"));
      startRequestPath = join(scratch, "start-at.json");
      environment.PRISMATIX_START_AT = startRequestPath;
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
        (line) => { if (!machineOutput()) terminal.write(`${line}\n`); },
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
    if (at !== undefined && startRequestPath !== undefined) {
      // A build that was skipped resolves the position from the artifact it
      // left. A position that does not exist closes the game.
      let startPlan: StoryStartPlan;
      try {
        startPlan = storyStartPlan(artifact ?? readStoryArtifact(looseArtifact ?? options.values.get("artifact") ??
          join(devRoot, "run-artifact")), at);
      } catch (error) {
        player.kill();
        printDiagnostics([diagnostic("PXCLI1315", `--at ${at} names no Story position`,
          options.positional[0], error instanceof Error ? error.message : String(error))]);
        await exited;
        return 1;
      }
      const startOutcomePath = join(scratch!, "start-at.outcome.json");
      await writeFile(`${startRequestPath}.partial`, JSON.stringify({operation: startPlan.operation,
        attempts: startPlan.attempts, result: startOutcomePath}));
      await rename(`${startRequestPath}.partial`, startRequestPath);
      const outcome = await waitForStoryStart(startOutcomePath, () => exitCode !== undefined);
      const position = `${startPlan.sourceUri}:${startPlan.line}`;
      if (outcome?.reached) {
        const choices = outcome.choices !== undefined && outcome.choices.length > 0
          ? ` (choices ${outcome.choices.map((choice) => choice + 1).join(" > ")})` : "";
        const fromScene = outcome.from === startPlan.attempts[startPlan.attempts.length - 1]!.from &&
          outcome.from !== startPlan.attempts[0]!.from ? " from the start of its scene" : "";
        progress({event: "run.at", severity: "information", code: "PXCLI1310",
          message: `Game is at ${position}${fromScene}${choices} after ${Date.now() - started} ms`,
          reached: true, sourceUri: startPlan.sourceUri, line: startPlan.line, fromScene: fromScene !== "",
          branchPath: outcome.choices ?? [], durationMs: Date.now() - started});
      } else if (outcome !== undefined) {
        printDiagnostics([{severity: "warning", code: "PXCLI1315",
          message: `The game could not reach ${position}${outcome.reason ? `: ${outcome.reason}` : ""}; ` +
            "it plays from the first line of its scene",
          path: startPlan.sourceUri, hint: "Variables set before the scene keep their defaults"}]);
      }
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
    if (scratch !== undefined) await rm(scratch, {recursive: true, force: true}).catch(() => {});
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
