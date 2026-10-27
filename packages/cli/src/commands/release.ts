// `prismatix release`: validate, build, pack and verify in one step.
import {diagnostic, printDiagnostics, progress} from "../cli/diagnostics.js";
import {machineOutput, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {PackagerFailure, verifyPackagedContents} from "../project/native.js";
import {packProject} from "../project/pack.js";
import {windowsSignatureLine} from "./pack.js";
import {releaseLineageFile} from "../release-lineage.js";

// validate + build + pack + verify in one step, for a release candidate.
export async function releaseCommand(options: Options): Promise<number> {
  try {
    const packaged = await packProject(options);
    progress({severity: "information", code: "PXCLI1230",
      message: `Verifying the distribution in ${packaged.output}`});
    const verified = await verifyPackagedContents(packaged.output, options);
    const summary = {released: true, output: packaged.output, player: packaged.player,
      archives: verified.archives, resources: verified.resources, rawBytes: verified.rawBytes,
      ...(packaged.signature === undefined ? {} : {signature: packaged.signature, notarized: packaged.notarized === true}),
      ...(packaged.windowsSignature === undefined ? {} : {windowsSignature: packaged.windowsSignature})};
    writeStdout(machineOutput() ? `${JSON.stringify(summary)}\n` : [
      `Release ready: ${packaged.output}`,
      `  Player: ${packaged.player}`,
      `  ${verified.resources} resources in ${verified.archives} archive(s), ` +
        `${verified.rawBytes >= 1024 ** 3 ? `${(verified.rawBytes / 1024 ** 3).toFixed(2)} GiB`
          : `${(verified.rawBytes / 1024 ** 2).toFixed(1)} MiB`} before compression`,
      ...(packaged.signature === undefined ? [] : [`  macOS signature: ${packaged.signature}` +
        `${packaged.notarized === true ? " (notarized)" : ""}`]),
      ...(packaged.windowsSignature === undefined ? [] : [windowsSignatureLine(packaged.windowsSignature).trimEnd()]),
      `  Commit ${releaseLineageFile} so later releases keep loading these saves.`,
      ""].join("\n"));
    return 0;
  } catch (error) {
    printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure
      ? error.diagnostics : [diagnostic("PXCLI1231", "Release failed", options.positional[0], String(error))]);
    return 1;
  }
}
