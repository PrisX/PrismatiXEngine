// `prismatix validate`: checks the whole project. It writes nothing but the
// local Story cache under .prismatix/cache, which later checks and builds reuse.
import {ENGINE_VERSION} from "@prisx/prismatix-authoring-sdk";
import {diagnostic, errorHint, printDiagnostics, storyProgressReporter} from "../cli/diagnostics.js";
import {invocation, writeStdout} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {type BuildTarget, platformFindings, resolveNativeUserFiles} from "../extension-native.js";
import {projectExtensions} from "../extension-scaffold.js";
import {parsePlatformList} from "../platform-runtime.js";
import {object} from "../project/common.js";
import {JsxAuthoringFailure} from "../project/jsx.js";
import {compileLoaded, loadProject} from "../project/load.js";
import {loadStoryCompilationCache, saveStoryCompilationCache} from "../story-disk-cache.js";

export async function validateCommand(options: Options): Promise<number> {
  try {
    invocation().nativeSigningMode = "check";
    const loaded = await loadProject(options.positional[0]);
    const storyCache = await loadStoryCompilationCache(loaded.root);
    // Lines without a saved ID yet are a warning here; pack and release
    // still require them (prismatix ids --sync --write). --strict-ids makes
    // them the error pack reports, for CI.
    // A missing picture is an error here, as in pack: validate is the check
    // before a release. --placeholder-images makes it the warning dev gives.
    const result = await compileLoaded(loaded, undefined, options.values.get("ui-registry"),
      options.values.get("runtime"), undefined, storyProgressReporter(), storyCache, false,
      !options.flags.has("strict-ids"), options.flags.has("placeholder-images"));
    await saveStoryCompilationCache(loaded.root, storyCache);
    // --target checks the extensions against a build target, as pack does.
    const target = options.values.get("target");
    const buildTarget: BuildTarget | undefined = target === undefined ? undefined
      : target === "web" ? {kind: "web"} : target === "android" ? {kind: "android"} : target === "ios" ? {kind: "ios"}
        : {kind: "desktop", platforms: parsePlatformList([options.values.get("platform") ?? "host"])};
    const extensions = buildTarget === undefined ? [] : await projectExtensions(loaded.root);
    const targetFindings = buildTarget === undefined ? [] : [...platformFindings(extensions, buildTarget),
      ...(buildTarget.kind === "web" ? [] : (await resolveNativeUserFiles(loaded.root, extensions,
        buildTarget.kind === "android" ? ["android-arm64"] : buildTarget.kind === "ios" ? [] : buildTarget.platforms)).findings)];
    printDiagnostics([...result.diagnostics, ...targetFindings]);
    if (!result.valid || targetFindings.some((item) => item.severity === "error")) return 1;
    const includedFiles = new Set(Object.values(loaded.includedResources).flat());
    const projectAssets = result.artifact!.project.assets;
    const catalogIncludeOverlap = (Array.isArray(projectAssets) ? projectAssets : []).filter((asset) => {
      const source = object(asset)?.source;
      return typeof source === "string" && includedFiles.has(source);
    }).length;
    writeStdout(`${JSON.stringify({valid: true, engineVersion: ENGINE_VERSION,
      project: loaded.projectPath, resourceFiles: result.artifact!.dependencies.length,
      includeRoots: Object.keys(loaded.includedResources).length,
      includedFiles: Object.values(loaded.includedResources).reduce((sum, files) => sum + files.length, 0),
      catalogIncludeOverlap})}\n`);
    return 0;
  } catch (error) {
    if (error instanceof JsxAuthoringFailure) {
      printDiagnostics(error.diagnostics);
      return 1;
    }
    printDiagnostics([diagnostic(
      "PXCLI1001",
      "Project could not be loaded",
      options.positional[0],
      errorHint(error),
    )]);
    return 1;
  }
}
