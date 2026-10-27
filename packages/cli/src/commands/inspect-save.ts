// `prismatix inspect-save`: decodes a player's save with the native Player.

import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {runtimeOptions} from "../project/native.js";
import {RuntimeDiscoveryFailure, runtimeDiscoveryHint} from "../runtime-discovery.js";
import {inspectSaveWithRuntime} from "../save-inspection.js";

export async function inspectSaveCommand(options: Options): Promise<number> {
  const path = resolve(options.positional[0] ?? "");
  try {
    if (options.positional[0] === undefined) throw new Error("inspect-save requires a save file path");
    const packagePath = options.values.get("package");
    const secret = options.values.get("secret");
    const result = await inspectSaveWithRuntime({path, json: machineOutput(),
      runtime: runtimeOptions(options),
      ...(packagePath === undefined ? {} : {packagePath}),
      ...(secret === undefined ? {} : {secret})});
    writeStdout(result.output);
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1401", "Save inspection failed", path,
      error instanceof RuntimeDiscoveryFailure ? runtimeDiscoveryHint(error) : String(error))]);
    return 1;
  }
}
