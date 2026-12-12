import assert from "node:assert/strict";
import {mkdir, mkdtemp, readdir, readFile, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";

import type {ExtensionManifest} from "@prisx/prismatix-authoring-sdk";

import {stageNativePlugins} from "../src/extension-native.js";
import {fontLicenceWarnings, readFontNames, stageProjectLicences} from "../src/project-licenses.js";

/** A minimal TrueType file whose name table holds `names` (Windows, Unicode, English). */
function font(names: Record<number, string>): Uint8Array {
  const records = Object.entries(names).map(([id, text]) => {
    const bytes = Buffer.alloc(text.length * 2);
    for (let index = 0; index < text.length; index++) bytes.writeUInt16BE(text.charCodeAt(index), index * 2);
    return {id: Number(id), bytes};
  });
  const storage = Buffer.concat(records.map((record) => record.bytes));
  const table = Buffer.alloc(6 + records.length * 12);
  table.writeUInt16BE(0, 0);
  table.writeUInt16BE(records.length, 2);
  table.writeUInt16BE(6 + records.length * 12, 4);
  let offset = 0;
  records.forEach((record, index) => {
    const at = 6 + index * 12;
    table.writeUInt16BE(3, at); table.writeUInt16BE(1, at + 2); table.writeUInt16BE(0x409, at + 4);
    table.writeUInt16BE(record.id, at + 6); table.writeUInt16BE(record.bytes.length, at + 8); table.writeUInt16BE(offset, at + 10);
    offset += record.bytes.length;
  });
  const header = Buffer.alloc(12 + 16);
  header.writeUInt32BE(0x00010000, 0);
  header.writeUInt16BE(1, 4);
  header.write("name", 12, "latin1");
  header.writeUInt32BE(28, 20);
  header.writeUInt32BE(table.length + storage.length, 24);
  return new Uint8Array(Buffer.concat([header, table, storage]));
}

async function write(path: string, value: string | Uint8Array): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

const ofl = "This Font Software is licensed under the SIL Open Font License, Version 1.1.";

test("a font's name table gives its copyright, family and licence", () => {
  const names = readFontNames(font({0: "(c) 2017-2024 Adobe (http://www.adobe.com/).", 1: "Noto Serif JP", 13: ofl,
    14: "https://openfontlicense.org"}));
  assert.deepEqual(names, {copyright: "(c) 2017-2024 Adobe (http://www.adobe.com/).", family: "Noto Serif JP",
    licence: ofl, licenceUrl: "https://openfontlicense.org"});
  assert.equal(readFontNames(new TextEncoder().encode("wOF2 not an sfnt")), undefined);
});

test("release warns for each shipped font without its own licence and copies the project's licences", async (t) => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-licences-"));
  t.after(() => rm(root, {recursive: true, force: true}));
  // The stock font is named in the OFL text beside it; AuthorSerif (Noto
  // Serif JP renamed) is not, so that OFL is not its licence.
  await write(join(root, "Content/Fonts/NotoSansTC-VF.ttf"), font({0: "© 2014-2021 Adobe", 1: "Noto Sans TC", 13: ofl}));
  await write(join(root, "Content/Fonts/AuthorSerif.ttf"), font({0: "(c) 2017-2024 Adobe (http://www.adobe.com/).",
    1: "Noto Serif JP", 13: ofl, 14: "https://openfontlicense.org"}));
  await write(join(root, "Content/Fonts/Mystery.ttf"), font({1: "Mystery Sans"}));
  await write(join(root, "Content/Fonts/OFL-1.1.txt"), "Noto Sans TC (Noto Sans CJK 2.004):\nCopyright © 2014-2021 Adobe\n" + ofl);
  await write(join(root, "Content/UI/NOTICE.md"), "logo terms");
  const project = {assets: [
    {kind: "font", source: "Content/Fonts/NotoSansTC-VF.ttf"}, {kind: "font", source: "Content/Fonts/AuthorSerif.ttf"},
    {kind: "font", source: "Content/Fonts/Mystery.ttf"},
    {kind: "license", source: "Content/Fonts/OFL-1.1.txt"}, {kind: "license", source: "Content/UI/NOTICE.md"}]};
  const warnings = await fontLicenceWarnings(root, project);
  assert.equal(warnings.length, 2, warnings.join("\n"));
  assert.match(warnings[0]!, /Content\/Fonts\/AuthorSerif\.ttf ships without its licence: .*SIL Open Font License 1\.1\./u);
  assert.match(warnings[0]!, /Its copyright line: "\(c\) 2017-2024 Adobe/u);
  assert.match(warnings[0]!, /AuthorSerif-OFL\.txt/u);
  assert.match(warnings[1]!, /Mystery\.ttf ships without a licence, and its name table names none/u);
  // With its own licence beside it, AuthorSerif is covered.
  await write(join(root, "Content/Fonts/AuthorSerif-OFL.txt"), "Copyright (c) 2017-2024 Adobe\n" + ofl);
  const covered = {assets: [...project.assets, {kind: "license", source: "Content/Fonts/AuthorSerif-OFL.txt"}]};
  assert.equal((await fontLicenceWarnings(root, covered)).length, 1);

  // A native extension's LICENSE goes with its libraries and to the Licenses screen.
  const manifest = {id: "natfx", native: {abi: 1, libraries: {"win32-x64": {path: "native/win32-x64/natfx.dll"}}}} as
    unknown as ExtensionManifest;
  const bare = {id: "bare", native: {abi: 1, libraries: {"win32-x64": {path: "native/win32-x64/bare.dll"}}}} as unknown as ExtensionManifest;
  await write(join(root, "Content/Extensions/natfx/native/win32-x64/natfx.dll"), "MZ");
  await write(join(root, "Content/Extensions/natfx/LICENSE"), "natfx licence");
  await write(join(root, "Content/Extensions/bare/native/win32-x64/bare.dll"), "MZ");
  // A script extension's LICENSE reaches the Licenses screen by itself; one
  // without a licence is its author's own code, no warning.
  const script = {id: "scriptfx", main: "main.js"} as unknown as ExtensionManifest;
  const own = {id: "ownfx", main: "main.js"} as unknown as ExtensionManifest;
  await write(join(root, "Content/Extensions/scriptfx/LICENSE.txt"), "scriptfx licence");
  await write(join(root, "Content/Extensions/ownfx/main.js"), "");
  const nativeExtensions = [{manifestPath: "Content/Extensions/natfx/natfx.pxextension", manifest},
    {manifestPath: "Content/Extensions/bare/bare.pxextension", manifest: bare}];
  const extensions = [...nativeExtensions, {manifestPath: "Content/Extensions/scriptfx/scriptfx.pxextension", manifest: script},
    {manifestPath: "Content/Extensions/ownfx/ownfx.pxextension", manifest: own}];
  const dataRoot = join(root, "dist/Engine");
  const plugins = await stageNativePlugins(root, nativeExtensions, "win32-x64", dataRoot);
  assert.ok(plugins.includes("Plugins/natfx/LICENSE"), "the extension's LICENSE travels with its libraries");
  const staged = await stageProjectLicences(root, covered, dataRoot, extensions);
  assert.deepEqual(staged.copied.sort(), ["Notices/licenses/project/AuthorSerif-OFL.txt", "Notices/licenses/project/NOTICE.md",
    "Notices/licenses/project/OFL-1.1.txt", "Notices/licenses/project/extension-natfx-LICENSE",
    "Notices/licenses/project/extension-scriptfx-LICENSE.txt"]);
  assert.equal(await readFile(join(dataRoot, "Notices/licenses/project/extension-natfx-LICENSE"), "utf8"), "natfx licence");
  assert.equal(await readFile(join(dataRoot, "Notices/licenses/project/extension-scriptfx-LICENSE.txt"), "utf8"),
    "scriptfx licence");
  assert.equal(staged.warnings.length, 1);
  assert.match(staged.warnings[0]!, /native extension bare ships libraries without a licence/u);
  // A script extension's licence the project also lists as an asset (as
  // PrismatiX Studio used to add it) is copied once.
  const listed = {assets: [...covered.assets, {kind: "license", source: "Content/Extensions/scriptfx/LICENSE.txt"}]};
  const once = await stageProjectLicences(root, listed, dataRoot, extensions);
  assert.equal(once.copied.filter((path) => path.includes("LICENSE.txt")).length, 1, once.copied.join("\n"));
  // A second pack replaces the folder: nothing stale stays.
  await stageProjectLicences(root, {assets: []}, dataRoot, []);
  assert.deepEqual(await readdir(join(dataRoot, "Notices/licenses")).catch(() => []), []);
});
