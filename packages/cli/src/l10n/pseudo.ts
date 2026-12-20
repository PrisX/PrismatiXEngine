// `build --pseudo-localize`: every Story line, choice option, caption,
// notice, greyed-out option's reason, character name and UI string of every
// language, and the Player's stock screen words, shows pseudo-localised
// (accented, about 40% longer, bracketed) through the locale documents'
// strings, so overflow and text the game does not translate show before a
// translator is paid.
import {
  type BuildArtifact, characterNameKey, isLineTranslationKey, operationTexts, pseudoLocalize, stockText, stockTexts,
} from "@prisx/prismatix-authoring-sdk";
import {projectCharacters} from "./units.js";

const object = (value: unknown): Record<string, unknown> | undefined =>
  value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;

/**
 * Before the compile: each language's character names (`character.<alias>`,
 * else the character file's name in it) pseudo-localised in its locale
 * document, since the compile writes a line's speaker name into the line.
 */
export function pseudoLocalizeCharacterNames(project: unknown, documents: Readonly<Record<string, unknown>>,
  locales: Record<string, unknown>): void {
  const raw = object(project) ?? {};
  const defaultLocale = typeof raw.defaultLocale === "string" ? raw.defaultLocale : "en-US";
  const characters = projectCharacters(project, documents);
  for (const [locale, value] of Object.entries(locales)) {
    const document = object(value);
    if (document === undefined) continue;
    const strings = {...object(document.strings) ?? {}};
    for (const {character} of characters) {
      const key = characterNameKey(character);
      if (key === undefined) continue;
      const own = strings[key];
      const name = typeof own === "string" && own !== "" ? own
        : character.displayNames?.[locale] ?? character.displayNames?.[defaultLocale] ?? character.displayName;
      if (name !== "") strings[key] = pseudoLocalize(name);
    }
    locales[locale] = {...document, strings};
  }
}

export function pseudoLocalizedArtifact(artifact: BuildArtifact): BuildArtifact {
  const files: Record<string, string> = {...artifact.files};
  for (const [path, text] of Object.entries(artifact.files)) {
    const match = /^Content\/Localization\/([^/]+)\.json$/u.exec(path);
    if (match === null) continue;
    const locale = match[1]!;
    let document: {strings?: Record<string, unknown>};
    try { document = JSON.parse(text) as {strings?: Record<string, unknown>}; } catch { continue; }
    const strings: Record<string, unknown> = {};
    for (const [key, value] of Object.entries(document.strings ?? {}))
      // Character names were pseudo-localised before the compile.
      strings[key] = typeof value === "string" && !isLineTranslationKey(key) && !key.startsWith("character.")
        ? pseudoLocalize(value) : value;
    // The Player's stock screens (title, settings, save, HUD buttons) show
    // their own words unless a ui.<key> string replaces one: pseudo-localise
    // those too, in the language the Player would show them.
    for (const key of Object.keys(stockTexts))
      if (typeof strings[`ui.${key}`] !== "string") strings[`ui.${key}`] = pseudoLocalize(stockText(key, locale)!);
    const program = artifact.localeArtifacts[locale] ?? {runtimeIr: artifact.runtimeIr};
    for (const operation of program.runtimeIr.operations)
      for (const [id, text] of Object.entries(operationTexts(operation))) {
        const own = document.strings?.[id];
        strings[id] = pseudoLocalize(typeof own === "string" && own !== "" ? own : text);
      }
    files[path] = `${JSON.stringify({...document, strings}, null, 2)}\n`;
  }
  return {...artifact, files};
}
