import {ArtemisConfigError} from "../artemis/config.js";

/** An invalid `<format>-import.json`; reported like the Artemis configuration errors (PXCLI1903). */
export class ImportConfigError extends ArtemisConfigError {}

/** A source script the importer cannot read (PXCLI1904), naming the format and the file. */
export class ImportSourceError extends Error {
  constructor(readonly format: string, message: string) { super(message); }
}

type Json = Record<string, unknown>;

/** Small checked readers for import configuration files. */
export class ConfigReader {
  constructor(private readonly where: string) {}

  object(value: unknown, path: string): Json {
    if (value === undefined) return {};
    if (value === null || typeof value !== "object" || Array.isArray(value))
      throw new ImportConfigError(`${this.where}: ${path} must be an object`);
    return value as Json;
  }

  only(value: Json, path: string, keys: readonly string[]): void {
    for (const key of Object.keys(value))
      if (!keys.includes(key)) throw new ImportConfigError(`${this.where}: ${path}${path ? "." : ""}${key} is not a known setting`);
  }

  string(value: unknown, path: string, fallback: string): string;
  string(value: unknown, path: string): string | undefined;
  string(value: unknown, path: string, fallback?: string): string | undefined {
    if (value === undefined) return fallback;
    if (typeof value !== "string" || value === "") throw new ImportConfigError(`${this.where}: ${path} must be a nonempty string`);
    return value;
  }

  boolean(value: unknown, path: string, fallback: boolean): boolean {
    if (value === undefined) return fallback;
    if (typeof value !== "boolean") throw new ImportConfigError(`${this.where}: ${path} must be true or false`);
    return value;
  }

  identifier(value: unknown, path: string, fallback: string): string;
  identifier(value: unknown, path: string): string | undefined;
  identifier(value: unknown, path: string, fallback?: string): string | undefined {
    const text = this.string(value, path);
    if (text === undefined) return fallback;
    if (!/^[A-Za-z0-9][A-Za-z0-9._-]*$/u.test(text)) throw new ImportConfigError(`${this.where}: ${path} must be a stable identifier`);
    return text;
  }

  projectPath(value: unknown, path: string, fallback: string): string {
    const text = this.string(value, path, fallback);
    if (!/^(?!\/)(?!.*(?:^|\/)\.\.?(?:\/|$))[^\\:\u0000-\u001f]+$/u.test(text))
      throw new ImportConfigError(`${this.where}: ${path} must be a project-relative path`);
    return text.replace(/\/+$/u, "");
  }

  strings(value: unknown, path: string): string[] {
    if (value === undefined) return [];
    if (!Array.isArray(value) || !value.every((item) => typeof item === "string" && item !== ""))
      throw new ImportConfigError(`${this.where}: ${path} must be a list of strings`);
    return value as string[];
  }

  stringMap(value: unknown, path: string, identifiers = false): Map<string, string> {
    const result = new Map<string, string>();
    for (const [key, item] of Object.entries(this.object(value, path)))
      result.set(key, identifiers ? this.identifier(item, `${path}.${key}`)! : this.string(item, `${path}.${key}`)!);
    return result;
  }

  regex(value: unknown, path: string, fallback: string): RegExp {
    const source = this.string(value, path, fallback);
    try { return new RegExp(source, "u"); }
    catch (error) { throw new ImportConfigError(`${this.where}: ${path} is not a valid regular expression: ${String(error)}`); }
  }

  size(value: unknown, path: string): [number, number] | undefined {
    if (value === undefined) return undefined;
    if (!Array.isArray(value) || value.length !== 2 ||
        !value.every((item) => Number.isInteger(item) && (item as number) > 0 && (item as number) <= 16384))
      throw new ImportConfigError(`${this.where}: ${path} must be [width, height] in pixels`);
    return [value[0] as number, value[1] as number];
  }

  header(root: Json, format: string): void {
    if (root.format !== undefined && root.format !== format)
      throw new ImportConfigError(`${this.where}: format must be "${format}"`);
    if (root.schemaRevision !== undefined && root.schemaRevision !== 1)
      throw new ImportConfigError(`${this.where}: schemaRevision ${String(root.schemaRevision)} is not supported; expected 1`);
  }
}
