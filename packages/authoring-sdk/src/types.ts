import type {ProjectAssetDescriptor} from "./resources.js";
import type {StoryAssetIndex} from "./story-assets.js";
import type {StoryMacroLibrary} from "./story-macros.js";
import type {StoryPortraitIndex} from "./portrait.js";

export type DiagnosticSeverity = "error" | "warning" | "information";

export interface SourcePosition {
  readonly line: number;
  readonly column: number;
  /** UTF-8 byte offset in the authored source; column counts UTF-16 code units. */
  readonly offset: number;
}

export interface SourceSpan {
  readonly path: string;
  readonly start: SourcePosition;
  readonly end: SourcePosition;
}

export interface AuthoringDiagnostic {
  readonly severity: DiagnosticSeverity;
  readonly code: string;
  readonly message: string;
  readonly path?: string;
  readonly span?: SourceSpan;
  readonly details?: string;
  readonly documentId?: string;
  readonly sourceId?: string;
  readonly hint?: string;
  readonly cause?: string;
  /**
   * The screen element a UI problem is about, for an editor to select it:
   * its node id and, when it has one, its name. Set by the CLI's validate
   * and build for a screen document's node (TSX or made in the Studio).
   * @experimental
   */
  readonly element?: {readonly id: string; readonly name?: string};
}

export interface Result<T> {
  readonly value?: T;
  readonly diagnostics: readonly AuthoringDiagnostic[];
  readonly valid: boolean;
}

export type JsonPrimitive = null | boolean | number | string;
export type JsonValue = JsonPrimitive | JsonValue[] | {[key: string]: JsonValue};

export interface RuntimeIrOperation {
  readonly operationId: string;
  readonly sourceId: string;
  readonly sourceLine: number;
  readonly kind: string;
  readonly text: string;
  readonly arguments: Readonly<Record<string, string>>;
}

export interface RuntimeIrDocument {
  readonly format: "PrismatiXRuntimeIR";
  readonly schemaRevision: 1;
  readonly documentId: string;
  readonly committedRevision: number;
  readonly operations: readonly RuntimeIrOperation[];
}

export interface SourceMapEntry {
  readonly operationId: string;
  readonly sourceId: string;
  readonly sourceUri: string;
  readonly startLine: number;
  readonly startColumn: number;
  readonly endLine: number;
  readonly endColumn: number;
  /**
   * An operation of an author-defined command (a `[macro]` call): the
   * command bodies it runs in, outermost first. The mapping's own place is
   * the call in the Story; each frame names the command and the line of its
   * body this operation comes from (for a command another command calls,
   * the line of that inner call). Debuggers step into a command with it.
   */
  readonly macroFrames?: readonly SourceMapMacroFrame[];
}

export interface SourceMapMacroFrame {
  /** The command (macro) name. */
  readonly name: string;
  /** The file that defines it: a storyMacros file, or the Story itself. */
  readonly sourceUri: string;
  /** The line of its body, in that file. */
  readonly line: number;
}

export interface RuntimeSourceMap {
  readonly format: "PrismatiXSourceMap";
  readonly schemaRevision: 1;
  readonly documentId: string;
  readonly mappings: readonly SourceMapEntry[];
}

export type StoryNodeKind = "label" | "speaker" | "dialogue" | "narration" | "command" | "comment";

export interface StoryArgument {
  readonly name?: string;
  readonly raw: string;
  readonly value: JsonValue;
  readonly span: SourceSpan;
}

export interface StoryNode {
  readonly id: string;
  /** Author-sidecar override for an existing fallback identity. */
  readonly externalSourceId?: string;
  readonly kind: StoryNodeKind;
  readonly span: SourceSpan;
  readonly raw: string;
  readonly name?: string;
  /** A quoted @"name" speaker is presentation text, not a character alias. */
  readonly literalSpeaker?: boolean;
  /** An unquoted display name (`@湊`): a character with that display name
   * speaks, otherwise it is a literal speaker like `@"湊"`. */
  readonly displaySpeaker?: boolean;
  readonly text?: string;
  readonly arguments?: readonly StoryArgument[];
  /** Inline `@speaker[...]` options that apply to one dialogue line. */
  readonly options?: readonly StoryArgument[];
  /** Set on lines expanded from a macro: its name and where it is defined. */
  readonly macroOrigin?: string;
  /** Lines expanded from a macro: the macro bodies they run in, outermost first (SourceMapEntry.macroFrames). */
  readonly macroFrames?: readonly SourceMapMacroFrame[];
  /**
   * A line of a choice option's body: the `id` of the option (the innermost
   * one, for a nested choice) whose body it is in. It runs when that option
   * is picked; the node list keeps the source order (the option, then its body).
   */
  readonly choiceBody?: string;
  /**
   * An option of a `[choice] … [endchoice]` block: the `id` of its `[choice]`
   * line. A block is one menu: options of two blocks in a row are two menus,
   * shown one after the other.
   */
  readonly choiceBlock?: string;
}

export interface StoryDocument {
  readonly path: string;
  readonly nodes: readonly StoryNode[];
  readonly diagnostics: readonly AuthoringDiagnostic[];
}

/** The same words in each editor language (PrismatiX Studio, the command schema). */
export interface ExtensionLocalizedText {
  readonly "zh-TW"?: string;
  readonly "zh-CN"?: string;
  readonly ja?: string;
  readonly en?: string;
}

export interface ExtensionParameter {
  readonly name: string;
  readonly displayName?: string;
  readonly description?: string;
  /** The parameter's name in each editor language. */
  readonly labels?: ExtensionLocalizedText;
  /** Its description in each editor language. */
  readonly descriptions?: ExtensionLocalizedText;
  readonly type: "null" | "boolean" | "integer" | "number" | "string" | "vec2" | "rect" | "color" | "uuid" | "resource" | "token" | "array" | "object";
  readonly required?: boolean;
  readonly default?: JsonValue;
  readonly enum?: readonly JsonValue[];
  readonly range?: {readonly minimum?: number; readonly maximum?: number; readonly step?: number};
  /**
   * Type `resource` only: a media kind (`image/*`, an exact `type/subtype`) or
   * a file-name glob (`*.model3.json`), or a comma-separated list of them.
   */
  readonly resourceFilter?: string;
  /**
   * Type `resource` only: `directory` ships every file in the folder that holds
   * the chosen file, for media an extension reads by relative path at run time.
   */
  readonly resourceBundle?: "directory";
  readonly editorHint?: string;
  /** Types `string` and `token` only, never with `enum`: where Studio gets the choices. */
  readonly optionsFrom?: ExtensionOptionsFrom;
}

/**
 * Where Studio gets a parameter's choices (a dropdown). The engine never
 * checks a value against them.
 */
export type ExtensionOptionsFrom = ExtensionOptionsFromResource | ExtensionOptionsFromProvider;

/** The keys or values at `pointer` in the JSON resource the sibling `parameter` names. */
export interface ExtensionOptionsFromResource {
  /** A `resource` parameter of the same command or Action. */
  readonly parameter: string;
  /** An RFC 6901 JSON pointer ("" is the whole document). */
  readonly pointer: string;
  /** Object keys (the default), or array items / object values that are strings or numbers. */
  readonly take?: "keys" | "values";
}

/** A Studio-side `parameterOptions` contribution: `<extension id>:<contribution id>`. */
export interface ExtensionOptionsFromProvider {
  readonly provider: string;
}

export interface ExtensionSafety {
  readonly previewSafe: boolean;
  readonly deterministic: boolean;
  readonly seekSafe: boolean;
  readonly rollbackSafe: boolean;
}

export interface ExtensionCommand {
  readonly id: string;
  readonly displayName?: string;
  readonly description?: string;
  /** The command's name in each editor language (PrismatiX Studio's catalogue). */
  readonly labels?: ExtensionLocalizedText;
  /** Its description in each editor language. */
  readonly descriptions?: ExtensionLocalizedText;
  readonly category?: string;
  readonly await?: boolean;
  readonly rollback?: "reversible" | "boundary" | "transient";
  readonly capabilities?: readonly string[];
  readonly safety?: ExtensionSafety;
  readonly parameters: readonly ExtensionParameter[];
  readonly allowAdditionalParameters?: boolean;
  /**
   * The type of what the handler returns: written `[command ... -> name]`,
   * the Story stores it in the game variable `name`, which must have this
   * type. Without it, `->` on the command is an error.
   */
  readonly result?: "boolean" | "integer" | "number" | "string" | "list" | "table";
  /**
   * What a Preview does at the command: `"run"`, or `"skip"` with the effect
   * it does not show and the value a `-> name` gets there. Without it, a
   * Preview runs the command when its safety flags allow and skips it with
   * a warning (PXPREVIEW1706) otherwise.
   */
  readonly preview?: "run" | "skip" | {readonly mode: "run" | "skip"; readonly effect?: string; readonly result?: JsonValue};
}

/**
 * A project file an extension reads (`ctx.assets`), declared so tools can
 * show, edit and create it: its JSON Schema and the document to write when
 * it is missing (`prismatix extension data --init`).
 */
export interface ExtensionDataFile {
  readonly path: string;
  readonly displayName?: string;
  readonly description?: string;
  readonly labels?: Readonly<Record<string, string>>;
  readonly descriptions?: Readonly<Record<string, string>>;
  readonly schema?: JsonValue;
  readonly default: JsonValue;
  /** The folder the game ships for the extension to read it (a resourceIncludes entry). */
  readonly include?: string;
}

/** A parameter of a text tag: a number written on the tag (`[bounce height=8]`). */
export interface ExtensionTextTagParameter {
  readonly name: string;
  readonly default?: number;
  /** Values written outside it are clamped to it. */
  readonly range?: {readonly minimum?: number; readonly maximum?: number};
}

/**
 * A text tag that moves or fades each glyph of its run (`[bounce]...[/bounce]`):
 * `x` and `y` (logical pixels added to the glyph's position) and `alpha`
 * (0-1, times the text's) are expressions of `i`, `n`, `t`, `pi` and the
 * parameters (text-tags.ts). Omitted: 0, 0 and 1.
 */
export interface ExtensionTextTag {
  readonly name: string;
  readonly displayName?: string;
  readonly description?: string;
  readonly parameters?: readonly ExtensionTextTagParameter[];
  readonly x?: string;
  readonly y?: string;
  readonly alpha?: string;
}

export interface ExtensionAction {
  readonly id: string;
  readonly displayName?: string;
  readonly description?: string;
  readonly labels?: ExtensionLocalizedText;
  readonly descriptions?: ExtensionLocalizedText;
  readonly category?: string;
  readonly reentry?: "allow" | "ignoreWhileRunning" | "restart";
  readonly capabilities?: readonly string[];
  readonly safety?: ExtensionSafety;
  readonly parameters: readonly ExtensionParameter[];
}

/**
 * An extension manifest (`<id>.pxextension`). It has a game side (`entry` and
 * the fields beside it) and, from schemaRevision 2, a Studio side (`studio`);
 * at least one. Revision 1 always has the game side and never `studio`.
 * Without `entry` (a Studio-only extension) `language`, `capabilities`,
 * `commands` and `actions` are absent or empty; `hasGameSide` tells them apart.
 */
/** One path of an extension's published UI data (`uiData`). @experimental */
export interface ExtensionUiDataEntry {
  readonly type: "string" | "number" | "integer" | "boolean" | "list" | "object";
  /** A list's item fields, bound as `item.<field>`. */
  readonly fields?: readonly string[];
  readonly description?: string;
  /** Its description in each editor language. */
  readonly descriptions?: ExtensionLocalizedText;
}

export interface ExtensionManifest {
  readonly format: "PrismatiXExtension";
  readonly schemaRevision: 1 | 2;
  /** TypeScript sources are bundled to JavaScript by the PrismatiX CLI. Present with `entry`. */
  readonly language?: "javascript" | "typescript";
  readonly id: string;
  readonly version: string;
  readonly requiredEngineVersion: string;
  /**
   * The game side: a .js entry, or a .ts entry that the CLI bundles (with its
   * imports) into one .js module. Absent in a Studio-only extension.
   */
  readonly entry?: string;
  /** ES modules that the entry is allowed to import, relative to this manifest. */
  readonly modules?: readonly string[];
  readonly capabilities?: readonly ExtensionCapability[];
  /**
   * The platforms the extension runs on; omitted means every platform. An
   * extension with `native` libraries runs only where it has one, never on
   * the Web.
   */
  readonly platforms?: readonly ExtensionPlatform[];
  /** Signed C ABI libraries (layer 2); see docs/native-extensions.md. */
  readonly native?: ExtensionNative;
  /**
   * Where ctx.net.fetch may go, with the "net" capability: whole origins
   * (https://host[:port]; http:// only for localhost and 127.0.0.1). Shown at install.
   * @experimental
   */
  readonly net?: {readonly origins: readonly string[]};
  readonly safety?: ExtensionSafety;
  readonly commands?: readonly ExtensionCommand[];
  readonly actions?: readonly ExtensionAction[];
  /** The Studio side (schemaRevision 2); see docs/studio-extensions.md. Never part of a game. */
  readonly studio?: ExtensionStudio;
  /** Screens the extension brings (game side only); see docs/extensions-sharing.md. */
  readonly ui?: ExtensionUi;
  /**
   * The extension's own UI text by key (`ext.<name>.<key>`) and language
   * (`{"en": "typing…", "ja": "入力中…"}`). `ctx.ui.text(key)` shows the
   * project's translation (prismatix l10n), else this text in the player's
   * language, else in the project's source language. See docs/localization.md.
   */
  readonly strings?: Readonly<Record<string, Readonly<Record<string, string>>>>;
  /**
   * The release line of the extension API it is written for ("0.1"): a
   * Player of an earlier line refuses it (validate: PXBUILD1015). Members
   * documented `@since` a later line are not in it.
   */
  readonly apiVersion?: string;
  /**
   * The UI data it publishes with `ctx.ui.setData`, by path
   * (`ext.<name>.<key>`) and type; a list names its items' fields. validate
   * checks screens' bindings under a name an extension declares (PXBUILD1100,
   * PXBUILD1102).
   * @experimental
   */
  readonly uiData?: Readonly<Record<string, ExtensionUiDataEntry>>;
  /** Text tags that move or fade glyphs (`[bounce]...[/bounce]`); see text-tags.ts. */
  readonly textTags?: readonly ExtensionTextTag[];
  /**
   * Controls it adds to screens' slots (`hud.quick-menu`, `hud.corner`,
   * `title.menu`, `settings.extra`, or a place a project's screen names):
   * each a screen whose root's controls go into the place; see ui-slots.ts.
   * @experimental
   */
  readonly slots?: readonly ExtensionUiSlot[];
  /**
   * Events it emits for other extensions (`provides`, with a JSON Schema of
   * the payload) and hears from them (`consumes`); validate warns when a
   * consumed event has no provider in the project (PXBUILD1144).
   */
  readonly data?: readonly ExtensionDataFile[];
  /** Render effects it brings (`.pxeffect` beside the manifest): they join the project's effects by id. */
  readonly effects?: readonly {readonly id: string; readonly source: string}[];
  readonly events?: {
    readonly provides?: readonly {readonly name: string; readonly description?: string; readonly payload?: JsonValue}[];
    readonly consumes?: readonly {readonly name: string; readonly optional?: boolean}[];
  };
}

/**
 * Screens an extension brings: route -> a TSX screen (in a project) or its
 * compiled `.pxui` (in a package), relative to the manifest. A project's own
 * `uiEntryPoints` entry for the same route wins.
 */
/** One entry of a manifest's `slots`. @experimental */
export interface ExtensionUiSlot {
  /** "<route>.<place>", such as "hud.quick-menu" (stockUiSlots lists the stock screens' places). */
  readonly slot: string;
  /** A TSX screen in a project, its compiled .pxui in a package, relative to the manifest. */
  readonly screen: string;
}

export interface ExtensionUi {
  readonly routes: Readonly<Record<string, string>>;
}

/** A manifest with a game side: what validate, build, run and pack of a game use. */
export type GameExtensionManifest = ExtensionManifest & {
  readonly entry: string;
  readonly language: "javascript" | "typescript";
  readonly capabilities: readonly ExtensionCapability[];
  readonly commands: readonly ExtensionCommand[];
  readonly actions: readonly ExtensionAction[];
};

/** What a Studio side may do; v1 has only files inside the project. */
export type ExtensionStudioPermission = "project.read" | "project.write";

/** The `studio` object of a manifest: a module PrismatiX Studio loads in a sandboxed frame. */
export interface ExtensionStudio {
  /** Built ESM JavaScript, relative to the manifest. */
  readonly entry: string;
  /** A SemVer range of Studio versions, like requiredEngineVersion. */
  readonly requiredStudioVersion: string;
  readonly permissions?: readonly ExtensionStudioPermission[];
  readonly contributes?: ExtensionStudioContributions;
}

export interface ExtensionStudioContributions {
  readonly assetTypes?: readonly ExtensionStudioAssetType[];
  readonly inspectors?: readonly ExtensionStudioInspector[];
  readonly parameterOptions?: readonly ExtensionStudioParameterOptions[];
  readonly importers?: readonly ExtensionStudioImporter[];
}

/**
 * An item in Studio's Assets import menu. The user picks a folder (`directory`)
 * or files; the Studio side answers which picked files to copy into which
 * project folder, and Studio copies them once the user confirms.
 */
export interface ExtensionStudioImporter {
  /** Unique within the extension; the Studio side registers it with `studio.importers.register(id, ...)`. */
  readonly id: string;
  readonly displayName: string;
  readonly description?: string;
  readonly pick: "directory" | "files";
  /** pick `files` only: file-name globs the picker offers. */
  readonly accept?: readonly string[];
}

/** Files Studio's asset browser classifies as one type, by file name, without running code. */
export interface ExtensionStudioAssetType {
  /** Unique within the extension; fully qualified as `<extension id>:<id>`. */
  readonly id: string;
  readonly displayName: string;
  readonly description?: string;
  /** 1 to 16 file-name globs (`*` and `?`, case-insensitive), e.g. `*.model3.json`. */
  readonly patterns: readonly string[];
}

/** The built-in asset kinds an inspector may name besides the extension's own asset types. */
export type ExtensionStudioBuiltinAssetKind = "image" | "audio" | "video" | "font" | "text";

export interface ExtensionStudioInspector {
  /** An `assetTypes[].id` of the same extension, or a built-in kind. At most one inspector per asset type. */
  readonly assetType: string;
  readonly displayName?: string;
  readonly description?: string;
}

/** A provider of parameter choices that `optionsFrom: {provider}` names. */
export interface ExtensionStudioParameterOptions {
  /** Unique within the extension; fully qualified as `<extension id>:<id>`. */
  readonly id: string;
  readonly displayName?: string;
  readonly description?: string;
}

export type ExtensionCapability = "runtime" | "animation" | "ui" | "audio" | "video" | "persistence" | "input" | "render" |
  "raw.mesh" | "raw.texture" | "raw.target" | "native" | "net";

export type ExtensionPlatform = "win32-x64" | "win32-arm64" | "linux-x64" | "linux-arm64" | "darwin-x64" | "darwin-arm64" | "android-arm64" | "web";
/** The platforms a native library can be built for. */
export type NativeExtensionPlatform = "win32-x64" | "win32-arm64" | "linux-x64" | "linux-arm64" | "darwin-x64" | "darwin-arm64" | "android-arm64";

export interface ExtensionNativeFile {
  readonly path: string;
  /** Filled by pack. */
  readonly sha256?: string;
}

/**
 * A file the game's maker supplies (a vendor runtime that may not be
 * redistributed, such as Live2D's Cubism Core). It is never in a package,
 * never pinned by the manifest and not covered by the signature; packing a
 * game copies it from NativeUserFiles/ or PRISMATIX_NATIVE_USER_FILES into
 * the library's Plugins folder, where the library finds it through
 * `plugin_directory`.
 */
export interface ExtensionNativeUserFile {
  /** A file name (no folders). */
  readonly name: string;
  /** Where to get it, shown when it is missing and when installing. */
  readonly hint?: string;
  /** When given, the only accepted SHA-256 values (an allow list). */
  readonly sha256s?: readonly string[];
}

export interface ExtensionNativeLibrary {
  /** The .dll, .so or .dylib, relative to the manifest (`native/<platform>/<file>`). */
  readonly path: string;
  /** Filled by pack. */
  readonly sha256?: string;
  /** ECDSA P-256 over the native descriptor (`nativeSignatureMessage`), filled by pack. */
  readonly signature?: string;
  /** Libraries it loads from its own folder (pinned by SHA-256 and covered by the signature). */
  readonly files?: readonly ExtensionNativeFile[];
  /** Files the game's maker supplies; see ExtensionNativeUserFile. */
  readonly userFiles?: readonly ExtensionNativeUserFile[];
}

export interface ExtensionNative {
  /** The major PxHostApi ABI version the libraries are built against. */
  readonly abi: number;
  /** Service names the libraries register; the extension's script may call only these. */
  readonly services: readonly string[];
  /** Uncompressed P-256 public key (hex), filled by pack from --signing-key. */
  readonly publicKey?: string;
  readonly libraries: Readonly<Partial<Record<NativeExtensionPlatform, ExtensionNativeLibrary>>>;
}

export interface CharacterExpression {
  readonly id: string;
  readonly name: string;
  readonly aliases: readonly string[];
  readonly assetId: string;
  /** Face shown in the message window while this expression speaks. */
  readonly faceAssetId?: string;
}

export interface CharacterDocument {
  readonly format: "PrismatiXCharacter";
  readonly schemaRevision: 1;
  readonly id: string;
  readonly displayName: string;
  /** Optional Story speaker names by locale; falls back to displayName. */
  readonly displayNames?: Readonly<Record<string, string>>;
  /** Colour of the speaker name in the message window, `#RRGGBB(AA)`. */
  readonly nameColor?: string;
  /** The speaker name's look in the message window; `color` wins over `nameColor`. */
  readonly nameStyle?: CharacterNameStyle;
  readonly aliases: readonly string[];
  /** On-stage size used when a Story line gives none (see `CharacterStage`). */
  readonly stage?: CharacterStage;
  readonly defaultExpressionId?: string | null;
  readonly expressions: readonly CharacterExpression[];
}

/**
 * How a character's name looks on the HUD's speaker label while they speak.
 * Every field is optional and overrides only that part of the label's
 * authored look; the next speaker without a style gets it back. Colours are
 * `#RRGGBB` or `#RRGGBBAA`.
 */
export interface CharacterNameStyle {
  /** Name fill; wins over `nameColor`. */
  readonly color?: string;
  /** Fill gradient, top to bottom unless the third entry is "horizontal". */
  readonly gradient?: readonly [from: string, to: string] |
    readonly [from: string, to: string, direction: "vertical" | "horizontal"];
  readonly outlineColor?: string;
  /** Outline width in pixels, 0..12. */
  readonly outlineSize?: number;
  /** Drop shadow; x and y default to 2, blur (0..8) to 0. */
  readonly shadow?: {readonly color: string; readonly x?: number; readonly y?: number; readonly blur?: number};
  /** Project font file for the name only. */
  readonly font?: string;
  /** Faux bold: `true` (about 4% of the font size) or pixels added on each side of the glyphs, 0..4. */
  readonly bold?: boolean | number;
  /** Faux italic: `true` (12 degrees) or a slant in degrees, -20..20. */
  readonly italic?: boolean | number;
  /** Name plate picture, published to the HUD as `dialogue.speakerPlate`. */
  readonly plate?: string;
}

/**
 * A character's default placement. A fresh `[show]` without `scale=` / `y=`
 * uses these instead of 1 and 0; a character already on stage keeps its own.
 */
export interface CharacterStage {
  /** Sprite scale, > 0 (1 = native pixels). */
  readonly scale?: number;
  /** Vertical offset in pixels from standing on the bottom edge; positive is down. */
  readonly y?: number;
  /**
   * Which point across the picture's width stands on a stage position, from
   * 0 (its left edge) to 1 (its right edge); 0.5, the middle, when left out.
   */
  readonly anchor?: number;
}

export interface GameVariable {
  readonly name: string;
  /** `list`: ordered items; `table`: name -> value entries (text or numbers). */
  readonly type: "boolean" | "integer" | "number" | "string" | "list" | "table";
  /** A list's default is an array, a table's an object, of text and numbers. */
  readonly default: JsonPrimitive | readonly (string | number)[] | {readonly [key: string]: string | number};
  readonly scope: "session" | "profile";
  /** A number's range (`[var hp=50 min=0 max=100]`): a meter's ends and `vars.<name>.percent`. */
  readonly minimum?: number;
  readonly maximum?: number;
  /** Keep every value the Story sets inside the range (`[var hp=50 min=0 max=100 clamp]`). */
  readonly clamp?: boolean;
  /** A list or table of this catalogue's record ids (`[var bag=[] catalog=items]`). */
  readonly catalog?: string;
}

/** Text in one language, or one per language (BCP 47 tag -> text). */
export type CatalogText = string | {readonly [locale: string]: string};

/** One record of a project catalogue: an item, a place, a person. */
export interface CatalogRecord {
  readonly id: string;
  readonly name?: CatalogText;
  readonly description?: CatalogText;
  /** A project picture (Assets/...), shipped with the game. */
  readonly picture?: string;
  /** Free fields: text, a number, a flag or text per language. */
  readonly fields?: {readonly [name: string]: string | number | boolean | CatalogText};
}

/** A project catalogue (`catalogs` in the game catalog). */
export interface GameCatalogDefinition {
  readonly description?: string;
  readonly records: readonly CatalogRecord[];
}

interface GameDocumentBase {
  readonly format: "PrismatiXGame";
  readonly variables: readonly GameVariable[];
  readonly gallery?: readonly JsonValue[];
  readonly unlockables?: readonly JsonValue[];
  /** The project's catalogues: id -> records a list or table names by id. */
  readonly catalogs?: {readonly [id: string]: GameCatalogDefinition};
}

export type GameDocument = GameDocumentBase & {readonly schemaRevision: 1;
  readonly inputActions?: readonly GameInputAction[]};

/** Portable named input actions; hosts may bind additional behavior to an id. */
export interface GameInputAction {
  readonly id: string;
  readonly context: string;
  readonly keys?: readonly string[];
  /** Wheel movement needed in one frame; omit threshold for any nonzero movement. */
  readonly wheel?: {readonly direction: "up" | "down"; readonly threshold?: number} |
                   {readonly direction: "none"};
  /** Player route opened when this action is pressed in its context. */
  readonly route?: string;
  /** Dispatch this command through the Player UI action sink. */
  readonly uiAction?: {readonly command: string; readonly argument?: string};
}

export interface StoryCompileContext {
  readonly documentId: string;
  /**
   * For a project build: what the author wrote for a name the build made
   * up (a scene's renamed labels), so no diagnostic shows a made-up name.
   */
  readonly authorNames?: {get(name: string): string | undefined};
  readonly committedRevision?: number;
  readonly locale?: string;
  readonly characters?: readonly CharacterDocument[];
  readonly game?: GameDocument;
  readonly extensions?: readonly ExtensionManifest[];
  /** Optional author aliases. Paths remain valid without appearing here. */
  readonly resources?: Readonly<Record<string, string>>;
  /** Stable-identity catalog used to normalize bare UUIDs and asset tokens. */
  readonly resourceAssets?: readonly ProjectAssetDescriptor[];
  /** Short-name lookup for resources under the project's `storyAssets` roots. */
  readonly storyAssets?: StoryAssetIndex;
  /** Project-wide macros from the `storyMacros` files; see createStoryMacroLibrary. */
  readonly storyMacros?: StoryMacroLibrary;
  /** Stock performances and the project's `storyPerformances` files; see createStoryPerformanceLibrary. */
  readonly performances?: import("./story-performances.js").StoryPerformanceLibrary;
  /** Layered portrait descriptors for `[face]`; see createStoryPortraitIndex. */
  readonly portraits?: StoryPortraitIndex;
  /**
   * A `[bg]` or sprite name no file answers: "error" (the default), or
   * "placeholder": a PXSTORY1160 warning and the name kept for the Player to
   * draw a labelled stand-in (development runs only; build and pack refuse it).
   */
  readonly missingImages?: "error" | "placeholder";
}

export interface StoryCompileResult {
  readonly runtimeIr?: RuntimeIrDocument;
  readonly sourceMap?: RuntimeSourceMap;
  /** Project-relative binary/text resources required by the emitted program. */
  readonly resourceDependencies?: readonly string[];
  /** First authored command responsible for each resolved resource. */
  readonly resourceLocations?: readonly {readonly source: string;
    readonly span: SourceSpan}[];
  readonly diagnostics: readonly AuthoringDiagnostic[];
  readonly valid: boolean;
}
