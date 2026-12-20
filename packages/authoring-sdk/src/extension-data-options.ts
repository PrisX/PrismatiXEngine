// A field of an extension's data file whose value is chosen from another
// file's records (a phone group's members from its contacts): the JSON
// Schema of the field says where the records are (`optionsFrom`), editors
// show them as a list, and validate checks the declaration.
import type {ExtensionDataFile, JsonValue} from "./types.js";

/**
 * On a field in a `data` entry's `schema` (a string or number, or an
 * array's `items`): its value is the key of a record in a data file.
 * @experimental
 */
export interface ExtensionDataOptionsFrom {
  /** The data file holding the records: a `data` path of the same extension. Absent: this file. */
  readonly data?: string;
  /** RFC 6901 pointer to the records in that file: an array of objects, or an object of objects. */
  readonly pointer: string;
  /** The record property whose value is stored. Absent: the record's own key (records in an object only). */
  readonly key?: string;
  /** The record property an editor shows (text, or text per language). Absent: the key. */
  readonly label?: string;
}

/** One choice: the value stored and what an editor shows. @experimental */
export interface ExtensionDataOption {
  readonly value: string | number;
  readonly label: string | Readonly<Record<string, string>>;
}

type JsonObject = {readonly [key: string]: JsonValue};
const isObject = (value: unknown): value is JsonObject =>
  typeof value === "object" && value !== null && !Array.isArray(value);
const escape = (segment: string) => segment.replace(/~/gu, "~0").replace(/\//gu, "~1");

/** The segments of an RFC 6901 pointer, or undefined when it is not one. */
function segments(pointer: string): string[] | undefined {
  if (pointer === "") return [];
  if (!pointer.startsWith("/")) return undefined;
  return pointer.slice(1).split("/").map((segment) => segment.replace(/~1/gu, "/").replace(/~0/gu, "~"));
}

function resolve(document: JsonValue | undefined, pointer: string): JsonValue | undefined {
  let at: JsonValue | undefined = document;
  for (const segment of segments(pointer) ?? []) {
    if (Array.isArray(at)) at = /^(?:0|[1-9][0-9]*)$/u.test(segment) ? at[Number(segment)] : undefined;
    else if (isObject(at)) at = Object.hasOwn(at, segment) ? at[segment] : undefined;
    else return undefined;
  }
  return at;
}

/** The schema of what `pointer` finds, through `properties` and `items` only; undefined past anything else. */
function schemaAt(schema: JsonValue | undefined, pointer: string): JsonObject | undefined {
  let at = isObject(schema) ? schema : undefined;
  for (const segment of segments(pointer) ?? []) {
    if (at === undefined) return undefined;
    const properties = at.properties;
    const next = /^(?:0|[1-9][0-9]*)$/u.test(segment) && at.items !== undefined ? at.items
      : isObject(properties) ? properties[segment] : undefined;
    at = isObject(next) ? next : undefined;
  }
  return at;
}

const types = (schema: JsonObject): readonly string[] =>
  typeof schema.type === "string" ? [schema.type] : Array.isArray(schema.type) ? schema.type.filter((item) => typeof item === "string") : [];

/** Every schema node `keep` accepts, with its pointer below the schema. */
function nodes(schema: JsonValue | undefined, at: string, keep: (node: JsonObject) => boolean,
  found: [string, JsonObject][] = []): [string, JsonObject][] {
  if (!isObject(schema)) return found;
  if (keep(schema)) found.push([at, schema]);
  for (const keyword of ["properties", "$defs", "definitions", "patternProperties", "dependentSchemas"])
    if (isObject(schema[keyword]))
      for (const [name, child] of Object.entries(schema[keyword] as JsonObject))
        nodes(child, `${at}/${keyword}/${escape(name)}`, keep, found);
  for (const keyword of ["items", "additionalProperties", "contains", "not", "if", "then", "else", "propertyNames"])
    nodes(schema[keyword], `${at}/${keyword}`, keep, found);
  for (const keyword of ["allOf", "anyOf", "oneOf", "prefixItems"])
    if (Array.isArray(schema[keyword]))
      (schema[keyword] as JsonValue[]).forEach((child, index) => nodes(child, `${at}/${keyword}/${index}`, keep, found));
  return found;
}

/** Every `optionsFrom` in a schema, with its pointer below the schema and the schema node it is on. */
const declarations = (schema: JsonValue | undefined, at: string) => nodes(schema, at, (node) => node.optionsFrom !== undefined);

/** The editor languages a field's `labels` and `descriptions` are written in, as an extension's other texts. */
const editorLanguages = ["zh-TW", "zh-CN", "ja", "en"] as const;

/**
 * What an editor shows for one field of a data file: on the field's node in
 * the `data` entry's `schema`, JSON Schema's `title` and `description`, and
 * `labels` and `descriptions` with the same words in each editor language
 * (zh-TW, zh-CN, ja, en, like `displayNames`).
 * @experimental
 */
export interface ExtensionDataFieldText {
  /** RFC 6901 pointer to the field's node below the schema, such as /properties/contacts/items/properties/name. */
  readonly pointer: string;
  readonly title?: string;
  readonly labels?: Readonly<Partial<Record<(typeof editorLanguages)[number], string>>>;
  readonly description?: string;
  readonly descriptions?: Readonly<Partial<Record<(typeof editorLanguages)[number], string>>>;
}

const texts = ["title", "labels", "description", "descriptions"] as const;

/** The fields of a data file's schema that say what an editor shows for them, in schema order. @experimental */
export function dataFieldTexts(file: Pick<ExtensionDataFile, "schema">): readonly ExtensionDataFieldText[] {
  return nodes(file.schema, "", (node) => texts.some((key) => node[key] !== undefined)).map(([pointer, node]) => {
    const field: Record<string, JsonValue> = {pointer};
    for (const key of texts) if (node[key] !== undefined) field[key] = node[key];
    return field as unknown as ExtensionDataFieldText;
  });
}

/** Problems of the field texts in a manifest's `data` schemas, as [pointer, message] pairs. */
export function dataFieldTextProblems(files: readonly ExtensionDataFile[]): readonly (readonly [string, string])[] {
  const problems: (readonly [string, string])[] = [];
  files.forEach((file, index) => {
    for (const field of dataFieldTexts(file)) {
      const at = `/data/${index}/schema${field.pointer}`;
      for (const key of ["title", "description"] as const)
        if (field[key] !== undefined && (typeof field[key] !== "string" || field[key] === ""))
          problems.push([`${at}/${key}`, `${key} must be non-empty text`]);
      for (const key of ["labels", "descriptions"] as const) {
        const value = field[key] as JsonValue | undefined;
        if (value === undefined) continue;
        if (!isObject(value) || Object.keys(value).length === 0) {
          problems.push([`${at}/${key}`, `${key} must be an object of text by editor language (${editorLanguages.join(", ")})`]);
          continue;
        }
        for (const [language, text] of Object.entries(value)) {
          if (!(editorLanguages as readonly string[]).includes(language))
            problems.push([`${at}/${key}/${escape(language)}`, `${key} takes ${editorLanguages.join(", ")}, not ${language}`]);
          else if (typeof text !== "string" || text === "" || text.length > 4096)
            problems.push([`${at}/${key}/${escape(language)}`, `${key}.${language} must be text of 1 to 4096 characters`]);
        }
      }
    }
  });
  return problems;
}

/** Problems of the `optionsFrom` fields in a manifest's `data` schemas, as [pointer, message] pairs. */
export function dataOptionsProblems(files: readonly ExtensionDataFile[]): readonly (readonly [string, string])[] {
  const problems: (readonly [string, string])[] = [];
  const byPath = new Map(files.map((file) => [file.path, file] as const));
  files.forEach((file, index) => {
    for (const [below, node] of declarations(file.schema, "")) {
      const at = `/data/${index}/schema${below}/optionsFrom`;
      const from = node.optionsFrom;
      if (!isObject(from)) { problems.push([at, "optionsFrom must be an object: {data, pointer, key, label}"]); continue; }
      const unknown = Object.keys(from).filter((key) => !["data", "pointer", "key", "label"].includes(key));
      if (unknown.length > 0) problems.push([at, `optionsFrom has no ${unknown.join(", ")}: it takes data, pointer, key and label`]);
      for (const key of ["data", "key", "label"] as const)
        if (from[key] !== undefined && (typeof from[key] !== "string" || from[key] === ""))
          problems.push([`${at}/${key}`, `optionsFrom.${key} must be a non-empty string`]);
      if (typeof from.pointer !== "string" || segments(from.pointer) === undefined) {
        problems.push([`${at}/pointer`, "optionsFrom.pointer must be a JSON pointer such as /contacts (\"\" is the whole file)"]);
        continue;
      }
      const kinds = types(node);
      if (kinds.length > 0 && !kinds.some((kind) => kind === "string" || kind === "integer" || kind === "number"))
        problems.push([at, "optionsFrom goes on a string or number field (on an array's items for several choices)"]);
      const target = typeof from.data === "string" ? byPath.get(from.data) : file;
      if (target === undefined) {
        problems.push([`${at}/data`, `optionsFrom.data names ${String(from.data)}, which this extension's data does not declare`]);
        continue;
      }
      const records = schemaAt(target.schema, from.pointer);
      const sample = resolve(target.default, from.pointer);
      if (records === undefined && sample === undefined) {
        problems.push([`${at}/pointer`, `optionsFrom.pointer ${from.pointer} finds nothing in ${target.path} (its schema or default)`]);
        continue;
      }
      const recordKinds = records === undefined ? [] : types(records);
      const isArray = Array.isArray(sample) || recordKinds.includes("array");
      const isMap = isObject(sample) || recordKinds.includes("object");
      if (!isArray && !isMap) {
        problems.push([`${at}/pointer`, `optionsFrom.pointer ${from.pointer} in ${target.path} is not a list or an object of records`]);
        continue;
      }
      if (isArray && from.key === undefined)
        problems.push([at, `optionsFrom needs key: the records at ${from.pointer} are a list (which property is stored?)`]);
      const record = records === undefined ? undefined : isArray ? records.items : records.additionalProperties;
      const properties = isObject(record) && isObject(record.properties) ? record.properties : undefined;
      if (properties !== undefined)
        for (const key of ["key", "label"] as const)
          if (typeof from[key] === "string" && !Object.hasOwn(properties, from[key] as string))
            problems.push([`${at}/${key}`, `The records at ${from.pointer} in ${target.path} have no ${String(from[key])} ` +
              `(they have ${Object.keys(properties).join(", ") || "no properties"})`]);
    }
  });
  return problems;
}

/**
 * The choices `from` offers in `document` (the file it names, as read): one
 * per record that has its key, in the file's order; nothing when the
 * pointer finds no records.
 * @experimental
 */
export function dataFieldOptions(from: ExtensionDataOptionsFrom, document: JsonValue): readonly ExtensionDataOption[] {
  const records = resolve(document, from.pointer);
  const entries: [string | undefined, JsonValue][] = Array.isArray(records) ? records.map((record) => [undefined, record])
    : isObject(records) ? Object.entries(records) : [];
  const options: ExtensionDataOption[] = [];
  for (const [name, record] of entries) {
    const raw = from.key === undefined ? name : isObject(record) ? record[from.key] : undefined;
    if (typeof raw !== "string" && typeof raw !== "number") continue;
    const shown = from.label === undefined || !isObject(record) ? undefined : record[from.label];
    const label = typeof shown === "string" ? shown
      : isObject(shown) && Object.values(shown).every((text) => typeof text === "string")
        ? shown as Readonly<Record<string, string>> : String(raw);
    options.push({value: raw, label});
  }
  return options;
}

/** A string in a data file that names a project file, by its pointer in the file. @experimental */
export interface ExtensionDataResource {
  readonly pointer: string;
  readonly value: string;
}

// A project file's path: a folder, a name and an extension, no scheme or spaces.
const pathShaped = /^[^\s:\\/][^\s:\\]*\/[^\s:\\/]+\.[A-Za-z0-9]{2,5}$/u;

/**
 * The project files a data file names: each string whose schema field has
 * `resourceFilter` (`marked`: they ship with the game), and each other string
 * shaped like a project path (`unmarked`: the build warns when one is a file
 * nothing else ships). The schema is followed through `properties`, `items`
 * and `additionalProperties`. @experimental
 */
export function dataFileResources(schema: JsonValue | undefined, document: JsonValue | undefined):
  {readonly marked: readonly ExtensionDataResource[]; readonly unmarked: readonly ExtensionDataResource[]} {
  const marked: ExtensionDataResource[] = [];
  const unmarked: ExtensionDataResource[] = [];
  const walk = (node: JsonValue | undefined, value: JsonValue | undefined, pointer: string, depth: number): void => {
    if (depth > 64) return;
    const field = isObject(node) ? node : undefined;
    if (typeof value === "string") {
      if (typeof field?.resourceFilter === "string" && field.resourceFilter.trim() !== "") {
        if (value !== "") marked.push({pointer, value});
      } else if (pathShaped.test(value)) unmarked.push({pointer, value});
      return;
    }
    if (Array.isArray(value)) {
      value.forEach((item, index) => walk(field?.items, item, `${pointer}/${index}`, depth + 1));
      return;
    }
    if (!isObject(value)) return;
    const properties = isObject(field?.properties) ? field.properties as JsonObject : undefined;
    for (const [key, item] of Object.entries(value))
      walk(properties !== undefined && Object.hasOwn(properties, key) ? properties[key] : field?.additionalProperties, item,
        `${pointer}/${escape(key)}`, depth + 1);
  };
  walk(schema, document, "", 0);
  return {marked, unmarked};
}

/** Every `resourceFilter` in a manifest's `data` schemas, as [pointer, filter] pairs. @experimental */
export function dataResourceFilters(files: readonly ExtensionDataFile[]): readonly (readonly [string, JsonValue])[] {
  return files.flatMap((file, index) => nodes(file.schema, "", (node) => node.resourceFilter !== undefined)
    .map(([pointer, node]) => [`/data/${index}/schema${pointer}/resourceFilter`, node.resourceFilter!] as const));
}
