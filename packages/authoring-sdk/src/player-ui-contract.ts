import type {AuthoringDiagnostic, ExtensionUiDataEntry, JsonValue} from "./types.js";
import {textTemplatePlaceholders} from "./ui-text-template.js";

/**
 * What the stock Player reads from and writes into authored route UI. It
 * finds some controls by name and publishes ViewModel data under reserved
 * roots; a misspelled name or path used to fail silently at runtime.
 */
type JsonObject = Record<string, JsonValue>;

const labelTypes = ["Label", "RichTextLabel"];
// Any runtime type: the Player only checks that the control exists or shows it.
const anyType: readonly string[] = [];
const saveLoadNodes = {
  Slots: ["GridView"], SlotButton: ["Button", "TextureButton"],
  SaveLoadConfirm: anyType, SaveLoadError: anyType, SlotComment: ["LineEdit"],
};
// Route-scoped node names the Player looks up, and the types it casts to.
// PlayerUiContractTests keeps this in step with the C++ lookups.
const namedNodes: Readonly<Record<string, Readonly<Record<string, readonly string[]>>>> = {
  hud: {
    Speaker: labelTypes, Dialogue: labelTypes, NVLText: labelTypes,
    ModeState: labelTypes, ChapterNotice: labelTypes, MusicNotice: labelTypes,
    SkipHint: labelTypes, Choices: ["VBoxContainer"],
    NoticePanel: ["EdgeRevealContainer"], EdgeToolbar: ["EdgeRevealContainer"],
    // What a quick save or load says (GalgameUI::ShowSaveNotice).
    SaveNotice: ["EdgeRevealContainer"], SaveNoticeText: labelTypes,
    ChapterNumber: ["SpriteText"], ChapterBanner: anyType, ChoiceList: anyType,
    Face: ["TextureRect"], NVLPanel: anyType, ADVPanel: anyType, MessageWindow: anyType,
    DockArea: anyType,
    // Under letterbox bars the window gives way to this subtitle band (GalgameUI::PresentCinema).
    CinemaBand: anyType, CinemaLine: labelTypes,
    // The click-wait mark: moved to just after the line's last glyph (player.clickWaitMark).
    WaitGlyph: anyType,
    // Story [input] types into this field (PlayerActions BeginTextInput).
    TextInput: ["LineEdit"],
  },
  save: saveLoadNodes,
  load: saveLoadNodes,
  settings: {
    Master: ["Slider"], BGM: ["Slider"], SE: ["Slider"], Voice: ["Slider"],
    TextSpeed: ["Slider"], Fullscreen: ["CheckBox"], HighContrast: ["CheckBox"],
    ReducedMotion: ["CheckBox"], SelfVoicing: ["CheckBox"], SkipRead: ["CheckBox"],
    Language: ["OptionButton"], MuteMasterLabel: labelTypes, MuteBGMLabel: labelTypes,
    MuteSELabel: labelTypes, MuteVoiceLabel: labelTypes,
  },
  gallery: {Items: ["GridView"]},
  backlog: {Entries: ["ListView"]},
  licenses: {Entries: ["ListView"]},
  flowchart: {scenejumpButton: ["Button", "TextureButton"], FlowSelectedItem: labelTypes,
    FlowSelectedHeading: labelTypes, FlowSelectedDetails: labelTypes},
  music: {MusicVolume: ["Slider"]},
  extra: {MusicVolume: ["Slider"]},
};
// Names the Player finds in whichever route is showing.
const anyRouteNodes: Readonly<Record<string, readonly string[]>> = {
  ConfirmDialog: anyType, DialogYes: anyType, TitleConfirm: anyType, SystemConfirm: anyType,
};
// Name prefixes the Player completes at runtime (per voice profile or slot).
const namedNodePrefixes = ["VoiceProfile_", "VoiceProfileValue_", "VoiceProfileMute_", "Slot"];

/**
 * The controls the stock Player finds by name: per route (`hud`, `save`,
 * `settings`, ...), in whichever route is showing (`anyRoute`), and by
 * name prefix. Each name maps to the runtime types the Player casts it to;
 * an empty list means any type. For editors that show which names matter.
 */
export interface PlayerNamedNodeTable {
  readonly routes: Readonly<Record<string, Readonly<Record<string, readonly string[]>>>>;
  readonly anyRoute: Readonly<Record<string, readonly string[]>>;
  readonly prefixes: readonly string[];
}

export function playerNamedNodes(): PlayerNamedNodeTable {
  const copy = (table: Readonly<Record<string, readonly string[]>>) =>
    Object.fromEntries(Object.entries(table).map(([name, types]) => [name, [...types]]));
  return {
    routes: Object.fromEntries(Object.entries(namedNodes).map(([route, table]) => [route, copy(table)])),
    anyRoute: copy(anyRouteNodes),
    prefixes: [...namedNodePrefixes],
  };
}

/** Every control name the stock Player looks up, for contract drift tests. */
export function playerLookupNames(): {readonly names: ReadonlySet<string>;
  readonly prefixes: readonly string[]} {
  return {names: new Set([...Object.values(namedNodes).flatMap(Object.keys),
    ...Object.keys(anyRouteNodes)]), prefixes: namedNodePrefixes};
}

const itemFields: Readonly<Record<string, readonly string[]>> = {
  "saveLoad.slots": ["key", "number", "argument", "image", "occupied", "title", "subtitle",
    "comment", "pending", "enabled", "date", "chapter", "line", "speaker", "group",
    // GalgameUI::ShowSaveLoad: the quick and auto tags as booleans and a
    // label in the player's language.
    "isQuick", "isAuto", "groupLabel"],
  "gallery.items": ["key", "title", "image", "enabled", "locked"],
  "backlog.entries": ["key", "speaker", "text", "voice", "choice"],
  "dialogue.choices": ["key", "text", "rect", "enabled", "disabled", "reason"],
};

const reservedRoots = new Set(["dialogue", "chapter", "music", "saveLoad", "gallery", "backlog",
  "settings", "title", "system", "replay", "profileFlags", "musicUnlocked", "sceneUnlocked",
  "dialog", "options", "strings", "platform"]);

/** Player operations `player.confirmations` may ask before. */
export const confirmableOperations = ["quickSave", "quickLoad", "save", "overwrite", "load",
  "returnToTitle", "exit", "backlogJump", "previousChoice", "nextChoice", "resetSettings",
  "deleteSave", "copySave", "moveSave"] as const;

/** Player behaviours a `player.options` entry may bind with `binds`. */
export const optionBindings = ["textSpeed", "autoWait", "skipUnread", "messageWindowOpacity",
  "dimReadText", "uiEffects", "font", "keepSkipAfterChoice", "keepAutoAfterChoice",
  "cursorHideDelay", "dialogCursorWarp", "dockPinned", "messageFace"] as const;

/** Dialog kinds the project's confirmations show; each publishes `dialog.kind.<kind>`. */
export function playerDialogKinds(settings: Readonly<Record<string, JsonValue>>): string[] {
  const kinds = Object.entries(object(settings["player.confirmations"]) ?? {})
    .filter(([operation]) => (confirmableOperations as readonly string[]).includes(operation))
    .map(([operation, confirm]) => object(confirm)?.kind ?? operation)
    .filter((kind): kind is string => typeof kind === "string");
  return [...new Set(kinds)];
}

export interface PlayerUiContractInput {
  readonly uiEntryPoints: Readonly<Record<string, string>>;
  readonly settings?: Readonly<Record<string, JsonValue>>;
  /** Profile-scoped catalog variables published as `profileFlags.<name>`. */
  readonly profileVariables?: readonly string[];
  /** Locale string keys, published as `strings.<key>`. */
  readonly localeStrings?: readonly string[];
  /** The game's Story variables, published under `vars.` (storyVariableUiPaths). */
  readonly storyVariables?: readonly {readonly name: string; readonly type: string;
    readonly minimum?: number; readonly maximum?: number}[];
  /** The UI data the game's extensions declare (their manifests' `uiData`), by path. */
  readonly extensionUiData?: Readonly<Record<string, ExtensionUiDataEntry>>;
}

/**
 * Whether an extension declares `path` (a binding under `ext.`): undefined
 * when no extension declares anything under its `ext.<name>`, so it is not
 * checked; else the declared paths it could have meant when it is not one.
 */
export function extensionUiDataPath(path: string, declared: Readonly<Record<string, ExtensionUiDataEntry>>):
  {readonly known: boolean; readonly candidates: readonly string[]} | undefined {
  const namespace = path.split(".").slice(0, 2).join(".");
  const keys = Object.keys(declared).filter((key) => key.split(".").slice(0, 2).join(".") === namespace);
  if (keys.length === 0) return undefined;
  const known = keys.some((key) => {
    const type = declared[key]!.type;
    return path === key || (type === "object" && (path.startsWith(`${key}.`) || path.startsWith(`${key}[`))) ||
      (type === "list" && (path === `${key}.count` || path === `${key}.empty` || path.startsWith(`${key}[`)));
  });
  return {known, candidates: keys.flatMap((key) =>
    declared[key]!.type === "list" ? [key, `${key}.count`, `${key}.empty`] : [key])};
}

/** A Story variable's UI data: the path and the type a control gets. */
export interface StoryVariableUiPath {
  readonly path: string;
  readonly type: "number" | "string" | "boolean" | "integer" | "array";
}

/**
 * The paths the Player (and both Previews) publish for the game's Story
 * variables, so any screen binds them without script: `vars.<name>` (a
 * number as a Number, text as a String, a flag as a Bool; not for lists and
 * tables), `vars.<name>.text` (as `{name}` shows it in a line), for a
 * list or table `vars.<name>.items` (each `{key, text, value}`) and
 * `vars.<name>.count`, and for a number with a range `vars.<name>.percent`
 * (0 to 1), `.minimum` and `.maximum`.
 */
export function storyVariableUiPaths(variables: readonly {readonly name: string; readonly type: string;
  readonly minimum?: number; readonly maximum?: number}[]): StoryVariableUiPath[] {
  return variables.flatMap((variable): StoryVariableUiPath[] => {
    const root = `vars.${variable.name}`;
    if (variable.type === "list" || variable.type === "table")
      return [{path: `${root}.items`, type: "array"}, {path: `${root}.count`, type: "integer"},
        {path: `${root}.empty`, type: "boolean"}, {path: `${root}.text`, type: "string"}];
    const type = variable.type === "boolean" ? "boolean" : variable.type === "string" ? "string" : "number";
    // A number with a declared range: its ends and its share of it (0 to 1).
    const ranged = type === "number" && variable.minimum !== undefined && variable.maximum !== undefined
      ? (["percent", "minimum", "maximum"] as const).map((field) => ({path: `${root}.${field}`, type: "number" as const}))
      : [];
    return [{path: root, type}, ...(type === "string" ? [{path: `${root}.empty`, type: "boolean" as const}] : []),
      {path: `${root}.text`, type: "string"}, ...ranged];
  });
}

function object(value: unknown): JsonObject | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as JsonObject : undefined;
}

// player.profileUiData publishes a boolean per condition, and an integer plus
// `.is<N>` booleans per {cases} entry.
function profileUiDataPaths(data: JsonObject): string[] {
  return Object.entries(data).flatMap(([key, rule]) => {
    const cases = object(rule)?.cases;
    if (!Array.isArray(cases)) return [key];
    const values = new Set([Number(object(rule)?.default ?? 0)]);
    for (const item of cases) {
      const value = object(item)?.value;
      if (typeof value === "number") values.add(value);
    }
    return [key, ...[...values].map((value) => `${key}.is${value}`)];
  });
}

function range(prefix: string, count: number): string[] {
  return Array.from({length: count}, (_, index) => `${prefix}${index + 1}`);
}

/** Every ViewModel path the stock Player publishes for this project. */
export function playerUiDataPaths(input: PlayerUiContractInput): ReadonlySet<string> {
  const settings = input.settings ?? {};
  const pages = Number(object(settings["player.saveLayout"])?.pages ?? 1);
  const tracks = Array.isArray(settings["player.musicTracks"])
    ? settings["player.musicTracks"] as JsonValue[] : [];
  const voiceProfiles = object(settings["player.voiceProfiles"])?.ids;
  const stems = tracks.filter((track): track is string => typeof track === "string")
    .map((track) => track.slice(track.lastIndexOf("/") + 1).replace(/\.[^.]+$/u, ""));
  return new Set([
    "dialogue.speaker", "dialogue.text", "dialogue.choices", "chapter.title", "music.title",
    "saveLoad.slots", "gallery.items", "backlog.entries", "title.confirm.visible",
    ...["fullscreen", "windowed", "skipReadOnly", "skipAll", "masterValue", "bgmValue",
      "seValue", "voiceValue", "textSpeedValue", "textScaleValue", "duckOn", "duckOff",
      "voiceCarryOn", "voiceCarryOff", "preview", "previewWaiting"].map((field) => `settings.${field}`),
    ...["visible", "save", "load", "overwrite", "delete"].map((field) => `saveLoad.confirm.${field}`),
    "saveLoad.error.visible", "saveLoad.deleteMode", "saveLoad.pageText", "notice.text",
    // Export logs: the offer after a crash, and what the last export said.
    "system.crashReport", "logs.exported", "logs.message",
    ...["visible", "copy", "move", "slot"].map((field) => `saveLoad.pending.${field}`),
    ...["visible", "slot"].map((field) => `saveLoad.comment.${field}`),
    ...["visible", "reset", "exit"].map((field) => `system.confirm.${field}`),
    ...range("settings.page", 4), ...range("replay.page", 4),
    ...range("saveLoad.page", Number.isSafeInteger(pages) && pages > 0 ? pages : 1),
    ...profileUiDataPaths(object(settings["player.profileUiData"]) ?? {}),
    ...Array.from({length: 24}, (_, index) =>
      `sceneUnlocked.scene${String(index + 1).padStart(2, "0")}`),
    ...stems.map((stem) => `musicUnlocked.${stem}`),
    ...(input.profileVariables ?? []).map((name) => `profileFlags.${name}`),
    ...(input.localeStrings ?? []).map((key) => `strings.${key}`),
    "dialogue.nvl", "dialogue.face", "dialogue.hasSpeaker", "dialogue.waiting",
    "dialogue.choiceTimed", "dialogue.choiceTimeLeft", "dialogue.choiceTimePercent", "dialogue.choiceSecondsLeft", "settings.timedChoices",
    "dialogue.speakerPlate", "dialogue.hasSpeakerPlate",
    "hud.auto", "hud.skip", "dialog.visible", "dialog.skipNext", "platform.touch",
    "platform.os", "platform.mobile", "platform.desktop",
    "input.visible", "input.prompt",
    // The Stage's dressing a HUD may follow: letterbox bars (a share of the
    // screen height each) and the caption on screen (for a status label).
    "stage.letterbox", "stage.letterboxOn", "stage.caption",
    // The player's language, which formatted numbers and text templates follow.
    "ui.locale",
    // The stock screens' words in the player's language (a project's locale
    // string ui.<key> replaces one), for screens written in TSX.
    ...["title.start", "title.continue", "title.load", "title.gallery", "title.settings", "title.quit",
      "licenses.title", "back", "save.title", "load.title", "settings.title", "backlog.title", "gallery.title",
      "logs.export", "crash.message", "crash.save", "crash.dismiss"]
      .map((key) => `stockText.${key}`),
    ...playerDialogKinds(settings).map((kind) => `dialog.kind.${kind}`),
    ...["master", "bgm", "se", "voice"].map((bus) => `settings.muted.${bus}`),
    ...storyVariableUiPaths(input.storyVariables ?? []).map((entry) => entry.path),
    ...(Array.isArray(voiceProfiles) ? voiceProfiles : [])
      .filter((id): id is string => typeof id === "string")
      .map((id) => `settings.profileMuted.${id}`),
    ...Object.entries(object(settings["player.options"]) ?? {}).flatMap(([name, spec]) => {
      const choices = object(spec)?.choices;
      return [`options.${name}`, ...(Array.isArray(choices) ? choices : [])
        .filter((choice): choice is number => Number.isInteger(choice))
        .map((choice) => `options.${name}.is${choice}`)];
    }),
  ]);
}

/** The candidate within `maxDistance` edits of `value`, for "did you mean" hints. */
export function closestName(value: string, candidates: Iterable<string>,
  maxDistance = 3): string | undefined {
  let best: string | undefined;
  let bestDistance = Infinity;
  for (const candidate of candidates) {
    if (Math.abs(candidate.length - value.length) > maxDistance) continue;
    const previous = Array.from({length: candidate.length + 1}, (_, index) => index);
    for (let row = 1; row <= value.length; row += 1) {
      let diagonal = previous[0]!;
      previous[0] = row;
      for (let column = 1; column <= candidate.length; column += 1) {
        const above = previous[column]!;
        previous[column] = Math.min(above + 1, previous[column - 1]! + 1,
          diagonal + (value[row - 1] === candidate[column - 1] ? 0 : 1));
        diagonal = above;
      }
    }
    const distance = previous[candidate.length]!;
    if (distance < bestDistance) { bestDistance = distance; best = candidate; }
  }
  return bestDistance <= maxDistance ? best : undefined;
}

/**
 * Checks authored route UI against the Player's host contract: reserved
 * control names must have the runtime type the Player casts to, and
 * bindings under Player-owned roots must name data the Player publishes.
 * Paths declared in `player.uiData` are the author's own and are skipped.
 */
export function validatePlayerUiContract(input: PlayerUiContractInput,
  uiDocuments: ReadonlyMap<string, JsonValue>): readonly AuthoringDiagnostic[] {
  const diagnostics: AuthoringDiagnostic[] = [];
  const known = playerUiDataPaths(input);
  const variableTypes = new Map(storyVariableUiPaths(input.storyVariables ?? []).map((entry) => [entry.path, entry.type]));
  const extensionData = input.extensionUiData ?? {};
  // A list an extension declares with fields is checked like the Player's own.
  const listFields: Readonly<Record<string, readonly string[]>> = {...itemFields,
    ...Object.fromEntries(Object.entries(extensionData)
      .filter(([, entry]) => entry.type === "list" && entry.fields !== undefined)
      .map(([path, entry]) => [path, entry.fields!]))};
  const asksAnything = playerDialogKinds(input.settings ?? {}).length > 0;
  const authored = Object.keys(object(input.settings?.["player.uiData"]) ?? {});
  const isAuthored = (path: string) => authored.some((root) =>
    path === root || path.startsWith(`${root}.`) || path.startsWith(`${root}[`));
  const routes = new Map<string, string[]>();
  for (const [route, path] of Object.entries(input.uiEntryPoints)) {
    const compiled = path.replace(/\.[jt]sx$/u, ".pxui");
    for (const key of new Set([compiled, path]))
      routes.set(key, [...routes.get(key) ?? [], route]);
  }
  for (const [path, document] of uiDocuments) {
    const nodes = (Array.isArray(object(document)?.nodes) ? object(document)!.nodes as JsonValue[] : [])
      .map(object).filter((node): node is JsonObject => node !== undefined);
    const byId = new Map(nodes.map((node) => [node.id, node]));
    const documentRoutes = routes.get(path) ?? [];
    const contracts = [...documentRoutes.map((route) => namedNodes[route] ?? {}), anyRouteNodes];
    const hostName = (name: string) => contracts.some((contract) => contract[name] !== undefined) ||
      (documentRoutes.length > 0 && namedNodePrefixes.some((prefix) =>
        prefix !== "Slot" && name.startsWith(prefix)));
    // The Player searches the whole route for a name, and hover.<name> data
    // follows whichever control has it, so either would silently use only
    // the first match. Reusable components legitimately repeat child names
    // under different parents; siblings with one name are a mistake.
    const hovered = new Set(nodes.flatMap((node) => Object.values(object(node.bindings) ?? {}))
      .map((binding) => object(binding)?.path)
      .filter((bound): bound is string => typeof bound === "string" && bound.startsWith("hover."))
      .map((bound) => bound.slice(6)));
    const firstIndex = new Map<string, number>();
    const firstSibling = new Map<string, number>();
    nodes.forEach((node, index) => {
      if (typeof node.name !== "string" || node.name === "") return;
      const sibling = `${String(node.parentId)}\n${node.name}`;
      const first = firstIndex.get(node.name);
      const firstInParent = firstSibling.get(sibling);
      if (first === undefined) firstIndex.set(node.name, index);
      if (firstInParent === undefined) firstSibling.set(sibling, index);
      if (first === undefined) return;
      if (hostName(node.name))
        diagnostics.push({severity: "error", code: "PXBUILD1106",
          message: `The Player finds ${node.name} by name, but nodes[${first}] already uses it; only the first would work`,
          path, details: `nodes[${index}].name:${node.name}`});
      else if (firstInParent !== undefined || hovered.has(node.name))
        diagnostics.push({severity: "warning", code: "PXBUILD1107",
          message: `Control name ${node.name} is already used by nodes[${firstInParent ?? first}]` +
            (hovered.has(node.name) ? `; hover.${node.name} follows only one of them` : " in the same parent"),
          path, details: `nodes[${index}].name:${node.name}`});
    });
    if (documentRoutes.includes("hud") && nodes.length > 0 && !firstIndex.has("Dialogue"))
      diagnostics.push({severity: "warning", code: "PXBUILD1108",
        message: "The HUD has no control named Dialogue, so Story text is never shown; name the dialogue Label or RichTextLabel Dialogue",
        path});
    nodes.forEach((node, index) => {
      const name = typeof node.name === "string" ? node.name : "";
      if (name === "ConfirmDialog" && !asksAnything)
        diagnostics.push({severity: "warning", code: "PXBUILD1103",
          message: "ConfirmDialog is never shown because player.confirmations lists no operation",
          path, details: `nodes[${index}].name:${name}`});
      for (const contract of contracts) {
        const expected = contract[name];
        if (expected !== undefined && expected.length > 0 && typeof node.runtimeType === "string" &&
            !expected.includes(node.runtimeType))
          // The Player only skips a control whose type does not match, so
          // this is a lost behavior rather than a broken build.
          diagnostics.push({severity: "warning", code: "PXBUILD1101",
            message: `The Player looks up ${name} as ${expected.join(" or ")} but it is ${node.runtimeType}, so the Player ignores it; rename the node if that is intended`,
            path, details: `nodes[${index}].name:${name}`});
      }
      // Item bindings resolve against the nearest templated ancestor.
      let itemSource: string | undefined;
      for (let cursor: JsonObject | undefined = node; cursor !== undefined;
        cursor = byId.get(cursor.parentId as JsonValue)) {
        const source = object(cursor.itemSource)?.path;
        if (typeof source === "string") { itemSource = source; break; }
      }
      const bindings = object(node.bindings) ?? {};
      // A template's placeholders name data like a binding's path does.
      const templated = Object.entries(bindings).flatMap(([property, binding]) => {
        const template = object(binding)?.template;
        return typeof template === "string"
          ? textTemplatePlaceholders(template).map((placeholder) => [`${property}.template`, placeholder.path] as const)
          : [];
      });
      // A comparison takes Story numbers (vars.coins > 0); a number alone does not make visible or enabled true.
      for (const [property, raw] of Object.entries(bindings)) {
        const binding = object(raw);
        const compare = object(binding?.compare);
        const sides = [binding?.path, compare?.path].filter((side): side is string => typeof side === "string");
        if (compare !== undefined)
          for (const side of sides) {
            const type = variableTypes.get(side);
            if (type !== undefined && type !== "number" && type !== "integer")
              diagnostics.push({severity: "error", code: "PXBUILD1109",
                message: `A comparison needs numbers, but ${side} is ${type === "boolean" ? "a flag" : type}`,
                path, details: `nodes[${index}].bindings.${property}:${side}`});
          }
        else if ((property === "visible" || property === "enabled") && typeof binding?.path === "string" &&
            binding.formatter === undefined && binding.template === undefined && binding.format === undefined &&
            variableTypes.get(binding.path) === "number")
          diagnostics.push({severity: "warning", code: "PXBUILD2109",
            message: `${binding.path} is a number and ${property} takes true or false, so it is left unbound; ` +
              `compare it, e.g. ${binding.path} > 0`,
            path, details: `nodes[${index}].bindings.${property}:${binding.path}`});
      }
      for (const [property, bound] of [...Object.entries(bindings)
        .map(([key, binding]) => [key, object(binding)?.path] as const), ...templated,
      ...Object.entries(bindings).map(([key, binding]) => [`${key}.compare`, object(object(binding)?.compare)?.path] as const)]) {
        if (typeof bound !== "string") continue;
        if (bound.startsWith("item.") && itemSource !== undefined && listFields[itemSource]) {
          const field = bound.slice(5).split(/[.[]/u)[0]!;
          if (!listFields[itemSource]!.includes(field))
            diagnostics.push({severity: "error", code: "PXBUILD1102",
              message: `${itemSource} items have no field ${field}` +
                (closestName(field, listFields[itemSource]!) === undefined ? ""
                  : `; did you mean ${closestName(field, listFields[itemSource]!)}?`),
              path, details: `nodes[${index}].bindings.${property}:${bound}`});
          continue;
        }
        const extension = bound.startsWith("ext.") ? extensionUiDataPath(bound, extensionData) : undefined;
        if (extension !== undefined) {
          if (!extension.known) {
            const suggestion = closestName(bound, extension.candidates);
            diagnostics.push({severity: "error", code: "PXBUILD1100",
              message: `No extension declares UI data at ${bound} (its manifest's uiData)` +
                (suggestion === undefined ? "" : `; did you mean ${suggestion}?`),
              path, details: `nodes[${index}].bindings.${property}:${bound}`});
          }
          continue;
        }
        const root = bound.split(/[.[]/u)[0]!;
        const checked = reservedRoots.has(root) || (root === "vars" && input.storyVariables !== undefined);
        if (!checked || known.has(bound) || isAuthored(bound)) continue;
        const suggestion = closestName(bound, known);
        diagnostics.push({severity: "error", code: "PXBUILD1100",
          message: `The Player publishes no UI data at ${bound}` +
            (suggestion === undefined ? "" : `; did you mean ${suggestion}?`),
          path, details: `nodes[${index}].bindings.${property}:${bound}`});
      }
      const itemPath = object(node.itemSource)?.path;
      const extensionList = typeof itemPath === "string" && itemPath.startsWith("ext.")
        ? extensionUiDataPath(itemPath, extensionData) : undefined;
      if (typeof itemPath === "string" && extensionList !== undefined &&
          (!extensionList.known || extensionData[itemPath]?.type !== "list"))
        diagnostics.push({severity: "error", code: "PXBUILD1100",
          message: `No extension declares a UI list at ${itemPath} (its manifest's uiData, type list)`,
          path, details: `nodes[${index}].itemSource.path:${itemPath}`});
      if (typeof itemPath === "string" && (reservedRoots.has(itemPath.split(".")[0]!) ||
          (itemPath.startsWith("vars.") && input.storyVariables !== undefined)) &&
          !known.has(itemPath) && !isAuthored(itemPath))
        diagnostics.push({severity: "error", code: "PXBUILD1100",
          message: `The Player publishes no UI collection at ${itemPath}`,
          path, details: `nodes[${index}].itemSource.path:${itemPath}`});
    });
  }
  return diagnostics;
}
