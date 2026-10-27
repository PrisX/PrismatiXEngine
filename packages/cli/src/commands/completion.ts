// `prismatix completion <shell>`: prints a completion script for the shell.
import {completionScript, type Shell} from "../cli/completion.js";
import {writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";

export async function completionCommand(options: Options): Promise<number> {
  writeStdout(completionScript(options.positional[0] as Shell));
  return 0;
}
