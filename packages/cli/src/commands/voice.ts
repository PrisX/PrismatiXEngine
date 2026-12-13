// `prismatix voice`: the voice workflow by line ID. script writes what each
// voice actor records (CSV, or a page to print) with the file name each line
// expects; check compares the recorded files with the lines: missing,
// orphaned and duplicate files, and recordings that are silent, clip, or
// have another sample rate than the rest.
//
// The Player binds a file to a line by its name: Content/Audio/Voice/<line
// ID>.ogg (or .wav, .mp3) for the game's own language, and
// Content/Audio/Voice/<locale>/<line ID>.ogg for a language's own voice set,
// which falls back to the first set line by line.
import {readdir, readFile, stat} from "node:fs/promises";
import {mkdir, writeFile} from "node:fs/promises";
import {dirname, extname, join} from "node:path";
import {
  type AuthoringDiagnostic, localeUnits, splitStoryText, type TranslationUnit, visibleText,
} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, resolvePath as resolve, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {projectFile} from "../project/common.js";
import {
  type LocalizationProject, LocalizationRefusal, loadLocalizationProject, readLocaleFiles, stableIdWarning,
} from "../l10n/project.js";

export const voiceFolder = "Content/Audio/Voice";
export const voiceExtensions = [".ogg", ".opus", ".wav", ".mp3"] as const;

interface VoiceLine {
  readonly unit: TranslationUnit;
  readonly character: string;
  readonly speaker: string;
  /** The text to read, in the set's language. */
  readonly text: string;
  readonly notes: string;
  /** The file the line plays: its own voice= file, else <folder>/<line ID>.ogg. */
  readonly file: string;
  readonly explicit: boolean;
}

/** `; voice: ...` comments right above a line: how to read it. */
function directionNotes(source: string | undefined, line: number): string {
  if (source === undefined) return "";
  const lines = source.split(/\r?\n/u);
  const notes: string[] = [];
  for (let index = line - 2; index >= 0; index -= 1) {
    const text = lines[index]!.trim();
    if (!text.startsWith(";")) break;
    const match = /^;\s*voice\s*:\s*(.*)$/iu.exec(text);
    if (match !== null) notes.unshift(match[1]!.trim());
  }
  return notes.join(" ");
}

function setFolder(project: LocalizationProject, locale: string | undefined): string {
  return locale === undefined || locale === project.defaultLocale ? voiceFolder : `${voiceFolder}/${locale}`;
}

async function voiceLines(project: LocalizationProject, locale: string | undefined, narration: boolean): Promise<VoiceLine[]> {
  const program = project.artifact.localeArtifacts[project.defaultLocale] ??
    {runtimeIr: project.artifact.runtimeIr, sourceMap: project.artifact.sourceMap};
  const operations = new Map(program.runtimeIr.operations.map((operation) => [operation.sourceId, operation]));
  const translations = locale === undefined || locale === project.defaultLocale ? undefined
    : new Map(localeUnits(project.units, await readLocaleFiles(project, locale))
      .map((entry) => [entry.unit.id, entry.translation]));
  const folder = setFolder(project, locale);
  const lines: VoiceLine[] = [];
  for (const unit of project.units) {
    if (unit.kind !== "dialogue" && !(narration && unit.kind === "narration")) continue;
    const args = operations.get(unit.id)?.arguments ?? {};
    const translated = translations?.get(unit.id);
    const text = visibleText(translated === undefined ? unit.pieces : splitStoryText(translated)).trim();
    const face = args.face === undefined || args.face === "" ? "" : `(${args.face})`;
    const notes = [directionNotes(project.loaded.sourceFiles[unit.file], unit.line), face].filter(Boolean).join(" ");
    const own = args.voice ?? "";
    lines.push({unit, character: args.character ?? "", speaker: unit.speaker ?? "", text, notes,
      file: own !== "" ? (own.includes("/") ? own : `${voiceFolder}/${own}`) : `${folder}/${unit.id}.ogg`,
      explicit: own !== ""});
  }
  return lines;
}

function csvField(value: string): string {
  return /[",\r\n]/u.test(value) ? `"${value.replaceAll("\"", "\"\"")}"` : value;
}

const htmlEscape = (value: string): string => value.replaceAll("&", "&amp;").replaceAll("<", "&lt;")
  .replaceAll(">", "&gt;").replaceAll("\"", "&quot;");

function scriptHtml(title: string, lines: readonly VoiceLine[], recorded: ReadonlySet<string>): string {
  const characters = new Map<string, VoiceLine[]>();
  for (const line of lines) {
    const key = line.speaker || line.character || "Narration";
    characters.set(key, [...characters.get(key) ?? [], line]);
  }
  const sections = [...characters].map(([name, list]) => `<section>
<h2>${htmlEscape(name)} <small>${list.length} line(s)</small></h2>
<table>
<thead><tr><th>#</th><th>Line</th><th>Before</th><th>Notes</th><th>File</th><th>✓</th></tr></thead>
<tbody>
${list.map((line, index) => `<tr><td>${index + 1}</td><td class="text">${htmlEscape(line.text)}</td>` +
    `<td class="context">${htmlEscape(line.unit.before ?? "")}</td><td>${htmlEscape(line.notes)}</td>` +
    `<td class="file">${htmlEscape(line.file.slice(line.file.lastIndexOf("/") + 1))}<br><span>${
      htmlEscape(`${line.unit.file}:${line.unit.line}`)}</span></td>` +
    `<td>${recorded.has(line.file) ? "✓" : "☐"}</td></tr>`).join("\n")}
</tbody>
</table>
</section>`).join("\n");
  return `<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>${htmlEscape(title)}</title>
<style>
body{font:14px/1.5 system-ui,sans-serif;margin:24px;color:#111}
h1{font-size:22px}h2{font-size:18px;margin-top:32px}h2 small{font-weight:normal;color:#666}
table{border-collapse:collapse;width:100%}th,td{border:1px solid #bbb;padding:6px 8px;vertical-align:top;text-align:left}
th{background:#eee}td.text{font-size:16px;width:38%}td.context{color:#555;width:22%}td.file{font-family:monospace;font-size:12px}
td.file span{color:#777}section{break-before:page}section:first-of-type{break-before:auto}
@media print{body{margin:0}th{background:#ddd}}
</style></head>
<body><h1>${htmlEscape(title)}</h1>
${sections}
</body></html>
`;
}

async function listAudio(root: string, folder: string): Promise<string[]> {
  try {
    const entries = await readdir(projectFile(root, folder), {withFileTypes: true});
    return entries.filter((entry) => entry.isFile() &&
      (voiceExtensions as readonly string[]).includes(extname(entry.name).toLowerCase()))
      .map((entry) => `${folder}/${entry.name}`);
  } catch { return []; }
}

/** The recorded file of a line: <line ID> with any voice extension. */
function recordedFiles(lines: readonly VoiceLine[], audio: readonly string[]): Set<string> {
  const present = new Set(audio.map((path) => path.toLowerCase()));
  const found = new Set<string>();
  for (const line of lines) {
    if (line.explicit) {
      if (present.has(line.file.toLowerCase())) found.add(line.file);
      continue;
    }
    const base = line.file.slice(0, -extname(line.file).length);
    if (voiceExtensions.some((extension) => present.has(`${base}${extension}`.toLowerCase()))) found.add(line.file);
  }
  return found;
}

async function scriptCommand(options: Options): Promise<number> {
  const project = await loadLocalizationProject(options.values.get("project"));
  const locale = options.values.get("locale");
  if (locale !== undefined && !project.supportedLocales.includes(locale))
    throw new LocalizationRefusal("PXCLI1705", `The project does not list ${locale} in supportedLocales`,
      `Add it first: prismatix l10n add ${locale}`);
  const character = options.values.get("character");
  const all = await voiceLines(project, locale, options.flags.has("narration"));
  const lines = character === undefined ? all : all.filter((line) =>
    line.character === character || line.speaker === character);
  const format = options.values.get("format") ?? (/\.html?$/iu.test(options.values.get("output") ?? "") ? "html" : "csv");
  const output = options.values.get("output") === undefined
    ? join(project.root, "translations", `voice-script${locale === undefined ? "" : `.${locale}`}${
      character === undefined ? "" : `.${character}`}.${format === "html" ? "html" : "csv"}`)
    : resolve(options.values.get("output")!);
  const recorded = recordedFiles(lines, await listAudio(project.root, setFolder(project, locale)));
  const title = `${String((project.artifact.project as {name?: unknown}).name ?? "Voice script")} — voice script` +
    `${locale === undefined ? "" : ` (${locale})`}${character === undefined ? "" : ` — ${character}`}`;
  const text = format === "html" ? scriptHtml(title, lines, recorded)
    : `﻿${["character,speaker,id,file,line,text,notes,before,voice_file,recorded",
      ...lines.map((line) => [line.character, line.speaker, line.unit.id, line.unit.file, String(line.unit.line), line.text,
        line.notes, line.unit.before ?? "", line.file, recorded.has(line.file) ? "yes" : ""].map(csvField).join(","))]
      .join("\r\n")}\r\n`;
  await mkdir(dirname(output), {recursive: true});
  await writeFile(output, text, "utf8");
  const warning = stableIdWarning(project);
  if (warning !== undefined) printDiagnostics([warning]);
  const characters = [...new Set(lines.map((line) => line.character || line.speaker))];
  const result = {script: output, format, locale: locale ?? project.defaultLocale, lines: lines.length,
    recorded: recorded.size, characters};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else writeStdout(`Wrote ${lines.length} line(s) for ${characters.length} character(s) to ${output} ` +
    `(${recorded.size} recorded)\n`);
  return 0;
}

// ---------------------------------------------------------------------------
// Recordings

export interface AudioFacts {
  readonly sampleRate?: number;
  readonly channels?: number;
  readonly seconds?: number;
  /** Peak level in dBFS (PCM WAV only). */
  readonly peakDb?: number;
  /** Samples at full scale in runs of three or more (PCM WAV only). */
  readonly clippedRuns?: number;
  readonly leadingSilenceSeconds?: number;
  readonly trailingSilenceSeconds?: number;
}

/** What a recording's header (and, for PCM WAV, its samples) says, without decoding compressed audio. */
export function audioFacts(bytes: Uint8Array, extension: string): AudioFacts | undefined {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const ascii = (at: number, length: number): string => String.fromCharCode(...bytes.subarray(at, at + length));
  if (extension === ".wav") {
    if (bytes.length < 12 || ascii(0, 4) !== "RIFF" || ascii(8, 4) !== "WAVE") return undefined;
    let format = 0;
    let channels = 0;
    let sampleRate = 0;
    let bits = 0;
    let data: Uint8Array | undefined;
    for (let at = 12; at + 8 <= bytes.length;) {
      const id = ascii(at, 4);
      const size = view.getUint32(at + 4, true);
      const body = at + 8;
      if (id === "fmt " && size >= 16) {
        format = view.getUint16(body, true);
        channels = view.getUint16(body + 2, true);
        sampleRate = view.getUint32(body + 4, true);
        bits = view.getUint16(body + 14, true);
        if (format === 0xfffe && size >= 26) format = view.getUint16(body + 24, true);
      } else if (id === "data") data = bytes.subarray(body, Math.min(bytes.length, body + size));
      at = body + size + (size & 1);
    }
    if (sampleRate === 0 || channels === 0) return undefined;
    const facts: AudioFacts = {sampleRate, channels};
    if (data === undefined || !((format === 1 && (bits === 16 || bits === 24)) || (format === 3 && bits === 32)))
      return facts;
    const bytesPerSample = bits / 8;
    const frames = Math.floor(data.length / (bytesPerSample * channels));
    const sample = (index: number): number => {
      const at = data!.byteOffset + index * bytesPerSample;
      const samples = new DataView(data!.buffer);
      if (format === 3) return samples.getFloat32(at, true);
      if (bits === 16) return samples.getInt16(at, true) / 32768;
      const value = samples.getUint8(at) | (samples.getUint8(at + 1) << 8) | (samples.getInt8(at + 2) << 16);
      return value / 8388608;
    };
    let peak = 0;
    let clippedRuns = 0;
    let run = 0;
    const silence = 10 ** (-50 / 20);
    let first = -1;
    let last = -1;
    for (let frame = 0; frame < frames; frame += 1) {
      let loudest = 0;
      for (let channel = 0; channel < channels; channel += 1)
        loudest = Math.max(loudest, Math.abs(sample(frame * channels + channel)));
      peak = Math.max(peak, loudest);
      if (loudest >= 0.999) {
        run += 1;
        if (run === 3) clippedRuns += 1;
      } else run = 0;
      if (loudest > silence) {
        if (first < 0) first = frame;
        last = frame;
      }
    }
    return {...facts, seconds: frames / sampleRate, peakDb: peak === 0 ? -Infinity : 20 * Math.log10(peak), clippedRuns,
      leadingSilenceSeconds: (first < 0 ? frames : first) / sampleRate,
      trailingSilenceSeconds: (first < 0 ? 0 : frames - 1 - last) / sampleRate};
  }
  if (extension === ".ogg" || extension === ".opus") {
    if (bytes.length < 64 || ascii(0, 4) !== "OggS") return undefined;
    const segments = bytes[26]!;
    const packet = 27 + segments;
    if (ascii(packet + 1, 6) === "vorbis" && bytes[packet] === 1)
      return {channels: bytes[packet + 11]!, sampleRate: view.getUint32(packet + 12, true)};
    if (ascii(packet, 8) === "OpusHead")
      return {channels: bytes[packet + 9]!, sampleRate: view.getUint32(packet + 12, true) || 48000};
    return undefined;
  }
  if (extension === ".mp3") return {};
  return undefined;
}

interface VoiceProblem {
  readonly file: string;
  readonly kind: "unreadable" | "silent" | "clipping" | "sampleRate" | "leadingSilence" | "trailingSilence";
  readonly message: string;
}

async function checkCommand(options: Options): Promise<number> {
  const project = await loadLocalizationProject(options.values.get("project"));
  const requested = options.values.get("locale");
  const locales = requested === undefined ? project.supportedLocales : [requested];
  if (requested !== undefined && !project.supportedLocales.includes(requested))
    throw new LocalizationRefusal("PXCLI1705", `The project does not list ${requested} in supportedLocales`,
      `Add it first: prismatix l10n add ${requested}`);
  const requireAll = options.flags.has("all");
  const sets = [];
  const diagnostics: AuthoringDiagnostic[] = [];
  let failing = false;
  for (const locale of locales) {
    const folder = setFolder(project, locale);
    const isSource = locale === project.defaultLocale;
    const audio = await listAudio(project.root, folder);
    // Another language's set need not exist: its lines fall back to the first set.
    if (!isSource && audio.length === 0 && requested === undefined) continue;
    const lines = await voiceLines(project, locale, true);
    const ownFiles = lines.filter((line) => line.explicit).map((line) => line.file.toLowerCase());
    const recorded = recordedFiles(lines, isSource ? [...audio, ...await (async () => {
      // A line's own voice= file may live anywhere under the voice folder.
      const folders = new Set(lines.filter((line) => line.explicit).map((line) => dirname(line.file)));
      const lists = await Promise.all([...folders].filter((path) => path !== folder)
        .map((path) => listAudio(project.root, path)));
      return lists.flat();
    })()] : audio);
    // Voiced characters: those with a recorded line (or every speaking line with --all).
    const voiced = new Set(lines.filter((line) => recorded.has(line.file)).map((line) => line.character || line.speaker));
    const expected = lines.filter((line) => line.unit.kind === "dialogue" || recorded.has(line.file))
      .filter((line) => requireAll || line.explicit || voiced.has(line.character || line.speaker));
    const missing = expected.filter((line) => !recorded.has(line.file)).map((line) => ({id: line.unit.id,
      character: line.character || line.speaker, file: line.file, source: `${line.unit.file}:${line.unit.line}`}));
    const ids = new Set(project.units.map((unit) => unit.id));
    const stems = new Map<string, string[]>();
    for (const path of audio) {
      const name = path.slice(path.lastIndexOf("/") + 1);
      const stem = name.slice(0, -extname(name).length);
      stems.set(stem, [...stems.get(stem) ?? [], path]);
    }
    const orphaned = audio.filter((path) => {
      const name = path.slice(path.lastIndexOf("/") + 1);
      return !ids.has(name.slice(0, -extname(name).length)) && !ownFiles.includes(path.toLowerCase());
    });
    const duplicates = [...stems].filter(([stem, files]) => files.length > 1 && ids.has(stem))
      .map(([id, files]) => ({id, files}));
    const shared = new Map<string, string[]>();
    for (const line of lines.filter((item) => item.explicit))
      shared.set(line.file, [...shared.get(line.file) ?? [], line.unit.id]);
    for (const [file, list] of shared) if (list.length > 1) duplicates.push({id: list.join(","), files: [file]});
    // Recordings: unreadable, silent, clipping, odd sample rates.
    const problems: VoiceProblem[] = [];
    const rates = new Map<number, number>();
    const facts = new Map<string, AudioFacts>();
    for (const path of audio) {
      const absolute = projectFile(project.root, path);
      const size = (await stat(absolute)).size;
      const bytes = size > 256 * 1024 * 1024 ? new Uint8Array() : new Uint8Array(await readFile(absolute));
      const found = audioFacts(bytes, extname(path).toLowerCase());
      if (found === undefined) {
        problems.push({file: path, kind: "unreadable", message: "not a WAV, Ogg Vorbis, Opus or MP3 file the Player can play"});
        continue;
      }
      facts.set(path, found);
      if (found.sampleRate !== undefined) rates.set(found.sampleRate, (rates.get(found.sampleRate) ?? 0) + 1);
    }
    const usual = [...rates].sort((a, b) => b[1] - a[1])[0]?.[0];
    for (const [path, found] of facts) {
      if (found.sampleRate !== undefined && (found.sampleRate < 22050 || (usual !== undefined && found.sampleRate !== usual)))
        problems.push({file: path, kind: "sampleRate", message: found.sampleRate < 22050
          ? `${found.sampleRate} Hz is too low for voice (use 44100 or 48000 Hz)`
          : `${found.sampleRate} Hz, while most recordings are ${usual} Hz`});
      if (found.peakDb !== undefined && found.peakDb < -45)
        problems.push({file: path, kind: "silent", message: found.peakDb === -Infinity ? "the recording is silent"
          : `the loudest moment is ${found.peakDb.toFixed(1)} dBFS: nearly silent`});
      if ((found.clippedRuns ?? 0) > 0)
        problems.push({file: path, kind: "clipping", message: `${found.clippedRuns} place(s) at full scale: the recording clips`});
      if ((found.leadingSilenceSeconds ?? 0) > 1.5 && (found.peakDb ?? -Infinity) >= -45)
        problems.push({file: path, kind: "leadingSilence",
          message: `${found.leadingSilenceSeconds!.toFixed(1)} s of silence before the line starts`});
      if ((found.trailingSilenceSeconds ?? 0) > 2 && (found.peakDb ?? -Infinity) >= -45)
        problems.push({file: path, kind: "trailingSilence",
          message: `${found.trailingSilenceSeconds!.toFixed(1)} s of silence after the line ends`});
    }
    if (orphaned.length > 0 || duplicates.length > 0 || problems.length > 0) failing = true;
    for (const path of orphaned)
      diagnostics.push({...diagnostic("PXCLI1711", `${path} belongs to no line`, path,
        "Rename it to the line ID it records (prismatix voice script lists them), or delete it"), severity: "warning"});
    for (const duplicate of duplicates)
      diagnostics.push({...diagnostic("PXCLI1712", `${duplicate.id} has more than one recording: ${duplicate.files.join(", ")}`,
        duplicate.files[0], "Keep one file per line; the Player plays .ogg first, then .opus, .wav and .mp3"),
      severity: "warning"});
    for (const problem of problems)
      diagnostics.push({...diagnostic("PXCLI1713", `${problem.file}: ${problem.message}`, problem.file,
        problem.kind === "sampleRate" ? "Export every recording at one sample rate (44100 or 48000 Hz)"
          : problem.kind === "clipping" ? "Record again at a lower input level, or lower the gain before exporting"
            : problem.kind === "unreadable" ? "Export it again as Ogg Vorbis or WAV"
              : "Trim or record the line again"), severity: "warning"});
    if (missing.length > 0 && requireAll) failing = true;
    sets.push({locale, folder, fallback: isSource ? null : voiceFolder, lines: lines.length,
      expected: expected.length, recorded: expected.length - missing.length, missing, orphaned, duplicates, problems,
      sampleRates: Object.fromEntries([...rates].map(([rate, count]) => [String(rate), count]))});
  }
  const warning = stableIdWarning(project);
  if (warning !== undefined) diagnostics.push(warning);
  printDiagnostics(diagnostics);
  const result = {sourceLocale: project.defaultLocale, sets};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else if (sets.length === 0) writeStdout(`No recordings in ${voiceFolder} yet; prismatix voice script lists the files to record\n`);
  else for (const set of sets)
    writeStdout(`${set.folder}${set.locale === project.defaultLocale ? "" : ` (${set.locale})`}: ${set.recorded}/` +
      `${set.expected} voiced lines recorded, ${set.missing.length} missing, ${set.orphaned.length} orphaned, ` +
      `${set.duplicates.length} duplicate, ${set.problems.length} problem(s)\n` +
      set.missing.slice(0, 20).map((line) => `  missing ${line.file} (${line.character}, ${line.source})\n`).join("") +
      (set.missing.length > 20 ? `  … ${set.missing.length - 20} more (--json lists them all)\n` : ""));
  return failing ? 1 : 0;
}

export async function voiceCommand(options: Options): Promise<number> {
  const subcommand = options.positional[0];
  try {
    switch (subcommand) {
      case "script": return await scriptCommand(options);
      case "check": return await checkCommand(options);
      default:
        printDiagnostics([diagnostic("PXCLI0001", `Unknown voice subcommand ${subcommand ?? ""}`)]);
        return 2;
    }
  } catch (error) {
    if (error instanceof LocalizationRefusal) {
      const extra = (error as LocalizationRefusal & {diagnostics?: AuthoringDiagnostic[]}).diagnostics ?? [];
      printDiagnostics([...extra, diagnostic(error.code, error.message, error.path, error.hint)]);
      return 1;
    }
    throw error;
  }
}



