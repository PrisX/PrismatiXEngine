// `prismatix l10n`: translation by line ID. add sets up a language, export
// writes the lines for translators (CSV, XLIFF 2.0 or 1.2), import checks a
// translated file and stores it in Content/Localization/<locale>.json,
// status counts what is translated, stale and missing.
import {mkdir, readFile, writeFile} from "node:fs/promises";
import {dirname, extname, join, relative} from "node:path";
import {
  type AuthoringDiagnostic, compileTranslation, joinStoryText, type LocaleStatus, localeStatus, localeUnits,
  readTranslationCsv, readXliff, type TranslationEntry, type TranslationRecord, type TranslationRecordEntry,
  translationSourceHash, type TranslationUnit, writeTranslationCsv, writeXliff12, writeXliff2,
} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, resolvePath as resolve, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {cliVersion} from "../cli/version.js";
import {object, projectFile} from "../project/common.js";
import {
  type LocalizationProject, LocalizationRefusal, loadLocalizationProject, localeDocumentPath, readLocaleFiles,
  stableIdWarning, targetLocale, translationRecordPath,
} from "../l10n/project.js";

export const translationFormats = ["csv", "xliff", "xliff2"] as const;
type TranslationFormat = (typeof translationFormats)[number];

const formatExtension: Readonly<Record<TranslationFormat, string>> = {csv: ".csv", xliff: ".xlf", xliff2: ".xlf"};

function formatOf(requested: string | undefined, path: string | undefined): TranslationFormat {
  if (requested !== undefined) return requested as TranslationFormat;
  const extension = path === undefined ? "" : extname(path).toLowerCase();
  return extension === ".xlf" || extension === ".xliff" ? "xliff" : "csv";
}

async function writeJson(path: string, value: unknown): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, `${JSON.stringify(value, null, 2)}\n`, "utf8");
}

function relativeTo(project: LocalizationProject, path: string): string {
  return relative(project.root, path).split("\\").join("/");
}

/** A locale tag: a language and optional script, region or variant (BCP 47). */
const localeTag = /^[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})*$/u;

async function add(options: Options): Promise<number> {
  const locale = options.positional[1]!;
  if (!localeTag.test(locale)) {
    printDiagnostics([diagnostic("PXCLI1705", `${locale} is not a language tag`, undefined,
      "Use a tag such as ja, fr, zh-TW or pt-BR")]);
    return 2;
  }
  const project = await loadLocalizationProject(options.values.get("project"));
  const written: string[] = [];
  const manifestPath = project.loaded.projectPath;
  const manifest = JSON.parse((await readFile(manifestPath, "utf8")).replace(/^\uFEFF/u, "")) as Record<string, unknown>;
  const listed = Array.isArray(manifest.supportedLocales) ? manifest.supportedLocales as string[] : [project.defaultLocale];
  if (!listed.includes(locale)) {
    manifest.supportedLocales = [...listed, locale];
    await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`, "utf8");
    written.push(relativeTo(project, manifestPath));
  }
  const documentPath = projectFile(project.root, localeDocumentPath(locale));
  const files = await readLocaleFiles(project, locale);
  if (files.document === undefined) {
    // The source language's fonts until prismatix add fonts adds the new
    // one's own: a locale without a fontChain draws its captions with none.
    const sourceFonts = object(project.loaded.locales[project.defaultLocale])?.fontChain;
    const fontChain = Array.isArray(sourceFonts) ? sourceFonts.filter((path): path is string => typeof path === "string") : [];
    await writeJson(documentPath, {format: "PrismatiXLocale", schemaRevision: 1, locale,
      ...(fontChain.length === 0 ? {} : {fontChain}), strings: {}});
    written.push(localeDocumentPath(locale));
  }
  // Scenes play the source Story in the new language too: its lines are
  // translated by ID in the locale's strings.
  const indexPath = project.loaded.storyIndexSource === undefined ? undefined
    : projectFile(project.root, (object(project.loaded.project)?.storyIndex as string | undefined) ?? "Story/story.pxindex");
  if (indexPath !== undefined) {
    try {
      const index = JSON.parse((await readFile(indexPath, "utf8")).replace(/^\uFEFF/u, "")) as {scenes?: {sources?: Record<string, string>}[]};
      let changed = false;
      for (const scene of index.scenes ?? []) {
        const source = scene.sources?.[project.defaultLocale];
        if (scene.sources !== undefined && source !== undefined && scene.sources[locale] === undefined) {
          scene.sources[locale] = source;
          changed = true;
        }
      }
      if (changed) {
        await writeJson(indexPath, index);
        written.push(relativeTo(project, indexPath));
      }
    } catch { /* No index to extend: every locale plays the one Story. */ }
  }
  const result = {added: locale, sourceLocale: project.defaultLocale, written};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else writeStdout(written.length === 0 ? `${locale} is already set up\n`
    : `Added ${locale}: ${written.join(", ")}\nNext: prismatix add fonts (if the language needs other glyphs), then ` +
      `prismatix l10n export --locale ${locale}\n`);
  return 0;
}

function changedFilter(only: string | undefined) {
  return (entry: ReturnType<typeof localeUnits>[number]): boolean =>
    only === undefined || only === "all" ? true
      : only === "missing" ? entry.state !== "translated"
        : entry.state !== "translated" || entry.changedSinceExport;
}

async function exportCommand(options: Options): Promise<number> {
  const project = await loadLocalizationProject(options.values.get("project"));
  const locale = targetLocale(project, options.values.get("locale"));
  const files = await readLocaleFiles(project, locale);
  const requestedOutput = options.values.get("output");
  const format = formatOf(options.values.get("format"), requestedOutput);
  const output = requestedOutput === undefined
    ? join(project.root, "translations", `${locale}${format === "xliff2" ? ".xliff2" : ""}${formatExtension[format]}`)
    : resolve(requestedOutput);
  const all = localeUnits(project.units, files);
  const entries = all.filter(changedFilter(options.values.get("only")));
  const text = format === "csv" ? writeTranslationCsv(entries)
    : (format === "xliff" ? writeXliff12 : writeXliff2)(entries,
      {sourceLocale: project.defaultLocale, targetLocale: locale, tool: `prismatix ${cliVersion}`});
  await mkdir(dirname(output), {recursive: true});
  await writeFile(output, text, "utf8");
  // What the translator got: the next export marks what changed since.
  // --no-record leaves that record alone (an editor exporting for itself).
  const recorded = !options.flags.has("no-record");
  if (recorded) {
    const record: TranslationRecord = {...files.record,
      lastExport: {at: new Date().toISOString(), sources: Object.fromEntries(project.units.map((unit) =>
        [unit.id, unit.sourceHash]))}};
    await writeJson(projectFile(project.root, translationRecordPath(locale)), record);
  }
  const warning = stableIdWarning(project);
  if (warning !== undefined) printDiagnostics([warning]);
  const count = (state: string) => entries.filter((entry) => entry.state === state).length;
  const result = {exported: output, recorded, locale, sourceLocale: project.defaultLocale, format, units: entries.length,
    translated: count("translated"), stale: count("stale"), missing: count("missing"),
    changedSinceLastExport: entries.filter((entry) => entry.changedSinceExport).length};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else writeStdout(`Wrote ${entries.length} line(s) for ${locale} to ${output}: ${result.missing} to translate, ` +
    `${result.stale} to review, ${result.translated} done\n`);
  return 0;
}

/**
 * `l10n units`: every unit of a language with its source, translation and
 * state, as JSON on stdout. Reads only: no file is written, and the record
 * of the last export is left as it is (for an editor's translation view).
 */
async function unitsCommand(options: Options): Promise<number> {
  const project = await loadLocalizationProject(options.values.get("project"));
  const locale = targetLocale(project, options.values.get("locale"));
  const files = await readLocaleFiles(project, locale);
  const entries = localeUnits(project.units, files).filter(changedFilter(options.values.get("only")));
  const units = entries.map((entry) => ({
    id: entry.unit.id, kind: entry.unit.kind, file: entry.unit.file, line: entry.unit.line,
    ...(entry.unit.speaker === undefined ? {} : {speaker: entry.unit.speaker}),
    ...(entry.unit.group === undefined ? {} : {group: entry.unit.group}),
    source: joinStoryText(entry.unit.pieces, "display"),
    ...(entry.unit.before === undefined ? {} : {before: entry.unit.before}),
    ...(entry.unit.after === undefined ? {} : {after: entry.unit.after}),
    ...(entry.unit.maxCharacters === undefined ? {} : {maxCharacters: entry.unit.maxCharacters}),
    state: entry.state, ...(entry.translation === undefined ? {} : {translation: entry.translation}),
    ...(entry.previousSource === undefined ? {} : {previousSource: entry.previousSource}),
    changedSinceExport: entry.changedSinceExport,
    ...(entry.movedFrom === undefined ? {} : {movedFrom: entry.movedFrom}),
  }));
  const warning = stableIdWarning(project);
  if (warning !== undefined) printDiagnostics([warning]);
  writeStdout(`${JSON.stringify({locale, sourceLocale: project.defaultLocale, provisionalIds: project.provisionalIds, units})}\n`);
  return 0;
}

interface ImportProblem extends AuthoringDiagnostic {
  readonly id?: string;
}

function readTranslations(path: string, text: string): {entries: readonly TranslationEntry[]; locale?: string} {
  const trimmed = text.replace(/^\uFEFF/u, "").trimStart();
  if (trimmed.startsWith("<")) {
    const read = readXliff(text);
    return {entries: read.entries, ...(read.targetLocale === undefined ? {} : {locale: read.targetLocale})};
  }
  if (/\.xlf$|\.xliff$/iu.test(path)) throw new Error("the file is not XLIFF");
  return {entries: readTranslationCsv(text)};
}

async function importCommand(options: Options): Promise<number> {
  const file = resolve(options.positional[1]!);
  const project = await loadLocalizationProject(options.values.get("project"));
  let read: {entries: readonly TranslationEntry[]; locale?: string};
  try { read = readTranslations(file, await readFile(file, "utf8")); }
  catch (error) {
    throw new LocalizationRefusal("PXCLI1704", `${file} cannot be read: ${(error as Error).message}`,
      "Import a file prismatix l10n export wrote (CSV, XLIFF 2.0 or 1.2), saved by the translator's tool");
  }
  const requested = options.values.get("locale");
  if (requested !== undefined && read.locale !== undefined && read.locale !== requested)
    throw new LocalizationRefusal("PXCLI1705", `The file is for ${read.locale}, not ${requested}`,
      `Import it with --locale ${read.locale}, or pick the ${requested} file`);
  const locale = targetLocale(project, requested ?? read.locale);
  const files = await readLocaleFiles(project, locale);
  const current = new Map(localeUnits(project.units, files).map((entry) => [entry.unit.id, entry]));
  const units = new Map(project.units.map((unit) => [unit.id, unit]));
  const bySource = new Map<string, TranslationUnit[]>();
  for (const unit of project.units) {
    const display = joinStoryText(unit.pieces, "display");
    bySource.set(display, [...bySource.get(display) ?? [], unit]);
  }
  const problems: ImportProblem[] = [];
  const strings: Record<string, unknown> = {...files.strings};
  const recordUnits: Record<string, TranslationRecordEntry> = {...files.record.units};
  const seen = new Set<string>();
  let imported = 0;
  let unchanged = 0;
  let empty = 0;
  let moved = 0;
  let rejected = 0;
  let cleared = 0;
  const clearEmpty = options.flags.has("clear-empty");
  const at = (entry: TranslationEntry): string => `${entry.id}${entry.file === undefined ? "" : ` (${entry.file}${
    entry.line === undefined ? "" : `:${entry.line}`})`}`;
  for (const entry of read.entries) {
    if (entry.id === "") continue;
    let unit = units.get(entry.id);
    // A line whose ID changed (it moved in a Story without written IDs):
    // the same source text finds it.
    if (unit === undefined && entry.source !== undefined) {
      const candidates = bySource.get(entry.source) ?? [];
      if (candidates.length === 1 && !units.has(entry.id)) {
        unit = candidates[0]!;
        moved += 1;
        problems.push({...diagnostic("PXCLI1708", `${at(entry)} has a new ID, ${unit.id}: the line moved; ` +
          "its translation goes to the new ID", file, "Nothing to do; run prismatix ids --sync --write so IDs stay put"),
        severity: "warning", id: entry.id});
      }
    }
    if (unit === undefined) {
      rejected += 1;
      problems.push({...diagnostic("PXCLI1707", `${at(entry)} is no line of the project any more`, file,
        "The line was deleted or rewritten: export again (prismatix l10n export) and translate the new file"),
      id: entry.id});
      continue;
    }
    if (seen.has(unit.id)) {
      rejected += 1;
      problems.push({...diagnostic("PXCLI1707", `${at(entry)} is in the file twice`, file,
        "Keep one row per line ID"), id: entry.id});
      continue;
    }
    seen.add(unit.id);
    if (entry.target.trim() === "") {
      // An empty translation leaves the line as it is, unless --clear-empty
      // asks to remove its translation (the game then shows the source).
      if (clearEmpty && (strings[unit.id] !== undefined || recordUnits[unit.id] !== undefined)) {
        delete strings[unit.id];
        delete recordUnits[unit.id];
        cleared += 1;
      } else empty += 1;
      continue;
    }
    const compiled = compileTranslation(unit, entry.target);
    for (const issue of compiled.issues)
      problems.push({severity: issue.severity, code: issue.code, message: `${at(entry)}: ${issue.message}`,
        hint: issue.hint, path: file, details: `source: ${joinStoryText(unit.pieces, "display")}\n` +
          `translation: ${entry.target}`, id: unit.id});
    if (compiled.text === undefined) {
      rejected += 1;
      continue;
    }
    // Translated from an older source than the project's: kept, and stale.
    const sourceDisplay = joinStoryText(unit.pieces, "display");
    const fromOlder = entry.source !== undefined && entry.source !== "" && entry.source !== sourceDisplay;
    if (fromOlder)
      problems.push({severity: "warning", code: "PXCLI1709", message: `${at(entry)} was translated from an older ` +
        "version of the line; it is kept and marked stale", hint: "Export again and review the line",
      path: file, details: `then: ${entry.source}\nnow: ${sourceDisplay}`, id: unit.id});
    const before = current.get(unit.id);
    const entryRecord: TranslationRecordEntry = fromOlder
      ? {sourceHash: translationSourceHash(entry.source!), source: entry.source!}
      : {sourceHash: unit.sourceHash, source: unit.source};
    if (before?.translation === compiled.text && before.state === "translated" && !fromOlder &&
        before.movedFrom === undefined && files.record.units[unit.id] !== undefined) {
      unchanged += 1;
      continue;
    }
    if (before?.movedFrom !== undefined) {
      delete strings[before.movedFrom];
      delete recordUnits[before.movedFrom];
    }
    strings[unit.id] = compiled.text;
    recordUnits[unit.id] = entryRecord;
    imported += 1;
  }
  // Translations whose line moved under a new ID move with it.
  for (const entry of current.values())
    if (entry.movedFrom !== undefined && !seen.has(entry.unit.id) && entry.translation !== undefined) {
      strings[entry.unit.id] = entry.translation;
      delete strings[entry.movedFrom];
      const previous = files.record.units[entry.movedFrom];
      if (previous !== undefined) recordUnits[entry.unit.id] = previous;
      delete recordUnits[entry.movedFrom];
      moved += 1;
    }
  const check = options.flags.has("check");
  const written: string[] = [];
  if (!check && (imported > 0 || moved > 0 || cleared > 0)) {
    const document = {format: "PrismatiXLocale", schemaRevision: 1, locale, ...files.document, strings};
    await writeJson(projectFile(project.root, localeDocumentPath(locale)), document);
    written.push(localeDocumentPath(locale));
    await writeJson(projectFile(project.root, translationRecordPath(locale)),
      {...files.record, units: recordUnits} satisfies TranslationRecord);
    written.push(translationRecordPath(locale));
  }
  // Each problem keeps the line ID it is about (\`id\`), in the JSON too.
  printDiagnostics(problems);
  const errors = problems.filter((problem) => problem.severity === "error").length;
  const result = {imported: check ? 0 : imported, ...(check ? {valid: imported} : {}), unchanged, empty,
    cleared: check ? 0 : cleared, moved, rejected, errors, warnings: problems.length - errors, locale, file, written,
    problems: problems.map((problem) => ({id: problem.id, severity: problem.severity, code: problem.code,
      message: problem.message}))};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else writeStdout(`${check ? "Checked" : "Imported"} ${imported} line(s) into ${locale}` +
    `${moved > 0 ? `, ${moved} moved` : ""}${rejected > 0 ? `, ${rejected} rejected (see above)` : ""}` +
    `${empty > 0 ? `, ${empty} left empty` : ""}\n`);
  return errors > 0 ? 1 : 0;
}

async function statusCommand(options: Options): Promise<number> {
  const project = await loadLocalizationProject(options.values.get("project"));
  const requested = options.values.get("locale");
  const locales = requested !== undefined ? [targetLocale(project, requested)]
    : project.supportedLocales.filter((locale) => locale !== project.defaultLocale);
  const statuses: LocaleStatus[] = [];
  for (const locale of locales) {
    const files = await readLocaleFiles(project, locale);
    statuses.push(localeStatus(locale, localeUnits(project.units, files), files.strings, files.record));
  }
  const warning = stableIdWarning(project);
  if (warning !== undefined) printDiagnostics([warning]);
  const result = {sourceLocale: project.defaultLocale, units: project.units.length, provisionalIds: project.provisionalIds,
    locales: statuses};
  if (machineOutput()) writeStdout(`${JSON.stringify(result)}\n`);
  else if (statuses.length === 0)
    writeStdout(`${project.units.length} line(s) in ${project.defaultLocale}; no other language yet ` +
      "(prismatix l10n add <locale>)\n");
  else {
    const percent = (value: number, total: number): string => total === 0 ? "100%" : `${Math.floor(value * 100 / total)}%`;
    for (const status of statuses) {
      writeStdout(`${status.locale}: ${percent(status.translated, status.total)} translated ` +
        `(${status.translated}/${status.total}), ${status.stale} stale, ${status.missing} missing` +
        `${status.orphaned > 0 ? `, ${status.orphaned} kept for lines that are gone` : ""}\n`);
      for (const file of status.files)
        writeStdout(`  ${file.file}: ${file.translated}/${file.total}${file.stale > 0 ? `, ${file.stale} stale` : ""}` +
          `${file.missing > 0 ? `, ${file.missing} missing` : ""}\n`);
    }
  }
  const failBelow = options.values.get("fail-under");
  if (failBelow !== undefined) {
    const limit = Number(failBelow);
    if (statuses.some((status) => status.total > 0 && status.translated * 100 / status.total < limit)) return 1;
  }
  return 0;
}

export async function l10nCommand(options: Options): Promise<number> {
  const subcommand = options.positional[0];
  try {
    switch (subcommand) {
      case "add": return await add(options);
      case "export": return await exportCommand(options);
      case "import": return await importCommand(options);
      case "status": return await statusCommand(options);
      case "units": return await unitsCommand(options);
      default:
        printDiagnostics([diagnostic("PXCLI0001", `Unknown l10n subcommand ${subcommand ?? ""}`)]);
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
