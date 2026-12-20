// The warning a build gives for a language whose lines are not all
// translated: the Player shows those lines in the source language.
import {type AuthoringDiagnostic, type BuildArtifact, emptyTranslationRecord, localeUnits} from "@prisx/prismatix-authoring-sdk";
import type {ExtensionString} from "./extension-strings.js";
import {ownTexts, projectUnits} from "./units.js";

const object = (value: unknown): Record<string, unknown> | undefined =>
  value !== null && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;

export function untranslatedWarnings(artifact: BuildArtifact, locales: Readonly<Record<string, unknown>>,
  extensions: readonly ExtensionString[], documents: Readonly<Record<string, unknown>> = {}): AuthoringDiagnostic[] {
  const {defaultLocale, supportedLocales, units} = projectUnits(artifact, locales, extensions, undefined, documents);
  const warnings: AuthoringDiagnostic[] = [];
  for (const locale of supportedLocales) {
    if (locale === defaultLocale) continue;
    const missing = localeUnits(units, {strings: object(object(locales[locale])?.strings) ?? {},
      storyText: ownTexts(artifact, locale, defaultLocale, extensions, documents), record: emptyTranslationRecord(locale)})
      .filter((entry) => entry.state === "missing").length;
    if (missing > 0) warnings.push({severity: "warning", code: "PXCLI1710",
      message: `${locale}: ${missing} of ${units.length} lines and UI strings have no translation; the game shows them in ${defaultLocale}`,
      path: `Content/Localization/${locale}.json`,
      hint: `Run prismatix l10n status --locale ${locale}, or prismatix l10n export --locale ${locale} --only missing for a translator`});
  }
  return warnings;
}
