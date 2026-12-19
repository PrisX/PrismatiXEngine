// `prismatix extension ...`: scaffolding (extension-scaffold.ts) and sharing (extension-sharing.ts).
import {diagnostic, printDiagnostics, progress} from "../cli/diagnostics.js";
import {machineOutput, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {installedStatus} from "../extension-install.js";
import {extensionCommand} from "../extension-scaffold.js";
import {extensionSharingCommand, projectlessSubcommands, sharingSubcommands} from "../extension-sharing.js";
import {JsxAuthoringFailure} from "../project/jsx.js";

export async function extensionCliCommand(options: Options): Promise<number> {
  const subcommand = options.positional[0] ?? "";
  try {
    if (sharingSubcommands.has(subcommand)) {
      let root: string | undefined;
      try { root = (await resolveProjectPath(options.values.get("project"))).root; }
      catch (error) { if (!projectlessSubcommands.has(subcommand) || options.values.has("project")) throw error; }
      const result = await extensionSharingCommand(root, options, machineOutput(), (message) =>
        progress({severity: "information", code: "PXCLI1246", message}));
      if (result.warnings !== undefined && result.warnings.length > 0)
        printDiagnostics(result.warnings.filter((item) => item.severity === "warning"));
      writeStdout(result.text);
      return result.status;
    }
    const location = await resolveProjectPath(options.values.get("project"));
    const installed = subcommand === "list" ? await installedStatus(location.root) : undefined;
    writeStdout(await extensionCommand(location.root, options, machineOutput(), installed));
    return 0;
  } catch (error) {
    // A screen or script that does not compile: its own diagnostics, with file and line.
    printDiagnostics(error instanceof JsxAuthoringFailure ? error.diagnostics :
      [diagnostic("PXCLI1245", "extension failed", options.values.get("project"),
        error instanceof Error ? error.message : String(error))]);
    return 1;
  }
}
