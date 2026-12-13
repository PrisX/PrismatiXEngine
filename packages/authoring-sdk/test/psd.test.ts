import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {inflateSync} from "node:zlib";
import test from "node:test";

import {encodePng, PsdError, psdToPortraits, readPsd, validateDocument, type PsdGroup, type PsdLayer}
  from "../src/index.js";

// Both files were written by psd-tools (MIT; a Python PSD library, used only
// to make them), not by this reader's own code: a small test document
// (RLE layers, a clipping mask, a Unicode set) and the official PSD sample
// (ZIP and ZIP-with-prediction layers, nested sets, blink and mouth frames).
const fixture = new Uint8Array(readFileSync(new URL("../../test/fixtures/psd/fixture.psd", import.meta.url)));
const sample = new Uint8Array(readFileSync(new URL("../../../../extensions/official/psd-sprites/sample/Art/yuki.psd", import.meta.url)));

test("readPsd reads layers, groups, Unicode names, visibility, opacity and clipping", () => {
  const psd = readPsd(fixture);
  assert.equal(psd.width, 64);
  assert.equal(psd.height, 96);
  assert.deepEqual(psd.children.map((node) => [node.kind, node.name, node.hidden]),
    [["layer", "base", false], ["layer", "shade", false], ["group", "*表情", false], ["layer", "hidden note", true]]);
  const base = psd.children[0] as PsdLayer;
  assert.deepEqual([base.left, base.top, base.width, base.height], [8, 8, 48, 80]);
  assert.deepEqual([...base.rgba.subarray(0, 4)], [200, 200, 200, 255]);
  const shade = psd.children[1] as PsdLayer;
  assert.equal(shade.clipped, true);
  assert.equal(shade.opacity, 128);
  const set = psd.children[2] as PsdGroup;
  assert.deepEqual(set.children.map((node) => [node.name, node.hidden]), [["笑顔", false], ["怒り", true]]);
});

test("readPsd reads ZIP channels and nested groups", () => {
  const psd = readPsd(sample);
  assert.deepEqual([psd.width, psd.height], [360, 840]);
  const face = psd.children.find((node) => node.name === "*face") as PsdGroup;
  const normal = face.children.find((node) => node.name === "normal") as PsdGroup;
  assert.deepEqual(normal.children.map((node) => node.name), ["eyes", "mouth", "cheeks", "blink", "mouth"]);
  const body = psd.children.find((node) => node.name === "body") as PsdLayer;
  // A ZIP layer decodes to opaque skin inside, clear outside.
  const opaque = [...body.rgba].filter((value, index) => index % 4 === 3 && value === 255).length;
  assert.ok(opaque > body.width * body.height / 4, `body has ${opaque} opaque pixels`);
});

test("readPsd refuses what it cannot read with a sentence", () => {
  assert.throws(() => readPsd(new Uint8Array([1, 2, 3])), PsdError);
  const psb = fixture.slice();
  psb[5] = 2;
  assert.throws(() => readPsd(psb), /PSB/u);
  const cmyk = fixture.slice();
  cmyk[25] = 4;
  assert.throws(() => readPsd(cmyk), /CMYK/u);
  assert.throws(() => readPsd(fixture.subarray(0, 200)), /cut short|ends inside/u);
});

test("psdToPortraits makes one portrait per outfit and face, with roles, frames and the PSD's default", () => {
  const result = psdToPortraits(readPsd(sample), {folder: "Assets/Characters/yuki"});
  assert.deepEqual(result.sets, [
    {name: "outfit", role: "body", options: ["casual", "school"], defaultOption: "school"},
    {name: "face", role: "expression", options: ["surprised", "smile", "normal"], defaultOption: "normal"},
  ]);
  assert.equal(result.defaultPortrait, "school_normal");
  assert.deepEqual(result.portraits.map((portrait) => portrait.name).sort(),
    ["casual_normal", "casual_smile", "casual_surprised", "school_normal", "school_smile", "school_surprised"]);
  assert.deepEqual(result.warnings, []);
  const portrait = result.portraits.find((item) => item.name === "school_normal")!.document;
  assert.equal(validateDocument("portrait", portrait).valid, true);
  assert.deepEqual(portrait.layers.map((layer) => [layer.path.split("/").at(-1), layer.role]), [
    ["hair-back.png", "base"], ["body.png", "base"], ["outfit-school.png", "base"],
    ["normal.png", "expression"], ["hair-front.png", "base"]]);
  const face = portrait.layers[3]!;
  assert.equal(face.blink?.length, 2);
  assert.equal(face.mouth?.length, 2);
  // The sketch (#) and the hidden outfit are in no portrait; pictures are cropped.
  assert.ok(!result.images.some((image) => image.path.includes("sketch")));
  const body = result.images.find((image) => image.path.endsWith("/body.png"))!;
  assert.ok(body.width < 360 && body.height < 840);
});

test("a clipping mask and the layer's opacity are baked into the picture of a layer", () => {
  const result = psdToPortraits(readPsd(fixture), {folder: "Assets/Characters/t"});
  const base = result.images.find((image) => image.path.endsWith("/base.png"))!;
  assert.deepEqual([base.width, base.height], [48, 80], "the shade is clipped to the base's shape");
  const shaded = (60 - 8) * base.width * 4 + 2 * 4;
  assert.deepEqual([...base.rgba.subarray(shaded, shaded + 4)], [100, 100, 228, 255], "half of the blue shade over grey");
  assert.equal(result.defaultPortrait, "笑顔");
  assert.ok(result.images.some((image) => image.path.endsWith("/怒り.png")), "a hidden option is still an option");
});

test("encodePng writes a PNG that decodes back to the pixels", () => {
  const rgba = new Uint8Array([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 255, 255, 255, 255]);
  const png = encodePng(2, 2, rgba);
  assert.deepEqual([...png.subarray(1, 4)], [0x50, 0x4e, 0x47]);
  const view = new DataView(png.buffer, png.byteOffset);
  assert.deepEqual([view.getUint32(16), view.getUint32(20)], [2, 2]);
  const idatLength = view.getUint32(33);
  const rows = inflateSync(png.subarray(41, 41 + idatLength));
  assert.deepEqual([...rows], [0, ...rgba.subarray(0, 8), 0, ...rgba.subarray(8)]);
});
