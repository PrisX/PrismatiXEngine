import assert from "node:assert/strict";
import {mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";

import {licensesReachable} from "../src/project/pack.js";

test("pack knows whether players can reach the Licenses screen", async () => {
  const root = await mkdtemp(join(tmpdir(), "px-licenses-route-"));
  try {
    await mkdir(join(root, "Content", "UI"), {recursive: true});
    await writeFile(join(root, "Content/UI/Title.pxui"), JSON.stringify({nodes: [{onClick: {id: "game.start"}}]}));
    await writeFile(join(root, "Content/UI/Settings.pxui"), JSON.stringify({nodes: [{onClick: {id: "overlay.close"}}]}));
    // The stock settings (or title) has the button.
    assert.equal(await licensesReachable(root, {uiEntryPoints: {title: "Content/UI/Title.pxui"}}), true);
    const own = {uiEntryPoints: {title: "Content/UI/Title.pxui", settings: "Content/UI/Settings.pxui"}};
    assert.equal(await licensesReachable(root, own), false, "both replaced and neither opens it");
    await writeFile(join(root, "Content/UI/Settings.pxui"),
      JSON.stringify({nodes: [{onClick: {id: "licenses.open"}}, {onClick: {id: "overlay.close"}}]}));
    assert.equal(await licensesReachable(root, own), true);
  } finally { await rm(root, {recursive: true, force: true}); }
});
