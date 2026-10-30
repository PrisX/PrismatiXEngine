// `prismatix verify-package | plan-patch | create-patch | apply-patch`.

import {diagnostic, printDiagnostics, progress, progressDue} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {
  applyDistributionPatch, createDistributionPatch, type DistributionPatchProgress,
} from "../distribution-patch.js";
import {planPackagePatch} from "../package-diff.js";
import {discoveryDiagnostic, PackagerFailure, verifyPackagedContents} from "../project/native.js";
import {RuntimeDiscoveryFailure} from "../runtime-discovery.js";

export async function verifyPackageCommand(options: Options): Promise<number> {
  const directory = options.positional[0];
  if (directory === undefined) {
    printDiagnostics([diagnostic("PXCLI1503", "verify-package requires a distribution path")]);
    return 2;
  }
  try {
    const verified = await verifyPackagedContents(directory, options);
    writeStdout(machineOutput()
      ? `${JSON.stringify({verified: true, distribution: resolve(directory), ...verified})}\n`
      : `Verified ${verified.resources} resources in ${verified.archives} PDX archive(s) (${verified.rawBytes} raw bytes).\n`);
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1504",
        "Packager required for package verification was not found", error, directory)] :
      [diagnostic("PXCLI1504", "Package content verification failed", directory, String(error))]);
    return 1;
  }
}

export async function planPatchCommand(options: Options): Promise<number> {
  const base = options.values.get("base");
  const target = options.values.get("target");
  if (base === undefined || target === undefined) {
    printDiagnostics([diagnostic("PXCLI1501",
      "plan-patch requires --base <old-distribution> and --target <new-distribution>")]);
    return 2;
  }
  try {
    if (options.flags.has("verify-contents")) {
      await verifyPackagedContents(base, options);
      if (resolve(base) !== resolve(target))
        await verifyPackagedContents(target, options);
    }
    const plan = await planPackagePatch(base, target);
    if (machineOutput()) {
      writeStdout(`${JSON.stringify({patchPlan: plan, patchWritten: false,
        contentsVerified: options.flags.has("verify-contents")})}\n`);
    } else {
      writeStdout(`Patch plan ${plan.baseContentVersion} → ${plan.targetContentVersion}: ` +
        `${plan.added.length} added, ${plan.modified.length} modified, ` +
        `${plan.removed.length} removed, ${plan.unchangedCount} unchanged; ` +
        `${plan.affectedTargetArchives.length} target archive(s) affected, ` +
        `${plan.changedRawBytes} changed raw bytes. ` +
        `${options.flags.has("verify-contents") ? "PDX contents verified. " : ""}No patch was written.\n`);
    }
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1502",
        "Packager required for content verification was not found", error)] :
      [diagnostic("PXCLI1502", "Package patch plan failed", undefined, String(error))]);
    return 1;
  }
}

export async function createPatchCommand(options: Options): Promise<number> {
  const base = options.values.get("base");
  const target = options.values.get("target");
  const output = options.values.get("output");
  if (base === undefined || target === undefined || output === undefined) {
    printDiagnostics([diagnostic("PXCLI1511",
      "create-patch requires --base, --target, and --output")]);
    return 2;
  }
  try {
    const report = await createDistributionPatch(base, target, output,
      (directory) => verifyPackagedContents(directory, options), patchProgress);
    writeStdout(machineOutput()
      ? `${JSON.stringify({patchCreated: true, ...report})}\n`
      : `Created distribution patch: ${report.output} ` +
        `(${report.changedFiles} changed files, ${report.removedFiles} removed, ` +
        `${report.payloadBytes} payload bytes).\n`);
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1512",
        "Packager required to verify patch inputs was not found", error)] :
      [diagnostic("PXCLI1512", "Distribution patch creation failed", output, String(error))]);
    return 1;
  }
}

export async function applyPatchCommand(options: Options): Promise<number> {
  const base = options.values.get("base");
  const patch = options.values.get("patch");
  const inPlace = options.flags.has("in-place");
  const output = options.values.get("output") ?? (inPlace ? base : undefined);
  if (base === undefined || patch === undefined || output === undefined) {
    printDiagnostics([diagnostic("PXCLI1513",
      "apply-patch requires --base, --patch, and --output (or --in-place)")]);
    return 2;
  }
  try {
    const report = await applyDistributionPatch(base, patch, output, inPlace,
      (directory) => verifyPackagedContents(directory, options), patchProgress);
    writeStdout(machineOutput()
      ? `${JSON.stringify({patchApplied: true, ...report})}\n`
      : `Applied distribution patch: ${report.output} ` +
        `(${report.changedFiles} changed files, ${report.removedFiles} removed).\n`);
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure ? error.diagnostics :
      error instanceof RuntimeDiscoveryFailure ? [discoveryDiagnostic("PXCLI1514",
        "Packager required to verify patched output was not found", error)] :
      [diagnostic("PXCLI1514", "Distribution patch installation failed", output, String(error))]);
    return 1;
  }
}

export function patchProgress(value: DistributionPatchProgress): void {
  if (!progressDue(value.phase, value.files, undefined, value.done)) return;
  progress({event: "progress", severity: "information", code: "PXCLI1510",
    phase: value.phase, current: value.files, bytes: value.bytes,
    done: value.done,
    ...(value.linkedFiles === undefined ? {} :
      {linkedFiles: value.linkedFiles, linkedBytes: value.linkedBytes}),
    message: `${value.phase}: ${value.files} files, ` +
      `${(value.bytes / 1024 ** 2).toFixed(1)} MiB` +
      (value.linkedFiles === undefined ? "" :
        ` (${value.linkedFiles} linked, ${((value.linkedBytes ?? 0) / 1024 ** 2).toFixed(1)} MiB)`) +
      `${value.done ? " (done)" : ""}`});
}
