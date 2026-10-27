// `prismatix eject ui <route>`: copies a built-in screen into the project as TSX.
import {existsSync} from "node:fs";
import {dirname, join} from "node:path";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {resolveProjectPath} from "../cli/project-path.js";
import {builtinRoutes, ejectBuiltinUi} from "../eject.js";
import {runtimeOptions} from "../project/native.js";
import {discoverRuntimeTool} from "../runtime-discovery.js";

// The built-in screens ship beside the Player as share/PrismatiX/BuiltinUI
// (installed) or BuiltinUI (an Engine build directory).
export async function builtinUiDirectory(options: Options): Promise<string> {
  const player = await discoverRuntimeTool("player", runtimeOptions(options));
  const base = dirname(player.path);
  const candidates = [join(base, "BuiltinUI"), join(base, "..", "share", "PrismatiX", "BuiltinUI"),
    join(base, "share", "PrismatiX", "BuiltinUI")];
  const found = candidates.find((candidate) => existsSync(join(candidate, "title.pxui")));
  if (found === undefined)
    throw new Error(`The selected Runtime has no built-in screens beside ${player.path}; ` +
      "rebuild PrismatiXBuiltinUiScreens or choose another --runtime");
  return found;
}

export async function ejectCommand(options: Options): Promise<number> {
  try {
    const location = await resolveProjectPath(options.values.get("project"));
    const requested = options.positional[1]!;
    const routes = requested === "all" ? [...builtinRoutes] : [requested];
    const result = await ejectBuiltinUi(location.root, routes, await builtinUiDirectory(options),
      options.flags.has("force"));
    writeStdout(machineOutput() ? `${JSON.stringify({ejected: routes, ...result})}\n`
      : [...result.created.map((path) => `Created ${path}`),
        ...result.registered.map((route) => `Registered uiEntryPoints.${route}`), ""].join("\n"));
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1250", "eject failed", options.values.get("project"), String(error))]);
    return 1;
  }
}
