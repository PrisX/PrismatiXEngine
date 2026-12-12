// Whether a WASM Preview can draw a project, by engine version, and whether a
// preview module's preview-contract.json suits a Studio. Pure JavaScript (no
// Node.js APIs), so the Studio's browser side can use it. The native preview
// applies the same version rule to an apply's projectEngineVersion
// (Engine/Preview/PreviewCompatibility.cpp); both are tested against
// Contracts/fixtures/preview-compatibility.json. See docs/studio-preview.md.

import {compareSemVer, parseSemVer, type SemVer} from "./version-range.js";

/** Which side is older: the preview module, the project, or (protocol only) the Studio. */
export type PreviewOlderSide = "none" | "preview" | "project" | "studio";

export interface PreviewCompatibility {
  /** The preview may draw the project. */
  readonly compatible: boolean;
  /**
   * Empty for identical versions; PXPREVIEW-VERSION-001 (another
   * major.minor line: refused), -002 (the same line, another patch or
   * prerelease: shown), -003 (a version that cannot be read: shown).
   */
  readonly code: "" | "PXPREVIEW-VERSION-001" | "PXPREVIEW-VERSION-002" | "PXPREVIEW-VERSION-003";
  readonly severity: "info" | "warning" | "error";
  /** Which side is older. */
  readonly older: PreviewOlderSide;
  /** What is wrong, for the author (empty when nothing is). */
  readonly message: string;
  /** What to do about it. */
  readonly fix: string;
}

const line = (version: SemVer): string => `${version.major}.${version.minor}`;

/**
 * The version rule: the same major.minor line draws (0.1.0, 0.1.3 and
 * 0.1.0-rc.2 are one line; a patch or prerelease difference is told, not
 * refused); another line does not, and says which side is older and what to
 * update. No project version (null or empty) is accepted.
 */
export function previewCompatibility(previewVersion: string, projectVersion: string | null | undefined): PreviewCompatibility {
  const none: PreviewCompatibility = {compatible: true, code: "", severity: "info", older: "none", message: "", fix: ""};
  if (projectVersion === null || projectVersion === undefined || projectVersion === "") return none;
  const preview = parseSemVer(previewVersion);
  const project = parseSemVer(projectVersion);
  if (preview === undefined || project === undefined) {
    const side = preview === undefined ? "preview" : "project";
    return {compatible: true, code: "PXPREVIEW-VERSION-003", severity: "warning", older: "none",
      message: `The engine version of the ${side} cannot be read (${preview === undefined ? previewVersion : projectVersion}): ` +
        "the project is shown, but the preview may differ from the Player.",
      fix: preview === undefined
        ? "Rebuild the preview (pnpm run build:wasm-preview) so preview-contract.json names its engine version."
        : "Set the project's @prisx/prismatix-cli to a released version such as 0.1.0."};
  }
  if (preview.major !== project.major || preview.minor !== project.minor) {
    const previewOlder = preview.major < project.major || (preview.major === project.major && preview.minor < project.minor);
    return previewOlder
      ? {compatible: false, code: "PXPREVIEW-VERSION-001", severity: "error", older: "preview",
        message: `The preview is engine ${previewVersion}, older than this project's ${projectVersion}: it cannot draw the project.`,
        fix: `Update the preview (the editor's bundled engine, or the engine checkout it comes from) to engine ${line(project)}.`}
      : {compatible: false, code: "PXPREVIEW-VERSION-001", severity: "error", older: "project",
        message: `This project uses engine ${projectVersion}, older than the preview's ${previewVersion}: the preview cannot draw it.`,
        fix: `Update the project's PrismatiX packages (@prisx/prismatix-cli and the rest) to ${line(preview)}.x, ` +
          `or open it with an editor that bundles engine ${line(project)}.`};
  }
  const order = compareSemVer(preview, project);
  if (order === 0) return none;
  const older: PreviewOlderSide = order < 0 ? "preview" : "project";
  return {compatible: true, code: "PXPREVIEW-VERSION-002", severity: "info", older,
    message: `The preview is engine ${previewVersion} and this project ${projectVersion}: the same ${line(preview)} line, ` +
      `so it is shown; the ${older} is older.`,
    fix: order < 0
      ? `If something looks different from the Player, update the preview's engine to ${projectVersion}.`
      : `If something looks different from the Player, update the project's PrismatiX packages to ${previewVersion}.`};
}

/** What preview-contract.json says about a WASM Preview module. */
export interface PreviewContractDocument {
  readonly format: string;
  readonly schemaRevision: number;
  readonly protocolVersion: number;
  readonly engineVersion?: string;
  readonly surfaces?: readonly string[];
  readonly uiSampleDataVersion?: number;
}

export interface PreviewContractCheck extends PreviewCompatibility {
  /** Why it was refused before versions were compared, if it was. */
  readonly problem?: "format" | "protocol" | "surface";
}

/**
 * The whole check a Studio makes before it uses a preview module: the
 * contract's format, the protocol and schema revisions it speaks (exactly
 * the Studio's), the surface it needs, then the version rule.
 */
export function checkPreviewContract(contract: PreviewContractDocument, studio: {
  readonly protocolVersion: number; readonly schemaRevision: number; readonly surface?: string;
  readonly projectEngineVersion?: string | null;
}): PreviewContractCheck {
  const refuse = (problem: "format" | "protocol" | "surface", message: string, fix: string): PreviewContractCheck =>
    ({compatible: false, code: "PXPREVIEW-VERSION-001", severity: "error",
      older: problem === "protocol" ? (contract.protocolVersion < studio.protocolVersion ||
        (contract.protocolVersion === studio.protocolVersion && contract.schemaRevision < studio.schemaRevision)
        ? "preview" : "studio") : "none",
      message, fix, problem});
  if (contract.format !== "PrismatiXPreviewContract")
    return refuse("format", "This folder's preview-contract.json is not a PrismatiX preview contract.",
      "Rebuild the preview (pnpm run build:wasm-preview) or point PRISMATIX_PREVIEW_DIR at its output.");
  if (contract.protocolVersion !== studio.protocolVersion || contract.schemaRevision !== studio.schemaRevision)
    return refuse("protocol",
      `The preview speaks protocol ${contract.protocolVersion} (schema ${contract.schemaRevision}); this Studio speaks ` +
        `${studio.protocolVersion} (schema ${studio.schemaRevision}).`,
      "Use the preview of the engine this Studio was released with, or update the Studio and the engine together.");
  if (studio.surface !== undefined && !(contract.surfaces ?? []).includes(studio.surface))
    return refuse("surface", `The preview cannot draw on the ${studio.surface} surface.`,
      "Rebuild the preview from an engine of this Studio's release.");
  return previewCompatibility(contract.engineVersion ?? "", studio.projectEngineVersion);
}
