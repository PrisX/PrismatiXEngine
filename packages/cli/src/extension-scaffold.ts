// `prismatix extension`: create a runtime extension (TypeScript by default),
// optionally with a Studio side or as a Studio-only extension, add
// commands/Actions to it, regenerate its typed declarations, build its Studio
// side and list the project's extensions. PrismatiX Studio's New Extension
// dialog runs the same command, so the CLI and Studio scaffold identical files.

import {existsSync} from "node:fs";
import {mkdir, readFile, writeFile} from "node:fs/promises";
import {join, sep} from "node:path";
import {fileURLToPath} from "node:url";

import {
  ENGINE_VERSION,
  EXTENSION_TYPES_FILE,
  extensionSides,
  extensionTypeDeclarations,
  extensionUsesTypeScript,
  hasGameSide,
  validateDocument,
  type ExtensionAction,
  type ExtensionCommand,
  type ExtensionManifest,
  type ExtensionStudio,
  type GameExtensionManifest,
} from "@prisx/prismatix-authoring-sdk";

import {bundleStudioEntry, studioEntrySource} from "./extension-build.js";
import {EXTENSION_TEMPLATES, extensionTemplate, type ExtensionTemplate} from "./extension-templates.js";
import {resolvePath as resolve} from "./cli/io.js";

export {extensionHelp} from "./cli/spec.js";

const identifier = /^[A-Za-z0-9][A-Za-z0-9._-]*$/u;
const safety = {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true} as const;

export interface ExtensionScaffoldResult {
  readonly created: readonly string[];
  readonly updated: readonly string[];
  readonly manifest: string;
  readonly entry: string;
  readonly extension: ExtensionManifest;
  readonly notes: readonly string[];
}

type Json = Record<string, unknown>;

function slash(path: string): string {
  return path.split(sep).join("/");
}

function safeFolder(value: string): boolean {
  return value.length > 0 && !value.startsWith("/") && !/^[A-Za-z]:/u.test(value) &&
    !value.includes("\\") && !value.split("/").some((part) => part === ".." || part === "." || part === "");
}

/** The namespace an extension's ids share: `my-effects` -> `myEffects`. Studio uses the same rule. */
export function extensionNamespace(id: string): string {
  const parts = id.split(/[^A-Za-z0-9]+/u).filter(Boolean);
  if (parts.length === 0) return "ext";
  const [first, ...rest] = parts;
  const name = [first!.toLowerCase(), ...rest.map((part) => part[0]!.toUpperCase() + part.slice(1).toLowerCase())].join("");
  return /^[0-9]/u.test(name) ? `x${name}` : name;
}

/** The range a new extension asks for: this minor line of the engine. */
function engineRange(version: string): string {
  const [major = 0, minor = 2] = version.split(".").map((part) => Number.parseInt(part, 10));
  return major === 0 ? `>=0.${minor}.0 <0.${minor + 1}.0` : `>=${major}.${minor}.0 <${major + 1}.0.0`;
}

function qualified(namespace: string, name: string): string {
  return name.includes(".") ? name : `${namespace}.${name}`;
}

function list(value: string | undefined): string[] {
  return (value ?? "").split(",").map((item) => item.trim()).filter(Boolean);
}

function exampleCommand(namespace: string): ExtensionCommand {
  return {id: `${namespace}.notify`, displayName: "Notify",
    description: "Logs a message and tells the extension's listeners; the Story waits one frame.",
    await: true, rollback: "reversible", capabilities: ["runtime"],
    parameters: [{name: "message", type: "string", required: true, editorHint: "multiline"}]};
}

function exampleAction(namespace: string): ExtensionAction {
  return {id: `${namespace}.openScreen`, displayName: "Open screen",
    description: "Opens a UI route as a modal; use it as a button's action.",
    reentry: "ignoreWhileRunning", capabilities: ["ui"],
    parameters: [{name: "route", type: "string", required: true, editorHint: "route"}]};
}

function plainCommand(id: string, awaits = false): ExtensionCommand {
  return {id, displayName: id.slice(id.lastIndexOf(".") + 1), await: awaits, rollback: "reversible",
    capabilities: ["runtime"], parameters: []};
}

function plainAction(id: string): ExtensionAction {
  return {id, displayName: id.slice(id.lastIndexOf(".") + 1), reentry: "ignoreWhileRunning",
    capabilities: ["ui"], parameters: []};
}

function argumentPattern(declaration: ExtensionCommand | ExtensionAction): string {
  const names = declaration.parameters.map((parameter) => parameter.name);
  return names.length === 0 ? "()" : `({${names.join(", ")}})`;
}

/** A handler skeleton for one declaration, in the entry's language. */
export function extensionHandlerStub(kind: "command" | "action", declaration: ExtensionCommand | ExtensionAction,
  typescript: boolean): string {
  const names = declaration.parameters.map((parameter) => parameter.name);
  const awaits = kind === "command" && (declaration as ExtensionCommand).await === true;
  const id = JSON.stringify(declaration.id);
  if (typescript) {
    const define = kind === "command" ? "defineCommand" : "defineAction";
    const parameters = kind === "action"
      ? `(${names.length === 0 ? "_args" : `{${names.join(", ")}}`}, context)` : argumentPattern(declaration);
    const body = declaration.id.endsWith(".notify") && names.includes("message")
      ? [`  ctx.log.info(${id}, message);`, `  await ctx.events.emit(${id}, {message});`, "  await ctx.time.wait(0);"]
      : kind === "action" && names.length === 1 && names[0] === "route"
        ? ["  if (!context.preview) ctx.ui.showModal(route);"]
        : [`  ctx.log.info(${[id, ...names, ...(kind === "action" ? ["context.route"] : [])].join(", ")});`,
          ...(awaits ? ["  await ctx.time.wait(0);"] : [])];
    return [`${define}(${id}, ${awaits ? "async " : ""}${parameters} => {`, ...body, "});", ""].join("\n");
  }
  const register = kind === "command" ? "Engine.RegisterCommand" : "Engine.RegisterAction";
  const parameters = kind === "action"
    ? `(${names.length === 0 ? "_args" : `{${names.join(", ")}}`}, context)` : argumentPattern(declaration);
  const body = declaration.id.endsWith(".notify") && names.includes("message")
    ? [`  Engine.log(${id}, message);`, `  await Engine.emit(${id}, {message});`, "  await Engine.WaitSeconds(0);"]
    : kind === "action" && names.length === 1 && names[0] === "route"
      ? ["  if (!context.preview) Engine.ShowModal(route);"]
      : [`  Engine.log(${[id, ...names, ...(kind === "action" ? ["context.route"] : [])].join(", ")});`,
        ...(awaits ? ["  await Engine.WaitSeconds(0);"] : [])];
  return [`${register}(${id}, ${awaits ? "async " : ""}${parameters} => {`, ...body, "});", ""].join("\n");
}

function entryTemplate(manifest: GameExtensionManifest, manifestFile: string, typescript: boolean): string {
  const handlers = [
    ...manifest.commands.map((command) => extensionHandlerStub("command", command, typescript)),
    ...manifest.actions.map((action) => extensionHandlerStub("action", action, typescript)),
  ];
  const imports = [
    ...(handlers.length > 0 || typescript ? ["createPrismatiXContext"] : []),
    ...(manifest.actions.length > 0 ? ["defineAction"] : []),
    ...(manifest.commands.length > 0 ? ["defineCommand"] : []),
  ];
  if (typescript) return [
    `// ${manifest.id}: a PrismatiX runtime extension.`,
    "//",
    "// The build bundles this file and what it imports into one JavaScript module;",
    "// the game runs it in its sandboxed JavaScript host (QuickJS) in the native Player",
    "// and Preview alike. There is no Node.js or DOM there (files, network, timers),",
    "// Date is undefined and Math.random throws: wait with ctx.time and keep saved",
    "// state in ctx.state so saves and rollback stay exact.",
    `// Every command and Action declared in ${manifestFile} needs a handler below;`,
    `// ${EXTENSION_TYPES_FILE} types their arguments (\`prismatix extension types\``,
    "// refreshes it after you edit the manifest by hand).",
    `import {${imports.join(", ")}} from "@prisx/prismatix-runtime";`,
    "",
    "const ctx = createPrismatiXContext();",
    "",
    ...handlers,
  ].join("\n");
  return [
    `// ${manifest.id}: a PrismatiX runtime extension.`,
    "//",
    "// This file runs as is in the game's sandboxed JavaScript host (QuickJS), in the",
    "// native Player and Preview alike, through the `Engine` global. There is no",
    "// Node.js or DOM there; Date is undefined and Math.random throws.",
    `// Every command and Action declared in ${manifestFile} needs a handler below.`,
    "",
    ...handlers,
  ].join("\n");
}

// The Studio side's first file: an inspector for the built-in "text" kind,
// which its manifest declares together with the project.read permission.
function studioTemplate(manifest: ExtensionManifest, manifestFile: string, typescript: boolean): string {
  const entry = manifest.studio!.entry;
  return [
    `// ${manifest.id}: the PrismatiX Studio side of this extension.`,
    "//",
    `// Studio loads ${entry} in a sandboxed frame (no Node.js, no network, no access`,
    "// to Studio's page) and calls activate. It reaches project files only through",
    `// studio.project and ctx.readText, with the permissions ${manifestFile} asks for;`,
    "// Studio asks each user before it loads it. Games never include it.",
    ...(typescript ? ["// `prismatix extension build` bundles this file into " + `${entry}; pack does too.`,
      "// Types for `studio`: @prisx/prismatix-studio-sdk."] : []),
    "",
    typescript ? "export function activate(studio: any): void {" : "export function activate(studio) {",
    "  studio.inspectors.register(\"text\", {",
    typescript ? "    async mount(element: HTMLElement, ctx: any) {" : "    async mount(element, ctx) {",
    "      const preview = document.createElement(\"pre\");",
    "      preview.textContent = (await ctx.readText(ctx.asset.path)).slice(0, 4000);",
    "      element.replaceChildren(preview);",
    "    },",
    "  });",
    "}",
    "",
  ].join("\n");
}

const studioTsconfig = `${JSON.stringify({
  compilerOptions: {
    target: "ES2022", module: "ESNext", moduleResolution: "Bundler", lib: ["ES2023", "DOM"],
    strict: true, noEmit: true, isolatedModules: true, skipLibCheck: true,
  },
  include: ["studio.ts"],
}, null, 2)}\n`;

const tsconfig = `${JSON.stringify({
  compilerOptions: {
    target: "ES2022", module: "ESNext", moduleResolution: "Bundler", lib: ["ES2023"],
    types: ["@prisx/prismatix-runtime/sandbox"], strict: true, noEmit: true, isolatedModules: true,
    allowImportingTsExtensions: true, skipLibCheck: true,
  },
  include: ["**/*.ts"],
}, null, 2)}\n`;

export async function readObject(path: string): Promise<Json> {
  const text = await readFile(path, "utf8");
  const value = JSON.parse(text.startsWith("﻿") ? text.slice(1) : text) as unknown;
  if (value === null || typeof value !== "object" || Array.isArray(value))
    throw new Error(`${path} must contain a JSON object`);
  return value as Json;
}

/** Adds one path to a JSON manifest's `extensions` array, keeping the rest of its text. */
export function registerText(text: string, manifestPath: string): string {
  const value = JSON.parse(text) as Json;
  const registered = Array.isArray(value.extensions) ? value.extensions as unknown[] : undefined;
  if (registered?.includes(manifestPath)) return text;
  const quoted = JSON.stringify(manifestPath);
  const match = /"extensions"\s*:\s*\[([^\]]*)\]/u.exec(text);
  let patched: string | undefined;
  if (match !== null && registered !== undefined) {
    const inner = match[1]!;
    const replacement = inner.trim().length === 0 ? `"extensions": [${quoted}]`
      : `"extensions": [${inner.replace(/\s*$/u, "")}, ${quoted}${/\n\s*$/u.test(inner) ? inner.slice(inner.search(/\n\s*$/u)) : ""}]`;
    patched = text.slice(0, match.index) + replacement + text.slice(match.index + match[0].length);
  } else if (registered === undefined) {
    const close = text.lastIndexOf("}");
    const body = text.slice(0, close).replace(/\s*$/u, "");
    patched = `${body}${body.endsWith("{") ? "" : ","}\n  "extensions": [${quoted}]\n}${text.slice(close + 1)}`;
  }
  try {
    const parsed = patched === undefined ? undefined : JSON.parse(patched) as Json;
    if (Array.isArray(parsed?.extensions) && (parsed.extensions as unknown[]).includes(manifestPath)) return patched!;
  } catch { /* fall back to a full rewrite below */ }
  value.extensions = [...registered ?? [], manifestPath];
  return `${JSON.stringify(value, null, 2)}\n`;
}

/**
 * The project manifest text with a top-level `"graphicsTier": "gpu-effects"`
 * (an `effect` template's shader needs it), keeping the rest as written; the
 * text unchanged when the project already chose a tier.
 */
export function gpuEffectsText(text: string): string {
  const value = JSON.parse(text) as Json;
  if (value.graphicsTier !== undefined) return text;
  const close = text.lastIndexOf("}");
  const body = text.slice(0, close).replace(/\s*$/u, "");
  const patched = `${body}${body.endsWith("{") ? "" : ","}\n  "graphicsTier": "gpu-effects"\n}${text.slice(close + 1)}`;
  try {
    if ((JSON.parse(patched) as Json).graphicsTier === "gpu-effects") return patched;
  } catch { /* fall back to a full rewrite below */ }
  return `${JSON.stringify({...value, graphicsTier: "gpu-effects"}, null, 2)}\n`;
}

export async function projectManifest(root: string): Promise<string> {
  for (const name of ["prismatix.json", "project.pxproject"])
    if (existsSync(join(root, name))) return name;
  throw new Error(`${root} has no prismatix.json or project.pxproject`);
}

/** The project's own @prisx/prismatix-runtime, pinned like its CLI, so editors resolve the import. */
async function pinRuntime(root: string): Promise<string | undefined> {
  const path = join(root, "package.json");
  if (!existsSync(path)) return undefined;
  const text = await readFile(path, "utf8");
  const value = JSON.parse(text) as Json;
  const sections = ["dependencies", "devDependencies"].map((name) => value[name] as Json | undefined);
  if (sections.some((section) => section?.["@prisx/prismatix-runtime"] !== undefined)) return undefined;
  const cli = sections.map((section) => section?.["@prisx/prismatix-cli"]).find((spec) => typeof spec === "string") as string | undefined;
  const runtimeRoot = fileURLToPath(new URL("../../../../runtime-sdk/", import.meta.url));
  const own = JSON.parse(await readFile(fileURLToPath(new URL("../../package.json", import.meta.url)), "utf8")) as {version: string};
  const linked = cli?.match(/^(file|link):/u)?.[1];
  const spec = linked !== undefined && existsSync(join(runtimeRoot, "package.json"))
    ? `${linked}:${slash(resolve(runtimeRoot)).replace(/\/$/u, "")}` : own.version;
  const devDependencies = {...(value.devDependencies as Json | undefined) ?? {}, "@prisx/prismatix-runtime": spec};
  value.devDependencies = Object.fromEntries(Object.entries(devDependencies).sort(([left], [right]) => left.localeCompare(right)));
  await writeFile(path, `${JSON.stringify(value, null, 2)}\n`, "utf8");
  return "package.json";
}

export interface LocatedExtension {
  readonly manifestPath: string;
  readonly manifest: ExtensionManifest;
}

export async function projectExtensions(root: string): Promise<LocatedExtension[]> {
  const project = await readObject(join(root, await projectManifest(root)));
  const located: LocatedExtension[] = [];
  for (const path of Array.isArray(project.extensions) ? project.extensions : []) {
    if (typeof path !== "string" || !safeFolder(path)) continue;
    try { located.push({manifestPath: path, manifest: await readObject(join(root, ...path.split("/"))) as unknown as ExtensionManifest}); }
    catch { /* validate reports unreadable manifests */ }
  }
  return located;
}

export interface ExtensionDataStatus {
  readonly extension: string;
  readonly manifest: string;
  readonly path: string;
  readonly exists: boolean;
  readonly displayName?: string;
  readonly description?: string;
  readonly include?: string;
  readonly included: boolean;
  readonly schema: boolean;
}

/**
 * The data files the project's extensions declare (`data`): whether each
 * exists, and with `init` writes the missing ones from their defaults.
 * Never overwrites a file. The build ships each with the folder it names
 * (`include`), so `updated` stays empty: nothing else needs editing.
 */
export async function extensionData(root: string, reference: string | undefined, init: boolean):
  Promise<{files: ExtensionDataStatus[]; created: string[]; updated: string[]}> {
  const extensions = reference === undefined ? await projectExtensions(root) : [await findExtension(root, reference)];
  const manifestName = await projectManifest(root);
  const project = await readObject(join(root, manifestName));
  const includes = Array.isArray(project.resourceIncludes) ? [...project.resourceIncludes as string[]] : [];
  const files: ExtensionDataStatus[] = [];
  const created: string[] = [];
  for (const {manifestPath, manifest} of extensions)
    for (const file of manifest.data ?? []) {
      if (!safeFolder(file.path)) throw new Error(`${manifestPath}: data path ${file.path} is not a project path`);
      const target = join(root, ...file.path.split("/"));
      let exists = existsSync(target);
      if (init && !exists) {
        await mkdir(join(target, ".."), {recursive: true});
        await writeFile(target, `${JSON.stringify(file.default, null, 2)}\n`, "utf8");
        created.push(file.path);
        exists = true;
      }
      // The build ships a declared file with the folder it names (or alone);
      // resourceIncludes no longer needs an entry for it.
      const included = file.include === undefined || safeFolder(file.include) || includes.includes(file.include);
      files.push({extension: manifest.id, manifest: manifestPath, path: file.path, exists,
        ...(file.displayName === undefined ? {} : {displayName: file.displayName}),
        ...(file.description === undefined ? {} : {description: file.description}),
        ...(file.include === undefined ? {} : {include: file.include}), included, schema: file.schema !== undefined});
    }
  return {files, created, updated: []};
}

export async function findExtension(root: string, reference: string): Promise<LocatedExtension> {
  const all = await projectExtensions(root);
  const found = all.find((item) => item.manifestPath === reference || item.manifest.id === reference);
  if (found === undefined)
    throw new Error(`No registered extension is ${reference}; registered: ${all.map((item) => item.manifest.id).join(", ") || "none"}`);
  return found;
}

export function directoryOf(manifestPath: string): string {
  const index = manifestPath.lastIndexOf("/");
  return index < 0 ? "" : manifestPath.slice(0, index);
}

function within(directory: string, path: string): string {
  return directory === "" ? path : `${directory}/${path}`;
}

async function writeTypes(root: string, located: LocatedExtension): Promise<string | undefined> {
  if (!extensionUsesTypeScript(located.manifest)) return undefined;
  const directory = directoryOf(located.manifestPath);
  const path = within(directory, EXTENSION_TYPES_FILE);
  const text = extensionTypeDeclarations(located.manifest, located.manifestPath.slice(directory.length === 0 ? 0 : directory.length + 1));
  const absolute = join(root, ...path.split("/"));
  if (existsSync(absolute) && (await readFile(absolute, "utf8")).replaceAll("\r\n", "\n") === text) return undefined;
  await writeFile(absolute, text, "utf8");
  return path;
}

function checked(manifest: ExtensionManifest, path: string): void {
  const result = validateDocument<ExtensionManifest>("extension", manifest, path);
  const errors = result.diagnostics.filter((item) => item.severity === "error");
  if (errors.length > 0)
    throw new Error(`The manifest would be invalid: ${errors.map((item) => `${item.code} ${item.message}${item.details ? ` (${item.details})` : ""}`).join("; ")}`);
}

export async function createExtension(root: string, id: string, options: {
  readonly language?: string; readonly commands?: readonly string[]; readonly actions?: readonly string[];
  readonly directory?: string; readonly register?: boolean;
  /** "game" (the default), "studio" (a Studio-only extension) or "both". */
  readonly side?: string;
  /** A purpose template (extension-templates.ts): command, screen, hud, effect, text-tag or native. */
  readonly template?: string;
} = {}): Promise<ExtensionScaffoldResult> {
  if (!identifier.test(id) || id.length > 256)
    throw new Error(`Extension id must start with a letter or digit and use only letters, digits, ".", "_" and "-": ${id}`);
  const language = (options.language ?? "ts").toLowerCase();
  if (!["ts", "typescript", "js", "javascript"].includes(language))
    throw new Error(`--lang must be ts or js, not ${options.language}`);
  const typescript = language.startsWith("t");
  const side = (options.side ?? "game").toLowerCase();
  if (!["game", "studio", "both"].includes(side)) throw new Error(`--side must be game, studio or both, not ${options.side}`);
  const game = side !== "studio";
  if (!game && ((options.commands ?? []).length > 0 || (options.actions ?? []).length > 0))
    throw new Error("A Studio-only extension has no Story commands or UI Actions; use --side both");
  const directory = (options.directory ?? `Content/Extensions/${id}`).replace(/\\/gu, "/").replace(/\/+$/u, "");
  if (!safeFolder(directory)) throw new Error(`--dir must be a folder inside the project: ${options.directory}`);
  const namespace = extensionNamespace(id);
  const template = options.template === undefined ? undefined : options.template.toLowerCase();
  if (template !== undefined && !(EXTENSION_TEMPLATES as readonly string[]).includes(template))
    throw new Error(`--template must be one of ${EXTENSION_TEMPLATES.join(", ")}, not ${options.template}`);
  if (template !== undefined && (!typescript || side !== "game" || (options.commands ?? []).length > 0 ||
      (options.actions ?? []).length > 0))
    throw new Error("--template makes a TypeScript game extension with its own commands: leave out --lang js, --side, " +
      "--command and --action (add-command adds more afterwards)");
  const parts = template === undefined ? undefined : await extensionTemplate(template as ExtensionTemplate, id, namespace);
  const commandIds = (options.commands ?? []).map((name) => qualified(namespace, name));
  const actionIds = (options.actions ?? []).map((name) => qualified(namespace, name));
  const explicit = commandIds.length > 0 || actionIds.length > 0;
  const commands = parts?.manifest.commands ??
    (explicit ? commandIds.map((value) => plainCommand(value)) : [exampleCommand(namespace)]);
  const actions = parts?.manifest.actions ?? (explicit ? actionIds.map(plainAction) : [exampleAction(namespace)]);
  const entry = typescript ? "main.ts" : "main.js";
  // A TypeScript Studio side is built into dist/; a JavaScript one is loaded as written.
  const studio: ExtensionStudio | undefined = side === "game" ? undefined : {
    entry: typescript ? "dist/studio.js" : "studio.js", requiredStudioVersion: ">=0.1.0", permissions: ["project.read"],
    contributes: {inspectors: [{assetType: "text", displayName: `${id} preview`}]}};
  const gameSide = {apiVersion: ENGINE_VERSION.split(".").slice(0, 2).join("."),
    language: typescript ? "typescript" as const : "javascript" as const, entry,
    capabilities: actions.length > 0 ? ["runtime" as const, "ui" as const] : ["runtime" as const],
    safety: {...safety}, ...parts?.manifest, commands, actions};
  const manifest: ExtensionManifest = {
    format: "PrismatiXExtension", schemaRevision: studio === undefined ? 1 : 2,
    id, version: "1.0.0", requiredEngineVersion: engineRange(ENGINE_VERSION),
    ...(game ? gameSide : {}), ...(studio === undefined ? {} : {studio}),
  };
  const manifestFile = `${id}.pxextension`;
  const manifestPath = within(directory, manifestFile);
  checked(manifest, manifestPath);
  const projectFile = await projectManifest(root);
  const project = await readObject(join(root, projectFile));
  const registered = Array.isArray(project.extensions) ? project.extensions as unknown[] : [];
  const others = await projectExtensions(root);
  const taken = others.find((item) => item.manifest.id === id);
  if (taken !== undefined) throw new Error(`Extension ${id} already exists: ${taken.manifestPath}`);
  for (const declaration of game ? [...commands, ...actions] : []) {
    const owner = others.find((item) => [...item.manifest.commands ?? [], ...item.manifest.actions ?? []]
      .some((other) => other.id === declaration.id));
    if (owner !== undefined) throw new Error(`${declaration.id} is already declared by ${owner.manifestPath}`);
  }
  if (typescript && game && others.some((item) => extensionUsesTypeScript(item.manifest) &&
      directoryOf(item.manifestPath) === directory))
    throw new Error(`${directory} already holds a TypeScript extension; give each TypeScript extension its own folder (--dir)`);
  const studioSource = typescript ? "studio.ts" : "studio.js";
  const files: [string, string][] = [
    [manifestPath, `${JSON.stringify(manifest, null, 2)}\n`],
    ...(hasGameSide(manifest) ? [
      [within(directory, entry), parts?.entry ?? entryTemplate(manifest, manifestFile, typescript)],
      ...(parts?.files ?? []).map(([path, text]) => [within(directory, path), text]),
      ...(typescript ? [
        // The game's tsconfig types the sandbox; studio.ts runs in a browser frame instead.
        [within(directory, "tsconfig.json"), studio === undefined ? tsconfig
          : tsconfig.replace(/\n\}\n$/u, ',\n  "exclude": ["studio.ts"]\n}\n')],
        [within(directory, EXTENSION_TYPES_FILE), extensionTypeDeclarations(manifest, manifestFile)],
      ] as [string, string][] : []),
    ] as [string, string][] : []),
    ...(studio === undefined ? [] : [
      [within(directory, studioSource), studioTemplate(manifest, manifestFile, typescript)],
      ...(typescript ? [[within(directory, game ? "tsconfig.studio.json" : "tsconfig.json"), studioTsconfig]] : []),
    ] as [string, string][]),
  ];
  for (const [path] of files)
    if (existsSync(join(root, ...path.split("/")))) throw new Error(`${path} already exists; nothing was written`);
  await mkdir(join(root, ...directory.split("/")), {recursive: true});
  for (const [path, text] of files) {
    await mkdir(join(root, ...path.split("/").slice(0, -1)), {recursive: true});
    await writeFile(join(root, ...path.split("/")), text, {encoding: "utf8", flag: "wx"});
  }
  const updated: string[] = [];
  const notes: string[] = [...parts?.notes ?? []];
  if (options.register !== false && !registered.includes(manifestPath)) {
    const text = await readFile(join(root, projectFile), "utf8");
    await writeFile(join(root, projectFile), registerText(text, manifestPath), "utf8");
    updated.push(projectFile);
  } else if (options.register === false)
    notes.push(`Not registered: add "${manifestPath}" to ${projectFile} "extensions" to load it.`);
  // A Stage effect's shader runs only on the GPU-effects tier: a registered
  // effect sets it when the project has not chosen one, and says so.
  if (template === "effect" && options.register !== false) {
    const text = await readFile(join(root, projectFile), "utf8");
    const tier = (JSON.parse(text) as Json).graphicsTier;
    if (tier === undefined) {
      await writeFile(join(root, projectFile), gpuEffectsText(text), "utf8");
      if (!updated.includes(projectFile)) updated.push(projectFile);
      notes.unshift(`Set "graphicsTier": "gpu-effects" in ${projectFile}: custom Stage effects need it (the Web Players have no custom effects).`);
    } else if (tier !== "gpu-effects") {
      notes.unshift(`${projectFile} has "graphicsTier": ${JSON.stringify(tier)}: change it to "gpu-effects" or the build stops ` +
        "with PXBUILD1020 (custom Stage effects need it).");
    }
  }
  const created = files.map(([path]) => path);
  if (studio !== undefined && typescript) {
    const built = await buildStudioSide(root, {manifestPath, manifest});
    if (built !== undefined) created.push(built);
  }
  if (typescript && game) {
    const pinned = await pinRuntime(root);
    if (pinned !== undefined) {
      updated.push(pinned);
      notes.push("Added @prisx/prismatix-runtime to package.json: install packages so editors resolve its types (builds do not need it).");
    }
  }
  return {created, updated, manifest: manifestPath,
    entry: within(directory, game ? entry : studioSource), extension: manifest, notes};
}

export async function addDeclaration(root: string, reference: string, kind: "command" | "action",
  name: string, options: {readonly await?: boolean} = {}): Promise<ExtensionScaffoldResult> {
  const located = await findExtension(root, reference);
  const manifest = located.manifest;
  if (!hasGameSide(manifest))
    throw new Error(`${manifest.id} has only a Studio side; give it an "entry" (a game side) before adding a ${kind}`);
  const id = qualified(extensionNamespace(manifest.id), name);
  const others = await projectExtensions(root);
  const owner = others.find((item) => [...item.manifest.commands ?? [], ...item.manifest.actions ?? []]
    .some((other) => other.id === id));
  if (owner !== undefined) throw new Error(`${id} is already declared by ${owner.manifestPath}`);
  const declaration = kind === "command" ? plainCommand(id, options.await === true) : plainAction(id);
  const capabilities = kind === "action" && !manifest.capabilities.includes("ui")
    ? [...manifest.capabilities, "ui" as const] : manifest.capabilities;
  const next: ExtensionManifest = {...manifest, capabilities,
    ...(kind === "command" ? {commands: [...manifest.commands, declaration as ExtensionCommand]}
      : {actions: [...manifest.actions, declaration as ExtensionAction]})};
  checked(next, located.manifestPath);
  const directory = directoryOf(located.manifestPath);
  const entry = within(directory, manifest.entry);
  const entryPath = join(root, ...entry.split("/"));
  const typescript = /\.ts$/iu.test(manifest.entry);
  const script = existsSync(entryPath) ? await readFile(entryPath, "utf8") : undefined;
  await writeFile(join(root, ...located.manifestPath.split("/")), `${JSON.stringify(next, null, 2)}\n`, "utf8");
  const updated = [located.manifestPath];
  if (script !== undefined) {
    let stub = extensionHandlerStub(kind, declaration, typescript);
    let text = script;
    const define = kind === "command" ? "defineCommand" : "defineAction";
    // A TypeScript entry needs the define function the stub calls.
    if (typescript && !new RegExp(`\\b${define}\\b`, "u").test(script)) {
      const imported = /import\s*\{([^}]*)\}\s*from\s*["']@prisx\/prismatix-runtime["'];?/u.exec(script);
      if (imported !== null)
        text = script.replace(imported[0], `import {${[...imported[1]!.split(",").map((item) => item.trim()).filter(Boolean), define].sort().join(", ")}} from "@prisx/prismatix-runtime";`);
      else stub = `import {${define}} from "@prisx/prismatix-runtime";\n${stub}`;
    }
    if (typescript && /\bctx\./u.test(stub) && !/\bconst ctx\b/u.test(text))
      stub = stub.replaceAll("ctx.log.info", "console.log").replaceAll("await ctx.time.wait(0)", "await Engine.WaitSeconds(0)");
    await writeFile(entryPath, `${text.replace(/\s*$/u, "")}\n\n${stub}`, "utf8");
    updated.push(entry);
  }
  const types = await writeTypes(root, {manifestPath: located.manifestPath, manifest: next});
  if (types !== undefined) updated.push(types);
  return {created: [], updated, manifest: located.manifestPath, entry, extension: next, notes: []};
}

/**
 * Bundles a Studio side's TypeScript source into its `studio.entry` (when it
 * has a source next to it and the output changed). Returns the written path.
 */
async function buildStudioSide(root: string, located: LocatedExtension): Promise<string | undefined> {
  const bundle = await bundleStudioEntry(root, located.manifestPath, located.manifest);
  if (bundle === undefined) return undefined;
  const errors = bundle.diagnostics.filter((item) => item.severity === "error");
  if (errors.length > 0)
    throw new Error(`The Studio side of ${located.manifest.id} does not build: ${errors.map((item) =>
      `${item.code} ${item.message}${item.details ? ` (${item.details})` : ""}`).join("; ")}`);
  const path = within(directoryOf(located.manifestPath), located.manifest.studio!.entry);
  const absolute = join(root, ...path.split("/"));
  if (existsSync(absolute) && await readFile(absolute, "utf8") === bundle.code) return undefined;
  await mkdir(join(absolute, ".."), {recursive: true});
  await writeFile(absolute, bundle.code, "utf8");
  return path;
}

/** `extension build`: writes every Studio side's bundle (or the named extension's). */
export async function buildStudioSides(root: string, reference?: string): Promise<{updated: string[]; extensions: string[]}> {
  const all = reference === undefined ? await projectExtensions(root) : [await findExtension(root, reference)];
  const built = all.filter((item) => item.manifest.studio !== undefined &&
    studioEntrySource(root, item.manifestPath, item.manifest.studio.entry) !== undefined);
  if (reference !== undefined && built.length === 0)
    throw new Error(`${reference} has no Studio side with a TypeScript source next to its studio.entry`);
  const updated: string[] = [];
  for (const item of built) {
    const path = await buildStudioSide(root, item);
    if (path !== undefined) updated.push(path);
  }
  return {updated, extensions: built.map((item) => item.manifestPath)};
}

export async function writeExtensionTypes(root: string, reference?: string): Promise<{updated: string[]; extensions: string[]}> {
  const all = reference === undefined ? await projectExtensions(root) : [await findExtension(root, reference)];
  const typed = all.filter((item) => extensionUsesTypeScript(item.manifest));
  if (reference !== undefined && typed.length === 0) throw new Error(`${reference} is not a TypeScript extension`);
  const updated: string[] = [];
  for (const item of typed) {
    const path = await writeTypes(root, item);
    if (path !== undefined) updated.push(path);
  }
  return {updated, extensions: typed.map((item) => item.manifestPath)};
}

interface CommandOptions {
  readonly values: ReadonlyMap<string, string>;
  readonly flags: ReadonlySet<string>;
  readonly positional: readonly string[];
}

/** Runs `prismatix extension <subcommand>` in `root`; returns what it printed. */
/** Lock details of an installed package, keyed by its manifest path, for `list`. */
export type InstalledPackages = ReadonlyMap<string, {readonly id: string; readonly status: string;
  readonly entry: {readonly version: string; readonly source: string; readonly range?: string; readonly sha256: string}}>;

export async function extensionCommand(root: string, options: CommandOptions, json: boolean,
  installed: InstalledPackages = new Map()): Promise<string> {
  const [subcommand, first, second] = options.positional;
  if (subcommand === "create") {
    const result = await createExtension(root, first!, {
      ...(options.values.has("lang") ? {language: options.values.get("lang")!} : {}),
      commands: list(options.values.get("command")), actions: list(options.values.get("action")),
      ...(options.values.has("dir") ? {directory: options.values.get("dir")!} : {}),
      ...(options.values.has("side") ? {side: options.values.get("side")!} : {}),
      ...(options.values.has("template") || options.flags.has("native")
        ? {template: options.flags.has("native") ? "native" : options.values.get("template")!} : {}),
      register: !options.flags.has("no-register")});
    const templated = options.values.has("template") || options.flags.has("native");
    const commands = result.extension.commands ?? [];
    const actions = templated ? [] : result.extension.actions ?? [];
    return json ? `${JSON.stringify(result)}\n` : [...result.created.map((path) => `Created ${path}`),
      ...result.updated.map((path) => `Updated ${path}`), ...result.notes, "",
      ...(!hasGameSide(result.extension) || templated ? [] : [`Use a command in Story: [${commands[0]?.id ?? "<command>"}${commands[0]?.parameters
        .filter((parameter) => parameter.required).map((parameter) => ` ${parameter.name}="..."`).join("") ?? ""}]`]),
      ...(actions[0] === undefined ? [] :
        [`Give a button the Action: {"id":"${actions[0].id}","arguments":{${actions[0].parameters
          .filter((parameter) => parameter.required).map((parameter) => `"${parameter.name}":"..."`).join(",")}}}`]),
      ...(result.extension.studio === undefined ? [] : [`Studio loads ${result.extension.studio.entry} after each user allows it` +
        `${/\.ts$/u.test(result.entry) ? "; rebuild it with prismatix extension build" : ""}.`]), ""].join("\n");
  }
  if (subcommand === "add-command" || subcommand === "add-action") {
    const result = await addDeclaration(root, first!, subcommand === "add-command" ? "command" : "action", second!,
      {await: options.flags.has("await")});
    return json ? `${JSON.stringify(result)}\n` : [...result.updated.map((path) => `Updated ${path}`), ""].join("\n");
  }
  if (subcommand === "types") {
    const result = await writeExtensionTypes(root, first);
    return json ? `${JSON.stringify(result)}\n` : result.updated.length === 0
      ? `Up to date: ${result.extensions.join(", ") || "no TypeScript extensions"}\n`
      : `${result.updated.map((path) => `Updated ${path}`).join("\n")}\n`;
  }
  if (subcommand === "build") {
    const result = await buildStudioSides(root, first);
    return json ? `${JSON.stringify(result)}\n` : result.updated.length === 0
      ? `Up to date: ${result.extensions.join(", ") || "no Studio side with a TypeScript source"}\n`
      : `${result.updated.map((path) => `Built ${path}`).join("\n")}\n`;
  }
  if (subcommand === "data") {
    const result = await extensionData(root, first, options.flags.has("init"));
    if (json) return `${JSON.stringify(result)}\n`;
    if (result.files.length === 0) return "No extension of this project declares data files.\n";
    return `${[...result.files.map((file) => `${file.exists ? "ok     " : "missing"} ${file.path} (${file.extension})` +
        `${file.included ? "" : `; add "${file.include}" to resourceIncludes`}`),
      ...result.created.map((path) => `Created ${path}`), ...result.updated.map((path) => `Updated ${path}`),
      ...(result.files.some((file) => !file.exists) ? ["Write the missing ones with prismatix extension data --init"] : [])].join("\n")}\n`;
  }
  if (subcommand === "list") {
    const all = await projectExtensions(root);
    if (json) return `${JSON.stringify({extensions: all.map((item) => ({manifest: item.manifestPath, id: item.manifest.id,
      language: extensionUsesTypeScript(item.manifest) ? "typescript" : "javascript", entry: item.manifest.entry,
      sides: extensionSides(item.manifest),
      commands: (item.manifest.commands ?? []).map((command) => command.id),
      actions: (item.manifest.actions ?? []).map((action) => action.id),
      data: (item.manifest.data ?? []).map((file) => file.path),
      ...(installed.has(item.manifestPath) ? {package: (({id, status, entry}) => ({id, version: entry.version,
        source: entry.source, ...(entry.range === undefined ? {} : {range: entry.range}), sha256: entry.sha256, lock: status}))(
        installed.get(item.manifestPath)!)} : {})}))})}\n`;
    if (all.length === 0) return "No extensions are registered.\n";
    return `${all.map((item) => [`${item.manifest.id} (${!hasGameSide(item.manifest) ? "Studio only"
      : `${extensionUsesTypeScript(item.manifest) ? "TypeScript" : "JavaScript"}${item.manifest.studio === undefined ? "" : " + Studio"}`}) ${item.manifestPath}` +
      (installed.has(item.manifestPath) ? ` [${installed.get(item.manifestPath)!.id}@${installed.get(item.manifestPath)!.entry.version}, ` +
        `${installed.get(item.manifestPath)!.entry.source}, lock ${installed.get(item.manifestPath)!.status}]` : ""),
      ...(item.manifest.commands ?? []).map((command) => `  command ${command.id}`),
      ...(item.manifest.actions ?? []).map((action) => `  action  ${action.id}`)].join("\n")).join("\n")}\n`;
  }
  throw new Error(`Unknown extension subcommand: ${subcommand ?? "(none)"}`);
}

