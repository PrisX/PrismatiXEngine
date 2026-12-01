import assert from "node:assert/strict";
import {mkdir, mkdtemp, rm, symlink, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {projectCodeFile} from "../src/project/common.js";
import {loadProject} from "../src/project/load.js";

const screen = "export default <Scene name=\"Title\" width={1280} height={720}></Scene>;\n";

async function project(manifest: Record<string, unknown>, files: Record<string, string> = {}):
  Promise<{root: string; project: string}> {
  const root = await mkdtemp(join(tmpdir(), "prismatix-code-paths-"));
  const project = join(root, "game");
  await mkdir(project, {recursive: true});
  await writeFile(join(project, "prismatix.json"), JSON.stringify({name: "Game", id: "game", ...manifest}));
  for (const [path, text] of Object.entries(files)) {
    await mkdir(join(project, path, ".."), {recursive: true});
    await writeFile(join(project, path), text);
  }
  return {root, project};
}

for (const folder of ["node_modules/x", ".git/hooks", ".svn", ".hg", "Content/node_modules"]) {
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

test("extensions may not name a manifest under node_modules or .git", async () => {
  for (const path of ["node_modules/x/x.pxextension", ".git/x.pxextension"]) {
    const {root, project: game} = await project({extensions: [path]}, {[path]: "{}"});
    try {
      await assert.rejects(loadProject(game), /prismatix\.json extensions names .*Extensions\/<owner>\/<name>/u);
    } finally { await rm(root, {recursive: true, force: true}); }
  }
});

test("a link that leads outside the project or into node_modules is refused", async (t) => {
  const {root, project: game} = await project({}, {"Content/UI/Title.tsx": screen});
  try {
    const outside = join(root, "outside");
    await mkdir(outside, {recursive: true});
    await writeFile(join(outside, "Title.tsx"), screen);
    await mkdir(join(game, "node_modules", "pkg"), {recursive: true});
    await writeFile(join(game, "node_modules", "pkg", "Title.tsx"), screen);
    try {
      await symlink(outside, join(game, "Content", "Escape"), process.platform === "win32" ? "junction" : "dir");
      await symlink(join(game, "node_modules", "pkg"), join(game, "Content", "Hidden"),
        process.platform === "win32" ? "junction" : "dir");
    } catch {
      t.skip("this platform cannot create directory links here");
      return;
    }
    assert.throws(() => projectCodeFile(game, "Content/Escape/Title.tsx", "uiEntryPoints.title"),
      /leads outside the project through a link/u);
    assert.throws(() => projectCodeFile(game, "Content/Hidden/Title.tsx", "uiEntryPoints.title"),
      /leads into node_modules through a link/u);
    // A real file in the project's own folders is fine.
    assert.equal(projectCodeFile(game, "Content/UI/Title.tsx", "uiEntryPoints.title"),
      join(game, "Content", "UI", "Title.tsx"));
  } finally { await rm(root, {recursive: true, force: true}); }
});
