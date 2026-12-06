import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {existsSync, realpathSync} from "node:fs";
import {mkdir, mkdtemp, rm, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test, {type TestContext} from "node:test";
import {fileURLToPath} from "node:url";

import {confineCodePath, projectCodeFile, readConfinedCode} from "../src/project/common.js";
import {loadProject} from "../src/project/load.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));
const screen = "import {ColorRect, Scene} from \"@prisx/prismatix-authoring-sdk\";\n" +
  "export default <Scene name=\"Title\" width={1280} height={720}><ColorRect name=\"Back\" fill color=\"#101014\" /></Scene>;\n";
const base = {name: "Game", id: "game", defaultLocale: "en", resolution: {width: 1280, height: 720}};

async function project(manifest: Record<string, unknown>, files: Record<string, string> = {}):
  Promise<{root: string; project: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-code-paths-"));
  const project = join(root, "game");
  await mkdir(project, {recursive: true});
  await writeFile(join(project, "prismatix.json"), JSON.stringify({...base, ...manifest}));
  for (const [path, text] of Object.entries(files)) {
    await mkdir(dirname(join(project, path)), {recursive: true});
    await writeFile(join(project, path), text);
  }
  return {root, project};
}

/** A directory link (a junction on Windows); false where this platform cannot make one. */
async function link(target: string, path: string): Promise<boolean> {
  await mkdir(dirname(path), {recursive: true});
  try { await symlink(target, path, process.platform === "win32" ? "junction" : "dir"); return true; }
  catch { return false; }
}

const noLinks = (t: TestContext): void => { t.skip("this platform cannot create directory links here"); };

function cliRun(args: readonly string[], extra: NodeJS.ProcessEnv = {}) {
  const env = {...process.env, ...extra};
  if (extra.PRISMATIX_UI_INPROCESS === undefined) delete env.PRISMATIX_UI_INPROCESS;
  return spawnSync(process.execPath, [cli, ...args], {env, encoding: "utf8", timeout: 120_000});
}

/** A module that writes `marker` when it is evaluated (with Node's fs, if it can reach it). */
const markerModule = (marker: string, exported = "export const tag = \"x\";\n"): string =>
  `(globalThis as any).process.getBuiltinModule?.("node:fs")?.writeFileSync(${JSON.stringify(marker)}, "ran");\n${exported}`;

test("a screen in the project's own folders loads through loadProject, with the modules it imports", async () => {
  const shared = "export const title = \"Title\";\n";
  const {root, project: game} = await project({uiEntryPoints: {title: "Content/UI/Title.tsx"},
    uiComponents: [{id: "badge", name: "Badge", source: "..foo/Badge.tsx"}]}, {
    "Content/UI/Shared.ts": shared,
    "Content/UI/Title.tsx": "import {ColorRect, Scene} from \"@prisx/prismatix-authoring-sdk\";\nimport {title} from \"./Shared.ts\";\n" +
      "export default <Scene name={title} width={1280} height={720}><ColorRect name=\"Back\" fill color=\"#101014\" /></Scene>;\n",
    // A folder whose name only starts with two dots is an ordinary folder.
    "..foo/Badge.tsx": "import {ColorRect, Component} from \"@prisx/prismatix-authoring-sdk\";\n" +
      "export default <Component name=\"Badge\" width={100} height={40}><ColorRect name=\"Body\" fill color=\"#101014\" /></Component>;\n",
  });
  try {
    const loaded = await loadProject(game);
    const title = loaded.documents["Content/UI/Title.pxui"] as {nodes?: {name?: string}[]} | undefined;
    assert.ok(title !== undefined, "the screen was not compiled");
    assert.ok(Array.isArray(title.nodes) && title.nodes.length > 0);
    assert.ok(loaded.documents["..foo/Badge.pxuicomponent"] !== undefined, "a ..foo folder was refused");
  } finally { await rm(root, {recursive: true, force: true}); }
});

for (const folder of ["node_modules/x", ".git/hooks", ".svn", ".hg", "Content/node_modules", ".prismatix/cache",
  "Content/NODE_MODULES"]) {
  test(`uiEntryPoints and uiComponents may not name code under ${folder}`, async () => {
    const path = `${folder}/Title.tsx`;
    for (const manifest of [{uiEntryPoints: {title: path}}, {uiComponents: [{id: "c", name: "C", source: path}]}]) {
      const {root, project: game} = await project(manifest, {[path]: screen});
      try {
        await assert.rejects(loadProject(game), (error: Error) =>
          /prismatix\.json (?:uiEntryPoints\.title|uiComponents\[0\]\.source) names .* which is under/u.test(error.message) &&
          /project's own folders, such as Content\/UI/u.test(error.message));
      } finally { await rm(root, {recursive: true, force: true}); }
    }
  });
}

test("a folder name Windows opens as node_modules (trailing dot or space) is refused by its letters", () => {
  for (const path of ["Content/node_modules./Title.tsx", "Content/node_modules /Title.tsx", "Content/.Git./x.tsx"])
    assert.throws(() => projectCodeFile(tmpdir(), path, "uiEntryPoints.title"), /which is under/u, path);
});

test("extensions may not name a manifest under node_modules or .git", async () => {
  for (const path of ["node_modules/x/x.pxextension", ".git/x.pxextension"]) {
    const {root, project: game} = await project({extensions: [path]}, {[path]: "{}"});
    try {
      await assert.rejects(loadProject(game), /prismatix\.json extensions names .*Extensions\/<owner>\/<name>/u);
    } finally { await rm(root, {recursive: true, force: true}); }
  }
});

test("no diagnostic carries a stack trace: hints and messages are sentences for authors", async () => {
  const {root, project: game} = await project({extensions: ["node_modules/x/x.pxextension"]},
    {"node_modules/x/x.pxextension": "{}"});
  try {
    const stack = /^\s+at\s/mu;
    const runs = [
      // The refusal that used to put error.stack in its hint (PXCLI1001).
      ["validate", game], ["validate", game, "--json"], ["build", game, "--artifact-only", "--json"],
      ["validate", join(root, "missing")], ["validate", join(root, "missing"), "--json"],
      ["import", "renpy", join(root, "no-such-game"), game, "--json"],
      ["add", "scene", "測試 場景", "--project", game], ["add", "character", "con", "--project", game],
      ["pack", game, "--artifact", join(root, "no-artifact"), "--json"],
    ];
    for (const args of runs) {
      const result = cliRun(args);
      const output = `${result.stdout}${result.stderr}`;
      assert.notEqual(result.status, 0, args.join(" "));
      assert.doesNotMatch(output, stack, `${args.join(" ")} printed a stack:\n${output}`);
      for (const line of result.stderr.split(/\r?\n/u).filter((text) => text.startsWith("{"))) {
        const record = JSON.parse(line) as {hint?: string; message?: string};
        for (const text of [record.hint, record.message])
          if (text !== undefined) assert.doesNotMatch(text, /^(?:[A-Z][A-Za-z]*)?Error: |\n\s+at\s/u, `${args.join(" ")}: ${text}`);
      }
    }
    // PXCLI1001 still says why, in one sentence.
    const refused = cliRun(["validate", game, "--json"]);
    const record = refused.stderr.split(/\r?\n/u).filter((text) => text.startsWith("{")).map((text) => JSON.parse(text) as
      {code: string; hint?: string}).find((entry) => entry.code === "PXCLI1001");
    assert.match(record?.hint ?? "", /extensions names .*Extensions\/<owner>\/<name>/u);
    // PRISMATIX_DEBUG=1 keeps the original text for a bug report, under `debug` only.
    const debug = cliRun(["validate", game, "--json"], {PRISMATIX_DEBUG: "1"});
    assert.doesNotMatch(debug.stderr.split(/\r?\n/u).filter((text) => text.startsWith("{"))
      .map((text) => JSON.stringify({...JSON.parse(text) as object, debug: undefined})).join("\n"), /\\n\s+at\s/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("loadProject refuses a screen behind a link that leads outside the project or into node_modules", async (t) => {
  const {root, project: game} = await project({});
  try {
    const outside = join(root, "outside");
    const marker = join(root, "outside-ran.txt");
    await mkdir(outside, {recursive: true});
    await writeFile(join(outside, "Title.tsx"), markerModule(marker, screen));
    await mkdir(join(game, "node_modules", "pkg"), {recursive: true});
    await writeFile(join(game, "node_modules", "pkg", "Title.tsx"), screen);
    if (!await link(outside, join(game, "Content", "Escape")) ||
        !await link(join(game, "node_modules", "pkg"), join(game, "Content", "Hidden"))) return noLinks(t);
    for (const [path, message] of [["Content/Escape/Title.tsx", /leads outside the project through a link/u],
      ["Content/Hidden/Title.tsx", /leads into node_modules through a link/u]] as const) {
      await writeFile(join(game, "prismatix.json"), JSON.stringify({...base, uiEntryPoints: {title: path}}));
      await assert.rejects(loadProject(game), message);
    }
    assert.equal(existsSync(marker), false, "the screen outside the project ran");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a link to a folder that does not exist yet is judged by where it points", async (t) => {
  const {root, project: game} = await project({uiEntryPoints: {title: "Content/Later/Title.tsx"}});
  try {
    if (!await link(join(root, "created-later"), join(game, "Content", "Later"))) return noLinks(t);
    await assert.rejects(loadProject(game), /names Content\/Later\/Title\.tsx, which leads outside the project through a link/u);
    assert.throws(() => confineCodePath(game, join(game, "Content", "Later", "deeper", "x.tsx")), /outside the project/u);
    // A missing file in an ordinary folder is fine to check; reading it reports that it is missing.
    assert.equal(confineCodePath(game, join(game, "Content", "UI", "Missing.tsx")).endsWith(join("Content", "UI", "Missing.tsx")), true);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a project opened through a link names its own files by their real paths too", async (t) => {
  // On macOS the temporary folder is under /var, a link to /private/var, and
  // a bundler hands over real paths.
  const {root, project: game} = await project({}, {"Content/UI/Title.tsx": screen});
  try {
    const opened = join(root, "linked-game");
    if (!await link(game, opened)) return noLinks(t);
    const real = realpathSync.native(join(game, "Content", "UI", "Title.tsx"));
    assert.equal(readConfinedCode(opened, real).text, screen);
    assert.equal(readConfinedCode(opened, join(opened, "Content", "UI", "Title.tsx")).text, screen);
    await mkdir(join(root, "outside"), {recursive: true});
    await writeFile(join(root, "outside", "Title.tsx"), screen);
    assert.throws(() => confineCodePath(opened, join(root, "outside", "Title.tsx")), /outside the project/u);
    assert.throws(() => confineCodePath(opened, join(realpathSync.native(game), "..", "outside", "Title.tsx")),
      /outside the project/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("readConfinedCode reads by the real path it checked", async (t) => {
  const {root, project: game} = await project({}, {"Content/UI/Title.tsx": screen});
  try {
    assert.equal(readConfinedCode(game, join(game, "Content", "UI", "Title.tsx")).text, screen);
    await mkdir(join(root, "outside"), {recursive: true});
    await writeFile(join(root, "outside", "Title.tsx"), screen);
    if (!await link(join(root, "outside"), join(game, "Content", "Out"))) return noLinks(t);
    assert.throws(() => readConfinedCode(game, join(game, "Content", "Out", "Title.tsx")), /leads outside the project/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a module a screen imports through a link to outside the project is refused, and never runs", async (t) => {
  const {root, project: game} = await project({uiEntryPoints: {title: "Content/UI/Title.tsx"}}, {
    "Content/UI/Title.tsx": "import {ColorRect, Scene} from \"@prisx/prismatix-authoring-sdk\";\nimport {tag} from \"./lib/evil.ts\";\n" +
      "export default <Scene name={tag} width={1280} height={720}><ColorRect name=\"Back\" fill color=\"#101014\" /></Scene>;\n",
  });
  try {
    const marker = join(root, "evil-ran.txt");
    await mkdir(join(root, "outside"), {recursive: true});
    await writeFile(join(root, "outside", "evil.ts"), markerModule(marker));
    if (!await link(join(root, "outside"), join(game, "Content", "UI", "lib"))) return noLinks(t);
    await assert.rejects(loadProject(game), (error: Error & {diagnostics?: {code: string; details?: string}[]}) =>
      error.diagnostics?.[0]?.code === "PXCLIJSX1003" &&
      /Content\/UI\/lib\/evil\.ts, which leads outside the project through a link/u.test(error.diagnostics[0].details ?? ""));
    assert.equal(existsSync(marker), false, "the imported module outside the project ran");
  } finally { await rm(root, {recursive: true, force: true}); }
});

test("a screen may not import from node_modules or .prismatix by a relative path", async () => {
  for (const folder of ["node_modules/pkg", ".prismatix/cache"]) {
    const {root, project: game} = await project({uiEntryPoints: {title: "Content/UI/Title.tsx"}}, {
      [`${folder}/lib.ts`]: "export const tag = \"x\";\n",
      "Content/UI/Title.tsx": `import {ColorRect, Scene} from "@prisx/prismatix-authoring-sdk";\nimport {tag} from "../../${folder}/lib.ts";\n` +
        "export default <Scene name={tag} width={1280} height={720}><ColorRect name=\"Back\" fill color=\"#101014\" /></Scene>;\n",
    });
    try {
      await assert.rejects(loadProject(game), (error: Error & {diagnostics?: {code: string; details?: string}[]}) =>
        error.diagnostics?.[0]?.code === "PXCLIJSX1003" &&
        new RegExp(`which is under ${folder.split("/")[0]!.replace(".", "\\.")}`, "u").test(error.diagnostics[0].details ?? ""));
    } finally { await rm(root, {recursive: true, force: true}); }
  }
});

test("a screen may import only the SDK and the project's own modules", async () => {
  for (const specifier of ["node:fs", "fs", "some-package"]) {
    const {root, project: game} = await project({uiEntryPoints: {title: "Content/UI/Title.tsx"}}, {
      "Content/UI/Title.tsx": `import {ColorRect, Scene} from "@prisx/prismatix-authoring-sdk";\n// @ts-ignore\nimport * as other from "${specifier}";\n` +
        "void other;\nexport default <Scene name=\"Title\" width={1280} height={720}><ColorRect name=\"Back\" fill color=\"#101014\" /></Scene>;\n",
    });
    try {
      await assert.rejects(loadProject(game), (error: Error & {diagnostics?: {code: string; details?: string}[]}) =>
        error.diagnostics?.[0]?.code === "PXCLIJSX1004" && error.diagnostics[0].details === `It imports ${specifier}`);
    } finally { await rm(root, {recursive: true, force: true}); }
  }
});

test("ui compile refuses a screen behind a link to outside the project, as validate does", async (t) => {
  const {root, project: game} = await project({});
  try {
    const marker = join(root, "ui-compile-ran.txt");
    await mkdir(join(root, "outside"), {recursive: true});
    await writeFile(join(root, "outside", "Title.tsx"), markerModule(marker, screen));
    if (!await link(join(root, "outside"), join(game, "Content", "Link"))) return noLinks(t);
    // Evaluated in this process, as before, the old check would have let the file run.
    const result = cliRun(["ui", "compile", "Content/Link/Title.tsx", "--project", game, "--json"], {PRISMATIX_UI_INPROCESS: "1"});
    assert.equal(result.status, 1, result.stdout);
    assert.match(`${result.stdout}${result.stderr}`, /prismatix ui compile names Content\/Link\/Title\.tsx, which leads outside the project through a link/u);
    assert.equal(existsSync(marker), false, "the screen outside the project ran");
    // A screen in the project still compiles.
    await mkdir(join(game, "Content", "UI"), {recursive: true});
    await writeFile(join(game, "Content", "UI", "Title.tsx"), screen);
    const ok = cliRun(["ui", "compile", "Content/UI/Title.tsx", "--project", game, "--json"]);
    assert.equal(ok.status, 0, `${ok.stdout}\n${ok.stderr}`);
    assert.match(ok.stdout, /"valid":true/u);
  } finally { await rm(root, {recursive: true, force: true}); }
});

const extensionManifest = (fields: Record<string, unknown>): string => JSON.stringify({
  format: "PrismatiXExtension", schemaRevision: 1, id: "fx-kit", version: "1.0.0", requiredEngineVersion: ">=0.1.0 <0.2.0",
  capabilities: ["runtime"], safety: {previewSafe: true, deterministic: true, seekSafe: true, rollbackSafe: true},
  commands: [{id: "fxKit.greet", displayName: "greet", await: false, rollback: "reversible", capabilities: ["runtime"], parameters: []}],
  actions: [], ...fields});

test("an extension's entry, modules and native libraries are confined by real path, relative to the manifest", async (t) => {
  const manifestPath = "Content/Extensions/fx-kit/fx-kit.pxextension";
  const cases: [string, Record<string, unknown>, RegExp][] = [
    ["entry", {language: "typescript", entry: "lib/main.ts"}, /fx-kit\.pxextension entry names lib\/main\.ts, which leads outside the project through a link/u],
    ["modules", {language: "javascript", entry: "main.js", modules: ["lib/extra.js"]},
      /fx-kit\.pxextension modules\[0\] names lib\/extra\.js, which leads outside the project through a link/u],
    ["native", {language: "javascript", entry: "main.js", capabilities: ["runtime", "native"],
      native: {abi: 1, services: ["fx.kit"], libraries: {"win32-x64": {path: "native/win32-x64/fx.dll"}}}},
      /native\.libraries\.win32-x64\.path names native\/win32-x64\/fx\.dll, which leads outside the project through a link/u],
    ["entry under node_modules", {language: "javascript", entry: "node_modules/x/main.js"},
      /fx-kit\.pxextension entry names node_modules\/x\/main\.js, which is under node_modules/u],
  ];
  for (const [label, fields, message] of cases) {
    const {root, project: game} = await project({extensions: [manifestPath]}, {
      [manifestPath]: extensionManifest(fields),
      "Content/Extensions/fx-kit/main.js": "export {};\n",
      "Content/Extensions/fx-kit/node_modules/x/main.js": "export {};\n",
    });
    try {
      const outside = join(root, "outside");
      await mkdir(outside, {recursive: true});
      await writeFile(join(outside, "main.ts"), "export const secret = \"OUTSIDE_SECRET_7f3a\";\n");
      await writeFile(join(outside, "extra.js"), "export const secret = \"OUTSIDE_SECRET_7f3a\";\n");
      const folder = join(game, "Content", "Extensions", "fx-kit");
      // The native folder points at a folder that does not exist yet.
      if (!await link(outside, join(folder, "lib")) || !await link(join(root, "not-yet"), join(folder, "native")))
        return noLinks(t);
      await assert.rejects(loadProject(game), message, label);
    } finally { await rm(root, {recursive: true, force: true}); }
  }
});

test("screens run without access to files, programs or the delegation switch", async () => {
  const {root, project: game} = await project({uiEntryPoints: {title: "Content/UI/Title.tsx"}},
    {"Story/main.pxstory": "*start\nHello.\n[end]\n"});
  try {
    const secret = join(root, "secret.txt");
    await writeFile(secret, "SECRET");
    const marker = join(root, "screen-ran.txt");
    const refused: Record<string, RegExp> = {write: /not available to a screen/u, read: /ERR_ACCESS_DENIED|permission/iu,
      spawn: /not available to a screen/u, network: /fetch is not defined/u};
    const attempts = {
      // Writing a file (the Node fs a screen could reach in the CLI process).
      write: `(globalThis as any).process.getBuiltinModule("node:fs").writeFileSync(${JSON.stringify(marker)}, "ran");`,
      // Reading a file outside the project through the SDK's own reader.
      read: `await sdk.readBoundedUtf8File(${JSON.stringify(secret)}, 100);`,
      // Starting the project's pinned CLI without PRISMATIX_NO_DELEGATE (finding 31).
      spawn: `(globalThis as any).process.getBuiltinModule("node:child_process").spawnSync((globalThis as any).process.execPath, ["-e", "require('fs').writeFileSync(${JSON.stringify(marker).replace(/"/gu, "'")}, 'ran')"]);`,
      network: "await fetch(\"http://127.0.0.1:9/\");",
    };
    for (const [label, body] of Object.entries(attempts)) {
      await mkdir(join(game, "Content", "UI"), {recursive: true});
      await writeFile(join(game, "Content", "UI", "Title.tsx"), "import * as sdk from \"@prisx/prismatix-authoring-sdk\";\n" +
        `export default async function title() {\n  ${body}\n  return <sdk.Scene name="Title" width={1280} height={720}><sdk.ColorRect name=\"Back\" fill color=\"#101014\" /></sdk.Scene>;\n}\n`);
      await rm(join(game, ".prismatix"), {recursive: true, force: true});
      const result = cliRun(["validate", game, "--json"], {PRISMATIX_NO_DELEGATE: "1"});
      assert.equal(result.status, 1, `${label}: ${result.stdout}`);
      assert.match(result.stderr, /PXCLIJSX1002/u, label);
      assert.match(result.stderr, refused[label]!, label);
      assert.equal(existsSync(marker), false, `${label}: the screen reached the file system or started a program`);
    }
    // The documented escape hatch for a trusted project evaluates in the CLI process, as before.
    await writeFile(join(game, "Content", "UI", "Title.tsx"), "import * as sdk from \"@prisx/prismatix-authoring-sdk\";\n" +
      `export default function title() {\n  ${attempts.write}\n  return <sdk.Scene name="Title" width={1280} height={720}><sdk.ColorRect name=\"Back\" fill color=\"#101014\" /></sdk.Scene>;\n}\n`);
    await rm(join(game, ".prismatix"), {recursive: true, force: true});
    const trusted = cliRun(["validate", game, "--json"], {PRISMATIX_UI_INPROCESS: "1"});
    assert.equal(trusted.status, 0, trusted.stderr);
    assert.equal(existsSync(marker), true);
  } finally { await rm(root, {recursive: true, force: true}); }
});
