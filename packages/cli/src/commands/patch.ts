// `prismatix verify-package | plan-patch`.

import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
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
