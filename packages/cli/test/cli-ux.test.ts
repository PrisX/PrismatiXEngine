// The command line itself: parsing and validation from the specification,
// did-you-mean, help, completion scripts and startup cost.
import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, mkdir, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import test from "node:test";

import {completionScript, type Shell} from "../src/cli/completion.js";
import {commandHelp, topLevelHelp, workflowsHelp} from "../src/cli/help.js";
import {canonicalArgs} from "../src/cli/main.js";
import {closest, editDistance, parseCommandLine, parseOptions, UsageError, wantsJson} from "../src/cli/parse.js";
import {implementedCommands} from "../src/cli/run.js";
import {
  builtinRouteNames, commands, desktopPlatformNames, findCommand, importFormatNames, sharingHelp, webRendererNames,
} from "../src/cli/spec.js";
import {builtinRoutes} from "../src/eject.js";
import {DEFAULT_REGISTRY, REGISTRY_SETTING} from "../src/extension-registry.js";
import {importFormats} from "../src/importers/command.js";
import {nativePlatforms} from "../src/runtime-discovery.js";
import {webRenderers} from "../src/web-export.js";

const cli = resolve("dist/src/cli.js");
const snapshots = fileURLToPath(new URL("../../test/fixtures/help/", import.meta.url));

function command(name: string) {
  const spec = findCommand(name);
  assert.ok(spec, name);
  return spec;
}

function refused(name: string, args: readonly string[], message: RegExp): void {
  assert.throws(() => parseOptions(command(name), args), (error: unknown) =>
    error instanceof UsageError && message.test(error.message), `${name} ${args.join(" ")}`);
}

async function write(path: string, value: string): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value, "utf8");
}

test("options parse long, short and inline forms, and -- ends them", () => {
  const options = parseOptions(command("build"), ["game", "-o", "out", "--compression=fast", "--encrypt"]);
  assert.deepEqual(options.positional, ["game"]);
  assert.equal(options.values.get("output"), "out");
  assert.equal(options.values.get("compression"), "fast");
  assert.ok(options.flags.has("encrypt"));
  assert.equal(parseOptions(command("build"), ["-o=dist"]).values.get("output"), "dist");
  const after = parseOptions(command("validate"), ["--", "--json"]);
  assert.deepEqual(after.positional, ["--json"]);
  assert.equal(after.flags.has("json"), false);
  assert.equal(wantsJson(["validate", "--", "--json"]), false);
  assert.equal(wantsJson(["validate", "--json"]), true);
  const platforms = parseOptions(command("pack"), ["--platform", "linux-x64", "--platform=win32-x64"]);
  assert.equal(platforms.values.get("platform"), "linux-x64,win32-x64");
});

test("the old error messages are kept for every refused combination", () => {
  refused("build", ["--distribution"], /^--distribution was removed; build writes a distribution unless --artifact-only is given$/u);
  refused("dev", ["--smoke"], /^--smoke was removed; use --once$/u);
  for (const name of ["create-patch", "apply-patch"])
    assert.throws(() => parseCommandLine([name, "--base", "a"]), (error: unknown) =>
      error instanceof UsageError && error.message.startsWith(`${name} was removed; use create-overlay`), name);
  for (const name of ["build", "run", "release", "pack"])
    refused(name, ["--previous-package", "p"], /^--previous-package was removed; every release loads the saves of earlier ones/u);
  refused("build", ["--artifact-only", "--artifact", "a"], /^--artifact-only and --artifact cannot be combined$/u);
  refused("build", ["--artifact-only", "--archive-shards", "2"], /^--archive-shards requires a distribution build$/u);
  refused("build", ["--archive-shards", "65"], /^--archive-shards must be an integer from 1 to 64$/u);
  refused("build", ["--compression", "huge"], /^--compression must be none, fast, balanced, or maximum$/u);
  refused("build", ["--artifact", "a", "--ui-registry", "r"], /requires a fresh build/u);
  refused("build", ["a", "b"], /^Expected one project or save path/u);
  refused("build", ["--output"], /^--output requires a value$/u);
  refused("build", ["--encrypt=yes"], /^--encrypt is a flag and does not accept a value$/u);
  refused("build", ["--output", "a", "-o", "b"], /^Duplicate option: --output$/u);
  refused("pack", ["--verify-media"], /^--verify-media requires pack --check$/u);
  refused("pack", ["--web-renderer", "webgpu"], /^--web-renderer requires --target web$/u);
  refused("pack", ["--target", "web", "--web-renderer", "vulkan"], /^--web-renderer must be webgl2 or webgpu$/u);
  refused("pack", ["--target", "web", "--check"], /^--check cannot be combined with --target web$/u);
  refused("pack", ["--debug"], /^--debug requires --target android$/u);
  refused("pack", ["--target", "web", "--platform", "linux-x64"], /^--platform and --archive apply to desktop packs/u);
  refused("pack", ["--target", "tvos"], /^--target must be desktop, android, ios or web$/u);
  refused("validate", ["--platform", "linux-x64"], /^validate --platform requires --target desktop$/u);
  refused("plan-patch", ["old"], /^plan-patch uses named paths, not a positional project path$/u);
  refused("eject", ["ui"], /^Use prismatix eject ui <route\|all>$/u);
  refused("ui", ["compile"], /^Use prismatix ui compile <file.tsx>/u);
  refused("add", ["platform"], /or prismatix add platform --check to list what is installed$/u);
  refused("add", ["platform", "linux-x64", "win32-x64", "--from", "x.tgz"], /^--from installs exactly one platform$/u);
  refused("add", ["scene", "s", "--check"], /^--check only applies to add web-player and add platform$/u);
  refused("extension", ["create"], /^Use prismatix extension create <id>/u);
  refused("import", ["artemis"], /^Use prismatix import <format> <source> \[project\]/u);
  refused("import", ["kirikiri", "game"], /^Unknown import format kirikiri; expected artemis, screenplay, kag, renpy$/u);
  refused("create", ["--width", "0"], /^--width must be an integer from 1 to 16384$/u);
  refused("dev", ["--debounce"], /^--debounce requires a value$/u);
  // Accepted lines.
  parseOptions(command("add"), ["platform", "--check"]);
  parseOptions(command("pack"), ["--target", "web", "--web-renderer", "webgpu"]);
  parseOptions(command("pack"), ["--platform", "linux-x64"]);
  parseOptions(command("extension"), ["search"]);
  parseOptions(command("test"), ["a.ts", "b.ts"]);
  // --help shows the help whatever else is wrong.
  assert.ok(parseOptions(command("eject"), ["--help"]).flags.has("help"));
  assert.ok(parseOptions(command("build"), ["-h"]).flags.has("help"));
});

test("did-you-mean suggests close commands, subcommands and options", () => {
  assert.equal(editDistance("validte", "validate"), 1);
  assert.equal(editDistance("bulid", "build"), 1);
  assert.deepEqual(closest("validte", commands.map((item) => item.name)), ["validate"]);
  assert.deepEqual(closest("zzzzzz", commands.map((item) => item.name)), []);
  assert.throws(() => parseCommandLine(["validte"]), /Unknown command: validte \(did you mean prismatix validate\?\)/u);
  assert.throws(() => parseCommandLine(["build", "--ouptut", "x"]), /Unknown option for build: --ouptut \(did you mean --output\?\)/u);
  assert.throws(() => parseCommandLine(["add", "charcter", "hero"]), /did you mean prismatix add character\?/u);
  assert.throws(() => parseCommandLine(["completion", "bahs"]), /did you mean prismatix completion bash\?/u);
  assert.throws(() => parseCommandLine(["help", "relese"]), /did you mean prismatix release\?/u);
});

test("top-level forms: help, version, aliases and the menu", () => {
  assert.equal(parseCommandLine([]).kind, "menu");
  for (const args of [["--help"], ["-h"], ["help"]]) assert.equal(parseCommandLine(args).kind, "help");
  for (const args of [["--version"], ["-v"], ["version"], ["version", "--json"]]) assert.equal(parseCommandLine(args).kind, "version");
  const help = parseCommandLine(["help", "play"]);
  assert.equal(help.kind === "help" ? help.topic?.name : undefined, "run");
  const play = parseCommandLine(["play", "--dev"]);
  assert.equal(play.kind === "command" ? play.spec.name : undefined, "run");
  // The pinned CLI gets long names only, which every CLI version reads.
  const parsed = parseCommandLine(["play", "game", "-o", "out", "--dev"]);
  assert.ok(parsed.kind === "command");
  assert.deepEqual(canonicalArgs(parsed.spec, parsed.options), ["run", "--dev", "--output=out", "game"]);
});

test("the specification agrees with the modules it describes", () => {
  assert.deepEqual([...implementedCommands()].sort(), commands.map((item) => item.name)
    .filter((name) => name !== "help" && name !== "version").sort());
  assert.deepEqual([...webRendererNames], [...webRenderers]);
  assert.deepEqual([...builtinRouteNames], [...builtinRoutes]);
  assert.deepEqual([...desktopPlatformNames], [...nativePlatforms]);
  assert.deepEqual([...importFormatNames].sort(), [...importFormats].sort());
  assert.ok(sharingHelp.some((line) => line.includes(`settings["${REGISTRY_SETTING}"], else ${DEFAULT_REGISTRY}`)));
  for (const spec of commands) {
    assert.ok(spec.summary.length > 0 && spec.usage.length > 0, spec.name);
    const names = new Set<string>();
    const shorts = new Set<string>(["h"]);
    for (const option of spec.options) {
      assert.ok(!names.has(option.name), `${spec.name} --${option.name} declared twice`);
      names.add(option.name);
      assert.ok(option.description.length > 0, `${spec.name} --${option.name} has a description`);
      if (option.short !== undefined) {
        assert.ok(!shorts.has(option.short), `${spec.name} -${option.short} is ambiguous`);
        shorts.add(option.short);
      }
    }
    for (const rule of spec.rules ?? []) {
      const referenced = rule.kind === "conflicts" ? [...rule.options] : rule.kind === "requires" ? [rule.option] : [];
      for (const name of referenced) assert.ok(names.has(name), `${spec.name} rule names unknown --${name}`);
    }
  }
});

test("help matches its snapshots", async () => {
  const pages: Record<string, string> = {
    "top.txt": topLevelHelp("0.0.0"),
    "build.txt": commandHelp(command("build")),
    "pack.txt": commandHelp(command("pack")),
    "add.txt": commandHelp(command("add")),
    "workflows.txt": workflowsHelp(),
  };
  for (const [file, text] of Object.entries(pages)) {
    const path = join(snapshots, file);
    if (process.env.UPDATE_SNAPSHOTS === "1") await write(path, text);
    assert.equal(text, (await readFile(path, "utf8")).replaceAll("\r\n", "\n"), `${file}; UPDATE_SNAPSHOTS=1 refreshes it`);
  }
  const top = topLevelHelp("0.0.0");
  for (const spec of commands) assert.match(top, new RegExp(`\\n  ${spec.name}\\b`, "u"));
  assert.match(commandHelp(command("pack")), /--web-renderer <renderer>.*needs --target web/u);
  assert.match(top, /Not sure which to use\?  prismatix help workflows/u);
  // Each command whose job overlaps another's says when to pick it and
  // points at the others and the workflows table.
  for (const [name, siblings] of [["dev", ["run"]], ["run", ["dev", "build"]], ["build", ["run", "pack", "release"]],
    ["pack", ["build", "release"]], ["release", ["pack", "build"]]] as const) {
    const page = commandHelp(command(name));
    assert.match(page, /\nUse it when /u, `${name} says when to use it`);
    for (const sibling of [...siblings, "help workflows"])
      assert.match(page, new RegExp(`See also .*prismatix ${sibling}(,|$)`, "mu"), `${name} points to ${sibling}`);
  }
});

test("the binary prints help on stdout, versions, and plain errors after --", () => {
  const help = spawnSync(process.execPath, [cli, "--help"], {encoding: "utf8", env: {...process.env, NO_COLOR: "1"}});
  assert.equal(help.status, 0);
  assert.match(help.stdout, /Most used/u);
  assert.doesNotMatch(help.stdout, /\x1b\[/u, "NO_COLOR keeps help plain");
  const workflows = spawnSync(process.execPath, [cli, "help", "workflows"], {encoding: "utf8", env: {...process.env, NO_COLOR: "1"}});
  assert.equal(workflows.status, 0);
  assert.match(workflows.stdout, /Open the real game at a line +prismatix run --at <scene:line>/u);
  const colored = spawnSync(process.execPath, [cli, "help", "build"], {encoding: "utf8", env: {...process.env, FORCE_COLOR: "1", NO_COLOR: ""}});
  assert.match(colored.stdout, /\x1b\[1m/u);
  const version = spawnSync(process.execPath, [cli, "--version", "--json"], {encoding: "utf8"});
  assert.equal(version.status, 0);
  const report = JSON.parse(version.stdout) as {version: {cli: {version: string}; node: string}};
  assert.match(report.version.cli.version, /^\d+\.\d+\.\d+/u);
  assert.equal(report.version.node, process.version);
  const unknown = spawnSync(process.execPath, [cli, "validte"], {encoding: "utf8"});
  assert.equal(unknown.status, 2);
  assert.match(unknown.stderr, /did you mean prismatix validate/u);
  // --json after -- is a positional value, so the error stays human-readable.
  const human = spawnSync(process.execPath, [cli, "build", "--ouptut", "x", "--", "--json"], {encoding: "utf8"});
  assert.equal(human.status, 2);
  assert.match(human.stderr, /^error PXCLI0001/mu);
  const machine = spawnSync(process.execPath, [cli, "build", "--ouptut", "x", "--json"], {encoding: "utf8"});
  assert.equal((JSON.parse(machine.stderr.trim()) as {code: string}).code, "PXCLI0001");
});

test("completion scripts name every command and parse in the shells installed here", async () => {
  const directory = await mkdtemp(join(tmpdir(), "prismatix-completion-"));
  try {
    for (const shell of ["bash", "zsh", "fish", "powershell"] as const satisfies readonly Shell[]) {
      const script = completionScript(shell);
      for (const spec of commands) assert.ok(script.includes(spec.name), `${shell} completes ${spec.name}`);
      assert.ok(script.includes("web-renderer") && script.includes("webgpu"), `${shell} completes option values`);
      const file = join(directory, `prismatix.${shell}`);
      await writeFile(file, script, "utf8");
      // bash gets the script on stdin: the bash found on a Windows PATH may be WSL's, which cannot read a Windows path.
      const checker = shell === "bash" ? ["bash", ["-n"]] : shell === "zsh" ? ["zsh", ["-n", file]]
        : shell === "fish" ? ["fish", ["--no-execute", file]]
        : ["pwsh", ["-NoProfile", "-NonInteractive", "-Command",
          `$errors = $null; [System.Management.Automation.Language.Parser]::ParseFile('${file.replaceAll("'", "''")}', [ref]$null, [ref]$errors) | Out-Null; if ($errors.Count) { $errors | ForEach-Object { $_.Message }; exit 1 }`]];
      const result = spawnSync(checker[0] as string, checker[1] as string[], {encoding: "utf8", ...(shell === "bash" ? {input: script} : {})});
      if (result.error !== undefined) continue; // That shell is not installed here.
      assert.equal(result.status, 0, `${shell}: ${result.stdout}${result.stderr}`);
    }
    // bash completes commands, options, choices and subcommands.
    const bash = completionScript("bash");
    const complete = (line: string): string[] => {
      const words = line.split(" ");
      const script = `${bash}\nCOMP_WORDS=(${words.map((word) => `'${word}'`).join(" ")}); ` +
        `COMP_CWORD=${words.length - 1}; _prismatix; printf '%s\\n' "\${COMPREPLY[@]}"\n`;
      const result = spawnSync("bash", ["-s"], {encoding: "utf8", input: script});
      return result.error === undefined ? result.stdout.split("\n").filter(Boolean) : ["skip"];
    };
    const values = complete("prismatix pack --web-renderer ");
    if (values[0] !== "skip") {
      assert.deepEqual(values, ["webgl2", "webgpu"]);
      assert.ok(complete("prismatix val").includes("validate"));
      assert.ok(complete("prismatix build --out").includes("--output"));
      assert.deepEqual(complete("prismatix eject "), ["ui"]);
      assert.ok(complete("prismatix eject ui ").includes("settings"));
    }
  } finally { await rm(directory, {recursive: true, force: true}); }
});

test("help and version start without loading the compiler or any command", () => {
  // Records every module the binary resolves for --help.
  const probe = `import {registerHooks} from "node:module";
const seen = [];
registerHooks({resolve(specifier, context, next) { const result = next(specifier, context); seen.push(result.url); return result; }});
process.argv = [process.argv[0], ${JSON.stringify(cli)}, "--help"];
const write = process.stdout.write.bind(process.stdout);
process.stdout.write = () => true;
await import(${JSON.stringify(new URL(`file:///${cli.replaceAll("\\", "/")}`).href)});
process.stdout.write = write;
console.log(JSON.stringify(seen));`;
  const result = spawnSync(process.execPath, ["--input-type=module", "-e", probe], {encoding: "utf8"});
  assert.equal(result.status, 0, result.stderr);
  const loaded = JSON.parse(result.stdout.trim().split("\n").at(-1)!) as string[];
  for (const url of loaded) {
    assert.doesNotMatch(url, /authoring-sdk\/dist\/src\/index\.js|typescript|esbuild|\/commands\/|\/project\//u, url);
  }
  // A loose guard against startup regressions: the median of five runs.
  const times: number[] = [];
  for (let run = 0; run < 5; run += 1) {
    const started = process.hrtime.bigint();
    const help = spawnSync(process.execPath, [cli, "--version"], {encoding: "utf8"});
    times.push(Number(process.hrtime.bigint() - started) / 1e6);
    assert.equal(help.status, 0);
  }
  times.sort((left, right) => left - right);
  assert.ok(times[2]! < 1500, `prismatix --version took ${times[2]} ms`);
});
