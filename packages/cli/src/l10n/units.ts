// The translation units of a compiled project: its Story lines, choice
// options, captions, notices and greyed-out options' reasons (by line ID),
// its characters' names, its UI strings and its extensions' own UI text,
// and the text a language already has of its own (its own Story files, a
// character file's name in it, an extension's text in that language).
import {
  type BuildArtifact, characterNameKey, characterTranslationUnits, type NamedCharacter, operationTexts,
  storyTranslationUnits, stringTranslationUnits, type TranslationUnit, type TranslationUnitOptions,
} from "@prisx/prismatix-authoring-sdk";
import {type ExtensionString, extensionStringUnits, extensionText} from "./extension-strings.js";

const object = (value: unknown): Record<string, unknown> | undefined =>
  value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;

export const localeDocumentPath = (locale: string): string => `Content/Localization/${locale}.json`;

/** The project's characters (prismatix.json characters[].source) as their files name them. */
export function projectCharacters(project: unknown, documents: Readonly<Record<string, unknown>>):
  {readonly character: NamedCharacter; readonly file: string}[] {
  const characters: {character: NamedCharacter; file: string}[] = [];
  const list = object(project)?.characters;
  for (const entry of Array.isArray(list) ? list : []) {
    const file = object(entry)?.source;
    const document = typeof file === "string" ? object(documents[file]) : undefined;
    // As the compile completes them: the entry's alias and name when the file has none.
    const descriptor = object(entry) ?? {};
    const displayName = typeof document?.displayName === "string" ? document.displayName
      : typeof descriptor.displayName === "string" ? descriptor.displayName : undefined;
    if (typeof file !== "string" || document === undefined || displayName === undefined) continue;
    const aliases = Array.isArray(document.aliases)
      ? document.aliases.filter((alias): alias is string => typeof alias === "string")
      : typeof descriptor.alias === "string" ? [descriptor.alias] : [];
    const id = typeof descriptor.id === "string" ? descriptor.id : typeof document.id === "string" ? document.id : undefined;
    const names = object(document.displayNames);
    characters.push({file, character: {...(id === undefined ? {} : {id}), aliases, displayName,
      ...(names === undefined ? {} : {displayNames: Object.fromEntries(Object.entries(names)
        .filter((name): name is [string, string] => typeof name[1] === "string"))})}});
  }
  return characters;
}

export interface ProjectUnits {
  readonly defaultLocale: string;
  readonly supportedLocales: readonly string[];
  readonly units: readonly TranslationUnit[];
}

export function projectUnits(artifact: BuildArtifact, locales: Readonly<Record<string, unknown>>,
  extensions: readonly ExtensionString[], options?: TranslationUnitOptions,
  documents: Readonly<Record<string, unknown>> = {}): ProjectUnits {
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
    ...characterTranslationUnits(projectCharacters(raw, documents), defaultLocale, options),
    ...stringTranslationUnits(projectStrings, localeDocumentPath(defaultLocale), options),
    ...extensionStringUnits(extensions, defaultLocale, defaultStrings, options)]};
}

/**
 * What a language has of its own: its Story files' lines, captions, notices
 * and reasons, its characters' names in their files, and the extensions'
 * text in it.
 */
export function ownTexts(artifact: BuildArtifact, locale: string, defaultLocale: string,
  extensions: readonly ExtensionString[], documents: Readonly<Record<string, unknown>> = {}): Record<string, string> {
  const texts: Record<string, string> = {};
  if (locale === defaultLocale) return texts;
  for (const operation of artifact.localeArtifacts[locale]?.runtimeIr.operations ?? [])
    Object.assign(texts, operationTexts(operation));
  for (const {character} of projectCharacters(artifact.project, documents)) {
    const name = character.displayNames?.[locale];
    const key = characterNameKey(character);
    if (key !== undefined && name !== undefined && name !== "") texts[key] = name;
  }
  for (const entry of extensions) {
    const text = extensionText(entry, locale);
    if (text !== undefined) texts[entry.key] = text;
  }
  return texts;
}
