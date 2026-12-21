// Loading a project (manifest, Story, UI, catalog, resources, extensions)
// and compiling it with the authoring SDK.
import {existsSync, readdirSync, readFileSync} from "node:fs";
import {lstat, mkdtemp, readdir, readFile, realpath, rm, stat} from "node:fs/promises";
import {tmpdir} from "node:os";
import {basename, dirname, isAbsolute, join, relative, sep} from "node:path";
import {
  type AuthoringDiagnostic, compileProject, type CompileProjectInput, type ExtensionManifest, ignoredWarningCodes,
  type InputKeyRegistryMetadata, type SourceSpan, StoryProjectCompilationCache, stockUiSlots, type UiTypeRegistryMetadata,
  uiSlotPattern,
} from "@prisx/prismatix-authoring-sdk";
import {invocation, resolvePath as resolve} from "../cli/io.js";
import {regularFile, resolveProjectPath} from "../cli/project-path.js";
import {buildTypeScriptExtensions, type ExtensionBundle} from "../extension-build.js";
import {type NativeSigning, projectSigning, sealNativeManifest} from "../extension-native.js";
import {extensionStrings, withExtensionStrings} from "../l10n/extension-strings.js";
import {untranslatedWarnings} from "../l10n/untranslated.js";
import {glyphWarnings} from "../glyph-coverage.js";
import {loadJsxUiCache, saveJsxUiCache} from "../jsx-ui-cache.js";
import {checkoutRuntimeFile, nativePackageFile} from "../runtime-discovery.js";
import {typescriptIdentity} from "../typescript.js";
import {
  CodePathRefusal, confineCodePath, listFiles, listResourceDirectory, object, projectCodeFile, projectFile,
  readBoundedText, readJson, safeVirtualPath,
} from "./common.js";
import {
  canonicalUiPath, collapseRepeatedWarnings, evaluateJsxUiJobs, finishJsxUiDocument, isJsxUiPath,
  JsxAuthoringFailure, type JsxUiDocument, type JsxUiJob, prepareJsxUiDocument, withJsxNodeSpans, withUiElements, withUiNodeNames,
} from "./jsx.js";
import {scaleUiDocument} from "./scale-ui.js";

export interface LoadedProject {readonly root: string; readonly projectPath: string; readonly project: unknown; readonly documents: Record<string, unknown>; readonly documentTexts: Readonly<Record<string, string>>; readonly sourceFiles: Record<string, string>; readonly locales: Record<string, unknown>; readonly dependencies: ReadonlySet<string>; readonly includedResources: Readonly<Record<string, readonly string[]>>; readonly storyAssetFiles: Readonly<Record<string, readonly string[]>>; readonly textSnapshots: ReadonlyMap<string, string>; readonly absentTextInputs: ReadonlySet<string>; /** Directories the build listed or looked into, and resource files it read (for `run --dev`'s unchanged check). */ readonly consultedDirectories: Set<string>; readonly readResources: Set<string>; readonly uiNodeSpans: ReadonlyMap<string, ReadonlyMap<number, SourceSpan>>; readonly uiWarnings: readonly AuthoringDiagnostic[]; readonly extensionBuilds: Readonly<Record<string, ExtensionBundle>>; readonly extensionWarnings: readonly AuthoringDiagnostic[]; readonly storyPath?: string; readonly storyIndexSource?: string}

export async function conventionalStory(root: string): Promise<string | undefined> {
  if (await regularFile(projectFile(root, "Story/main.pxstory"))) return "Story/main.pxstory";
  try {
    const paths = (await listFiles(join(root, "Story")))
      .filter((path) => path.toLowerCase().endsWith(".pxstory"));
    return paths.length === 1 ? `Story/${paths[0]}` : undefined;
  } catch { return undefined; }
}

/**
 * An extension's `entry`, its `modules` and the files of its native
 * libraries (`native.libraries.<platform>.path` and `.files[].path`), each
 * relative to the manifest's folder, are bundled, shipped or loaded by the
 * Player as code, so they stay in the project's own folders by real path,
 * like screens (confineCodePath; a library that is not built yet by its
 * nearest existing folder). Malformed fields are left for the SDK to report.
 */
export function confineExtensionFiles(root: string, extensionPath: string, value: unknown): void {
  const manifest = object(value);
  if (manifest === undefined) return;
  const folder = extensionPath.includes("/") ? extensionPath.slice(0, extensionPath.lastIndexOf("/") + 1) : "";
  const check = (path: unknown, field: string): void => {
    if (typeof path !== "string" || path === "" || path.includes("\0")) return;
    try { confineCodePath(root, resolve(root, ...`${folder}${path}`.split("/"))); }
    catch (error) {
      if (!(error instanceof CodePathRefusal)) throw error;
      throw new Error(`${extensionPath} ${field} names ${path}, ${error.reason}; an extension's code and native ` +
        "libraries live in the extension's own folder in the project");
    }
  };
  check(manifest.entry, "entry");
  if (Array.isArray(manifest.modules)) manifest.modules.forEach((module, index) => check(module, `modules[${index}]`));
  for (const [platform, library] of Object.entries(object(object(manifest.native)?.libraries) ?? {})) {
    check(object(library)?.path, `native.libraries.${platform}.path`);
    const files = object(library)?.files;
    if (Array.isArray(files))
      files.forEach((file, index) => check(object(file)?.path, `native.libraries.${platform}.files[${index}].path`));
  }
}

export async function loadProject(projectArgument?: string): Promise<LoadedProject> {
  const resolvedProject = await resolveProjectPath(projectArgument);
  const {root, projectPath} = resolvedProject;
  const textSnapshots = new Map<string, string>();
  const absentTextInputs = new Set<string>();
  // Keep the bytes that actually supplied compiler inputs. A filesystem hash
  // taken later could describe a newer source than the compiled artifact.
  const rememberText = (path: string, text: string): void => {
    const absolute = resolve(path);
    const previous = textSnapshots.get(absolute);
    if (previous !== undefined && previous !== text)
      throw new AuthoredSourceChanged(`Authored text changed while loading the project: ${absolute}`);
    textSnapshots.set(absolute, text);
  };
  const readSnapshotJson = async (path: string): Promise<unknown> => {
    const text = await readBoundedText(path);
    if (text.startsWith("\uFEFF")) throw new Error(`Canonical JSON contains a BOM: ${path}`);
    rememberText(path, text);
    return JSON.parse(text) as unknown;
  };
  const authoredProject = resolvedProject.manifestExists ? await readSnapshotJson(projectPath) : {};
  if (!resolvedProject.manifestExists) absentTextInputs.add(resolve(projectPath));
  const authoredRaw = object(authoredProject);
  if (authoredRaw === undefined) throw new Error(`${basename(projectPath)} must be a JSON object`);
  const project = structuredClone(authoredProject);
  const raw = object(project);
  if (raw === undefined) throw new Error(`${basename(projectPath)} must be a JSON object`);
  const documents: Record<string, unknown> = {};
  const documentSources = new Map<string, string>();
  const uiNodeSpans = new Map<string, ReadonlyMap<number, SourceSpan>>();
  const uiWarnings: AuthoringDiagnostic[] = [];
  const sourceFiles: Record<string, string> = {};
  const locales: Record<string, unknown> = {};
  const dependencies = new Set<string>([projectPath]);
  const jsxToolIdentity = `${root}\n${typescriptIdentity()}`;
  const jsxCache = await loadJsxUiCache(root, jsxToolIdentity);
  const loadDocument = async (virtualPath: unknown): Promise<void> => {
    if (typeof virtualPath !== "string") return;
    const owner = documentSources.get(virtualPath);
    if (owner === virtualPath) return;
    if (owner !== undefined) throw new Error(`${virtualPath} is already produced by ${owner}`);
    const path = projectFile(root, virtualPath);
    documents[virtualPath] = await readSnapshotJson(path);
    dependencies.add(path);
    documentSources.set(virtualPath, virtualPath);
  };
  // TSX screens compile in two steps: each is type-checked and emitted here,
  // in manifest order, then all of them are evaluated together (one child
  // process for the whole project, jsx-evaluate.ts) by finishJsxDocuments.
  const jsxTemp = await mkdtemp(join(tmpdir(), "prismatix-jsx-"));
  const jsxJobs: {readonly job: JsxUiJob; readonly outputPath: string}[] = [];
  const publishJsx = (outputPath: string, compiled: JsxUiDocument): void => {
    documents[outputPath] = compiled.value;
    uiNodeSpans.set(outputPath, compiled.nodeSpans);
    // Canonical path so withJsxNodeSpans can point at the authored prop.
    uiWarnings.push(...compiled.warnings.map((item) => ({...item, path: outputPath})));
  };
  const loadJsxDocument = async (virtualPath: string,
    kind: "scene" | "component"): Promise<string> => {
    const outputPath = canonicalUiPath(virtualPath, kind);
    const owner = documentSources.get(outputPath);
    if (owner === virtualPath) return outputPath;
    if (owner !== undefined) throw new Error(`${outputPath} is already produced by ${owner}`);
    const prepared = await prepareJsxUiDocument(root, virtualPath, kind, join(jsxTemp, String(jsxJobs.length)),
      {dependencies, rememberText, sourceTexts: textSnapshots, cache: jsxCache});
    if ("done" in prepared) publishJsx(outputPath, prepared.done);
    else jsxJobs.push({job: prepared.job, outputPath});
    documentSources.set(outputPath, virtualPath);
    return outputPath;
  };
  const finishJsxDocuments = async (): Promise<void> => {
    const evaluations = await evaluateJsxUiJobs(jsxJobs.map((item) => item.job), jsxTemp);
    jsxJobs.forEach((item, index) => publishJsx(item.outputPath, finishJsxUiDocument(item.job, evaluations[index]!)));
  };
  try {
    // `add scene` lists scenes in Story/story.pxindex when the manifest names
    // no index; the build reads the same conventional file.
    if (raw.storyIndex === undefined) {
      const conventional = projectFile(root, "Story/story.pxindex");
      if (existsSync(conventional)) raw.storyIndex = "Story/story.pxindex";
      else absentTextInputs.add(resolve(conventional));
    }
    await loadDocument(raw.storyIndex);
    // Likewise the conventional game catalog (input actions, gallery, variables)
    // that the docs and editors write when the manifest names none.
    if (raw.gameCatalog === undefined) {
      const conventional = projectFile(root, "Content/game.pxgame");
      if (existsSync(conventional)) raw.gameCatalog = "Content/game.pxgame";
      else absentTextInputs.add(resolve(conventional));
    }
    await loadDocument(raw.gameCatalog);
    // Code and extensions the manifest names stay in the project's own folders.
    for (const value of Array.isArray(raw.extensions) ? raw.extensions : []) {
      if (typeof value === "string") projectCodeFile(root, value, "extensions");
      await loadDocument(value);
    }
    const authoredEntryPoints = object(authoredRaw.uiEntryPoints) ?? {};
    const runtimeEntryPoints = object(raw.uiEntryPoints) ?? {};
    const uiSourceToRuntime = new Map<string, string>();
    for (const [id, value] of Object.entries(authoredEntryPoints)) {
      if (typeof value === "string" && isJsxUiPath(value)) {
        projectCodeFile(root, value, `uiEntryPoints.${id}`);
        const runtimeSource = await loadJsxDocument(value, "scene");
        runtimeEntryPoints[id] = runtimeSource;
        uiSourceToRuntime.set(value, runtimeSource);
      } else await loadDocument(value);
    }
    // Screens extensions bring (manifest `ui.routes`), for routes the
    // project does not name itself: a TSX screen of a project's own
    // extension compiles like the project's; an installed package brings
    // the compiled .pxui. Two extensions may not bring one route.
    const extensionRoutes = new Map<string, string>();
    const extensionScreens: string[] = [];
    for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : []) {
      if (typeof extensionPath !== "string") continue;
      const routes = object(object(object(documents[extensionPath])?.ui)?.routes);
      const folder = extensionPath.includes("/") ? extensionPath.slice(0, extensionPath.lastIndexOf("/") + 1) : "";
      for (const [route, relativePath] of Object.entries(routes ?? {})) {
        if (typeof relativePath !== "string" || !/^[a-z][a-z0-9]*(?:[._-][a-z0-9]+)*$/u.test(route)) continue;
        if (Object.hasOwn(authoredEntryPoints, route)) continue;
        const owner = extensionRoutes.get(route);
        if (owner !== undefined)
          throw new JsxAuthoringFailure([{severity: "error", code: "PXBUILD1143",
            message: `Two extensions bring the screen "${route}" (${owner} and ${extensionPath})`, path: extensionPath,
            hint: `Name your own "${route}" in uiEntryPoints, or remove one of the extensions`}]);
        extensionRoutes.set(route, extensionPath);
        const screenPath = `${folder}${relativePath}`;
        if (isJsxUiPath(screenPath)) {
          projectCodeFile(root, screenPath, `${extensionPath} ui.routes.${route}`);
          runtimeEntryPoints[route] = await loadJsxDocument(screenPath, "scene");
        } else {
          await loadDocument(screenPath);
          runtimeEntryPoints[route] = screenPath;
        }
        extensionScreens.push(runtimeEntryPoints[route] as string);
      }
    }
    // UI slots: the controls extensions (manifest `slots`) and then the
    // project (`uiSlots`) add to a screen's named place, each a screen of its
    // own published as the route "slot.<route>.<place>.<n>" the Player
    // splices into <route> (Engine/UI/UiSlots.h).
    const slotEntries: {readonly slot: unknown; readonly screen: unknown; readonly folder: string;
      readonly owner: string; readonly scaled: boolean}[] = [];
    // `{slot, extension, off: true}` in uiSlots: the project leaves out what
    // that extension (its manifest id) puts in the slot.
    const authoredSlots = Array.isArray(authoredRaw.uiSlots) ? authoredRaw.uiSlots : [];
    const switchedOff = new Map<string, string>();
    for (const [index, entry] of authoredSlots.entries())
      if (object(entry)?.off === true)
        switchedOff.set(`${String(object(entry)?.extension)}\u0000${String(object(entry)?.slot)}`, `uiSlots[${index}]`);
    const extensionSlots = new Map<string, string[]>();
    for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : []) {
      if (typeof extensionPath !== "string") continue;
      const folder = extensionPath.includes("/") ? extensionPath.slice(0, extensionPath.lastIndexOf("/") + 1) : "";
      const id = object(documents[extensionPath])?.id;
      const slots = object(documents[extensionPath])?.slots;
      const declared: string[] = [];
      if (typeof id === "string") extensionSlots.set(id, declared);
      for (const [index, entry] of (Array.isArray(slots) ? slots : []).entries()) {
        const slot = object(entry)?.slot;
        if (typeof slot === "string") declared.push(slot);
        if (typeof id === "string" && switchedOff.has(`${id}\u0000${String(slot)}`)) continue;
        slotEntries.push({slot, screen: object(entry)?.screen, folder,
          owner: `${extensionPath} slots[${index}]`, scaled: true});
      }
    }
    for (const [key, owner] of switchedOff) {
      const [extension, slot] = key.split("\u0000") as [string, string];
      const declared = extensionSlots.get(extension);
      if (declared === undefined)
        throw new JsxAuthoringFailure([{severity: "error", code: "PXBUILD1147", path: "prismatix.json",
          message: `${owner} switches off a slot of "${extension}", which is not one of the project's extensions`,
          hint: extensionSlots.size > 0 ? `The project's extensions: ${[...extensionSlots.keys()].join(", ")}`
            : "The project lists no extensions"}]);
      if (!declared.includes(slot))
        throw new JsxAuthoringFailure([{severity: "error", code: "PXBUILD1147", path: "prismatix.json",
          message: `${owner} switches off "${slot}", but ${extension} puts nothing in that slot`,
          hint: declared.length > 0 ? `${extension}'s slots: ${[...new Set(declared)].join(", ")}`
            : `${extension} puts nothing in any slot`}]);
    }
    for (const [index, entry] of authoredSlots.entries())
      if (object(entry)?.off !== true)
        slotEntries.push({slot: object(entry)?.slot, screen: object(entry)?.screen, folder: "",
          owner: `uiSlots[${index}]`, scaled: false});
    for (const [index, entry] of slotEntries.entries()) {
      if (typeof entry.slot !== "string" || !uiSlotPattern.test(entry.slot) || typeof entry.screen !== "string")
        throw new JsxAuthoringFailure([{severity: "error", code: "PXBUILD1146",
          message: `${entry.owner} needs a slot ("<screen>.<place>", such as "hud.quick-menu") and a screen`,
          path: entry.owner.split(" ")[0]!, hint: `The stock slots: ${stockUiSlots.map((item) => item.id).join(", ")}`}]);
      // A stock screen's place it does not have: the controls go on its
      // root, at the positions they were written with.
      const host = entry.slot.slice(0, entry.slot.lastIndexOf("."));
      if (runtimeEntryPoints[host] === undefined && stockUiSlots.some((stock) => stock.route === host) &&
          !stockUiSlots.some((stock) => stock.id === entry.slot))
        uiWarnings.push({severity: "warning", code: "PXBUILD2146", path: entry.owner.split(" ")[0]!,
          message: `The stock ${host} screen has no slot "${entry.slot}"; ${entry.owner}'s controls go on its root`,
          hint: `Its slots: ${stockUiSlots.filter((stock) => stock.route === host).map((stock) => stock.id).join(", ")}`});
      const screenPath = `${entry.folder}${entry.screen}`;
      const route = `slot.${entry.slot}.${index}`;
      if (isJsxUiPath(screenPath)) {
        projectCodeFile(root, screenPath, entry.owner);
        runtimeEntryPoints[route] = await loadJsxDocument(screenPath, "scene");
      } else {
        await loadDocument(screenPath);
        runtimeEntryPoints[route] = screenPath;
      }
      if (entry.scaled) extensionScreens.push(runtimeEntryPoints[route] as string);
    }
    if (extensionRoutes.size > 0 || slotEntries.length > 0) raw.uiEntryPoints = runtimeEntryPoints;
    delete raw.uiSlots;
    // Startup settings may refer to the same TSX source the author put in
    // uiEntryPoints. Publish its compiled route, never a build-time .tsx path.
    const runtimeSplashes = object(raw.settings)?.["player.splashes"];
    if (Array.isArray(runtimeSplashes)) {
      for (const value of runtimeSplashes) {
        const splash = object(value);
        if (typeof splash?.scene !== "string") continue;
        splash.scene = uiSourceToRuntime.get(splash.scene) ?? splash.scene;
      }
    }
    for (const value of Array.isArray(raw.characters) ? raw.characters : []) await loadDocument(object(value)?.source);
    const authoredComponents = Array.isArray(authoredRaw.uiComponents) ? authoredRaw.uiComponents : [];
    const runtimeComponents = Array.isArray(raw.uiComponents) ? raw.uiComponents : [];
    for (let index = 0; index < authoredComponents.length; index += 1) {
      const source = object(authoredComponents[index])?.source;
      const runtimeDescriptor = object(runtimeComponents[index]);
      if (typeof source === "string" && isJsxUiPath(source)) {
        projectCodeFile(root, source, `uiComponents[${index}].source`);
        const outputPath = await loadJsxDocument(source, "component");
        if (runtimeDescriptor !== undefined) runtimeDescriptor.source = outputPath;
      } else await loadDocument(source);
    }
    await finishJsxDocuments();
    // An extension's screens are drawn at their own design size; the game
    // gets them scaled to its resolution, like the Player's stock screens.
    const resolution = object(raw.resolution);
    if (typeof resolution?.width === "number" && typeof resolution.height === "number")
      for (const path of extensionScreens)
        documents[path] = scaleUiDocument(documents[path], resolution.width, resolution.height);
  } finally {
    await rm(jsxTemp, {recursive: true, force: true});
  }
  await saveJsxUiCache(root, jsxToolIdentity, jsxCache);
  for (const value of Array.isArray(raw.saveMigrations) ? raw.saveMigrations : []) await loadDocument(object(value)?.asset);
  // An extension's own render effects (manifest `effects`, paths beside its
  // manifest) join the project's: Story [transition effect=…] and [effect …]
  // name them by id, and packing compiles their shaders like the project's.
  const projectEffectIds = new Set((Array.isArray(raw.effects) ? raw.effects : [])
    .map((value) => object(value)?.id).filter((id): id is string => typeof id === "string"));
  const extensionEffects: {source: string; folder: string}[] = [];
  for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : []) {
    if (typeof extensionPath !== "string") continue;
    const folder = extensionPath.includes("/") ? extensionPath.slice(0, extensionPath.lastIndexOf("/") + 1) : "";
    const declared = object(documents[extensionPath])?.effects;
    for (const value of Array.isArray(declared) ? declared : []) {
      const id = object(value)?.id;
      const source = object(value)?.source;
      if (typeof id !== "string" || typeof source !== "string" || projectEffectIds.has(id)) continue;
      projectCodeFile(root, `${folder}${source}`, `${extensionPath} effects`);
      projectEffectIds.add(id);
      raw.effects = [...(Array.isArray(raw.effects) ? raw.effects : []), {id, source: `${folder}${source}`}];
      extensionEffects.push({source: `${folder}${source}`, folder});
    }
  }
  for (const value of Array.isArray(raw.effects) ? raw.effects : []) await loadDocument(object(value)?.source);
  // Its shader path is beside the extension's .pxeffect, as the package holds it.
  for (const {source, folder} of extensionEffects) {
    const effect = object(documents[source]);
    if (typeof effect?.shader === "string" && !effect.shader.startsWith(folder)) {
      const effectFolder = source.slice(0, source.lastIndexOf("/") + 1);
      effect.shader = `${effectFolder}${effect.shader}`;
    }
  }

  const index = typeof raw.storyIndex === "string" ? object(documents[raw.storyIndex]) : undefined;
  for (const scene of Array.isArray(index?.scenes) ? index.scenes : []) {
    for (const source of Object.values(object(object(scene)?.sources) ?? {})) {
      if (typeof source === "string" && sourceFiles[source] === undefined) {
        const path = projectFile(root, source);
        sourceFiles[source] = await readBoundedText(path);
        rememberText(path, sourceFiles[source]!);
      }
    }
  }
  let storyPath: string | undefined;
  if (index === undefined) {
    storyPath = await conventionalStory(root);
    if (storyPath !== undefined) {
      const path = projectFile(root, storyPath);
      sourceFiles[storyPath] = await readBoundedText(path);
      rememberText(path, sourceFiles[storyPath]!);
    }
  }
  for (const path of Object.keys(sourceFiles).filter((value) => value.endsWith(".pxstory"))) {
    const mapPath = `${path}.pxids.json`;
    const absolute = projectFile(root, mapPath);
    if (await regularFile(absolute)) {
      sourceFiles[mapPath] = await readBoundedText(absolute);
      rememberText(absolute, sourceFiles[mapPath]!);
    } else absentTextInputs.add(resolve(absolute));
  }
  // Shared Story macro and performance files (author-only `storyMacros`,
  // `storyPerformances`). The SDK validates
  // the list and reports a missing file; never read an unsafe path.
  for (const value of [...Array.isArray(authoredRaw.storyMacros) ? authoredRaw.storyMacros : [],
    ...Array.isArray(authoredRaw.storyPerformances) ? authoredRaw.storyPerformances : []]) {
    if (typeof value !== "string" || !safeVirtualPath(value) || sourceFiles[value] !== undefined) continue;
    const path = projectFile(root, value);
    if (await regularFile(path)) {
      sourceFiles[value] = await readBoundedText(path);
      rememberText(path, sourceFiles[value]!);
    } else absentTextInputs.add(resolve(path));
  }
  for (const value of Array.isArray(raw.effects) ? raw.effects : []) {
    const descriptor = object(value);
    const manifest = typeof descriptor?.source === "string"
      ? object(documents[descriptor.source]) : undefined;
    if (typeof manifest?.shader === "string" && sourceFiles[manifest.shader] === undefined) {
      const path = projectFile(root, manifest.shader);
      sourceFiles[manifest.shader] = await readBoundedText(path);
      rememberText(path, sourceFiles[manifest.shader]!);
    }
  }
  // A single-locale project lists no supportedLocales; its defaultLocale file
  // still carries the fontChain and strings.
  const localeNames = new Set<unknown>(Array.isArray(raw.supportedLocales) ? raw.supportedLocales : []);
  if (localeNames.size === 0 && typeof raw.defaultLocale === "string" &&
      existsSync(projectFile(root, `Content/Localization/${raw.defaultLocale}.json`)))
    localeNames.add(raw.defaultLocale);
  for (const locale of localeNames) {
    if (typeof locale !== "string") continue;
    const localePath = projectFile(root, `Content/Localization/${locale}.json`);
    locales[locale] = await readSnapshotJson(localePath);
    dependencies.add(localePath);
  }
  for (const path of Object.keys(sourceFiles)) dependencies.add(projectFile(root, path));
  for (const value of Array.isArray(raw.assets) ? raw.assets : []) {
    const source = object(value)?.source;
    if (typeof source === "string") dependencies.add(projectFile(root, source));
  }
  // TypeScript extensions are bundled (and type-checked) here, so every
  // command that builds a project hands the Player JavaScript only.
  const extensionManifests: Record<string, unknown> = {};
  for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : [])
    if (typeof extensionPath === "string") extensionManifests[extensionPath] = documents[extensionPath];
  for (const [extensionPath, manifest] of Object.entries(extensionManifests))
    confineExtensionFiles(root, extensionPath, manifest);
  const extensionBuild = await buildTypeScriptExtensions(root, extensionManifests,
    {refreshDeclarations: invocation().nativeSigningMode !== "check"});
  if (extensionBuild.diagnostics.some((item) => item.severity === "error"))
    throw new JsxAuthoringFailure(extensionBuild.diagnostics);
  // Native libraries: the packaged manifest pins every file's SHA-256 and
  // carries each platform's signature, which the Player checks before loading.
  const signing: NativeSigning = invocation().nativeSigningMode === "check" ? {mode: "check"} : projectSigning(root);
  const nativeDiagnostics: AuthoringDiagnostic[] = [];
  for (const [extensionPath, value] of Object.entries(extensionManifests)) {
    const manifest = object(value) as unknown as ExtensionManifest | undefined;
    if (manifest?.native === undefined || !Array.isArray(manifest.capabilities)) continue;
    const sealed = await sealNativeManifest(root, extensionPath, manifest, signing);
    nativeDiagnostics.push(...sealed.diagnostics);
    documents[extensionPath] = sealed.manifest;
  }
  if (nativeDiagnostics.some((item) => item.severity === "error"))
    throw new JsxAuthoringFailure(nativeDiagnostics);
  for (const [path, text] of extensionBuild.sources) {
    const absolute = projectFile(root, path);
    dependencies.add(absolute);
    if (!["node_modules", ".prismatix"].includes(path.split("/")[0]!)) rememberText(absolute, text);
  }
  for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : []) {
    if (typeof extensionPath !== "string") continue;
    const extension = object(documents[extensionPath]);
    const prefix = extensionPath.includes("/")
      ? extensionPath.slice(0, extensionPath.lastIndexOf("/") + 1) : "";
    for (const module of [extension?.entry,
      ...(Array.isArray(extension?.modules) ? extension.modules : [])]) {
      if (typeof module === "string") dependencies.add(projectFile(root, `${prefix}${module}`));
    }
  }
  const consultedDirectories = new Set<string>();
  const includedResources: Record<string, readonly string[]> = Object.create(null) as Record<string, readonly string[]>;
  let includeRoots: unknown[] = Array.isArray(authoredRaw.resourceIncludes) ? authoredRaw.resourceIncludes : [];
  // Voice recordings play by their line ID (Content/Audio/Voice/<line ID>.ogg,
  // a language's set in a folder of its own): the folder ships whole.
  const voiceRoot = "Content/Audio/Voice";
  if (!includeRoots.includes(voiceRoot) && existsSync(projectFile(root, voiceRoot))) {
    includeRoots = [...includeRoots, voiceRoot];
    raw.resourceIncludes = includeRoots;
  }
  // An extension's own assets/ folder (pictures, sounds, data it reads with
  // ctx.assets) ships whole, as a package installs it beside its manifest.
  for (const extensionPath of Array.isArray(raw.extensions) ? raw.extensions : []) {
    if (typeof extensionPath !== "string" || !extensionPath.includes("/")) continue;
    const assets = `${extensionPath.slice(0, extensionPath.lastIndexOf("/"))}/assets`;
    if (!includeRoots.includes(assets) && existsSync(projectFile(root, assets))) {
      includeRoots = [...includeRoots, assets];
      raw.resourceIncludes = includeRoots;
    }
    // A data file the extension declares (`data`) ships with the folder it
    // names (`include`), or alone, so the extension finds it in the game.
    const declared = object(documents[extensionPath])?.data;
    for (const file of Array.isArray(declared) ? declared : []) {
      const entry = object(file);
      const shipped = typeof entry?.include === "string" ? entry.include : entry?.path;
      if (typeof shipped !== "string" || !safeVirtualPath(shipped) || includeRoots.includes(shipped) ||
          !existsSync(projectFile(root, shipped))) continue;
      includeRoots = [...includeRoots, shipped];
      raw.resourceIncludes = includeRoots;
    }
  }
  const canonicalRoot = await realpath(root);
  let includedCount = 0;
  for (const includeRoot of includeRoots) {
    // The SDK reports malformed entries. Never use them to access the filesystem.
    if (typeof includeRoot !== "string" || !safeVirtualPath(includeRoot) ||
        [".prismatix", ".git", "node_modules"].includes(includeRoot.split("/")[0]!.toLowerCase()))
      continue;
    const absolute = projectFile(root, includeRoot);
    dependencies.add(absolute);
    let info: Awaited<ReturnType<typeof lstat>>;
    try { info = await lstat(absolute); }
    catch (error) {
      if ((error as NodeJS.ErrnoException).code !== "ENOENT") throw error;
      includedResources[includeRoot] = [];
      continue;
    }
    if (info.isSymbolicLink()) throw new Error(`resourceIncludes root is a symbolic link: ${includeRoot}`);
    const real = await realpath(absolute);
    const relativeReal = relative(canonicalRoot, real);
    if (relativeReal === ".." || relativeReal.startsWith(`..${sep}`) || isAbsolute(relativeReal))
      throw new Error(`resourceIncludes root escapes the project: ${includeRoot}`);
    const files: string[] = [];
    const visit = async (directory: string): Promise<void> => {
      consultedDirectories.add(directory);
      for (const entry of await readdir(directory, {withFileTypes: true})) {
        const path = join(directory, entry.name);
        if (entry.isSymbolicLink()) throw new Error(`resourceIncludes contains a symbolic link: ${path}`);
        if (entry.isDirectory()) await visit(path);
        else if (entry.isFile()) {
          files.push(relative(root, path).split(sep).join("/"));
          if (++includedCount > 1_000_000)
            throw new Error("resourceIncludes expands beyond one million files");
        } else throw new Error(`resourceIncludes contains a special file: ${path}`);
      }
    };
    if (info.isDirectory()) await visit(absolute);
    else if (info.isFile()) {
      files.push(includeRoot);
      if (++includedCount > 1_000_000)
        throw new Error("resourceIncludes expands beyond one million files");
    } else throw new Error(`resourceIncludes root is not a regular file or directory: ${includeRoot}`);
    files.sort((left, right) => left.localeCompare(right, "en"));
    includedResources[includeRoot] = files;
    for (const path of files) dependencies.add(projectFile(root, path));
  }
  // storyAssets roots: the name index sees every file under them, while the
  // build packages only the ones Story names. A missing root lists nothing.
  const storyAssetFiles: Record<string, readonly string[]> = Object.create(null) as Record<string, readonly string[]>;
  const storyAssetRoots = object(authoredRaw.storyAssets);
  for (const roots of Object.values(storyAssetRoots ?? {})) {
    if (!Array.isArray(roots)) continue;
    for (const assetRoot of roots) {
      if (typeof assetRoot !== "string" || !safeVirtualPath(assetRoot) || assetRoot in storyAssetFiles) continue;
      const absolute = projectFile(root, assetRoot);
      dependencies.add(absolute);
      const files: string[] = [];
      const visit = async (directory: string): Promise<void> => {
        consultedDirectories.add(directory);
        let entries;
        try { entries = await readdir(directory, {withFileTypes: true}); }
        catch { return; }
        for (const entry of entries) {
          const path = join(directory, entry.name);
          if (entry.isDirectory()) await visit(path);
          else if (entry.isFile() && files.length < 200_000) files.push(relative(root, path).split(sep).join("/"));
        }
      };
      const real = await realpath(absolute).catch(() => undefined);
      if (real !== undefined) {
        const relativeReal = relative(canonicalRoot, real);
        if (!(relativeReal === ".." || relativeReal.startsWith(`..${sep}`) || isAbsolute(relativeReal)))
          await visit(absolute);
      }
      storyAssetFiles[assetRoot] = files.sort((left, right) => left.localeCompare(right, "en"));
    }
  }
  const storyIndexSource = typeof raw.storyIndex === "string"
    ? textSnapshots.get(projectFile(root, raw.storyIndex)) : undefined;
  const documentTexts = Object.create(null) as Record<string, string>;
  for (const [virtualPath, owner] of documentSources) if (virtualPath === owner) {
    const source = textSnapshots.get(projectFile(root, virtualPath));
    if (source !== undefined) documentTexts[virtualPath] = source;
  }
  return {root, projectPath, project, documents, documentTexts, sourceFiles, locales, dependencies, includedResources,
    storyAssetFiles,
    uiNodeSpans, uiWarnings,
    extensionBuilds: extensionBuild.builds, extensionWarnings: extensionBuild.diagnostics,
    textSnapshots, absentTextInputs, consultedDirectories, readResources: new Set<string>(),
    ...(storyIndexSource === undefined ? {} : {storyIndexSource}),
    ...(storyPath === undefined ? {} : {storyPath})};
}

/**
 * A source changed while a build read it. The build is stale, not broken:
 * another build sees the edit (`prismatix dev` starts one at once).
 */
export class AuthoredSourceChanged extends Error {}

export async function assertLoadedTextSourcesUnchanged(loaded: LoadedProject): Promise<void> {
  // Called under the publication lock for both replacement and retention.
  // Media bytes are checked separately by the artifact publisher/Packager.
  for (const [path, snapshot] of loaded.textSnapshots) {
    let current: string;
    try { current = await readBoundedText(path); }
    catch (error) {
      throw new AuthoredSourceChanged(`Authored text became unreadable during build: ${path}`,
        {cause: error});
    }
    if (current !== snapshot)
      throw new AuthoredSourceChanged(`Authored text changed during build: ${path}`);
  }
  for (const path of loaded.absentTextInputs) {
    if (await regularFile(path))
      throw new AuthoredSourceChanged(`Authored text appeared during build: ${path}`);
  }
}

export async function loadUiRegistry(override?: string, runtimeHint?: string,
  packagerPath?: string): Promise<UiTypeRegistryMetadata | undefined> {
  const bundled = nativePackageFile("PrismatiXUiTypeRegistry.json");
  let path: string | undefined;
  if (override !== undefined) path = resolve(override);
  else if (runtimeHint !== undefined || packagerPath !== undefined) {
    const hint = resolve(runtimeHint ?? packagerPath!);
    const location = runtimeHint === undefined ? dirname(hint)
      : (await stat(hint)).isDirectory() ? hint : dirname(hint);
    const candidates = [join(location, "PrismatiXUiTypeRegistry.json"),
      join(location, "share", "PrismatiX", "PrismatiXUiTypeRegistry.json"),
      join(location, "..", "share", "PrismatiX", "PrismatiXUiTypeRegistry.json")];
    path = candidates.find((candidate) => existsSync(candidate));
    if (path === undefined && runtimeHint !== undefined)
      throw new Error(`UI TypeRegistry manifest was not found in --runtime ${hint}; use --ui-registry or build PrismatiXUiTypeRegistryManifest`);
  } else if (bundled !== undefined) path = bundled;
  else path = await checkoutRuntimeFile("PrismatiXUiTypeRegistry.json");
  if (path === undefined) return undefined;
  invocation().runtimeManifestInputs.add(resolve(path));
  const emitter = join(dirname(path), process.platform === "win32"
    ? "PrismatiXUiTypeManifest.exe" : "PrismatiXUiTypeManifest");
  if (existsSync(emitter) && (await stat(emitter)).mtimeMs > (await stat(path)).mtimeMs + 1000)
    throw new Error(`UI TypeRegistry manifest is older than its native exporter: ${path}; rebuild PrismatiXUiTypeRegistryManifest`);
  const source = object(await readJson(path));
  if (source?.format !== "PrismatiXUiTypeRegistry" || source.schemaRevision !== 1 ||
      !Array.isArray(source.controls) || !source.controls.every((entry) => {
        const control = object(entry);
        return typeof control?.runtimeType === "string" && Array.isArray(control.properties) &&
          control.properties.every((value: unknown) => {
            const property = object(value);
            return typeof property?.id === "string" && typeof property.valueType === "string" &&
              typeof property.writable === "boolean" && typeof property.bindable === "boolean" &&
              typeof property.animatable === "boolean" &&
              (property.enumChoices === undefined ||
                Array.isArray(property.enumChoices) &&
                property.enumChoices.length <= 256 &&
                property.enumChoices.every((choice: unknown) =>
                  typeof choice === "string"));
          });
      })) throw new Error(`UI TypeRegistry manifest is invalid: ${path}`);
  return source as unknown as UiTypeRegistryMetadata;
}

export async function loadInputKeyRegistry(runtimeHint?: string,
  packagerPath?: string): Promise<InputKeyRegistryMetadata | undefined> {
  const filename = "PrismatiXInputKeyRegistry.json";
  const bundled = nativePackageFile(filename);
  let path: string | undefined;
  let location: string | undefined;
  if (runtimeHint !== undefined || packagerPath !== undefined) {
    const hint = resolve(runtimeHint ?? packagerPath!);
    location = runtimeHint === undefined ? dirname(hint)
      : (await stat(hint)).isDirectory() ? hint : dirname(hint);
    path = [join(location, filename),
      join(location, "share", "PrismatiX", filename),
      join(location, "..", "share", "PrismatiX", filename)]
      .find((candidate) => existsSync(candidate));
    const exporter = join(location, process.platform === "win32"
      ? "PrismatiXInputKeyManifest.exe" : "PrismatiXInputKeyManifest");
    if (path === undefined && existsSync(exporter))
      throw new Error(`Input key manifest was not found beside the selected native Runtime: ${hint}; rebuild PrismatiXInputKeyRegistryManifest`);
  } else if (bundled !== undefined) path = bundled;
  if (path === undefined) return undefined;
  const emitter = join(location ?? dirname(path), process.platform === "win32"
    ? "PrismatiXInputKeyManifest.exe" : "PrismatiXInputKeyManifest");
  if (existsSync(emitter) && (await stat(emitter)).mtimeMs > (await stat(path)).mtimeMs + 1000)
    throw new Error(`Input key manifest is older than its native exporter: ${path}; rebuild PrismatiXInputKeyRegistryManifest`);
  const source = object(await readJson(path));
  if (source?.format !== "PrismatiXInputKeyRegistry" || source.schemaRevision !== 1 ||
      !Array.isArray(source.keys) || source.keys.length === 0 ||
      !source.keys.every((key: unknown) => typeof key === "string" && key.length > 0) ||
      new Set(source.keys).size !== source.keys.length)
    throw new Error(`Input key manifest is invalid: ${path}`);
  return source as unknown as InputKeyRegistryMetadata;
}

export async function compileLoaded(loaded: LoadedProject, committedRevision?: number,
  registryOverride?: string, runtimeHint?: string, packagerPath?: string,
  onStoryProgress?: NonNullable<CompileProjectInput["onStoryProgress"]>,
  storyCompilationCache?: StoryProjectCompilationCache, development = false,
  /**
   * Story lines not yet in their .pxids.json map get temporary IDs and a
   * PXSTORY1405 warning instead of failing (validate, dev and run --dev).
   * Anything that ships keeps the default and fails until they are written.
   */
  provisionalStoryIds = development,
  /**
   * A missing background or character picture compiles to a labelled
   * stand-in with a PXSTORY1160 warning instead of failing: dev, run --dev,
   * and `build --artifact-only --placeholder-images` / `validate
   * --placeholder-images` for an editor's Preview. Anything that ships keeps
   * the default and fails.
   */
  placeholderImages = development) {
  const uiTypeRegistry = await loadUiRegistry(registryOverride, runtimeHint, packagerPath);
  // A UI registry named on its own sits in a Runtime build directory, beside
  // the input key registry that directory also exports.
  const inputKeyRegistry = await loadInputKeyRegistry(runtimeHint ??
    (packagerPath === undefined && registryOverride !== undefined
      ? dirname(resolve(registryOverride)) : undefined), packagerPath);
  // A compile checks tens of thousands of media paths, often grouped in a few
  // directories. Keep this inventory local to one synchronous compile call;
  // publication still fingerprints the actual files before accepting output.
  const directoryEntries = new Map<string, ReadonlySet<string> | null>();
  const resourceExists = (path: string): boolean => {
    let absolute: string;
    try { absolute = projectFile(loaded.root, path); }
    catch { return false; }
    const directory = dirname(absolute);
    let entries = directoryEntries.get(directory);
    if (entries === undefined) {
      loaded.consultedDirectories.add(directory);
      try {
        entries = new Set(readdirSync(directory, {withFileTypes: true})
          .filter((entry) => !entry.isSymbolicLink())
          .map((entry) => entry.name));
      } catch { entries = null; }
      directoryEntries.set(directory, entries);
    }
    return entries?.has(basename(absolute)) === true || existsSync(absolute);
  };
  const compiled = compileProject({project: loaded.project, documents: loaded.documents,
    documentSources: loaded.documentTexts,
    ...(loaded.textSnapshots.get(resolve(loaded.projectPath)) === undefined ? {} :
      {projectSource: {path: relative(loaded.root, loaded.projectPath).split(sep).join("/"),
        text: loaded.textSnapshots.get(resolve(loaded.projectPath))!}}),
    sourceFiles: loaded.sourceFiles, locales: loaded.locales,
    ...(loaded.storyIndexSource === undefined ? {} :
      {storyIndexSource: loaded.storyIndexSource}),
    projectPath: "project.pxproject",
    ...(loaded.storyPath === undefined ? {} : {storyPath: loaded.storyPath}),
    resourceExists,
    resourceText: (path) => {
      try {
        const absolute = projectFile(loaded.root, path);
        loaded.readResources.add(absolute);
        return readFileSync(absolute, "utf8");
      } catch { return undefined; }
    },
    resolveResourceInclude: (path) => loaded.includedResources[path],
    resolveResourceDirectory: (path) => listResourceDirectory(loaded.root, path, loaded.consultedDirectories),
    resolveStoryAssetRoot: (path) => loaded.storyAssetFiles[path],
    ...(onStoryProgress === undefined ? {} : {onStoryProgress}),
    ...(storyCompilationCache === undefined ? {} : {storyCompilationCache}),
    ...(committedRevision === undefined ? {} : {committedRevision}),
    // Playtests run before every translation has caught up with the Story.
    ...(development ? {untranslatedLocales: "default-locale" as const} : {}),
    // A picture not drawn yet is a labelled stand-in while writing; build and pack refuse it.
    ...(placeholderImages ? {missingImages: "placeholder" as const} : {}),
    ...(provisionalStoryIds ? {unsyncedStoryIds: "provisional" as const} : {}),
    ...(uiTypeRegistry === undefined ? {} : {uiTypeRegistry}),
    ...(inputKeyRegistry === undefined ? {} : {inputKeyRegistry}),
    extensionBuilds: loaded.extensionBuilds});
  const authored = [...loaded.uiWarnings, ...loaded.extensionWarnings, ...compiled.diagnostics];
  // Extensions' own UI text goes into each language's locale document.
  const ownStrings = extensionStrings(loaded.project, loaded.documents);
  const baked = compiled.artifact === undefined ? compiled
    : {...compiled, artifact: withExtensionStrings(compiled.artifact, ownStrings)};
  const named = withUiElements(withUiNodeNames(authored, loaded.documents, loaded.uiNodeSpans), loaded.documents);
  const result = {...baked, diagnostics: collapseRepeatedWarnings(
    loaded.uiNodeSpans.size === 0 ? named : withJsxNodeSpans(named,
      loaded.uiNodeSpans, loaded.root, loaded.textSnapshots))};
  const warnings: AuthoringDiagnostic[] = [];
  if (uiTypeRegistry === undefined &&
      Object.keys(loaded.documents).some((path) => /\.pxui(?:component)?$/u.test(path)))
    warnings.push({severity: "warning", code: "PXCLI1042",
      message: "Native UI property compatibility was not checked; select --runtime or --ui-registry"});
  if (inputKeyRegistry === undefined && Object.values(loaded.documents).some((document) => {
    const game = object(document);
    return game?.format === "PrismatiXGame" &&
      Array.isArray(game.inputActions) && game.inputActions.some((entry: unknown) => {
        const keys = object(entry)?.keys;
        return Array.isArray(keys) && keys.length > 0;
      });
  })) warnings.push({severity: "warning", code: "PXCLI1043",
    message: "Native input key names were not checked; select a Runtime with PrismatiXInputKeyRegistry.json"});
  if (result.valid && result.artifact !== undefined)
    warnings.push(...await glyphWarnings(result.artifact, loaded.locales,
      async (path) => readFile(projectFile(loaded.root, path)),
      {documents: loaded.documents, nodeSpans: loaded.uiNodeSpans}));
  // Which languages still show lines in the source language (validate, dev, build).
  if (result.valid && result.artifact !== undefined)
    warnings.push(...untranslatedWarnings(result.artifact, loaded.locales, ownStrings, loaded.documents));
  // prismatix.json ignoreWarnings also covers the warnings the CLI adds.
  const ignored = ignoredWarningCodes(loaded.project);
  const kept = warnings.filter((item) => !ignored.has(item.code));
  const diagnostics = ignored.size === 0 ? result.diagnostics
    : result.diagnostics.filter((item) => item.severity !== "warning" || !ignored.has(item.code));
  return kept.length === 0 && diagnostics === result.diagnostics ? result
    : {...result, diagnostics: [...diagnostics, ...kept]};
}
