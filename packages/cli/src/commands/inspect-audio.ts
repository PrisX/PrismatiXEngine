// `prismatix inspect-audio`: the loop points the Player uses for a music file.

import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {readFileLoopPoints} from "../audio-file.js";

export async function inspectAudioCommand(options: Options): Promise<number> {
  const path = resolve(options.positional[0] ?? "");
  try {
    if (options.positional[0] === undefined) throw new Error("inspect-audio requires an audio file path");
    const loopStart = options.values.get("loop-start");
    const loopEnd = options.values.get("loop-end");
    const points = await readFileLoopPoints(path, {
      ...(loopStart === undefined ? {} : {loopStart}), ...(loopEnd === undefined ? {} : {loopEnd})});
    if (machineOutput()) {
      writeStdout(`${JSON.stringify({path, ...points})}\n`);
      return 0;
    }
    const rate = points.sampleRate === undefined ? "" : ` at ${points.sampleRate} Hz`;
    const seconds = (frames: number) => points.sampleRate ? ` (${(frames / points.sampleRate).toFixed(3)}s)` : "";
    writeStdout([
      `${points.format}${rate}${points.frames === undefined ? "" : `, ${points.frames} samples${seconds(points.frames)}`}`,
      `Loop start: ${points.start}${seconds(points.start)} from ${points.from.start}`,
      `Loop end: ${points.end === null ? "end of file" : `${points.end}${seconds(points.end)}`} from ${points.from.end}`,
      ...Object.entries(points.tags).map(([name, value]) => `  comment ${name}: ${value}`),
      ...(points.smpl === undefined ? [] : [`  smpl loop: ${points.smpl.start}..${points.smpl.end}`]),
      "",
    ].join("\n"));
    return 0;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1402", "Audio inspection failed", path, String(error))]);
    return 1;
  }
}
