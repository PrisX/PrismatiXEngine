// TSX screens: type-checking, evaluating and lowering them to canonical UI
// documents, with source spans for every diagnostic.
import {readFileSync, realpathSync, statSync} from "node:fs";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, isAbsolute, join, relative} from "node:path";
import {fileURLToPath} from "node:url";
import {type AuthoringDiagnostic, type SourceSpan, type UiDocumentIdentity, type UiNodeIdentity} from "@prisx/prismatix-authoring-sdk";
import type * as TS from "typescript-compiler";
import {diagnostic} from "../cli/diagnostics.js";
import type {JsxUiCache, JsxUiCacheEntry, ResolutionProbe} from "../jsx-ui-cache.js";
import {ts} from "../typescript.js";
import {CodePathRefusal, projectFile, readConfinedCode, sha256Text} from "./common.js";
import {resolvePath as resolve} from "../cli/io.js";
import {evaluateInChild, evaluateInProcess, type JsxEvaluation, leaseJsxEvaluator,
  uiEvaluationInProcess} from "./jsx-evaluate.js";

export type {JsxEvaluation} from "./jsx-evaluate.js";

export class JsxAuthoringFailure extends Error {
  constructor(readonly diagnostics: readonly AuthoringDiagnostic[]) {
    super(diagnostics[0]?.message ?? "JSX UI authoring failed");
    this.name = "JsxAuthoringFailure";
  }
}

export interface TextRange {readonly start: number; readonly end: number}

export function sourcePosition(text: string, utf16Offset: number) {
  const bounded = Math.max(0, Math.min(text.length, utf16Offset));
  let line = 1; let column = 1;
  for (let index = 0; index < bounded; index += 1) {
    if (text[index] === "\n") { line += 1; column = 1; }
    else column += 1;
  }
  return {line, column, offset: Buffer.byteLength(text.slice(0, bounded), "utf8")};
}

export function sourceSpan(text: string, path: string, range: TextRange): SourceSpan {
  const start = Math.max(0, Math.min(text.length, range.start));
  const end = Math.max(start, Math.min(text.length, range.end));
  return {path, start: sourcePosition(text, start), end: sourcePosition(text, end)};
}

export function firstLineSpan(text: string, path: string): SourceSpan {
  const start = text.search(/\S/u);
  const boundedStart = start < 0 ? 0 : start;
  const newline = text.indexOf("\n", boundedStart);
  return sourceSpan(text, path, {start: boundedStart,
    end: newline < 0 ? text.length : newline});
}

export interface JsxNodeSource {readonly fileName: string; readonly lineNumber: number;
  readonly columnNumber: number}

export function jsxNodeSpan(root: string, texts: ReadonlyMap<string, string>,
  source: JsxNodeSource): SourceSpan | undefined {
  const path = projectSourcePath(root, source.fileName);
  const text = texts.get(resolve(source.fileName));
  if (path === undefined || text === undefined ||
      !Number.isSafeInteger(source.lineNumber) || source.lineNumber < 1 ||
      !Number.isSafeInteger(source.columnNumber) || source.columnNumber < 1) return undefined;
  let offset = 0;
  for (let line = 1; line < source.lineNumber; line += 1) {
    const newline = text.indexOf("\n", offset);
    if (newline < 0) return undefined;
    offset = newline + 1;
  }
  const lineEnd = text.indexOf("\n", offset);
  const end = lineEnd < 0 ? text.length : lineEnd;
  const reported = offset + source.columnNumber - 1;
  if (reported >= end) return undefined;
  // TypeScript reports the preceding space for JSX returned directly after a
  // `return` token. Restrict the adjustment to whitespace on the same line.
  const prefix = /^\s{0,8}</u.exec(text.slice(reported, Math.min(end, reported + 9)));
  if (prefix === null) return undefined;
  const start = reported + prefix[0].length - 1;
  return sourceSpan(text, path, {start, end: start + 1});
}

export type JsxOpening = TS.JsxOpeningElement | TS.JsxSelfClosingElement;

export interface ParsedJsxSource {
  readonly text: string;
  readonly ast: TS.SourceFile;
  readonly openings: ReadonlyMap<number, JsxOpening>;
}

export function jsxFieldPaths(field: readonly string[]): readonly (readonly string[])[] {
  const [group, ...rest] = field;
  if (rest.length === 0) return [field];
  if (group === "runtimeProperties")
    return [[rest[rest.length - 1]!], field];
  if (group === "bindings")
    return [["bind", ...rest], ["bind", rest[0]!],
      ["bindings", ...rest], ["bindings", rest[0]!]];
  if (group === "itemSource")
    return [["items", ...rest], ["items"], field];
  if (group === "layout")
    return [[rest[rest.length - 1]!], field];
  if (group === "onClick")
    return [field, ["action", ...rest]];
  return [field];
}

export function jsxPropertyName(value: TS.PropertyName, ast: TS.SourceFile): string {
  return ts.isIdentifier(value) || ts.isStringLiteral(value) ||
    ts.isNumericLiteral(value) ? value.text : value.getText(ast);
}

export function jsxObjectProperty(value: TS.Expression, name: string,
  ast: TS.SourceFile): TS.Expression | undefined {
  if (!ts.isObjectLiteralExpression(value)) return undefined;
  let found: TS.Expression | undefined;
  for (const property of value.properties) {
    if (ts.isSpreadAssignment(property)) {
      found = undefined;
      continue;
    }
    if (ts.isPropertyAssignment(property) &&
        jsxPropertyName(property.name, ast) === name)
      found = property.initializer;
  }
  return found;
}

export function jsxAttributeValue(opening: JsxOpening, path: readonly string[],
  ast: TS.SourceFile): TS.Node | undefined {
  let found: TS.Node | undefined;
  for (const attribute of opening.attributes.properties) {
    if (ts.isJsxSpreadAttribute(attribute)) {
      // An inline object literal has the same overwrite order as JSX props.
      // Dynamic spreads remain unknown and clear any earlier candidate.
      found = jsxObjectProperty(attribute.expression, path[0]!, ast);
      continue;
    }
    if (attribute.name.getText(ast) === path[0]) found = attribute.initializer;
  }
  if (found === undefined) return undefined;
  let value: TS.Expression | undefined = ts.isJsxExpression(found)
    ? found.expression : found as TS.Expression;
  for (const segment of path.slice(1)) {
    if (value === undefined) return undefined;
    value = jsxObjectProperty(value, segment, ast);
  }
  return value;
}

export function jsxPropertySpan(root: string, texts: ReadonlyMap<string, string>,
  node: SourceSpan, field: readonly string[],
  parsed: Map<string, ParsedJsxSource>): SourceSpan | undefined {
  const absolute = projectFile(root, node.path);
  let source = parsed.get(absolute);
  if (source === undefined) {
    const text = texts.get(absolute);
    if (text === undefined) return undefined;
    const ast = ts.createSourceFile(absolute, text, ts.ScriptTarget.ES2023, true,
      /\.tsx$/iu.test(absolute) ? ts.ScriptKind.TSX : ts.ScriptKind.JSX);
    const openings = new Map<number, JsxOpening>();
    const visit = (value: TS.Node): void => {
      if (ts.isJsxOpeningElement(value) || ts.isJsxSelfClosingElement(value))
        openings.set(value.getStart(ast), value);
      ts.forEachChild(value, visit);
    };
    visit(ast);
    source = {text, ast, openings};
    parsed.set(absolute, source);
  }
  let lineStart = 0;
  for (let line = 1; line < node.start.line; line += 1) {
    const newline = source.text.indexOf("\n", lineStart);
    if (newline < 0) return undefined;
    lineStart = newline + 1;
  }
  const opening = source.openings.get(lineStart + node.start.column - 1);
  if (opening === undefined) return undefined;
  for (const path of jsxFieldPaths(field)) {
    const value = jsxAttributeValue(opening, path, source.ast);
    if (value !== undefined)
      return sourceSpan(source.text, node.path,
        {start: value.getStart(source.ast), end: value.getEnd()});
  }
  return undefined;
}

// A TSX helper called for every row reports one warning per rendered node;
// the author fixes it once, at the one authored line.
export function collapseRepeatedWarnings(diagnostics: readonly AuthoringDiagnostic[]): AuthoringDiagnostic[] {
  const seen = new Map<string, {index: number; count: number}>();
  const output: AuthoringDiagnostic[] = [];
  for (const item of diagnostics) {
    const start = item.span?.start;
    if (item.severity !== "warning" || start === undefined) { output.push(item); continue; }
    const key = `${item.code}|${item.message}|${item.span!.path}|${start.offset}`;
    const earlier = seen.get(key);
    if (earlier === undefined) { seen.set(key, {index: output.length, count: 1}); output.push(item); continue; }
    earlier.count += 1;
    const first = output[earlier.index]!;
    output[earlier.index] = {...first, details: `${earlier.count} rendered nodes`};
  }
  return output;
}

export function withJsxNodeSpans(diagnostics: readonly AuthoringDiagnostic[],
  sources: ReadonlyMap<string, ReadonlyMap<number, SourceSpan>>,
  root?: string, texts?: ReadonlyMap<string, string>): AuthoringDiagnostic[] {
  if (sources.size === 0) return [...diagnostics];
  const parsed = new Map<string, ParsedJsxSource>();
  return diagnostics.map((item) => {
    if (item.span !== undefined) return item;
    const origin = [item.details, item.hint].find((value) =>
      value !== undefined && /(?:nodes\[\d+\]|\/nodes\/\d+)/u.test(value));
    const index = /nodes\[(\d+)\]|\/nodes\/(\d+)/u.exec(origin ?? "");
    if (index === null) return item;
    for (const [canonicalPath, nodes] of sources) {
      if (item.path !== canonicalPath &&
          !origin?.includes(`${canonicalPath}:`) &&
          !origin?.includes(`${canonicalPath}/`)) continue;
      const span = nodes.get(Number(index[1] ?? index[2]));
      if (span === undefined) continue;
      const after = (origin ?? "").slice(index.index + index[0].length);
      const field = /^[./]([A-Za-z_][A-Za-z0-9_]*(?:[./][A-Za-z_][A-Za-z0-9_]*)*)/u
        .exec(after)?.[1]?.split(/[./]/u);
      const property = root === undefined || texts === undefined || field === undefined
        ? undefined : jsxPropertySpan(root, texts, span, field, parsed);
      return {...item, span: property ?? span};
    }
    return item;
  });
}

/**
 * A UI check that names a node by its id (`<uuid>.text`, a parentId) says
 * which element it is: the message gains the node's name (what the Studio
 * shows), and a screen written in TSX points at the element's line.
 * `details` keeps the id for tools.
 */
export function withUiNodeNames(diagnostics: readonly AuthoringDiagnostic[],
  documents: Readonly<Record<string, unknown>>,
  sources: ReadonlyMap<string, ReadonlyMap<number, SourceSpan>>): AuthoringDiagnostic[] {
  const uuid = /[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}/iu;
  return diagnostics.map((item) => {
    const id = uuid.exec(item.details ?? "")?.[0];
    if (id === undefined || item.path === undefined || !/\.pxui(?:component)?$/u.test(item.path)) return item;
    const nodes = (documents[item.path] as {nodes?: unknown} | undefined)?.nodes;
    if (!Array.isArray(nodes)) return item;
    const index = nodes.findIndex((node) => (node as {id?: unknown} | null)?.id === id);
    if (index < 0) return item;
    const name = (nodes[index] as {name?: unknown}).name;
    const span = item.span ?? sources.get(item.path)?.get(index);
    return {...item, ...(typeof name === "string" && name !== "" && !item.message.includes(`"${name}"`)
      ? {message: `${item.message} ("${name}")`} : {}),
    ...(span === undefined ? {} : {span})};
  });
}

/**
 * The element a UI problem is about, as `element: {id, name?}`: a node its
 * details name by index (`nodes[3]`, `/nodes/3`) or by id, on a screen or
 * component document, whether written in TSX or made in the Studio.
 */
export function withUiElements(diagnostics: readonly AuthoringDiagnostic[],
  documents: Readonly<Record<string, unknown>>): AuthoringDiagnostic[] {
  const uuid = /[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}/iu;
  return diagnostics.map((item) => {
    if (item.element !== undefined || item.path === undefined || !/\.pxui(?:component)?$/u.test(item.path)) return item;
    const nodes = (documents[item.path] as {nodes?: unknown} | undefined)?.nodes;
    if (!Array.isArray(nodes)) return item;
    const origin = [item.details, item.hint].find((value) => value !== undefined && /nodes\[\d+\]|\/nodes\/\d+/u.test(value));
    const index = /nodes\[(\d+)\]|\/nodes\/(\d+)/u.exec(origin ?? "");
    const id = uuid.exec(item.details ?? "")?.[0];
    const node = (index !== null ? nodes[Number(index[1] ?? index[2])]
      : id !== undefined ? nodes.find((candidate) => (candidate as {id?: unknown} | null)?.id === id) : undefined) as
      {id?: unknown; name?: unknown} | undefined;
    if (typeof node?.id !== "string") return item;
    return {...item, element: {id: node.id, ...(typeof node.name === "string" && node.name !== "" ? {name: node.name} : {})}};
  });
}

export function isJsxUiPath(path: string): boolean {
  return /\.(?:jsx|tsx)$/iu.test(path);
}

export function canonicalUiPath(path: string, kind: "scene" | "component"): string {
  return path.replace(/\.(?:jsx|tsx)$/iu,
    kind === "scene" ? ".pxui" : ".pxuicomponent");
}

export function sdkModuleUrl(specifier: "@prisx/prismatix-authoring-sdk" |
  "@prisx/prismatix-authoring-sdk/jsx-runtime" |
  "@prisx/prismatix-authoring-sdk/jsx-dev-runtime"): string {
  return import.meta.resolve(specifier);
}

export type SdkModuleSpecifier = Parameters<typeof sdkModuleUrl>[0];

export function isSdkModuleSpecifier(value: string): value is SdkModuleSpecifier {
  return value === "@prisx/prismatix-authoring-sdk" ||
    value === "@prisx/prismatix-authoring-sdk/jsx-runtime" ||
    value === "@prisx/prismatix-authoring-sdk/jsx-dev-runtime";
}

export function sdkDeclarationPath(specifier: SdkModuleSpecifier): string {
  return fileURLToPath(sdkModuleUrl(specifier)).replace(/\.js$/u, ".d.ts");
}

/**
 * The only package specifiers a screen may import, each resolved from this
 * CLI's own location (import.meta.resolve), never from the project.
 */
export const sdkSpecifiers = [
  "@prisx/prismatix-authoring-sdk",
  "@prisx/prismatix-authoring-sdk/jsx-runtime",
  "@prisx/prismatix-authoring-sdk/jsx-dev-runtime",
] as const;

export function rewriteSdkImports(output: string): string {
  let result = output;
  for (const specifier of sdkSpecifiers) {
    const escaped = specifier.replace(/[.*+?^${}()|[\]\\]/gu, "\\$&");
    result = result.replace(new RegExp(`(["'])${escaped}\\1`, "gu"),
      JSON.stringify(sdkModuleUrl(specifier)));
  }
  return result;
}

export function projectSourcePath(root: string, path: string): string | undefined {
  const value = relative(root, resolve(path)).replaceAll("\\", "/");
  return value === "" || value === ".." || value.startsWith("../") || isAbsolute(value)
    ? undefined : value;
}

export function typescriptDiagnostics(values: readonly TS.Diagnostic[], root: string,
  entryPath: string, entryText: string): AuthoringDiagnostic[] {
  return values.filter((value) => value.category === ts.DiagnosticCategory.Error)
    .map((value) => {
      const source = value.file;
      const path = source === undefined
        ? entryPath : projectSourcePath(root, source.fileName) ?? source.fileName;
      const text = source?.text ?? entryText;
      const start = value.start ?? 0;
      const end = start + (value.length ?? 1);
      return {
        ...diagnostic("PXCLIJSX1001", "JSX/TypeScript type-check failed", path),
        details: `TS${value.code}: ${ts.flattenDiagnosticMessageText(value.messageText, "\n")}`,
        ...(source === undefined ? {} : {span: sourceSpan(text, path, {start, end})}),
      };
    });
}

export function jsxCompilerOptions(): TS.CompilerOptions {
  return {
    target: ts.ScriptTarget.ES2023,
    module: ts.ModuleKind.ESNext,
    moduleResolution: ts.ModuleResolutionKind.Bundler,
    jsx: ts.JsxEmit.ReactJSX,
    jsxImportSource: "@prisx/prismatix-authoring-sdk",
    strict: true,
    noEmit: true,
    allowJs: true,
    checkJs: true,
    allowImportingTsExtensions: true,
    isolatedModules: true,
    verbatimModuleSyntax: true,
    skipLibCheck: true,
  };
}

export interface JsxProgram {
  readonly program: TS.Program;
  readonly options: TS.CompilerOptions;
  readonly host: TS.CompilerHost;
  readonly sourceFiles: readonly TS.SourceFile[];
  /** Code files the program wanted but may not read: outside the project or in a foreign folder, with why. */
  readonly refused: ReadonlyMap<string, string>;
}

/** A declaration file: types only, never emitted or run. */
export function isDeclarationPath(path: string): boolean {
  return /\.d(?:\.[^./\\]+)?\.[cm]?ts$/iu.test(path);
}

/**
 * Builds the type-checked program of one screen. Every file that is not a
 * declaration file (so every file that is emitted and run: the screen and
 * each module it imports, whatever the import path) is confined to the
 * project's own folders by its real path (confineCodePath) and read from
 * that real path when TypeScript reads it; a refused file is left out and
 * named in `refused`. Declaration files (the SDK's types, TypeScript's
 * libraries, a package's .d.ts) are read as TypeScript reads them.
 */
export function createJsxProgram(root: string, sourcePath: string): JsxProgram {
  const options = jsxCompilerOptions();
  const host = ts.createCompilerHost(options);
  const refused = new Map<string, string>();
  const getSourceFile = host.getSourceFile.bind(host);
  host.getSourceFile = (fileName, languageVersion, onError, shouldCreate) => {
    if (isDeclarationPath(fileName)) return getSourceFile(fileName, languageVersion, onError, shouldCreate);
    let text: string;
    try { text = readConfinedCode(root, fileName).text; }
    catch (error) {
      if (error instanceof CodePathRefusal) { refused.set(resolve(fileName), error.reason); return undefined; }
      onError?.(error instanceof Error ? error.message : String(error));
      return undefined;
    }
    return ts.createSourceFile(fileName, text, languageVersion);
  };
  const cache = ts.createModuleResolutionCache(root,
    (value) => ts.sys.useCaseSensitiveFileNames ? value : value.toLowerCase(), options);
  host.resolveModuleNames = (names, containingFile) => names.map((name) => {
    if (isSdkModuleSpecifier(name)) {
      return {
        resolvedFileName: sdkDeclarationPath(name),
        extension: ts.Extension.Dts,
        isExternalLibraryImport: true,
      };
    }
    return ts.resolveModuleName(name, containingFile, options, host, cache).resolvedModule;
  });
  const program = ts.createProgram({rootNames: [sourcePath], options, host});
  const sourceFiles = program.getSourceFiles().filter((source) => !source.isDeclarationFile);
  return {program, options, host, sourceFiles, refused};
}

/** PXCLIJSX1003 for each code file a screen may not import, or nothing. */
export function refusedImportDiagnostics(root: string, virtualPath: string, program: JsxProgram): AuthoringDiagnostic[] {
  return [...program.refused].map(([path, reason]) => ({
    ...diagnostic("PXCLIJSX1003", "A screen may import code only from the project's own folders", virtualPath),
    details: `${projectSourcePath(root, path) ?? path}, ${reason}`,
    hint: "Keep the modules a screen imports in the project's own folders, such as Content/UI, not through a link " +
      "to another folder and not under node_modules, .git, .svn, .hg or .prismatix.",
  }));
}

export function moduleOutputPath(temp: string, root: string, sourcePath: string): string {
  const virtualPath = projectSourcePath(root, sourcePath);
  if (virtualPath === undefined) throw new Error(`Imported authoring module is outside the project: ${sourcePath}`);
  return join(temp, ...virtualPath.replace(/\.(?:[cm]?[jt]sx?)$/iu, ".mjs").split("/"));
}

export function pathKey(value: string): string {
  const absolute = resolve(value);
  return ts.sys.useCaseSensitiveFileNames ? absolute : absolute.toLowerCase();
}

export function rewriteModuleImport(output: string, specifier: string, replacement: string): string {
  const escaped = specifier.replace(/[.*+?^${}()|[\]\\]/gu, "\\$&");
  return output.replace(new RegExp(`(["'])${escaped}\\1`, "gu"), JSON.stringify(replacement));
}

export function executableRelativeImport(from: string, to: string): string {
  const value = relative(dirname(from), to).replaceAll("\\", "/");
  return value.startsWith(".") ? value : `./${value}`;
}

export async function emitJsxProgram(root: string, sourcePath: string, value: JsxProgram,
  temp: string): Promise<string> {
  const outputs = new Map(value.sourceFiles.map((source) =>
    [pathKey(source.fileName), moduleOutputPath(temp, root, source.fileName)]));
  for (const source of value.sourceFiles) {
    const outputPath = outputs.get(pathKey(source.fileName))!;
    const transpiled = ts.transpileModule(source.text, {
      fileName: source.fileName,
      reportDiagnostics: true,
      compilerOptions: {
        target: ts.ScriptTarget.ES2023,
        module: ts.ModuleKind.ESNext,
        moduleResolution: ts.ModuleResolutionKind.Bundler,
        jsx: ts.JsxEmit.ReactJSXDev,
        jsxImportSource: "@prisx/prismatix-authoring-sdk",
        isolatedModules: true,
        verbatimModuleSyntax: true,
      },
    });
    const emittedDiagnostics = typescriptDiagnostics(transpiled.diagnostics ?? [], root,
      projectSourcePath(root, sourcePath)!, value.program.getSourceFile(sourcePath)?.text ?? "");
    if (emittedDiagnostics.length > 0) throw new JsxAuthoringFailure(emittedDiagnostics);
    let output = rewriteSdkImports(transpiled.outputText);
    const allowed = new Set(sdkSpecifiers.map((specifier) => sdkModuleUrl(specifier)));
    for (const imported of ts.preProcessFile(source.text, true, true).importedFiles) {
      if (!imported.fileName.startsWith(".")) continue;
      const resolvedModule = ts.resolveModuleName(imported.fileName, source.fileName,
        value.options, value.host).resolvedModule;
      if (resolvedModule === undefined) continue;
      const target = outputs.get(pathKey(resolvedModule.resolvedFileName));
      if (target === undefined) {
        throw new TypeError(`Local authoring import is outside the emitted module graph: ${imported.fileName}`);
      }
      const replacement = executableRelativeImport(outputPath, target);
      output = rewriteModuleImport(output, imported.fileName, replacement);
      allowed.add(replacement);
    }
    // What the emitted module still imports: the CLI's own SDK, by file URL,
    // and the project modules rewritten above. Nothing else: no other
    // package, no node: module, no URL.
    const stray = ts.preProcessFile(output, true, true).importedFiles
      .map((imported) => imported.fileName).filter((specifier) => !allowed.has(specifier));
    if (stray.length > 0) {
      throw new JsxAuthoringFailure(stray.map((specifier) => ({
        ...diagnostic("PXCLIJSX1004", "A screen may import only @prisx/prismatix-authoring-sdk and the project's own modules",
          projectSourcePath(root, source.fileName) ?? source.fileName),
        details: `It imports ${specifier}`,
        hint: "Import from @prisx/prismatix-authoring-sdk (or its jsx-runtime) and from relative paths to .ts/.tsx/.js/.jsx " +
          "files in the project; other packages, node: modules and URLs are not available to screens.",
      })));
    }
    await mkdir(dirname(outputPath), {recursive: true});
    await writeFile(outputPath, output, "utf8");
  }
  const entry = outputs.get(pathKey(sourcePath));
  if (entry === undefined) throw new Error(`JSX entry module was not emitted: ${sourcePath}`);
  return entry;
}

/** One filesystem question module resolution asks, answered through node:fs so it can be asked again. */
export function answerProbe(kind: ResolutionProbe["kind"], path: string): boolean | string {
  try {
    switch (kind) {
      case "file": return statSync(path).isFile();
      case "directory": return statSync(path).isDirectory();
      case "read": return sha256Text(readFileSync(path, "utf8"));
      case "realpath": return realpathSync.native(path);
    }
  } catch { return kind === "file" || kind === "directory" ? false : ""; }
}

/** Resolves an import as the JSX program does, recording every question it asked. */
export function recordedResolution(specifier: string, from: string, probes: ResolutionProbe[]): string | undefined {
  const ask = (kind: ResolutionProbe["kind"], path: string): boolean | string => {
    const result = answerProbe(kind, path);
    probes.push({kind, path, result});
    return result;
  };
  const host: TS.ModuleResolutionHost = {
    fileExists: (path) => ask("file", path) === true,
    directoryExists: (path) => ask("directory", path) === true,
    readFile: (path) => {
      let text: string | undefined;
      try { text = readFileSync(path, "utf8"); } catch { text = undefined; }
      probes.push({kind: "read", path, result: text === undefined ? "" : sha256Text(text)});
      return text;
    },
    realpath: (path) => {
      const real = ask("realpath", path);
      return typeof real === "string" && real !== "" ? real : path;
    },
  };
  return ts.resolveModuleName(specifier, from, jsxCompilerOptions(), host).resolvedModule?.resolvedFileName;
}

/** What to keep of a screen that compiled cleanly, or undefined when it cannot be reused safely. */
export function jsxUiCacheEntry(root: string, program: JsxProgram, value: unknown,
  nodeSources: ReadonlyMap<number, JsxNodeSource>,
  warnings: readonly AuthoringDiagnostic[]): JsxUiCacheEntry | undefined {
  const modules = new Set(program.sourceFiles.map((source) => pathKey(source.fileName)));
  const files: {path: string; sha256: string}[] = [];
  const probes: ResolutionProbe[] = [];
  for (const source of program.sourceFiles) {
    const path = projectSourcePath(root, source.fileName);
    if (path === undefined) return undefined;
    files.push({path, sha256: sha256Text(source.text)});
    const references = ts.preProcessFile(source.text, true, true);
    if (references.referencedFiles.length > 0 || references.typeReferenceDirectives.length > 0 ||
        references.libReferenceDirectives.length > 0) return undefined;
    for (const {fileName: specifier} of references.importedFiles) {
      if (isSdkModuleSpecifier(specifier)) continue;
      // A package or a Node module could read files no entry records.
      if (!specifier.startsWith(".")) return undefined;
      const resolved = recordedResolution(specifier, source.fileName, probes);
      if (resolved === undefined || !modules.has(pathKey(resolved))) return undefined;
    }
  }
  const sources: (readonly [number, {fileName: string; lineNumber: number; columnNumber: number}])[] = [];
  for (const [index, location] of nodeSources) {
    const fileName = projectSourcePath(root, location.fileName);
    if (fileName === undefined) return undefined;
    sources.push([index, {fileName, lineNumber: location.lineNumber, columnNumber: location.columnNumber}]);
  }
  return {files, probes, value: structuredClone(value), nodeSources: sources,
    warnings: structuredClone(warnings)};
}

/** A cached screen, when every module it read and every import it resolved are unchanged. */
export async function cachedJsxUiDocument(root: string, entry: JsxUiCacheEntry,
  dependencies?: Set<string>, rememberText?: (path: string, text: string) => void,
  sourceTexts?: ReadonlyMap<string, string>): Promise<{
    readonly value: unknown;
    readonly nodeSpans: ReadonlyMap<number, SourceSpan>;
    readonly warnings: readonly AuthoringDiagnostic[];
  } | undefined> {
  const texts: (readonly [string, string, string])[] = [];
  try {
    for (const file of entry.files) {
      const absolute = projectFile(root, file.path);
      // A module that is now outside the project's own folders is compiled
      // again, which refuses it with a message.
      const {text} = readConfinedCode(root, absolute);
      if (sha256Text(text) !== file.sha256) return undefined;
      texts.push([absolute, file.path, text]);
    }
  } catch { return undefined; }
  if (entry.probes.some((probe) => answerProbe(probe.kind, probe.path) !== probe.result)) return undefined;
  for (const [absolute, path, text] of texts) {
    dependencies?.add(absolute);
    if (!["node_modules", ".prismatix"].includes(path.split("/")[0]!)) rememberText?.(absolute, text);
  }
  const nodeSpans = new Map<number, SourceSpan>();
  for (const [index, location] of entry.nodeSources) {
    const span = sourceTexts === undefined ? undefined :
      jsxNodeSpan(root, sourceTexts, {...location, fileName: resolve(root, ...location.fileName.split("/"))});
    if (span !== undefined) nodeSpans.set(index, span);
  }
  return {value: structuredClone(entry.value), nodeSpans,
    warnings: structuredClone(entry.warnings) as AuthoringDiagnostic[]};
}

export interface JsxUiDocument {
  readonly value: unknown;
  readonly nodeSpans: ReadonlyMap<number, SourceSpan>;
  readonly warnings: readonly AuthoringDiagnostic[];
}

export interface JsxUiOptions {
  readonly dependencies?: Set<string> | undefined;
  readonly rememberText?: ((path: string, text: string) => void) | undefined;
  readonly sourceTexts?: ReadonlyMap<string, string> | undefined;
  readonly onNodeIdentity?: ((index: number, identity: UiNodeIdentity) => void) | undefined;
  readonly onDocumentIdentity?: ((identity: UiDocumentIdentity) => void) | undefined;
  readonly cache?: JsxUiCache | undefined;
  /** false: emit and evaluate without TypeScript's type check (`ui compile --no-typecheck`). */
  readonly typeCheck?: boolean | undefined;
}

/** A screen that type-checked and was emitted, waiting to be evaluated. */
export interface JsxUiJob {
  readonly root: string;
  readonly virtualPath: string;
  readonly kind: "scene" | "component";
  readonly source: string;
  readonly program: JsxProgram;
  /** The emitted entry module. */
  readonly executable: string;
  readonly options: JsxUiOptions;
  readonly cacheKey: string;
}

/**
 * The first half of compiling a screen: a cached result when every module it
 * read is unchanged, else type-check it and emit it (into `temp`, a folder
 * of its own) as a job for evaluateJsxUiJobs. Throws JsxAuthoringFailure.
 */
export async function prepareJsxUiDocument(root: string, virtualPath: string, kind: "scene" | "component",
  temp: string, options: JsxUiOptions = {}): Promise<{readonly done: JsxUiDocument} | {readonly job: JsxUiJob}> {
  // Node identities come from evaluating the module, which a cached result skips.
  const usable = options.onNodeIdentity === undefined ? options.cache : undefined;
  const cacheKey = `${kind}:${virtualPath}`;
  const entry = usable?.get(cacheKey);
  if (entry !== undefined) {
    const cached = await cachedJsxUiDocument(root, entry, options.dependencies, options.rememberText, options.sourceTexts);
    if (cached !== undefined) {
      usable!.use(cacheKey);
      return {done: cached};
    }
  }
  const {sourcePath, source, program} = readJsxUiProgram(root, virtualPath, options);
  if (options.typeCheck !== false) typeCheckJsxUiProgram(root, virtualPath, source, program);
  let executable: string;
  try { executable = await emitJsxProgram(root, sourcePath, program, temp); }
  catch (error) {
    if (error instanceof JsxAuthoringFailure) throw error;
    throw evaluationFailure(virtualPath, source, String(error));
  }
  return {job: {root, virtualPath, kind, source, program, executable, options, cacheKey}};
}

function evaluationFailure(virtualPath: string, source: string, details: string): JsxAuthoringFailure {
  return new JsxAuthoringFailure([{
    ...diagnostic("PXCLIJSX1002", "JSX UI module could not be evaluated", virtualPath),
    details,
    span: firstLineSpan(source, virtualPath),
  }]);
}

/**
 * Evaluates emitted screens: each module's default export (called when it
 * is a function, awaited), lowered with compileJsxUi. By default in one
 * child Node process under the permission model (jsx-evaluate.ts), so a
 * screen cannot touch files, start programs or load addons; with
 * PRISMATIX_UI_INPROCESS=1, inside this process (a project you trust).
 */
export async function evaluateJsxUiJobs(jobs: readonly JsxUiJob[], temp: string): Promise<JsxEvaluation[]> {
  if (jobs.length === 0) return [];
  const requests = jobs.map((job) => ({entry: job.executable, path: job.virtualPath, kind: job.kind,
    identities: job.options.onNodeIdentity !== undefined}));
  return uiEvaluationInProcess() ? evaluateInProcess(requests) : evaluateInChild(requests, temp);
}

/** The second half: node spans, diagnostics and the cache entry of one evaluated screen. Throws JsxAuthoringFailure. */
export function finishJsxUiDocument(job: JsxUiJob, evaluation: JsxEvaluation): JsxUiDocument {
  const {root, virtualPath, options} = job;
  if (!evaluation.ok) throw evaluationFailure(virtualPath, job.source, evaluation.error);
  for (const [index, identity] of evaluation.identities) options.onNodeIdentity?.(index, identity);
  if (evaluation.documentIdentity !== undefined) options.onDocumentIdentity?.(evaluation.documentIdentity);
  const nodeSources = new Map<number, JsxNodeSource>(evaluation.nodeSources);
  const nodeSpans = new Map<number, SourceSpan>();
  for (const [index, location] of nodeSources) {
    const span = options.sourceTexts === undefined ? undefined :
      jsxNodeSpan(root, options.sourceTexts, location);
    if (span !== undefined) nodeSpans.set(index, span);
  }
  if (!evaluation.valid || evaluation.value === undefined)
    throw new JsxAuthoringFailure(withJsxNodeSpans(evaluation.diagnostics,
      new Map([[virtualPath, nodeSpans]]), root, options.sourceTexts));
  const warnings = evaluation.diagnostics.filter((item) => item.severity !== "error");
  const usable = options.onNodeIdentity === undefined ? options.cache : undefined;
  const cacheEntry = usable === undefined ? undefined
    : jsxUiCacheEntry(root, job.program, evaluation.value, nodeSources, warnings);
  if (cacheEntry !== undefined) usable!.set(job.cacheKey, cacheEntry);
  return {value: evaluation.value, nodeSpans, warnings};
}

/** Compiles one TSX screen or component to its canonical UI document (prepare, evaluate, finish). */
export async function loadJsxUiDocument(root: string, virtualPath: string,
  kind: "scene" | "component", options: JsxUiOptions = {}): Promise<JsxUiDocument> {
  // A screen edit in an editor: the CLI's standby evaluator (jsx-evaluate.ts),
  // its modules emitted into the one folder that evaluator may read.
  const evaluator = uiEvaluationInProcess() ? undefined : await leaseJsxEvaluator();
  const temp = evaluator?.folder ?? await mkdtemp(join(tmpdir(), "prismatix-jsx-"));
  try {
    const prepared = await prepareJsxUiDocument(root, virtualPath, kind, temp, options);
    if ("done" in prepared) return prepared.done;
    const requests = [{entry: prepared.job.executable, path: virtualPath, kind,
      identities: options.onNodeIdentity !== undefined || options.onDocumentIdentity !== undefined}];
    const [evaluation] = evaluator === undefined ? await evaluateInProcess(requests) : await evaluator.evaluate(requests);
    return finishJsxUiDocument(prepared.job, evaluation!);
  } finally {
    evaluator?.discard();
    if (evaluator === undefined) await rm(temp, {recursive: true, force: true});
  }
}

/** A screen's source and the program of it and the modules it imports. Throws JsxAuthoringFailure. */
function readJsxUiProgram(root: string, virtualPath: string, options: JsxUiOptions):
  {readonly sourcePath: string; readonly source: string; readonly program: JsxProgram} {
  const sourcePath = projectFile(root, virtualPath);
  let source: string;
  try { source = readConfinedCode(root, sourcePath).text; }
  catch (error) {
    if (!(error instanceof CodePathRefusal)) throw error;
    throw new Error(`${virtualPath}, ${error.reason}; screens and components live in the project's own folders, such as Content/UI`);
  }
  options.rememberText?.(sourcePath, source);
  const program = createJsxProgram(root, sourcePath);
  const refused = refusedImportDiagnostics(root, virtualPath, program);
  if (refused.length > 0) throw new JsxAuthoringFailure(refused);
  for (const dependency of program.sourceFiles) {
    const absolute = resolve(dependency.fileName);
    options.dependencies?.add(absolute);
    if (projectSourcePath(root, absolute) !== undefined) options.rememberText?.(absolute, dependency.text);
  }
  return {sourcePath, source, program};
}

function typeCheckJsxUiProgram(root: string, virtualPath: string, source: string, program: JsxProgram): void {
  const checked = typescriptDiagnostics(ts.getPreEmitDiagnostics(program.program), root, virtualPath, source);
  if (checked.length > 0) throw new JsxAuthoringFailure(checked);
}

/** Type-checks one screen and the modules it imports without evaluating it. Throws JsxAuthoringFailure. */
export function typeCheckJsxUiDocument(root: string, virtualPath: string, options: JsxUiOptions = {}): void {
  const {source, program} = readJsxUiProgram(root, virtualPath, options);
  typeCheckJsxUiProgram(root, virtualPath, source, program);
}
