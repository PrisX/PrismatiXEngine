// `prismatix augment`: adds declared files to a built artifact.
import {readFile, stat} from "node:fs/promises";

import {augmentArtifact} from "../artifact-augment.js";
import {buildProgress, diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {maxDocumentBytes} from "../project/common.js";

export async function augmentCommand(options: Options): Promise<number> {
  try {
    const artifact = options.values.get("artifact");
    const manifestOption = options.values.get("manifest");
    if (artifact === undefined || manifestOption === undefined)
      throw new Error("augment requires --artifact <published-directory> and --manifest <json-file>");
    const location = await resolveProjectPath(options.positional[0]);
    const manifestPath = resolve(manifestOption);
    const info = await stat(manifestPath);
    if (!info.isFile() || info.size > maxDocumentBytes)
      throw new Error(`Augmentation manifest must be a regular file under ${maxDocumentBytes / 1024 / 1024} MiB`);
    const manifest: unknown = JSON.parse(await readFile(manifestPath, "utf8"));
    const result = await augmentArtifact({projectRoot: location.root,
      artifactRoot: resolve(artifact), manifest, manifestPath,
      onProgress: (value) => buildProgress(value.phase, value.files, undefined,
        value.bytes, value.done, undefined, value.input)});
    writeStdout(machineOutput() ? `${JSON.stringify({augmented: true, ...result})}\n`
      : `Augmented artifact: ${result.artifactRoot} (${result.added} added, ${result.replaced} replaced)\n`);
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1801", "Artifact augmentation failed",
      options.values.get("artifact"), String(error))]);
    return 1;
  }
}
