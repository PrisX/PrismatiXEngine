// `prismatix build`: a distribution for this computer, or only the compiled artifact.
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {buildProject, transcodeToolFor} from "../project/build.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {PackagerFailure} from "../project/native.js";
import {packProject} from "../project/pack.js";

export async function buildCommand(options: Options): Promise<number> {
  if (!options.flags.has("artifact-only")) {
    try {
      const packaged = await packProject(options);
      writeStdout(machineOutput() ? `${JSON.stringify({built: true, distribution: true, ...packaged})}\n` : `Built playable game: ${packaged.output}\n`);
      return 0;
    } catch (error) {
      printDiagnostics(error instanceof PackagerFailure || error instanceof JsxAuthoringFailure
        ? error.diagnostics : [diagnostic("PXCLI1101", "Build failed", options.positional[0], String(error))]);
      return 1;
    }
  }
  try {
    // --provisional-ids: a Preview build of a Story whose new lines have no
    // saved ID yet; pack refuses the artifact it writes.
    const built = await buildProject(options.positional[0], options.values.get("output"),
      undefined, options.values.get("ui-registry"), options.values.get("runtime"),
      undefined, undefined, undefined, transcodeToolFor(options), false, false,
      options.flags.has("provisional-ids"), options.flags.has("placeholder-images"), options.flags.has("pseudo-localize"));
    writeStdout(machineOutput() ? `${JSON.stringify({built: true, output: built.output,
      runtimeIr: built.artifact.runtimeIrPath, sourceMap: built.artifact.sourceMapPath})}\n` : `Built Runtime artifact: ${built.output}\n`);
    return 0;
  } catch (error) {
    if (error instanceof JsxAuthoringFailure) {
      printDiagnostics(error.diagnostics);
      return 1;
    }
    printDiagnostics([diagnostic("PXCLI1101", "Build failed", options.positional[0], String(error))]);
    return 1;
  }
}
