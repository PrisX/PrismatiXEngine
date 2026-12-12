import assert from "node:assert/strict";
import {copyFile, mkdir, mkdtemp, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {dirname, join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {codecsIn, licenceInventory, type LicenceItem} from "../src/licence-inventory.js";

const templates = fileURLToPath(new URL("../../templates/", import.meta.url));

async function write(path: string, value: string | Uint8Array): Promise<void> {
  await mkdir(dirname(path), {recursive: true});
  await writeFile(path, value);
}

/** A minimal TrueType file whose name table holds `names` (Windows, Unicode, English). */
function font(names: Record<number, string>): Uint8Array {
  const records = Object.entries(names).map(([id, text]) => {
    const bytes = Buffer.alloc(text.length * 2);
    for (let index = 0; index < text.length; index++) bytes.writeUInt16BE(text.charCodeAt(index), index * 2);
    return {id: Number(id), bytes};
  });
  const storage = Buffer.concat(records.map((record) => record.bytes));
  const table = Buffer.alloc(6 + records.length * 12);
  table.writeUInt16BE(records.length, 2);
  table.writeUInt16BE(6 + records.length * 12, 4);
  let offset = 0;
  records.forEach((record, index) => {
    const at = 6 + index * 12;
    table.writeUInt16BE(3, at); table.writeUInt16BE(1, at + 2); table.writeUInt16BE(0x409, at + 4);
    table.writeUInt16BE(record.id, at + 6); table.writeUInt16BE(record.bytes.length, at + 8); table.writeUInt16BE(offset, at + 10);
    offset += record.bytes.length;
  });
  const header = Buffer.alloc(28);
  header.writeUInt32BE(0x00010000, 0);
  header.writeUInt16BE(1, 4);
  header.write("name", 12, "latin1");
  header.writeUInt32BE(28, 20);
  header.writeUInt32BE(table.length + storage.length, 24);
  return new Uint8Array(Buffer.concat([header, table, storage]));
}

/** A stand-in MP4 whose sample entries name these codecs (the inventory reads only the four-character codes). */
const mp4 = (...codes: string[]) => Buffer.from(`\0\0\0\x18ftypisom\0\0\0\0moov${codes.map((code) => `stsd${code}`).join("")}`, "latin1");

const ofl = "This Font Software is licensed under the SIL Open Font License, Version 1.1.";

test("codecs are named from a media file's bytes", () => {
  assert.deepEqual(codecsIn([mp4("avc1", "mp4a")]).map((codec) => [codec.name, codec.patents]),
    [["AAC", true], ["H.264", true]]);
  assert.deepEqual(codecsIn([Buffer.from("\x1aE\xdf\xa3webmV_VP9A_OPUS", "latin1")]).map((codec) => codec.name), ["Opus", "VP9"]);
  assert.deepEqual(codecsIn([Buffer.from("nothing to see", "latin1")]), []);
});

test("the licence inventory lists what a project ships and whether the Licenses screen covers it", async (t) => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-licence-inventory-"));
  t.after(() => rm(root, {recursive: true, force: true}));
  // Starter art: the template's street, unchanged; a changed copy is the author's own.
  await mkdir(join(root, "Assets/Backgrounds"), {recursive: true});
  await copyFile(join(templates, "minimal/Assets/Backgrounds/street.jpg"), join(root, "Assets/Backgrounds/street.jpg"));
  await write(join(root, "Assets/Characters/koharu/normal.png"), "the author's own koharu");
  await write(join(root, "Content/UI/Library/Washi/window.png"), "preset look");
  await write(join(root, "Content/UI/PrismatiX/PrismatiXEngine_Logo.png"), "logo");
  await write(join(root, "Content/UI/PrismatiX/NOTICE.md"), "logo notice");
  // Fonts: one covered by the OFL beside it, one with no licence.
  await write(join(root, "Content/Fonts/NotoSansTC-VF.ttf"), font({0: "© 2014-2021 Adobe", 1: "Noto Sans TC", 13: ofl}));
  await write(join(root, "Content/Fonts/OFL-1.1.txt"), `Noto Sans TC\n${ofl}`);
  await write(join(root, "Content/Fonts/Mystery.ttf"), font({1: "Mystery Sans"}));
  // Extensions: a script one with a LICENSE, a script one without, a native one without.
  await write(join(root, "Content/Extensions/fx/fx.pxextension"), JSON.stringify({id: "fx", main: "fx.js"}));
  await write(join(root, "Content/Extensions/fx/LICENSE"), "fx licence");
  await write(join(root, "Content/Extensions/own/own.pxextension"), JSON.stringify({id: "own", main: "own.js"}));
  await write(join(root, "Content/Extensions/nat/nat.pxextension"),
    JSON.stringify({id: "nat", native: {abi: 1, libraries: {"win32-x64": {path: "nat.dll"}}}}));
  // Media: an H.264/AAC movie, a WebM movie, an Ogg sound, an MP3 and a movie nobody can read.
  await write(join(root, "Assets/Movies/op.mp4"), mp4("avc1", "mp4a"));
  await write(join(root, "Assets/Movies/ed.webm"), Buffer.from("\x1aE\xdf\xa3webmV_VP9A_OPUS", "latin1"));
  await write(join(root, "Assets/Sounds/bell.ogg"), Buffer.from("OggS\0OpusHead", "latin1"));
  await write(join(root, "Assets/Sounds/theme.mp3"), "ID3");
  await write(join(root, "Assets/Movies/odd.mov"), "unreadable");
  await write(join(root, "Credits/music.txt"), "music credits");
  // Build output never counts.
  await write(join(root, "dist/game/Assets/extra.mp4"), mp4("hvc1"));
  const manifest = {
    name: "Licences", id: "licences",
    extensions: ["Content/Extensions/fx/fx.pxextension", "Content/Extensions/own/own.pxextension",
      "Content/Extensions/nat/nat.pxextension"],
    uiEntryPoints: {title: "Content/UI/Title.tsx", settings: "Content/UI/Settings.tsx"},
    assets: [
      {kind: "font", source: "Content/Fonts/NotoSansTC-VF.ttf"}, {kind: "font", source: "Content/Fonts/Mystery.ttf"},
      {kind: "license", source: "Content/Fonts/OFL-1.1.txt"}, {kind: "license", source: "Content/UI/PrismatiX/NOTICE.md"},
      {kind: "license", source: "Credits/music.txt", name: "Music credits"},
    ],
  };
  await write(join(root, "prismatix.json"), JSON.stringify(manifest));
  await write(join(root, "Content/UI/Title.tsx"), "export default null;");
  await write(join(root, "Content/UI/Settings.tsx"), "export default null;");

  const inventory = await licenceInventory(root, manifest);
  assert.equal(inventory.format, "PrismatiXLicenceInventory");
  const find = <K extends LicenceItem["kind"]>(kind: K, test: (item: Extract<LicenceItem, {kind: K}>) => boolean = () => true) =>
    inventory.items.find((item): item is Extract<LicenceItem, {kind: K}> => item.kind === kind && test(item as never));
  assert.deepEqual(find("engine"), {kind: "engine", coverage: "shown"});
  assert.deepEqual(find("starterArt")?.paths, ["Assets/Backgrounds/street.jpg", "Content/UI/Library/Washi/window.png"]);
  assert.deepEqual(find("logo"), {kind: "logo", coverage: "free", path: "Content/UI/PrismatiX/PrismatiXEngine_Logo.png",
    notice: "Content/UI/PrismatiX/NOTICE.md"});
  const noto = find("font", (item) => item.path.endsWith("NotoSansTC-VF.ttf"));
  assert.equal(noto?.coverage, "shown");
  assert.equal(noto?.licence, "Content/Fonts/OFL-1.1.txt");
  assert.equal(noto?.bundled, true);
  const mystery = find("font", (item) => item.path.endsWith("Mystery.ttf"));
  assert.equal(mystery?.coverage, "missing");
  assert.equal(mystery?.diagnostic?.code, "PXCLI1233");
  assert.deepEqual(find("extension", (item) => item.id === "fx"),
    {kind: "extension", coverage: "shown", id: "fx", manifest: "Content/Extensions/fx/fx.pxextension", native: false,
      licenceFiles: ["Content/Extensions/fx/LICENSE"]});
  assert.equal(find("extension", (item) => item.id === "own")?.coverage, "free");
  const native = find("extension", (item) => item.id === "nat");
  assert.equal(native?.coverage, "missing");
  assert.equal(native?.diagnostic?.code, "PXCLI1234");
  const media = (path: string) => inventory.items.find((item): item is Extract<LicenceItem, {kind: "movie" | "sound"}> =>
    (item.kind === "movie" || item.kind === "sound") && item.path === path);
  assert.deepEqual(media("Assets/Movies/op.mp4"), {kind: "movie", coverage: "author", path: "Assets/Movies/op.mp4",
    codecs: [{name: "AAC", patents: true}, {name: "H.264", patents: true}], identified: true});
  assert.equal(media("Assets/Movies/ed.webm")?.coverage, "free");
  assert.equal(media("Assets/Sounds/bell.ogg")?.coverage, "free");
  assert.deepEqual(media("Assets/Sounds/theme.mp3")?.codecs, [{name: "MP3", patents: false}]);
  assert.deepEqual(media("Assets/Movies/odd.mov"), {kind: "movie", coverage: "author", path: "Assets/Movies/odd.mov",
    codecs: [], identified: false});
  assert.equal(inventory.items.some((item) => "path" in item && item.path.startsWith("dist/")), false, "build output is not the project's");
  // Licence assets that belong to nothing else are listed on their own; a font's and the logo's notice are not.
  assert.deepEqual(inventory.items.filter((item) => item.kind === "licence"),
    [{kind: "licence", coverage: "shown", path: "Credits/music.txt", name: "Music credits"}]);
  // Both stock screens are replaced and neither opens the Licenses screen.
  assert.equal(inventory.screen.reachable, false);
  assert.equal(inventory.screen.diagnostic?.code, "PXCLI1229");
  assert.equal(inventory.attention, 3, "Mystery.ttf, the native extension and the unreachable screen");
  assert.equal(inventory.authorChecks, 2);

  // A screen of the project's own that opens it.
  await write(join(root, "Content/UI/Settings.tsx"), "<Button action={actions.screen.licenses} />");
  assert.deepEqual((await licenceInventory(root, manifest)).screen, {reachable: true, via: "own"});
  assert.deepEqual((await licenceInventory(root, {...manifest, uiEntryPoints: {}})).screen, {reachable: true, via: "stock"});
});
