// The stock screens' words the tools know are the engine's own, in the
// language the Player picks for a locale.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import test from "node:test";

import {stockText, stockTextLanguage, stockTexts} from "../src/index.js";

test("stock text is generated from the engine's StockText.h and picks the language as the Player does", async () => {
  const header = await readFile(new URL("../../../../PrismatiXEngine/Engine/UI/StockText.h", import.meta.url), "utf8");
  for (const key of Object.keys(stockTexts)) assert.ok(header.includes(`{"${key}",`), key);
  assert.equal((header.match(/^\s*\{"[A-Za-z0-9_.]+",\s*\{/gmu) ?? []).length, Object.keys(stockTexts).length);
  assert.deepEqual(["en", "fr", "zh-TW", "zh-Hant", "zh-HK", "zh", "zh-CN", "zh-Hans-TW", "ja-JP"].map(stockTextLanguage),
    [0, 0, 1, 1, 1, 2, 2, 2, 3]);
  assert.equal(stockText("title.start", "ja"), "はじめから");
  assert.equal(stockText("nothing", "en"), undefined);
});
