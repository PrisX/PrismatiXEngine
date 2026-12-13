// `build --pseudo-localize`: every Story line, choice option and UI string of
// every language, and the Player's stock screen words, shows pseudo-localised (accented, about 40% longer,
// bracketed) through the locale documents' strings, so overflow and text the
// game does not translate show before a translator is paid.
import {type BuildArtifact, isLineTranslationKey, pseudoLocalize, stockText, stockTexts} from "@prisx/prismatix-authoring-sdk";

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
      strings[key] = typeof value === "string" && !isLineTranslationKey(key) ? pseudoLocalize(value) : value;
    // The Player's stock screens (title, settings, save, HUD buttons) show
    // their own words unless a ui.<key> string replaces one: pseudo-localise
    // those too, in the language the Player would show them.
    for (const key of Object.keys(stockTexts))
      if (typeof strings[`ui.${key}`] !== "string") strings[`ui.${key}`] = pseudoLocalize(stockText(key, locale)!);
    const program = artifact.localeArtifacts[locale] ?? {runtimeIr: artifact.runtimeIr};
    for (const operation of program.runtimeIr.operations) {
      if (!["dialogue", "narration", "choiceOption"].includes(operation.kind) || operation.sourceId.includes("/")) continue;
      const own = document.strings?.[operation.sourceId];
      const shown = typeof own === "string" && own !== "" ? own : operation.arguments.text ?? operation.text;
      if (shown !== "") strings[operation.sourceId] = pseudoLocalize(shown);
    }
    files[path] = `${JSON.stringify({...document, strings}, null, 2)}\n`;
  }
  return {...artifact, files};
}
