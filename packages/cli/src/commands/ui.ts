// `prismatix ui compile`: one TSX screen compiled the way build does, for editors.
import {isAbsolute, join} from "node:path";
import type {AuthoringDiagnostic, SourceSpan, UiDocumentIdentity, UiNodeIdentity} from "@prisx/prismatix-authoring-sdk";
import type * as TS from "typescript-compiler";
import {diagnostic, printDiagnostics} from "../cli/diagnostics.js";
import {machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {regularFile, uiProject} from "../cli/project-path.js";
import {object, projectCodeFile, projectFile, readJson} from "../project/common.js";
import {
  isJsxUiPath, JsxAuthoringFailure, loadJsxUiDocument, projectSourcePath, sourceSpan, typeCheckJsxUiDocument,
  withJsxNodeSpans,
} from "../project/jsx.js";
import {ts} from "../typescript.js";

/** Full extents of the JSX elements that produced each canonical node. */
export function jsxElementSpans(root: string, texts: ReadonlyMap<string, string>,
  starts: ReadonlyMap<number, SourceSpan>): Map<number, SourceSpan> {
  const elements = new Map<string, {text: string; byStart: Map<number, TS.Node>}>();
  const result = new Map<number, SourceSpan>();
  for (const [index, start] of starts) {
    const absolute = projectFile(root, start.path);
    let parsed = elements.get(absolute);
    if (parsed === undefined) {
      const text = texts.get(absolute);
      if (text === undefined) continue;
      const ast = ts.createSourceFile(absolute, text, ts.ScriptTarget.ES2023, true,
        /\.tsx$/iu.test(absolute) ? ts.ScriptKind.TSX : ts.ScriptKind.JSX);
      const byStart = new Map<number, TS.Node>();
      const visit = (value: TS.Node): void => {
        if (ts.isJsxElement(value) || ts.isJsxSelfClosingElement(value)) byStart.set(value.getStart(ast), value);
        ts.forEachChild(value, visit);
      };
      visit(ast);
      parsed = {text, byStart};
      elements.set(absolute, parsed);
    }
    let offset = 0;
    for (let line = 1; line < start.start.line; line += 1) {
      const newline = parsed.text.indexOf("\n", offset);
      if (newline < 0) { offset = -1; break; }
      offset = newline + 1;
    }
    if (offset < 0) continue;
    const element = parsed.byStart.get(offset + start.start.column - 1);
    result.set(index, element === undefined ? start
      : sourceSpan(parsed.text, start.path, {start: element.getStart(), end: element.getEnd()}));
  }
  return result;
}

export async function uiCommand(options: Options): Promise<number> {
  const [action, file] = options.positional;
  try {
    if (action !== "compile" || file === undefined)
      throw new Error("Usage: prismatix ui compile <file.tsx> --json [--project <dir>]");
    const {root, projectPath} = await uiProject(options);
    // A relative path is project-relative with --project, unless it names a file from here.
    const absoluteFile = isAbsolute(file) || !options.values.has("project") || await regularFile(resolve(file))
      ? resolve(file) : join(root, file);
    const virtualPath = projectSourcePath(root, absoluteFile);
    if (virtualPath === undefined || !isJsxUiPath(virtualPath))
      throw new Error(`${file} is not a .tsx or .jsx file inside ${root}`);
    // The same rule as a build: by real path in the project's own folders.
    projectCodeFile(root, virtualPath, "prismatix ui compile", "");
    const requestedKind = options.values.get("kind");
    if (requestedKind !== undefined && requestedKind !== "scene" && requestedKind !== "component")
      throw new Error("--kind must be scene or component");
    const manifest = object(await readJson(projectPath).catch(() => undefined)) ?? {};
    // uiComponents lists {id, name, source} entries (or bare paths).
    const components = (Array.isArray(manifest.uiComponents) ? manifest.uiComponents as unknown[] : [])
      .map((entry) => typeof entry === "string" ? entry : object(entry)?.source);
    const kind: "scene" | "component" = requestedKind === "scene" || requestedKind === "component"
      ? requestedKind : components.includes(virtualPath) ? "component" : "scene";
    // --typecheck-only: TypeScript's check, nothing run; --no-typecheck: run
    // the screen without it (the build always does both).
    const typeCheck = !options.flags.has("no-typecheck");
    const evaluate = !options.flags.has("typecheck-only");
    const texts = new Map<string, string>();
    const dependencies = new Set<string>();
    const identities = new Map<number, UiNodeIdentity>();
    let documentIdentity: UiDocumentIdentity | undefined;
    const remember = (path: string, text: string): void => { texts.set(resolve(path), text); };
    let diagnostics: AuthoringDiagnostic[] = [];
    let document: unknown;
    let checked = false;
    let starts: ReadonlyMap<number, SourceSpan> = new Map();
    try {
      if (!evaluate) {
        typeCheckJsxUiDocument(root, virtualPath, {dependencies, rememberText: remember});
        checked = true;
      } else {
        const compiled = await loadJsxUiDocument(root, virtualPath, kind, {dependencies, rememberText: remember,
          sourceTexts: texts, typeCheck, onNodeIdentity: (index, identity) => identities.set(index, identity),
          onDocumentIdentity: (identity) => { documentIdentity = identity; }});
        document = compiled.value;
        checked = typeCheck;
        starts = compiled.nodeSpans;
        diagnostics = withJsxNodeSpans(compiled.warnings, new Map([[virtualPath, compiled.nodeSpans]]),
          root, texts);
      }
    } catch (error) {
      if (!(error instanceof JsxAuthoringFailure)) throw error;
      diagnostics = [...error.diagnostics];
    }
    const spans = jsxElementSpans(root, texts, starts);
    const nodes = Array.isArray(object(document)?.nodes) ? object(document)!.nodes as unknown[] : [];
    const valid = evaluate ? document !== undefined : checked;
    const report = {valid, path: virtualPath, kind, typescript: ts.version,
      typeChecked: checked, evaluated: document !== undefined,
      ...(document !== undefined ? {document} : {}),
      ...(documentIdentity === undefined ? {} : {documentIdentity}),
      nodes: nodes.map((value, index) => {
        const node = object(value) ?? {};
        const identity = identities.get(index);
        return {index, id: node.id, name: node.name,
          ...(spans.has(index) ? {span: spans.get(index)} : {}),
          ...(identity === undefined ? {} : {identity: {seed: identity.seed, basis: identity.basis}})};
      }),
      diagnostics,
      dependencies: [...dependencies].map((path) => projectSourcePath(root, path) ?? path)
        .filter((path) => !path.startsWith("..") && !path.startsWith("node_modules/")).sort(),
    };
    if (!machineOutput()) printDiagnostics(diagnostics);
    writeStdout(`${JSON.stringify(report, null, machineOutput() ? undefined : 2)}\n`);
    return valid ? 0 : 1;
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI1700", "UI compile failed", file, String(error))]);
    return 1;
  }
}
