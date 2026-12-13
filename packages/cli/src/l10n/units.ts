// The translation units of a compiled project: its Story lines and choice
// options (by line ID), its UI strings and its extensions' own UI text,
// and the text a language already has of its own (its own Story files, an
// extension's text in that language).
import {
  type BuildArtifact, storyTranslationUnits, stringTranslationUnits, type TranslationUnit, type TranslationUnitOptions,
} from "@prisx/prismatix-authoring-sdk";
import {type ExtensionString, extensionStringUnits, extensionText} from "./extension-strings.js";

const object = (value: unknown): Record<string, unknown> | undefined =>
  value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;

export const localeDocumentPath = (locale: string): string => `Content/Localization/${locale}.json`;

export interface ProjectUnits {
  readonly defaultLocale: string;
  readonly supportedLocales: readonly string[];
  readonly units: readonly TranslationUnit[];
}

export function projectUnits(artifact: BuildArtifact, locales: Readonly<Record<string, unknown>>,
  extensions: readonly ExtensionString[], options?: TranslationUnitOptions): ProjectUnits {
  const raw = object(artifact.project) ?? {};
  const defaultLocale = typeof raw.defaultLocale === "string" ? raw.defaultLocale : "en-US";
  const supportedLocales = Array.isArray(raw.supportedLocales)
    ? raw.supportedLocales.filter((locale): locale is string => typeof locale === "string") : [defaultLocale];
  const program = artifact.localeArtifacts[defaultLocale] ?? {runtimeIr: artifact.runtimeIr, sourceMap: artifact.sourceMap};
  const defaultStrings = object(object(locales[defaultLocale])?.strings) ?? {};
  const extensionKeys = new Set(extensions.map((entry) => entry.key));
  const projectStrings = Object.fromEntries(Object.entries(defaultStrings).filter(([key]) => !extensionKeys.has(key)));
  return {defaultLocale, supportedLocales, units: [
    ...storyTranslationUnits(program, options),
    ...stringTranslationUnits(projectStrings, localeDocumentPath(defaultLocale), options),
    ...extensionStringUnits(extensions, defaultLocale, defaultStrings, options)]};
}

/** What a language has of its own: its Story files' lines and the extensions' text in it. */
export function ownTexts(artifact: BuildArtifact, locale: string, defaultLocale: string,
  extensions: readonly ExtensionString[]): Record<string, string> {
  const texts: Record<string, string> = {};
  if (locale === defaultLocale) return texts;
  for (const operation of artifact.localeArtifacts[locale]?.runtimeIr.operations ?? [])
    if (["dialogue", "narration", "choiceOption"].includes(operation.kind))
      texts[operation.sourceId] = operation.arguments.text ?? operation.text;
  for (const entry of extensions) {
    const text = extensionText(entry, locale);
    if (text !== undefined) texts[entry.key] = text;
  }
  return texts;
}
