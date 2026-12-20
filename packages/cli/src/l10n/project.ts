// What `prismatix l10n` and `prismatix voice` read from a project: the
// compiled game's translation units (Story lines, choice options, captions,
// notices, reasons, character names and UI strings, by ID), each locale's translations and translation record,
// and the files beside them.
import {readFile} from "node:fs/promises";
import {
  type AuthoringDiagnostic, type BuildArtifact, emptyTranslationRecord, type LocaleTranslations, parseTranslationRecord,
  type TranslationRecord, type TranslationUnit, type TranslationUnitOptions,
} from "@prisx/prismatix-authoring-sdk";
import {type ExtensionString, extensionStrings} from "./extension-strings.js";
import {localeDocumentPath, ownTexts, projectUnits} from "./units.js";
import {object, projectFile} from "../project/common.js";
import {compileLoaded, type LoadedProject, loadProject} from "../project/load.js";

export {localeDocumentPath};
/** Beside the locale document: per line, the source a translation was made for (never shipped). */
export const translationRecordPath = (locale: string): string => `Content/Localization/${locale}.l10n.json`;

export class LocalizationRefusal extends Error {
  constructor(readonly code: string, message: string, readonly hint: string, readonly path?: string) {
    super(message);
  }
}

export interface LocalizationProject {
  readonly loaded: LoadedProject;
  readonly root: string;
  readonly defaultLocale: string;
  readonly supportedLocales: readonly string[];
  readonly artifact: BuildArtifact;
  readonly extensions: readonly ExtensionString[];
  /** Story lines and choice options in program order, then the UI strings. */
  readonly units: readonly TranslationUnit[];
  /** Lines whose IDs are not written yet (they would change when lines move). */
  readonly provisionalIds: number;
  readonly warnings: readonly AuthoringDiagnostic[];
}

/** The `localization` settings of prismatix.json (character limits by unit kind or ID). */
export function unitOptions(project: unknown): TranslationUnitOptions {
  const limits = object(object(project)?.localization)?.maxCharacters;
  const maxCharacters: Record<string, number> = {};
  for (const [key, value] of Object.entries(object(limits) ?? {}))
    if (typeof value === "number" && Number.isInteger(value) && value > 0) maxCharacters[key] = value;
  return {maxCharacters};
}

/** Loads and compiles the project (as validate does) and lists its translation units. */
export async function loadLocalizationProject(projectArgument?: string): Promise<LocalizationProject> {
  const loaded = await loadProject(projectArgument);
  // Missing pictures and locales that are not translated yet do not stop a
  // translation; lines without written IDs are counted and reported.
  const compiled = await compileLoaded(loaded, undefined, undefined, undefined, undefined, undefined, undefined,
    true, true, true);
  if (!compiled.valid || compiled.artifact === undefined) {
    const errors = compiled.diagnostics.filter((item) => item.severity === "error");
    throw Object.assign(new LocalizationRefusal("PXCLI1703", "The project does not compile, so its lines cannot be listed",
      "Run prismatix validate for the lines to fix, then try again"), {diagnostics: errors});
  }
  const artifact = compiled.artifact;
  const extensions = extensionStrings(loaded.project, loaded.documents);
  const {defaultLocale, supportedLocales, units} = projectUnits(artifact, loaded.locales, extensions,
    unitOptions(loaded.project), loaded.documents);
  const provisionalIds = compiled.diagnostics.filter((item) => item.code === "PXSTORY1405").length;
  return {loaded, root: loaded.root, defaultLocale, supportedLocales, artifact, units, extensions, provisionalIds,
    warnings: compiled.diagnostics.filter((item) => item.severity === "warning")};
}

export interface LocaleFiles extends LocaleTranslations {
  /** The locale document as it is on disk (undefined when there is none yet). */
  readonly document?: Record<string, unknown>;
  readonly record: TranslationRecord;
}

/** A locale's strings, record, and the text its own Story files give lines. */
export async function readLocaleFiles(project: LocalizationProject, locale: string): Promise<LocaleFiles> {
  const read = async (path: string): Promise<unknown> => {
    try {
      return JSON.parse((await readFile(projectFile(project.root, path), "utf8")).replace(/^﻿/u, "")) as unknown;
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code === "ENOENT") return undefined;
      throw new LocalizationRefusal("PXCLI1704", `${path} cannot be read: ${(error as Error).message}`,
        "Fix the JSON in the file (or remove it to start over)", path);
    }
  };
  const document = object(await read(localeDocumentPath(locale)));
  const recordValue = await read(translationRecordPath(locale));
  const record = recordValue === undefined ? emptyTranslationRecord(locale) : parseTranslationRecord(recordValue, locale);
  // A locale's own Story files and the extensions' text in it are translations too.
  const storyText = ownTexts(project.artifact, locale, project.defaultLocale, project.extensions, project.loaded.documents);
  return {...(document === undefined ? {} : {document}),
    strings: object(document?.strings) ?? {}, storyText, record};
}

/** The locale named by --locale, or the only translated locale when there is one. */
export function targetLocale(project: LocalizationProject, requested: string | undefined, allowNew = false): string {
  const others = project.supportedLocales.filter((locale) => locale !== project.defaultLocale);
  if (requested === undefined) {
    if (others.length === 1) return others[0]!;
    throw new LocalizationRefusal("PXCLI1705", others.length === 0
      ? `The project has only its source language (${project.defaultLocale})`
      : `Name the language: the project translates into ${others.join(", ")}`,
    others.length === 0 ? "Add a language first: prismatix l10n add <locale> (for example ja or fr)"
      : `Pass --locale ${others[0]!}`);
  }
  if (requested === project.defaultLocale)
    throw new LocalizationRefusal("PXCLI1705", `${requested} is the language the game is written in`,
      `Pass another language with --locale (${others.join(", ") || "add one with prismatix l10n add <locale>"})`);
  if (!allowNew && !project.supportedLocales.includes(requested))
    throw new LocalizationRefusal("PXCLI1705", `The project does not list ${requested} in supportedLocales`,
      `Add it first: prismatix l10n add ${requested}`);
  return requested;
}

export function stableIdWarning(project: LocalizationProject): AuthoringDiagnostic | undefined {
  if (project.provisionalIds === 0) return undefined;
  return {severity: "warning", code: "PXCLI1706",
    message: `${project.provisionalIds} Story file(s) have lines without written IDs; their translations would be lost ` +
      "if those lines moved before the IDs are written",
    hint: "Run prismatix ids --sync --write first, so every line keeps its ID when the Story is edited"};
}
