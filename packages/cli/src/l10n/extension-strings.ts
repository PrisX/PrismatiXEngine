// Extensions' own UI text (`strings` in a .pxextension: key -> language ->
// text). A build writes it into each language's compiled locale document
// under its key unless the project translated it there itself (prismatix l10n
// import), so `ctx.ui.text(key)` reads one table: the project's translation,
// else the extension's text in that language, else (the Player's fallback)
// the source language's.
import {
  type BuildArtifact, splitStoryText, translationSourceHash, type TranslationUnit, type TranslationUnitOptions,
} from "@prisx/prismatix-authoring-sdk";

export interface ExtensionString {
  readonly key: string;
  /** The manifest that declares it. */
  readonly manifest: string;
  readonly texts: Readonly<Record<string, string>>;
}

const object = (value: unknown): Record<string, unknown> | undefined =>
  value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;

/** Every `strings` entry of the project's extensions, first declaration of a key winning. */
export function extensionStrings(project: unknown, documents: Readonly<Record<string, unknown>>): ExtensionString[] {
  const list: ExtensionString[] = [];
  const seen = new Set<string>();
  const extensions = object(project)?.extensions;
  for (const path of Array.isArray(extensions) ? extensions : []) {
    if (typeof path !== "string") continue;
    for (const [key, value] of Object.entries(object(object(documents[path])?.strings) ?? {})) {
      const texts = Object.fromEntries(Object.entries(object(value) ?? {})
        .filter((entry): entry is [string, string] => typeof entry[1] === "string" && entry[1] !== ""));
      if (!key.startsWith("ext.") || seen.has(key) || Object.keys(texts).length === 0) continue;
      seen.add(key);
      list.push({key, manifest: path, texts});
    }
  }
  return list;
}

/** The extension's text for a language: the exact tag, else its language (`zh` for `zh-TW`), else none. */
export function extensionText(entry: ExtensionString, locale: string): string | undefined {
  return entry.texts[locale] ?? entry.texts[locale.split("-")[0]!] ??
    Object.entries(entry.texts).find(([tag]) => tag.split("-")[0] === locale.split("-")[0])?.[1];
}

/** The source-language text: the project's own, else the extension's in that language, English, or its first. */
export function extensionSource(entry: ExtensionString, defaultLocale: string,
  projectStrings: Readonly<Record<string, unknown>>): string {
  const own = projectStrings[entry.key];
  return typeof own === "string" && own !== "" ? own
    : extensionText(entry, defaultLocale) ?? entry.texts.en ?? Object.values(entry.texts)[0]!;
}

export function extensionStringUnits(entries: readonly ExtensionString[], defaultLocale: string,
  projectStrings: Readonly<Record<string, unknown>>, options?: TranslationUnitOptions): TranslationUnit[] {
  return entries.map((entry) => {
    const source = extensionSource(entry, defaultLocale, projectStrings);
    const limit = options?.maxCharacters?.[entry.key] ?? options?.maxCharacters?.string;
    return {id: entry.key, kind: "string", file: entry.manifest, line: 0, source, pieces: splitStoryText(source),
      ...(limit === undefined ? {} : {maxCharacters: limit}), sourceHash: translationSourceHash(source)};
  });
}

/** The compiled locale documents with the extensions' text filled in where the project has none. */
export function withExtensionStrings(artifact: BuildArtifact, entries: readonly ExtensionString[]): BuildArtifact {
  if (entries.length === 0) return artifact;
  const project = object(artifact.project) ?? {};
  const defaultLocale = typeof project.defaultLocale === "string" ? project.defaultLocale : "en-US";
  const files: Record<string, string> = {...artifact.files};
  let changed = false;
  for (const [path, text] of Object.entries(artifact.files)) {
    const match = /^Content\/Localization\/([^/]+)\.json$/u.exec(path);
    if (match === null) continue;
    const locale = match[1]!;
    let document: Record<string, unknown>;
    try { document = JSON.parse(text) as Record<string, unknown>; } catch { continue; }
    const strings = {...object(document.strings) ?? {}};
    let added = false;
    for (const entry of entries) {
      if (typeof strings[entry.key] === "string" && strings[entry.key] !== "") continue;
      const value = locale === defaultLocale ? extensionSource(entry, defaultLocale, strings) : extensionText(entry, locale);
      if (value === undefined) continue;
      strings[entry.key] = value;
      added = true;
    }
    if (!added) continue;
    files[path] = `${JSON.stringify({...document, strings}, null, 2)}\n`;
    changed = true;
  }
  return changed ? {...artifact, files} : artifact;
}
