import {canonicalJson} from "./canonical-json.js";
import {confusableStoryNames, isStoryVariableName, normalizeStoryName, storyNameHint} from "./story-names.js";
import type {AuthoringDiagnostic, GameDocument, GameVariable, JsonPrimitive, JsonValue, SourceSpan,
  StoryNode} from "./types.js";

/**
 * Story variable declarations: `[var affection=0]`, `[var met_aoi=false
 * scope=profile]`, `[var name="湊" type=string]`. A declaration emits no
 * operation; the build merges every declaration into the compiled game
 * catalog, exactly as if it had been written in the `.pxgame` file.
 */

const variableTypes = ["boolean", "integer", "number", "string", "list", "table"] as const;
/** The most items a list or table holds (the Player refuses more). */
export const storyCollectionLimit = 10_000;
const variableScopes = ["session", "profile"] as const;

export interface StoryVariableDeclaration extends GameVariable {
  readonly span: SourceSpan;
}

function issue(code: string, message: string, span: SourceSpan, details?: string): AuthoringDiagnostic {
  return {severity: "error", code, message, path: span.path, span,
    ...(details === undefined ? {} : {details})};
}

function inferredType(value: GameVariable["default"]): GameVariable["type"] {
  return Array.isArray(value) ? "list" : value !== null && typeof value === "object" ? "table"
    : typeof value === "boolean" ? "boolean"
    : typeof value === "number" ? Number.isInteger(value) ? "integer" : "number" : "string";
}

/**
 * Reads one `[var name=default scope=... type=...]` node. A `[var]` may give
 * a number a range, `min=0 max=100`, and `clamp` to keep every value set
 * inside it; `range: false` (a subroutine's parameters) reads `min` and
 * `max` as names instead.
 */
export function storyVariableDeclaration(node: StoryNode,
  diagnostics: AuthoringDiagnostic[], options: {readonly range?: boolean} = {}): StoryVariableDeclaration | undefined {
  // [var] and [local] are read alike; the hints show the command written.
  const command = node.name === "local" ? "local" : "var";
  const invalid = (message: string, span = node.span, hint = command === "local" ? "[local count=0], [local name=\"\"]"
    : "[var affection=0], [var met=false scope=profile], [var hero=\"湊\"]"): undefined => {
    diagnostics.push({...issue("PXSTORY1250", message, span), hint});
    return undefined;
  };
  let scope: string | undefined;
  let type: string | undefined;
  let variable: {name: string; raw: string; value: unknown; span: SourceSpan} | undefined;
  const ranged = command === "var" && options.range !== false;
  const bounds: {minimum?: number; maximum?: number; clamp?: boolean} = {};
  let catalog: string | undefined;
  for (const argument of node.arguments ?? []) {
    if (argument.name === "scope") scope = String(argument.value);
    else if (argument.name === "type") type = String(argument.value);
    else if (ranged && argument.name === "catalog") {
      if (typeof argument.value !== "string" || !/^[A-Za-z0-9][A-Za-z0-9._-]*$/u.test(argument.value))
        return invalid("catalog names a catalogue: letters, digits, . _ -", argument.span, "[var 背包=[] catalog=items]");
      catalog = argument.value;
    } else if (ranged && (argument.name === "min" || argument.name === "max")) {
      if (typeof argument.value !== "number" || !Number.isFinite(argument.value))
        return invalid(`${argument.name} must be a number`, argument.span, "[var 體力=50 min=0 max=100]");
      bounds[argument.name === "min" ? "minimum" : "maximum"] = argument.value;
    } else if (ranged && (argument.name === "clamp" || (argument.name === undefined && argument.raw.trim() === "clamp"))) {
      if (argument.name !== undefined && typeof argument.value !== "boolean")
        return invalid("clamp is true or false", argument.span, "[var 體力=50 min=0 max=100 clamp]");
      bounds.clamp = argument.name === undefined ? true : argument.value as boolean;
    } else if (argument.name === undefined)
      return invalid(`${command} takes name=default`, argument.span,
        `Give it a starting value: [${command} ${isStoryVariableName(argument.raw) ? argument.raw : "count"}=0]` +
        (isStoryVariableName(argument.raw) ? ` or [${command} ${argument.raw}=""]` : ""));
    else if (variable !== undefined)
      return invalid(`Declare one variable per [${command}]`, argument.span);
    else variable = {name: normalizeStoryName(argument.name), raw: argument.raw, value: argument.value, span: argument.span};
  }
  if (variable === undefined) return invalid(`${command} needs name=default, for example [${command} count=0]`);
  const hasRange = bounds.minimum !== undefined || bounds.maximum !== undefined || bounds.clamp !== undefined;
  if (!isStoryVariableName(variable.name))
    return invalid(`Variable name must be letters and digits of any language and _ (${variable.name})`,
      node.span, storyNameHint(variable.name, true));
  if (scope !== undefined && !(variableScopes as readonly string[]).includes(scope))
    return invalid("var scope must be session or profile");
  if (type !== undefined && !(variableTypes as readonly string[]).includes(type))
    return invalid("var type must be boolean, integer, number or string");
  // [var 所持品=[]] is a list, [var 回数={}] a table: of text and numbers.
  if (variable.value !== null && typeof variable.value === "object") {
    const entries = Array.isArray(variable.value) ? variable.value : Object.values(variable.value);
    if (!entries.every((entry) => typeof entry === "string" || (typeof entry === "number" && Number.isFinite(entry))))
      return invalid("A list or table holds text and numbers", variable.span,
        "[var 所持品=[]], [var 所持品=[\"薬草\", \"鍵\"]], [var 回数={}]");
    if (entries.length > storyCollectionLimit)
      return invalid(`A list or table holds at most ${storyCollectionLimit} items`, variable.span,
        "Split it into several variables");
    if (type !== undefined && type !== (Array.isArray(variable.value) ? "list" : "table"))
      return invalid(`Default for ${variable.name} does not match ${type}`, variable.span,
        "A list's default is written [ ] and a table's { }");
    if (hasRange) return invalid("min, max and clamp belong to a number", node.span, "[var 體力=50 min=0 max=100]");
    return {name: variable.name, type: Array.isArray(variable.value) ? "list" : "table",
      default: variable.value as GameVariable["default"],
      scope: (scope ?? "session") as GameVariable["scope"], ...(catalog === undefined ? {} : {catalog}), span: node.span};
  }
  if (variable.value === null)
    return invalid("var default must be a boolean, number, string, list [ ] or table { }", variable.span);
  if (catalog !== undefined)
    return invalid("catalog belongs to a list or table of the catalogue's ids", node.span, "[var 背包=[] catalog=items]");
  if (type === "list" || type === "table")
    return invalid(`Default for ${variable.name} does not match ${type}`, variable.span,
      "A list's default is written [ ] and a table's { }");
  let value = variable.value as JsonPrimitive;
  // An explicit string type keeps an unquoted default as written.
  if (type === "string" && typeof value !== "string") value = variable.raw;
  // A default written with a decimal point (`1.0`) is a number, not an integer.
  const decimal = typeof value === "number" && /^[+-]?\d*\.\d*(?:[eE][+-]?\d+)?$/u.test(variable.raw.trim());
  const resolvedType = (type ?? (decimal ? "number" : inferredType(value))) as GameVariable["type"];
  const matches = resolvedType === "integer" ? typeof value === "number" && Number.isSafeInteger(value)
    : resolvedType === "number" ? typeof value === "number" && Number.isFinite(value)
      : typeof value === resolvedType;
  if (!matches) return invalid(`Default for ${variable.name} does not match ${resolvedType}`, variable.span);
  if (hasRange) {
    if (resolvedType !== "integer" && resolvedType !== "number")
      return invalid("min, max and clamp belong to a number", node.span, "[var 體力=50 min=0 max=100]");
    if (bounds.minimum !== undefined && bounds.maximum !== undefined && bounds.minimum > bounds.maximum)
      return invalid(`min (${bounds.minimum}) is above max (${bounds.maximum})`, node.span,
        `[var ${variable.name}=${variable.raw} min=${bounds.maximum} max=${bounds.minimum}]`);
    if (bounds.clamp === true && bounds.minimum === undefined && bounds.maximum === undefined)
      return invalid("clamp needs min or max", node.span, `[var ${variable.name}=${variable.raw} min=0 max=100 clamp]`);
    if (bounds.clamp === true && ((bounds.minimum !== undefined && (value as number) < bounds.minimum) ||
        (bounds.maximum !== undefined && (value as number) > bounds.maximum)))
      return invalid(`${variable.name} starts at ${variable.raw}, outside min and max`, variable.span,
        "A clamped variable starts inside its range");
  }
  return {name: variable.name, type: resolvedType, default: value,
    scope: (scope ?? "session") as GameVariable["scope"],
    ...(bounds.minimum === undefined ? {} : {minimum: bounds.minimum}),
    ...(bounds.maximum === undefined ? {} : {maximum: bounds.maximum}),
    ...(bounds.clamp === true ? {clamp: true} : {}), span: node.span};
}

function same(left: GameVariable, right: GameVariable): boolean {
  return left.type === right.type && left.scope === right.scope && left.minimum === right.minimum &&
    left.maximum === right.maximum && (left.clamp === true) === (right.clamp === true) && left.catalog === right.catalog &&
    (left.default === right.default ||
      canonicalJson(left.default as JsonValue, false) === canonicalJson(right.default as JsonValue, false));
}

function describe(variable: GameVariable): string {
  const range = variable.minimum === undefined && variable.maximum === undefined ? ""
    : ` min ${variable.minimum ?? "-"} max ${variable.maximum ?? "-"}${variable.clamp === true ? " clamp" : ""}`;
  return `${variable.type} ${variable.scope} default ${JSON.stringify(variable.default)}${range}${
    variable.catalog === undefined ? "" : ` catalog ${variable.catalog}`}`;
}

/**
 * Adds Story declarations to a game catalog. Repeating an identical
 * declaration is allowed; any disagreement with another declaration or with
 * the catalog is `PXSTORY1251` at the later declaration.
 */
export function mergeStoryVariables(game: GameDocument, declarations: readonly StoryVariableDeclaration[],
  gameCatalogPath = "Content/game.pxgame"): {readonly game: GameDocument;
    readonly diagnostics: readonly AuthoringDiagnostic[]} {
  const diagnostics: AuthoringDiagnostic[] = [];
  // Story reads names in NFKC and the Player matches them exactly, so a
  // catalog name must already be in that form (`ｶﾈ` would never be found).
  for (const variable of game.variables)
    if (normalizeStoryName(variable.name) !== variable.name)
      diagnostics.push({severity: "error", code: "PXSTORY1250", path: gameCatalogPath,
        message: `Variable ${variable.name} in ${gameCatalogPath} is not written the way Story reads it`,
        hint: `Write it ${normalizeStoryName(variable.name)} (full-width and half-width forms are read as one name)`});
  const catalog = new Map(game.variables.map((variable) => [variable.name, variable]));
  const declared = new Map<string, StoryVariableDeclaration>();
  const added: GameVariable[] = [];
  for (const declaration of declarations) {
    if (declaration.catalog !== undefined && game.catalogs?.[declaration.catalog] === undefined) {
      const known = Object.keys(game.catalogs ?? {});
      diagnostics.push({...issue("PXSTORY1258", `No catalogue named ${declaration.catalog}`, declaration.span),
        hint: known.length === 0 ? `Add "catalogs": {"${declaration.catalog}": {"records": []}} to ${gameCatalogPath}`
          : `The catalogues are ${known.join(", ")}`});
      continue;
    }
    const existing = catalog.get(declaration.name);
    const earlier = declared.get(declaration.name);
    if (existing !== undefined && !same(existing, declaration)) {
      diagnostics.push(issue("PXSTORY1251",
        `Variable ${declaration.name} is declared differently in ${gameCatalogPath}`, declaration.span,
        `${gameCatalogPath}: ${describe(existing)}; here: ${describe(declaration)}`));
      continue;
    }
    if (earlier !== undefined && !same(earlier, declaration)) {
      diagnostics.push(issue("PXSTORY1251",
        `Variable ${declaration.name} is already declared differently at ${earlier.span.path}:${
          earlier.span.start.line}`, declaration.span,
        `first: ${describe(earlier)}; here: ${describe(declaration)}`));
      continue;
    }
    if (existing === undefined && earlier === undefined)
      added.push({name: declaration.name, type: declaration.type,
        default: declaration.default, scope: declaration.scope,
        ...(declaration.minimum === undefined ? {} : {minimum: declaration.minimum}),
        ...(declaration.maximum === undefined ? {} : {maximum: declaration.maximum}),
        ...(declaration.clamp === true ? {clamp: true} : {}),
        ...(declaration.catalog === undefined ? {} : {catalog: declaration.catalog})});
    declared.set(declaration.name, earlier ?? declaration);
  }
  // Two names that look alike but are different variables ([var xа] with a
  // Cyrillic а beside [var xa]): warned at the later one, naming both.
  const where = (variable: GameVariable): string => {
    const span = declared.get(variable.name)?.span;
    return span === undefined ? gameCatalogPath : `${span.path}:${span.start.line}`;
  };
  for (const [first, second] of confusableStoryNames([...game.variables, ...added])) {
    // Only pairs this merge adds to: a project build merges every
    // declaration once, and each scene's compile then adds nothing.
    if (!added.includes(first) && !added.includes(second)) continue;
    const span = declared.get(second.name)?.span ?? declared.get(first.name)?.span;
    if (span === undefined) continue;
    const points = (name: string) => [...name].filter((character) => character.codePointAt(0)! > 0x7f)
      .map((character) => `${character} U+${character.codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")}`)
      .join(", ");
    diagnostics.push({...issue("PXSTORY1256",
      `Variables ${first.name} (${where(first)}) and ${second.name} (${where(second)}) look the same but are different names`,
      span, `${first.name}: ${points(first.name) || "ASCII only"}; ${second.name}: ${points(second.name) || "ASCII only"}`),
      severity: "warning", hint: `Use one spelling; retype ${second.name} with the same letters as ${first.name}, or rename one`});
  }
  return {game: added.length === 0 ? game : {...game, variables: [...game.variables, ...added]},
    diagnostics};
}
