// validate refuses a button whose action nothing has (PXBUILD1079): the
// Player's actions, the UI runtime's, the extensions' and the project's
// host actions are known; the problem names the element, points at its TSX
// line, suggests the nearest known name and, on a screen made without TSX
// (a .pxui from the Studio), says which element in `element: {id, name}`.

import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdtemp, mkdir, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import test from "node:test";

const cli = resolve("dist/src/cli.js");
const run = (args: readonly string[]) => spawnSync(process.execPath, [cli, ...args], {encoding: "utf8"});

interface Diagnostic {
  code: string; message: string; path?: string; hint?: string; details?: string;
  span?: {path: string; start: {line: number}}; element?: {id: string; name?: string};
}

// validate --json writes one diagnostic per line (and a result with `diagnostics` when it passes).
const diagnosticsOf = (output: string): Diagnostic[] => output.split(/\r?\n/u).flatMap((line) => {
  if (!line.startsWith("{")) return [];
  const value = JSON.parse(line) as Diagnostic & {diagnostics?: Diagnostic[]};
  return value.diagnostics ?? (typeof value.code === "string" ? [value] : []);
});

test("a button whose action nothing has is a validate error naming it, with the nearest known action", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-ui-actions-"));
  try {
    await writeFile(join(root, "prismatix.json"), `${JSON.stringify({name: "Actions", id: "actions",
      defaultLocale: "en", resolution: {width: 1280, height: 720}}, null, 2)}\n`);
    await mkdir(join(root, "Story"), {recursive: true});
    await writeFile(join(root, "Story", "main.pxstory"), "*start\nHello.\n[end]\n");
    const created = run(["extension", "create", "asker", "--template", "command", "--project", root, "--json"]);
    assert.equal(created.status, 0, created.stderr);
    // An Action of the extension's own, as a screen's buttons run it.
    const manifestPath = join(root, "Content/Extensions/asker/asker.pxextension");
    const manifest = JSON.parse(await readFile(manifestPath, "utf8")) as {actions: unknown[]};
    const answer = "asker.answer";
    manifest.actions = [{id: answer, displayName: "Answer", capabilities: ["runtime"],
      parameters: [{name: "value", type: "string", required: true}]}];
    await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`);
    const entry = join(root, "Content/Extensions/asker/main.ts");
    await writeFile(entry, `${(await readFile(entry, "utf8")).replace("defineCommand}", "defineAction, defineCommand}")}\n` +
      `defineAction(${JSON.stringify(answer)}, () => {});\n`);
    await mkdir(join(root, "Content/UI"), {recursive: true});
    const lines = [
      `import {Button, Scene} from "@prisx/prismatix-authoring-sdk";`,
      `export default <Scene name="Menu" width={1280} height={720}>`,
      `  <Button name="Start" size={[200, 60]} text="Start" action={{id: "game.start"}} />`,
      `  <Button name="Ask" position={[0, 80]} size={[200, 60]} text="Ask" action={{id: "${answer}", arguments: {value: "a"}}} />`,
      `  <Button name="Bad" position={[0, 160]} size={[200, 60]} text="Bad" action={{id: "nosuch.act"}} />`,
      `  <Button name="Near" position={[0, 240]} size={[200, 60]} text="Near" action={{id: "${answer.slice(0, -1)}"}} />`,
      `</Scene>;`, ""];
    await writeFile(join(root, "Content/UI/Menu.tsx"), lines.join("\n"));
    const project = JSON.parse(await readFile(join(root, "prismatix.json"), "utf8")) as Record<string, unknown>;
    const withScreen = (path: string) => writeFile(join(root, "prismatix.json"),
      `${JSON.stringify({...project, uiEntryPoints: {menu: path}}, null, 2)}\n`);

    // Written in TSX: each unknown one is an error at its line.
    await withScreen("Content/UI/Menu.tsx");
    const tsx = run(["validate", root, "--json"]);
    assert.notEqual(tsx.status, 0, "validate fails");
    const found = diagnosticsOf(`${tsx.stdout}\n${tsx.stderr}`).filter((item) => item.code === "PXBUILD1079");
    assert.equal(found.length, 2, JSON.stringify(diagnosticsOf(`${tsx.stdout}\n${tsx.stderr}`), null, 2));
    const bad = found.find((item) => item.message.includes(`"Bad"`) && item.message.includes("nosuch.act"));
    const near = found.find((item) => item.message.includes(`"Near"`));
    assert.ok(bad && near, JSON.stringify(found));
    assert.equal(bad.span?.start.line, 5, `the Bad button's TSX line: ${JSON.stringify(bad.span)}`);
    assert.match(bad.span?.path ?? "", /Menu\.tsx$/u);
    assert.match(near.message, new RegExp(`did you mean ${answer.replaceAll(".", "\\.")}\\?`, "u"));
    assert.equal(near.hint, `Use ${answer}`);
    assert.equal(near.element?.name, "Near");

    // Made without TSX (as the Studio writes a .pxui): the element says which.
    const compiled = run(["ui", "compile", join(root, "Content/UI/Menu.tsx"), "--json", "--project", root]);
    assert.equal(compiled.status, 0, compiled.stderr);
    const document = (JSON.parse(compiled.stdout) as {document: {nodes: {id: string; name: string}[]}}).document;
    await writeFile(join(root, "Content/UI/Menu.pxui"), JSON.stringify(document, null, 2));
    await withScreen("Content/UI/Menu.pxui");
    const studio = run(["validate", root, "--json"]);
    assert.notEqual(studio.status, 0);
    const studioBad = diagnosticsOf(`${studio.stdout}\n${studio.stderr}`).find((item) => item.code === "PXBUILD1079" &&
      item.message.includes("nosuch.act"));
    const badNode = document.nodes.find((node) => node.name === "Bad")!;
    assert.deepEqual(studioBad?.element, {id: badNode.id, name: "Bad"}, JSON.stringify(studioBad));
    assert.equal(studioBad?.path, "Content/UI/Menu.pxui");
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});
