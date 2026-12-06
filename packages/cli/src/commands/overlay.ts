// `prismatix create-overlay | verify-overlay | overlay-keygen`: PDX update overlays
// and optional packs, signed when the game pins a publisher key.
import {existsSync} from "node:fs";
import {lstat, mkdtemp, realpath, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {type ProjectDocument, validateDocument} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, printDiagnostics, progress} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {distributionDataRoot} from "../distribution-layout.js";
import {publishedInputs} from "../output-safety.js";
import {placeholderImagesMarker, provisionalIdsMarker} from "../project/build.js";
import {object, projectFile, readJson} from "../project/common.js";
import {
  discoveryDiagnostic, failedPackageDiagnostics, packageEvents, packageOutputObserver, PackagerFailure,
  runProcess, runtimeOptions,
} from "../project/native.js";
import {discoverRuntimeBundle, discoverRuntimeTool, RuntimeDiscoveryFailure} from "../runtime-discovery.js";

export async function overlayCommand(command: "create-overlay" | "verify-overlay",
  options: Options): Promise<number> {
  const base = options.values.get("base");
  const target = options.values.get("target");
  const artifact = options.values.get("artifact");
  const updateOption = options.values.get("update");
  const optionalId = options.values.get("optional-id");
  const patch = options.values.get("patch");
  const output = options.values.get("output");
  const check = command === "create-overlay" && options.flags.has("check");
  if (base === undefined ||
      (command === "create-overlay" ?
        (target === undefined) === (artifact === undefined) ||
        (!check && output === undefined) || (check && artifact === undefined) :
        patch === undefined)) {
    printDiagnostics([diagnostic("PXCLI1515", command === "create-overlay"
      ? "create-overlay requires --base, --output, and exactly one of --target or --artifact (omit --output only with --artifact --check)"
      : "verify-overlay requires --base and --patch")]);
    return 2;
  }
  // An artifact with temporary Story save IDs never ships, as an update either.
  if (command === "create-overlay" && artifact !== undefined &&
      existsSync(projectFile(resolve(artifact), provisionalIdsMarker))) {
    printDiagnostics([diagnostic("PXCLI1150",
      "This artifact is a development build or was built with --provisional-ids: Story lines may have temporary save IDs",
      artifact, "Run prismatix ids --sync --write, then prismatix build --artifact-only (without --provisional-ids)")]);
    return 1;
  }
  if (command === "create-overlay" && artifact !== undefined &&
      existsSync(projectFile(resolve(artifact), placeholderImagesMarker))) {
    printDiagnostics([diagnostic("PXCLI1151",
      "This artifact is a development build or was built with --placeholder-images: missing pictures may be stand-ins",
      artifact, "Add any missing pictures, then prismatix build --artifact-only (without --placeholder-images)")]);
    return 1;
  }
  if (updateOption !== undefined && command === "create-overlay" &&
      (artifact === undefined || optionalId === undefined)) {
    printDiagnostics([diagnostic("PXCLI1520",
      "--update names the update an optional pack sits on: it requires --optional-id and --artifact " +
      "(a game update is always built against the released base)")]);
    return 2;
  }
  let temporaryRequest: string | undefined;
  try {
    const update = updateOption === undefined ? undefined : resolve(updateOption);
    if (update !== undefined) {
      const info = await lstat(update);
      if (!info.isFile() || info.isSymbolicLink())
        throw new Error("--update must name an update .pdx file");
    }
    const runtime = artifact === undefined ? undefined :
      await discoverRuntimeBundle(["packager", "player"] as const,
        runtimeOptions(options));
    const packager = runtime?.packager ??
      await discoverRuntimeTool("packager", runtimeOptions(options));
    const nativeArgs = command === "create-overlay"
      ? target !== undefined
        ? ["--create-overlay", resolve(base), resolve(target), resolve(output!)]
        : []
      : ["--verify-overlay", resolve(base), resolve(patch!),
        ...(update === undefined ? [] : ["--update", update])];
    if (artifact !== undefined && command === "create-overlay") {
      const artifactRoot = await realpath(resolve(artifact));
      const baseRoot = await realpath(resolve(base));
      const validated = validateDocument<ProjectDocument>("project",
        await readJson(projectFile(artifactRoot, "project.pxproject")),
        "project.pxproject");
      if (!validated.valid || validated.value === undefined)
        throw new PackagerFailure(validated.diagnostics);
      const project = validated.value;
      const baseData = await distributionDataRoot(baseRoot);
      const baseManifestPath = join(baseData, "Package", "manifest.json");
      const shardIndexPath = join(baseData, "Package", "archive-shards.json");
      for (const [path, limit] of [[baseManifestPath, 4 * 1024 * 1024],
        [shardIndexPath, 64 * 1024]] as const) {
        const info = await lstat(path);
        if (!info.isFile() || info.size === 0 || info.size > limit)
          throw new Error(`Base package metadata is missing or oversized: ${path}`);
      }
      const baseManifest = object(await readJson(baseManifestPath));
      const baseEncryption = object(baseManifest?.encryption);
      const shardIndex = object(await readJson(shardIndexPath));
      const publisherPublicKey = baseManifest?.publisherPublicKey;
      if (baseManifest?.gameId !== project.id ||
          (publisherPublicKey !== undefined && typeof publisherPublicKey !== "string") ||
          baseEncryption === undefined ||
          typeof baseEncryption.enabled !== "boolean" ||
          typeof shardIndex?.archiveShards !== "number" ||
          !Number.isInteger(shardIndex.archiveShards) ||
          shardIndex.archiveShards < 1 || shardIndex.archiveShards > 64)
        throw new Error("Base manifest or shard inventory is incompatible with the artifact");
      const inputs = await publishedInputs(artifactRoot, (value) => progress({
        event: "progress", severity: "information", code: "PXCLI1212",
        phase: "scan-artifact", current: value.files, bytes: value.bytes, done: value.done,
        message: `Scanning artifact: ${value.files} files, ` +
          `${(value.bytes / 1024 ** 2).toFixed(1)} MiB indexed${value.done ? " (done)" : ""}`,
      }));
      for (const required of ["project.pxproject", "Runtime/main.pxir",
        "Runtime/main.pxmap"]) {
        if (!inputs.some((input) => input.uri === required))
          throw new Error(`Compiled artifact is missing ${required}: ${artifactRoot}`);
      }
      temporaryRequest = await mkdtemp(join(tmpdir(), "prismatix-overlay-plan-"));
      const requestPath = join(temporaryRequest, "package-request.json");
      await writeFile(requestPath, `${JSON.stringify({
        format: "PrismatiXPackageRequest", schemaRevision: 1,
        requestId: `cli-overlay-${process.pid}`,
        gameId: project.id,
        projectRoot: artifactRoot,
        outputDir: join(temporaryRequest, "planned-target"),
        cacheSourceDir: baseRoot,
        cancelFile: join(temporaryRequest, ".cancel-overlay"),
        playerExecutable: runtime!.player.path,
        title: project.name,
        width: project.resolution.width, height: project.resolution.height,
        startScript: "Runtime/main.pxir", sourceMap: "Runtime/main.pxmap",
        startRoute: project.entry.ui,
        routes: Object.entries(project.uiEntryPoints).map(([id, scene]) => ({id, scene})),
        contentVersion: project.contentVersion, saveVersion: project.saveVersion,
        graphicsTier: project.graphicsTier ?? "basic",
        saveMigrations: project.saveMigrations ?? [],
        extensions: project.extensions,
        encryption: baseEncryption.enabled,
        ...(typeof publisherPublicKey === "string" && publisherPublicKey.length > 0
          ? {publisherPublicKey} : {}),
        compression: "balanced",
        archiveShards: shardIndex.archiveShards,
        inputs,
      })}\n`, "utf8");
      nativeArgs.push(check ? "--plan-overlay-from-request" :
        "--create-overlay-from-request", requestPath,
        baseRoot, check ? join(temporaryRequest, "planned.pdx") : resolve(output!),
        ...(update === undefined ? [] : ["--update", update]));
    }
    const signingKey = options.values.get("signing-key");
    if (command === "create-overlay" && signingKey !== undefined) {
      const keyPath = resolve(signingKey);
      const info = await lstat(keyPath);
      if (!info.isFile() || info.size === 0 || info.size > 256)
        throw new Error("Overlay signing key must be a bounded regular file");
      nativeArgs.push("--signing-key", keyPath);
    }
    if (command === "create-overlay" && optionalId !== undefined) {
      if (!/^[a-z0-9-]{1,64}$/.test(optionalId)) {
        printDiagnostics([diagnostic("PXCLI1519",
          "--optional-id must be 1-64 lowercase letters, digits or hyphens")]);
        return 1;
      }
      nativeArgs.push("--optional-id", optionalId);
    }
    if (command === "verify-overlay" && options.flags.has("require-signature"))
      nativeArgs.push("--require-signature");
    const result = await runProcess(packager.path, nativeArgs,
      undefined, undefined, false, packageOutputObserver("Overlay", false));
    const events = packageEvents(result.stdout);
    const failed = failedPackageDiagnostics(events);
    if (failed.length > 0) throw new PackagerFailure(failed);
    const eventName = check ? "overlay-planned" :
      command === "create-overlay" ? "overlay-created" :
      "overlay-verified";
    const completed = events.find((event) => event.event === eventName);
    if (result.code !== 0 || completed === undefined ||
        !Number.isSafeInteger(completed.changedResources) ||
        !Number.isSafeInteger(completed.removedResources) ||
        !Number.isSafeInteger(completed.changedRawBytes) ||
        Number(completed.changedResources) < 0 ||
        Number(completed.removedResources) < 0 ||
        Number(completed.changedRawBytes) < 0)
      throw new Error(`Native ${command} failed or returned an invalid result: ` +
        (result.stderr || result.stdout));
    const report = {changedResources: Number(completed.changedResources),
      removedResources: Number(completed.removedResources),
      changedRawBytes: Number(completed.changedRawBytes)};
    if (check) {
      writeStdout(machineOutput()
        ? `${JSON.stringify({overlayPlanned: true, ...report})}\n`
        : `Planned overlay: ${report.changedResources} changed, ` +
          `${report.removedResources} removed, ${report.changedRawBytes} raw bytes.\n`);
    } else {
      const path = resolve(command === "create-overlay" ? output! : patch!);
      writeStdout(machineOutput()
        ? `${JSON.stringify({[command === "create-overlay" ? "overlayCreated" :
          "overlayVerified"]: true, path, ...report})}\n`
        : `${command === "create-overlay" ? "Created" : "Verified"} overlay ${path}: ` +
          `${report.changedResources} changed, ${report.removedResources} removed, ` +
          `${report.changedRawBytes} raw bytes.\n`);
    }
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1516",
        "Packager required for PDX overlay work was not found", error)] :
      [diagnostic("PXCLI1516", `PDX ${command} failed`, output ?? patch,
        String(error))]);
    return 1;
  } finally {
    if (temporaryRequest !== undefined)
      await rm(temporaryRequest, {recursive: true, force: true});
  }
}

export async function overlayKeygenCommand(options: Options): Promise<number> {
  const privatePath = options.values.get("private");
  const publicPath = options.values.get("public");
  if (privatePath === undefined || publicPath === undefined) {
    printDiagnostics([diagnostic("PXCLI1517",
      "overlay-keygen requires --private and --public")]);
    return 2;
  }
  try {
    const packager = await discoverRuntimeTool("packager", runtimeOptions(options));
    const result = await runProcess(packager.path,
      ["--generate-overlay-key", resolve(privatePath), resolve(publicPath)]);
    const events = packageEvents(result.stdout);
    const failed = failedPackageDiagnostics(events);
    if (failed.length > 0) throw new PackagerFailure(failed);
    if (result.code !== 0 ||
        !events.some((event) => event.event === "overlay-key-generated"))
      throw new Error("Native overlay key generation failed or returned an invalid result");
    writeStdout(machineOutput()
      ? `${JSON.stringify({overlayKeyGenerated: true,
        privatePath: resolve(privatePath), publicPath: resolve(publicPath)})}\n`
      : `Created overlay signing keys. Keep ${resolve(privatePath)} private; ` +
        `use ${resolve(publicPath)} with pack --publisher-key.\n`);
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1518",
        "Packager required to generate overlay signing keys was not found", error)] :
      [diagnostic("PXCLI1518", "Overlay key generation failed", undefined,
        String(error))]);
    return 1;
  }
}
