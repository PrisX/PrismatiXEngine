// `prismatix create`: a new project, asking for the rest in a terminal.
import {isAbsolute, join, relative} from "node:path";
import {diagnostic, printDiagnostics, progress as reportProgress} from "../cli/diagnostics.js";
import {currentDirectory, machineOutput, writeStdout, resolvePath as resolve} from "../cli/io.js";
import type {Options} from "../cli/parse.js";
import {regularFile} from "../cli/project-path.js";
import {ejectBuiltinUi} from "../eject.js";
import {changeDirectory, cliVersion, type CreateAnswers, createWizard, runScript, say} from "../interactive.js";
import {createStarter, type CreateStep, defaultPackageManager, type PackageManager, pnpmInstalled} from "../starter.js";
import * as tui from "../tui.js";
import {canPrompt} from "../tui.js";
import {integerOption} from "../project/common.js";
import {builtinUiDirectory} from "./eject.js";

export function starterProjectId(value: string): string {
  return value.trim().toLowerCase().replace(/[^a-z0-9._-]+/gu, "-")
    .replace(/^[^a-z0-9]+/u, "").replace(/-+$/u, "").slice(0, 256) || "my-prismatix-game";
}

export function packageManagerOption(options: Options): PackageManager {
  const value = options.values.get("package-manager");
  if (value !== "npm" && value !== "pnpm") throw new RangeError("--package-manager must be npm or pnpm");
  return value;
}

/**
 * `create --json`'s progress records (docs/cli.md, Progress records), code
 * PXCLI1505: `create-template` once the template is copied, then
 * `create-install` when the tools' install starts (done false) and when it
 * has finished (done true), with the `packageManager` that runs it.
 */
export function createProgressRecord(step: CreateStep): Record<string, unknown> {
  const base = {event: "progress", severity: "information", code: "PXCLI1505"};
  if (step.step === "template-copied")
    return {...base, phase: "create-template", done: true, message: "Copied the starter template"};
  const done = step.step === "install-finished";
  return {...base, phase: "create-install", done, packageManager: step.packageManager,
    message: done ? `Installed the project's tools with ${step.packageManager}`
      : `Installing the project's tools with ${step.packageManager}`};
}

export async function createCommand(options: Options): Promise<number> {
  // In a terminal, `create` without a folder asks for the rest; scripts, CI
  // and --json keep the non-interactive defaults.
  const interactive = canPrompt();
  const wizard = interactive && options.positional[0] === undefined;
  if (interactive) tui.intro(`PrismatiX ${cliVersion}`);
  let answers: CreateAnswers | undefined;
  try {
    const template = options.values.get("template");
    if (template !== undefined && template !== "minimal" && template !== "adv")
      throw new Error("--template must be minimal or adv");
    if (wizard) {
      const detected = options.values.has("package-manager") ? packageManagerOption(options) : await defaultPackageManager();
      const asked = await createWizard({
        ...(options.values.has("name") ? {name: options.values.get("name")!} : {}),
        ...(options.values.has("locale") ? {locale: options.values.get("locale")!} : {}),
        ...(template !== undefined ? {template} : {}),
        ...(options.values.has("width") ? {width: integerOption(options, "width", 1280, 1, 16384)} : {}),
        ...(options.values.has("height") ? {height: integerOption(options, "height", 720, 1, 16384)} : {}),
        ...(options.values.has("package-manager") ? {packageManager: detected} : {}),
        detected, pnpmFound: await pnpmInstalled(),
      });
      if (tui.isCancel(asked)) { tui.cancelled(say("已取消，沒有建立任何東西。", "Cancelled; nothing was created.")); return 130; }
      answers = asked;
    }
  } catch (error) {
    printDiagnostics([diagnostic("PXCLI0001", "Invalid command arguments", undefined, String(error))]);
    return 2;
  }
  const target = answers?.target ?? resolve(options.positional[0] ?? "my-prismatix-game");
  const template = answers?.template ?? options.values.get("template") ?? "minimal";
  const progress = interactive ? tui.spinner() : undefined;
  try {
    progress?.start(say("複製範本與素材", "Copying the template and art"));
    const result = await createStarter(target, {
      ...(answers ? {name: answers.name} : options.values.has("name") ? {name: options.values.get("name")!} : {}),
      ...(options.values.has("id") ? {id: options.values.get("id")!} : {}),
      ...(answers ? {locale: answers.locale} : options.values.has("locale") ? {locale: options.values.get("locale")!} : {}),
      width: answers?.width ?? integerOption(options, "width", 1280, 1, 16384),
      height: answers?.height ?? integerOption(options, "height", 720, 1, 16384),
      ...(options.flags.has("empty") ? {empty: true} : {}),
      ...(options.flags.has("placeholder-art") ? {placeholderArt: true} : {}),
      ...(answers ? {packageManager: answers.packageManager}
        : options.values.has("package-manager") ? {packageManager: packageManagerOption(options)} : {}),
      ...(progress ? {quiet: true, onInstall: (manager: PackageManager) =>
        progress.message(say(`用 ${manager} 安裝專案工具`, `Installing the project's tools with ${manager}`))} : {}),
      // --json: each step as a progress record; the readable lines stay as they were.
      ...(machineOutput() ? {onStep: (step: CreateStep) => reportProgress(createProgressRecord(step))} : {}),
    });
    // The "adv" template starts from editable copies of the stock screens
    // a typical ADV game restyles first.
    if (template === "adv") {
      progress?.message(say("複製可修改的介面 TSX", "Copying editable screen TSX"));
      await ejectBuiltinUi(result.root, ["hud", "save", "load", "settings", "backlog"],
        await builtinUiDirectory(options), true);
    }
    if (progress === undefined) {
      writeStdout(machineOutput() ? `${JSON.stringify({created: true, ...result,
        next: [`prismatix dev ${JSON.stringify(target)}`]})}\n` :
        `Created ${result.root}\nEdit Story/main.pxstory, then run: prismatix dev ${JSON.stringify(target)}\n`);
      return 0;
    }
    const shown = relative(currentDirectory(), result.root);
    const where = shown && !shown.startsWith("..") && !isAbsolute(shown) ? shown : result.root;
    progress.stop(say(`已建立 ${where}`, `Created ${where}`));
    const manager: PackageManager = answers?.packageManager ??
      (await regularFile(join(result.root, "pnpm-lock.yaml")) ? "pnpm" : "npm");
    tui.note(say("下一步", "Next steps"), [
      changeDirectory(result.root),
      `${runScript(manager, "dev")}      ${tui.color.dim(say("# 開啟預覽，存檔就會更新", "# live preview, updates on save"))}`,
      tui.color.dim(say("劇本在 Story/main.pxstory", "The story is in Story/main.pxstory")),
    ]);
    if (wizard) {
      const start = await tui.confirm({message: say("現在開啟預覽嗎？", "Open the preview now?"),
        active: say("好", "Yes"), inactive: say("等等再說", "Not now")});
      if (start === true) {
        tui.outro(tui.color.dim(`prismatix dev ${JSON.stringify(result.root)}`));
        const {runCli} = await import("../cli/main.js");
        return runCli(["dev", result.root]);
      }
    }
    tui.outro(say("祝創作愉快！", "Happy writing!"));
    return 0;
  } catch (error) {
    if (progress) {
      progress.stop(say("建立失敗", "Could not create the project"), true);
      tui.log.error(error instanceof Error ? error.message : String(error));
      tui.cancelled(say("專案沒有建立完成；修正後再試一次。", "The project was not completed; fix this and try again."));
      return 1;
    }
    printDiagnostics([diagnostic("PXCLI1501", "Project could not be created", target, String(error))]);
    return 1;
  }
}
